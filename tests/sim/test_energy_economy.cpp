#include <algorithm>
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/plant.h"
#include <cmath>
#include <memory>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/energy_accounting_system.h"
#include "evolution/sim/energy_economy.h"
#include "evolution/sim/environment/ecology.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/motor_system.h"
#include "evolution/sim/scenario_resolution.h"

namespace evolution::sim {

TEST(EnergyEconomy, CapturesAuthoritativeStoredEnergyCompartments) {
    entt::registry registry;
    const entt::entity creature = registry.create();
    registry.emplace<MetabolismComponent>(
        creature, MetabolismComponent{.energy = 42.0, .max_energy = 100.0});
    DigestionComponent digestion{};
    digestion.substrate_by_plant_species[0] = 3.0;
    digestion.substrate_by_plant_species[4] = 2.0;
    registry.emplace<DigestionComponent>(creature, digestion);

    const entt::entity plant = registry.create();
    registry.emplace<PlantComponent>(
        plant,
        PlantComponent{.energy = 15.0,
                       .max_energy = 20.0,
                       .resprout_reserve_energy = 5.0,
                       .max_resprout_reserve_energy = 5.0});

    const EnergyStockSnapshot stocks = capture_legacy_energy_stocks(registry);
    EXPECT_DOUBLE_EQ(stocks.creature_metabolic, 42.0);
    EXPECT_DOUBLE_EQ(stocks.creature_gut_substrate, 5.0);
    EXPECT_DOUBLE_EQ(stocks.plant_stored, 20.0);
    EXPECT_DOUBLE_EQ(stocks.total_stored(), 67.0);
    EXPECT_EQ(stocks.creature_count, 1U);
    EXPECT_EQ(stocks.plant_count, 1U);
}

TEST(EnergyEconomy, ShadowLedgerReportsTrackedDeltaAndClosureError) {
    EnergyEconomyState state;
    state.begin_tick(7, EnergyStockSnapshot{
                            .creature_metabolic = 40.0,
                            .plant_stored = 10.0,
                        });
    state.record_storage_effect(EnergyFlowKind::ExternalInput, 3.0);
    state.record_storage_effect(EnergyFlowKind::MetabolicDissipation, -2.0);
    state.finalize_tick(EnergyStockSnapshot{
        .creature_metabolic = 39.0,
        .plant_stored = 12.0,
    });

    const EnergyAccountingFrame* frame = state.frame();
    ASSERT_NE(frame, nullptr);
    ASSERT_TRUE(frame->finalized);
    EXPECT_EQ(frame->tick, 7U);
    EXPECT_DOUBLE_EQ(frame->observed_storage_delta, 1.0);
    EXPECT_DOUBLE_EQ(frame->tracked_storage_delta, 1.0);
    EXPECT_DOUBLE_EQ(frame->closure_error, 0.0);
}

TEST(EnergyEconomy, ActiveEconomyCreatesAuditFrames) {
    EnergyEconomyState state;
    state.begin_tick(1, EnergyStockSnapshot{.creature_metabolic = 10.0});
    ASSERT_NE(state.frame(), nullptr);
    EXPECT_EQ(state.frame()->tick, 1U);
}

TEST(EnergyEconomy, V2HerbivoryNeverCreditsMoreThanPlantDebit) {
    PlantSpeciesRegistry plants;
    EcologicalTraitComponent creature{};
    creature.reach = 2.5;
    creature.bite_force = 2.8;
    creature.gut_efficiency = 1.45;
    creature.detox_capacity = 1.8;
    creature.armor = 1.0;
    creature.water_mobility = 1.4;
    creature.resource_specialization = 1.0;

    for (std::uint8_t species_id = 0; species_id < plants.count(); ++species_id) {
        const double efficiency = compute_v2_assimilation_efficiency(
            creature, plants.get(species_id).traits);
        const FeedingCompatibility feeding = compute_v2_trait_mediated_feeding(
            creature, plants.get(species_id).traits, 20.0, 20.0, 1.0);
        EXPECT_GE(efficiency, 0.0);
        EXPECT_LE(efficiency, 1.0);
        EXPECT_GE(feeding.base_transfer, 0.0);
        EXPECT_LE(feeding.base_transfer, 20.0);
        EXPECT_NEAR(feeding.gross_gain,
                    feeding.base_transfer * efficiency,
                    1e-12);
        EXPECT_GE(feeding.net_gain, 0.0);
        EXPECT_LE(feeding.net_gain, feeding.base_transfer);
    }
}

TEST(EnergyEconomy, PrimaryProductionSeparatesSolarEnergyFromNitrogenTransfer) {
    entt::registry registry;
    const entt::entity plant_entity = registry.create();
    registry.emplace<TransformComponent>(
        plant_entity, TransformComponent{.position = {0.0, 0.0, 0.0}});
    registry.emplace<PlantComponent>(
        plant_entity,
        PlantComponent{.energy = 5.0,
                       .max_energy = 20.0,
                       .nitrogen = 0.10,
                       .growth_rate = 2.0});

    SimulationWorld world(registry);
    SoilVolumeConfig soil_config{};
    soil_config.width = 1;
    soil_config.height = 1;
    soil_config.depth = 1;
    soil_config.max_nutrient = 10.0F;
    soil_config.baseline_nutrient = 5.0F;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());

