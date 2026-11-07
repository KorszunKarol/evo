#include <gtest/gtest.h>

#include <bit>
#include <cstdint>

#include "evolution/sim/components.h"
#include "evolution/sim/frame_ai_state.h"
#include "evolution/sim/motor_system.h"
#include "evolution/sim/simulation_context.h"

using namespace evolution::sim;

namespace {

entt::entity make_creature(entt::registry& registry) {
    const entt::entity entity = registry.create();
    registry.emplace<TransformComponent>(entity, TransformComponent{.position = Vec3{0.0, 0.0, 0.0}});
    registry.emplace<KinematicsComponent>(entity, KinematicsComponent{.inverse_mass = 1.0});
    registry.emplace<MetabolismComponent>(entity, MetabolismComponent{.energy = 100.0, .max_energy = 100.0});
    registry.emplace<HeadingComponent>(entity, HeadingComponent{.forward = Vec3{1.0, 0.0, 0.0}});
    registry.emplace<ActuationComponent>(entity);
    registry.emplace<LocomotionIntentComponent>(entity);
    registry.emplace<LocomotionTraitsComponent>(
        entity,
        LocomotionTraitsComponent{.max_speed = 10.0,
                                  .acceleration = 20.0,
                                  .turn_rate = 2.0,
                                  .braking = 30.0,
                                  .traction = 1.0,
                                  .movement_efficiency = 1.0,
                                  .aquatic_mobility = 0.0,
                                  .slope_penalty = 0.35,
                                  .lateral_power = 0.35});
    registry.emplace<LocomotionStateComponent>(entity);
    registry.emplace<GenomeHandleComponent>(entity, GenomeHandleComponent{.id = 7});
    return entity;
}

}  // namespace

TEST(LocomotionSystem, ThrottleAppliesForwardForceAndCost) {
    entt::registry registry;
    RuntimeAiState ai;
    const entt::entity entity = make_creature(registry);
    auto& decision = ai.decisions.get_or_create(entity);
    decision.valid = true;
    decision.turn = 0.0;
    decision.throttle = 1.0;
    decision.desired_speed = 1.0;

    MotorSystem motor(35.0, 90.0, 1.0, MovementModel::LocomotionV1);
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, nullptr, &ai);
    motor.tick(context);

    const auto& kinematics = registry.get<KinematicsComponent>(entity);
    const auto& metabolism = registry.get<MetabolismComponent>(entity);
    EXPECT_GT(kinematics.accumulated_force.x, 0.0);
    EXPECT_NEAR(kinematics.accumulated_force.z, 0.0, 1e-9);
    EXPECT_LT(metabolism.energy, metabolism.max_energy);
}

TEST(LocomotionSystem, PhysicsSpeedCeilingDoesNotCreateUnreachableDriveCost) {
    entt::registry registry;
    RuntimeAiState ai;
    const entt::entity entity = make_creature(registry);
    auto& traits = registry.get<LocomotionTraitsComponent>(entity);
    traits.max_speed = kMaximumPlanarSpeed * 2.0;
    registry.get<KinematicsComponent>(entity).linear_velocity =
        Vec3{kMaximumPlanarSpeed, 0.0, 0.0};

    auto& decision = ai.decisions.get_or_create(entity);
    decision.valid = true;
    decision.throttle = 1.0;
    decision.desired_speed = 1.0;

    const double energy_before = registry.get<MetabolismComponent>(entity).energy;
    MotorSystem motor(35.0, 90.0, 1.0, MovementModel::LocomotionV1);
    SimulationContext context(registry, 0.1, 0.0, 0,
                              FramePhase::ResolveEcology, nullptr, nullptr, &ai);
    motor.tick(context);

    const auto& kinematics = registry.get<KinematicsComponent>(entity);
    const auto& metabolism = registry.get<MetabolismComponent>(entity);
    EXPECT_NEAR(kinematics.accumulated_force.x, 0.0, 1e-9);
    // No drive effort is charged for the unreachable part of the speed target;
    // only the sustained cost of actually running at the ceiling speed is paid.
    const auto& locomotion = registry.get<LocomotionTraitsComponent>(entity);
    const double cruise = std::max(0.2, 0.45 * locomotion.max_speed);
    const double pace = kMaximumPlanarSpeed / cruise;
    const double sprint = std::max(0.0, pace - 1.0);
    const double sustained = std::max(0.0, metabolism.basal_rate) * pace * (1.0 + 3.0 * sprint * sprint) *
                             locomotion.transport_cost_scale /
                             std::clamp(locomotion.movement_efficiency, 0.25, 2.0);
    EXPECT_NEAR(energy_before - metabolism.energy, sustained * 0.1, 1e-9);
}

