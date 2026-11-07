#include "test_fixtures.h"

#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/environment/soil_system.h"
#include "evolution/sim/fitness_update_system.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/physics/simple_backend.h"
#include "evolution/sim/physics_system.h"
#include "evolution/sim/stats_system.h"

using namespace evolution::sim::test;
using namespace evolution::sim;
using namespace evolution::genetics;

namespace {

void register_pipeline_baseline(Scheduler& scheduler) {
    scheduler.add_system(Scheduler::SystemStage::WorldUpdate, std::make_unique<SoilSystem>());
    scheduler.add_system(Scheduler::SystemStage::WorldUpdate, std::make_unique<PlantGrowthSystem>());
    scheduler.add_system(Scheduler::SystemStage::ResolveWorld, std::make_unique<PlantSeedingSystem>(2026));
    scheduler.add_system(Scheduler::SystemStage::ResolveWorld, std::make_unique<PlantCleanupSystem>());
    scheduler.add_system(Scheduler::SystemStage::RefreshDerivedState,
                         std::make_unique<DerivedStateRefreshSystem>());
    scheduler.add_system(Scheduler::SystemStage::ResolveEcology, std::make_unique<FeedingSystem>());
    scheduler.add_system(Scheduler::SystemStage::ResolveEcology, std::make_unique<MetabolismSystem>());
    scheduler.add_system(Scheduler::SystemStage::Accounting,
                         std::make_unique<FitnessUpdateSystem>(FitnessWeights{1.0, 1.0, 1.0}));
}

void refresh_derived_state(entt::registry& registry, SimulationWorld* world = nullptr) {
    DerivedStateRefreshSystem refresh;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, world);
    refresh.tick(context);
}

void set_brain_eat_decision(SimulationContext& context, entt::entity entity) {
    auto& decision = context.decisions().get_or_create(entity);
    decision.eat = true;
    decision.eat_source = ActionSource::Brain;
    decision.fresh_this_tick = true;
    decision.valid = true;
    decision.last_update_tick = context.tick_count();
    decision.age_s = 0.0;
    decision.meta.valid = true;
    decision.meta.fresh_this_tick = true;
    decision.meta.last_update_tick = context.tick_count();
    decision.meta.age_s = 0.0;
}

void register_world_accounting(Scheduler& scheduler) {
    scheduler.add_system(Scheduler::SystemStage::WorldUpdate, std::make_unique<SoilSystem>());
    scheduler.add_system(Scheduler::SystemStage::WorldUpdate, std::make_unique<PlantGrowthSystem>());
    scheduler.add_system(Scheduler::SystemStage::ResolveEcology, std::make_unique<MetabolismSystem>());
    scheduler.add_system(Scheduler::SystemStage::Accounting,
                         std::make_unique<FitnessUpdateSystem>(FitnessWeights{1.0, 1.0, 1.0}));
}

}  // namespace

TEST(IntegrationSystemOrdering, DeterministicRun) {
    SimulationFixture fixture1, fixture2;

    // Set up identical environments
    auto config1 = create_test_env_config(2025);
    auto config2 = create_test_env_config(2025);
    initialize_environment(fixture1.app().registry(), fixture1.app().world(), config1);
    initialize_environment(fixture2.app().registry(), fixture2.app().world(), config2);

    // Spawn identical entities
    const GenomeId genome_id1 = fixture1.create_test_genome(12345);
    const GenomeId genome_id2 = fixture2.create_test_genome(12345);

    fixture1.spawn_herbivore(Vec3{10, 0, 10}, genome_id1);
    fixture2.spawn_herbivore(Vec3{10, 0, 10}, genome_id2);

    fixture1.spawn_plant(Vec3{15, 0, 15}, 0, 10.0);
    fixture2.spawn_plant(Vec3{15, 0, 15}, 0, 10.0);

    // Register systems in same order
    register_pipeline_baseline(fixture1.app().scheduler());
    register_pipeline_baseline(fixture2.app().scheduler());

    // Run same number of steps
    fixture1.run_steps(100);
    fixture2.run_steps(100);

    // Take snapshots
    const auto snap1 = fixture1.take_snapshot();
    const auto snap2 = fixture2.take_snapshot();

    EXPECT_EQ(snap1.entity_count, snap2.entity_count);
    EXPECT_EQ(snap1.plant_count, snap2.plant_count);
    EXPECT_EQ(snap1.herbivore_count, snap2.herbivore_count);
    EXPECT_NEAR(snap1.total_biomass, snap2.total_biomass, 1e-3);
    EXPECT_EQ(snap1.state_hash, snap2.state_hash) << "State should be identical";
}

