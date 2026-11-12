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
#include "evolution/sim/digestion_system.h"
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

TEST(EnergyEconomy, DigestionReturnsHarvestedNitrogenWithoutRecyclingEnergy) {
    entt::registry registry;
    const entt::entity creature = registry.create();
    registry.emplace<TransformComponent>(
        creature, TransformComponent{.position = {0.0, 0.0, 0.0}});
    registry.emplace<MetabolismComponent>(
        creature, MetabolismComponent{.energy = 1.0, .max_energy = 10.0});
    registry.emplace<EcologicalTraitComponent>(creature);
    DigestionComponent digestion{};
    digestion.substrate_by_plant_species[0] = 2.0;
    digestion.nitrogen_by_plant_species[0] = 0.04;
    digestion.digestion_rate = 1.0;
    registry.emplace<DigestionComponent>(creature, digestion);

    SimulationWorld world(registry);
    SoilVolumeConfig soil_config{};
    soil_config.width = 1;
    soil_config.height = 1;
    soil_config.depth = 1;
    soil_config.max_nutrient = 10.0F;
    soil_config.baseline_nutrient = 0.0F;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());

    SimulationContext context(registry,
                              1.0,
                              0.0,
                              0,
                              FramePhase::ResolveEcology,
                              nullptr,
                              &world);
    DigestionSystem system;
    system.tick(context);

    const auto& after = registry.get<DigestionComponent>(creature);
    EXPECT_DOUBLE_EQ(after.substrate_by_plant_species[0], 1.0);
    EXPECT_NEAR(after.nitrogen_by_plant_species[0], 0.02, 1e-9);
    EXPECT_NEAR(world.soil_volume()->at(0, 0, 0).nitrogen, 0.02, 1e-7);
    EXPECT_LT(registry.get<MetabolismComponent>(creature).energy, 2.0);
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

TEST(EnergyEconomy, DigestionIsPowerLimitedAndConservesStoredEnergy) {
    entt::registry registry;
    const entt::entity creature = registry.create();
    registry.emplace<MetabolismComponent>(
        creature, MetabolismComponent{.energy = 5.0, .max_energy = 10.0});
    EcologicalTraitComponent ecology{};
    ecology.gut_efficiency = 1.1;
    ecology.resource_specialization = -0.2;
    registry.emplace<EcologicalTraitComponent>(creature, ecology);
    registry.emplace<EcologicalFitnessLedgerComponent>(creature);
    DigestionComponent digestion{};
    digestion.substrate_by_plant_species[0] = 2.0;
    digestion.substrate_by_plant_species[1] = 2.0;
    digestion.capacity = 8.0;
    digestion.digestion_rate = 1.0;
    registry.emplace<DigestionComponent>(creature, digestion);

    SimulationWorld world(registry);
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());
    const double efficiency = compute_v2_assimilation_efficiency(
        ecology, world.plant_species_registry()->get(0).traits);
    world.energy_economy().begin_tick(0, capture_legacy_energy_stocks(registry));
    SimulationContext context(registry, 1.0, 0.0, 0,
                              FramePhase::ResolveEcology, nullptr, &world);
    DigestionSystem system;
    system.tick(context);
    world.energy_economy().finalize_tick(capture_legacy_energy_stocks(registry));

    const auto& after_metabolism = registry.get<MetabolismComponent>(creature);
    const auto& after_digestion = registry.get<DigestionComponent>(creature);
    EXPECT_NEAR(after_metabolism.energy, 5.0 + efficiency, 1e-12);
    EXPECT_DOUBLE_EQ(after_digestion.substrate_by_plant_species[0], 1.0);
    EXPECT_DOUBLE_EQ(after_digestion.substrate_by_plant_species[1], 2.0);
    EXPECT_NEAR(
        registry.get<EcologicalFitnessLedgerComponent>(creature)
            .net_resource_energy[resource_bucket_for_species(
                world.plant_species_registry()->get(0))],
        efficiency,
        1e-12);
    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_NEAR(
        world.energy_economy()
            .frame()
            ->tracked_storage_effects[static_cast<std::size_t>(
                EnergyFlowKind::DigestionDissipation)],
        efficiency - 1.0,
        1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->closure_error, 0.0, 1e-12);
}

