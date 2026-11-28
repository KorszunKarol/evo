#include "evolution/sim/motor_system.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/physics.h"

#include <algorithm>
#include <cmath>
#include <tuple>

#include "evolution/sim/environment/environment.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

namespace {

/// Distance from the body origin down to its lowest support point.
[[nodiscard]] double SupportClearance(const ColliderComponent &collider) noexcept {
  double half_height = collider.sphere.radius;
  if (collider.type == ShapeType::Aabb) {
    half_height = collider.aabb.half_extents.y;
  } else if (collider.type == ShapeType::CapsuleY) {
    half_height = collider.capsule.half_height + collider.capsule.radius;
  }
  return half_height - collider.offset.y;
}

constexpr double kGroundContactTolerance = 0.25;

}  // namespace

void MotorSystem::tick(SimulationContext &context) {
  auto &registry = context.registry();
  auto &world = context.world();
  auto &decisions = context.decisions();
  if (std::as_const(registry).storage<BiomechanicsV2>() == nullptr) return;
  namespace bio = biomechanics_v2;
  auto* bodies = &registry.storage<BiomechanicsV2>();
  auto& transforms = registry.storage<TransformComponent>();
  auto& velocities = registry.storage<KinematicsComponent>();
  auto& headings = registry.storage<HeadingComponent>();
  auto& metabolisms = registry.storage<MetabolismComponent>();
  auto& feeding_intents = registry.storage<FeedingIntent>();
  auto& locomotion_states = registry.storage<LocomotionStateComponent>();
  const auto& colliders = std::as_const(registry).storage<ColliderComponent>();
  const auto* terrain = world.terrain();
  const auto* water = std::as_const(world).water_map();
  const auto& committed_decisions = std::as_const(decisions);
  const auto total_charge = [&] {
    bio::Count sum = 0;
    for (const auto [entity, body] : bodies->each()) sum += body.budget.charge_uJ;
    return sum;
  };
  const auto before = total_charge();
  const auto drive = [&](entt::entity entity) {
    if (!bodies->contains(entity)) return;
    auto& body = bodies->get(entity);
    auto [transform, kinematics, heading, metabolism, feeding] =
        std::tie(transforms.get(entity), velocities.get(entity), headings.get(entity),
                 metabolisms.get(entity), feeding_intents.get(entity));
    const auto* decision = committed_decisions.try_get(entity);
    const bool active = decision != nullptr && decision->valid && body.budget.charge_uJ > 0;
    const double turn = active ? decision->turn : 0.0;
    const double thrust = active ? decision->throttle : 0.0;
    const double brake = active ? decision->brake : 0.0;
    feeding.request_eat = active && decision->eat;

    const auto& position = transform.position;
    const auto& velocity = kinematics.linear_velocity;
    const auto& forward = heading.forward;
    const double speed = std::hypot(velocity.x, velocity.z);
    const double ground = terrain != nullptr ? terrain->height(position.x, position.z) : 0.0;
    const double above_bed = position.y - SupportClearance(colliders->get(entity)) - ground;
    const bool grounded = above_bed <= kGroundContactTolerance;
    // A planned body meets the medium at its support plane: feet push on the ground only in
    // contact, and only the water that reaches the body pushes back on it.
    auto load = bio::MediumLoad{body.shape.force, body.shape.power, body.shape.drag,
                                body.shape.drag * std::pow(body.shape.arm, 3), 0.0, 0.0};
    if (body.has_plan) {
      const double immersion =
          water != nullptr ? std::max(0.0, water->depth(position.x, position.z) - std::max(0.0, above_bed)) : 0.0;
      load = bio::medium(body.geometry, immersion, speed);
      if (!grounded) {
        load.force_N = load.immersion * body.geometry.wet.force_N;
        load.power_W = load.immersion * body.geometry.wet.power_W;
      }
      // Archimedes buoyancy: body density equals water (1000 kg/m^3), so submerged volume offsets
      // gravity up to the waterline and damps vertical heave instead of pinning swimmers to sloped lakebeds.
      if (immersion > 0.0) {
        const double eq_sub = std::max(0.02, body.geometry.hip_m + 0.85 * body.geometry.trunk_width_m);
        const double sub_ratio = std::clamp(immersion / eq_sub, 0.0, 1.35);
        const double buoyant_N = body.shape.kg * 9.81 * sub_ratio;
        const double heave_damp_N = -body.shape.kg * 6.0 * std::clamp(immersion / eq_sub, 0.0, 1.0) * velocity.y;
        kinematics.accumulated_force.y += buoyant_N + heave_damp_N;
      }
    }
    const bool reacts = body.has_plan ? load.force_N > 0.0 : grounded;
    const double force = load.force_N;
    const double braking_force = speed > 0.0 ? force * brake / speed : 0.0;
    bio::Motion motion{position.x, position.z, velocity.x, velocity.z,
                       std::atan2(forward.z, forward.x), body.yaw_rate};
    // Neuromuscular yaw-rate & foot-traction control: map turn (-1..1) to a grip-limited
    // target angular velocity and damp sideslip instead of applying unbounded raw torque
    // (which spun low-inertia bodies to >40 rad/s and exhausted power in rotational heat).
    const double v_fwd = velocity.x * forward.x + velocity.z * forward.z;
    const double v_lat = velocity.z * forward.x - velocity.x * forward.z;
    const double grip = body.has_plan ? force / body.shape.kg : 0.85 * 9.81;
    const double max_yaw_rate = std::min(3.5, grip / std::max(speed, 1.0));
    const double omega_target = (1.0 - brake) * turn * max_yaw_rate;
    const double yaw_demand = std::clamp(
        body.shape.inertia * (omega_target - body.yaw_rate) / 0.10,
        -force * body.shape.arm, force * body.shape.arm);
    const double lat_demand = std::clamp(
        -body.shape.kg * v_lat / 0.15 - braking_force * v_lat,
        -0.6 * force, 0.6 * force);
    const bio::LocomotionWrenchV2 demand{
        force * thrust - braking_force * v_fwd,
        lat_demand,
        yaw_demand,
    };
    const auto work = bio::step(body.shape, load, motion, reacts ? demand : bio::LocomotionWrenchV2{},
                                body.budget.charge_uJ);
    // Physics owns world position and consumes this impulse before collision resolution.
    kinematics.linear_velocity.x = motion.vx;
    kinematics.linear_velocity.z = motion.vy;
    heading.forward = {std::cos(motion.heading), 0.0, std::sin(motion.heading)};
    body.yaw_rate = motion.omega;
    body.budget.charge_uJ -= work.debit;
    body.heat_uJ += work.heat;
    body.kinetic_uJ = bio::kinetic(body.shape, motion);
    project_charge(body, metabolism);
    if (locomotion_states.contains(entity)) {
      locomotion_states.get(entity).speed_fraction = body.shape.terminal > 0.0
          ? std::min(1.0, std::hypot(motion.vx, motion.vy) / body.shape.terminal) : 0.0;
    }
  };
  if (const auto* table = world.creature_frame_table(); table != nullptr && !table->entity.empty()) {
    if (auto* jobs = context.jobs(); jobs != nullptr && jobs->worker_count() > 0 && table->size() >= 48) {
      jobs->parallel_for(table->size(), 24, [&](std::size_t row) { drive(table->entity[row]); });
    } else {
      for (const auto entity : table->entity) drive(entity);
    }
  } else {
    for (const auto entity : registry.view<BiomechanicsV2>()) drive(entity);
  }
  world.energy_economy().record_storage_effect(EnergyFlowKind::LocomotionDissipation,
                                              bio::energy_units(total_charge() - before));
}

}  // namespace evolution::sim