    const double soil_before = world.soil_volume()->at(0, 0, 0).nitrogen;
    const double plant_n_before = registry.get<PlantComponent>(plant_entity).nitrogen;
    world.energy_economy().begin_tick(
        0,
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));
    SimulationContext context(registry,
                              1.0,
                              0.0,
                              0,
                              FramePhase::WorldUpdate,
                              nullptr,
                              &world);
    PlantGrowthSystem system(
        1.0,
        PlantWaterEcologyConfig{},
        PrimaryProductionConfig{.solar_day_length_s = 0.0,
                                .minimum_light_fraction = 1.0,
                                .nitrogen_per_energy = 0.02,
                                .nitrogen_half_saturation = 0.5});
    system.tick(context);
    world.energy_economy().finalize_tick(
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    const auto& plant = registry.get<PlantComponent>(plant_entity);
    const double energy_gain = plant.energy - 5.0;
    const double nitrogen_uptake = plant.nitrogen - plant_n_before;
    const double soil_after = world.soil_volume()->at(0, 0, 0).nitrogen;
    EXPECT_GT(energy_gain, 0.0);
    EXPECT_NEAR(nitrogen_uptake, energy_gain * 0.02, 1e-7);
    EXPECT_NEAR(soil_before - soil_after, nitrogen_uptake, 1e-6);
    EXPECT_NEAR(soil_before + plant_n_before,
                soil_after + plant.nitrogen,
                1e-6);
    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_NEAR(world.energy_economy().frame()->closure_error, 0.0, 1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_closure_error,
                0.0,
                1e-6);
}

TEST(EnergyEconomy, V2AccessLimitsHarvestInsteadOfDestroyingAFullBite) {
    PlantSpeciesRegistry plants;
    const PlantSpeciesTraits& hard_plant = plants.get(5).traits;
    EcologicalTraitComponent poor_access{};
    poor_access.reach = 0.1;
    poor_access.bite_force = 0.1;
    poor_access.gut_efficiency = 0.8;
    EcologicalTraitComponent strong_access = poor_access;
    strong_access.reach = 2.0;
    strong_access.bite_force = 2.5;

    const FeedingCompatibility poor = compute_v2_trait_mediated_feeding(
        poor_access, hard_plant, 20.0, 10.0, 1.0);
    const FeedingCompatibility strong = compute_v2_trait_mediated_feeding(
        strong_access, hard_plant, 20.0, 10.0, 1.0);
    EXPECT_LT(poor.access, strong.access);
    EXPECT_LT(poor.base_transfer, strong.base_transfer);
    EXPECT_LE(poor.net_gain, poor.base_transfer);
    EXPECT_LE(strong.net_gain, strong.base_transfer);
}