TEST(LocomotionSystem, TurnRotatesHeadingDeterministically) {
    entt::registry registry;
    RuntimeAiState ai;
    const entt::entity entity = make_creature(registry);
    auto& decision = ai.decisions.get_or_create(entity);
    decision.valid = true;
    decision.turn = 1.0;
    decision.throttle = 0.0;

    MotorSystem motor(35.0, 90.0, 1.0, MovementModel::LocomotionV1);
    SimulationContext context(registry, 0.25, 0.0, 0, FramePhase::ResolveEcology, nullptr, nullptr, &ai);
    motor.tick(context);

    const auto& heading = registry.get<HeadingComponent>(entity);
    EXPECT_LT(heading.forward.x, 1.0);
    EXPECT_GT(heading.forward.z, 0.0);
    EXPECT_NEAR(heading.forward.length(), 1.0, 1e-9);
}

TEST(LocomotionSystem, BrakingOpposesExistingVelocity) {
    entt::registry registry;
    RuntimeAiState ai;
    const entt::entity entity = make_creature(registry);
    registry.get<KinematicsComponent>(entity).linear_velocity = Vec3{6.0, 0.0, 0.0};
    auto& decision = ai.decisions.get_or_create(entity);
    decision.valid = true;
    decision.brake = 1.0;

    MotorSystem motor(35.0, 90.0, 1.0, MovementModel::LocomotionV1);
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, nullptr, &ai);
    const double energy_before = registry.get<MetabolismComponent>(entity).energy;
    motor.tick(context);

    EXPECT_LT(registry.get<KinematicsComponent>(entity).accumulated_force.x, 0.0);
    EXPECT_LT(registry.get<MetabolismComponent>(entity).energy, energy_before);
}

TEST(LocomotionSystem, BrakingAtRestDoesNotChargeForNonexistentForce) {
    entt::registry registry;
    RuntimeAiState ai;
    const entt::entity entity = make_creature(registry);
    auto& decision = ai.decisions.get_or_create(entity);
    decision.valid = true;
    decision.brake = 1.0;

    const double energy_before = registry.get<MetabolismComponent>(entity).energy;
    MotorSystem motor(35.0, 90.0, 1.0, MovementModel::LocomotionV1);
    SimulationContext context(registry, 0.1, 0.0, 0,
                              FramePhase::ResolveEcology, nullptr, nullptr, &ai);
    motor.tick(context);

    const auto& force = registry.get<KinematicsComponent>(entity).accumulated_force;
    EXPECT_NEAR(force.x, 0.0, 1e-9);
    EXPECT_NEAR(force.z, 0.0, 1e-9);
    EXPECT_DOUBLE_EQ(registry.get<MetabolismComponent>(entity).energy,
                     energy_before);
}

TEST(LocomotionSystem, InputOnlyDoesNotApplyHiddenPlantSteeringInLocomotionV1) {
    entt::registry registry;
    RuntimeAiState ai;
    const entt::entity entity = make_creature(registry);
    registry.emplace<DietComponent>(entity, DietComponent{.type = DietType::Herbivore});
    registry.emplace<FeedingIntent>(entity);
    auto& decision = ai.decisions.get_or_create(entity);
    decision.valid = true;
    decision.throttle = 0.0;
    decision.desired_speed = 0.0;

    MotorSystem motor(35.0, 90.0, 0.0, MovementModel::LocomotionV1);
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, nullptr, &ai);
    motor.tick(context);

    const auto& force = registry.get<KinematicsComponent>(entity).accumulated_force;
    EXPECT_NEAR(force.x, 0.0, 1e-9);
    EXPECT_NEAR(force.z, 0.0, 1e-9);
}

TEST(LocomotionSystem, EatingReachableFoodBracesWithoutHiddenSteering) {
    entt::registry registry;
    RuntimeAiState ai;
    const entt::entity entity = make_creature(registry);
    registry.emplace<DietComponent>(entity, DietComponent{.type = DietType::Herbivore});
    registry.emplace<FeedingIntent>(entity);
    registry.get<MetabolismComponent>(entity).energy = 50.0;
    registry.get<KinematicsComponent>(entity).linear_velocity = Vec3{5.0, 0.0, 0.0};

    auto& decision = ai.decisions.get_or_create(entity);
    decision.valid = true;
    decision.eat = true;
    decision.throttle = 1.0;
    decision.desired_speed = 1.0;

    auto& perception = ai.perception.get_or_create(entity);
    perception.meta.valid = true;
    perception.reachable_food_confidence = 1.0;
    perception.reachable_food_strength = 1.0;
    perception.reachable_food_dist_norm = 0.05;

    MotorSystem motor(35.0, 90.0, 1.0, MovementModel::LocomotionV1);
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, nullptr, &ai);
    motor.tick(context);

    const auto& intent = registry.get<LocomotionIntentComponent>(entity);
    EXPECT_LT(intent.throttle, 0.5);
    EXPECT_LT(intent.desired_speed, 0.5);
    EXPECT_GT(intent.brake, 0.6);
    EXPECT_NEAR(intent.turn, 0.0, 1e-9);
}

