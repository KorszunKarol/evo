#include "test_fixtures.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/soil_system.h"
#include "evolution/sim/fitness_update_system.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/reproduction_system.h"
#include "evolution/sim/scenario.h"
#include <cmath>
#include <gtest/gtest.h>

using namespace evolution::sim::test;
using namespace evolution::sim;

class ScenarioFixture final : public SimulationFixture {
public:
    void Initialize() {
        SetUp();
        auto& scheduler = app().scheduler();
        scheduler.add_system(Scheduler::SystemStage::WorldUpdate, std::make_unique<SoilSystem>());
        scheduler.add_system(Scheduler::SystemStage::ResolveWorld, std::make_unique<PlantSeedingSystem>(2026));
        scheduler.add_system(Scheduler::SystemStage::ResolveWorld, std::make_unique<PlantCleanupSystem>());
        scheduler.add_system(Scheduler::SystemStage::RefreshDerivedState,
                             std::make_unique<DerivedStateRefreshSystem>());
        scheduler.add_system(Scheduler::SystemStage::ResolveEcology, std::make_unique<FeedingSystem>());
        scheduler.add_system(Scheduler::SystemStage::ResolveEcology, std::make_unique<MetabolismSystem>());
        scheduler.add_system(Scheduler::SystemStage::Accounting,
                             std::make_unique<FitnessUpdateSystem>(FitnessWeights{1.0, 1.0, 1.0}));
    }

    [[nodiscard]] entt::entity spawn_herbivore(const Vec3& position,
                                               evolution::genetics::GenomeId genome_id) {
        const entt::entity entity = SimulationFixture::spawn_herbivore(position, genome_id);
        auto& registry = app().registry();
        auto& metabolism = registry.get<MetabolismComponent>(entity);
        metabolism.basal_rate = 40.0;
        auto& intent = registry.get<FeedingIntent>(entity);
        intent.rate = 4.0;
        return entity;
    }
};

class ScenarioTests : public ::testing::Test {
protected:
    ScenarioFixture fixture;
};

namespace {
double live_plant_energy(entt::registry& registry) {
    double total = 0.0;
    auto view = registry.view<PlantComponent>();
    for (auto entity : view) {
        const auto& plant = view.get<PlantComponent>(entity);
        if (plant.alive) {
            total += plant.energy;
        }
    }
    return total;
}
}  // namespace