TEST(EnergyEconomy, V2FeedingExperienceAccumulatesSmallRawBites) {
    FeedingExperienceComponent experience{};

    EXPECT_EQ(experience.record_ingested_energy(
                  0.03, 0.05, 10, ActionSource::Brain),
              0U);
    EXPECT_EQ(experience.successful_feeds, 0U);
    EXPECT_EQ(experience.record_ingested_energy(
                  0.03, 0.05, 11, ActionSource::Brain),
              1U);
    EXPECT_EQ(experience.successful_feeds, 1U);
    EXPECT_EQ(experience.brain_attributed_successful_feeds, 1U);
    EXPECT_EQ(experience.recent_successful_feeds(11, 1), 1U);
    EXPECT_EQ(experience.recent_brain_attributed_successful_feeds(11, 1), 1U);
    EXPECT_NEAR(experience.successful_feed_energy_progress, 0.01, 1e-12);
    EXPECT_NEAR(experience.brain_successful_feed_energy_progress, 0.01, 1e-12);
}

TEST(EnergyEconomy, FeedingExperienceBoundsRecentHistoryForLargeIngestion) {
    FeedingExperienceComponent experience{};

    EXPECT_EQ(experience.record_ingested_energy(
                  1000.0, 1.0, 42, ActionSource::Brain),
              1000U);
    EXPECT_EQ(experience.successful_feeds, 1000U);
    EXPECT_EQ(experience.brain_attributed_successful_feeds, 1000U);
    EXPECT_EQ(experience.recent_successful_feeds(42, 1),
              FeedingExperienceComponent::kRecentSuccessfulFeedCapacity);
    EXPECT_EQ(experience.recent_brain_attributed_successful_feeds(42, 1),
              FeedingExperienceComponent::kRecentSuccessfulFeedCapacity);
}

TEST(EnergyEconomy, PlantCleanupDeclaresNitrogenThatCannotReturnToSaturatedSoil) {
    entt::registry registry;
    const entt::entity plant = registry.create();
    registry.emplace<TransformComponent>(
        plant, TransformComponent{.position = {0.0, 0.0, 0.0}});
    registry.emplace<PlantComponent>(
        plant,
        PlantComponent{.energy = 0.0,
                       .nitrogen = 0.10,
                       .time_since_depleted = 2.0,
                       .cleanup_delay = 1.0,
                       .alive = false});

    SimulationWorld world(registry);
    SoilVolumeConfig soil_config{};
    soil_config.width = 1;
    soil_config.height = 1;
    soil_config.depth = 1;
    soil_config.max_nutrient = 1.0F;
    soil_config.baseline_nutrient = 1.0F;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));
    world.energy_economy().begin_tick(
        0,
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    FrameCommandBuffer commands;
    SimulationContext context(registry, 1.0, 0.0, 0,
                              FramePhase::ResolveWorld, &commands, &world);
    PlantCleanupSystem cleanup;
    cleanup.tick(context);
    commands.apply(registry);
    world.energy_economy().finalize_tick(
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    EXPECT_FALSE(registry.valid(plant));
    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_export, 0.10, 1e-9);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_closure_error,
                0.0,
                1e-9);
}

TEST(EnergyEconomy, ZeroProductionWithDemandStartsAndCompletesMeasuredRecovery) {
    EnergyEconomyState state;
    state.begin_tick(0, EnergyStockSnapshot{.plant_stored = 10.0});
    state.record_consumer_demand(1.0);
    state.finalize_tick(EnergyStockSnapshot{.plant_stored = 8.0});
    ASSERT_TRUE(state.frame()->resource_recovery_active);

    for (std::uint64_t tick = 1; tick <= 60; ++tick) {
        state.begin_tick(tick, EnergyStockSnapshot{.plant_stored = 10.0});
        state.record_primary_production(2.0, 0.0);
        state.record_consumer_demand(1.0);
        state.finalize_tick(EnergyStockSnapshot{.plant_stored = 10.0});
    }
    EXPECT_FALSE(state.frame()->resource_recovery_active);
    EXPECT_DOUBLE_EQ(state.frame()->resource_recovery_ticks, 61.0);
}

