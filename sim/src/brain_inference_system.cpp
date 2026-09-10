#include "evolution/sim/brain_inference_system.h"

#include "evolution/sim/evolution_tuning.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <limits>
#include <optional>
#include <utility>
#include <tuple>

#include <spdlog/spdlog.h>

#include "evolution/sim/components.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"
#include "evolution/sim/temporal_bucketer.h"

namespace evolution::sim {

StateDigestCoverage BrainInferenceSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [storage, foraging, water, egocentric, timing, runtimes, input, output,
                 context, gating, module_buffer, module_weights] = *this;
    const auto& [interval, salt, max_age] = timing;
    digest.fields(foraging, water, egocentric,
                  interval, salt, max_age);
    std::vector<NeatRuntimeKey> keys;
    keys.reserve(runtimes.size());
    for (const auto& [key, runtime] : runtimes) keys.push_back(key);
    std::sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) {
        return std::tie(a.entity, a.genome_id, a.module_index) <
               std::tie(b.entity, b.genome_id, b.module_index);
    });
    digest.add(keys.size());
    for (const auto& key : keys) {
        const auto& [entity, genome, module] = key;
        digest.fields(entity, genome, module);
        runtimes.at(key).append_state_digest(digest);
    }
    // Genome storage is checkpointed separately. Evaluation working buffers are
    // initialized before consumption and carry no recurrent state.
    return StateDigestCoverage::Covered;
}


namespace {

constexpr double kImpulseClamp = 1.0;
constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kContextFeatureCount = 6;
constexpr std::size_t kCoreProprioFeatureCount = 8;
constexpr std::size_t kContactFeatureCount = 4;
constexpr std::size_t kThreatFeatureCount = 1;
constexpr std::size_t kPursuitFeatureCount = 2;
constexpr std::size_t kVisionRayFeatureSlots = 16 * 3;
constexpr std::size_t kAggregateFeatureCount = 24;
constexpr std::size_t kEnvironmentalMemoryFeatureCount = 15;
constexpr std::size_t kPersonalHistoryFeatureCount = 3;
constexpr std::size_t kMemoryFeatureCount =
    kEnvironmentalMemoryFeatureCount + kPersonalHistoryFeatureCount;
constexpr std::size_t kPatchMemoryFeatureCount = 8;
constexpr std::size_t kPatchEcologyFeatureCount = 10;
constexpr std::size_t kEcoInformationalFeatureCount = 10;
constexpr std::size_t kWaterEcologyFeatureCount = 15;
constexpr std::size_t kPatchFoodGradientFeatureCount = 2;
constexpr std::size_t kMateNavigationFeatureCount = 2;
constexpr std::size_t kDistantFoodFeatureCount = 2;
constexpr std::size_t kLocomotionFeedbackFeatureCount = 2;
// Mild hunger floor for conversion-safe eat reflexes. These paths only set eat=true when
// food is actually reachable, so they are not "if hungry then eat" overrides; the floor
// prevents fully satiated grazing while preserving useful opportunistic feeding. Telemetry
// treats this helper/reflex path separately from raw brain eat intent because all-sample
// final eat is confounded by food opportunity (well-fed creatures are often near food).
constexpr double kForagingReflexHungerFloor = 0.28;
constexpr double kOverrideForceEatHungerFloor = 0.28;

[[nodiscard]] double SafeDivide(double numerator, double denominator, double default_value) noexcept {
    if (std::abs(denominator) < 1e-9) {
        return default_value;
    }
    return numerator / denominator;
}

[[nodiscard]] double SafeFinite(double value, double fallback = 0.0) noexcept {
    return std::isfinite(value) ? value : fallback;
}

[[nodiscard]] double WorldToHeadingBearing(const Vec3& heading_forward,
                                            const Vec3& world_dir) noexcept {
    const double dot = heading_forward.x * world_dir.x + heading_forward.z * world_dir.z;
    const double cross = heading_forward.x * world_dir.z - heading_forward.z * world_dir.x;
    const double angle = std::atan2(cross, dot);
    return std::clamp(angle / M_PI, -1.0, 1.0);
}

[[nodiscard]] Vec3 NormalizePlanar(Vec3 v) noexcept {
    const double len = std::sqrt(v.x * v.x + v.z * v.z);
    if (len <= 1e-9 || !std::isfinite(len)) {
        return Vec3{0.0, 0.0, 0.0};
    }
    v.x /= len;
    v.y = 0.0;
    v.z /= len;
    return v;
}

[[nodiscard]] Vec3 HeadingRelativeDirection(const Vec3& heading_forward,
                                            double bearing_norm) noexcept {
    const double angle = std::clamp(bearing_norm, -1.0, 1.0) * M_PI;
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    Vec3 out{
        heading_forward.x * c - heading_forward.z * s,
        0.0,
        heading_forward.x * s + heading_forward.z * c,
    };
    const double len = std::sqrt(out.x * out.x + out.z * out.z);
    if (len <= 1e-9 || !std::isfinite(len)) {
        return Vec3{0.0, 0.0, 0.0};
    }
    out.x /= len;
    out.z /= len;
    return out;
}

struct LocomotionCommand {
    double turn{0.0};
    double throttle{0.0};
    double brake{0.0};
    double strafe{0.0};
    double desired_speed{0.0};
};

[[nodiscard]] LocomotionCommand CommandFromWorldImpulse(const Vec3& heading_forward,
                                                        double impulse_x,
                                                        double impulse_z) noexcept {
    const double magnitude = std::clamp(std::sqrt(impulse_x * impulse_x + impulse_z * impulse_z), 0.0, 1.0);
    if (magnitude <= 1e-8) {
        return {};
    }
    const Vec3 desired{impulse_x / magnitude, 0.0, impulse_z / magnitude};
    const double bearing = WorldToHeadingBearing(heading_forward, desired);
    const double forward_dot = std::clamp(heading_forward.x * desired.x + heading_forward.z * desired.z, -1.0, 1.0);
    return LocomotionCommand{
        .turn = bearing,
        .throttle = std::clamp(magnitude * std::max(0.0, forward_dot), 0.0, 1.0),
        .brake = std::clamp(magnitude * std::max(0.0, -forward_dot), 0.0, 1.0),
        .strafe = std::clamp(bearing * magnitude, -1.0, 1.0),
        .desired_speed = magnitude,
    };
}

[[nodiscard]] double ComputeSlopeMagnitude(const TransformComponent& transform,
                                           const Terrain* terrain) noexcept {
    if (terrain == nullptr) {
        return 0.0;
    }
    const Vec3 normal = terrain->normal(transform.position.x, transform.position.z);
    const double vertical = std::clamp(normal.y, -1.0, 1.0);
    return std::clamp(std::sqrt(std::max(0.0, 1.0 - vertical * vertical)), 0.0, 1.0);
}

[[nodiscard]] double SampleSoilNutrient(const TransformComponent& transform,
                                        const SoilGrid* soil) noexcept {
    if (soil == nullptr) {
        return 0.0;
    }
    const float raw = soil->sample(transform.position.x, transform.position.z);
    const float max_value = std::max(soil->config().max_nutrient, 1.0F);
    return std::clamp(static_cast<double>(raw) / static_cast<double>(max_value), 0.0, 1.0);
}

[[nodiscard]] bool IsOnGround(const TransformComponent& transform,
                              const Terrain* terrain) noexcept {
    const double ground_y = terrain ? terrain->height(transform.position.x, transform.position.z)
                                    : 0.0;
    return transform.position.y - ground_y <= 0.2;
}

[[nodiscard]] double SpeedMagnitudeNormalized(const KinematicsComponent& kinematics) noexcept {
    const double vx = kinematics.linear_velocity.x;
    const double vz = kinematics.linear_velocity.z;
    const double speed = std::sqrt(vx * vx + vz * vz);
    return std::clamp(speed / 12.0, 0.0, 1.0);
}

[[nodiscard]] double Sigmoid(double value) noexcept {
    value = std::clamp(value, -20.0, 20.0);
    return 1.0 / (1.0 + std::exp(-value));
}

struct PatchMemorySummary {
    std::array<double, kPatchMemoryFeatureCount> features{};
    Vec3 best_dir{0.0, 0.0, 0.0};
    Vec3 current_dir{0.0, 0.0, 0.0};
    std::uint32_t best_patch_id{PlantComponent::kNoPatch};
    double best_score{0.0};
    double best_distance_norm{1.0};
};

[[nodiscard]] PatchMemorySummary SummarizePatchMemory(const PatchMemoryComponent* memory,
                                                      const TransformComponent& transform,
                                                      const HeadingComponent* heading,
                                                      std::uint64_t tick,
                                                      double distance_scale) noexcept {
    PatchMemorySummary out;
    if (memory == nullptr || heading == nullptr) {
        return out;
    }

    const PatchMemorySlot* best = nullptr;
    const PatchMemorySlot* current = nullptr;
    double best_score = -std::numeric_limits<double>::infinity();
    for (const auto& slot : memory->slots) {
        if (slot.patch_id == PlantComponent::kNoPatch || slot.visit_count == 0) {
            continue;
        }
        const double age_ticks =
            static_cast<double>(tick > slot.last_visit_tick ? tick - slot.last_visit_tick : 0);
        const double recency = std::exp(-age_ticks / 2400.0);
        const double score = slot.last_feed_rate * (0.45 + 0.55 * recency) -
                             0.70 * slot.last_hazard_damage -
                             0.25 * slot.last_grazing_level;
        if (score > best_score) {
            best_score = score;
            best = &slot;
        }
        if (slot.patch_id == memory->current_patch_id) {
            current = &slot;
        }
    }

    auto write_slot_geometry = [&](const PatchMemorySlot& slot, Vec3& dir_out, double& bearing, double& dist_norm) {
        const Vec3 delta{slot.last_position.x - transform.position.x,
                         0.0,
                         slot.last_position.z - transform.position.z};
        const double len_sq = delta.x * delta.x + delta.z * delta.z;
        if (len_sq <= 1e-9) {
            dir_out = Vec3{0.0, 0.0, 0.0};
            bearing = 0.0;
            dist_norm = 0.0;
            return;
        }
        const double len = std::sqrt(len_sq);
        dir_out = Vec3{delta.x / len, 0.0, delta.z / len};
        bearing = WorldToHeadingBearing(heading->forward, dir_out);
        dist_norm = std::clamp(len / std::max(1.0, distance_scale), 0.0, 1.0);
    };

    if (best != nullptr) {
        double bearing = 0.0;
        double dist_norm = 1.0;
        write_slot_geometry(*best, out.best_dir, bearing, dist_norm);
        const double age_ticks =
            static_cast<double>(tick > best->last_visit_tick ? tick - best->last_visit_tick : 0);
        out.features[0] = bearing;
        out.features[1] = dist_norm;
        out.features[2] = std::clamp(best->last_feed_rate / 12.0, 0.0, 1.0);
        out.features[3] = std::clamp((best->last_hazard_damage + best->last_grazing_level) / 4.0, 0.0, 1.0);
        out.features[6] = std::clamp(age_ticks / 5000.0, 0.0, 1.0);
        out.best_patch_id = best->patch_id;
        out.best_score = best_score;
        out.best_distance_norm = dist_norm;
    }
    if (current != nullptr) {
        double bearing = 0.0;
        double dist_norm = 0.0;
        write_slot_geometry(*current, out.current_dir, bearing, dist_norm);
        out.features[4] = std::clamp(current->last_feed_rate / 12.0, 0.0, 1.0);
        out.features[5] = std::clamp((current->last_hazard_damage + current->last_grazing_level) / 4.0, 0.0, 1.0);
    }
    const double switch_age =
        static_cast<double>(tick > memory->last_patch_switch_tick ? tick - memory->last_patch_switch_tick : 0);
    out.features[7] = std::clamp(switch_age / 2000.0, 0.0, 1.0);
    return out;
}

[[nodiscard]] std::pair<double, double> ComputePlasticityAdjust(
    const evolution::genome::ModulePlasticity* plasticity,
    const std::array<double, kContextFeatureCount>& features) noexcept {
    if (plasticity == nullptr) {
        return {0.0, 1.0};
    }
    double bias_adjust = 0.0;
    if (const auto* bias = plasticity->bias_coeffs()) {
        const std::size_t count = std::min<std::size_t>(bias->size(), features.size());
        for (std::size_t i = 0; i < count; ++i) {
            bias_adjust += static_cast<double>((*bias)[i]) * features[i];
        }
    }
    double scale_delta = 0.0;
    if (const auto* scale = plasticity->scale_coeffs()) {
        const std::size_t count = std::min<std::size_t>(scale->size(), features.size());
        for (std::size_t i = 0; i < count; ++i) {
            scale_delta += static_cast<double>((*scale)[i]) * features[i];
        }
    }
    const double scale = std::clamp(1.0 + scale_delta, 0.1, 3.0);
    return {bias_adjust, scale};
}

void EvaluateEvoRnn(const evolution::genome::EvoRnn& rnn,
                    std::span<const double> inputs,
                    BrainRuntimeMemoryComponent& runtime,
                    std::span<double> outputs) noexcept {
    const auto* input_weights = rnn.input_weights();
    const auto* recurrent_weights = rnn.recurrent_weights();
    const auto* gate_input_weights = rnn.gate_input_weights();
    const auto* gate_hidden_weights = rnn.gate_hidden_weights();
    const auto* hidden_biases = rnn.hidden_biases();
    const auto* gate_biases = rnn.gate_biases();
    const auto* output_weights = rnn.output_weights();
    const auto* output_biases = rnn.output_biases();
    if (input_weights == nullptr || recurrent_weights == nullptr ||
        gate_input_weights == nullptr || gate_hidden_weights == nullptr ||
        hidden_biases == nullptr || gate_biases == nullptr ||
        output_weights == nullptr || output_biases == nullptr) {
        return;
    }

    const std::size_t hidden_count =
        std::min<std::size_t>(runtime.hidden.size(), std::max<std::uint32_t>(1U, rnn.hidden_count()));
    const std::size_t input_count = std::min<std::size_t>(inputs.size(), rnn.input_count());
    const std::size_t output_count = std::min<std::size_t>(outputs.size(), rnn.output_count());
    if (hidden_count == 0 || output_count == 0) {
        return;
    }
    std::array<double, BrainRuntimeMemoryComponent::kHiddenSize> previous = runtime.hidden;

    for (std::size_t h = 0; h < hidden_count; ++h) {
        double candidate = h < hidden_biases->size() ? hidden_biases->Get(h) : 0.0;
        double gate_raw = h < gate_biases->size() ? gate_biases->Get(h) : -1.0;
        const std::size_t input_row = h * static_cast<std::size_t>(rnn.input_count());
        for (std::size_t i = 0; i < input_count; ++i) {
            if (input_row + i < input_weights->size()) {
                candidate += static_cast<double>(input_weights->Get(input_row + i)) * inputs[i];
            }
            if (input_row + i < gate_input_weights->size()) {
                gate_raw += static_cast<double>(gate_input_weights->Get(input_row + i)) * inputs[i];
            }
        }
        const std::size_t hidden_row = h * static_cast<std::size_t>(rnn.hidden_count());
        for (std::size_t j = 0; j < hidden_count; ++j) {
            if (hidden_row + j < recurrent_weights->size()) {
                candidate += static_cast<double>(recurrent_weights->Get(hidden_row + j)) * previous[j];
            }
            if (hidden_row + j < gate_hidden_weights->size()) {
                gate_raw += static_cast<double>(gate_hidden_weights->Get(hidden_row + j)) * previous[j];
            }
        }
        const double update = Sigmoid(gate_raw);
        const double next = std::tanh(candidate);
        runtime.hidden[h] = std::clamp((1.0 - update) * previous[h] + update * next, -1.0, 1.0);
    }

    const std::size_t output_stride = static_cast<std::size_t>(rnn.input_count() + rnn.hidden_count());
    for (std::size_t out = 0; out < output_count; ++out) {
        double value = out < output_biases->size() ? output_biases->Get(out) : 0.0;
        const std::size_t row = out * output_stride;
        for (std::size_t i = 0; i < input_count; ++i) {
            if (row + i < output_weights->size()) {
                value += static_cast<double>(output_weights->Get(row + i)) * inputs[i];
            }
        }
        const std::size_t hidden_offset = row + static_cast<std::size_t>(rnn.input_count());
        for (std::size_t h = 0; h < hidden_count; ++h) {
            if (hidden_offset + h < output_weights->size()) {
                value += static_cast<double>(output_weights->Get(hidden_offset + h)) * runtime.hidden[h];
            }
        }
        outputs[out] = std::tanh(value);
    }
}


// A selected module carries no registry or system-map access into evaluation.
// Each NEAT runtime belongs to one entity/module; recurrent memory is an owned
// entity-local copy, shared by that entity's modules in their original order.
struct PreparedNeuralModule {
    const evolution::genome::MLP* mlp{nullptr};
    genetics::BrainNeat* neat{nullptr};
    const evolution::genome::EvoRnn* rnn{nullptr};
    std::size_t output_count{0};
    double gate{1.0};
    std::pair<double, double> plasticity{0.0, 1.0};
};

void EvaluatePreparedNeuralModules(
    std::span<const PreparedNeuralModule> modules,
    std::span<const double> inputs,
    std::span<double> outputs,
    BrainRuntimeMemoryComponent* recurrent,
    bool blend_modules,
    std::vector<double>& module_buffer,
    std::vector<double>& module_weights) {
    std::fill(outputs.begin(), outputs.end(), 0.0);
    module_weights.assign(outputs.size(), 0.0);
    for (const auto& module : modules) {
        std::span<double> destination = outputs;
        if (blend_modules) {
            module_buffer.assign(module.output_count, 0.0);
            destination = module_buffer;
        }
        if (module.mlp != nullptr) {
            genetics::BrainMlp::Evaluate(*module.mlp, inputs, destination);
        } else if (module.neat != nullptr) {
            module.neat->evaluate(inputs, destination);
        } else if (module.rnn != nullptr) {
            EvaluateEvoRnn(*module.rnn, inputs, *recurrent, destination);
        }
        if (blend_modules) {
            const std::size_t contribution_count = std::min(outputs.size(), destination.size());
            for (std::size_t out = 0; out < contribution_count; ++out) {
                const double adjusted = (destination[out] + module.plasticity.first) *
                                        module.plasticity.second;
                outputs[out] += module.gate * adjusted;
                module_weights[out] += module.gate;
            }
        }
    }
    if (blend_modules) {
        // Preserve bounded expert mixing and its exact floating-point order.
        for (std::size_t out = 0; out < outputs.size(); ++out) {
            outputs[out] /= std::max(1.0, module_weights[out]);
        }
    }
}

}  // namespace

