#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/brain_neural_kernel.h"

#include "evolution/sim/evolution_tuning.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <limits>
#include <numbers>
#include <optional>
#include <utility>
#include <tuple>

#include <spdlog/spdlog.h>

#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"
#include "evolution/sim/temporal_bucketer.h"


#include "evolution/sim/brain_input_features.h"
#include "evolution/sim/hemifield_vision.h"
#include "evolution/sim/scent_sensing.h"
#include "evolution/sim/scent_system.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {
using namespace brain_input_features;

namespace {

// Read-only inputs every AffinityBrain gather needs; safe to share across worker threads.
struct AffinitySenseContext {
    const entt::registry& registry;
    const PerceptionCache& perception;
    const Terrain* terrain;
    const ScentFieldsView* scent;
    std::uint64_t tick;
    double max_perception_age_s;
};

// Builds the contract inputs for one entity and advances its intake/pain traces in `state`.
// Touches no ECS storage for writing, so workers may run it concurrently on distinct slots.
void GatherAffinityInputs(const AffinitySenseContext& sense,
                          entt::entity entity,
                          float dt_brain,
                          genetics::AffinityBrainState& state,
                          std::array<float, kBilateralInputCount>& in) {
    const auto& registry = sense.registry;
    const auto& metabolism = registry.get<MetabolismComponent>(entity);
    const auto& kinematics = registry.get<KinematicsComponent>(entity);
    const auto& transform = registry.get<TransformComponent>(entity);
    const double energy_frac =
        std::clamp(SafeDivide(metabolism.energy, std::max(1e-6, metabolism.max_energy), 0.0), 0.0, 1.0);
    const auto* hydration = registry.try_get<HydrationComponent>(entity);
    const double hydration_frac =
        hydration != nullptr
            ? std::clamp(SafeDivide(hydration->water, std::max(1e-6, hydration->max_water), 1.0), 0.0, 1.0)
            : 1.0;
    const auto* health = registry.try_get<HealthComponent>(entity);
    const double health_frac =
        health != nullptr
            ? std::clamp(SafeDivide(health->health, std::max(1e-6, health->max_health), 1.0), 0.0, 1.0)
            : 1.0;
    const auto* repro_snap = registry.try_get<ReproductionReadinessComponent>(entity);
    float repro_ready = 0.0f;
    if (repro_snap != nullptr && repro_snap->lifecycle_allowed && repro_snap->density_allowed &&
        repro_snap->timer_ready && repro_snap->feeding_ready) {
        repro_ready = repro_snap->ready
                          ? 1.0f
                          : static_cast<float>(std::clamp(
                                SafeDivide(repro_snap->available_energy, repro_snap->required_energy,
                                           repro_snap->energy_ready ? 1.0 : 0.0),
                                0.0, 1.0));
    }

    // Exponential intake & pain traces from physiological deltas (exact exp-Euler).
    const float trace_decay = DeterministicExpNeg(dt_brain / 2.0f);
    state.intake_trace *= trace_decay;
    state.pain_trace *= trace_decay;
    if (state.last_energy_frac >= 0.0f) {
        const float d_en = static_cast<float>(energy_frac) - state.last_energy_frac;
        if (d_en > 0.002f) {
            state.intake_trace = std::min(1.0f, state.intake_trace + d_en * 8.0f);
        }
    }
    if (state.last_health_frac >= 0.0f) {
        const float d_hp = state.last_health_frac - static_cast<float>(health_frac);
        if (d_hp > 0.002f) {
            state.pain_trace = std::min(1.0f, state.pain_trace + d_hp * 8.0f);
        }
    }
    state.last_energy_frac = static_cast<float>(energy_frac);
    state.last_health_frac = static_cast<float>(health_frac);

    const auto* heading = registry.try_get<HeadingComponent>(entity);
    const Vec3 forward = heading != nullptr ? heading->forward : Vec3{1.0, 0.0, 0.0};
    const double fl = std::hypot(forward.x, forward.z);
    const double fx = fl > 1e-9 ? forward.x / fl : 1.0;
    const double fz = fl > 1e-9 ? forward.z / fl : 0.0;
    const double lx = -fz;
    const double lz = fx;

    in.fill(0.0f);
    in[static_cast<std::size_t>(InputPort::Energy)] = static_cast<float>(energy_frac);
    in[static_cast<std::size_t>(InputPort::Hydration)] = static_cast<float>(hydration_frac);
    in[static_cast<std::size_t>(InputPort::Damage)] = static_cast<float>(1.0 - health_frac);
    in[static_cast<std::size_t>(InputPort::PainTrace)] = state.pain_trace;
    in[static_cast<std::size_t>(InputPort::IntakeTrace)] = state.intake_trace;
    in[static_cast<std::size_t>(InputPort::ReproReady)] = repro_ready;
    in[static_cast<std::size_t>(InputPort::Speed)] = static_cast<float>(SpeedMagnitudeNormalized(kinematics));
    const auto* loco_intent = registry.try_get<LocomotionIntentComponent>(entity);
    in[static_cast<std::size_t>(InputPort::YawRate)] =
        loco_intent != nullptr ? static_cast<float>(std::clamp(loco_intent->turn, -1.0, 1.0)) : 0.0f;

    const auto* perception_snap = sense.perception.try_get(entity);
    const bool perception_is_usable = perception_snap != nullptr && perception_snap->meta.valid &&
                                      perception_snap->meta.age_s <= sense.max_perception_age_s;

    // Direct tactile contact sense (works even when visual perception is masked)
    // plus symmetric boundary whiskers against terrain world walls.
    float contact_l = 0.0f;
    float contact_r = 0.0f;
    if (const auto* cs = registry.try_get<ContactSenseComponent>(entity); cs != nullptr && cs->contact_count > 0) {
        const double cn_lat = cs->contact_normal_sum.x * lx + cs->contact_normal_sum.z * lz;
        const double cf = std::clamp(cs->contact_force_magnitude / 10.0, 0.0, 1.0);
        if (cn_lat < -1e-6) {
            contact_l = std::max(contact_l, static_cast<float>(cf * std::min(1.0, -cn_lat)));
        } else if (cn_lat > 1e-6) {
            contact_r = std::max(contact_r, static_cast<float>(cf * std::min(1.0, cn_lat)));
        } else if (cf > 0.0) {
            contact_l = std::max(contact_l, static_cast<float>(0.5 * cf));
            contact_r = std::max(contact_r, static_cast<float>(0.5 * cf));
        }
    }
    if (const Terrain* terrain = sense.terrain; terrain != nullptr) {
        const double max_x = static_cast<double>(terrain->width() > 0 ? terrain->width() - 1 : 0) * terrain->cell_size();
        const double max_z = static_cast<double>(terrain->height_cells() > 0 ? terrain->height_cells() - 1 : 0) * terrain->cell_size();
        if (max_x > 4.0 && max_z > 4.0) {
            constexpr double kMargin = 3.5;
            constexpr double kWhiskerLen = 2.0;
            // Left whisker (+0.6 rad toward left normal) and right whisker (-0.6 rad)
            const double c6 = 0.8253356149096783;
            const double s6 = 0.5646424733950354;
            const double wlx = transform.position.x + (fx * c6 + lx * s6) * kWhiskerLen;
            const double wlz = transform.position.z + (fz * c6 + lz * s6) * kWhiskerLen;
            const double wrx = transform.position.x + (fx * c6 - lx * s6) * kWhiskerLen;
            const double wrz = transform.position.z + (fz * c6 - lz * s6) * kWhiskerLen;
            const double dl = std::min({wlx, max_x - wlx, wlz, max_z - wlz});
            const double dr = std::min({wrx, max_x - wrx, wrz, max_z - wrz});
            contact_l = std::max(contact_l, static_cast<float>(std::clamp((kMargin - dl) / kMargin, 0.0, 1.0)));
            contact_r = std::max(contact_r, static_cast<float>(std::clamp((kMargin - dr) / kMargin, 0.0, 1.0)));
        }
    }
    in[static_cast<std::size_t>(InputPort::ContactL)] = contact_l;
    in[static_cast<std::size_t>(InputPort::ContactR)] = contact_r;

    if (perception_is_usable) {
        // Mouth reach indicators
        if (perception_snap->nearest_plant_dist_norm < 0.14) {
            in[static_cast<std::size_t>(InputPort::FoodInReach)] = 1.0f;
        }
        if (perception_snap->nearest_drinkable_water_dist_norm < 0.14) {
            in[static_cast<std::size_t>(InputPort::WaterInReach)] = 1.0f;
        }

        // Per-class hemifield vision: max salience per side.
        const std::uint32_t n_rays = std::min<std::uint32_t>(
            perception_snap->active_ray_count, static_cast<std::uint32_t>(perception_snap->vision_rays.size()));
        const HemifieldVision vis = PoolHemifieldVision(std::span(perception_snap->vision_rays.data(), n_rays));
        float prey_l = vis.herbivore_l;
        float prey_r = vis.herbivore_r;
        // PreyInReach ramps from 0 at twice the attack reach to 1 at contact, so it is 0.5 where a
        // strike first connects and gives the brain a tick or two to raise Attack before it does.
        const auto* combat = registry.try_get<CombatComponent>(entity);
        const double reach_ramp = combat != nullptr ? 2.0 * std::max(0.1, combat->attack_reach) : 6.0;
        const auto closeness = [reach_ramp](double dist) {
            return static_cast<float>(std::clamp(1.0 - dist / reach_ramp, 0.0, 1.0));
        };
        float prey_in_reach = 0.0f;
        if (perception_snap->nearest_prey_dist_norm < 1.0) {
            if (const auto* vision = registry.try_get<VisionComponent>(entity); vision != nullptr) {
                prey_in_reach = closeness(perception_snap->nearest_prey_dist_norm * std::max(0.1, vision->max_range));
            }
        }
        if (perception_snap->pursuit_target != entt::null) {
            // The engine's pursuit target is sensed all around (as the legacy pursuit inputs are),
            // so a chased herbivore stays visible when it leaves the field of view.
            const float p = static_cast<float>(perception_snap->pursuit_proximity);
            const float b = static_cast<float>(perception_snap->pursuit_bearing);
            prey_l = std::max(prey_l, p * std::clamp(0.5f + b, 0.0f, 1.0f));
            prey_r = std::max(prey_r, p * std::clamp(0.5f - b, 0.0f, 1.0f));
            // Proximity is 1 - d / engage_distance; recover the distance.
            const auto* pursuit = registry.try_get<PursuitComponent>(entity);
            if (p > 0.0f && pursuit != nullptr) {
                prey_in_reach = std::max(prey_in_reach,
                                         closeness((1.0 - p) * std::max(0.1, pursuit->engage_distance)));
            }
        }
        in[static_cast<std::size_t>(InputPort::VisPlantL)] = vis.plant_l;
        in[static_cast<std::size_t>(InputPort::VisPlantR)] = vis.plant_r;
        in[static_cast<std::size_t>(InputPort::VisSmallAnimalL)] = prey_l;
        in[static_cast<std::size_t>(InputPort::VisSmallAnimalR)] = prey_r;
        in[static_cast<std::size_t>(InputPort::VisLargeAnimalL)] = vis.carnivore_l;
        in[static_cast<std::size_t>(InputPort::VisLargeAnimalR)] = vis.carnivore_r;
        in[static_cast<std::size_t>(InputPort::VisObstacleL)] = vis.terrain_l;
        in[static_cast<std::size_t>(InputPort::VisObstacleR)] = vis.terrain_r;
        in[static_cast<std::size_t>(InputPort::PreyInReach)] = prey_in_reach;

        // Water & conspecific bilateral salience from perception bearings
        if (perception_snap->nearest_drinkable_water_dist_norm < 1.0) {
            const float wsal = static_cast<float>(std::clamp(1.0 - perception_snap->nearest_drinkable_water_dist_norm, 0.0, 1.0));
            const float b = static_cast<float>(perception_snap->nearest_drinkable_water_bearing_rel);
            in[static_cast<std::size_t>(InputPort::VisWaterL)] = wsal * std::clamp(0.5f + b, 0.0f, 1.0f);
            in[static_cast<std::size_t>(InputPort::VisWaterR)] = wsal * std::clamp(0.5f - b, 0.0f, 1.0f);
        }
        if (perception_snap->nearest_ready_mate_dist_norm < 1.0) {
            const float msal = static_cast<float>(std::clamp(1.0 - perception_snap->nearest_ready_mate_dist_norm, 0.0, 1.0));
            const float b = static_cast<float>(perception_snap->nearest_ready_mate_bearing_rel);
            in[static_cast<std::size_t>(InputPort::VisConspecificColorL)] = msal * std::clamp(0.5f + b, 0.0f, 1.0f);
            in[static_cast<std::size_t>(InputPort::VisConspecificColorR)] = msal * std::clamp(0.5f - b, 0.0f, 1.0f);
        }
    }

    // 6 bilateral scent receptor groups + egocentric wind (ports 27..40)
    std::array<float, kScentReceptorGroups> scent_l{}, scent_r{};
    float wind_fwd = 0.0f, wind_lat = 0.0f;
    compute_bilateral_scent_receptors(sense.scent, transform.position, forward, 0.15, sense.tick,
                                      scent_l, scent_r, wind_fwd, wind_lat);
    for (std::size_t g = 0; g < kScentReceptorGroups; ++g) {
        in[static_cast<std::size_t>(InputPort::ScentGroundPlantL) + g * 2] = scent_l[g];
        in[static_cast<std::size_t>(InputPort::ScentGroundPlantL) + g * 2 + 1] = scent_r[g];
    }
    in[static_cast<std::size_t>(InputPort::WindForward)] = wind_fwd;
    in[static_cast<std::size_t>(InputPort::WindLateral)] = wind_lat;
}

}  // namespace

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
    const SoilVolume* soil = world.soil_volume();
    const double global_density =
        std::clamp(static_cast<double>(registry.storage<entt::entity>().in_use()) / 250.0, 0.0, 1.0);
        const double fixed_dt = context.fixed_dt();

    // Compiled NEAT runtimes are keyed by entity; drop those of dead entities so the cache (and the
    // state digest that walks it) does not grow with every death over a run.
    if (context.tick_count() % 600 == 0) {
        std::erase_if(neat_runtimes_, [&](const auto& entry) { return !registry.valid(entry.first.entity); });
    }

    affinity_set_.clear_keep_capacity();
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

        // Compact 41/8 bilateral AffinityBrains are batched: queued here in view order, then
        // gathered and stepped in parallel and committed in the same order by step_affinity_cohort.
        if (brain.kind == BrainComponent::Kind::Affinity && genome->affinity() != nullptr) {
            const float dt_brain = static_cast<float>(
                bucket_cadence_enabled
                    ? (fixed_dt * static_cast<double>(timing_.interval_ticks))
                    : (brain.update_interval > 0.0 ? brain.update_interval : fixed_dt));
            affinity_set_.push(entity, fetch_affinity_compiled(handle.id, *genome->affinity()), dt_brain);
            static_cast<void>(registry.get_or_emplace<AffinityBrainStateComponent>(entity));
            static_cast<void>(registry.get_or_emplace<SignalEmissionComponent>(entity));
            // The courtship output lives here; reproduction reads it for every diet.
            static_cast<void>(registry.get_or_emplace<BrainOptionStateComponent>(entity));
            decisions.get_or_create(entity);
            brain.accumulator = bucket_cadence_enabled ? 0.0 : std::fmod(brain.accumulator, brain.update_interval);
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
        const double pursuit_proximity =
            perception_is_usable ? perception_snap->pursuit_proximity : 0.0;
        const double pursuit_bearing =
            perception_is_usable ? perception_snap->pursuit_bearing : 0.0;

        // Update threat memory when under attack
        if (memory != nullptr && perception_is_usable && perception_snap->sight.predator != entt::null) {
            // Ray sense: remember the bearing of the carnivore this animal saw.
            if (const auto* heading = registry.try_get<HeadingComponent>(entity)) {
                memory->last_threat_bearing =
                    WorldToHeadingBearing(heading->forward, perception_snap->threat_direction);
            }
        } else if (memory != nullptr) {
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

        // Pursuit target as an egocentric vector (positive lateral = left), like the mate
        // and distant-food senses: a linear policy then points its desired direction at the
        // prey, including behind it, so the decoder brakes and turns instead of orbiting.
        const double pursuit_angle = pursuit_bearing * kPi;
        write_feature(pursuit_proximity * std::cos(pursuit_angle));
        write_feature(pursuit_proximity * std::sin(pursuit_angle));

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
        if (brain.input_count >= kScentLayoutInputCount) {
            std::array<double, kScentFeatureCount> scent{};
            const Vec3 forward = registry.all_of<HeadingComponent>(entity)
                                     ? registry.get<HeadingComponent>(entity).forward
                                     : Vec3{1.0, 0.0, 0.0};
            compute_scent_features(registry.ctx().find<ScentFieldsView>(), transform.position, forward, 0.15,
                                   context.tick_count(), registry.get_or_emplace<ScentReceptorComponent>(entity),
                                   scent);
            for (const double v : scent) write_feature(v);
        }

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
        // Outputs 0/1 are heading-relative (forward, lateral); convert to world frame.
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
        // EVOL_SCRIPTED_DRIVES=0: no hand-written steering is added after the network.
        const bool scripted_drives = tuning == nullptr || tuning->scripted_drives;
        const double travel_drive = positive_option_drive(travel_option);
        const double leave_drive = positive_option_drive(leave_option);
        const double explore_drive = positive_option_drive(explore_option);

        if (heading != nullptr && scripted_drives) {
            // Travel targets a remembered patch other than the current one; pulling
            // toward the current patch while "leave" pushed away made bodies dither.
            const bool best_is_elsewhere =
                patch_memory == nullptr || patch_summary.best_patch_id != patch_memory->current_patch_id;
            if (patch_summary.best_patch_id != PlantComponent::kNoPatch && hunger_signal > 0.12 &&
                best_is_elsewhere) {
                const double travel_strength = 0.22 * travel_drive * hunger_signal *
                                               (1.0 - 0.65 * patch_summary.best_distance_norm);
                impulse_x += patch_summary.best_dir.x * travel_strength;
                impulse_z += patch_summary.best_dir.z * travel_strength;
                if (travel_strength > 1e-9) {
                    move_source = ActionSource::MotorBlend;
                }
            }
            if (patch_memory != nullptr &&
                patch_memory->current_patch_id != PlantComponent::kNoPatch &&
                (patch_summary.features[5] > 0.18 || patch_summary.features[4] < 0.08)) {
                const double leave_strength =
                    0.20 * leave_drive * std::max(hunger_signal, patch_summary.features[5]);
                impulse_x -= patch_summary.current_dir.x * leave_strength;
                impulse_z -= patch_summary.current_dir.z * leave_strength;
                if (leave_strength > 1e-9) {
                    move_source = ActionSource::MotorBlend;
                }
            }
            if (explore_drive > 0.10) {
                // Smooth wander: a per-entity phase drifting slowly with sim time (two
                // incommensurate rates, so the path meanders without repeating). Was a hash
                // of (entity, tick): white noise that flipped the sideways push every tick.
                const double offset = static_cast<double>(
                    (static_cast<std::uint32_t>(entity) * 747796405U) & 0xFFFFU) *
                                      (2.0 * std::numbers::pi_v<double> / 65536.0);
                const double seconds = static_cast<double>(context.tick_count()) * context.fixed_dt();
                const double lateral = 0.65 * std::sin(offset + 0.55 * seconds) +
                                       0.35 * std::sin(1.7 * offset + 1.37 * seconds);
                const Vec3 right{heading->forward.z, 0.0, -heading->forward.x};
                const double explore_strength = 0.10 * explore_drive * (0.35 + hunger_signal);
                impulse_x += right.x * lateral * explore_strength;
                impulse_z += right.z * lateral * explore_strength;
                if (explore_strength > 1e-9) {
                    move_source = ActionSource::MotorBlend;
                }
            }
        }

        if (perception_is_usable && scripted_drives) {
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
                        impulse_x -= toward_danger.x * danger_strength;
                        impulse_z -= toward_danger.z * danger_strength;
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
                            impulse_x -= toward_grazed.x * grazing_strength;
                            impulse_z -= toward_grazed.z * grazing_strength;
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
                            impulse_x += toward_corpse.x * corpse_strength;
                            impulse_z += toward_corpse.z * corpse_strength;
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
                                                           (2.0 * std::numbers::pi_v<double> / 65536.0));
                            const Vec3 right{heading->forward.z, 0.0, -heading->forward.x};
                            impulse_x += right.x * lateral * explore_strength;
                            impulse_z += right.z * lateral * explore_strength;
                            move_source = ActionSource::MotorBlend;
                        }
                    }
                }
            }
        }

        // Option and memory drives are summed as a vector, then limited by length:
        // clamping x and z separately biased headings toward the 8 compass
        // directions and saturated speed whenever drives stacked.
        {
            const double impulse_len = std::sqrt(impulse_x * impulse_x + impulse_z * impulse_z);
            if (impulse_len > kImpulseClamp) {
                impulse_x *= kImpulseClamp / impulse_len;
                impulse_z *= kImpulseClamp / impulse_len;
            }
        }
        if (const auto* heading_for_command = registry.try_get<HeadingComponent>(entity)) {
            final_locomotion = CommandFromWorldImpulse(heading_for_command->forward, impulse_x, impulse_z);
        }

        if (output_count >= kScentLayoutOutputCount) {
            auto& signals = registry.get_or_emplace<SignalEmissionComponent>(entity);
            signals.signal1 = static_cast<float>(std::clamp(std::tanh(SafeFinite(outputs[kSignal1Output])), 0.0, 1.0));
            signals.signal2 = static_cast<float>(std::clamp(std::tanh(SafeFinite(outputs[kSignal2Output])), 0.0, 1.0));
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
    step_affinity_cohort(context, neural_ms, output_ms);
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



void BrainInferenceSystem::step_affinity_cohort(SimulationContext& context, double& neural_ms, double& output_ms) {
    auto& set = affinity_set_;
    const std::size_t count = set.size();
    if (count == 0) {
        return;
    }
    auto& registry = context.registry();
    auto& state_pool = registry.storage<AffinityBrainStateComponent>();
    set.size_slots();
    for (std::size_t i = 0; i < count; ++i) {
        const auto& c = state_pool.get(set.entity[i]);
        auto& st = set.state[i];
        st.x = c.x;
        st.mod = c.mod;
        st.elig = c.elig;
        st.v = c.v;
        st.last_energy_frac = c.last_energy_frac;
        st.last_health_frac = c.last_health_frac;
        st.intake_trace = c.intake_trace;
        st.pain_trace = c.pain_trace;
    }

    // Each slot depends only on its own entity, so any chunking gives identical results.
    const auto neural_begin = std::chrono::steady_clock::now();
    const AffinitySenseContext sense{
        .registry = std::as_const(registry),
        .perception = std::as_const(context.perception()),
        .terrain = context.world().terrain(),
        .scent = registry.ctx().find<ScentFieldsView>(),
        .tick = context.tick_count(),
        .max_perception_age_s = timing_.max_perception_age_s,
    };
    auto step = [&](std::size_t i) {
        GatherAffinityInputs(sense, set.entity[i], set.dt[i], set.state[i], set.inputs[i]);
        genetics::StepAffinityBrain(*set.compiled[i], set.state[i], set.inputs[i], set.dt[i], set.outputs[i]);
    };
    constexpr std::size_t kGrain = 32;
    JobSystem* jobs = context.jobs();
    if (jobs != nullptr && jobs->worker_count() > 0 && count >= 2 * kGrain) {
        jobs->parallel_for(count, kGrain, step);
    } else {
        for (std::size_t i = 0; i < count; ++i) {
            step(i);
        }
    }
    const auto neural_end = std::chrono::steady_clock::now();
    neural_ms += std::chrono::duration<double, std::milli>(neural_end - neural_begin).count();

    auto& decisions = context.decisions();
    auto& signal_pool = registry.storage<SignalEmissionComponent>();
    auto& option_pool = registry.storage<BrainOptionStateComponent>();
    auto& actuation_pool = registry.storage<ActuationComponent>();
    for (std::size_t i = 0; i < count; ++i) {
        const entt::entity entity = set.entity[i];
        const auto& st = set.state[i];
        auto& c = state_pool.get(entity);
        c.x = st.x;
        c.mod = st.mod;
        c.elig = st.elig;
        c.v = st.v;
        c.last_energy_frac = st.last_energy_frac;
        c.last_health_frac = st.last_health_frac;
        c.intake_trace = st.intake_trace;
        c.pain_trace = st.pain_trace;

        const auto& out = set.outputs[i];
        const double throttle = std::clamp(0.5 * (static_cast<double>(out[static_cast<std::size_t>(OutputPort::Thrust)]) + 1.0), 0.0, 1.0);
        const double turn = std::clamp(static_cast<double>(out[static_cast<std::size_t>(OutputPort::Turn)]), -1.0, 1.0);
        const double brake = std::clamp(static_cast<double>(out[static_cast<std::size_t>(OutputPort::Brake)]), 0.0, 1.0);
        const bool eat = out[static_cast<std::size_t>(OutputPort::Eat)] > 0.0f;
        const bool attack = out[static_cast<std::size_t>(OutputPort::Attack)] > 0.0f;
        const bool courtship = out[static_cast<std::size_t>(OutputPort::Courtship)] > 0.0f;

        const auto* heading = registry.try_get<HeadingComponent>(entity);
        const Vec3 forward = heading != nullptr ? heading->forward : Vec3{1.0, 0.0, 0.0};
        const double fl = std::hypot(forward.x, forward.z);
        const double fx = fl > 1e-9 ? forward.x / fl : 1.0;
        const double fz = fl > 1e-9 ? forward.z / fl : 0.0;
        const double lx = -fz;
        const double lz = fx;
        const double impulse_x = std::clamp((fx * throttle + lx * turn * 0.5) * (1.0 - 0.5 * brake), -kImpulseClamp, kImpulseClamp);
        const double impulse_z = std::clamp((fz * throttle + lz * turn * 0.5) * (1.0 - 0.5 * brake), -kImpulseClamp, kImpulseClamp);

        auto& signals = signal_pool.get(entity);
        signals.signal1 = std::clamp(out[static_cast<std::size_t>(OutputPort::Signal1)], 0.0f, 1.0f);
        signals.signal2 = std::clamp(out[static_cast<std::size_t>(OutputPort::Signal2)], 0.0f, 1.0f);

        auto& option_state = option_pool.get(entity);
        option_state.forage_here = courtship ? 1.0 : 0.0;
        option_state.strength = courtship ? 1.0 : 0.0;

        auto& decision = decisions.get_or_create(entity);
        decision.impulse_x = impulse_x;
        decision.impulse_z = impulse_z;
        decision.turn = turn;
        decision.throttle = throttle;
        decision.brake = brake;
        decision.strafe = 0.0;
        decision.desired_speed = throttle * (1.0 - 0.5 * brake);
        decision.jump = false;
        decision.eat = eat;
        decision.attack = attack;
        decision.eat_source = ActionSource::Brain;
        decision.move_source = ActionSource::Brain;
        decision.fresh_this_tick = true;
        decision.valid = true;
        decision.last_update_tick = context.tick_count();
        decision.age_s = 0.0;
        decision.meta.valid = true;
        decision.meta.fresh_this_tick = true;
        decision.meta.last_update_tick = context.tick_count();
        decision.meta.age_s = 0.0;

        if (actuation_pool.contains(entity)) {
            auto& actuation = actuation_pool.get(entity);
            actuation.impulse_x = impulse_x;
            actuation.impulse_z = impulse_z;
            actuation.turn = turn;
            actuation.throttle = throttle;
            actuation.brake = brake;
            actuation.strafe = 0.0;
            actuation.desired_speed = decision.desired_speed;
            actuation.jump = false;
            actuation.eat = eat;
            actuation.attack = attack;
            actuation.eat_source = ActionSource::Brain;
            actuation.move_source = ActionSource::Brain;
            actuation.update_skip = 0;
        }
    }
    output_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - neural_end).count();
}

}  // namespace evolution::sim