TEST(EnergyEconomy, PlantOnlyPatchAtCapacityHasZeroPrimaryProduction) {
    entt::registry registry;
    for (double x : {1.0, 2.0}) {
        const entt::entity plant = registry.create();
        registry.emplace<TransformComponent>(
            plant, TransformComponent{.position = {x, 0.0, 1.0}});
        registry.emplace<PlantComponent>(
            plant,
            PlantComponent{.energy = 5.0,
                           .max_energy = 20.0,
                           .nitrogen = 0.10,
                           .growth_rate = 2.0});
    }

    SimulationWorld world(registry);
    SoilVolumeConfig soil_config{};
    soil_config.width = 4;
    soil_config.height = 1;
    soil_config.depth = 4;
    soil_config.max_nutrient = 10.0F;
    soil_config.baseline_nutrient = 5.0F;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());
    PatchEcologyConfig patch_config{};
    patch_config.enabled = true;
    patch_config.cell_size = 4.0;
    patch_config.carrying_capacity_per_patch = 10.0;
    auto patch_grid = std::make_unique<EcoPatchGrid>(patch_config);
    patch_grid->resize_for_world(4.0, 4.0);
    patch_grid->refresh_plant_aggregates(registry);
    world.set_eco_patch_grid(std::move(patch_grid));
    world.energy_economy().begin_tick(
        0,
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    SimulationContext context(registry, 1.0, 0.0, 0,
                              FramePhase::WorldUpdate, nullptr, &world);
    PlantGrowthSystem growth(
        1.0,
        PlantWaterEcologyConfig{},
        PrimaryProductionConfig{.solar_day_length_s = 0.0,
                                .minimum_light_fraction = 1.0});
    growth.tick(context);
    world.energy_economy().finalize_tick(
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_DOUBLE_EQ(world.energy_economy().frame()->primary_production, 0.0);
    EXPECT_DOUBLE_EQ(world.eco_patch_grid()->sample(0, 0).total_biomass, 10.0);
}

TEST(EnergyEconomy, PlantSeedingTransfersParentEnergyAndNitrogen) {
    entt::registry registry;
    SimulationWorld world(registry);
    EnvironmentConfig environment{};
    environment.terrain.width_cells = 16;
    environment.terrain.height_cells = 16;
    environment.terrain.cell_size = 1.0;
    environment.soil.width_cells = 16;
    environment.soil.height_cells = 16;
    environment.soil.cell_size = 1.0;
    environment.soil.baseline_nutrient = 5.0F;
    initialize_environment(registry, world, environment);
    world.set_biome_map(std::unique_ptr<BiomeMap>{});
    world.set_water_map(std::unique_ptr<WaterMap>{});

    const entt::entity parent = world.create_entity();
    const double x = 8.0;
    const double z = 8.0;
    registry.emplace<TransformComponent>(
        parent,
        TransformComponent{.position = {x, world.terrain()->height(x, z), z}});
    registry.emplace<PlantComponent>(
        parent,
        PlantComponent{.species_id = 0,
                       .energy = 10.0,
                       .max_energy = 20.0,
                       .nitrogen = 0.20,
                       .growth_rate = 1.0,
                       .radius = 0.6,
                       .seed_interval = 1.0,
                       .seed_timer = 2.0});
    registry.emplace<PlantSeedParams>(
        parent,
        PlantSeedParams{.seed_min_energy = 5.0,
                        .seed_cost = 4.0,
                        .seed_radius = 0.0,
                        .establish_probability = 1.0});

    world.energy_economy().begin_tick(
        0,
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));
    FrameCommandBuffer commands;
    SimulationContext context(registry, 1.0, 0.0, 0,
                              FramePhase::ResolveWorld, &commands, &world);
    PlantSeedingSystem seeding(7U);
    seeding.tick(context);
    commands.apply(registry);
    world.energy_economy().finalize_tick(
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    ASSERT_EQ(registry.view<PlantComponent>().size(), 2U);
    EXPECT_NEAR(registry.get<PlantComponent>(parent).energy, 6.0, 1e-12);
    EXPECT_NEAR(registry.get<PlantComponent>(parent).nitrogen, 0.12, 1e-12);
    double child_energy = 0.0;
    double child_nitrogen = 0.0;
    for (const entt::entity plant : registry.view<PlantComponent>()) {
        if (plant == parent) {
            continue;
        }
        child_energy = registry.get<PlantComponent>(plant).energy;
        child_nitrogen = registry.get<PlantComponent>(plant).nitrogen;
    }
    EXPECT_NEAR(child_energy, 2.0, 1e-12);
    EXPECT_NEAR(child_nitrogen, 0.04, 1e-12);
    for (const entt::entity plant : registry.view<PlantComponent>()) {
        if (plant == parent) {
            continue;
        }
        const auto& child = registry.get<PlantComponent>(plant);
        EXPECT_NEAR(child.resprout_reserve_energy, 2.0, 1e-12);
        EXPECT_NEAR(child.max_resprout_reserve_energy, 2.0, 1e-12);
        EXPECT_NEAR(child.resprout_reserve_nitrogen, 0.04, 1e-12);
    }
    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_NEAR(world.energy_economy().frame()->closure_error, 0.0, 1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_closure_error,
                0.0,
                1e-9);
}

TEST(EnergyEconomy, BootstrapPlantReserveSplitsExistingStocksWithoutMinting) {
    entt::registry registry;
    SimulationWorld world(registry);
    EnvironmentConfig environment{};
    environment.terrain.width_cells = 16;
    environment.terrain.height_cells = 16;
    environment.terrain.cell_size = 1.0;
    environment.soil.width_cells = 16;
    environment.soil.height_cells = 16;
    environment.soil.cell_size = 1.0;
    environment.plants.initial_count = 1;
    environment.plants.seed = 77U;
    initialize_environment(registry, world, environment);
    seed_initial_plants(registry, world, environment);

    const auto plants = registry.view<PlantComponent>();
    ASSERT_EQ(plants.size(), 1U);
    const auto& plant = plants.get<PlantComponent>(*plants.begin());
    EXPECT_GT(plant.energy, 0.0);
    EXPECT_NEAR(plant.energy, plant.resprout_reserve_energy, 1e-12);
    EXPECT_NEAR(plant.max_resprout_reserve_energy,
                plant.resprout_reserve_energy,
                1e-12);
    EXPECT_NEAR(plant.nitrogen, plant.resprout_reserve_nitrogen, 1e-12);
    EXPECT_NEAR(plant.nitrogen + plant.resprout_reserve_nitrogen,
                (plant.energy + plant.resprout_reserve_energy) *
                    kDefaultPlantNitrogenPerEnergy,
                1e-12);
}

TEST(EnergyEconomy, FullResproutReserveTransfersInternallyWithoutPrimaryProduction) {
    entt::registry registry;
    SimulationWorld world(registry);
    SoilVolumeConfig soil_config{};
    soil_config.width = 1;
    soil_config.height = 1;
    soil_config.depth = 1;
    soil_config.max_nutrient = 10.0F;
    soil_config.baseline_nutrient = 5.0F;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));

    const entt::entity plant_entity = registry.create();
    registry.emplace<TransformComponent>(
        plant_entity, TransformComponent{.position = {0.0, 0.0, 0.0}});
    registry.emplace<PlantComponent>(
        plant_entity,
        PlantComponent{.energy = 0.0,
                       .max_energy = 10.0,
                       .nitrogen = 0.0,
                       .resprout_reserve_energy = 4.0,
                       .max_resprout_reserve_energy = 4.0,
                       .resprout_reserve_nitrogen = 0.08,
                       .growth_rate = 0.0});

    world.energy_economy().begin_tick(
        0,
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));
    SimulationContext context(registry, 1.0, 0.0, 0,
                              FramePhase::WorldUpdate, nullptr, &world);
    PlantGrowthSystem growth(
        0.0,
        PlantWaterEcologyConfig{},
        PrimaryProductionConfig{.solar_day_length_s = 0.0,
                                .minimum_light_fraction = 1.0});
    growth.tick(context);
    world.energy_economy().finalize_tick(
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    const auto& plant = registry.get<PlantComponent>(plant_entity);
    EXPECT_TRUE(plant.alive);
    EXPECT_NEAR(plant.energy, 4.0, 1e-12);
    EXPECT_NEAR(plant.nitrogen, 0.08, 1e-12);
    EXPECT_DOUBLE_EQ(plant.resprout_reserve_energy, 0.0);
    EXPECT_DOUBLE_EQ(plant.resprout_reserve_nitrogen, 0.0);
    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_DOUBLE_EQ(world.energy_economy().frame()->primary_production, 0.0);
    EXPECT_NEAR(world.energy_economy().frame()->closure_error, 0.0, 1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_closure_error,
                0.0,
                1e-12);
}