// 1. Basic Reproduction Cycle
TEST_F(ScenarioTests, BasicReproductionCycle) {
    fixture.Initialize();
    
    // Create initial herbivores
    auto genome1 = fixture.create_test_genome(1001);
    auto genome2 = fixture.create_test_genome(1002);
    auto h1 = fixture.spawn_herbivore({1.0, 0.0, 1.0}, genome1);
    auto h2 = fixture.spawn_herbivore({3.0, 0.0, 3.0}, genome2);
    
    // Give enough energy to reproduce
    auto& registry = fixture.app().registry();
    registry.get_or_emplace<LifecycleComponent>(h1).reproduction_allowed = true;
    registry.get_or_emplace<LifecycleComponent>(h2).reproduction_allowed = true;
    auto& metab1 = registry.get<MetabolismComponent>(h1);
    auto& metab2 = registry.get<MetabolismComponent>(h2);
    metab1.energy = 150.0;
    metab2.energy = 150.0;

    auto& repro1 = registry.get<ReproductionComponent>(h1);
    auto& repro2 = registry.get<ReproductionComponent>(h2);
    repro1.timer = 0.0;
    repro2.timer = 0.0;
    repro1.energy_threshold = 50.0;
    repro2.energy_threshold = 50.0;
    repro1.mate_radius = 0.0;
    repro2.mate_radius = 0.0;

    ReproductionSystem repro_system(fixture.storage(), evolution::genetics::ReproConfig{}, 12345);
    repro_system.set_asexual_fallback(true);
    SimulationContext repro_context(registry, 0.016, 0.0);
    repro_system.tick(repro_context);
    
    fixture.run_steps(20);
    
    // Validate offspring produced (count all creatures, not just herbivores,
    // because asexual reproduction can produce carnivores depending on genome hash)
    auto snap = fixture.take_snapshot();
    std::size_t creature_count = 0;
    for (auto _ : registry.view<GenomeHandleComponent>()) { ++creature_count; }
    EXPECT_GT(creature_count, 2);
    EXPECT_GT(snap.species_counts.size(), 0);
    
    // Test determinism
    ScenarioFixture fixture2;
    fixture2.Initialize();
    auto genome1b = fixture2.create_test_genome(1001);
    auto genome2b = fixture2.create_test_genome(1002);
    auto h1b = fixture2.spawn_herbivore({1.0, 0.0, 1.0}, genome1b);
    auto h2b = fixture2.spawn_herbivore({3.0, 0.0, 3.0}, genome2b);
    auto& registry2 = fixture2.app().registry();
    registry2.get_or_emplace<LifecycleComponent>(h1b).reproduction_allowed = true;
    registry2.get_or_emplace<LifecycleComponent>(h2b).reproduction_allowed = true;
    auto& metab1b = registry2.get<MetabolismComponent>(h1b);
    auto& metab2b = registry2.get<MetabolismComponent>(h2b);
    metab1b.energy = 150.0;
    metab2b.energy = 150.0;

    auto& repro1b = registry2.get<ReproductionComponent>(h1b);
    auto& repro2b = registry2.get<ReproductionComponent>(h2b);
    repro1b.timer = 0.0;
    repro2b.timer = 0.0;
    repro1b.energy_threshold = 50.0;
    repro2b.energy_threshold = 50.0;
    repro1b.mate_radius = 0.0;
    repro2b.mate_radius = 0.0;

    ReproductionSystem repro_system2(fixture2.storage(), evolution::genetics::ReproConfig{}, 12345);
    repro_system2.set_asexual_fallback(true);
    SimulationContext repro_context2(registry2, 0.016, 0.0);
    repro_system2.tick(repro_context2);
    
    fixture2.run_steps(20);
    auto snap2 = fixture2.take_snapshot();
    EXPECT_EQ(snap.state_hash, snap2.state_hash);
}

TEST(ScenarioPresetTests, MemoryMicrocosmIsCompactAndContrasted) {
    const auto off = make_memory_microcosm_ablation_scenario();
    const auto on = make_memory_microcosm_showcase_scenario();

    EXPECT_FALSE(off.ecological_memory.enabled);
    EXPECT_TRUE(on.ecological_memory.enabled);
    EXPECT_EQ(off.environment.terrain.width_cells, 96);
    EXPECT_EQ(on.environment.terrain.width_cells, off.environment.terrain.width_cells);
    EXPECT_EQ(off.initial_population, 80U);
    EXPECT_EQ(on.environment.plants.initial_count, 260U);
    EXPECT_FALSE(on.adaptive_control.enabled);
    EXPECT_EQ(on.ecological_memory.width_cells, 0U);
    EXPECT_EQ(on.ecological_memory.height_cells, 0U);
    EXPECT_GT(on.ecological_memory.behavior_influence, off.ecological_memory.behavior_influence);
    EXPECT_GT(on.ecological_memory.plant_growth_influence, off.ecological_memory.plant_growth_influence);
    EXPECT_EQ(on.telemetry.profile, TelemetryProfile::Sampled);
}

