#include "evolution/sim/motor_system.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/plant.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "evolution/sim/environment/compaction_grid.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/telemetry_system.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

namespace {

constexpr double kPi = 3.14159265358979323846;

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

[[nodiscard]] double ClampEnergy(double value, double max_value) noexcept {
  return std::clamp(value, 0.0, max_value);
}

[[nodiscard]] double planar_length_sq(const Vec3 &v) noexcept {
  return v.x * v.x + v.z * v.z;
}

[[nodiscard]] double clamp01(double value) noexcept {
  return std::clamp(value, 0.0, 1.0);
}

[[nodiscard]] Vec3 normalize_xz(const Vec3 &v, const Vec3 &fallback = Vec3{
                                                   1.0, 0.0, 0.0}) noexcept {
  const double len_sq = v.x * v.x + v.z * v.z;
  if (len_sq <= 1e-12 || !std::isfinite(len_sq)) {
    return fallback;
  }
  const double inv_len = 1.0 / std::sqrt(len_sq);
  return Vec3{v.x * inv_len, 0.0, v.z * inv_len};
}

[[nodiscard]] Vec3 rotate_xz(const Vec3 &forward, double angle) noexcept {
  const double c = std::cos(angle);
  const double s = std::sin(angle);
  return normalize_xz(
      Vec3{forward.x * c - forward.z * s, 0.0, forward.x * s + forward.z * c},
      forward);
}

[[nodiscard]] double dot_xz(const Vec3 &a, const Vec3 &b) noexcept {
  return a.x * b.x + a.z * b.z;
}

[[nodiscard]] double signed_alignment_to_bearing(const Vec3 &forward,
                                                 const Vec3 &velocity,
                                                 double bearing_norm) noexcept {
  const Vec3 target =
      rotate_xz(forward, std::clamp(bearing_norm, -1.0, 1.0) * kPi);
  const Vec3 move_dir = normalize_xz(velocity, Vec3{0.0, 0.0, 0.0});
  const double len_sq = move_dir.x * move_dir.x + move_dir.z * move_dir.z;
  if (len_sq <= 1e-12) {
    return 0.0;
  }
  return std::clamp(dot_xz(target, move_dir), -1.0, 1.0);
}

[[nodiscard]] double signed_turn_to_direction(const Vec3 &forward,
                                              const Vec3 &target_dir) noexcept {
  const Vec3 f = normalize_xz(forward);
  const Vec3 t = normalize_xz(target_dir, f);
  const double cross = f.x * t.z - f.z * t.x;
  const double dot = std::clamp(dot_xz(f, t), -1.0, 1.0);
  return std::clamp(std::atan2(cross, dot) / kPi, -1.0, 1.0);
}

struct MotorWorkItem {
  entt::entity entity{entt::null};
  TransformComponent transform{};
  KinematicsComponent kinematics{};
  MetabolismComponent metabolism{};
  DecisionSnapshot decision{};
  bool has_decision{false};
  bool has_diet{false};
  DietComponent diet{};
  bool has_feeding{false};
  FeedingIntent feeding{};
  bool has_pursuit{false};
  PursuitComponent pursuit{};
  bool has_combat{false};
  CombatComponent combat{};
  bool has_heading{false};
  HeadingComponent heading{};
  bool has_locomotion_intent{false};
  LocomotionIntentComponent locomotion_intent{};
  bool has_locomotion_state{false};
  LocomotionStateComponent locomotion_state{};
  bool has_locomotion_traits{false};
  LocomotionTraitsComponent locomotion_traits{};
  bool has_perception{false};
  PerceptionSnapshot perception{};
  bool has_genome{false};
  GenomeHandleComponent genome{};
  bool has_debug_actuation{false};
  double support_clearance{0.0};
};

struct MotorWorkResult {
  entt::entity entity{entt::null};
  Vec3 force_delta{0.0, 0.0, 0.0};
  Vec3 linear_velocity{};
  double energy{0.0};
  bool apply_heading{false};
  HeadingComponent heading{};
  bool apply_locomotion_intent{false};
  LocomotionIntentComponent locomotion_intent{};
  bool apply_locomotion_state{false};
  LocomotionStateComponent locomotion_state{};
  bool request_eat{false};
  bool request_attack{false};
  bool reset_debug_actuation{false};
  bool jumped{false};
  double traffic_deposit{0.0};
  ActuationData actuation{};
};

void warm_motor_component_pools(entt::registry &registry) {
  (void)registry.storage<ActuationComponent>();
  (void)registry.storage<CombatComponent>();
  (void)registry.storage<DietComponent>();
  (void)registry.storage<FeedingIntent>();
  (void)registry.storage<GenomeHandleComponent>();
  (void)registry.storage<HeadingComponent>();
  (void)registry.storage<KinematicsComponent>();
  (void)registry.storage<LocomotionIntentComponent>();
  (void)registry.storage<LocomotionStateComponent>();
  (void)registry.storage<LocomotionTraitsComponent>();
  (void)registry.storage<MetabolismComponent>();
  (void)registry.storage<PlantComponent>();
  (void)registry.storage<PursuitComponent>();
  (void)registry.storage<TransformComponent>();
}

[[nodiscard]] MotorWorkResult
compute_motor_item(entt::registry &registry, const SimulationWorld &world,
                   const MotorWorkItem &item, double fixed_dt,
                   double jump_impulse, double predation_pursuit_blend,
                   const CompactionGrid *trails) {
  MotorWorkResult result{
      .entity = item.entity,
      .force_delta = Vec3{0.0, 0.0, 0.0},
      .linear_velocity = item.kinematics.linear_velocity,
      .energy = item.metabolism.energy,
      .actuation =
          ActuationData{.entity_id = static_cast<std::uint32_t>(item.entity)},
  };

  double turn = item.has_decision ? item.decision.turn : 0.0;
  double throttle = item.has_decision ? item.decision.throttle : 0.0;
  double brake = item.has_decision ? item.decision.brake : 0.0;
  double strafe = item.has_decision ? item.decision.strafe : 0.0;
  double desired_speed = item.has_decision ? item.decision.desired_speed : 0.0;
  const bool want_jump = item.has_decision ? item.decision.jump : false;
  bool want_eat = item.has_decision ? item.decision.eat : false;
  bool want_attack = item.has_decision ? item.decision.attack : false;

  const double inverse_mass = item.kinematics.inverse_mass;
  const double mass = (inverse_mass > 1e-8) ? 1.0 / inverse_mass : 0.0;

  Vec3 planar_force{0.0, 0.0, 0.0};
  double total_cost = 0.0;
  float speed_fraction = 0.0F;
  float water_alignment = 0.0F;
  std::uint8_t locomotion_mode =
      static_cast<std::uint8_t>(LocomotionMode::Ground);
  // Ground contact is measured from the body's support point to the terrain
  // under it, so it holds on any terrain elevation and for any body size.
  const auto *ground_terrain = world.terrain();
  const double ground_y = ground_terrain != nullptr
                              ? ground_terrain->height(item.transform.position.x,
                                                       item.transform.position.z)
                              : 0.0;
  const bool grounded = item.transform.position.y - item.support_clearance - ground_y <=
                        kGroundContactTolerance;

  {
    HeadingComponent heading =
        item.has_heading ? item.heading : HeadingComponent{};
    LocomotionIntentComponent intent = item.has_locomotion_intent
                                           ? item.locomotion_intent
                                           : LocomotionIntentComponent{};
    LocomotionStateComponent state = item.has_locomotion_state
                                         ? item.locomotion_state
                                         : LocomotionStateComponent{};
    const LocomotionTraitsComponent locomotion =
        item.has_locomotion_traits ? item.locomotion_traits
                                   : LocomotionTraitsComponent{};

    const double pursuit_blend = std::clamp(predation_pursuit_blend, 0.0, 1.0);
    if (pursuit_blend > 0.0 && item.has_diet && item.diet.type == DietType::Carnivore &&
        item.metabolism.energy + 1e-6 < item.metabolism.max_energy &&
        item.has_pursuit && item.has_combat &&
        item.pursuit.target_entity != entt::null &&
        registry.valid(item.pursuit.target_entity)) {
      if (const auto *target_transform =
              registry.try_get<TransformComponent>(item.pursuit.target_entity)) {
        const Vec3 delta = target_transform->position - item.transform.position;
        const double len_sq = planar_length_sq(delta);
        const double len = std::sqrt(std::max(0.0, len_sq));
        const double attack_dist = std::max(0.1, item.combat.attack_reach);
        want_attack = true;
        if (len <= attack_dist) {
          throttle *= (1.0 - pursuit_blend);
          desired_speed *= (1.0 - pursuit_blend);
          brake = std::clamp(brake + pursuit_blend, 0.0, 1.0);
        } else if (len_sq > 1e-9) {
          const Vec3 toward_prey = normalize_xz(delta);
          const double prey_turn = signed_turn_to_direction(heading.forward, toward_prey);
          turn = std::clamp(turn * (1.0 - pursuit_blend) + prey_turn * pursuit_blend,
                            -1.0,
                            1.0);
          throttle = std::clamp(throttle * (1.0 - pursuit_blend) + pursuit_blend,
                                0.0,
                                1.0);
          desired_speed = std::clamp(desired_speed * (1.0 - pursuit_blend) + pursuit_blend,
                                     0.0,
                                     1.0);
          brake *= (1.0 - pursuit_blend);
          strafe = std::clamp(strafe * (1.0 - pursuit_blend) + prey_turn * pursuit_blend * 0.35,
                              -1.0,
                              1.0);
        }
      }
    }

    const auto *motor_tuning = world.evolution_tuning();
    const bool hungry_eater = (motor_tuning == nullptr || motor_tuning->scripted_drives) && want_eat &&
                              item.has_diet && item.metabolism.energy + 1e-6 < item.metabolism.max_energy;
    double food_confidence = 0.0;
    if (hungry_eater && item.diet.type == DietType::Herbivore && item.has_perception) {
      food_confidence = item.perception.reachable_food_confidence;
    } else if (hungry_eater && item.diet.type == DietType::Carnivore) {
      // A carnivore braces over a carcass in its bite reach as a grazer does over a plant.
      const auto *const *carcasses = registry.ctx().find<CarcassField *>();
      const auto *feeding = registry.try_get<FeedingIntent>(item.entity);
      if (carcasses != nullptr && feeding != nullptr &&
          (*carcasses)->nearest_within(item.transform.position, feeding->reach) != nullptr) {
        food_confidence = 1.0;
      }
    }
    if (food_confidence > 0.05) {
      const double graze_brace = std::clamp(0.25 + 0.70 * food_confidence, 0.0, 0.92);
      throttle *= (1.0 - 0.80 * graze_brace);
      strafe *= (1.0 - 0.45 * graze_brace);
      desired_speed *= (1.0 - 0.86 * graze_brace);
      brake = std::clamp(std::max(brake, 0.20 + 0.65 * graze_brace), 0.0, 1.0);
    }

    turn = std::clamp(turn, -1.0, 1.0);
    throttle = clamp01(throttle);
    brake = clamp01(brake);
    strafe = std::clamp(strafe, -1.0, 1.0);
    desired_speed = clamp01(std::max(desired_speed, throttle));

    intent.turn = turn;
    intent.throttle = throttle;
    intent.brake = brake;
    intent.strafe = strafe;
    intent.desired_speed = desired_speed;
    intent.jump = want_jump;

    const auto *terrain = world.terrain();
    const auto *water_map = world.water_map();
    double water_depth = 0.0;
    if (water_map != nullptr) {
      water_depth = water_map->depth(item.transform.position.x,
                                     item.transform.position.z);
    }
    // Legs keep a body walking until the water reaches its wading depth.
    const bool swimming = water_depth > std::max(0.20, locomotion.wading_depth);
    state.mode = swimming   ? LocomotionMode::Swimming
                 : grounded ? LocomotionMode::Ground
                            : LocomotionMode::Airborne;
    locomotion_mode = static_cast<std::uint8_t>(state.mode);

    heading.forward = normalize_xz(heading.forward);
    // Turning is limited by grip: lateral acceleration v*omega cannot exceed what
    // the feet hold (~0.6 g x traction), so fast bodies arc instead of snapping
    // round on the spot. Slow bodies keep their full turn rate.
    const double speed_now = std::sqrt(result.linear_velocity.x * result.linear_velocity.x +
                                       result.linear_velocity.z * result.linear_velocity.z);
    constexpr double kGravityAcceleration = 9.81;
    const double grip_turn = 0.6 * kGravityAcceleration * std::max(0.05, locomotion.traction) /
                             std::max(speed_now, 0.5);
    const double max_turn = std::min(std::max(0.0, locomotion.turn_rate), grip_turn) * fixed_dt;
    heading.forward = rotate_xz(
        heading.forward, std::clamp(turn * max_turn, -max_turn, max_turn));

    // Positive strafe is to the left, the same side as positive turn, bearing and the
    // brain's lateral output (it pushed right before, against the turn).
    const Vec3 left{-heading.forward.z, 0.0, heading.forward.x};
    Vec3 wish_dir = heading.forward * throttle +
                    left * (strafe * locomotion.lateral_power);
    wish_dir = normalize_xz(wish_dir, heading.forward);

    double water_factor = 1.0;
    if (swimming) {
      water_factor =
          std::clamp(0.42 + 0.46 * locomotion.aquatic_mobility, 0.25, 1.15);
    } else if (water_depth > 0.0) {
      // Wading drag grows with the submerged fraction of the legs.
      const double submerged =
          std::clamp(water_depth / std::max(0.20, locomotion.wading_depth), 0.0, 1.0);
      water_factor = std::clamp(1.0 - 0.45 * submerged +
                                    0.18 * locomotion.aquatic_mobility * submerged,
                                0.45, 1.05);
    }

    double slope_factor = 1.0;
    if (terrain != nullptr) {
      const Vec3 normal =
          terrain->normal(item.transform.position.x, item.transform.position.z);
      const Vec3 uphill{-normal.x, 0.0, -normal.z};
      const double uphill_alignment = std::max(
          0.0, dot_xz(normalize_xz(uphill, Vec3{0.0, 0.0, 0.0}), wish_dir));
      const double slope_mag = std::clamp(
          std::sqrt(std::max(0.0, 1.0 - normal.y * normal.y)), 0.0, 1.0);
      slope_factor = std::clamp(1.0 - uphill_alignment * slope_mag *
                                          locomotion.slope_penalty,
                                0.35, 1.0);
    }

    const double traction = std::clamp(
        locomotion.traction * (swimming ? water_factor : 1.0), 0.05, 1.6);
    const double max_speed = std::clamp(
        locomotion.max_speed * water_factor * slope_factor,
        0.1,
        kMaximumPlanarSpeed);
    // Brake into corners: the requested turn rate is only reachable below the speed
    // grip allows for it (v = a_grip / omega). A body-level reflex, like a
    // runner slowing for a bend; without it grip-limited bodies orbited targets.
    const double requested_turn = std::abs(turn) * std::max(0.0, locomotion.turn_rate);
    const double corner_speed =
        requested_turn > 1e-3
            ? 0.6 * kGravityAcceleration * std::max(0.05, locomotion.traction) / requested_turn
            : max_speed;
    const double target_speed = std::min(max_speed * desired_speed, std::max(0.3, corner_speed));
    const Vec3 planar_velocity{result.linear_velocity.x, 0.0,
                               result.linear_velocity.z};
    const double current_forward_speed = dot_xz(planar_velocity, wish_dir);
    const double speed_error = target_speed - current_forward_speed;
    const double accel =
        speed_error >= 0.0 ? locomotion.acceleration : locomotion.braking;
    const double drive = std::clamp(speed_error / std::max(1e-6, fixed_dt),
                                    -locomotion.braking, accel) *
                         traction;
    planar_force += wish_dir * (drive * mass);
    // Standing feet hold the body on a slope: cancel the downhill pull of gravity
    // (g_t = g sin theta) while grounded, up to what grip holds (mu ~ traction).
    // Contact friction under walking bodies is low (traction lives here), so
    // without this bodies slid downhill at several m/s.
    if (grounded && terrain != nullptr) {
      const Vec3 n = terrain->normal(item.transform.position.x, item.transform.position.z);
      const double ny = std::clamp(n.y, 0.0, 1.0);
      // Downhill component of gravity along the surface: g_t = -g * (up - n * n.y).
      const Vec3 downhill{n.x * ny * kGravityAcceleration, 0.0, n.z * ny * kGravityAcceleration};
      const double pull = std::sqrt(downhill.x * downhill.x + downhill.z * downhill.z);
      const double hold_limit = std::max(0.05, locomotion.traction) * ny * kGravityAcceleration;
      const double hold = pull > 1e-9 ? std::min(1.0, hold_limit / pull) : 0.0;
      planar_force += downhill * (-hold * mass);
    }
    if (brake > 1e-6) {
      planar_force += planar_velocity * (-std::clamp(brake, 0.0, 1.0) *
                                         locomotion.braking * mass);
    }

    // Explicit fusion pins the historical rounding independently of compiler contraction.
    const double speed = std::sqrt(std::fma(planar_velocity.x, planar_velocity.x,
                                            planar_velocity.z * planar_velocity.z));
    state.speed_fraction = std::clamp(speed / max_speed, 0.0, 1.0);
    const double effort =
        std::abs(drive) * (throttle + 0.45 * std::abs(strafe)) +
        brake * locomotion.braking * state.speed_fraction;
    const double efficiency =
        std::clamp(locomotion.movement_efficiency, 0.25, 2.0);
    const double water_cost =
        swimming
            ? 1.35 - 0.35 * std::clamp(locomotion.aquatic_mobility, 0.0, 1.55)
            : 1.0;
    // Holding speed costs energy, not only changing it: about the basal rate at a
    // cruising pace (~45 % of top speed, the trot range) and rising steeply above
    // it (~12x basal at a full sprint). Without this term steady running was free
    // once reached, and creatures sprinted everywhere.
    const double cruise_speed = std::max(0.2, 0.45 * locomotion.max_speed);
    const double pace = speed / cruise_speed;
    const double sprint = std::max(0.0, pace - 1.0);
    double sustained_power = std::max(0.0, item.metabolism.basal_rate) * pace *
                             (1.0 + 3.0 * sprint * sprint);
    // A game trail eases only the sustained gait, and only underfoot on the ground: effort and
    // jumps keep their price, and force and target speed are unchanged.
    if (trails != nullptr && state.mode == LocomotionMode::Ground) {
      const double exposure =
          trails->exposure(item.transform.position.x, item.transform.position.z);
      if (exposure > 0.0) {
        sustained_power *= 1.0 - trails->gait_discount() * exposure;
      }
    }
    const double move_cost = (effort * kLocomotionEnergyPerEffortSecond + sustained_power) *
                             water_cost * locomotion.transport_cost_scale /
                             efficiency;
    total_cost = move_cost * fixed_dt;

    speed_fraction = static_cast<float>(state.speed_fraction);
    if ((throttle + std::abs(strafe)) > 0.25 && speed < 0.08) {
      state.stuck_time_s += fixed_dt;
    } else {
      state.stuck_time_s = std::max(0.0, state.stuck_time_s - fixed_dt * 2.0);
    }
    const double displacement = std::sqrt(
        planar_length_sq(item.transform.position - state.last_position));
    if (target_speed > 1e-6) {
      const double sample = std::clamp(
          displacement / std::max(1e-6, target_speed * fixed_dt), 0.0, 1.0);
      // Exponential moving average: this is recent efficiency, not a lifetime sum.
      state.path_efficiency_accum =
          0.9 * state.path_efficiency_accum + 0.1 * sample;
    }
    if (item.has_perception &&
        item.perception.nearest_drinkable_water_confidence > 0.0) {
      water_alignment = static_cast<float>(signed_alignment_to_bearing(
          heading.forward, planar_velocity,
          item.perception.nearest_drinkable_water_bearing_rel));
      state.water_alignment_accum += water_alignment;
      ++state.water_alignment_samples;
    }
    state.last_position = item.transform.position;
    state.movement_cost_last = total_cost;

    result.apply_heading = true;
    result.heading = heading;
    result.apply_locomotion_intent = true;
    result.locomotion_intent = intent;
    result.apply_locomotion_state = true;
    result.locomotion_state = state;
  }

  result.force_delta += planar_force;

  bool jump_applied = false;
  // One impulse per take-off: a body already rising is not re-launched.
  if (want_jump && grounded && item.kinematics.linear_velocity.y <= 0.0) {
    const double jump_force = jump_impulse * mass;
    result.force_delta += Vec3{0.0, jump_force, 0.0};
    jump_applied = true;
  }

  const double jump_cost = jump_applied ? 5.0 : 0.0;
  total_cost += jump_cost * fixed_dt;
  result.energy = ClampEnergy(item.metabolism.energy - total_cost,
                              item.metabolism.max_energy);

  const double speed =
      std::sqrt(result.linear_velocity.x * result.linear_velocity.x +
                result.linear_velocity.z * result.linear_velocity.z);
  result.traffic_deposit = std::min(0.08, speed * fixed_dt * 0.025);
  result.request_eat = want_eat;
  result.request_attack = want_attack;
  result.reset_debug_actuation = item.has_debug_actuation;
  result.jumped = jump_applied;

  result.actuation.force_x = static_cast<float>(planar_force.x);
  result.actuation.force_z = static_cast<float>(planar_force.z);
  result.actuation.turn = static_cast<float>(turn);
  result.actuation.throttle = static_cast<float>(throttle);
  result.actuation.brake = static_cast<float>(brake);
  result.actuation.strafe = static_cast<float>(strafe);
  result.actuation.desired_speed = static_cast<float>(desired_speed);
  result.actuation.speed_fraction = speed_fraction;
  result.actuation.stuck_time_s =
      result.apply_locomotion_state
          ? static_cast<float>(result.locomotion_state.stuck_time_s)
          : 0.0F;
  result.actuation.water_alignment = water_alignment;
  // Telemetry schema field; 1 = brain-driven locomotion (the only model now).
  result.actuation.movement_model = 1U;
  result.actuation.locomotion_mode = locomotion_mode;
  result.actuation.movement_cost = static_cast<float>(total_cost);
  result.actuation.jumped = jump_applied;
  if (item.has_genome) {
    result.actuation.genome_id = item.genome.id;
  }
  return result;
}

} // namespace