TEST(EnergyEconomy, GrazedToZeroShootWithPartialReserveSurvivesAndRegrows) {
    entt::registry registry;
    SimulationWorld world(registry);
    SoilVolumeConfig soil_config{};
    soil_config.width = 1;
    soil_config.height = 1;
    soil_config.depth = 1;
    soil_config.max_nutrient = 10.0F;
    soil_config.baseline_nutrient = 5.0F;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));

    const entt::entity plant_entity = registry.create();
    registry.emplace<TransformComponent>(
        plant_entity, TransformComponent{.position = {0.0, 0.0, 0.0}});
    registry.emplace<PlantComponent>(
        plant_entity,
        PlantComponent{.energy = 0.0,
                       .max_energy = 10.0,
                       .nitrogen = 0.0,
                       .resprout_reserve_energy = 1.0,
                       .max_resprout_reserve_energy = 4.0,
                       .resprout_reserve_nitrogen = 0.02,
                       .growth_rate = 1.0});

    world.energy_economy().begin_tick(
        0,
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));
    SimulationContext context(registry, 1.0, 0.0, 0,
                              FramePhase::WorldUpdate, nullptr, &world);
    PlantGrowthSystem growth(
        1.0,
        PlantWaterEcologyConfig{},
        PrimaryProductionConfig{.solar_day_length_s = 0.0,
                                .minimum_light_fraction = 1.0});
    growth.tick(context);
    world.energy_economy().finalize_tick(
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    // The crown below bite height survives grazing and keeps fixing energy;
    // the partial reserve is neither spent nor lost.
    const auto& plant = registry.get<PlantComponent>(plant_entity);
    EXPECT_TRUE(plant.alive);
    EXPECT_EQ(plant.death_cause, 0);
    EXPECT_GT(plant.energy, 0.0);
    EXPECT_NEAR(plant.resprout_reserve_energy, 1.0, 1e-12);
    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_NEAR(world.energy_economy().frame()->primary_production, plant.energy, 1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->closure_error, 0.0, 1e-12);
    // Soil nitrogen is float-backed.
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_closure_error, 0.0, 1e-6);
}