TEST(EnergyEconomy, DigestionStopsAtReserveCapacityWithoutDiscardingSubstrate) {
    entt::registry registry;
    const entt::entity creature = registry.create();
    registry.emplace<MetabolismComponent>(
        creature, MetabolismComponent{.energy = 9.75, .max_energy = 10.0});
    EcologicalTraitComponent ecology{};
    ecology.gut_efficiency = 0.8;
    ecology.resource_specialization = 0.4;
    registry.emplace<EcologicalTraitComponent>(creature, ecology);
    DigestionComponent digestion{};
    digestion.substrate_by_plant_species[7] = 2.0;
    digestion.capacity = 8.0;
    digestion.digestion_rate = 10.0;
    registry.emplace<DigestionComponent>(creature, digestion);

    SimulationWorld world(registry);
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());
    const double efficiency = compute_v2_assimilation_efficiency(
        ecology, world.plant_species_registry()->get(7).traits);
    const double expected_raw_consumed = 0.25 / efficiency;
    world.energy_economy().begin_tick(0, capture_legacy_energy_stocks(registry));
    SimulationContext context(registry, 1.0, 0.0, 0,
                              FramePhase::ResolveEcology, nullptr, &world);
    DigestionSystem system;
    system.tick(context);
    world.energy_economy().finalize_tick(capture_legacy_energy_stocks(registry));

    EXPECT_NEAR(registry.get<MetabolismComponent>(creature).energy, 10.0, 1e-12);
    EXPECT_NEAR(
        registry.get<DigestionComponent>(creature)
            .substrate_by_plant_species[7],
        2.0 - expected_raw_consumed,
        1e-12);
    EXPECT_GT(registry.get<DigestionComponent>(creature).total_substrate(), 0.0);
    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_NEAR(world.energy_economy().frame()->closure_error, 0.0, 1e-12);
}

TEST(EnergyEconomy, SaturatedSoilExportsReleasedNitrogenWithoutStrandingGutMatter) {
    entt::registry registry;
    const entt::entity creature = registry.create();
    registry.emplace<TransformComponent>(
        creature, TransformComponent{.position = {0.0, 0.0, 0.0}});
    registry.emplace<MetabolismComponent>(
        creature, MetabolismComponent{.energy = 1.0, .max_energy = 10.0});
    registry.emplace<EcologicalTraitComponent>(creature);
    DigestionComponent digestion{};
    digestion.substrate_by_plant_species[0] = 2.0;
    digestion.nitrogen_by_plant_species[0] = 0.04;
    digestion.digestion_rate = 1.0;
    registry.emplace<DigestionComponent>(creature, digestion);

    SimulationWorld world(registry);
    SoilVolumeConfig soil_config{};
    soil_config.width = 1;
    soil_config.height = 1;
    soil_config.depth = 1;
    soil_config.max_nutrient = 1.0F;
    soil_config.baseline_nutrient = 1.0F;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());
    world.energy_economy().begin_tick(
        0,
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    SimulationContext context(registry, 1.0, 0.0, 0,
                              FramePhase::ResolveEcology, nullptr, &world);
    DigestionSystem system;
    system.tick(context);
    world.energy_economy().finalize_tick(
        capture_legacy_energy_stocks(registry),
        capture_nitrogen_stocks(registry, world.soil_volume()));

    EXPECT_NEAR(registry.get<DigestionComponent>(creature)
                    .nitrogen_by_plant_species[0],
                0.02,
                1e-9);
    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_export, 0.02, 1e-9);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_closure_error,
                0.0,
                1e-9);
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