TEST(IntegrationSystemOrdering, SoilBeforePlantGrowth) {
    SimulationFixture fixture;
    auto config = create_test_env_config(2025);
    initialize_environment(fixture.app().registry(), fixture.app().world(), config);

    auto& registry = fixture.app().registry();
    auto* soil = fixture.app().world().soil_grid();
    ASSERT_NE(soil, nullptr);

    // Set soil to low value
    for (int x = 0; x < soil->width(); ++x) {
        for (int z = 0; z < soil->height(); ++z) {
            soil->at(x, z) = 1.0F;
        }
    }

    const entt::entity plant = fixture.spawn_plant(Vec3{50, 0, 50}, 0, 5.0);
    auto& plant_comp = registry.get<PlantComponent>(plant);
    const double initial_energy = plant_comp.energy;

    // Run soil then growth
    SoilSystem soil_system;
    PlantGrowthSystem growth_system;

    SimulationContext context(
        registry, 0.016, 0.0, 0, FramePhase::WorldUpdate, nullptr, &fixture.app().world());
    soil_system.tick(context);
    growth_system.tick(context);

    EXPECT_GT(plant_comp.energy, initial_energy) << "Plant should grow after soil update";
}

TEST(IntegrationSystemOrdering, FeedingAfterPlantGrowth) {
    SimulationFixture fixture;
    auto config = create_test_env_config(2025);
    initialize_environment(fixture.app().registry(), fixture.app().world(), config);

    auto& registry = fixture.app().registry();

    const entt::entity plant = fixture.spawn_plant(Vec3{10, 0, 10}, 0, 20.0);
    const GenomeId genome_id = fixture.create_test_genome(12345);
    const entt::entity herbivore = fixture.spawn_herbivore(Vec3{10, 0, 10}, genome_id);

    refresh_derived_state(registry, &fixture.app().world());

    auto& plant_comp = registry.get<PlantComponent>(plant);
    auto& metab = registry.get<MetabolismComponent>(herbivore);
    // Phenotype builder sets energy to max_energy, so set it lower to allow feeding
    metab.energy = metab.max_energy * 0.5;
    const double initial_plant_energy = plant_comp.energy;
    const double initial_gut_energy = registry.get<DigestionComponent>(herbivore).total_substrate();
    
    // Ensure plant is alive and has energy
    EXPECT_TRUE(plant_comp.alive);
    EXPECT_GT(plant_comp.energy, 0.0);
    // Ensure herbivore has capacity and wants to eat
    EXPECT_LT(metab.energy, metab.max_energy);
    auto& intent = registry.get<FeedingIntent>(herbivore);
    // This test invokes FeedingSystem directly, bypassing MotorSystem's per-tick
    // brain-to-actuation refresh.
    intent.request_eat = true;
    EXPECT_TRUE(intent.request_eat);

    FeedingSystem feeding_system;
    SimulationContext context(
        registry, 0.016, 0.0, 0, FramePhase::ResolveEcology, nullptr, &fixture.app().world());
    set_brain_eat_decision(context, herbivore);
    feeding_system.tick(context);

    EXPECT_LT(plant_comp.energy, initial_plant_energy) << "Plant should lose energy";
    EXPECT_GT(registry.get<DigestionComponent>(herbivore).total_substrate(), initial_gut_energy)
        << "Herbivore should ingest plant energy";
}

TEST(IntegrationSystemOrdering, SuccessfulFeedsRequireMeaningfulNetGain) {
    struct FeedResult {
        EcologicalFitnessLedgerComponent ledger{};
        FeedingExperienceComponent experience{};
    };
    auto run_feed = [](double plant_energy) {
        SimulationFixture fixture;
        auto config = create_test_env_config(2025);
        initialize_environment(fixture.app().registry(), fixture.app().world(), config);

        auto& registry = fixture.app().registry();
        const GenomeId genome_id = fixture.create_test_genome(12345);
        const entt::entity herbivore = fixture.spawn_herbivore(Vec3{10, 0, 10}, genome_id);
        const entt::entity plant = fixture.spawn_plant(Vec3{10.5, 0, 10}, 0, plant_energy);
        registry.get<PlantComponent>(plant).max_energy = std::max(plant_energy, 20.0);

        auto& metabolism = registry.get<MetabolismComponent>(herbivore);
        metabolism.energy = metabolism.max_energy * 0.5;
        auto& intent = registry.get<FeedingIntent>(herbivore);
        intent.request_eat = true;
        intent.rate = 100.0;

        DerivedStateRefreshSystem refresh;
        SimulationContext refresh_context(
            registry, 0.1, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &fixture.app().world());
        refresh.tick(refresh_context);

        FeedingSystem feeding_system;
        SimulationContext context(
            registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, &fixture.app().world());
        set_brain_eat_decision(context, herbivore);
        feeding_system.tick(context);

        return FeedResult{
            .ledger = registry.get<EcologicalFitnessLedgerComponent>(herbivore),
            .experience = registry.get<FeedingExperienceComponent>(herbivore),
        };
    };

    const auto tiny_feed = run_feed(0.01);
    EXPECT_GT(tiny_feed.ledger.feeding_events, 0U);
    EXPECT_EQ(tiny_feed.experience.successful_feeds, 0U)
        << "Tiny positive gains should not satisfy reproduction feeding experience";

    const auto meaningful_feed = run_feed(20.0);
    EXPECT_GT(meaningful_feed.experience.successful_feeds, 0U);
}