TEST(LocomotionSystem, LocomotionV1PursuitAssistSteersCarnivoreTowardPrey) {
    entt::registry registry;
    RuntimeAiState ai;
    const entt::entity predator = make_creature(registry);
    registry.emplace<DietComponent>(predator, DietComponent{.type = DietType::Carnivore});
    registry.get<MetabolismComponent>(predator).energy = 40.0;
    registry.get<MetabolismComponent>(predator).max_energy = 100.0;
    registry.emplace<CombatComponent>(predator, CombatComponent{.attack_reach = 1.5});

    const entt::entity prey = registry.create();
    registry.emplace<TransformComponent>(prey, TransformComponent{.position = Vec3{0.0, 0.0, 8.0}});
    registry.emplace<MetabolismComponent>(prey);
    registry.emplace<HealthComponent>(prey);
    registry.emplace<DietComponent>(prey, DietComponent{.type = DietType::Herbivore});
    registry.emplace<PursuitComponent>(
        predator,
        PursuitComponent{.target_entity = prey, .engage_distance = 16.0});

    auto& decision = ai.decisions.get_or_create(predator);
    decision.valid = true;
    decision.turn = 0.0;
    decision.throttle = 0.0;
    decision.desired_speed = 0.0;

    MotorSystem motor(35.0, 90.0, 1.0, MovementModel::LocomotionV1, 0.75);
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, nullptr, &ai);
    motor.tick(context);

    const auto* out = context.decisions().try_get(predator);
    ASSERT_NE(out, nullptr);
    EXPECT_TRUE(out->attack);
    EXPECT_GT(registry.get<KinematicsComponent>(predator).accumulated_force.z, 0.0);
    EXPECT_GT(registry.get<LocomotionIntentComponent>(predator).throttle, 0.0);
}

TEST(LocomotionSystem, FullBrainControlDisablesLegacyPredatorAssist) {
    entt::registry registry;
    RuntimeAiState ai;
    const entt::entity predator = make_creature(registry);
    registry.emplace<DietComponent>(predator,
                                    DietComponent{.type = DietType::Carnivore});
    registry.emplace<FeedingIntent>(predator);
    registry.get<MetabolismComponent>(predator).energy = 40.0;
    registry.emplace<CombatComponent>(predator,
                                      CombatComponent{.attack_reach = 1.5});

    const entt::entity prey = registry.create();
    registry.emplace<TransformComponent>(
        prey, TransformComponent{.position = Vec3{0.0, 0.0, 8.0}});
    registry.emplace<MetabolismComponent>(prey);
    registry.emplace<HealthComponent>(prey);
    registry.emplace<DietComponent>(
        prey, DietComponent{.type = DietType::Herbivore});
    registry.emplace<PursuitComponent>(
        predator,
        PursuitComponent{.target_entity = prey, .engage_distance = 16.0});

    auto& decision = ai.decisions.get_or_create(predator);
    decision.valid = true;
    decision.attack = false;
    decision.impulse_x = 0.0;
    decision.impulse_z = 0.0;

    MotorSystem motor(35.0, 90.0, 1.0, MovementModel::LegacyImpulse);
    SimulationContext context(registry,
                              0.1,
                              0.0,
                              0,
                              FramePhase::ResolveEcology,
                              nullptr,
                              nullptr,
                              &ai);
    motor.tick(context);

    const auto* out = context.decisions().try_get(predator);
    ASSERT_NE(out, nullptr);
    EXPECT_FALSE(out->attack);
    const auto& force = registry.get<KinematicsComponent>(predator).accumulated_force;
    EXPECT_NEAR(force.x, 0.0, 1e-9);
    EXPECT_NEAR(force.z, 0.0, 1e-9);
}

TEST(LocomotionSystem, SpeedFractionPreservesHistoricalRounding) {
    entt::registry registry;
    RuntimeAiState ai;
    const auto entity = make_creature(registry);
    registry.get<KinematicsComponent>(entity).linear_velocity =
        Vec3{0x1.896a57fa90fecp-2, 0.0, 0x1.4b104e1c08475p+1};
    ai.decisions.get_or_create(entity).valid = true;
    MotorSystem motor(35.0, 90.0, 1.0, MovementModel::LocomotionV1);
    SimulationContext context(registry, 0.1, 0.0, 0,
                              FramePhase::ResolveEcology, nullptr, nullptr, &ai);
    motor.tick(context);
    // IEEE reference: z*z rounds first, x*x + rounded(z*z) is fused, then sqrt / 10.
    // Fusing the other product yields ...2388 rather than ...2389.
    EXPECT_EQ(std::bit_cast<std::uint64_t>(registry.get<LocomotionStateComponent>(entity).speed_fraction),
              std::bit_cast<std::uint64_t>(0x1.0bc1c77cb2389p-2));
}