TEST(EnergyEconomy, TemporaryHeavyGrazingPulseUsesRealFlowsAndRecoversDeterministically) {
    struct PulseResult {
        std::vector<double> plant_trajectory{};
        double initial_plant_energy{0.0};
        double minimum_plant_energy{0.0};
        double final_plant_energy{0.0};
        double harvested_energy{0.0};
        double post_pulse_harvested_energy{0.0};
        double harvested_nitrogen{0.0};
        double max_energy_closure_error{0.0};
        double max_nitrogen_closure_error{0.0};
        double recovery_ticks{-1.0};
        bool overload_observed{false};
        bool recovery_active{false};
    };

    const auto run_pulse = [] {
        constexpr std::uint64_t kPulseTicks = 6;
        constexpr std::uint64_t kTotalTicks = 90;
        constexpr double kDt = 1.0;

        entt::registry registry;
        SimulationWorld world(registry);
        SoilVolumeConfig soil_config{};
        soil_config.width = 1;
        soil_config.height = 1;
        soil_config.depth = 1;
        soil_config.voxel_size = 4.0F;
        soil_config.max_nutrient = 20.0F;
        soil_config.baseline_nutrient = 10.0F;
        world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));
        world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());
        world.initialize_spatial_indexes(4.0, 1, 1, 4.0);

        const entt::entity plant_entity = world.create_entity();
        registry.emplace<TransformComponent>(
            plant_entity, TransformComponent{.position = {1.0, 0.0, 1.0}});
        registry.emplace<PlantComponent>(
            plant_entity,
            PlantComponent{.species_id = 0,
                           .energy = 20.0,
                           .max_energy = 20.0,
                           .nitrogen = 0.40,
                           .growth_rate = 1.5,
                           .radius = 0.6,
                           .alive = true});

        const entt::entity consumer = world.create_entity();
        registry.emplace<TransformComponent>(
            consumer, TransformComponent{.position = {1.0, 0.0, 1.0}});
        registry.emplace<MetabolismComponent>(
            consumer, MetabolismComponent{.energy = 0.0, .max_energy = 100.0});
        registry.emplace<FeedingIntent>(
            consumer,
            FeedingIntent{.request_eat = true, .reach = 2.0, .rate = 4.0});
        registry.emplace<DietComponent>(consumer, DietComponent{DietType::Herbivore});
        registry.emplace<EcologicalTraitComponent>(consumer);
        DigestionComponent digestion{};
        digestion.capacity = 16.0;
        digestion.digestion_rate = 8.0;
        registry.emplace<DigestionComponent>(consumer, digestion);

        PlantGrowthSystem growth(
            1.0,
            PlantWaterEcologyConfig{},
            PrimaryProductionConfig{.solar_day_length_s = 0.0,
                                    .minimum_light_fraction = 1.0,
                                    .nitrogen_per_energy = 0.02,
                                    .nitrogen_half_saturation = 0.5});
        FeedingSystem feeding(FeedingSystem::Tuning{.enable_debug = false});
        DigestionSystem digestion_system;

        PulseResult result{};
        result.initial_plant_energy =
            registry.get<PlantComponent>(plant_entity).energy;
        result.minimum_plant_energy = result.initial_plant_energy;
        result.plant_trajectory.reserve(kTotalTicks);

        for (std::uint64_t tick = 0; tick < kTotalTicks; ++tick) {
            registry.get<FeedingIntent>(consumer).request_eat = tick < kPulseTicks;
            world.energy_economy().begin_tick(
                tick,
                capture_legacy_energy_stocks(registry),
                capture_nitrogen_stocks(registry, world.soil_volume()));

            SimulationContext growth_context(
                registry,
                kDt,
                static_cast<double>(tick) * kDt,
                tick,
                FramePhase::WorldUpdate,
                nullptr,
                &world);
            growth.tick(growth_context);
            world.plant_spatial_index()->rebuild(registry);

            const double plant_energy_before_feed =
                registry.get<PlantComponent>(plant_entity).energy;
            const double plant_nitrogen_before_feed =
                registry.get<PlantComponent>(plant_entity).nitrogen;
            const double gut_energy_before_feed =
                registry.get<DigestionComponent>(consumer).total_substrate();
            const double gut_nitrogen_before_feed =
                registry.get<DigestionComponent>(consumer).total_nitrogen();

            SimulationContext feeding_context(
                registry,
                kDt,
                static_cast<double>(tick) * kDt,
                tick,
                FramePhase::ResolveEcology,
                nullptr,
                &world);
            feeding.tick(feeding_context);

            const double plant_energy_after_feed =
                registry.get<PlantComponent>(plant_entity).energy;
            const double plant_nitrogen_after_feed =
                registry.get<PlantComponent>(plant_entity).nitrogen;
            const double gut_energy_after_feed =
                registry.get<DigestionComponent>(consumer).total_substrate();
            const double gut_nitrogen_after_feed =
                registry.get<DigestionComponent>(consumer).total_nitrogen();
            const double energy_debit =
                plant_energy_before_feed - plant_energy_after_feed;
            const double nitrogen_debit =
                plant_nitrogen_before_feed - plant_nitrogen_after_feed;
            EXPECT_NEAR(energy_debit,
                        gut_energy_after_feed - gut_energy_before_feed,
                        1e-12);
            EXPECT_NEAR(nitrogen_debit,
                        gut_nitrogen_after_feed - gut_nitrogen_before_feed,
                        1e-12);
            result.harvested_energy += energy_debit;
            if (tick >= kPulseTicks) {
                result.post_pulse_harvested_energy += energy_debit;
            }
            result.harvested_nitrogen += nitrogen_debit;

            SimulationContext digestion_context(
                registry,
                kDt,
                static_cast<double>(tick) * kDt,
                tick,
                FramePhase::ResolveEcology,
                nullptr,
                &world);
            digestion_system.tick(digestion_context);
            world.energy_economy().finalize_tick(
                capture_legacy_energy_stocks(registry),
                capture_nitrogen_stocks(registry, world.soil_volume()));

            const EnergyAccountingFrame* frame = world.energy_economy().frame();
            EXPECT_NE(frame, nullptr);
            if (frame == nullptr) {
                continue;
            }
            result.max_energy_closure_error = std::max(
                result.max_energy_closure_error, std::abs(frame->closure_error));
            result.max_nitrogen_closure_error = std::max(
                result.max_nitrogen_closure_error,
                std::abs(frame->nitrogen_closure_error));
            result.overload_observed =
                result.overload_observed || frame->resource_recovery_active;
            result.recovery_ticks = frame->resource_recovery_ticks;
            result.recovery_active = frame->resource_recovery_active;

            const double plant_energy =
                registry.get<PlantComponent>(plant_entity).energy;
            result.minimum_plant_energy =
                std::min(result.minimum_plant_energy, plant_energy);
            result.plant_trajectory.push_back(plant_energy);
        }

        result.final_plant_energy =
            registry.get<PlantComponent>(plant_entity).energy;
        return result;
    };

    const PulseResult first = run_pulse();
    const PulseResult replay = run_pulse();

    EXPECT_EQ(first.plant_trajectory, replay.plant_trajectory);
    EXPECT_DOUBLE_EQ(first.harvested_energy, replay.harvested_energy);
    EXPECT_DOUBLE_EQ(first.harvested_nitrogen, replay.harvested_nitrogen);
    EXPECT_DOUBLE_EQ(first.recovery_ticks, replay.recovery_ticks);
    EXPECT_GT(first.harvested_energy, 0.0);
    EXPECT_DOUBLE_EQ(first.post_pulse_harvested_energy, 0.0);
    EXPECT_GT(first.harvested_nitrogen, 0.0);
    EXPECT_LE(first.minimum_plant_energy, 0.75 * first.initial_plant_energy);
    EXPECT_TRUE(first.overload_observed);
    EXPECT_FALSE(first.recovery_active);
    EXPECT_GE(first.recovery_ticks, 60.0);
    EXPECT_LE(first.recovery_ticks, 90.0);
    EXPECT_GE(first.final_plant_energy, 0.90 * first.initial_plant_energy);
    EXPECT_LE(first.max_energy_closure_error, 1e-10);
    EXPECT_LE(first.max_nitrogen_closure_error, 1e-5);
}