TEST(ScenarioPresetTests, MemoryPatchScenarioUsesExplicitResourcePatches) {
    const auto off = make_memory_patch_ablation_scenario();
    const auto on = make_memory_patch_showcase_scenario();
    const auto inputs_only = make_memory_patch_inputs_only_scenario();
    const auto heritable = make_memory_patch_heritable_scenario();

    EXPECT_FALSE(off.ecological_memory.enabled);
    EXPECT_TRUE(on.ecological_memory.enabled);
    EXPECT_EQ(off.environment.terrain.width_cells, 144);
    EXPECT_EQ(off.environment.terrain.height_cells, 144);
    EXPECT_EQ(off.initial_population, 180U);
    EXPECT_EQ(off.environment.plants.initial_count, 585U);
    EXPECT_EQ(off.environment.plants.patch_count, 5U);
    EXPECT_GT(off.environment.plants.patch_radius, 0.0);
    ASSERT_EQ(off.environment.plants.patch_species_ids.size(), 5U);
    EXPECT_EQ(off.environment.plants.patch_species_ids[1], 6U);
    EXPECT_EQ(off.environment.plants.patch_species_ids[2], 7U);
    EXPECT_EQ(on.environment.plants.patch_count, off.environment.plants.patch_count);
    EXPECT_EQ(on.ecological_memory.width_cells, 0U);
    EXPECT_EQ(on.ecological_memory.height_cells, 0U);
    EXPECT_GT(on.ecological_memory.behavior_influence, off.ecological_memory.behavior_influence);
    EXPECT_TRUE(inputs_only.ecological_memory.enabled);
    EXPECT_GT(inputs_only.ecological_memory.perception_influence, 0.0);
    EXPECT_EQ(inputs_only.ecological_memory.behavior_influence, 0.0);
    EXPECT_EQ(inputs_only.ecological_memory.plant_growth_influence, 0.0);
    EXPECT_EQ(inputs_only.motor_blend, 1.0);
    EXPECT_EQ(inputs_only.foraging_scaffold, BrainInferenceSystem::ForagingScaffoldMode::InputOnly);
    EXPECT_TRUE(heritable.ecological_memory.enabled);
    EXPECT_TRUE(heritable.ecological_memory.heritable_behavior_influence);
    EXPECT_GT(heritable.ecological_memory.behavior_influence, 0.0);
    EXPECT_EQ(heritable.foraging_scaffold, BrainInferenceSystem::ForagingScaffoldMode::SoftHint);
    EXPECT_GT(heritable.motor_blend, 0.5);
}

TEST(ScenarioPresetTests, BrainMicrocosmsEncodeRequiredPatchRegimes) {
    const auto delayed = make_brain_delayed_regrowth_scenario();
    const auto risky = make_brain_risky_feast_scenario();
    const auto bloom = make_brain_corpse_bloom_scenario();
    const auto invisible = make_brain_invisible_depletion_scenario();
    const auto sparse = make_brain_sparse_uniform_scenario();
    const auto dense = make_brain_over_dense_scenario();
    const auto random_memory = make_brain_random_memory_field_scenario();
    const auto no_depletion = make_brain_no_depletion_scenario();

    EXPECT_TRUE(delayed.ecological_memory.enabled);
    EXPECT_EQ(delayed.environment.plants.patch_count, 2U);
    ASSERT_EQ(delayed.environment.plants.patch_species_ids.size(), 2U);
    EXPECT_EQ(delayed.environment.plants.patch_species_ids[0], 3U);
    EXPECT_EQ(delayed.environment.plants.patch_species_ids[1], 0U);
    EXPECT_LT(delayed.plant_growth_scale, no_depletion.plant_growth_scale);

    EXPECT_EQ(risky.environment.plants.patch_count, 2U);
    ASSERT_EQ(risky.environment.plants.patch_species_ids.size(), 2U);
    EXPECT_EQ(risky.environment.plants.patch_species_ids[1], 6U);
    EXPECT_GT(risky.ecological_memory.max_value[2], delayed.ecological_memory.max_value[2]);

    EXPECT_EQ(bloom.environment.plants.patch_count, 4U);
    EXPECT_GT(bloom.ecological_memory.plant_growth_influence, delayed.ecological_memory.plant_growth_influence);
    EXPECT_GT(bloom.ecological_memory.half_life_s[3], delayed.ecological_memory.half_life_s[3]);

    EXPECT_EQ(invisible.environment.plants.patch_count, 2U);
    ASSERT_EQ(invisible.environment.plants.patch_species_ids.size(), 2U);
    EXPECT_EQ(invisible.environment.plants.patch_species_ids[0],
              invisible.environment.plants.patch_species_ids[1]);
    EXPECT_LT(invisible.environment.soil.regeneration_rate, no_depletion.environment.soil.regeneration_rate);

    EXPECT_EQ(sparse.environment.plants.patch_count, 0U);
    EXPECT_LT(sparse.environment.plants.initial_count, delayed.environment.plants.initial_count);
    EXPECT_EQ(dense.environment.plants.patch_count, 0U);
    EXPECT_GT(dense.environment.plants.initial_count, no_depletion.environment.plants.initial_count);
    EXPECT_TRUE(random_memory.ecological_memory.enabled);
    EXPECT_TRUE(random_memory.ecological_memory.randomize_perception_samples);
    EXPECT_EQ(random_memory.ecological_memory.plant_growth_influence, 0.0);
    EXPECT_EQ(random_memory.ecological_memory.behavior_influence, 0.0);
    EXPECT_EQ(no_depletion.environment.plants.patch_count, 4U);
    EXPECT_EQ(no_depletion.niche_competition_alpha, 0.0);
}

