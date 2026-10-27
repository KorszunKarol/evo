#include "test_fixtures.h"
#include "evolution/genetics/body_plan.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/soil_system.h"
#include "evolution/sim/fitness_update_system.h"
#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/reproduction_system.h"
#include "evolution/sim/scenario.h"
#include <cmath>
#include <filesystem>
#include <gtest/gtest.h>
#include <span>
#include <unordered_set>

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

void set_cached_brain_eat_decision(SimulationApp& app, entt::entity entity) {
    auto& brain = app.registry().get<BrainComponent>(entity);
    brain.update_interval = 1000.0;
    brain.accumulator = 0.0;
    auto& decision = app.ai_state().decisions.get_or_create(entity);
    decision.eat = true;
    decision.eat_source = ActionSource::Brain;
    decision.valid = true;
    decision.fresh_this_tick = true;
    decision.last_update_tick = app.tick_count();
    decision.age_s = 0.0;
    decision.meta.valid = true;
    decision.meta.fresh_this_tick = true;
    decision.meta.last_update_tick = app.tick_count();
    decision.meta.age_s = 0.0;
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
    metab1.energy = 10000.0;
    metab2.energy = 10000.0;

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
    metab1b.energy = 10000.0;
    metab2b.energy = 10000.0;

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
    EXPECT_EQ(default_scenario.initial_population, 300U);
    EXPECT_EQ(default_scenario.environment.plants.initial_count, 1500U);
    EXPECT_EQ(default_scenario.environment.plants.patch_count, 32U);
    EXPECT_DOUBLE_EQ(default_scenario.environment.plants.patch_radius, 28.0);
    EXPECT_DOUBLE_EQ(default_scenario.environment.plants.patch_margin_fraction, 0.08);
    EXPECT_EQ(default_scenario.population.rescue_batch_size, 0U);
    EXPECT_FALSE(default_scenario.adaptive_control.enabled);
    EXPECT_FALSE(default_scenario.enable_population_control);
    EXPECT_FALSE(default_scenario.enable_reproduction_density_gate);
    EXPECT_FALSE(default_scenario.asexual_fallback);
    EXPECT_EQ(default_scenario.energy_economy_mode,
              EnergyEconomyMode::V2Active);
    EXPECT_EQ(default_scenario.telemetry.profile, TelemetryProfile::Lean);
    EXPECT_EQ(default_scenario.foraging_scaffold,
              BrainInferenceSystem::ForagingScaffoldMode::InputOnly);
    EXPECT_DOUBLE_EQ(default_scenario.motor_blend, 1.0);
    EXPECT_EQ(default_scenario.ecological_selection.mode,
              EcologicalSelectionMode::Shadow);
    EXPECT_DOUBLE_EQ(default_scenario.basal_rate_scale, 0.75);
    EXPECT_DOUBLE_EQ(default_scenario.asexual_offspring_start_energy_fraction, 0.35);
    EXPECT_DOUBLE_EQ(default_scenario.sexual_offspring_start_energy_fraction, 0.40);
    EXPECT_EQ(default_scenario.movement_model, MovementModel::LocomotionV1);
    EXPECT_EQ(default_scenario.min_successful_feeds_for_reproduction, 3U);
    EXPECT_EQ(default_scenario.min_recent_successful_feeds_for_reproduction, 1U);
    EXPECT_EQ(default_scenario.successful_feed_window_ticks, 1200U);
    EXPECT_FALSE(default_scenario.require_brain_attributed_feeds_for_reproduction);
    EXPECT_DOUBLE_EQ(default_scenario.predation_locomotion_pursuit_blend, 0.0);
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
    EXPECT_TRUE(autonomous.require_brain_attributed_feeds_for_reproduction);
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
    EXPECT_TRUE(autonomous_no_scaffold.require_brain_attributed_feeds_for_reproduction);

    EXPECT_FALSE(control.patch_ecology.enabled);
    EXPECT_FALSE(control.ecological_memory.enabled);
    EXPECT_EQ(control.environment.plants.patch_count, 0U);
    EXPECT_LT(control.niche_competition_alpha, succession.niche_competition_alpha);
}

TEST(ScenarioPresetTests, InitialPopulationSeedsMatureFounders) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_benchmark_scenario();
    scenario.initial_population = 24;
    scenario.environment.plants.initial_count = 48;
    scenario.telemetry.enabled = false;
    scenario.telemetry.profile = TelemetryProfile::Off;

    setup_scenario(app, storage, scenario);

    std::size_t founders = 0;
    auto view = app.registry().view<LineageComponent, LifecycleComponent, MetabolismComponent, ReproductionComponent>();
    for (auto entity : view) {
        const auto& lineage = view.get<LineageComponent>(entity);
        if (lineage.generation != 0) {
            continue;
        }
        ++founders;
        const auto& lifecycle = view.get<LifecycleComponent>(entity);
        const auto& metabolism = view.get<MetabolismComponent>(entity);
        const auto& reproduction = view.get<ReproductionComponent>(entity);
        EXPECT_TRUE(lifecycle.reproduction_allowed);
        EXPECT_GT(lifecycle.age, 0.0);
        EXPECT_DOUBLE_EQ(metabolism.age, lifecycle.age);
        EXPECT_GE(reproduction.timer, 0.0);
        EXPECT_LT(reproduction.timer, reproduction.cooldown);
    }

    EXPECT_EQ(founders, scenario.initial_population);
}

