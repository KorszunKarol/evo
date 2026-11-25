#include <algorithm>
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/plant.h"
#include <memory>

#include <gtest/gtest.h>

#include "evolution/sim/carcass_system.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/patch_ecology.h"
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

TEST(AdvancedPredation, BrainCarnivoreRequiresCurrentIntentAndDisengagesOnWithdrawal) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    const entt::entity predator =
        spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
    registry.emplace<BrainComponent>(predator);
    const entt::entity prey =
        spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 60.0);
    refresh_spatial_state(registry, &world);

    FeedingSystem system;
    FrameCommandBuffer engage_commands;
    SimulationContext engage_context(
        registry,
        0.1,
        0.0,
        0,
        FramePhase::ResolveEcology,
        &engage_commands,
        &world);
    auto& decision = engage_context.decisions().get_or_create(predator);
    decision.attack = true;
    decision.valid = true;
    decision.fresh_this_tick = true;
    decision.age_s = 0.0;
    const double health_before = registry.get<HealthComponent>(prey).health;

    system.tick(engage_context);
    engage_commands.apply(registry);

    EXPECT_LT(registry.get<HealthComponent>(prey).health, health_before);
    EXPECT_EQ(registry.get<PursuitComponent>(predator).target_entity, prey);
    ASSERT_TRUE(registry.all_of<ThreatComponent>(prey));
    EXPECT_EQ(registry.get<ThreatComponent>(prey).attacker_entity, predator);

    decision.attack = true;
    decision.eat = true;
    decision.fresh_this_tick = false;
    decision.meta.fresh_this_tick = false;
    decision.age_s = 1.0;
    decision.meta.age_s = 1.0;
    const double health_after_engage = registry.get<HealthComponent>(prey).health;
    FrameCommandBuffer withdraw_commands;
    SimulationContext withdraw_context(
        registry,
        0.1,
        0.1,
        1,
        FramePhase::ResolveEcology,
        &withdraw_commands,
        &world);

    system.tick(withdraw_context);
    withdraw_commands.apply(registry);

    EXPECT_DOUBLE_EQ(registry.get<HealthComponent>(prey).health,
                     health_after_engage);
    EXPECT_EQ(registry.get<PursuitComponent>(predator).target_entity,
              entt::entity{entt::null});
    EXPECT_EQ(registry.get<CombatComponent>(predator).target,
              entt::entity{entt::null});
    EXPECT_FALSE(registry.all_of<ThreatComponent>(prey));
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

TEST(AdvancedPredation, ConversionScaleCannotCreditMoreThanPreyLoses) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    const entt::entity predator = spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
    const entt::entity prey = spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 1.0);
    registry.get<MetabolismComponent>(predator).energy = 0.0;
    registry.get<FeedingIntent>(predator).rate = 1000.0;
    const double stored_before = registry.get<MetabolismComponent>(predator).energy +
                                 registry.get<MetabolismComponent>(prey).energy;

    refresh_spatial_state(registry, &world);
    FeedingSystem system{FeedingSystem::Tuning{
        .enable_debug = false,
        .predation_damage_scale = 5.0,
        .predation_conversion_efficiency_scale = 5.0,
    }};
    FrameCommandBuffer commands;
    SimulationContext context(
        registry, 0.2, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
    context.decisions().get_or_create(predator).attack = true;
    system.tick(context);

    const double stored_after_transfer =
        registry.get<MetabolismComponent>(predator).energy +
        registry.get<MetabolismComponent>(prey).energy;
    EXPECT_LE(registry.get<MetabolismComponent>(predator).energy, stored_before);
    EXPECT_LE(stored_after_transfer, stored_before);
}