TEST(EnergyEconomy, CleanupOfDeadPlantSettlesShootAndReserveStocks) {
    entt::registry registry;
    SimulationWorld world(registry);
    SoilVolumeConfig soil_config{};
    soil_config.width = 1;
    soil_config.height = 1;
    soil_config.depth = 1;
    soil_config.max_nutrient = 1.0F;
    soil_config.baseline_nutrient = 1.0F;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));

    const entt::entity plant_entity = registry.create();
    registry.emplace<TransformComponent>(
        plant_entity, TransformComponent{.position = {0.0, 0.0, 0.0}});
    registry.emplace<PlantComponent>(
        plant_entity,
        PlantComponent{.energy = 0.0,
                       .max_energy = 10.0,
                       .nitrogen = 0.0,
                       .resprout_reserve_energy = 1.0,
                       .max_resprout_reserve_energy = 4.0,
                       .resprout_reserve_nitrogen = 0.02,
                       .growth_rate = 5.0,
                       .cleanup_delay = 0.0,
                       .alive = false,
                       .death_cause = 2});

    world.energy_economy().begin_tick(
        0,
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));
    FrameCommandBuffer commands;
    SimulationContext cleanup_context(registry, 1.0, 0.0, 0,
                                      FramePhase::ResolveWorld, &commands, &world);
    PlantCleanupSystem cleanup;
    cleanup.tick(cleanup_context);
    commands.apply(registry);
    world.energy_economy().finalize_tick(
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    EXPECT_FALSE(registry.valid(plant_entity));
    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_NEAR(world.energy_economy().frame()->tracked_storage_effects[
                    static_cast<std::size_t>(EnergyFlowKind::PlantCleanupExport)],
                -1.0,
                1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_export, 0.02, 1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->closure_error, 0.0, 1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_closure_error,
                0.0,
                1e-12);
}