TEST(ScenarioPresetTests, WaterFoodTradeoffEncodesEcologicalPressure) {
    const auto tradeoff = make_water_food_tradeoff_scenario();

    EXPECT_TRUE(tradeoff.water_ecology.enabled);
    EXPECT_TRUE(tradeoff.water_ecology.creature_hydration.enabled);
    EXPECT_TRUE(tradeoff.water_ecology.plant_water.enabled);
    EXPECT_EQ(tradeoff.movement_model, MovementModel::LocomotionV1);
    EXPECT_EQ(tradeoff.foraging_scaffold, BrainInferenceSystem::ForagingScaffoldMode::InputOnly);
    EXPECT_EQ(tradeoff.water_movement_scaffold, BrainInferenceSystem::ForagingScaffoldMode::Off);
    EXPECT_EQ(tradeoff.initial_population, 64U);
    EXPECT_EQ(tradeoff.environment.plants.patch_count, 4U);
    EXPECT_LT(tradeoff.environment.plants.initial_count, make_water_ecology_scenario().environment.plants.initial_count);
    EXPECT_LT(tradeoff.water_ecology.creature_hydration.max_water,
              make_water_ecology_scenario().water_ecology.creature_hydration.max_water);
    EXPECT_GT(tradeoff.water_ecology.creature_hydration.basal_thirst_rate,
              make_water_ecology_scenario().water_ecology.creature_hydration.basal_thirst_rate);
    EXPECT_LT(tradeoff.water_ecology.plant_water.rain_regen_rate,
              make_water_ecology_scenario().water_ecology.plant_water.rain_regen_rate);
    EXPECT_FALSE(tradeoff.adaptive_control.enabled);
    EXPECT_EQ(tradeoff.telemetry.profile, TelemetryProfile::Sampled);
}