TEST(IntegrationSystemOrdering, BrainControlledHerbivoreRequiresEatDecisionToFeed) {
    SimulationFixture fixture;
    auto config = create_test_env_config(2025);
    initialize_environment(fixture.app().registry(), fixture.app().world(), config);

    auto& registry = fixture.app().registry();
    const GenomeId genome_id = fixture.create_test_genome(12345);
    const entt::entity herbivore = fixture.spawn_herbivore(Vec3{10, 0, 10}, genome_id);
    const entt::entity plant = fixture.spawn_plant(Vec3{10.5, 0, 10}, 0, 20.0);

    auto& metabolism = registry.get<MetabolismComponent>(herbivore);
    metabolism.energy = metabolism.max_energy * 0.5;
    auto& intent = registry.get<FeedingIntent>(herbivore);
    intent.request_eat = true;
    intent.rate = 100.0;

    refresh_derived_state(registry, &fixture.app().world());

    FeedingSystem feeding_system;
    SimulationContext context(
        registry, 0.1, 0.0, 0, FramePhase::ResolveEcology, nullptr, &fixture.app().world());
    feeding_system.tick(context);

    EXPECT_EQ(registry.get<EcologicalFitnessLedgerComponent>(herbivore).feeding_events, 0U);
    EXPECT_DOUBLE_EQ(registry.get<PlantComponent>(plant).energy, 20.0);
}

TEST(IntegrationSystemOrdering, FitnessAfterFeeding) {
    SimulationFixture fixture;
    auto config = create_test_env_config(2025);
    initialize_environment(fixture.app().registry(), fixture.app().world(), config);

    auto& registry = fixture.app().registry();

    const GenomeId genome_id = fixture.create_test_genome(12345);
    const entt::entity herbivore = fixture.spawn_herbivore(Vec3{10, 0, 10}, genome_id);

    auto& metab = registry.get<MetabolismComponent>(herbivore);
    metab.energy = 50.0;

    auto& fitness = registry.get<FitnessComponent>(herbivore);
    const double initial_energy_int = fitness.energy_int_accum;

    FitnessUpdateSystem fitness_system(FitnessWeights{0.0, 1.0, 0.0});  // Only energy weight

    SimulationContext context(
        registry, 0.016, 0.0, 0, FramePhase::Accounting, nullptr, &fixture.app().world());
    fitness_system.tick(context);

    EXPECT_GT(fitness.energy_int_accum, initial_energy_int)
        << "Fitness should accumulate energy integral";
}

TEST(IntegrationSystemOrdering, MetabolismAfterFitness) {
    SimulationFixture fixture;
    auto config = create_test_env_config(2025);
    initialize_environment(fixture.app().registry(), fixture.app().world(), config);

    auto& registry = fixture.app().registry();

    const GenomeId genome_id = fixture.create_test_genome(12345);
    const entt::entity herbivore = fixture.spawn_herbivore(Vec3{10, 0, 10}, genome_id);

    auto& metab = registry.get<MetabolismComponent>(herbivore);
    metab.energy = 100.0;
    metab.basal_rate = 1.0;

    FitnessUpdateSystem fitness_system(FitnessWeights{1.0, 1.0, 1.0});
    MetabolismSystem metabolism_system(false);  // Don't destroy on zero

    SimulationContext context(
        registry, 0.016, 0.0, 0, FramePhase::ResolveEcology, nullptr, &fixture.app().world());
    fitness_system.tick(context);
    metabolism_system.tick(context);

    EXPECT_LT(metab.energy, 100.0) << "Metabolism should consume energy";
}