TEST(ScenarioPresetTests, PhenotypeChargesCanonicalDerivedBasalRateOnce) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    const auto genome_id = storage.create_random(0xC057CA1ULL);
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->basal_rate_scale = 1.0;
    app.world().set_evolution_tuning(std::move(tuning));

    const entt::entity entity = app.registry().create();
    const auto build = evolution::genetics::PhenotypeBuilder::build(
        genome_id, app.registry(), entity, storage, &app.world());
    ASSERT_TRUE(build.ok) << build.msg;
    ASSERT_GT(build.traits.brain_cost, 0.0);
    const double body_maintenance =
        std::max(0.1, 0.025 * std::pow(std::max(0.05, build.traits.mass), 0.75));
    EXPECT_GE(build.traits.basal_rate, body_maintenance);
    EXPECT_LE(build.traits.basal_rate, body_maintenance * 1.5 + 1e-6);

    const auto& lifecycle = app.registry().get<LifecycleComponent>(entity);
    const auto& ecology = app.registry().get<EcologicalTraitComponent>(entity);
    const double ecological_cost =
        std::clamp(1.04 + ecology.armor * 0.05 + ecology.detox_capacity * 0.035 +
                       ecology.water_mobility * 0.035 + ecology.sensory_acuity * 0.03 -
                       (ecology.movement_efficiency - 1.0) * 0.04,
                   0.85,
                   1.25);
    const auto* body = storage.get(genome_id)->body();
    const double structural_cost =
        evolution::genetics::ComputeConsequences(
            evolution::genetics::DevelopBody(evolution::genetics::PlanGenes(*body), body->mass_density()))
            .structural_basal_scale;
    EXPECT_DOUBLE_EQ(lifecycle.base_basal_rate,
                     std::max(0.05, build.traits.basal_rate) * ecological_cost * structural_cost);
    EXPECT_LT(lifecycle.base_basal_rate,
              std::max(0.05, build.traits.basal_rate + build.traits.brain_cost));

    auto& metabolism = app.registry().get<MetabolismComponent>(entity);
    const double expected_stage_rate =
        std::max(0.01,
                 lifecycle.base_basal_rate *
                     std::clamp(lifecycle.energy_scale * lifecycle.size_scale,
                                0.35,
                                1.25));
    EXPECT_NEAR(metabolism.basal_rate, expected_stage_rate, 1e-12);
    metabolism.energy = std::max(10.0, metabolism.basal_rate * 2.0);
    const double reserve_before = metabolism.energy;
    app.world().set_energy_economy_mode(EnergyEconomyMode::V2Active);
    app.world().energy_economy().begin_tick(
        0, capture_legacy_energy_stocks(app.registry()));
    MetabolismSystem metabolism_system(false);
    SimulationContext metabolism_context(app.registry(),
                                          1.0,
                                          0.0,
                                          0,
                                          FramePhase::ResolveEcology,
                                          nullptr,
                                          &app.world());
    metabolism_system.tick(metabolism_context);
    app.world().energy_economy().finalize_tick(
        capture_legacy_energy_stocks(app.registry()));
    EXPECT_NEAR(reserve_before - metabolism.energy,
                metabolism.basal_rate,
                1e-12);
    const auto* frame = app.world().energy_economy().frame();
    ASSERT_NE(frame, nullptr);
    EXPECT_NEAR(frame->tracked_storage_effects[static_cast<std::size_t>(
                    EnergyFlowKind::MetabolicDissipation)],
                -metabolism.basal_rate,
                1e-12);
    EXPECT_NEAR(frame->closure_error, 0.0, 1e-12);
}