TEST(EnergyEconomy, ReserveRefillUsesOnlyRealPrimaryProductionAfterShootPriority) {
    entt::registry registry;
    SimulationWorld world(registry);
    SoilVolumeConfig soil_config{};
    soil_config.width = 1;
    soil_config.height = 1;
    soil_config.depth = 1;
    soil_config.max_nutrient = 10.0F;
    soil_config.baseline_nutrient = 5.0F;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());

    const entt::entity plant_entity = registry.create();
    registry.emplace<TransformComponent>(
        plant_entity, TransformComponent{.position = {0.0, 0.0, 0.0}});
    registry.emplace<PlantComponent>(
        plant_entity,
        PlantComponent{.species_id = 0,
                       .energy = 3.0,
                       .max_energy = 4.0,
                       .nitrogen = 0.06,
                       .resprout_reserve_energy = 0.0,
                       .max_resprout_reserve_energy = 2.0,
                       .resprout_reserve_nitrogen = 0.0,
                       .growth_rate = 1.0});

    const double soil_before = world.soil_volume()->at(0, 0, 0).nitrogen;
    world.energy_economy().begin_tick(
        0,
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));
    SimulationContext context(registry, 1.0, 0.0, 0,
                              FramePhase::WorldUpdate, nullptr, &world);
    PlantGrowthSystem growth(
        1.0,
        PlantWaterEcologyConfig{},
        PrimaryProductionConfig{.solar_day_length_s = 0.0,
                                .minimum_light_fraction = 1.0,
                                .nitrogen_per_energy = 0.02,
                                .nitrogen_half_saturation = 0.5});
    growth.tick(context);
    world.energy_economy().finalize_tick(
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    const auto& plant = registry.get<PlantComponent>(plant_entity);
    EXPECT_NEAR(plant.energy, 4.0, 1e-12);
    EXPECT_GT(plant.resprout_reserve_energy, 0.0);
    const double total_energy_gain =
        (plant.energy - 3.0) + plant.resprout_reserve_energy;
    const double total_nitrogen_gain =
        (plant.nitrogen - 0.06) + plant.resprout_reserve_nitrogen;
    EXPECT_NEAR(total_nitrogen_gain, total_energy_gain * 0.02, 1e-9);
    EXPECT_NEAR(soil_before - world.soil_volume()->at(0, 0, 0).nitrogen,
                total_nitrogen_gain,
                1e-6);
    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_NEAR(world.energy_economy().frame()->primary_production,
                total_energy_gain,
                1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->closure_error, 0.0, 1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_closure_error,
                0.0,
                1e-6);
}

}  // namespace evolution::sim

namespace evolution::sim {

TEST(EnergyEconomy, DiseaseDissipationClosesEnergyWithoutChangingNitrogen) {
    EnergyEconomyState state;
    const NitrogenStockSnapshot nitrogen{.soil_mineral = 3.0, .creature_gut = 0.5};
    state.begin_tick(1, EnergyStockSnapshot{.creature_metabolic = 10.0}, nitrogen);
    state.record_storage_effect(EnergyFlowKind::DiseaseDissipation, -2.5);
    state.finalize_tick(EnergyStockSnapshot{.creature_metabolic = 7.5}, nitrogen);
    ASSERT_NE(state.frame(), nullptr);
    EXPECT_DOUBLE_EQ(state.frame()->closure_error, 0.0);
    EXPECT_DOUBLE_EQ(state.frame()->nitrogen_closure_error, 0.0);
    EXPECT_DOUBLE_EQ(state.frame()->metabolic_movement_expenditure, 2.5);
    EXPECT_DOUBLE_EQ(state.frame()->tracked_storage_effects[
                         static_cast<std::size_t>(EnergyFlowKind::DiseaseDissipation)], -2.5);
}

}  // namespace evolution::sim

namespace evolution::sim {
}  // namespace evolution::sim