TEST(ScenarioPresetTests, PatchEcologyValidationPresetsEncodeContrasts) {
    const auto succession = make_patch_succession_microcosm_scenario();
    const auto overgraze = make_patch_overgraze_recovery_scenario();
    const auto mosaic = make_patch_mosaic_validation_scenario();
    const auto autonomous = make_patch_autonomous_strategy_validation_scenario();
    const auto autonomous_no_scaffold = make_patch_autonomous_strategy_no_scaffold_scenario();
    const auto control = make_uniform_resource_negative_control_scenario();
    const auto default_scenario = make_default_scenario();

    EXPECT_TRUE(default_scenario.patch_ecology.enabled);
    EXPECT_TRUE(succession.patch_ecology.enabled);
    EXPECT_TRUE(succession.patch_ecology.affect_plant_growth);
    EXPECT_TRUE(succession.patch_ecology.affect_plant_seeding);
    EXPECT_EQ(succession.telemetry.profile, TelemetryProfile::Sampled);
    EXPECT_GT(succession.patch_ecology.telemetry_top_patch_count, 0U);
    EXPECT_EQ(succession.environment.plants.patch_count, 4U);
    EXPECT_TRUE(succession.ecological_memory.enabled);

    EXPECT_TRUE(overgraze.patch_ecology.enabled);
    EXPECT_LT(overgraze.patch_ecology.carrying_capacity_per_patch,
              succession.patch_ecology.carrying_capacity_per_patch);
    EXPECT_GT(overgraze.initial_population, succession.initial_population);

    EXPECT_TRUE(mosaic.patch_ecology.enabled);
    EXPECT_GT(mosaic.environment.plants.patch_count, succession.environment.plants.patch_count);
    EXPECT_GT(mosaic.initial_population, succession.initial_population);
    EXPECT_GT(mosaic.patch_ecology.telemetry_top_patch_count,
              succession.patch_ecology.telemetry_top_patch_count);

    EXPECT_TRUE(autonomous.patch_ecology.enabled);
    EXPECT_EQ(autonomous.initial_brain_kind, InitialBrainKind::EvoRnn);
    EXPECT_EQ(autonomous.initial_population, 64U);
    EXPECT_EQ(autonomous.environment.plants.initial_count, 900U);
    EXPECT_EQ(autonomous.movement_model, MovementModel::LocomotionV1);
    EXPECT_DOUBLE_EQ(autonomous.motor_blend, 1.0);
    EXPECT_TRUE(autonomous.brain_foraging);
    EXPECT_EQ(autonomous.foraging_scaffold, BrainInferenceSystem::ForagingScaffoldMode::InputOnly);
    EXPECT_EQ(autonomous.water_movement_scaffold, BrainInferenceSystem::ForagingScaffoldMode::Off);
    EXPECT_TRUE(autonomous.enable_patch_sensors);
    EXPECT_TRUE(autonomous.enable_patch_food_gradient_sensors);
    EXPECT_TRUE(autonomous.enable_food_payoff_sensors);
    EXPECT_TRUE(autonomous.enable_personal_patch_memory);
    EXPECT_TRUE(autonomous.enable_option_persistence);
    EXPECT_EQ(autonomous.population.rescue_batch_size, 0U);
    EXPECT_FALSE(autonomous.adaptive_control.enabled);
    EXPECT_DOUBLE_EQ(autonomous.basal_rate_scale, 1.6);
    EXPECT_DOUBLE_EQ(autonomous.feeding_rate_scale, 2.0);
    EXPECT_DOUBLE_EQ(autonomous.reproduction_energy_threshold_scale, 0.65);
    EXPECT_DOUBLE_EQ(autonomous.max_age_seconds, 260.0);
    EXPECT_EQ(autonomous.min_successful_feeds_for_reproduction, 3U);
    EXPECT_EQ(autonomous.min_recent_successful_feeds_for_reproduction, 1U);
    EXPECT_EQ(autonomous.successful_feed_window_ticks, 1200U);
    EXPECT_DOUBLE_EQ(autonomous.predation_damage_scale, 1.20);
    EXPECT_DOUBLE_EQ(autonomous.attack_cooldown_scale, 0.90);
    EXPECT_DOUBLE_EQ(autonomous.predation_locomotion_pursuit_blend, 0.70);

    EXPECT_TRUE(autonomous_no_scaffold.patch_ecology.enabled);
    EXPECT_EQ(autonomous_no_scaffold.movement_model, MovementModel::LocomotionV1);
    EXPECT_DOUBLE_EQ(autonomous_no_scaffold.motor_blend, 1.0);
    EXPECT_FALSE(autonomous_no_scaffold.brain_foraging);
    EXPECT_EQ(autonomous_no_scaffold.foraging_scaffold,
              BrainInferenceSystem::ForagingScaffoldMode::Off);
    EXPECT_TRUE(autonomous_no_scaffold.enable_patch_sensors);
    EXPECT_TRUE(autonomous_no_scaffold.enable_patch_food_gradient_sensors);
    EXPECT_TRUE(autonomous_no_scaffold.enable_food_payoff_sensors);
    EXPECT_TRUE(autonomous_no_scaffold.enable_personal_patch_memory);
    EXPECT_EQ(autonomous_no_scaffold.min_successful_feeds_for_reproduction, 3U);
    EXPECT_EQ(autonomous_no_scaffold.min_recent_successful_feeds_for_reproduction, 1U);
    EXPECT_EQ(autonomous_no_scaffold.successful_feed_window_ticks, 1200U);

    EXPECT_FALSE(control.patch_ecology.enabled);
    EXPECT_FALSE(control.ecological_memory.enabled);
    EXPECT_EQ(control.environment.plants.patch_count, 0U);
    EXPECT_LT(control.niche_competition_alpha, succession.niche_competition_alpha);
}