TEST(EnergyEconomy, ReachableFoodSupportsCanonicalAdultConsumerBudgetWithoutBreakingClosure) {
    constexpr double kDt = 1.0 / 60.0;
    constexpr std::uint64_t kTicks = 300;

    entt::registry registry;
    SimulationWorld world(registry);
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->basal_rate_scale = 0.75;
    tuning->starting_energy_fraction = 0.20;
    world.set_evolution_tuning(std::move(tuning));
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());
    SoilVolumeConfig soil_config{};
    soil_config.width = 1;
    soil_config.height = 1;
    soil_config.depth = 1;
    soil_config.voxel_size = 4.0F;
    soil_config.max_nutrient = 20.0F;
    soil_config.baseline_nutrient = 0.0F;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));
    world.initialize_spatial_indexes(4.0, 1, 1, 4.0);

    evolution::genetics::GenomeStorage storage;
    const auto genome_id = storage.create_random(0xB0D637ULL);
    const entt::entity consumer = world.create_entity();
    const auto build = evolution::genetics::PhenotypeBuilder::build(
        genome_id, registry, consumer, storage, &world);
    ASSERT_TRUE(build.ok) << build.msg;

    auto& lifecycle = registry.get<LifecycleComponent>(consumer);
    const auto* genome = storage.get(genome_id);
    ASSERT_NE(genome, nullptr);
    ASSERT_NE(genome->life_stages(), nullptr);
    ASSERT_GT(genome->life_stages()->size(), 0U);
    const auto* adult = genome->life_stages()->Get(
        genome->life_stages()->size() - 1U);
    ASSERT_NE(adult, nullptr);
    lifecycle.age = static_cast<double>(adult->age()) + 1.0;
    registry.get<MetabolismComponent>(consumer).age = lifecycle.age;
    LifecycleUpdateSystem lifecycle_system(storage);
    SimulationContext lifecycle_context(registry,
                                        0.0,
                                        0.0,
                                        0,
                                        FramePhase::Decide,
                                        nullptr,
                                        &world);
    lifecycle_system.tick(lifecycle_context);
    ASSERT_TRUE(lifecycle.reproduction_allowed);

    registry.emplace_or_replace<DietComponent>(
        consumer, DietComponent{.type = DietType::Herbivore});
    registry.emplace_or_replace<HerbivoreTag>(consumer);
    registry.remove<CarnivoreTag>(consumer);
    registry.remove<CombatComponent>(consumer);
    registry.remove<PursuitComponent>(consumer);
    auto& consumer_transform = registry.get<TransformComponent>(consumer);
    consumer_transform.position = Vec3{1.0, 0.0, 1.0};
    auto& metabolism = registry.get<MetabolismComponent>(consumer);
    metabolism.energy = metabolism.max_energy * 0.20;
    const double initial_reserve = metabolism.energy;
    ASSERT_GT(metabolism.basal_rate, 0.0);

    const entt::entity plant = world.create_entity();
    registry.emplace<TransformComponent>(
        plant, TransformComponent{.position = Vec3{1.0, 0.0, 1.0}});
    registry.emplace<PlantComponent>(
        plant,
        PlantComponent{.species_id = 0,
                       .energy = 100.0,
                       .max_energy = 100.0,
                       .nitrogen = 2.0,
                       .growth_rate = 0.0,
                       .radius = 0.8,
                       .alive = true});
    world.plant_spatial_index()->rebuild(registry);

    RuntimeAiState ai;
    MotorSystem motor(90.0, 0.0);
    FeedingSystem feeding(FeedingSystem::Tuning{.enable_debug = false});
    DigestionSystem digestion;
    MetabolismSystem metabolism_system(false);
    double assimilated = 0.0;
    double basal_dissipation = 0.0;
    double locomotion_dissipation = 0.0;
    double max_energy_closure_error = 0.0;
    double max_nitrogen_closure_error = 0.0;
    double external_input = 0.0;

    for (std::uint64_t tick = 0; tick < kTicks; ++tick) {
        auto& decision = ai.decisions.get_or_create(consumer);
        decision.valid = true;
        decision.fresh_this_tick = true;
        decision.age_s = 0.0;
        decision.meta.valid = true;
        decision.meta.fresh_this_tick = true;
        decision.meta.age_s = 0.0;
        decision.eat = true;
        decision.eat_source = ActionSource::Brain;
        decision.throttle = 0.40;
        decision.desired_speed = 0.40;

        world.energy_economy().begin_tick(
            tick,
            capture_legacy_energy_stocks(registry),
            capture_nitrogen_stocks(registry, world.soil_volume()));
        SimulationContext context(registry,
                                  kDt,
                                  static_cast<double>(tick) * kDt,
                                  tick,
                                  FramePhase::ResolveEcology,
                                  nullptr,
                                  &world,
                                  &ai);
        motor.tick(context);
        registry.get<KinematicsComponent>(consumer).accumulated_force = {};
        feeding.tick(context);
        digestion.tick(context);
        metabolism_system.tick(context);
        world.energy_economy().finalize_tick(
            capture_legacy_energy_stocks(registry),
            capture_nitrogen_stocks(registry, world.soil_volume()));

        const EnergyAccountingFrame* frame = world.energy_economy().frame();
        ASSERT_NE(frame, nullptr);
        assimilated += frame->assimilated_energy;
        basal_dissipation -= frame->tracked_storage_effects[
            static_cast<std::size_t>(EnergyFlowKind::MetabolicDissipation)];
        locomotion_dissipation -= frame->tracked_storage_effects[
            static_cast<std::size_t>(EnergyFlowKind::LocomotionDissipation)];
        external_input += frame->tracked_storage_effects[
            static_cast<std::size_t>(EnergyFlowKind::ExternalInput)];
        max_energy_closure_error =
            std::max(max_energy_closure_error, std::abs(frame->closure_error));
        max_nitrogen_closure_error = std::max(
            max_nitrogen_closure_error,
            std::abs(frame->nitrogen_closure_error));
    }

    EXPECT_GT(assimilated, 0.0);
    EXPECT_GT(basal_dissipation, 0.0);
    EXPECT_GT(locomotion_dissipation, 0.0);
    EXPECT_GT(assimilated, basal_dissipation + locomotion_dissipation);
    EXPECT_GT(metabolism.energy, initial_reserve);
    EXPECT_DOUBLE_EQ(external_input, 0.0);
    EXPECT_LE(max_energy_closure_error, 1e-9);
    EXPECT_LE(max_nitrogen_closure_error, 1e-5);
    EXPECT_LT(registry.get<PlantComponent>(plant).energy, 100.0);
}