TEST(ScenarioPresetTests, LifeStageGrowthDoesNotMintStoredEnergyOrDoubleAdvanceAge) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    const auto genome_id = storage.create_random(0xA63E5EEDULL);
    const entt::entity entity = app.registry().create();
    const auto build = evolution::genetics::PhenotypeBuilder::build(
        genome_id, app.registry(), entity, storage, &app.world());
    ASSERT_TRUE(build.ok) << build.msg;

    const auto* genome = storage.get(genome_id);
    ASSERT_NE(genome, nullptr);
    ASSERT_NE(genome->life_stages(), nullptr);
    ASSERT_GE(genome->life_stages()->size(), 2U);
    const auto* adult = genome->life_stages()->Get(1);
    ASSERT_NE(adult, nullptr);

    auto& lifecycle = app.registry().get<LifecycleComponent>(entity);
    auto& metabolism = app.registry().get<MetabolismComponent>(entity);
    lifecycle.stage_index = 0;
    lifecycle.age = std::max(0.0, static_cast<double>(adult->age()) - 0.5);
    metabolism.age = lifecycle.age;
    const double juvenile_capacity = metabolism.max_energy;
    const double stored_before = juvenile_capacity * 0.25;
    metabolism.energy = stored_before;

    LifecycleUpdateSystem lifecycle_system(storage);
    SimulationContext lifecycle_context(app.registry(), 1.0, 0.0, 0,
                                        FramePhase::Decide, nullptr, &app.world());
    lifecycle_system.tick(lifecycle_context);

    EXPECT_GT(metabolism.max_energy, juvenile_capacity);
    EXPECT_NEAR(metabolism.energy, stored_before, 1e-9);
    EXPECT_DOUBLE_EQ(metabolism.age, lifecycle.age);
    const double age_after_lifecycle = lifecycle.age;

    metabolism.basal_rate = 0.0;
    MetabolismSystem metabolism_system(false);
    SimulationContext metabolism_context(app.registry(), 1.0, 0.0, 0,
                                          FramePhase::ResolveEcology, nullptr, &app.world());
    metabolism_system.tick(metabolism_context);

    EXPECT_DOUBLE_EQ(lifecycle.age, age_after_lifecycle);
    EXPECT_DOUBLE_EQ(metabolism.age, age_after_lifecycle);
    EXPECT_NEAR(metabolism.energy, stored_before, 1e-9);
}

TEST(ScenarioPresetTests, ImportedGenomeCohortSeedsFounderPopulation) {
    evolution::genetics::GenomeStorage source_storage;
    const evolution::genetics::GenomeId first = source_storage.create_random(707);
    const evolution::genetics::GenomeId second = source_storage.create_random(808);
    const std::filesystem::path cohort_path =
        std::filesystem::temp_directory_path() / "evolution_imported_founder_population.evgcohort";
    const evolution::genetics::GenomeId exported[] = {first, second};
    ASSERT_EQ(source_storage.export_genomes(
                  cohort_path,
                  std::span<const evolution::genetics::GenomeId>{exported, 2}),
              2U);

    SimulationScenario scenario = make_patch_autonomous_strategy_no_scaffold_scenario();
    scenario.imported_genome_cohort = cohort_path;
    scenario.initial_population = 2;
    scenario.initial_brain_kind = InitialBrainKind::Any;
    scenario.environment.plants.initial_count = 16;
    scenario.enable_species_index = false;
    scenario.telemetry.enabled = false;
    scenario.telemetry.profile = TelemetryProfile::Off;

    SimulationApp app;
    evolution::genetics::GenomeStorage run_storage;
    setup_scenario(app, run_storage, scenario);

    std::unordered_set<evolution::genetics::GenomeId> alive;
    auto view = app.registry().view<GenomeHandleComponent, MetabolismComponent>();
    for (auto entity : view) {
        alive.insert(view.get<GenomeHandleComponent>(entity).id);
    }
    EXPECT_TRUE(alive.contains(first));
    EXPECT_TRUE(alive.contains(second));
    EXPECT_EQ(alive.size(), 2U);

    std::filesystem::remove(cohort_path);
}