// 2. Predation Dynamics
TEST_F(ScenarioTests, PredationDynamics) {
    fixture.Initialize();
    
    auto genome = fixture.create_test_genome(2001);
    auto herbivore = fixture.spawn_herbivore({0.0, 0.0, 0.0}, genome);
    
    for (int i = 0; i < 5; ++i) {
        double angle = i * 6.28 / 5.0;
        double radius = 2.0;
        fixture.spawn_plant({
            std::cos(angle) * radius,
            0.0,
            std::sin(angle) * radius
        }, 0, 15.0);
    }
    
    auto& registry = fixture.app().registry();
    auto& metab = registry.get<MetabolismComponent>(herbivore);
    metab.energy = 100.0;
    metab.basal_rate = 2.0;
    auto& intent = registry.get<FeedingIntent>(herbivore);
    intent.rate = 8.0;
    const double initial_plant_energy = live_plant_energy(registry);
    
    fixture.run_steps(10);
    auto snap = fixture.take_snapshot();
    
    auto metab_after = registry.get<MetabolismComponent>(herbivore);
    EXPECT_GT(metab_after.energy, 100.0);
    EXPECT_LT(live_plant_energy(registry), initial_plant_energy);
    
    ScenarioFixture fixture2;
    fixture2.Initialize();
    auto genome2 = fixture2.create_test_genome(2001);
    auto herbivore2 = fixture2.spawn_herbivore({0.0, 0.0, 0.0}, genome2);
    for (int i = 0; i < 5; ++i) {
        double angle = i * 6.28 / 5.0;
        double radius = 2.0;
        fixture2.spawn_plant({
            std::cos(angle) * radius,
            0.0,
            std::sin(angle) * radius
        }, 0, 15.0);
    }
    auto& registry2 = fixture2.app().registry();
    auto& metab2 = registry2.get<MetabolismComponent>(herbivore2);
    metab2.energy = 100.0;
    metab2.basal_rate = 2.0;
    auto& intent2 = registry2.get<FeedingIntent>(herbivore2);
    intent2.rate = 8.0;
    fixture2.run_steps(10);
    auto snap2 = fixture2.take_snapshot();
    EXPECT_EQ(snap.state_hash, snap2.state_hash);
}

// 3. Species Formation
TEST_F(ScenarioTests, SpeciesFormation) {
    fixture.Initialize();
    
    std::vector<evolution::genetics::GenomeId> genomes;
    for (int i = 0; i < 10; ++i) {
        genomes.push_back(fixture.create_test_genome(3000 + i));
    }
    
    for (int i = 0; i < 10; ++i) {
        double angle = i * 6.28 / 10.0;
        double radius = 5.0;
        fixture.spawn_herbivore({
            std::cos(angle) * radius,
            0.0,
            std::sin(angle) * radius
        }, genomes[i]);
    }
    
    fixture.run_steps(100);
    
    auto snap = fixture.take_snapshot();
    EXPECT_GE(snap.species_counts.size(), 1);
    EXPECT_LE(snap.species_counts.size(), 10);
    
    ScenarioFixture fixture2;
    fixture2.Initialize();
    std::vector<evolution::genetics::GenomeId> genomes2;
    for (int i = 0; i < 10; ++i) {
        genomes2.push_back(fixture2.create_test_genome(3000 + i));
    }
    for (int i = 0; i < 10; ++i) {
        double angle = i * 6.28 / 10.0;
        double radius = 5.0;
        fixture2.spawn_herbivore({
            std::cos(angle) * radius,
            0.0,
            std::sin(angle) * radius
        }, genomes2[i]);
    }
    fixture2.run_steps(100);
    auto snap2 = fixture2.take_snapshot();
    EXPECT_EQ(snap.state_hash, snap2.state_hash);
}

