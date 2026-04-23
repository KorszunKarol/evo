#include "evolution/sim/brain_inference_system.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include <spdlog/spdlog.h>

#include "evolution/sim/components.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

constexpr double kImpulseClamp = 1.0;
constexpr std::size_t kContextFeatureCount = 6;
constexpr std::size_t kCoreProprioFeatureCount = 8;
constexpr std::size_t kContactFeatureCount = 4;
constexpr std::size_t kThreatFeatureCount = 1;
constexpr std::size_t kPursuitFeatureCount = 2;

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

}  // namespace

BrainInferenceSystem::BrainInferenceSystem(genetics::GenomeStorage& storage,
                                             bool enable_hardcoded_foraging) noexcept
    : storage_(storage), enable_hardcoded_foraging_(enable_hardcoded_foraging) {}

void BrainInferenceSystem::tick(SimulationContext& context) {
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
    const double dt = context.fixed_dt();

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

        brain.accumulator += dt;
        if (brain.update_interval <= 0.0) {
            brain.update_interval = dt;
        }
        if (brain.accumulator + 1e-9 < brain.update_interval) {
            if (decisions.try_get(entity) == nullptr) {
                decisions.get_or_create(entity);
            }
            continue;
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
        const double speed_norm = SpeedMagnitudeNormalized(kinematics);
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
        const std::size_t vision_feature_count =
            perception_snap ? static_cast<std::size_t>(perception_snap->active_ray_count) * 3 : 0;
        const double contact_count_norm =
            perception_snap ? perception_snap->contact_count_norm : 0.0;
        const Vec3 contact_normal =
            perception_snap ? perception_snap->contact_normal_sum : Vec3{0.0, 0.0, 0.0};
        const double contact_force_norm =
            perception_snap ? perception_snap->contact_force_norm : 0.0;
        const double threat_signal =
            perception_snap ? (perception_snap->threat_present ? 1.0 : 0.0) : 0.0;
        const double pursuit_distance_norm =
            perception_snap ? perception_snap->pursuit_distance_norm : 0.0;
        const double pursuit_bearing =
            perception_snap ? perception_snap->pursuit_bearing : 0.0;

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

        constexpr std::size_t kAggregateFeatureCount = 6;
        constexpr std::size_t kMemoryFeatureCount = 3;
        const std::size_t required_sensor_count = kCoreProprioFeatureCount +
                                                  kContactFeatureCount +
                                                  kThreatFeatureCount +
                                                  kPursuitFeatureCount +
                                                  vision_feature_count +
                                                  kAggregateFeatureCount +
                                                  kMemoryFeatureCount;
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

        write_feature(contact_count_norm);
        write_feature(std::clamp(contact_normal.x, -1.0, 1.0));
        write_feature(std::clamp(contact_normal.z, -1.0, 1.0));
        write_feature(contact_force_norm);

        write_feature(threat_signal);

        write_feature(pursuit_distance_norm);
        write_feature(pursuit_bearing);

        if (perception_snap != nullptr) {
            const std::size_t active_vision = static_cast<std::size_t>(perception_snap->active_ray_count) * 3;
            for (std::size_t i = 0; i < active_vision; ++i) {
                write_feature(perception_snap->vision_buffer[i]);
            }
            // Aggregate perceptual features (heading-relative, easy to learn)
            write_feature(perception_snap->nearest_plant_bearing_rel);
            write_feature(perception_snap->nearest_plant_dist_norm);
            write_feature(perception_snap->plant_ray_fraction);
            write_feature(perception_snap->nearest_prey_bearing_rel);
            write_feature(perception_snap->nearest_prey_dist_norm);
            write_feature(perception_snap->prey_ray_fraction);
        } else {
            // No perception: write neutral values
            for (int i = 0; i < 6; ++i) write_feature(0.0);
        }

        // Memory features (last feed bearing, time since feed, last threat bearing)
        if (memory != nullptr) {
            write_feature(memory->last_feed_bearing);
            constexpr std::uint32_t kMaxTicks = 1000;
            write_feature(std::clamp(static_cast<double>(std::min(memory->ticks_since_feed, kMaxTicks)) /
                                         static_cast<double>(kMaxTicks),
                                     0.0,
                                     1.0));
            write_feature(memory->last_threat_bearing);
        } else {
            for (int i = 0; i < 3; ++i) write_feature(0.0);
        }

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

        module_buffer_.assign(output_count, 0.0);

        if (modules_fb != nullptr && modules_fb->size() > 0) {
            for (std::size_t idx = 0; idx < modules_fb->size(); ++idx) {
                const auto* module = modules_fb->Get(idx);
                if (module == nullptr) {
                    continue;
                }
                const double gate_value =
                    (idx < gating_buffer_.size()) ? gating_buffer_[idx] : 1.0;
                if (gate_value <= gate_epsilon) {
                    continue;
                }
                std::size_t module_output_size = output_count;
                bool evaluated = false;
                switch (module->kind()) {
                    case evolution::genome::BrainKind::MLP: {
                        if (const auto* mlp = module->mlp()) {
                            module_output_size = std::max<std::size_t>(1, mlp->output_count());
                            module_buffer_.assign(module_output_size, 0.0);
                            genetics::BrainMlp::Evaluate(*mlp,
                                                         std::span<const double>(input_buffer_),
                                                         std::span<double>(module_buffer_));
                            evaluated = true;
                        }
                        break;
                    }
                    case evolution::genome::BrainKind::NEAT:
                    default: {
                        if (const auto* neat = module->neat()) {
                            module_output_size = std::max<std::size_t>(1, neat->output_count());
                            module_buffer_.assign(module_output_size, 0.0);
                            auto& runtime =
                                fetch_neat_runtime(handle.id, static_cast<std::uint32_t>(idx), *neat);
                            runtime.evaluate(std::span<const double>(input_buffer_),
                                             std::span<double>(module_buffer_));
                            evaluated = true;
                        }
                        break;
                    }
                }
                if (!evaluated) {
                    continue;
                }
                const auto plasticity_adjust =
                    ComputePlasticityAdjust(module->plasticity(), context_features);
                const std::size_t contribution_count =
                    std::min(output_count, module_buffer_.size());
                for (std::size_t out = 0; out < contribution_count; ++out) {
                    const double adjusted = (module_buffer_[out] + plasticity_adjust.first) *
                                            plasticity_adjust.second;
                    outputs[out] += gate_value * adjusted;
                }
            }
        } else {
            switch (brain.kind) {
                case BrainComponent::Kind::MLP: {
                    const auto* mlp = genome->mlp();
                    if (mlp != nullptr) {
                        genetics::BrainMlp::Evaluate(*mlp,
                                                     std::span<const double>(input_buffer_),
                                                     outputs);
                    }
                    break;
                }
                case BrainComponent::Kind::NEAT:
                default: {
                    const auto* neat = genome->neat();
                    if (neat != nullptr) {
                        auto& runtime = fetch_neat_runtime(handle.id, 0, *neat);
                        runtime.evaluate(std::span<const double>(input_buffer_), outputs);
                    }
                    break;
                }
            }
        }

        double impulse_x = 0.0;
        double impulse_z = 0.0;
        bool jump = false;
        bool eat = false;
        bool attack = false;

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

        if (enable_hardcoded_foraging_ && hunger_signal > 0.15 && plant_index != nullptr) {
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
                            constexpr double kSteerBlend = 0.7;
                            impulse_x = std::clamp(impulse_x * (1.0 - kSteerBlend) + target_x * kSteerBlend,
                                                   -kImpulseClamp,
                                                   kImpulseClamp);
                            impulse_z = std::clamp(impulse_z * (1.0 - kSteerBlend) + target_z * kSteerBlend,
                                                   -kImpulseClamp,
                                                   kImpulseClamp);
                            eat = true;
                        }
                    }
                }
            }
        }

        auto& decision = decisions.get_or_create(entity);
        decision.impulse_x = impulse_x;
        decision.impulse_z = impulse_z;
        decision.jump = jump;
        decision.eat = eat;
        decision.attack = attack;
        decision.fresh_this_tick = true;

        if (auto* debug_actuation = registry.try_get<ActuationComponent>(entity)) {
            debug_actuation->impulse_x = impulse_x;
            debug_actuation->impulse_z = impulse_z;
            debug_actuation->jump = jump;
            debug_actuation->eat = eat;
            debug_actuation->attack = attack;
            debug_actuation->update_skip = 0;
        }

        if (auto* telemetry = world.telemetry_system(); telemetry != nullptr) {
            BrainOutputData bd;
            bd.entity_id = static_cast<std::uint32_t>(entity);
            bd.impulse_x = static_cast<float>(impulse_x);
            bd.impulse_z = static_cast<float>(impulse_z);
            bd.jump = jump;
            bd.eat = eat;
            bd.attack = attack;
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
            telemetry->emit_brain_output(context.simulation_time(), bd);
        }

        brain.accumulator = std::fmod(brain.accumulator, brain.update_interval);
    }
}

std::span<double> BrainInferenceSystem::ensure_output_buffer(std::size_t count) {
    output_buffer_.resize(count);
    return std::span<double>(output_buffer_);
}

genetics::BrainNeat& BrainInferenceSystem::fetch_neat_runtime(genetics::GenomeId id,
                                                              std::uint32_t module_index,
                                                              const evolution::genome::NEAT& neat) {
    const NeatKey key = MakeNeatKey(id, module_index);
    auto it = neat_runtimes_.find(key);
    if (it != neat_runtimes_.end()) {
        return it->second;
    }
    auto [inserted, ok] = neat_runtimes_.emplace(key, genetics::BrainNeat(neat));
    inserted->second.reset_state();
    return inserted->second;
}

}  // namespace evolution::sim