TEST(AdvancedPredation, CorpseSignalsUseResidualEnergyAfterHarvest) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    EcologicalMemoryConfig memory_config{};
    memory_config.enabled = true;
    memory_config.width_cells = 8;
    memory_config.height_cells = 8;
    memory_config.cell_size = 2.0;
    world.set_ecological_memory(
        std::make_unique<EcologicalMemoryField>(memory_config));

    PatchEcologyConfig patch_config{};
    patch_config.enabled = true;
    patch_config.cell_size = 2.0;
    auto patch_grid = std::make_unique<EcoPatchGrid>(patch_config);
    patch_grid->resize_for_world(16.0, 16.0);
    world.set_eco_patch_grid(std::move(patch_grid));

    const entt::entity predator =
        spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
    const entt::entity prey =
        spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 1.0);
    const double prey_energy_before =
        registry.get<MetabolismComponent>(prey).energy;

    refresh_spatial_state(registry, &world);

    FeedingSystem system;
    FrameCommandBuffer commands;
    SimulationContext context(
        registry, 0.2, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
    context.decisions().get_or_create(predator).attack = true;
    system.tick(context);

    const double residual_energy =
        registry.get<MetabolismComponent>(prey).energy;
    ASSERT_LT(residual_energy, prey_energy_before);
    EXPECT_DOUBLE_EQ(
        world.ecological_memory()->sample(
            EcologicalMemoryTrace::CorpseNutrients, Vec3{1.0, 0.0, 0.0}),
        0.0);

    commands.apply(registry);
    world.eco_patch_grid()->apply_queued_impacts();

    EXPECT_NEAR(
        world.ecological_memory()->sample(
            EcologicalMemoryTrace::CorpseNutrients, Vec3{1.0, 0.0, 0.0}),
        residual_energy * 0.15,
        1e-5);
    const auto impacts = world.eco_patch_grid()->last_resolved_impacts();
    const auto corpse = std::find_if(
        impacts.begin(), impacts.end(), [](const PatchImpact& impact) {
            return impact.kind == PatchImpactKind::CorpseNutrientPulse;
        });
    ASSERT_NE(corpse, impacts.end());
    EXPECT_EQ(corpse->energy_milli,
              static_cast<std::int32_t>(residual_energy * 1000.0));
}