// 4. Resource Depletion
TEST_F(ScenarioTests, ResourceDepletion) {
    fixture.Initialize();
    
    auto genome = fixture.create_test_genome(4000);
    for (int i = 0; i < 20; ++i) {
        double angle = i * 6.28 / 20.0;
        double radius = 4.0;
        fixture.spawn_herbivore({
            std::cos(angle) * radius,
            0.0,
            std::sin(angle) * radius
        }, genome);
    }
    
    for (int i = 0; i < 50; ++i) {
        double x = (i % 10) * 6.0 - 3.0;
        double z = (i / 10) * 6.0 - 3.0;
        fixture.spawn_plant({x, 0.0, z}, 0, 5.0);
    }
    
    fixture.run_steps(500);
    
    auto snap = fixture.take_snapshot();
    EXPECT_LT(snap.total_biomass, 50.0 * 20.0);
    EXPECT_LT(snap.herbivore_count, 20);
    
    ScenarioFixture fixture2;
    fixture2.Initialize();
    auto genome2 = fixture2.create_test_genome(4000);
    for (int i = 0; i < 20; ++i) {
        double angle = i * 6.28 / 20.0;
        double radius = 4.0;
        fixture2.spawn_herbivore({
            std::cos(angle) * radius,
            0.0,
            std::sin(angle) * radius
        }, genome2);
    }
    for (int i = 0; i < 50; ++i) {
        double x = (i % 10) * 6.0 - 3.0;
        double z = (i / 10) * 6.0 - 3.0;
        fixture2.spawn_plant({x, 0.0, z}, 0, 5.0);
    }
    fixture2.run_steps(500);
    auto snap2 = fixture2.take_snapshot();
    EXPECT_EQ(snap.state_hash, snap2.state_hash);
}

// 5. Extinction Event
TEST_F(ScenarioTests, ExtinctionEvent) {
    fixture.Initialize();
    
    auto genome = fixture.create_test_genome(5000);
    for (int i = 0; i < 10; ++i) {
        double angle = i * 6.28 / 10.0;
        double radius = 3.0;
        fixture.spawn_herbivore({
            std::cos(angle) * radius,
            0.0,
            std::sin(angle) * radius
        }, genome);
    }

    {
        auto& registry = fixture.app().registry();
        auto view = registry.view<MetabolismComponent, FeedingIntent, HerbivoreTag>();
        view.each([](MetabolismComponent& metab, FeedingIntent& intent) {
            metab.basal_rate = 80.0;
            intent.rate = 2.0;
        });
    }
    
    for (int i = 0; i < 10; ++i) {
        double x = (i % 5) * 10.0 - 5.0;
        double z = (i / 5) * 10.0 - 5.0;
        fixture.spawn_plant({x, 0.0, z}, 0, 2.0);
    }
    
    fixture.run_steps(200);
    
    auto snap = fixture.take_snapshot();
    EXPECT_LT(snap.herbivore_count, 10);
    
    ScenarioFixture fixture2;
    fixture2.Initialize();
    auto genome2 = fixture2.create_test_genome(5000);
    for (int i = 0; i < 10; ++i) {
        double angle = i * 6.28 / 10.0;
        double radius = 3.0;
        fixture2.spawn_herbivore({
            std::cos(angle) * radius,
            0.0,
            std::sin(angle) * radius
        }, genome2);
    }

    {
        auto& registry2 = fixture2.app().registry();
        auto view2 = registry2.view<MetabolismComponent, FeedingIntent, HerbivoreTag>();
        view2.each([](MetabolismComponent& metab, FeedingIntent& intent) {
            metab.basal_rate = 80.0;
            intent.rate = 2.0;
        });
    }
    for (int i = 0; i < 10; ++i) {
        double x = (i % 5) * 10.0 - 5.0;
        double z = (i / 5) * 10.0 - 5.0;
        fixture2.spawn_plant({x, 0.0, z}, 0, 2.0);
    }
    fixture2.run_steps(200);
    auto snap2 = fixture2.take_snapshot();
    EXPECT_EQ(snap.state_hash, snap2.state_hash);
}

