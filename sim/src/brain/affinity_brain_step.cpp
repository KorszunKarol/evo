#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/optics.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/carcass_system.h"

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
    const CarcassField* carcasses;  ///< null without EVOL_CARCASSES
    std::uint64_t tick;
    double max_perception_age_s;
    bool raw_optics;
};

// Builds the contract inputs for one entity and advances its intake/pain traces in `state`.
// Touches no ECS storage for writing, so workers may run it concurrently on distinct slots.
// `olfaction` is the slot's fold-change air state, null unless EVOL_FOLD_CHANGE_SCENT.
void GatherAffinityInputs(const AffinitySenseContext& sense,
                          entt::entity entity,
                          float dt_brain,
                          genetics::AffinityBrainState& state,
                          AirOlfactionBackgroundComponent* olfaction,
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

    if (const auto* body = registry.try_get<BiomechanicsV2>(entity)) {
        const double speed = std::hypot(kinematics.linear_velocity.x, kinematics.linear_velocity.z);
        in[static_cast<std::size_t>(InputPort::Speed)] = body->shape.terminal > 0.0
            ? static_cast<float>(std::min(1.0, speed / body->shape.terminal)) : 0.0F;
        in[static_cast<std::size_t>(InputPort::YawRate)] =
            static_cast<float>(std::clamp(body->yaw_rate, -1.0, 1.0));
    }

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

    if (sense.raw_optics) {
        if (const auto* optics = registry.try_get<RawOpticsComponent>(entity)) {
            in[static_cast<std::size_t>(InputPort::FoodInReach)] = optics->plant_touch ? 1.0f : 0.0f;
            in[static_cast<std::size_t>(InputPort::PreyInReach)] = optics->animal_touch ? 1.0f : 0.0f;
            for (std::size_t band = 0; band < OpticalPorts{}.size(); ++band) {
                const float scale = band < 3 ? 1.0f : 1.0f / 255.0f;
                in[kRawOpticalInputStart + 2 * band] = scale * optics->pools[0][band];
                in[kRawOpticalInputStart + 2 * band + 1] = scale * optics->pools[1][band];
            }
        }
    } else if (perception_is_usable) {
        // Mouth reach indicators. In a carcass world a carnivore's food at the mouth is meat: a
        // carcass within the reach CarcassSystem bites at.
        if (sense.carcasses != nullptr && registry.all_of<CarnivoreTag>(entity)) {
            const auto* feeding = registry.try_get<FeedingIntent>(entity);
            if (feeding != nullptr && sense.carcasses->nearest_within(transform.position, feeding->reach) != nullptr) {
                in[static_cast<std::size_t>(InputPort::FoodInReach)] = 1.0f;
            }
        } else if (perception_snap->nearest_plant_dist_norm < 0.14) {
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
            // Without ray sense the engine's pursuit target is sensed all around (as the legacy
            // pursuit inputs are); with it, the target is the prey this refresh's rays end on.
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
        in[static_cast<std::size_t>(InputPort::CoverCanopyL)] = perception_snap->cover.left;
        in[static_cast<std::size_t>(InputPort::CoverCanopyR)] = perception_snap->cover.right;
        in[static_cast<std::size_t>(InputPort::UnderCover)] = perception_snap->cover.under;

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
    if (olfaction != nullptr) {
        // Groups 2..5 are the air channels in AirChannel order.
        compute_fold_change_air_receptors(sense.scent, transform.position, forward, 0.15, dt_brain, *olfaction,
                                          std::span(scent_l).subspan<2, kAirReceptorGroups>(),
                                          std::span(scent_r).subspan<2, kAirReceptorGroups>());
    }
    for (std::size_t g = 0; g < kScentReceptorGroups; ++g) {
        in[static_cast<std::size_t>(InputPort::ScentGroundPlantL) + g * 2] = scent_l[g];
        in[static_cast<std::size_t>(InputPort::ScentGroundPlantL) + g * 2 + 1] = scent_r[g];
    }
    in[static_cast<std::size_t>(InputPort::WindForward)] = wind_fwd;
    in[static_cast<std::size_t>(InputPort::WindLateral)] = wind_lat;
}

}  // namespace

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

    // Fold-change air backgrounds ride in the slots like the brain state: gathered here, advanced by
    // the workers, committed in order below.
    const auto* scent_view = registry.ctx().find<ScentFieldsView>();
    const bool fold_change = scent_view != nullptr && scent_view->config != nullptr &&
                             scent_view->config->fold_change_scent && scent_view->air != nullptr;
    // The pool is created only when used, so fold-change-off registries have no such storage.
    auto* olfaction_pool = fold_change ? &registry.storage<AirOlfactionBackgroundComponent>() : nullptr;
    if (olfaction_pool != nullptr) {
        set.olfaction.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const entt::entity e = set.entity[i];
            set.olfaction[i] = olfaction_pool->contains(e) ? olfaction_pool->get(e) : AirOlfactionBackgroundComponent{};
        }
    }

    // Each slot depends only on its own entity, so any chunking gives identical results.
    const auto neural_begin = std::chrono::steady_clock::now();
    const auto* const* carcass_slot = registry.ctx().find<CarcassField*>();
    const CarcassField* carcass_field = carcass_slot != nullptr ? *carcass_slot : nullptr;
    const auto* tuning = context.world().evolution_tuning();
    const AffinitySenseContext sense{
        .registry = std::as_const(registry),
        .perception = std::as_const(context.perception()),
        .terrain = context.world().terrain(),
        .scent = scent_view,
        .carcasses = carcass_field,
        .tick = context.tick_count(),
        .max_perception_age_s = timing_.max_perception_age_s,
        .raw_optics = tuning != nullptr && tuning->brain_contract == BrainContractVersion::RawOpticsV1,
    };
    namespace bio = biomechanics_v2;
    bio::Count brain_debit = 0;
    const bool budgeted = tuning != nullptr && tuning->biomechanics_v2_enabled;
    if (budgeted) {
        set.admitted.assign(count, true);
        for (std::size_t i = 0; i < count; ++i) {
            auto* body = registry.try_get<BiomechanicsV2>(set.entity[i]);
            if (body == nullptr) continue;
            const auto& brain = *set.compiled[i];
            const auto operations = static_cast<std::uint32_t>(
                4 * brain.edges.size() * brain.affinity_dim + 16 * brain.non_input_count());
            const auto occupied = sense.raw_optics ? body->optical_ops : 0;
            auto combined_budget = body->budget;
            combined_budget.charge_uJ += occupied; // Exposure has already been paid.
            const auto grant = bio::sensory_grant(combined_budget, body->shape, 0, operations + occupied, set.dt[i]);
            if (grant.network_ops < operations + occupied) {
                set.admitted[i] = false;
                set.inputs[i].fill(0.0f);
                set.outputs[i].fill(0.0f);
                set.outputs[i][static_cast<std::size_t>(OutputPort::Thrust)] = -1.0f;
                continue;
            }
            body->budget.charge_uJ -= operations;
            body->heat_uJ += operations;
            brain_debit += operations;
            project_charge(*body, registry.get<MetabolismComponent>(set.entity[i]));
        }
        context.world().energy_economy().record_storage_effect(EnergyFlowKind::MetabolicDissipation,
                                                               -bio::energy_units(brain_debit));
    }
    auto step = [&](std::size_t i) {
        if (budgeted && !set.admitted[i]) return;
        GatherAffinityInputs(sense, set.entity[i], set.dt[i], set.state[i],
                             fold_change ? &set.olfaction[i] : nullptr, set.inputs[i]);
        genetics::StepAffinityBrain(*set.compiled[i], set.state[i], set.inputs[i], set.dt[i], set.outputs[i],
                                    sense.raw_optics ? BrainContractVersion::RawOpticsV1 : BrainContractVersion::SemanticV0);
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
        if (olfaction_pool != nullptr) {
            if (olfaction_pool->contains(entity)) {
                olfaction_pool->get(entity) = set.olfaction[i];
            } else {
                olfaction_pool->emplace(entity, set.olfaction[i]);
            }
        }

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
        decision.courtship = courtship;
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
