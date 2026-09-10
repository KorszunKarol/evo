#include <gtest/gtest.h>

#include "evolution/sim/components.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/frame_ai_state.h"
#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/motor_system.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"

using namespace evolution::sim;

namespace {

entt::entity spawn_predator(entt::registry& registry, const Vec3& pos) {
    const entt::entity e = registry.create();
    registry.emplace<TransformComponent>(e, TransformComponent{pos});
    registry.emplace<KinematicsComponent>(e, KinematicsComponent{});
    registry.emplace<MetabolismComponent>(e, MetabolismComponent{.energy = 40.0, .max_energy = 100.0, .basal_rate = 1.0});
    registry.emplace<FeedingIntent>(e, FeedingIntent{.request_eat = true, .reach = 1.6, .rate = 20.0});
    registry.emplace<DietComponent>(e, DietComponent{DietType::Carnivore});
    registry.emplace<CarnivoreTag>(e);
    registry.emplace<ActuationComponent>(e, ActuationComponent{});
    registry.emplace<CombatComponent>(e,
                                      CombatComponent{.attack_cooldown = 0.5,
                                                      .attack_timer = 0.0,
                                                      .target = entt::null,
                                                      .damage_dealt = 0.0,
                                                      .attack_power = 40.0,
                                                      .attack_reach = 1.6,
                                                      .conversion_efficiency = 0.75});
    registry.emplace<PursuitComponent>(e, PursuitComponent{.target_entity = entt::null,
                                                           .pursuit_time = 0.0,
                                                           .max_pursuit_time = 10.0,
                                                           .engage_distance = 8.0});
    return e;
}

entt::entity spawn_prey(entt::registry& registry, const Vec3& pos, double health = 10.0) {
    const entt::entity e = registry.create();
    registry.emplace<TransformComponent>(e, TransformComponent{pos});
    registry.emplace<MetabolismComponent>(e, MetabolismComponent{.energy = 30.0, .max_energy = 60.0, .basal_rate = 1.0});
    registry.emplace<HealthComponent>(e, HealthComponent{.health = health, .max_health = health, .regen_rate = 0.0});
    registry.emplace<DietComponent>(e, DietComponent{DietType::Herbivore});
    registry.emplace<HerbivoreTag>(e);
    return e;
}

void refresh_spatial_state(entt::registry& registry, SimulationWorld* world = nullptr) {
    DerivedStateRefreshSystem refresh;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, world);
    refresh.tick(context);
}

}  // namespace

TEST(AdvancedPredation, DealsDamageAndAppliesCooldown) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    const entt::entity predator = spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
    const entt::entity prey = spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 20.0);

    refresh_spatial_state(registry, &world);

    FeedingSystem system;
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);
    context.decisions().get_or_create(predator).attack = true;
    system.tick(context);

    const auto& prey_health = registry.get<HealthComponent>(prey);
    const auto& combat = registry.get<CombatComponent>(predator);

    EXPECT_LT(prey_health.health, 20.0);
    EXPECT_GT(combat.attack_timer, 0.0);
    EXPECT_EQ(combat.target, prey);
}

TEST(AdvancedPredation, KillTransfersEnergyAndDestroysPrey) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    const entt::entity predator = spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
    const entt::entity prey = spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 1.0);

    const double predator_energy_before = registry.get<MetabolismComponent>(predator).energy;

    refresh_spatial_state(registry, &world);

    FeedingSystem system;
    FrameCommandBuffer commands;
    SimulationContext context(
        registry, 0.2, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
    context.decisions().get_or_create(predator).attack = true;
    system.tick(context);

    EXPECT_TRUE(registry.valid(prey));
    commands.apply(registry);
    EXPECT_FALSE(registry.valid(prey));
    EXPECT_GT(registry.get<MetabolismComponent>(predator).energy, predator_energy_before);
}

TEST(AdvancedPredation, CalibratedPredationKillsHealthyPreyAcrossRepeatedHits) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    const entt::entity predator = spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
    const entt::entity prey = spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 60.0);
    registry.get<MetabolismComponent>(prey).energy = 45.0;

    const double predator_energy_before = registry.get<MetabolismComponent>(predator).energy;

    FeedingSystem system{FeedingSystem::Tuning{
        .enable_debug = false,
        .predation_damage_scale = 1.20,
        .predation_conversion_efficiency_scale = 1.0,
        .attack_cooldown_scale = 0.90,
    }};

    for (int tick = 0; tick < 24 && registry.valid(prey); ++tick) {
        refresh_spatial_state(registry, &world);
        FrameCommandBuffer commands;
        SimulationContext context(
            registry, 0.20, static_cast<double>(tick) * 0.20, static_cast<std::uint64_t>(tick),
            FramePhase::ResolveEcology, &commands, &world);
        context.decisions().get_or_create(predator).attack = true;
        system.tick(context);
        commands.apply(registry);
    }

    EXPECT_FALSE(registry.valid(prey));
    EXPECT_GT(registry.get<MetabolismComponent>(predator).energy, predator_energy_before);
    EXPECT_GT(registry.get<CombatComponent>(predator).damage_dealt, 0.0);
}