// 6. Ecology Viability: pilot band top point produces births
TEST(EcologyViability, BirthsOccurInPilotBand) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_benchmark_scenario();
    scenario.basal_rate_scale = 2.0;
    scenario.starting_energy_fraction = 0.7;
    scenario.plant_growth_scale = 0.20;
    scenario.environment.plants.initial_count = 96;
    scenario.initial_population = 32;
    scenario.genome_seed = 1000;
    scenario.reproduction_seed = 1001;
    scenario.motor_blend = 1.0;
    scenario.brain_foraging = false;
    scenario.max_age_seconds = 500.0;

    // Population controls matching the sweep tool
    const int plant_count = 96;
    scenario.population.plant_soft_capacity = static_cast<std::size_t>(plant_count * 4);
    scenario.population.plant_high_pressure_capacity = static_cast<std::size_t>(plant_count * 8);
    scenario.population.min_plant_seeding_multiplier = 0.01;
    scenario.population.max_plant_seeding_multiplier = 1.0;
    scenario.population.plant_pressure_gain = 1.5;
    scenario.population.density_feedback_gain = 1.0;
    scenario.population.herbivore_pressure_gain = 0.8;
    scenario.population.seeding_update_interval_s = 0.5;

    setup_scenario(app, storage, scenario);

    // Cap vision to match sweep tool behavior
    {
        auto view = app.registry().view<VisionComponent>();
        for (auto entity : view) {
            auto& vision = view.get<VisionComponent>(entity);
            vision.num_rays = std::min<std::uint32_t>(vision.num_rays, 8);
            vision.max_range = std::min(vision.max_range, 12.0);
        }
    }

    for (int tick = 0; tick < 1500; ++tick) {
        app.tick();
    }

    auto* counters = app.world().population_event_counters();
    ASSERT_NE(counters, nullptr);
    EXPECT_GT(counters->births_total, 0u);

    auto& registry = app.registry();
    int final_pop = static_cast<int>(registry.view<MetabolismComponent, GenomeHandleComponent>().size_hint());
    EXPECT_GT(final_pop, 0);
}

// 7. Ecology Viability: stagnant edge produces no births
TEST(EcologyViability, StagnantEdgeNoBirths) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_benchmark_scenario();
    scenario.basal_rate_scale = 3.0;
    scenario.starting_energy_fraction = 0.5;
    scenario.plant_growth_scale = 0.20;
    scenario.environment.plants.initial_count = 96;
    scenario.initial_population = 32;
    scenario.genome_seed = 1000;
    scenario.reproduction_seed = 1001;
    scenario.motor_blend = 1.0;
    scenario.brain_foraging = false;
    scenario.max_age_seconds = 500.0;

    const int plant_count = 96;
    scenario.population.plant_soft_capacity = static_cast<std::size_t>(plant_count * 4);
    scenario.population.plant_high_pressure_capacity = static_cast<std::size_t>(plant_count * 8);
    scenario.population.min_plant_seeding_multiplier = 0.01;
    scenario.population.max_plant_seeding_multiplier = 1.0;
    scenario.population.plant_pressure_gain = 1.5;
    scenario.population.density_feedback_gain = 1.0;
    scenario.population.herbivore_pressure_gain = 0.8;
    scenario.population.seeding_update_interval_s = 0.5;

    setup_scenario(app, storage, scenario);

    {
        auto view = app.registry().view<VisionComponent>();
        for (auto entity : view) {
            auto& vision = view.get<VisionComponent>(entity);
            vision.num_rays = std::min<std::uint32_t>(vision.num_rays, 8);
            vision.max_range = std::min(vision.max_range, 12.0);
        }
    }

    for (int tick = 0; tick < 1500; ++tick) {
        app.tick();
    }

    auto* counters = app.world().population_event_counters();
    ASSERT_NE(counters, nullptr);
    EXPECT_EQ(counters->births_total, 0u);
}