MotorSystem::MotorSystem(double jump_impulse, double predation_pursuit_blend) noexcept
    : jump_impulse_(jump_impulse),
      predation_pursuit_blend_(std::clamp(predation_pursuit_blend, 0.0, 1.0)) {}

void MotorSystem::tick(SimulationContext &context) {
  auto &registry = context.registry();
  auto &world = context.world();
  auto &decisions = context.decisions();
  if (auto* pool = std::as_const(registry).storage<BiomechanicsV2>(); pool != nullptr && !pool->empty()) {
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
      const double braking_force = speed > 0.0 ? body.shape.force * brake / speed : 0.0;
      const double ground = terrain != nullptr ? terrain->height(position.x, position.z) : 0.0;
      const double clearance = SupportClearance(colliders->get(entity));
      const bool grounded = position.y - clearance - ground <= kGroundContactTolerance;
      bio::Motion motion{position.x, position.z, velocity.x, velocity.z,
                         std::atan2(forward.z, forward.x), body.yaw_rate};
      // Neuromuscular yaw-rate & foot-traction control: map turn (-1..1) to a grip-limited
      // target angular velocity and damp sideslip instead of applying unbounded raw torque
      // (which spun low-inertia bodies to >40 rad/s and exhausted power in rotational heat).
      const double v_fwd = velocity.x * forward.x + velocity.z * forward.z;
      const double v_lat = velocity.z * forward.x - velocity.x * forward.z;
      const double max_yaw_rate = std::min(3.5, 0.85 * 9.81 / std::max(speed, 1.0));
      const double omega_target = (1.0 - brake) * turn * max_yaw_rate;
      const double yaw_demand = std::clamp(
          body.shape.inertia * (omega_target - body.yaw_rate) / 0.10,
          -body.shape.force * body.shape.arm, body.shape.force * body.shape.arm);
      const double lat_demand = std::clamp(
          -body.shape.kg * v_lat / 0.15 - braking_force * v_lat,
          -0.6 * body.shape.force, 0.6 * body.shape.force);
      const bio::LocomotionWrenchV2 demand{
          body.shape.force * thrust - braking_force * v_fwd,
          lat_demand,
          yaw_demand,
      };
      const auto work = bio::step(body.shape, motion, grounded ? demand : bio::LocomotionWrenchV2{},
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
    return;
  }
  warm_motor_component_pools(registry);
  std::vector<MotorWorkItem> items;
  if (const auto *creature_table = world.creature_frame_table()) {
    items.reserve(creature_table->size());
  } else {
    auto view = registry.view<KinematicsComponent, MetabolismComponent,
                              TransformComponent>();
    items.reserve(view.size_hint());
  }

  auto append_item = [&](entt::entity entity) {
    const auto *kinematics = registry.try_get<KinematicsComponent>(entity);
    const auto *metabolism = registry.try_get<MetabolismComponent>(entity);
    const auto *transform = registry.try_get<TransformComponent>(entity);
    if (kinematics == nullptr || metabolism == nullptr || transform == nullptr) {
      return;
    }
    const auto *decision = decisions.try_get(entity);
    const auto *diet = registry.try_get<DietComponent>(entity);
    const auto *feeding = registry.try_get<FeedingIntent>(entity);
    const auto *pursuit = registry.try_get<PursuitComponent>(entity);
    const auto *combat = registry.try_get<CombatComponent>(entity);
    const auto *genome = registry.try_get<GenomeHandleComponent>(entity);
    const auto *perception = context.perception().try_get(entity);

    MotorWorkItem item{
        .entity = entity,
        .transform = *transform,
        .kinematics = *kinematics,
        .metabolism = *metabolism,
        .decision = decision != nullptr ? *decision : DecisionSnapshot{},
        .has_decision = decision != nullptr,
        .has_diet = diet != nullptr,
        .diet = diet != nullptr ? *diet : DietComponent{},
        .has_feeding = feeding != nullptr,
        .feeding = feeding != nullptr ? *feeding : FeedingIntent{},
        .has_pursuit = pursuit != nullptr,
        .pursuit = pursuit != nullptr ? *pursuit : PursuitComponent{},
        .has_combat = combat != nullptr,
        .combat = combat != nullptr ? *combat : CombatComponent{},
        .has_perception = perception != nullptr,
        .perception =
            perception != nullptr ? *perception : PerceptionSnapshot{},
        .has_genome = genome != nullptr,
        .genome = genome != nullptr ? *genome : GenomeHandleComponent{},
        .has_debug_actuation = registry.all_of<ActuationComponent>(entity),
    };
    if (const auto *collider = registry.try_get<ColliderComponent>(entity)) {
      item.support_clearance = SupportClearance(*collider);
    }
    {
      item.has_heading = true;
      item.heading = registry.get_or_emplace<HeadingComponent>(entity);
      item.has_locomotion_intent = true;
      item.locomotion_intent =
          registry.get_or_emplace<LocomotionIntentComponent>(entity);
      item.has_locomotion_state = true;
      item.locomotion_state =
          registry.get_or_emplace<LocomotionStateComponent>(entity);
      if (const auto *traits =
              registry.try_get<LocomotionTraitsComponent>(entity)) {
        item.has_locomotion_traits = true;
        item.locomotion_traits = *traits;
      }
    }
    items.push_back(item);
  };

  if (const auto *creature_table = world.creature_frame_table();
      creature_table != nullptr && !creature_table->entity.empty()) {
    for (const entt::entity entity : creature_table->entity) {
      append_item(entity);
    }
  } else {
    auto view = registry.view<KinematicsComponent, MetabolismComponent,
                              TransformComponent>();
    for (auto entity : view) {
      append_item(entity);
    }
  }

  if (items.empty()) {
    return;
  }

  const auto *trail_view = registry.ctx().find<CompactionGridView>();
  const CompactionGrid *trails = trail_view != nullptr ? trail_view->grid : nullptr;
  std::vector<MotorWorkResult> results(items.size());
  auto compute = [&](std::size_t i) {
    results[i] = compute_motor_item(registry, world, items[i], context.fixed_dt(),
                                    jump_impulse_, predation_pursuit_blend_, trails);
  };

  JobSystem *jobs = context.jobs();
  constexpr std::size_t kParallelMinEntities = 96;
  constexpr std::size_t kParallelGrainSize = 24;
  if (jobs != nullptr && jobs->worker_count() > 0 &&
      items.size() >= kParallelMinEntities) {
    jobs->parallel_for(items.size(), kParallelGrainSize, compute);
  } else {
    for (std::size_t i = 0; i < items.size(); ++i) {
      compute(i);
    }
  }

  double locomotion_energy_delta = 0.0;
  for (const auto &result : results) {
    if (!registry.valid(result.entity)) {
      continue;
    }
    auto *kinematics = registry.try_get<KinematicsComponent>(result.entity);
    auto *metabolism = registry.try_get<MetabolismComponent>(result.entity);
    if (kinematics == nullptr || metabolism == nullptr) {
      continue;
    }
    kinematics->linear_velocity = result.linear_velocity;
    kinematics->accumulated_force += result.force_delta;
    locomotion_energy_delta += result.energy - metabolism->energy;
    metabolism->energy = result.energy;
    if (auto *ledger =
            registry.try_get<EcologicalFitnessLedgerComponent>(result.entity)) {
      ledger->movement_cost += std::max(0.0, static_cast<double>(
                                                 result.actuation.movement_cost));
    }

    if (result.apply_heading) {
      registry.emplace_or_replace<HeadingComponent>(result.entity,
                                                    result.heading);
    }
    if (result.apply_locomotion_intent) {
      registry.emplace_or_replace<LocomotionIntentComponent>(
          result.entity, result.locomotion_intent);
    }
    if (result.apply_locomotion_state) {
      registry.emplace_or_replace<LocomotionStateComponent>(
          result.entity, result.locomotion_state);
    }

    if (auto *memory = world.ecological_memory();
        memory != nullptr && memory->enabled() &&
        result.traffic_deposit > 0.0) {
      if (const auto *transform =
              registry.try_get<TransformComponent>(result.entity)) {
        memory->deposit(EcologicalMemoryTrace::Traffic, transform->position,
                        result.traffic_deposit);
      }
    }

    if (auto *telemetry = world.telemetry_system(); telemetry != nullptr) {
      telemetry->emit_actuation(context.simulation_time(), result.actuation);
    }

    if (auto *feeding = registry.try_get<FeedingIntent>(result.entity)) {
      feeding->request_eat = result.request_eat;
    }

    if (result.request_attack) {
      auto &attack_decision = decisions.get_or_create(result.entity);
      attack_decision.attack = true;
      attack_decision.valid = true;
      attack_decision.fresh_this_tick = true;
      attack_decision.last_update_tick = context.tick_count();
      attack_decision.age_s = 0.0;
      attack_decision.meta.valid = true;
      attack_decision.meta.fresh_this_tick = true;
      attack_decision.meta.last_update_tick = context.tick_count();
      attack_decision.meta.age_s = 0.0;
    }

    if (result.reset_debug_actuation) {
      if (auto *debug_actuation =
              registry.try_get<ActuationComponent>(result.entity)) {
      debug_actuation->impulse_x = 0.0;
        debug_actuation->impulse_z = 0.0;
        debug_actuation->turn = 0.0;
        debug_actuation->throttle = 0.0;
        debug_actuation->brake = 0.0;
        debug_actuation->strafe = 0.0;
        debug_actuation->desired_speed = 0.0;
        debug_actuation->jump = false;
        debug_actuation->eat = false;
        debug_actuation->attack = false;
        debug_actuation->update_skip = 0;
      }
    }
  }
  world.energy_economy().record_storage_effect(
      EnergyFlowKind::LocomotionDissipation, locomotion_energy_delta);
}

} // namespace evolution::sim
