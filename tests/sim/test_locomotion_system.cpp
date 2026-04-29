#include <gtest/gtest.h>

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
    motor.tick(context);

    EXPECT_LT(registry.get<KinematicsComponent>(entity).accumulated_force.x, 0.0);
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