BrainInferenceSystem::BrainInferenceSystem(genetics::GenomeStorage& storage,
                                             bool enable_hardcoded_foraging) noexcept
    : storage_(storage),
      foraging_scaffold_(enable_hardcoded_foraging ? ForagingScaffoldMode::FullOverride
                                                   : ForagingScaffoldMode::Off) {}

BrainInferenceSystem::BrainInferenceSystem(genetics::GenomeStorage& storage,
                                             bool enable_hardcoded_foraging,
                                             Timing timing) noexcept
    : storage_(storage),
      foraging_scaffold_(enable_hardcoded_foraging ? ForagingScaffoldMode::FullOverride
                                                   : ForagingScaffoldMode::Off),
      timing_(timing) {}

BrainInferenceSystem::BrainInferenceSystem(genetics::GenomeStorage& storage,
                                             ForagingScaffoldMode foraging_scaffold,
                                             Timing timing,
                                             ForagingScaffoldMode water_scaffold,
                                             bool egocentric_locomotion_outputs) noexcept
    : storage_(storage),
      foraging_scaffold_(foraging_scaffold),
      water_scaffold_(water_scaffold),
      egocentric_locomotion_outputs_(egocentric_locomotion_outputs),
      timing_(timing) {}

BrainInferenceSystem::BrainInferenceSystem(genetics::GenomeStorage& storage,
                                             ForagingScaffoldMode foraging_scaffold) noexcept
    : storage_(storage), foraging_scaffold_(foraging_scaffold) {}