TEST(EnergyEconomy, ExpressedHerbivoreDemandIncludesFailedLocalFoodAccess) {
    constexpr double kDt = 1.0 / 60.0;

    entt::registry registry;
    SimulationWorld world(registry);
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());
    world.initialize_spatial_indexes(4.0, 4, 4, 4.0);

    PatchEcologyConfig patch_config{};
    patch_config.enabled = true;
    patch_config.cell_size = 8.0;
    auto patch_grid = std::make_unique<EcoPatchGrid>(patch_config);
    patch_grid->resize_for_world(16.0, 16.0);
    world.set_eco_patch_grid(std::move(patch_grid));

    const entt::entity consumer = world.create_entity();
    registry.emplace<TransformComponent>(
        consumer, TransformComponent{.position = {0.5, 0.0, 0.5}});
    registry.emplace<MetabolismComponent>(
        consumer, MetabolismComponent{.energy = 1.0, .max_energy = 10.0});
    registry.emplace<FeedingIntent>(
        consumer,
        FeedingIntent{.request_eat = true, .reach = 1.0, .rate = 6.0});
    registry.emplace<DietComponent>(
        consumer, DietComponent{.type = DietType::Herbivore});
    registry.emplace<DigestionComponent>(
        consumer, DigestionComponent{.capacity = 10.0});
    registry.emplace<BrainComponent>(consumer);

    const entt::entity plant = world.create_entity();
    registry.emplace<TransformComponent>(
        plant, TransformComponent{.position = {6.0, 0.0, 0.5}});
    registry.emplace<PlantComponent>(
        plant,
        PlantComponent{.species_id = 0,
                       .energy = 10.0,
                       .max_energy = 10.0,
                       .nitrogen = 0.2,
                       .growth_rate = 0.0,
                       .radius = 0.5});
    world.plant_spatial_index()->rebuild(registry);

    RuntimeAiState ai;
    auto& decision = ai.decisions.get_or_create(consumer);
    decision.valid = true;
    decision.fresh_this_tick = true;
    decision.meta.valid = true;
    decision.meta.fresh_this_tick = true;
    decision.eat = true;
    decision.eat_source = ActionSource::Brain;

    EnergyAccountingSystem begin(EnergyAccountingSystem::Pass::BeginTick);
    EnergyAccountingSystem finalize(EnergyAccountingSystem::Pass::FinalizeTick);
    FeedingSystem feeding(FeedingSystem::Tuning{.enable_debug = false});
    SimulationContext context(registry,
                              kDt,
                              0.0,
                              0,
                              FramePhase::ResolveEcology,
                              nullptr,
                              &world,
                              &ai);
    begin.tick(context);
    feeding.tick(context);
    finalize.tick(context);

    const EnergyAccountingFrame* frame = world.energy_economy().frame();
    ASSERT_NE(frame, nullptr);
    ASSERT_TRUE(frame->finalized);
    EXPECT_DOUBLE_EQ(frame->consumer_demand, 0.1);
    EXPECT_DOUBLE_EQ(frame->assimilated_energy, 0.0);
    EXPECT_DOUBLE_EQ(frame->edible_biomass_local_demand_ratio, 100.0);
    EXPECT_DOUBLE_EQ(registry.get<PlantComponent>(plant).energy, 10.0);
    EXPECT_DOUBLE_EQ(
        registry.get<DigestionComponent>(consumer).total_substrate(), 0.0);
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