TEST(IntegrationSystemOrdering, MetabolismConsumesOnlyUsableReserve) {
    entt::registry registry;
    const entt::entity entity = registry.create();
    registry.emplace<MetabolismComponent>(
        entity,
        MetabolismComponent{
            .energy = 0.05,
            .max_energy = 100.0,
            .basal_rate = 6.0,
        });
    MetabolismSystem metabolism_system(false);
    SimulationContext context(registry, 1.0 / 60.0, 0.0);
    metabolism_system.tick(context);

    const auto& metabolism = registry.get<MetabolismComponent>(entity);
    EXPECT_DOUBLE_EQ(metabolism.energy, 0.0);
}

TEST(IntegrationSystemOrdering, PlantCleanupAfterDepletion) {
    SimulationFixture fixture;
    auto config = create_test_env_config(2025);
    initialize_environment(fixture.app().registry(), fixture.app().world(), config);

    auto& registry = fixture.app().registry();

    const entt::entity plant = fixture.spawn_plant(Vec3{10, 0, 10}, 0, 0.1);
    auto& plant_comp = registry.get<PlantComponent>(plant);
    plant_comp.alive = false;
    plant_comp.time_since_depleted = 15.0;  // Past cleanup delay

    const std::size_t initial_count = registry.storage<entt::entity>().in_use();

    PlantCleanupSystem cleanup_system;
    SimulationContext context(
        registry, 0.016, 0.0, 0, FramePhase::ResolveWorld, nullptr, &fixture.app().world());
    cleanup_system.tick(context);

    EXPECT_LT(registry.storage<entt::entity>().in_use(), initial_count)
        << "Dead plants should be cleaned up";
}

TEST(IntegrationSystemOrdering, GrazedLivingPlantsCanRegrowBeforeCleanup) {
    SimulationFixture fixture;
    auto config = create_test_env_config(2025);
    initialize_environment(fixture.app().registry(), fixture.app().world(), config);

    auto& registry = fixture.app().registry();
    const entt::entity plant = fixture.spawn_plant(Vec3{10, 0, 10}, 0, 0.0);
    auto& plant_comp = registry.get<PlantComponent>(plant);
    plant_comp.alive = true;
    plant_comp.energy = 0.0;
    plant_comp.max_energy = 20.0;
    plant_comp.growth_rate = 4.0;
    plant_comp.cleanup_delay = 10.0;

    ASSERT_NE(fixture.app().world().soil_volume(), nullptr);
    auto* soil = fixture.app().world().soil_volume();
    const int sx = std::clamp(static_cast<int>(10.0 / soil->voxel_size()), 0, soil->width() - 1);
    const int sz = std::clamp(static_cast<int>(10.0 / soil->voxel_size()), 0, soil->depth() - 1);
    auto voxel = soil->at(sx, 0, sz);
    voxel.nitrogen = 10.0F;

    PlantGrowthSystem growth_system(1.0);
    for (std::uint64_t tick = 0; tick < 5 && plant_comp.energy == 0.0; ++tick) {
        SimulationContext context(
            registry, 1.0, static_cast<double>(tick), tick, FramePhase::WorldUpdate, nullptr, &fixture.app().world());
        growth_system.tick(context);
    }

    ASSERT_TRUE(registry.valid(plant));
    EXPECT_TRUE(plant_comp.alive);
    EXPECT_GT(plant_comp.energy, 0.0);

    PlantCleanupSystem cleanup_system;
    SimulationContext cleanup_context(
        registry, 1.0, 5.0, 5, FramePhase::ResolveWorld, nullptr, &fixture.app().world());
    cleanup_system.tick(cleanup_context);

    EXPECT_TRUE(registry.valid(plant)) << "Regrown plants should not be removed by cleanup";
}

TEST(IntegrationSystemOrdering, MultipleRunsDeterministic) {
    SimulationFixture fixture;
    auto config = create_test_env_config(2025);
    initialize_environment(fixture.app().registry(), fixture.app().world(), config);

    register_world_accounting(fixture.app().scheduler());

    // Run first batch
    fixture.run_steps(50);
    const auto snap1 = fixture.take_snapshot();

    // Reset and run again
    SimulationFixture fixture2;
    initialize_environment(fixture2.app().registry(), fixture2.app().world(), config);
    register_world_accounting(fixture2.app().scheduler());

    fixture2.run_steps(50);
    const auto snap2 = fixture2.take_snapshot();

    EXPECT_EQ(snap1.state_hash, snap2.state_hash) << "Multiple runs should be deterministic";
}