void BrainInferenceSystem::tick(SimulationContext& context) {
    const auto timing_begin = std::chrono::steady_clock::now();
    double neural_ms = 0.0;
    double output_ms = 0.0;
    double telemetry_ms = 0.0;
    auto& registry = context.registry();
    auto& world = context.world();
    auto& perception = context.perception();
    auto& decisions = context.decisions();
    auto view = registry.view<BrainComponent,
                              GenomeHandleComponent,
                              MetabolismComponent,
                              KinematicsComponent,
                              TransformComponent,
                              LifecycleComponent>();

    const Terrain* terrain = world.terrain();
    const SoilGrid* soil = world.soil_grid();
    const auto* plant_index = world.plant_spatial_index();
    const double global_density =
        std::clamp(static_cast<double>(registry.storage<entt::entity>().in_use()) / 250.0, 0.0, 1.0);
        const double fixed_dt = context.fixed_dt();

    std::vector<PreparedNeuralModule> prepared_modules;
    // Most entities use a single module; reserve enough for the common cohort
    // up front so preparation never reallocates while walking the registry.
    prepared_modules.reserve(static_cast<std::size_t>(view.size_hint()));
    for (auto entity : view) {
        auto& brain = view.get<BrainComponent>(entity);
        const auto& handle = view.get<GenomeHandleComponent>(entity);
        auto& metabolism = view.get<MetabolismComponent>(entity);
        const auto& kinematics = view.get<KinematicsComponent>(entity);
        const auto& transform = view.get<TransformComponent>(entity);
        auto& lifecycle = view.get<LifecycleComponent>(entity);
        auto* memory = registry.try_get<MemoryComponent>(entity);
        if (memory != nullptr) {
            memory->ticks_since_feed++;
        }

        const bool bucket_cadence_enabled = timing_.interval_ticks > 1;
        if (bucket_cadence_enabled) {
            if (!TemporalBucketer::entity_due(
                    entity, &handle, context.tick_count(), timing_.interval_ticks, timing_.bucket_salt)) {
                if (decisions.try_get(entity) == nullptr) {
                    decisions.get_or_create(entity);
                }
                continue;
            }
        } else {
            brain.accumulator += fixed_dt;
            if (brain.update_interval <= 0.0) {
                brain.update_interval = fixed_dt;
            }
            if (brain.accumulator + 1e-9 < brain.update_interval) {
                if (decisions.try_get(entity) == nullptr) {
                    decisions.get_or_create(entity);
                }
                continue;
            }
        }

        const auto* genome = storage_.get(handle.id);
        if (genome == nullptr) {
            spdlog::warn("BrainInferenceSystem: missing genome id {}", handle.id);
            continue;
        }

        const auto* modules_fb = genome->modules();
        const std::size_t module_count =
            (modules_fb != nullptr && modules_fb->size() > 0)
                ? modules_fb->size()
                : 1;

        const double age_frac =
            lifecycle.max_stage_age > 0.0
                ? std::clamp(lifecycle.age / lifecycle.max_stage_age, 0.0, 1.0)
                : 0.0;

        const double energy_frac =
            std::clamp(SafeDivide(metabolism.energy, std::max(1e-6, metabolism.max_energy), 0.0),
                       0.0,
                       1.0);
        const double hunger_signal = 1.0 - energy_frac;
        const auto* hydration = registry.try_get<HydrationComponent>(entity);
        const double hydration_frac =
            hydration != nullptr ? std::clamp(SafeDivide(hydration->water, std::max(1e-6, hydration->max_water), 1.0),
                                              0.0,
                                              1.0)
                                 : 1.0;
        const double thirst_signal = 1.0 - hydration_frac;
        const double speed_norm = SpeedMagnitudeNormalized(kinematics);
        const auto* health = registry.try_get<HealthComponent>(entity);
        const auto* reproduction_readiness_snapshot =
            registry.try_get<ReproductionReadinessComponent>(entity);
        const double health_frac =
            health != nullptr
                ? std::clamp(SafeDivide(health->health, std::max(1e-6, health->max_health), 1.0), 0.0, 1.0)
                : 1.0;
        double reproduction_readiness = 0.0;
        if (reproduction_readiness_snapshot != nullptr &&
            reproduction_readiness_snapshot->lifecycle_allowed &&
            reproduction_readiness_snapshot->density_allowed &&
            reproduction_readiness_snapshot->timer_ready &&
            reproduction_readiness_snapshot->feeding_ready) {
            reproduction_readiness = reproduction_readiness_snapshot->ready
                                         ? 1.0
                                         : std::clamp(
                                               SafeDivide(
                                                   reproduction_readiness_snapshot->available_energy,
                                                   reproduction_readiness_snapshot->required_energy,
                                                   reproduction_readiness_snapshot->energy_ready ? 1.0 : 0.0),
                                               0.0,
                                               1.0);
        }
        const double fatigue_norm = std::clamp(speed_norm * (0.35 + hunger_signal), 0.0, 1.0);
        const double homeostatic_deviation =
            std::clamp(0.45 * std::abs(0.70 - energy_frac) +
                           0.25 * hunger_signal +
                           0.20 * (1.0 - health_frac) +
                           0.10 * fatigue_norm,
                       0.0,
                       1.0);
        const double slope = ComputeSlopeMagnitude(transform, terrain);
        const double soil_factor = SampleSoilNutrient(transform, soil);
        const double density = global_density;
        const bool on_ground = IsOnGround(transform, terrain);

        std::array<double, kContextFeatureCount> context_features{
            energy_frac,
            age_frac,
            slope,
            soil_factor,
            density,
            on_ground ? 1.0 : 0.0,
        };

        const auto* perception_snap = perception.try_get(entity);
        const bool perception_is_usable =
            perception_snap != nullptr && perception_snap->meta.valid &&
            perception_snap->meta.age_s <= timing_.max_perception_age_s;
        const double contact_count_norm =
            perception_is_usable ? perception_snap->contact_count_norm : 0.0;
        const Vec3 contact_normal =
            perception_is_usable ? perception_snap->contact_normal_sum : Vec3{0.0, 0.0, 0.0};
        const double contact_force_norm =
            perception_is_usable ? perception_snap->contact_force_norm : 0.0;
        const double threat_signal =
            perception_is_usable ? (perception_snap->threat_present ? 1.0 : 0.0) : 0.0;
        const double pursuit_distance_norm =
            perception_is_usable ? perception_snap->pursuit_distance_norm : 0.0;
        const double pursuit_bearing =
            perception_is_usable ? perception_snap->pursuit_bearing : 0.0;

        // Update threat memory when under attack
        if (memory != nullptr) {
            if (const auto* threat = registry.try_get<ThreatComponent>(entity);
                threat != nullptr && threat->attacker_entity != entt::null) {
                const auto* heading = registry.try_get<HeadingComponent>(entity);
                if (heading != nullptr) {
                    memory->last_threat_bearing =
                        WorldToHeadingBearing(heading->forward, threat->threat_direction);
                }
            }
        }

        const std::size_t current_sensor_count = kCoreProprioFeatureCount +
                                                  kContactFeatureCount +
                                                  kThreatFeatureCount +
                                                  kPursuitFeatureCount +
                                                  kVisionRayFeatureSlots +
                                                  kAggregateFeatureCount +
                                                  kMemoryFeatureCount +
                                                  kPatchMemoryFeatureCount +
                                                  kPatchEcologyFeatureCount +
                                                  kEcoInformationalFeatureCount +
                                                  kWaterEcologyFeatureCount +
                                                  kPatchFoodGradientFeatureCount +
                                                  kMateNavigationFeatureCount +
                                                  kDistantFoodFeatureCount +
                                                  kLocomotionFeedbackFeatureCount;
        const std::size_t required_sensor_count =
            brain.input_count >= current_sensor_count
                ? current_sensor_count
                : (brain.input_count >= 154U ? 154U : 150U);
        const std::size_t sensor_count = std::max<std::size_t>(static_cast<std::size_t>(brain.input_count),
                                                                required_sensor_count);
        input_buffer_.assign(sensor_count, 0.0);

        std::size_t cursor = 0;
        auto write_feature = [&](double value) {
            if (cursor < input_buffer_.size()) {
                input_buffer_[cursor] = value;
            }
            ++cursor;
        };

        write_feature(energy_frac);
        write_feature(hunger_signal);
        write_feature(age_frac);
        write_feature(speed_norm);
        write_feature(slope);
        write_feature(soil_factor);
        write_feature(density);
        write_feature(on_ground ? 1.0 : 0.0);
        const auto* locomotion_state = registry.try_get<LocomotionStateComponent>(entity);

        write_feature(contact_count_norm);
        write_feature(std::clamp(contact_normal.x, -1.0, 1.0));
        write_feature(std::clamp(contact_normal.z, -1.0, 1.0));
        write_feature(contact_force_norm);

        write_feature(threat_signal);

        write_feature(pursuit_distance_norm);
        write_feature(pursuit_bearing);

        const auto* tuning = world.evolution_tuning();
        const auto* diet = registry.try_get<DietComponent>(entity);
        const bool plant_is_food = diet != nullptr && diet->type == DietType::Herbivore;
        const bool expose_foraging_inputs =
            plant_is_food && (tuning == nullptr || tuning->enable_food_payoff_sensors);
        if (perception_is_usable) {
            const std::size_t active_rays =
                std::min<std::size_t>(static_cast<std::size_t>(perception_snap->active_ray_count), 16U);
            for (std::size_t ray = 0; ray < 16U; ++ray) {
                if (ray < active_rays) {
                    const std::size_t base = ray * 3U;
                    write_feature(perception_snap->vision_buffer[base + 0U]);
                    write_feature(perception_snap->vision_buffer[base + 1U]);
                    write_feature(perception_snap->vision_buffer[base + 2U]);
                } else {
                    write_feature(1.0);
                    write_feature(0.0);
                    write_feature(0.0);
                }
            }
            // Aggregate perceptual features (heading-relative, easy to learn)
            write_feature(expose_foraging_inputs ? perception_snap->nearest_plant_bearing_rel : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->nearest_plant_dist_norm : 1.0);
            write_feature(expose_foraging_inputs ? perception_snap->plant_ray_fraction : 0.0);
            write_feature(perception_snap->nearest_prey_bearing_rel);
            write_feature(perception_snap->nearest_prey_dist_norm);
            write_feature(perception_snap->prey_ray_fraction);
            write_feature(expose_foraging_inputs ? perception_snap->nearest_easy_food_dist_norm : 1.0);
            write_feature(expose_foraging_inputs ? perception_snap->nearest_easy_food_bearing_rel : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->nearest_high_energy_food_dist_norm : 1.0);
            write_feature(expose_foraging_inputs ? perception_snap->nearest_high_energy_food_bearing_rel : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->nearest_toxic_food_dist_norm : 1.0);
            write_feature(expose_foraging_inputs ? perception_snap->nearest_toxic_food_bearing_rel : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->local_food_toxicity_mean : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->local_food_hardness_mean : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->local_food_energy_mean : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->local_competition_pressure : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->food_payoff_bearing_rel : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->food_payoff_strength : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->nearest_positive_food_dist_norm : 1.0);
            write_feature(expose_foraging_inputs ? perception_snap->positive_food_confidence : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->reachable_food_bearing_rel : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->reachable_food_strength : 0.0);
            write_feature(expose_foraging_inputs ? perception_snap->reachable_food_dist_norm : 1.0);
            write_feature(expose_foraging_inputs ? perception_snap->reachable_food_confidence : 0.0);
            write_feature(perception_snap->memory_local_traffic);
            write_feature(perception_snap->memory_local_grazing);
            write_feature(perception_snap->memory_local_danger);
            write_feature(perception_snap->memory_local_corpse_nutrients);
            write_feature(perception_snap->memory_grazing_contrast);
            write_feature(perception_snap->memory_danger_contrast);
            write_feature(perception_snap->memory_corpse_nutrients_contrast);
            write_feature(perception_snap->memory_danger_gradient_magnitude);
            write_feature(perception_snap->memory_corpse_nutrients_gradient_magnitude);
            write_feature(perception_snap->memory_nearest_grazing_bearing_rel);
            write_feature(perception_snap->memory_nearest_grazing_dist_norm);
            write_feature(perception_snap->memory_nearest_danger_bearing_rel);
            write_feature(perception_snap->memory_nearest_danger_dist_norm);
            write_feature(perception_snap->memory_nearest_corpse_bearing_rel);
            write_feature(perception_snap->memory_nearest_corpse_dist_norm);
        } else {
            // No perception: write neutral values
            for (std::size_t ray = 0; ray < 16U; ++ray) {
                write_feature(1.0);
                write_feature(0.0);
                write_feature(0.0);
            }
            for (std::size_t i = 0; i < kAggregateFeatureCount; ++i) write_feature(0.0);
            for (std::size_t i = 0; i < kEnvironmentalMemoryFeatureCount; ++i) {
                write_feature(0.0);
            }
        }

        // Personal feed/threat history completes the declared 18-feature memory block.
        // Keep it here so every subsequent genome input index is independent of whether
        // the current visual snapshot is usable.
        if (memory != nullptr) {
            write_feature(memory->last_feed_bearing);
            constexpr std::uint32_t kMaxTicks = 1000;
            write_feature(std::clamp(
                static_cast<double>(std::min(memory->ticks_since_feed, kMaxTicks)) /
                    static_cast<double>(kMaxTicks),
                0.0,
                1.0));
            write_feature(memory->last_threat_bearing);
        } else {
            for (std::size_t i = 0; i < kPersonalHistoryFeatureCount; ++i) {
                write_feature(0.0);
            }
        }

        const auto* heading = registry.try_get<HeadingComponent>(entity);
        const auto* patch_memory = registry.try_get<PatchMemoryComponent>(entity);
        const PatchMemorySummary patch_summary =
            SummarizePatchMemory(patch_memory,
                                 transform,
                                 heading,
                                 context.tick_count(),
                                 std::max(1.0, world.forage_radius()));
        for (double feature : patch_summary.features) {
            write_feature(feature);
        }

        PatchFoodGradientSignal patch_food_gradient{};
        PatchGrowthFactors local_patch_sample{};
        EcoPatchId local_patch_id = kInvalidEcoPatchId;
        const bool patch_sensors_enabled = tuning == nullptr || tuning->enable_patch_sensors;
        const bool patch_food_gradient_enabled =
            patch_sensors_enabled && (tuning == nullptr || tuning->enable_patch_food_gradient_sensors);
        if (patch_sensors_enabled &&
            (world.eco_patch_grid() != nullptr && world.eco_patch_grid()->enabled())) {
            const auto* patch_grid = world.eco_patch_grid();
            local_patch_id = patch_grid->patch_at(transform.position);
            constexpr auto kAllPlantGuilds =
                std::numeric_limits<std::uint8_t>::max();
            local_patch_sample = patch_grid->sample(local_patch_id, kAllPlantGuilds);
        }
        if (patch_food_gradient_enabled && perception_is_usable &&
            perception_snap->distant_food_dist_norm < 1.0 &&
            heading != nullptr) {
            patch_food_gradient.target_patch_id = local_patch_id;
            patch_food_gradient.direction = HeadingRelativeDirection(
                heading->forward, perception_snap->distant_food_bearing_rel);
            patch_food_gradient.strength =
                1.0 - perception_snap->distant_food_dist_norm;
            patch_food_gradient.distance_norm =
                perception_snap->distant_food_dist_norm;
            patch_food_gradient.local_opportunity = std::clamp(
                local_patch_sample.total_biomass / 80.0, 0.0, 1.0);
            patch_food_gradient.target_opportunity = std::clamp(
                patch_food_gradient.local_opportunity +
                    patch_food_gradient.strength,
                0.0,
                1.0);
            patch_food_gradient.improvement =
                patch_food_gradient.target_opportunity -
                patch_food_gradient.local_opportunity;
        }
        const double patch_bearing =
            heading != nullptr
                ? WorldToHeadingBearing(heading->forward,
                                        patch_food_gradient.direction)
                : 0.0;
        const double patch_food_gradient_bearing =
            heading != nullptr ? WorldToHeadingBearing(heading->forward, patch_food_gradient.direction) : 0.0;
        double patch_food_gradient_forward = 0.0;
        double patch_food_gradient_lateral = 0.0;
        if (heading != nullptr && patch_food_gradient.strength > 0.0) {
            const Vec3 left{-heading->forward.z, 0.0, heading->forward.x};
            patch_food_gradient_forward = std::clamp(
                patch_food_gradient.strength *
                    (heading->forward.x * patch_food_gradient.direction.x +
                     heading->forward.z * patch_food_gradient.direction.z),
                -1.0,
                1.0);
            patch_food_gradient_lateral = std::clamp(
                patch_food_gradient.strength *
                    (left.x * patch_food_gradient.direction.x + left.z * patch_food_gradient.direction.z),
                -1.0,
                1.0);
        }
        const double capacity_norm = std::clamp(local_patch_sample.total_biomass / 80.0, 0.0, 1.0);
        const double local_patch_grazing =
            std::clamp((local_patch_sample.grazing_short + local_patch_sample.grazing_long) / 6.0, 0.0, 1.0);
        const double local_patch_corpse = std::clamp(local_patch_sample.corpse_nutrients / 6.0, 0.0, 1.0);
        const double local_patch_danger = std::clamp(local_patch_sample.danger / 6.0, 0.0, 1.0);
        const double local_patch_moisture = std::clamp(local_patch_sample.moisture / 2.0, 0.0, 1.0);
        const double local_patch_stage =
            local_patch_id == kInvalidEcoPatchId ? 0.0
                                                 : std::clamp(static_cast<double>(
                                                                  static_cast<std::uint8_t>(local_patch_sample.stage)) /
                                                                  6.0,
                                                              0.0,
                                                              1.0);
        write_feature(capacity_norm);
        write_feature(local_patch_grazing);
        write_feature(local_patch_corpse);
        write_feature(local_patch_danger);
        write_feature(local_patch_moisture);
        write_feature(local_patch_stage);
        write_feature(patch_food_gradient.target_opportunity);
        write_feature(patch_bearing);
        write_feature(patch_food_gradient.distance_norm);
        write_feature(patch_food_gradient.strength);

        const double safe_heading_count =
            perception_is_usable
                ? std::clamp(1.0 - 0.50 * perception_snap->memory_local_danger -
                                 0.50 * perception_snap->threat_present,
                             0.0,
                             1.0)
                : 0.5;
        const double food_entropy =
            perception_is_usable
                ? std::clamp(0.5 * perception_snap->plant_ray_fraction +
                                 0.5 * perception_snap->local_food_energy_mean,
                             0.0,
                             1.0)
                : 0.0;
        const double memory_gradient_diversity =
            perception_is_usable
                ? std::clamp(0.5 * perception_snap->memory_danger_gradient_magnitude +
                                 0.5 * perception_snap->memory_corpse_nutrients_gradient_magnitude,
                             0.0,
                             1.0)
                : 0.0;
        const double empowerment_estimate =
            std::clamp(0.35 * energy_frac +
                           0.25 * safe_heading_count +
                           0.20 * food_entropy +
                           0.20 * (1.0 - patch_summary.best_distance_norm),
                       0.0,
                       1.0);
        const double novelty_proxy =
            std::clamp(1.0 - std::max({patch_summary.features[2],
                                       patch_summary.features[4],
                                       perception_is_usable ? perception_snap->memory_local_traffic : 0.0}),
                       0.0,
                       1.0);
        const double information_gain_proxy =
            std::clamp(0.45 * novelty_proxy +
                           0.35 * memory_gradient_diversity +
                           0.20 * std::abs(patch_summary.features[2] - patch_summary.features[4]),
                       0.0,
                       1.0);
        const double ecological_depletion_cost =
            perception_is_usable
                ? std::clamp(0.60 * perception_snap->memory_local_grazing +
                                 0.40 * std::max(0.0, perception_snap->memory_grazing_contrast),
                             0.0,
                             1.0)
                : 0.0;

        write_feature(empowerment_estimate);
        write_feature(information_gain_proxy);
        write_feature(novelty_proxy);
        write_feature(homeostatic_deviation);
        write_feature(ecological_depletion_cost);
        write_feature(health_frac);
        write_feature(fatigue_norm);
        write_feature(reproduction_readiness);

        double boundary_return_bearing = 0.0;
        double boundary_proximity = 0.0;
        if (const auto* terrain = world.terrain(); terrain != nullptr && heading != nullptr) {
            const double max_x = std::max(0.0, static_cast<double>(terrain->width() - 1) *
                                                   terrain->cell_size());
            const double max_z = std::max(0.0, static_cast<double>(terrain->height_cells() - 1) *
                                                   terrain->cell_size());
            const double margin = std::clamp(std::min(max_x, max_z) * 0.16, 12.0, 36.0);
            const double edge_dist = std::min({transform.position.x,
                                               transform.position.z,
                                               max_x - transform.position.x,
                                               max_z - transform.position.z});
            boundary_proximity = std::clamp((margin - edge_dist) / std::max(1.0, margin), 0.0, 1.0);
            if (boundary_proximity > 0.0) {
                const Vec3 to_center{0.5 * max_x - transform.position.x,
                                     0.0,
                                     0.5 * max_z - transform.position.z};
                const double len_sq = to_center.x * to_center.x + to_center.z * to_center.z;
                if (len_sq > 1e-9) {
                    boundary_return_bearing =
                        boundary_proximity * WorldToHeadingBearing(heading->forward, NormalizePlanar(to_center));
                }
            }
        }
        write_feature(boundary_return_bearing);
        write_feature(boundary_proximity);

        write_feature(hydration_frac);
        write_feature(thirst_signal);
        write_feature(perception_is_usable ? perception_snap->local_water_zone_norm : 1.0);
        write_feature(perception_is_usable ? perception_snap->local_water_depth_norm : 0.0);
        write_feature(perception_is_usable ? perception_snap->shore_distance_norm : 1.0);
        write_feature(perception_is_usable ? perception_snap->water_availability_norm : 0.0);
        write_feature(perception_is_usable ? perception_snap->nearest_drinkable_water_bearing_rel : 0.0);
        write_feature(perception_is_usable ? perception_snap->nearest_drinkable_water_dist_norm : 1.0);
        write_feature(perception_is_usable ? perception_snap->nearest_drinkable_water_confidence : 0.0);
        write_feature(perception_is_usable ? perception_snap->nearest_shoreline_bearing_rel : 0.0);
        write_feature(perception_is_usable ? perception_snap->nearest_shoreline_dist_norm : 1.0);
        write_feature(perception_is_usable ? perception_snap->water_gradient_bearing_rel : 0.0);
        write_feature(perception_is_usable ? perception_snap->water_gradient_magnitude : 0.0);
        write_feature(perception_is_usable ? perception_snap->terrain_slope_bearing_rel : 0.0);
        write_feature(perception_is_usable ? perception_snap->terrain_slope_magnitude : 0.0);

        write_feature(patch_food_gradient_forward);
        write_feature(patch_food_gradient_lateral);
        const double ready_mate_distance =
            perception_is_usable ? perception_snap->nearest_ready_mate_dist_norm : 1.0;
        const double ready_mate_bearing =
            perception_is_usable ? perception_snap->nearest_ready_mate_bearing_rel : 0.0;
        const double ready_mate_approach =
            ready_mate_distance < 1.0
                ? reproduction_readiness *
                      std::sqrt(std::clamp(ready_mate_distance, 0.0, 1.0))
                : 0.0;
        write_feature(ready_mate_approach * std::cos(ready_mate_bearing * kPi));
        write_feature(ready_mate_approach * std::sin(ready_mate_bearing * kPi));
        const double distant_food_distance =
            perception_is_usable ? perception_snap->distant_food_dist_norm : 1.0;
        const double distant_food_bearing =
            perception_is_usable ? perception_snap->distant_food_bearing_rel : 0.0;
        const double distant_food_approach =
            distant_food_distance < 1.0
                ? hunger_signal *
                      std::sqrt(1.0 -
                                std::clamp(distant_food_distance, 0.0, 1.0))
                : 0.0;
        write_feature(distant_food_approach * std::cos(distant_food_bearing * kPi));
        write_feature(distant_food_approach * std::sin(distant_food_bearing * kPi));
        // Locomotion feedback is appended after the legacy distant-food tail.
        const double stuck_signal = locomotion_state == nullptr
                                         ? 0.0
                                         : std::clamp(locomotion_state->stuck_time_s / 2.0, 0.0, 1.0);
        const double path_efficiency = locomotion_state == nullptr
                                           ? 0.0
                                           : std::clamp(locomotion_state->path_efficiency_accum, 0.0, 1.0);
        write_feature(stuck_signal);
        write_feature(path_efficiency);

        const auto neural_begin = std::chrono::steady_clock::now();
        const std::size_t output_count = static_cast<std::size_t>(brain.output_count);
        auto outputs = ensure_output_buffer(output_count);
        std::fill(outputs.begin(), outputs.end(), 0.0);

        gating_buffer_.assign(module_count, 1.0);
        double gate_epsilon = 0.0;
        if (const auto* gating = genome->gating()) {
            gate_epsilon = gating->epsilon();
            const auto* gating_mlp = gating->mlp();
            const std::uint32_t context_size = gating->context_size();
            if (gating_mlp != nullptr && context_size > 0) {
                context_buffer_.assign(context_size, 0.0);
                for (std::size_t i = 0; i < context_buffer_.size() && i < context_features.size();
                     ++i) {
                    context_buffer_[i] = context_features[i];
                }
                gating_buffer_.assign(gating_mlp->output_count(), 0.0);
                genetics::BrainMlp::Evaluate(*gating_mlp,
                                             std::span<const double>(context_buffer_),
                                             std::span<double>(gating_buffer_));
                if (gating_buffer_.size() != module_count) {
                    const std::size_t previous = gating_buffer_.size();
                    gating_buffer_.resize(module_count, 0.0);
                    for (std::size_t i = previous; i < gating_buffer_.size(); ++i) {
                        gating_buffer_[i] = (i < lifecycle.gate_multipliers.size())
                                                ? lifecycle.gate_multipliers[i]
                                                : 1.0;
                    }
                }
                for (std::size_t i = 0; i < gating_buffer_.size(); ++i) {
                    double gate = std::clamp((gating_buffer_[i] + 1.0) * 0.5, 0.0, 1.0);
                    const double stage_multiplier =
                        (i < lifecycle.gate_multipliers.size())
                            ? lifecycle.gate_multipliers[i]
                            : 1.0;
                    gating_buffer_[i] = std::clamp(gate * stage_multiplier, 0.0, 1.0);
                }
            } else {
                for (std::size_t i = 0; i < gating_buffer_.size(); ++i) {
                    const double stage_multiplier =
                        (i < lifecycle.gate_multipliers.size())
                            ? lifecycle.gate_multipliers[i]
                            : 1.0;
                    gating_buffer_[i] = std::clamp(stage_multiplier, 0.0, 1.0);
                }
            }
        } else {
            if (lifecycle.gate_multipliers.size() != module_count) {
                lifecycle.gate_multipliers.assign(module_count, 1.0);
            }
            for (std::size_t i = 0; i < gating_buffer_.size(); ++i) {
                gating_buffer_[i] =
                    (i < lifecycle.gate_multipliers.size()) ? lifecycle.gate_multipliers[i] : 1.0;
            }
        }

        prepared_modules.clear();
        std::optional<BrainRuntimeMemoryComponent> recurrent;
        const bool blend_modules = modules_fb != nullptr && modules_fb->size() > 0;
        const auto prepare_module = [&](evolution::genome::BrainKind kind,
                                         const evolution::genome::MLP* mlp,
                                         const evolution::genome::NEAT* neat,
                                         const evolution::genome::EvoRnn* rnn,
                                         std::uint32_t module_index,
                                         double gate,
                                         const evolution::genome::ModulePlasticity* plasticity) {
            PreparedNeuralModule prepared;
            prepared.gate = gate;
            switch (kind) {
                case evolution::genome::BrainKind::MLP:
                    if (mlp == nullptr) return;
                    prepared.mlp = mlp;
                    prepared.output_count = std::max<std::size_t>(1, mlp->output_count());
                    break;
                case evolution::genome::BrainKind::NEAT:
                    if (neat == nullptr) return;
                    prepared.neat = &fetch_neat_runtime(entity, handle.id, module_index, *neat);
                    prepared.output_count = std::max<std::size_t>(1, neat->output_count());
                    break;
                case evolution::genome::BrainKind::EvoRnn:
                default:
                    if (rnn == nullptr) return;
                    prepared.rnn = rnn;
                    prepared.output_count = std::max<std::size_t>(1, rnn->output_count());
                    if (!recurrent) {
                        recurrent = registry.get_or_emplace<BrainRuntimeMemoryComponent>(entity);
                    }
                    break;
            }
            if (blend_modules) prepared.plasticity = ComputePlasticityAdjust(plasticity, context_features);
            prepared_modules.push_back(prepared);
        };
        if (blend_modules) {
            for (std::size_t idx = 0; idx < modules_fb->size(); ++idx) {
                const auto* module = modules_fb->Get(idx);
                if (module == nullptr) continue;
                const double gate = idx < gating_buffer_.size() ? gating_buffer_[idx] : 1.0;
                if (gate <= gate_epsilon) continue;
                prepare_module(module->kind(), module->mlp(), module->neat(), module->evornn(),
                    static_cast<std::uint32_t>(idx), gate, module->plasticity());
            }
        } else {
            const auto kind = brain.kind == BrainComponent::Kind::MLP
                ? evolution::genome::BrainKind::MLP
                : brain.kind == BrainComponent::Kind::NEAT
                    ? evolution::genome::BrainKind::NEAT : evolution::genome::BrainKind::EvoRnn;
            prepare_module(kind, genome->mlp(), genome->neat(), genome->evornn(), 0, 1.0, nullptr);
        }
        EvaluatePreparedNeuralModules(prepared_modules, input_buffer_, outputs,
            recurrent ? &*recurrent : nullptr, blend_modules, module_buffer_, module_weight_buffer_);
        const bool used_genome_recurrent_core = recurrent.has_value();
        if (recurrent) registry.get<BrainRuntimeMemoryComponent>(entity) = *recurrent;

        const auto neural_end = std::chrono::steady_clock::now();
        neural_ms += std::chrono::duration<double, std::milli>(neural_end - neural_begin).count();
        double impulse_x = 0.0;
        double impulse_z = 0.0;
        bool jump = false;
        bool eat = false;
        bool attack = false;
        double raw_impulse_x = 0.0;
        double raw_impulse_z = 0.0;
        LocomotionCommand raw_locomotion{};
        LocomotionCommand final_locomotion{};
        bool raw_eat = false;
        bool raw_attack = false;
        double foraging_scaffold_strength = 0.0;
        double water_scaffold_strength = 0.0;
        bool foraging_forced_eat = false;
        bool has_option_event = false;
        BrainOptionEventData option_event;

        if (!outputs.empty()) {
            impulse_x = std::clamp(SafeFinite(outputs[0]), -kImpulseClamp, kImpulseClamp);
        }
        if (outputs.size() > 1) {
            impulse_z = std::clamp(SafeFinite(outputs[1]), -kImpulseClamp, kImpulseClamp);
        }
        if (outputs.size() > 2) {
            jump = SafeFinite(outputs[2]) > 0.5;
        }
        if (outputs.size() > 3) {
            eat = SafeFinite(outputs[3]) > 0.5;
        }
        if (outputs.size() > 4) {
            attack = SafeFinite(outputs[4]) > 0.5;
        }
        if (egocentric_locomotion_outputs_) {
            if (const auto* heading_for_command = registry.try_get<HeadingComponent>(entity)) {
                const Vec3 left{-heading_for_command->forward.z, 0.0, heading_for_command->forward.x};
                const double local_forward = impulse_x;
                const double local_lateral = impulse_z;
                impulse_x = std::clamp(heading_for_command->forward.x * local_forward + left.x * local_lateral,
                                       -kImpulseClamp,
                                       kImpulseClamp);
                impulse_z = std::clamp(heading_for_command->forward.z * local_forward + left.z * local_lateral,
                                       -kImpulseClamp,
                                       kImpulseClamp);
            }
        }
        raw_impulse_x = impulse_x;
        raw_impulse_z = impulse_z;
        if (const auto* heading_for_command = registry.try_get<HeadingComponent>(entity)) {
            raw_locomotion = CommandFromWorldImpulse(heading_for_command->forward, raw_impulse_x, raw_impulse_z);
        }
        raw_eat = eat;
        raw_attack = attack;
        ActionSource eat_source = ActionSource::Brain;
        ActionSource move_source = ActionSource::Brain;

        double forage_option = outputs.size() > 5 ? Sigmoid(SafeFinite(outputs[5])) : 0.0;
        double leave_option = outputs.size() > 6 ? Sigmoid(SafeFinite(outputs[6])) : 0.0;
        double travel_option = outputs.size() > 7 ? Sigmoid(SafeFinite(outputs[7])) : 0.0;
        double avoid_option = outputs.size() > 8 ? Sigmoid(SafeFinite(outputs[8])) : 0.0;
        double explore_option = outputs.size() > 9 ? Sigmoid(SafeFinite(outputs[9])) : 0.0;
        if (auto* runtime_memory = registry.try_get<BrainRuntimeMemoryComponent>(entity)) {
            for (std::size_t i = 0; i < runtime_memory->hidden.size(); ++i) {
                if (!used_genome_recurrent_core) {
                    const double input_signal =
                        input_buffer_.empty() ? 0.0 : input_buffer_[i % input_buffer_.size()];
                    const double output_signal =
                        outputs.empty() ? 0.0 : outputs[i % outputs.size()];
                    const double candidate =
                        std::tanh(0.55 * runtime_memory->hidden[i] + 0.30 * input_signal + 0.15 * output_signal);
                    runtime_memory->hidden[i] =
                        std::clamp(0.92 * runtime_memory->hidden[i] + 0.08 * candidate, -1.0, 1.0);
                }
            }
            forage_option = std::clamp(forage_option + 0.06 * runtime_memory->hidden[0], 0.0, 1.0);
            leave_option = std::clamp(leave_option + 0.08 * runtime_memory->hidden[1], 0.0, 1.0);
            travel_option = std::clamp(travel_option + 0.08 * runtime_memory->hidden[2], 0.0, 1.0);
            avoid_option = std::clamp(avoid_option + 0.08 * runtime_memory->hidden[3], 0.0, 1.0);
            explore_option = std::clamp(explore_option + 0.06 * runtime_memory->hidden[4], 0.0, 1.0);
        }

        if (auto* option_state = registry.try_get<BrainOptionStateComponent>(entity)) {
            const BrainOption old_option = option_state->current;
            const double old_age_s = option_state->age_s;
            option_state->forage_here = forage_option;
            option_state->leave_patch = leave_option;
            option_state->travel_to_memory = travel_option;
            option_state->avoid_danger = avoid_option;
            option_state->explore = explore_option;
            option_state->age_s += brain.update_interval > 0.0 ? brain.update_interval : fixed_dt;

            std::array<std::pair<BrainOption, double>, 5> candidates{{
                {BrainOption::ForageHere, forage_option},
                {BrainOption::LeavePatch, leave_option},
                {BrainOption::TravelToMemory, travel_option},
                {BrainOption::AvoidDanger, avoid_option},
                {BrainOption::Explore, explore_option},
            }};
            auto best_it = std::max_element(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
                return a.second < b.second;
            });
            const bool old_enough = option_state->age_s >= 0.8;
            const bool stale = option_state->age_s >= 6.4;
            const double previous_strength = option_state->strength;
            if (best_it != candidates.end() &&
                (stale || (old_enough && best_it->second > option_state->strength + 0.08))) {
                option_state->current = best_it->first;
                option_state->strength = best_it->second;
                option_state->age_s = 0.0;
                if (old_option != option_state->current) {
                    has_option_event = true;
                    option_event.entity_id = static_cast<std::uint32_t>(entity);
                    option_event.old_option = static_cast<std::uint8_t>(old_option);
                    option_event.new_option = static_cast<std::uint8_t>(option_state->current);
                    option_event.option_age_s = static_cast<float>(old_age_s);
                    option_event.option_strength = static_cast<float>(option_state->strength);
                    option_event.option_margin = static_cast<float>(best_it->second - previous_strength);
                    option_event.patch_id =
                        patch_memory != nullptr ? patch_memory->current_patch_id : PlantComponent::kNoPatch;
                    option_event.energy_frac =
                        static_cast<float>(metabolism.energy / std::max(1.0, metabolism.max_energy));
                    option_event.hunger = static_cast<float>(hunger_signal);
                    option_event.local_grazing =
                        static_cast<float>(perception_is_usable ? perception_snap->memory_local_grazing : 0.0);
                    option_event.local_danger =
                        static_cast<float>(perception_is_usable ? perception_snap->memory_local_danger : 0.0);
                    option_event.local_food_density =
                        static_cast<float>(perception_is_usable ? perception_snap->local_food_energy_mean : 0.0);
                    option_event.reason_code = stale ? 1U : 2U;
                }
            } else {
                for (const auto& candidate : candidates) {
                    if (candidate.first == option_state->current) {
                        option_state->strength =
                            std::clamp(0.85 * option_state->strength + 0.15 * candidate.second, 0.0, 1.0);
                        break;
                    }
                }
            }
        }

        const auto positive_option_drive = [](double probability) noexcept {
            // Option outputs are sigmoid probabilities for telemetry and persistence.
            // Actuation is centered at the neutral 0.5 value so a zero-output
            // controller can suppress every macro action.
            return std::clamp(2.0 * probability - 1.0, 0.0, 1.0);
        };
        const double travel_drive = positive_option_drive(travel_option);
        const double leave_drive = positive_option_drive(leave_option);
        const double explore_drive = positive_option_drive(explore_option);

        if (heading != nullptr) {
            if (patch_summary.best_patch_id != PlantComponent::kNoPatch && hunger_signal > 0.12) {
                const double travel_strength = 0.22 * travel_drive * hunger_signal *
                                               (1.0 - 0.65 * patch_summary.best_distance_norm);
                impulse_x = std::clamp(impulse_x + patch_summary.best_dir.x * travel_strength,
                                       -kImpulseClamp,
                                       kImpulseClamp);
                impulse_z = std::clamp(impulse_z + patch_summary.best_dir.z * travel_strength,
                                       -kImpulseClamp,
                                       kImpulseClamp);
                if (travel_strength > 1e-9) {
                    move_source = ActionSource::MotorBlend;
                }
            }
            if (patch_memory != nullptr &&
                patch_memory->current_patch_id != PlantComponent::kNoPatch &&
                (patch_summary.features[5] > 0.18 || patch_summary.features[4] < 0.08)) {
                const double leave_strength =
                    0.20 * leave_drive * std::max(hunger_signal, patch_summary.features[5]);
                impulse_x = std::clamp(impulse_x - patch_summary.current_dir.x * leave_strength,
                                       -kImpulseClamp,
                                       kImpulseClamp);
                impulse_z = std::clamp(impulse_z - patch_summary.current_dir.z * leave_strength,
                                       -kImpulseClamp,
                                       kImpulseClamp);
                if (leave_strength > 1e-9) {
                    move_source = ActionSource::MotorBlend;
                }
            }
            if (explore_drive > 0.10) {
                const double phase = static_cast<double>(
                    (static_cast<std::uint32_t>(entity) * 747796405U +
                     context.tick_count() * 2891336453U) & 0xFFFFU) *
                                     (2.0 * M_PI / 65536.0);
                const double lateral = std::sin(phase);
                const Vec3 right{heading->forward.z, 0.0, -heading->forward.x};
                const double explore_strength = 0.10 * explore_drive * (0.35 + hunger_signal);
                impulse_x = std::clamp(impulse_x + right.x * lateral * explore_strength,
                                       -kImpulseClamp,
                                       kImpulseClamp);
                impulse_z = std::clamp(impulse_z + right.z * lateral * explore_strength,
                                       -kImpulseClamp,
                                       kImpulseClamp);
                if (explore_strength > 1e-9) {
                    move_source = ActionSource::MotorBlend;
                }
            }
            if (foraging_scaffold_ != ForagingScaffoldMode::Off &&
                foraging_scaffold_ != ForagingScaffoldMode::InputOnly &&
                forage_option > 0.55 && hunger_signal > kForagingReflexHungerFloor && perception_is_usable &&
                (perception_snap->reachable_food_confidence > 0.05 ||
                 perception_snap->nearest_plant_dist_norm < 0.20)) {
                if (!raw_eat) {
                    eat_source = ActionSource::ForagingReflex;
                }
                eat = true;
            }
            if (foraging_scaffold_ != ForagingScaffoldMode::Off &&
                foraging_scaffold_ != ForagingScaffoldMode::InputOnly &&
                patch_food_gradient.target_patch_id != kInvalidEcoPatchId &&
                hunger_signal > 0.10) {
                const auto* strategy = registry.try_get<PatchStrategyTraitsComponent>(entity);
                const double recovery_sense =
                    strategy != nullptr ? std::clamp(strategy->recovery_gradient_sensitivity, 0.10, 2.25) : 1.0;
                const double danger_avoid =
                    strategy != nullptr ? std::clamp(strategy->danger_avoidance_bias, 0.10, 2.25) : 1.0;
                const double corpse_pull =
                    strategy != nullptr ? std::clamp(strategy->corpse_bloom_attraction, 0.10, 2.25) : 1.0;
                const double patch_drive = std::clamp(
                    hunger_signal *
                        (0.12 * recovery_sense *
                             patch_food_gradient.target_opportunity +
                         0.06 * corpse_pull * local_patch_corpse -
                         0.10 * danger_avoid * local_patch_danger) *
                        patch_food_gradient.strength,
                    -0.18,
                    0.18);
                impulse_x = std::clamp(impulse_x +
                                           patch_food_gradient.direction.x *
                                               patch_drive,
                                       -kImpulseClamp,
                                       kImpulseClamp);
                impulse_z = std::clamp(impulse_z +
                                           patch_food_gradient.direction.z *
                                               patch_drive,
                                       -kImpulseClamp,
                                       kImpulseClamp);
                if (std::abs(patch_drive) > 1e-9) {
                    move_source = ActionSource::ScaffoldSteer;
                }
            }
        }

        if (foraging_scaffold_ != ForagingScaffoldMode::Off &&
            foraging_scaffold_ != ForagingScaffoldMode::InputOnly &&
            hunger_signal > kOverrideForceEatHungerFloor && plant_index != nullptr) {
            const auto* diet = registry.try_get<DietComponent>(entity);
            if (diet != nullptr && diet->type == DietType::Herbivore) {
                entt::entity nearest_plant = entt::null;
                double nearest_dist_sq = std::numeric_limits<double>::max();
                const double forage_radius = world.forage_radius();
                plant_index->for_each_in_radius(
                    registry,
                    transform.position,
                    forage_radius,
                    [&](entt::entity plant_entity, double dist_sq) {
                        if (dist_sq < nearest_dist_sq) {
                            nearest_dist_sq = dist_sq;
                            nearest_plant = plant_entity;
                        }
                    });

                if (nearest_plant != entt::null) {
                    const auto* plant_transform = registry.try_get<TransformComponent>(nearest_plant);
                    if (plant_transform != nullptr) {
                        const Vec3 delta = plant_transform->position - transform.position;
                        const double len_sq = delta.x * delta.x + delta.z * delta.z;
                        if (len_sq > 1e-9) {
                            const double inv_len = 1.0 / std::sqrt(len_sq);
                            const double target_x = delta.x * inv_len;
                            const double target_z = delta.z * inv_len;
                            const double kSteerBlend =
                                foraging_scaffold_ == ForagingScaffoldMode::SoftHint ? 0.28 : 0.7;
                            foraging_scaffold_strength = kSteerBlend;
                            impulse_x = std::clamp(impulse_x * (1.0 - kSteerBlend) + target_x * kSteerBlend,
                                                   -kImpulseClamp,
                                                   kImpulseClamp);
                            impulse_z = std::clamp(impulse_z * (1.0 - kSteerBlend) + target_z * kSteerBlend,
                                                   -kImpulseClamp,
                                                   kImpulseClamp);
                            move_source = ActionSource::ScaffoldSteer;
                            if (foraging_scaffold_ == ForagingScaffoldMode::FullOverride) {
                                eat = true;
                                foraging_forced_eat = true;
                                if (!raw_eat) {
                                    eat_source = ActionSource::ScaffoldForcedEat;
                                }
                            }
                        }
                    }
                }
            }
        }

        if (water_scaffold_ != ForagingScaffoldMode::Off &&
            water_scaffold_ != ForagingScaffoldMode::InputOnly &&
            thirst_signal > 0.15 && perception_is_usable && heading != nullptr &&
            perception_snap->nearest_drinkable_water_confidence > 0.0) {
            const Vec3 toward_water =
                HeadingRelativeDirection(heading->forward, perception_snap->nearest_drinkable_water_bearing_rel);
            const double blend = water_scaffold_ == ForagingScaffoldMode::SoftHint ? 0.30 : 0.35;
            const double distance_pressure = perception_snap->nearest_drinkable_water_dist_norm;
            const double strength = blend * std::clamp(0.55 * thirst_signal + 0.45 * distance_pressure, 0.0, 1.0);
            water_scaffold_strength = strength;
            impulse_x = std::clamp(impulse_x * (1.0 - strength) + toward_water.x * strength,
                                   -kImpulseClamp,
                                   kImpulseClamp);
            impulse_z = std::clamp(impulse_z * (1.0 - strength) + toward_water.z * strength,
                                   -kImpulseClamp,
                                   kImpulseClamp);
            move_source = ActionSource::WaterScaffold;
        }

        if (perception_is_usable) {
            if (const auto* ecological_memory = world.ecological_memory();
                ecological_memory != nullptr && ecological_memory->enabled()) {
                const double influence =
                    std::clamp(ecological_memory->config().behavior_influence, 0.0, 4.0);
                const auto* heading = registry.try_get<HeadingComponent>(entity);
                if (influence > 0.0 && heading != nullptr) {
                    double danger_influence = influence;
                    double corpse_influence = influence;
                    double grazing_influence = influence;
                    double memory_gradient_following = 1.0;
                    double exploration_when_memory_flat = 1.0;
                    if (ecological_memory->config().heritable_behavior_influence) {
                        if (const auto* ecology = registry.try_get<EcologicalTraitComponent>(entity)) {
                            danger_influence *= std::clamp(ecology->danger_memory_sensitivity, 0.10, 2.25);
                            corpse_influence *= std::clamp(ecology->corpse_nutrient_attraction, 0.10, 2.25);
                            grazing_influence *= std::clamp(ecology->grazing_memory_avoidance, 0.10, 2.25);
                            memory_gradient_following =
                                std::clamp(ecology->memory_gradient_following, 0.10, 2.25);
                            exploration_when_memory_flat =
                                std::clamp(ecology->exploration_when_memory_flat, 0.10, 2.25);
                        }
                    }
                    const double danger_proximity = 1.0 - perception_snap->memory_nearest_danger_dist_norm;
                    const double localized_danger =
                        std::clamp(0.25 * perception_snap->memory_local_danger +
                                       0.50 * std::max(0.0, perception_snap->memory_danger_contrast) +
                                       0.25 * danger_proximity *
                                           (0.5 + perception_snap->memory_danger_gradient_magnitude),
                                   0.0,
                                   1.0);
                    const double danger_strength =
                        danger_influence * memory_gradient_following * localized_danger;
                    if (danger_strength > 1e-6) {
                        const Vec3 toward_danger =
                            HeadingRelativeDirection(heading->forward,
                                                     perception_snap->memory_nearest_danger_bearing_rel);
                        impulse_x = std::clamp(impulse_x - toward_danger.x * danger_strength,
                                               -kImpulseClamp,
                                               kImpulseClamp);
                        impulse_z = std::clamp(impulse_z - toward_danger.z * danger_strength,
                                               -kImpulseClamp,
                                               kImpulseClamp);
                        move_source = ActionSource::MotorBlend;
                    }

                    const auto* diet = registry.try_get<DietComponent>(entity);
                    if (diet != nullptr && diet->type == DietType::Herbivore && hunger_signal > 0.15) {
                        const double grazing_proximity =
                            1.0 - perception_snap->memory_nearest_grazing_dist_norm;
                        const double depleted_patch_signal =
                            std::clamp(0.35 * perception_snap->memory_local_grazing +
                                           0.45 * std::max(0.0, perception_snap->memory_grazing_contrast) +
                                           0.20 * grazing_proximity,
                                       0.0,
                                       1.0);
                        const double grazing_strength =
                            0.55 * grazing_influence * memory_gradient_following *
                            hunger_signal * depleted_patch_signal;
                        if (grazing_strength > 1e-6) {
                            const Vec3 toward_grazed =
                                HeadingRelativeDirection(heading->forward,
                                                         perception_snap->memory_nearest_grazing_bearing_rel);
                            impulse_x = std::clamp(impulse_x - toward_grazed.x * grazing_strength,
                                                   -kImpulseClamp,
                                                   kImpulseClamp);
                            impulse_z = std::clamp(impulse_z - toward_grazed.z * grazing_strength,
                                                   -kImpulseClamp,
                                                   kImpulseClamp);
                            move_source = ActionSource::MotorBlend;
                        }
                        const double corpse_proximity =
                            1.0 - perception_snap->memory_nearest_corpse_dist_norm;
                        const double localized_corpse =
                            std::clamp(0.25 * perception_snap->memory_local_corpse_nutrients +
                                           0.50 * std::max(0.0, perception_snap->memory_corpse_nutrients_contrast) +
                                           0.25 * corpse_proximity *
                                               (0.5 + perception_snap->memory_corpse_nutrients_gradient_magnitude),
                                       0.0,
                                       1.0);
                        const double corpse_strength =
                            0.45 * corpse_influence * memory_gradient_following *
                            hunger_signal * localized_corpse;
                        if (corpse_strength > 1e-6) {
                            const Vec3 toward_corpse =
                                HeadingRelativeDirection(heading->forward,
                                                         perception_snap->memory_nearest_corpse_bearing_rel);
                            impulse_x = std::clamp(impulse_x + toward_corpse.x * corpse_strength,
                                                   -kImpulseClamp,
                                                   kImpulseClamp);
                            impulse_z = std::clamp(impulse_z + toward_corpse.z * corpse_strength,
                                                   -kImpulseClamp,
                                                   kImpulseClamp);
                            move_source = ActionSource::MotorBlend;
                        }

                        const double memory_activity =
                            std::max({perception_snap->memory_local_traffic,
                                      perception_snap->memory_local_grazing,
                                      perception_snap->memory_local_danger,
                                      perception_snap->memory_local_corpse_nutrients});
                        if (memory_activity < 0.04 && hunger_signal > 0.35) {
                            const double explore_strength =
                                0.08 * influence * exploration_when_memory_flat * hunger_signal;
                            const double lateral = std::sin(static_cast<double>(
                                (static_cast<std::uint32_t>(entity) * 1103515245U +
                                 context.tick_count() * 2654435761U) & 0xFFFFU) *
                                                           (2.0 * M_PI / 65536.0));
                            const Vec3 right{heading->forward.z, 0.0, -heading->forward.x};
                            impulse_x = std::clamp(impulse_x + right.x * lateral * explore_strength,
                                                   -kImpulseClamp,
                                                   kImpulseClamp);
                            impulse_z = std::clamp(impulse_z + right.z * lateral * explore_strength,
                                                   -kImpulseClamp,
                                                   kImpulseClamp);
                            move_source = ActionSource::MotorBlend;
                        }
                    }
                }
            }
        }

        if (const auto* heading_for_command = registry.try_get<HeadingComponent>(entity)) {
            final_locomotion = CommandFromWorldImpulse(heading_for_command->forward, impulse_x, impulse_z);
        }

        auto& decision = decisions.get_or_create(entity);
        decision.impulse_x = impulse_x;
        decision.impulse_z = impulse_z;
        decision.turn = final_locomotion.turn;
        decision.throttle = final_locomotion.throttle;
        decision.brake = final_locomotion.brake;
        decision.strafe = final_locomotion.strafe;
        decision.desired_speed = final_locomotion.desired_speed;
        decision.jump = jump;
        decision.eat = eat;
        if (auto* feeding_intent = registry.try_get<FeedingIntent>(entity)) {
            feeding_intent->food_drive = std::clamp(hunger_signal * 0.7 + thirst_signal * 0.2 +
                                                        (1.0 - health_frac) * 0.1, 0.0, 1.0);
            feeding_intent->risk_tolerance = std::clamp(health_frac * (1.0 - fatigue_norm), 0.0, 1.0);
            feeding_intent->exploration = std::clamp(0.5 + 0.35 * (1.0 - energy_frac), 0.0, 1.0);
            feeding_intent->bite_effort = std::clamp(0.35 + 0.5 * health_frac, 0.0, 1.0);
            feeding_intent->interaction_rate = std::clamp(0.5 + feeding_intent->food_drive, 0.1, 1.5);
        }
        decision.attack = attack;
        decision.eat_source = eat_source;
        decision.move_source = move_source;
        decision.fresh_this_tick = true;
        decision.valid = true;
        decision.last_update_tick = context.tick_count();
        decision.age_s = 0.0;
        decision.meta.valid = true;
        decision.meta.fresh_this_tick = true;
        decision.meta.last_update_tick = context.tick_count();
        decision.meta.age_s = 0.0;

        if (auto* debug_actuation = registry.try_get<ActuationComponent>(entity)) {
            debug_actuation->impulse_x = impulse_x;
            debug_actuation->impulse_z = impulse_z;
            debug_actuation->turn = final_locomotion.turn;
            debug_actuation->throttle = final_locomotion.throttle;
            debug_actuation->brake = final_locomotion.brake;
            debug_actuation->strafe = final_locomotion.strafe;
            debug_actuation->desired_speed = final_locomotion.desired_speed;
            debug_actuation->jump = jump;
            debug_actuation->eat = eat;
            debug_actuation->attack = attack;
            debug_actuation->eat_source = eat_source;
            debug_actuation->move_source = move_source;
            debug_actuation->update_skip = 0;
        }

        BrainPredictionSampleData prediction_sample;
        bool has_prediction_sample = false;
        double hidden_state_norm = 0.0;
        double hidden_state_hash0 = 0.0;
        double hidden_state_hash1 = 0.0;
        if (const auto* runtime_memory = registry.try_get<BrainRuntimeMemoryComponent>(entity)) {
            double hidden_sq = 0.0;
            std::size_t hidden_index = 0;
            for (const double value : runtime_memory->hidden) {
                hidden_sq += value * value;
                const double w0 = static_cast<double>((hidden_index * 37U + 17U) % 29U) / 14.0 - 1.0;
                const double w1 = static_cast<double>((hidden_index * 53U + 11U) % 31U) / 15.0 - 1.0;
                hidden_state_hash0 += value * w0;
                hidden_state_hash1 += value * w1;
                ++hidden_index;
            }
            hidden_state_norm = std::sqrt(hidden_sq / static_cast<double>(runtime_memory->hidden.size()));
            hidden_state_hash0 = std::clamp(hidden_state_hash0 / 4.0, -1.0, 1.0);
            hidden_state_hash1 = std::clamp(hidden_state_hash1 / 4.0, -1.0, 1.0);
        }
        const double local_plant_density =
            perception_is_usable ? std::clamp(perception_snap->local_food_energy_mean, 0.0, 1.0) : 0.0;
        const double current_patch_value =
            std::clamp(0.65 * patch_summary.features[4] + 0.35 * local_plant_density, 0.0, 1.0);
        if (auto* prediction_memory = registry.try_get<BrainPredictionMemoryComponent>(entity)) {
            if (prediction_memory->has_pending && prediction_memory->due_tick <= context.tick_count()) {
                const double actual_energy = energy_frac;
                const double actual_food_gain =
                    std::clamp(SafeDivide(metabolism.energy - prediction_memory->baseline_energy,
                                          std::max(1.0, metabolism.max_energy),
                                          0.0),
                               0.0,
                               1.0);
                const double actual_hazard =
                    std::clamp(prediction_memory->baseline_damage - health_frac, 0.0, 1.0);
                const double actual_patch_value = current_patch_value;
                const double actual_local_plant_density = local_plant_density;
                const double actual_alive = 1.0;
                const std::array<std::pair<double, double>, 6> pairs{{
                    {prediction_memory->predicted_food_gain, actual_food_gain},
                    {prediction_memory->predicted_hazard, actual_hazard},
                    {prediction_memory->predicted_energy, actual_energy},
                    {prediction_memory->predicted_patch_value, actual_patch_value},
                    {prediction_memory->predicted_local_plant_density, actual_local_plant_density},
                    {prediction_memory->predicted_alive, actual_alive},
                }};
                double abs_error = 0.0;
                double squared_error = 0.0;
                for (const auto& [predicted, actual] : pairs) {
                    const double delta = predicted - actual;
                    abs_error += std::abs(delta);
                    squared_error += delta * delta;
                }

                prediction_sample.entity_id = static_cast<std::uint32_t>(entity);
                prediction_sample.genome_id = handle.id;
                prediction_sample.patch_id =
                    patch_memory != nullptr ? patch_memory->current_patch_id : PlantComponent::kNoPatch;
                prediction_sample.energy_frac = static_cast<float>(energy_frac);
                prediction_sample.hunger = static_cast<float>(hunger_signal);
                prediction_sample.hidden_state_norm = static_cast<float>(hidden_state_norm);
                prediction_sample.hidden_state_hash0 = static_cast<float>(hidden_state_hash0);
                prediction_sample.hidden_state_hash1 = static_cast<float>(hidden_state_hash1);
                prediction_sample.pred_food_gain_32 = static_cast<float>(prediction_memory->predicted_food_gain);
                prediction_sample.actual_food_gain_32 = static_cast<float>(actual_food_gain);
                prediction_sample.pred_hazard_32 = static_cast<float>(prediction_memory->predicted_hazard);
                prediction_sample.actual_hazard_32 = static_cast<float>(actual_hazard);
                prediction_sample.pred_energy_32 = static_cast<float>(prediction_memory->predicted_energy);
                prediction_sample.actual_energy_32 = static_cast<float>(actual_energy);
                prediction_sample.pred_patch_value_256 =
                    static_cast<float>(prediction_memory->predicted_patch_value);
                prediction_sample.actual_patch_value_256 = static_cast<float>(actual_patch_value);
                prediction_sample.pred_local_plant_density_256 =
                    static_cast<float>(prediction_memory->predicted_local_plant_density);
                prediction_sample.actual_local_plant_density_256 = static_cast<float>(actual_local_plant_density);
                prediction_sample.pred_alive_256 = static_cast<float>(prediction_memory->predicted_alive);
                prediction_sample.actual_alive_256 = static_cast<float>(actual_alive);
                prediction_sample.abs_error_sum = static_cast<float>(abs_error);
                prediction_sample.squared_error_sum = static_cast<float>(squared_error);
                prediction_sample.empowerment_estimate = static_cast<float>(empowerment_estimate);
                prediction_sample.information_gain_proxy = static_cast<float>(information_gain_proxy);
                prediction_sample.homeostatic_deviation = static_cast<float>(homeostatic_deviation);
                has_prediction_sample = true;
            }

            if (!prediction_memory->has_pending || prediction_memory->due_tick <= context.tick_count()) {
                prediction_memory->has_pending = true;
                prediction_memory->predicted_tick = context.tick_count();
                prediction_memory->due_tick = context.tick_count() + 32U;
                prediction_memory->predicted_food_gain =
                    outputs.size() > 10 ? Sigmoid(SafeFinite(outputs[10])) : std::clamp(0.5 * hunger_signal, 0.0, 1.0);
                prediction_memory->predicted_hazard =
                    outputs.size() > 11 ? Sigmoid(SafeFinite(outputs[11])) : std::clamp(threat_signal, 0.0, 1.0);
                prediction_memory->predicted_energy =
                    outputs.size() > 12 ? Sigmoid(SafeFinite(outputs[12])) : energy_frac;
                prediction_memory->predicted_patch_value =
                    outputs.size() > 13 ? Sigmoid(SafeFinite(outputs[13])) : current_patch_value;
                prediction_memory->predicted_local_plant_density =
                    outputs.size() > 14 ? Sigmoid(SafeFinite(outputs[14])) : local_plant_density;
                prediction_memory->predicted_alive =
                    outputs.size() > 15 ? Sigmoid(SafeFinite(outputs[15])) : 1.0;
                prediction_memory->baseline_energy = metabolism.energy;
                prediction_memory->baseline_damage = health_frac;
                prediction_memory->baseline_patch_value = current_patch_value;
                prediction_memory->baseline_local_plant_density = local_plant_density;
            }
        }

        const auto telemetry_begin = std::chrono::steady_clock::now();
        output_ms += std::chrono::duration<double, std::milli>(telemetry_begin - neural_end).count();
        if (auto* telemetry = world.telemetry_system(); telemetry != nullptr) {
            if (has_prediction_sample) {
                if (const auto* species_index = world.species_index_system(); species_index != nullptr) {
                    prediction_sample.species_id = species_index->get_species(handle.id);
                }
                telemetry->emit_brain_prediction_sample(context.simulation_time(), prediction_sample);
            }

            BrainOutputData bd;
            bd.entity_id = static_cast<std::uint32_t>(entity);
            bd.brain_kind = static_cast<std::uint8_t>(brain.kind);
            bd.module_count = static_cast<std::uint16_t>(std::min<std::size_t>(
                module_count, std::numeric_limits<std::uint16_t>::max()));
            bd.raw_impulse_x = static_cast<float>(raw_impulse_x);
            bd.raw_impulse_z = static_cast<float>(raw_impulse_z);
            bd.impulse_x = static_cast<float>(impulse_x);
            bd.impulse_z = static_cast<float>(impulse_z);
            bd.raw_turn = static_cast<float>(raw_locomotion.turn);
            bd.raw_throttle = static_cast<float>(raw_locomotion.throttle);
            bd.raw_brake = static_cast<float>(raw_locomotion.brake);
            bd.raw_strafe = static_cast<float>(raw_locomotion.strafe);
            bd.final_turn = static_cast<float>(final_locomotion.turn);
            bd.final_throttle = static_cast<float>(final_locomotion.throttle);
            bd.final_brake = static_cast<float>(final_locomotion.brake);
            bd.final_strafe = static_cast<float>(final_locomotion.strafe);
            bd.desired_speed = static_cast<float>(final_locomotion.desired_speed);
            bd.jump = jump;
            bd.raw_eat = raw_eat;
            bd.eat = eat;
            bd.eat_source = static_cast<std::uint8_t>(eat_source);
            bd.move_source = static_cast<std::uint8_t>(move_source);
            bd.raw_attack = raw_attack;
            bd.attack = attack;
            bd.forage_option = static_cast<float>(forage_option);
            bd.leave_patch_option = static_cast<float>(leave_option);
            bd.travel_to_memory_option = static_cast<float>(travel_option);
            bd.avoid_danger_option = static_cast<float>(avoid_option);
            bd.explore_option = static_cast<float>(explore_option);
            if (const auto* option_state = registry.try_get<BrainOptionStateComponent>(entity)) {
                bd.current_option = static_cast<std::uint8_t>(option_state->current);
                bd.option_age_s = static_cast<float>(option_state->age_s);
                bd.option_strength = static_cast<float>(option_state->strength);
            }
            bd.foraging_scaffold_strength = static_cast<float>(foraging_scaffold_strength);
            bd.foraging_forced_eat = foraging_forced_eat;
            bd.water_scaffold_strength = static_cast<float>(water_scaffold_strength);
            bd.current_patch_id = patch_memory != nullptr ? patch_memory->current_patch_id : PlantComponent::kNoPatch;
            bd.best_patch_id = patch_summary.best_patch_id;
            bd.best_patch_score = static_cast<float>(patch_summary.best_score);
            const double food_bearing =
                perception_is_usable ? perception_snap->food_payoff_bearing_rel : 0.0;
            const double movement_bearing =
                heading != nullptr ? WorldToHeadingBearing(heading->forward, Vec3{impulse_x, 0.0, impulse_z}) : 0.0;
            const double food_bearing_error =
                perception_is_usable && perception_snap->positive_food_confidence > 0.0
                    ? std::abs(std::remainder((movement_bearing - food_bearing) * kPi, 2.0 * kPi)) / kPi
                    : 1.0;
            const double patch_food_gradient_bearing_error =
                patch_food_gradient.strength > 0.0
                    ? std::abs(std::remainder((movement_bearing - patch_food_gradient_bearing) * kPi, 2.0 * kPi)) / kPi
                    : 1.0;
            const double telemetry_distant_food_bearing =
                perception_is_usable ? perception_snap->distant_food_bearing_rel : 0.0;
            const double distant_food_bearing_error =
                perception_is_usable && perception_snap->distant_food_dist_norm < 1.0
                    ? std::abs(std::remainder(
                          (movement_bearing - telemetry_distant_food_bearing) * kPi,
                          2.0 * kPi)) /
                          kPi
                    : 1.0;
            bd.food_payoff_bearing_rel = static_cast<float>(food_bearing);
            bd.food_payoff_strength =
                static_cast<float>(perception_is_usable ? perception_snap->food_payoff_strength : 0.0);
            bd.nearest_positive_food_dist_norm =
                static_cast<float>(perception_is_usable ? perception_snap->nearest_positive_food_dist_norm : 1.0);
            bd.positive_food_confidence =
                static_cast<float>(perception_is_usable ? perception_snap->positive_food_confidence : 0.0);
            bd.reachable_food_bearing_rel =
                static_cast<float>(perception_is_usable ? perception_snap->reachable_food_bearing_rel : 0.0);
            bd.reachable_food_strength =
                static_cast<float>(perception_is_usable ? perception_snap->reachable_food_strength : 0.0);
            bd.reachable_food_dist_norm =
                static_cast<float>(perception_is_usable ? perception_snap->reachable_food_dist_norm : 1.0);
            bd.reachable_food_confidence =
                static_cast<float>(perception_is_usable ? perception_snap->reachable_food_confidence : 0.0);
            bd.food_payoff_bearing_error = static_cast<float>(food_bearing_error);
            bd.food_payoff_aligned = bd.positive_food_confidence > 0.05f && food_bearing_error <= 0.25;
            bd.food_payoff_anti_aligned = bd.positive_food_confidence > 0.05f && food_bearing_error >= 0.75;
            bd.distant_food_bearing_rel =
                static_cast<float>(telemetry_distant_food_bearing);
            bd.distant_food_dist_norm = static_cast<float>(
                perception_is_usable ? perception_snap->distant_food_dist_norm : 1.0);
            bd.distant_food_bearing_error =
                static_cast<float>(distant_food_bearing_error);
            bd.distant_food_aligned =
                bd.distant_food_dist_norm < 1.0f && distant_food_bearing_error <= 0.25;
            bd.distant_food_anti_aligned =
                bd.distant_food_dist_norm < 1.0f && distant_food_bearing_error >= 0.75;
            bd.patch_food_gradient_bearing_rel = static_cast<float>(patch_food_gradient_bearing);
            bd.patch_food_gradient_strength = static_cast<float>(patch_food_gradient.strength);
            bd.patch_food_gradient_improvement = static_cast<float>(patch_food_gradient.improvement);
            bd.patch_food_gradient_dist_norm = static_cast<float>(patch_food_gradient.distance_norm);
            bd.patch_food_gradient_bearing_error = static_cast<float>(patch_food_gradient_bearing_error);
            bd.patch_food_gradient_aligned =
                bd.patch_food_gradient_strength > 0.05f && patch_food_gradient_bearing_error <= 0.25;
            bd.patch_food_gradient_anti_aligned =
                bd.patch_food_gradient_strength > 0.05f && patch_food_gradient_bearing_error >= 0.75;
            bd.water_bearing_rel =
                static_cast<float>(perception_is_usable ? perception_snap->nearest_drinkable_water_bearing_rel : 0.0);
            bd.water_dist_norm =
                static_cast<float>(perception_is_usable ? perception_snap->nearest_drinkable_water_dist_norm : 1.0);
            bd.water_confidence =
                static_cast<float>(perception_is_usable ? perception_snap->nearest_drinkable_water_confidence : 0.0);
            bd.hunger = static_cast<float>(hunger_signal);
            bd.energy_frac = static_cast<float>(metabolism.energy / std::max(1.0, metabolism.max_energy));
            bd.speed = static_cast<float>(std::sqrt(kinematics.linear_velocity.x * kinematics.linear_velocity.x +
                                                      kinematics.linear_velocity.z * kinematics.linear_velocity.z));
            if (const auto* g = registry.try_get<GenomeHandleComponent>(entity)) {
                bd.genome_id = g->id;
                if (const auto* species_index = world.species_index_system(); species_index != nullptr) {
                    bd.species_id = species_index->get_species(g->id);
                }
            }
            if (has_option_event) {
                option_event.genome_id = bd.genome_id;
                option_event.species_id = bd.species_id;
                telemetry->emit_brain_option_event(context.simulation_time(), option_event);
            }
            telemetry->emit_brain_output(context.simulation_time(), bd);
        }

        telemetry_ms += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - telemetry_begin).count();
        brain.accumulator = bucket_cadence_enabled ? 0.0 : std::fmod(brain.accumulator, brain.update_interval);
    }
    // The residual includes view setup, skipped entities, sensor preparation,
    // cadence bookkeeping and timer overhead; these phases never overlap.
    const double total_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - timing_begin).count();
    auto& timings = context.telemetry();
    timings.record_subphase_timing(FramePhase::Decide, "brain.input_and_cadence",
        std::max(0.0, total_ms - neural_ms - output_ms - telemetry_ms));
    timings.record_subphase_timing(FramePhase::Decide, "brain.neural_evaluation", neural_ms);
    timings.record_subphase_timing(FramePhase::Decide, "brain.output_and_commit", output_ms);
    timings.record_subphase_timing(FramePhase::Decide, "brain.telemetry_emit", telemetry_ms);
}