TEST(EnergyEconomy, LeaflessPlantReserveCannotBeHarvested) {
    constexpr double kDt = 1.0 / 60.0;
    entt::registry registry;
    SimulationWorld world(registry);
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());
    world.initialize_spatial_indexes(4.0, 1, 1, 4.0);

    const entt::entity consumer = world.create_entity();
    registry.emplace<TransformComponent>(
        consumer, TransformComponent{.position = {1.0, 0.0, 1.0}});
    registry.emplace<MetabolismComponent>(
        consumer, MetabolismComponent{.energy = 1.0, .max_energy = 10.0});
    registry.emplace<FeedingIntent>(
        consumer, FeedingIntent{.request_eat = true, .reach = 1.0, .rate = 6.0});
    registry.emplace<DietComponent>(consumer, DietComponent{DietType::Herbivore});
    registry.emplace<DigestionComponent>(consumer, DigestionComponent{.capacity = 10.0});
    registry.emplace<BrainComponent>(consumer);

    const entt::entity plant_entity = world.create_entity();
    registry.emplace<TransformComponent>(
        plant_entity, TransformComponent{.position = {1.0, 0.0, 1.0}});
    registry.emplace<PlantComponent>(
        plant_entity,
        PlantComponent{.species_id = 0,
                       .energy = 0.0,
                       .max_energy = 10.0,
                       .resprout_reserve_energy = 4.0,
                       .max_resprout_reserve_energy = 4.0,
                       .resprout_reserve_nitrogen = 0.08,
                       .radius = 0.5,
                       .alive = true});
    world.plant_spatial_index()->rebuild(registry);

    RuntimeAiState ai;
    auto& decision = ai.decisions.get_or_create(consumer);
    decision.valid = true;
    decision.fresh_this_tick = true;
    decision.meta.valid = true;
    decision.meta.fresh_this_tick = true;
    decision.eat = true;
    decision.eat_source = ActionSource::Brain;

    world.energy_economy().begin_tick(0, capture_legacy_energy_stocks(registry));
    SimulationContext context(registry, kDt, 0.0, 0,
                              FramePhase::ResolveEcology, nullptr, &world, &ai);
    FeedingSystem feeding(FeedingSystem::Tuning{.enable_debug = false});
    feeding.tick(context);
    world.energy_economy().finalize_tick(
        capture_legacy_energy_stocks(registry));

    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_DOUBLE_EQ(world.energy_economy().frame()->consumer_demand, 0.1);
    EXPECT_DOUBLE_EQ(registry.get<DigestionComponent>(consumer).total_substrate(), 0.0);
    const auto& plant = registry.get<PlantComponent>(plant_entity);
    EXPECT_DOUBLE_EQ(plant.resprout_reserve_energy, 4.0);
    EXPECT_DOUBLE_EQ(plant.resprout_reserve_nitrogen, 0.08);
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
TEST(EnergyEconomy, RepairRegainsHealthAtBodyBuildingCostAndNeverPastFullOrEmpty) {
    // 60 health per minute = 1 per second; cost = max energy / max health = 70 / 40 = 1.75 EU each.
    for (const double energy : {50.0, 0.7}) {
        entt::registry registry;
        SimulationWorld world{registry};
        auto tuning = std::make_unique<EvolutionTuning>();
        tuning->repair_rate_per_min = 60.0;
        world.set_evolution_tuning(std::move(tuning));
        const entt::entity e = registry.create();
        registry.emplace<MetabolismComponent>(
            e, MetabolismComponent{.energy = energy, .max_energy = 70.0, .basal_rate = 0.0});
        registry.emplace<HealthComponent>(
            e, HealthComponent{.health = 20.0, .max_health = 40.0, .regen_rate = 1.0});
        MetabolismSystem system(false);
        SimulationContext context(registry, 1.0, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);
        system.tick(context);
        const auto& health = registry.get<HealthComponent>(e);
        const auto& metabolism = registry.get<MetabolismComponent>(e);
        if (energy > 10.0) {
            EXPECT_NEAR(health.health, 21.0, 1e-12);
            EXPECT_NEAR(metabolism.energy, energy - 1.75, 1e-12);
        } else {  // only 0.4 health is affordable
            EXPECT_NEAR(health.health, 20.4, 1e-12);
            EXPECT_NEAR(metabolism.energy, 0.0, 1e-12);
        }
    }
}
}  // namespace evolution::sim