TEST(AdvancedPredation, LethalPlantHazardQueuesBiologicalDeath) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
    world.set_plant_species_registry(
        std::make_unique<PlantSpeciesRegistry>());

    const entt::entity herbivore = registry.create();
    registry.emplace<TransformComponent>(
        herbivore, TransformComponent{.position = Vec3{0.0, 0.0, 0.0}});
    registry.emplace<MetabolismComponent>(
        herbivore,
        MetabolismComponent{.energy = 10.0, .max_energy = 100.0});
    registry.emplace<FeedingIntent>(
        herbivore,
        FeedingIntent{.request_eat = true, .reach = 2.0, .rate = 20.0});
    registry.emplace<DietComponent>(
        herbivore, DietComponent{.type = DietType::Herbivore});
    registry.emplace<HerbivoreTag>(herbivore);
    registry.emplace<EcologicalTraitComponent>(
        herbivore,
        EcologicalTraitComponent{.detox_capacity = 0.0, .armor = 0.0});
    registry.emplace<HealthComponent>(
        herbivore,
        HealthComponent{.health = 0.01, .max_health = 1.0});
    auto& digestion = registry.emplace<DigestionComponent>(herbivore);
    digestion.capacity = std::max(8.0, registry.get<MetabolismComponent>(herbivore).max_energy * 0.35);
    digestion.digestion_rate = std::max(1.0, 20.0 * (0.38 + 0.22 * std::clamp((1.0 - 0.45) / 1.0, 0.0, 1.0)));

    const entt::entity toxic_plant = registry.create();
    registry.emplace<TransformComponent>(
        toxic_plant, TransformComponent{.position = Vec3{0.5, 0.0, 0.0}});
    registry.emplace<PlantComponent>(
        toxic_plant,
        PlantComponent{.species_id = 6,
                       .energy = 10.0,
                       .max_energy = 10.0,
                       .radius = 0.6,
                       .alive = true});

    refresh_spatial_state(registry, &world);

    FeedingSystem system;
    FrameCommandBuffer commands;
    SimulationContext context(
        registry, 1.0, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
    system.tick(context);

    ASSERT_TRUE(registry.valid(herbivore));
    EXPECT_DOUBLE_EQ(registry.get<HealthComponent>(herbivore).health, 0.0);

    commands.apply(registry);

    EXPECT_FALSE(registry.valid(herbivore));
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

    // Full pursuit assist: the motor-level chase that propagates attack intent.
    MotorSystem motor{90.0, 1.0};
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

TEST(AdvancedPredation, EatingInfectedPreyExposesPredatorOnlyWhenDiseaseEnabled) {
    for (const bool enabled : {false, true}) {
        entt::registry registry;
        SimulationWorld world{registry};
        world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
        auto& disease = registry.ctx().emplace<DiseaseConfig>();
        disease.enabled = enabled;
        disease.predation_exposure = 1.0;
        disease.recognition_midpoint = 1000.0;
        disease.investment_resistance = 0.0;
        const auto predator = spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
        const auto prey = spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 1.0);
        registry.emplace<ImmunityComponent>(predator);
        InfectionComponent infection{};
        infection.strain.antigen = 0xffffffffU;
        infection.load = 1.0;
        registry.emplace<InfectionComponent>(prey, infection);
        refresh_spatial_state(registry, &world);
        FeedingSystem system;
        FrameCommandBuffer commands;
        SimulationContext context(
            registry, 0.2, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
        context.decisions().get_or_create(predator).attack = true;
        system.tick(context);
        commands.apply(registry);
        EXPECT_FALSE(registry.valid(prey));
        EXPECT_EQ(registry.all_of<InfectionComponent>(predator), enabled);
    }
}

TEST(AdvancedPredation, CarnivoreIsHuntedOnlyWhenCarnivorePreySwitchIsOn) {
    for (const bool carnivores_are_prey : {false, true}) {
        entt::registry registry;
        SimulationWorld world{registry};
        world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

        const entt::entity predator = spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
        const entt::entity other_carnivore = spawn_predator(registry, Vec3{1.0, 0.0, 0.0});
        registry.emplace<HealthComponent>(
            other_carnivore, HealthComponent{.health = 20.0, .max_health = 20.0, .regen_rate = 0.0});

        refresh_spatial_state(registry, &world);

        FeedingSystem::Tuning tuning{};
        tuning.enable_debug = false;
        tuning.carnivores_are_prey = carnivores_are_prey;
        FeedingSystem system(tuning);
        SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);
        context.decisions().get_or_create(predator).attack = true;
        system.tick(context);

        const double health = registry.get<HealthComponent>(other_carnivore).health;
        if (carnivores_are_prey) {
            EXPECT_LT(health, 20.0);
            EXPECT_EQ(registry.get<CombatComponent>(predator).target, other_carnivore);
        } else {
            EXPECT_DOUBLE_EQ(health, 20.0);
            EXPECT_TRUE(registry.get<CombatComponent>(predator).target == entt::null);
        }
    }
}

TEST(AdvancedPredation, RayPreySenseTargetsOnlyTheHerbivoreThePredatorSees) {
    // Two prey within reach; with the ray sense the predator takes the one in its own sight,
    // and with nothing in sight it takes none and tells no prey it is hunted.
    for (const bool sees_far_prey : {false, true}) {
        entt::registry registry;
        SimulationWorld world{registry};
        world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
        const entt::entity predator = spawn_predator(registry, Vec3{0.0, 0.0, 0.0});
        const entt::entity near_prey = spawn_prey(registry, Vec3{1.0, 0.0, 0.0}, 20.0);
        const entt::entity far_prey = spawn_prey(registry, Vec3{-1.5, 0.0, 0.0}, 20.0);
        refresh_spatial_state(registry, &world);

        FeedingSystem::Tuning tuning{};
        tuning.enable_debug = false;
        tuning.ray_prey_sense = true;
        FeedingSystem system(tuning);
        SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);
        context.decisions().get_or_create(predator).attack = true;
        if (sees_far_prey) context.perception().get_or_create(predator).sight.prey = far_prey;
        system.tick(context);
        context.commands().apply(registry);

        const entt::entity target = registry.get<CombatComponent>(predator).target;
        EXPECT_EQ(target, sees_far_prey ? far_prey : entt::entity{entt::null});
        EXPECT_DOUBLE_EQ(registry.get<HealthComponent>(near_prey).health, 20.0);
        EXPECT_FALSE(registry.all_of<ThreatComponent>(near_prey));
        EXPECT_FALSE(registry.all_of<ThreatComponent>(far_prey));
    }
}