TEST(ScenarioPresetTests, AliveGenomeCohortExportPrefersMatureBrainFedCandidates) {
    ScenarioFixture fixture;
    fixture.Initialize();
    auto& registry = fixture.app().registry();

    const auto juvenile_genome = fixture.create_test_genome(10101);
    const auto mature_genome = fixture.create_test_genome(20202);
    const auto stronger_genome = fixture.create_test_genome(30303);

    const auto juvenile = fixture.spawn_herbivore({10.0, 0.0, 10.0}, juvenile_genome);
    const auto mature = fixture.spawn_herbivore({12.0, 0.0, 10.0}, mature_genome);
    const auto stronger = fixture.spawn_herbivore({14.0, 0.0, 10.0}, stronger_genome);
    const auto stronger_clone = fixture.spawn_herbivore({16.0, 0.0, 10.0}, stronger_genome);

    registry.get<MetabolismComponent>(juvenile).age = 30.0;
    registry.get<MetabolismComponent>(mature).age = 20.0;
    registry.get<MetabolismComponent>(stronger).age = 15.0;
    registry.get<MetabolismComponent>(stronger_clone).age = 14.0;

    registry.get_or_emplace<LifecycleComponent>(juvenile).reproduction_allowed = false;
    registry.get_or_emplace<LifecycleComponent>(mature).reproduction_allowed = true;
    registry.get_or_emplace<LifecycleComponent>(stronger).reproduction_allowed = true;
    registry.get_or_emplace<LifecycleComponent>(stronger_clone).reproduction_allowed = true;

    registry.get_or_emplace<LineageComponent>(juvenile).generation = 3;
    registry.get_or_emplace<LineageComponent>(mature).generation = 1;
    registry.get_or_emplace<LineageComponent>(stronger).generation = 2;
    registry.get_or_emplace<LineageComponent>(stronger_clone).generation = 2;

    auto& mature_experience = registry.get_or_emplace<FeedingExperienceComponent>(mature);
    mature_experience.successful_feeds = 8;
    mature_experience.brain_attributed_successful_feeds = 8;
    auto& stronger_experience = registry.get_or_emplace<FeedingExperienceComponent>(stronger);
    stronger_experience.successful_feeds = 12;
    stronger_experience.brain_attributed_successful_feeds = 12;
    auto& stronger_clone_experience =
        registry.get_or_emplace<FeedingExperienceComponent>(stronger_clone);
    stronger_clone_experience.successful_feeds = 10;
    stronger_clone_experience.brain_attributed_successful_feeds = 10;

    const std::filesystem::path cohort_path =
        std::filesystem::temp_directory_path() / "evolution_ranked_alive_export.evgcohort";
    ASSERT_EQ(export_alive_genome_cohort(registry, fixture.storage(), cohort_path, 2), 2U);

    evolution::genetics::GenomeStorage imported;
    const auto loaded = imported.import_genomes(cohort_path);
    ASSERT_EQ(loaded.size(), 2U);
    EXPECT_EQ(loaded[0], stronger_genome);
    EXPECT_EQ(loaded[1], mature_genome);

    std::filesystem::remove(cohort_path);
}

TEST(ScenarioPresetTests, AliveGenomeCohortExportSkipsDeadGenomeHandles) {
    ScenarioFixture fixture;
    fixture.Initialize();
    auto& registry = fixture.app().registry();

    const auto dead_genome = fixture.create_test_genome(40404);
    const auto alive_genome = fixture.create_test_genome(50505);

    const auto dead = fixture.spawn_herbivore({10.0, 0.0, 10.0}, dead_genome);
    const auto alive = fixture.spawn_herbivore({12.0, 0.0, 10.0}, alive_genome);

    registry.get<MetabolismComponent>(dead).energy = 0.0;
    registry.get<HealthComponent>(dead).health = 0.0;
    registry.get<MetabolismComponent>(alive).energy = 25.0;

    const std::filesystem::path cohort_path =
        std::filesystem::temp_directory_path() / "evolution_alive_only_export.evgcohort";
    ASSERT_EQ(export_alive_genome_cohort(registry, fixture.storage(), cohort_path, 8), 1U);

    evolution::genetics::GenomeStorage imported;
    const auto loaded = imported.import_genomes(cohort_path);
    ASSERT_EQ(loaded.size(), 1U);
    EXPECT_EQ(loaded[0], alive_genome);

    std::filesystem::remove(cohort_path);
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
    intent.request_eat = true;
    intent.rate = 8.0;
    intent.reach = 3.0;
    set_cached_brain_eat_decision(fixture.app(), herbivore);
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
    intent2.request_eat = true;
    intent2.rate = 8.0;
    intent2.reach = 3.0;
    set_cached_brain_eat_decision(fixture2.app(), herbivore2);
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
    scenario.min_successful_feeds_for_reproduction = 0;
    scenario.min_recent_successful_feeds_for_reproduction = 0;
    scenario.successful_feed_window_ticks = 0;
    scenario.asexual_offspring_start_energy_fraction = 0.05;
    scenario.sexual_offspring_start_energy_fraction = 0.05;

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

// 7. Ecology Viability: no edible source cannot produce reproductive turnover
TEST(EcologyViability, ResourceFreeEnvironmentCannotFundBirths) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_benchmark_scenario();
    scenario.basal_rate_scale = 3.0;
    scenario.starting_energy_fraction = 0.5;
    scenario.plant_growth_scale = 0.0;
    scenario.environment.plants.initial_count = 0;
    scenario.initial_population = 32;
    scenario.genome_seed = 1000;
    scenario.reproduction_seed = 1001;
    scenario.motor_blend = 1.0;
    scenario.brain_foraging = false;
    scenario.max_age_seconds = 500.0;
    scenario.min_successful_feeds_for_reproduction = 100000;
    scenario.min_recent_successful_feeds_for_reproduction = 100000;
    scenario.successful_feed_window_ticks = 1500;

    scenario.population.plant_soft_capacity = 0;
    scenario.population.plant_high_pressure_capacity = 0;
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
