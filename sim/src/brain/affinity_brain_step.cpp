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
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/ecology.h"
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
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"
#include "evolution/sim/temporal_bucketer.h"


#include "evolution/sim/brain_input_features.h"
#include "evolution/sim/scent_sensing.h"
#include "evolution/sim/scent_system.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {
using namespace brain_input_features;

namespace {

// Read-only inputs every AffinityBrain gather needs; safe to share across worker threads.
struct AffinitySenseContext {
    const entt::registry& registry;
    const Terrain* terrain;
    const WaterMap* water;
    const flora_v3::World* flora;
    const ScentFieldsView* scent;
    std::uint64_t tick;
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

    const auto& pos = transform.position;
    if (const auto* water = sense.water) {
        // Depth whiskers on the boundary-whisker geometry (2 m ahead, +-0.6 rad), saturating at 1 m.
        constexpr double kWhiskerLen = 2.0;
        constexpr double c6 = 0.8253356149096783;
        constexpr double s6 = 0.5646424733950354;
        const double wlx = pos.x + (fx * c6 + lx * s6) * kWhiskerLen;
        const double wlz = pos.z + (fz * c6 + lz * s6) * kWhiskerLen;
        const double wrx = pos.x + (fx * c6 - lx * s6) * kWhiskerLen;
        const double wrz = pos.z + (fz * c6 - lz * s6) * kWhiskerLen;
        in[static_cast<std::size_t>(InputPort::WaterDepthL)] =
            static_cast<float>(std::clamp(water->depth(wlx, wlz), 0.0, 1.0));
        in[static_cast<std::size_t>(InputPort::WaterDepthR)] =
            static_cast<float>(std::clamp(water->depth(wrx, wrz), 0.0, 1.0));
        // Felt immersion: the water above the support plane, through the same medium law the
        // motor applies (MotorSystem::tick), so the sense reports the load the body actually meets.
        const auto* body = registry.try_get<BiomechanicsV2>(entity);
        const auto* collider = registry.try_get<ColliderComponent>(entity);
        if (body != nullptr && body->has_plan && collider != nullptr) {
            const double clearance = (collider->type == ShapeType::Aabb ? collider->aabb.half_extents.y
                                      : collider->type == ShapeType::CapsuleY
                                          ? collider->capsule.half_height + collider->capsule.radius
                                          : collider->sphere.radius) - collider->offset.y;
            const double bed = sense.terrain != nullptr ? sense.terrain->height(pos.x, pos.z) : 0.0;
            const double above_bed = std::max(0.0, pos.y - clearance - bed);
            const double immersion = std::max(0.0, water->depth(pos.x, pos.z) - above_bed);
            in[static_cast<std::size_t>(InputPort::Immersion)] =
                static_cast<float>(biomechanics_v2::medium(body->geometry, immersion, 0.0).immersion);
        }
        const auto* drink = registry.try_get<DrinkIntent>(entity);
        const double reach = drink != nullptr ? drink->reach : 1.5;
        const bool reachable = water->is_water(pos.x, pos.z) ||
            (reach > 0.0 && (water->is_water(pos.x + reach, pos.z) ||
                             water->is_water(pos.x - reach, pos.z) ||
                             water->is_water(pos.x, pos.z + reach) ||
                             water->is_water(pos.x, pos.z - reach)));
        in[static_cast<std::size_t>(InputPort::WaterInReach)] = reachable ? 1.0f : 0.0f;
    }

    if (const auto* optics = registry.try_get<RawOpticsComponent>(entity)) {
        in[static_cast<std::size_t>(InputPort::FoodInReach)] = optics->plant_touch ? 1.0f : 0.0f;
        in[static_cast<std::size_t>(InputPort::PreyInReach)] = optics->animal_touch ? 1.0f : 0.0f;
        for (std::size_t band = 0; band < OpticalPorts{}.size(); ++band) {
            const float scale = band < 3 ? 1.0f : 1.0f / 255.0f;
            in[kRawOpticalInputStart + 2 * band] = scale * optics->pools[0][band];
            in[kRawOpticalInputStart + 2 * band + 1] = scale * optics->pools[1][band];
        }
    }

    if (const auto* flora = sense.flora; flora != nullptr && flora->width > 0 && flora->depth > 0) {
        const auto canopy_shade_at = [&](double x, double z) {
            return std::clamp(1.0f - flora->irradiance[flora->cell_at(x, z)], 0.0f, 1.0f);
        };
        constexpr double kCanopyReach = 1.5;
        in[static_cast<std::size_t>(InputPort::UnderCover)] = canopy_shade_at(pos.x, pos.z);
        in[static_cast<std::size_t>(InputPort::CoverCanopyL)] =
            canopy_shade_at(pos.x + lx * kCanopyReach, pos.z + lz * kCanopyReach);
        in[static_cast<std::size_t>(InputPort::CoverCanopyR)] =
            canopy_shade_at(pos.x - lx * kCanopyReach, pos.z - lz * kCanopyReach);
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
    const auto* flora_view = registry.ctx().find<FloraV3View>();
    const AffinitySenseContext sense{
        .registry = std::as_const(registry),
        .terrain = context.world().terrain(),
        .water = context.world().water_map(),
        .flora = flora_view != nullptr ? flora_view->world : nullptr,
        .scent = scent_view,
        .tick = context.tick_count(),
    };
    // Network operations are paid from the charge, after the optics already exposed this tick.
    namespace bio = biomechanics_v2;
    bio::Count brain_debit = 0;
    {
        set.admitted.assign(count, true);
        for (std::size_t i = 0; i < count; ++i) {
            auto* body = registry.try_get<BiomechanicsV2>(set.entity[i]);
            if (body == nullptr) continue;
            const auto& brain = *set.compiled[i];
            const auto operations = static_cast<std::uint32_t>(
                4 * brain.edges.size() * brain.affinity_dim + 16 * brain.non_input_count());
            const auto occupied = body->optical_ops;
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
        if (!set.admitted[i]) return;
        GatherAffinityInputs(sense, set.entity[i], set.dt[i], set.state[i],
                             fold_change ? &set.olfaction[i] : nullptr, set.inputs[i]);
        genetics::StepAffinityBrain(*set.compiled[i], set.state[i], set.inputs[i], set.dt[i], set.outputs[i],
                                    /*mirror_paired_sums=*/true);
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