namespace {

entt::entity spawn_scavenger(entt::registry& registry, EntityStableId id, const Vec3& pos) {
    const entt::entity e = spawn_predator(registry, pos);
    registry.emplace<EntityStableIdComponent>(e, EntityStableIdComponent{id});
    registry.get<FeedingIntent>(e).rate = 120.0;  // 2 EU per 1/60 s bite
    return e;
}

}  // namespace

TEST(CarcassFeeding, CompetingEatersBiteInStableIdOrderAndConserveTheCarcass) {
    entt::registry registry;
    SimulationWorld world{registry};
    CarcassSystem system(CarcassConfig{.enabled = true, .decay_half_life_s = 0.0, .min_energy = 0.0});
    system.publish(registry);
    CarcassField& field = **registry.ctx().find<CarcassField*>();
    field.add(Vec3{0.0, 0.0, 0.0}, 3.0, 0);

    // Created first, but the higher stable id: it bites second.
    const entt::entity second = spawn_scavenger(registry, 7, Vec3{0.5, 0.0, 0.0});
    const entt::entity first = spawn_scavenger(registry, 3, Vec3{-0.5, 0.0, 0.0});
    const double before = registry.get<MetabolismComponent>(first).energy;

    FrameCommandBuffer commands;
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 1, FramePhase::ResolveEcology, &commands, &world);
    system.tick(context);

    // Conversion 0.75: the first takes a full 2 EU bite, the second the 1 EU left.
    EXPECT_NEAR(registry.get<MetabolismComponent>(first).energy - before, 1.5, 1e-12);
    EXPECT_NEAR(registry.get<MetabolismComponent>(second).energy - before, 0.75, 1e-12);
    EXPECT_NEAR(field.eaten, 3.0, 1e-12);
    EXPECT_NEAR(field.stock(), 0.0, 1e-12);
    EXPECT_NEAR(field.deposited, field.stock() + field.decayed + field.eaten, 1e-12);
}

TEST(CarcassFeeding, MouthSenseFindsOnlyCarcassesWithMeatInReach) {
    entt::registry registry;
    SimulationWorld world{registry};
    CarcassSystem system(CarcassConfig{.enabled = true, .decay_half_life_s = 0.0, .min_energy = 0.0});
    system.publish(registry);
    CarcassField& field = **registry.ctx().find<CarcassField*>();
    field.add(Vec3{1.0, 0.0, 0.0}, 5.0, 0);
    field.add(Vec3{3.9, 0.0, 0.0}, 5.0, 0);  // the next 4 m bucket

    FrameCommandBuffer commands;
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 1, FramePhase::ResolveEcology, &commands, &world);
    system.tick(context);  // builds the bucket index; nobody eats

    const Vec3 mouth{0.0, 0.0, 0.0};
    ASSERT_NE(field.nearest_within(mouth, 1.6), nullptr);
    EXPECT_EQ(field.nearest_within(mouth, 1.6)->id, 1u);
    EXPECT_EQ(field.nearest_within(mouth, 0.9), nullptr);
    ASSERT_NE(field.nearest_within(Vec3{3.0, 0.0, 0.0}, 1.6), nullptr);
    EXPECT_EQ(field.nearest_within(Vec3{3.0, 0.0, 0.0}, 1.6)->id, 2u);
    field.carcasses[0].energy = 0.0;  // eaten out
    EXPECT_EQ(field.nearest_within(mouth, 1.6), nullptr);
}