TEST(AdvancedPredation, CarnivoreDoesNotAttackCarnivore) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    const entt::entity predator = spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
    const entt::entity other_carnivore = spawn_predator(registry, Vec3{1.0, 0.0, 0.0});

    refresh_spatial_state(registry, &world);

    FeedingSystem system;
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);
    system.tick(context);

    const auto& combat = registry.get<CombatComponent>(predator);
    EXPECT_TRUE(combat.target == entt::null);

    const auto& other_health = registry.try_get<HealthComponent>(other_carnivore);
    EXPECT_EQ(other_health, nullptr);
}

TEST(AdvancedPredation, CarnivoreIgnoresImmatureLifecyclePrey) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    const entt::entity predator = spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
    const entt::entity prey = spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 20.0);
    registry.emplace<LifecycleComponent>(prey, LifecycleComponent{.reproduction_allowed = false});

    refresh_spatial_state(registry, &world);

    FeedingSystem system;
    SimulationContext context(registry, 0.2, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);
    context.decisions().get_or_create(predator).attack = true;
    system.tick(context);

    EXPECT_EQ(registry.get<CombatComponent>(predator).target, entt::entity{entt::null});
    EXPECT_DOUBLE_EQ(registry.get<HealthComponent>(prey).health, 20.0);
}

TEST(AdvancedPredation, ScaffoldedPursuitPropagatesAttackIntent) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    const entt::entity predator = spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
    const entt::entity prey = spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 20.0);
    registry.get<PursuitComponent>(predator).target_entity = prey;

    refresh_spatial_state(registry, &world);

    MotorSystem motor{35.0, 90.0, 0.0};
    FeedingSystem feeding;
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);

    motor.tick(context);
    feeding.tick(context);

    const auto& prey_health = registry.get<HealthComponent>(prey);
    const auto& combat = registry.get<CombatComponent>(predator);

    EXPECT_TRUE(context.decisions().try_get(predator)->attack);
    EXPECT_LT(prey_health.health, 20.0);
    EXPECT_GT(combat.attack_timer, 0.0);
}

TEST(AdvancedPredation, FeedingQueriesUseCurrentPositionsWithPublishedCellMembership) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
    const auto predator = spawn_predator(registry, Vec3{});
    const auto reachable = spawn_prey(registry, Vec3{3.0, 0.0, 0.0}, 20.0);
    const auto outside_cells = spawn_prey(registry, Vec3{30.0, 0.0, 0.0}, 20.0);
    refresh_spatial_state(registry, &world);
    registry.get<TransformComponent>(reachable).position = Vec3{1.0, 0.0, 0.0};
    registry.get<TransformComponent>(outside_cells).position = Vec3{0.5, 0.0, 0.0};

    FeedingSystem system;
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);
    context.decisions().get_or_create(predator).attack = true;
    system.tick(context);

    EXPECT_EQ(registry.get<CombatComponent>(predator).target, reachable);
    EXPECT_LT(registry.get<HealthComponent>(reachable).health, 20.0);
    EXPECT_DOUBLE_EQ(registry.get<HealthComponent>(outside_cells).health, 20.0);
}

TEST(AdvancedPredation, LaterPredatorSkipsPreyKilledEarlierInSameActorScan) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
    const auto first = spawn_predator(registry, Vec3{});
    const auto second = spawn_predator(registry, Vec3{});
    const auto nearer = spawn_prey(registry, Vec3{0.5, 0.0, 0.0}, 1.0);
    const auto farther = spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 1.0);
    refresh_spatial_state(registry, &world);

    FeedingSystem system;
    FrameCommandBuffer commands;
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
    context.decisions().get_or_create(first).attack = true;
    context.decisions().get_or_create(second).attack = true;
    system.tick(context);

    ASSERT_TRUE(registry.valid(nearer));
    ASSERT_TRUE(registry.valid(farther));
    EXPECT_LE(registry.get<HealthComponent>(nearer).health, 0.0);
    EXPECT_LE(registry.get<HealthComponent>(farther).health, 0.0);
    EXPECT_GT(registry.get<MetabolismComponent>(first).energy, 40.0);
    EXPECT_GT(registry.get<MetabolismComponent>(second).energy, 40.0);
    commands.apply(registry);
    EXPECT_FALSE(registry.valid(nearer));
    EXPECT_FALSE(registry.valid(farther));
}

TEST(AdvancedPredation, NewPreySearchRejectsEnergyDepletedAfterGridPublication) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
    const auto predator = spawn_predator(registry, Vec3{});
    const auto depleted = spawn_prey(registry, Vec3{0.5, 0.0, 0.0}, 20.0);
    const auto available = spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 20.0);
    refresh_spatial_state(registry, &world);
    registry.get<MetabolismComponent>(depleted).energy = 0.0;

    FeedingSystem system;
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);
    context.decisions().get_or_create(predator).attack = true;
    system.tick(context);

    EXPECT_EQ(registry.get<CombatComponent>(predator).target, available);
    EXPECT_DOUBLE_EQ(registry.get<HealthComponent>(depleted).health, 20.0);
    EXPECT_LT(registry.get<HealthComponent>(available).health, 20.0);
}