std::span<double> BrainInferenceSystem::ensure_output_buffer(std::size_t count) {
    output_buffer_.resize(count);
    return std::span<double>(output_buffer_);
}

std::size_t BrainInferenceSystem::NeatRuntimeKeyHash::operator()(const NeatRuntimeKey& key) const noexcept {
    std::size_t seed = static_cast<std::size_t>(static_cast<std::uint32_t>(key.entity));
    auto mix = [&seed](std::size_t value) noexcept {
        seed ^= value + 0x9E3779B97F4A7C15ULL + (seed << 6U) + (seed >> 2U);
    };
    mix(static_cast<std::size_t>(key.genome_id));
    mix(static_cast<std::size_t>(key.module_index));
    return seed;
}

genetics::BrainNeat& BrainInferenceSystem::fetch_neat_runtime(entt::entity entity,
                                                              genetics::GenomeId id,
                                                              std::uint32_t module_index,
                                                              const evolution::genome::NEAT& neat) {
    const NeatRuntimeKey key{
        .entity = entity,
        .genome_id = id,
        .module_index = module_index,
    };
    auto it = neat_runtimes_.find(key);
    if (it != neat_runtimes_.end()) {
        return it->second;
    }
    auto [inserted, ok] = neat_runtimes_.emplace(key, genetics::BrainNeat(neat));
    inserted->second.reset_state();
    return inserted->second;
}

}  // namespace evolution::sim
