#include <memory>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/plant.h"

#include <gtest/gtest.h>
#include "evolution/genetics/genome_storage.h"

#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/plant_structure.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/simulation_context.h"

using namespace evolution::sim;

namespace {
class PlantCommunityTest : public ::testing::Test {
protected:
    entt::registry registry;
    SimulationWorld world{registry};
    entt::entity plant{};

    void SetUp() override {
        SoilVolumeConfig soil{};
        soil.width = soil.depth = 4;
        soil.height = 1;
        soil.baseline_nutrient = 5.0F;
        soil.max_nutrient = 10.0F;
        world.set_soil_volume(std::make_unique<SoilVolume>(soil));
        world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());
        plant = world.create_entity();
        registry.emplace<TransformComponent>(plant, TransformComponent{.position = {1, 0, 1}});
        registry.emplace<PlantComponent>(plant, PlantComponent{
            .energy = 5.0, .max_energy = 15.0, .nitrogen = 0.1,
            .growth_rate = 2.0, .development = 0.2});
    }

    void grow(double dt, PlantWaterEcologyConfig water = {}, double capture = 1.0) {
        SimulationContext context(registry, dt, 0.0, 0, FramePhase::WorldUpdate, nullptr, &world);
        PlantGrowthSystem growth(capture, water, PrimaryProductionConfig{
            .solar_day_length_s = 0.0, .minimum_light_fraction = 1.0,
            .plant_development_enabled = true});
        growth.tick(context);
    }
};

TEST_F(PlantCommunityTest, DevelopmentRequiresActualProductionAndGrazingPreservesCrown) {
    grow(1.0, {}, 0.0);
    auto& p = registry.get<PlantComponent>(plant);
    EXPECT_DOUBLE_EQ(p.development, 0.2);
    grow(1.0);
    EXPECT_GT(p.development, 0.2);
    EXPECT_NEAR(p.development - 0.2, (p.energy - 5.0) / p.max_energy, 1e-12);
    const auto& species = world.plant_species_registry()->get(0);
    const auto before = plant_dimensions(p, species);
    p.energy *= 0.25;
    const auto after = plant_dimensions(p, species);
    EXPECT_DOUBLE_EQ(before.crown_radius, after.crown_radius);
    EXPECT_DOUBLE_EQ(before.height, after.height);
    EXPECT_NEAR(after.leaf_area, before.leaf_area * 0.25, 1e-12);
}

TEST_F(PlantCommunityTest, TallCanopyShadesUnderstoryAndDoesNotShadeItself) {
    auto& p = registry.get<PlantComponent>(plant);
    p.species_id = 3;
    p.development = 1.0;
    p.energy = p.max_energy;
    PatchEcologyConfig config{};
    config.enabled = true;
    config.cell_size = 4.0;
    config.enable_canopy_competition = true;
    EcoPatchGrid grid(config);
    grid.resize_for_world(4.0, 4.0);
    grid.refresh_plant_aggregates(registry, 4.0, world.plant_species_registry());
    const auto dimensions = plant_dimensions(p, world.plant_species_registry()->get(3));
    const Vec3 position{1, 0, 1};
    EXPECT_DOUBLE_EQ(grid.light_availability(position, dimensions.height, dimensions.leaf_area), 1.0);
    EXPECT_LT(grid.light_availability(position, 0.25), 0.8);
    EXPECT_GT(grid.canopy_cover(0), 0.0);
    p.alive = false;
    grid.refresh_plant_aggregates(registry, 4.0, world.plant_species_registry());
    EXPECT_DOUBLE_EQ(grid.light_availability(position, 0.25), 1.0);
    EXPECT_DOUBLE_EQ(grid.canopy_cover(0), 0.0);
}

TEST_F(PlantCommunityTest, SustainedStressDiesAtThresholdAndCleanupSettlesStocks) {
    // No water map and dry soil create a real physiological water deficit.
    PlantWaterEcologyConfig water{};
    water.enabled = true;
    water.lethal_stress_time_s = 2.0;
    world.energy_economy().begin_tick(0, capture_legacy_energy_stocks(registry),
                                     capture_nitrogen_stocks(registry, world.soil_volume()));
    grow(1.0, water, 0.0);
    EXPECT_TRUE(registry.get<PlantComponent>(plant).alive);
    grow(1.0, water, 0.0);
    const auto& dead = registry.get<PlantComponent>(plant);
    ASSERT_FALSE(dead.alive);
    EXPECT_EQ(dead.death_cause, 2);
    EXPECT_DOUBLE_EQ(dead.energy, 5.0);
    registry.get<PlantComponent>(plant).time_since_depleted = 10.0;
    SimulationContext context(registry, 1.0, 0.0, 0, FramePhase::ResolveWorld, nullptr, &world);
    PlantCleanupSystem cleanup;
    cleanup.tick(context);
    EXPECT_FALSE(registry.valid(plant));
    world.energy_economy().finalize_tick(capture_legacy_energy_stocks(registry),
                                        capture_nitrogen_stocks(registry, world.soil_volume()));
    ASSERT_NE(world.energy_economy().frame(), nullptr);
    EXPECT_NEAR(world.energy_economy().frame()->closure_error, 0.0, 1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_closure_error, 0.0, 1e-6);
}

TEST_F(PlantCommunityTest, RecoveryResetsStressTimerAndDisabledMortalityPreservesLegacy) {
    PlantWaterEcologyConfig water{};
    water.enabled = true;
    water.lethal_stress_time_s = 2.0;
    grow(1.0, water, 0.0);
    ASSERT_DOUBLE_EQ(registry.get<PlantWaterComponent>(plant).drought_time, 1.0);
    // Rehydration resets deficit exposure rather than counting wetness as drought.
    world.soil_volume()->at(1, 0, 1).water = 10.0F;
    registry.get<PlantComponent>(plant).species_id = 2;
    grow(1.0, water, 0.0);
    EXPECT_DOUBLE_EQ(registry.get<PlantWaterComponent>(plant).drought_time, 0.0);
    registry.get<PlantComponent>(plant).species_id = 0;
    water.lethal_stress_time_s = 0.0;
    grow(1000.0, water, 0.0);
    EXPECT_TRUE(registry.get<PlantComponent>(plant).alive);
}

TEST(PlantCommunity, ProductBootstrapUsesGridIdentityAndExplicitGrowthForms) {
    ScenarioRequest request{.scenario_name = "product_viewer"};
    request.raw_overrides.push_back({"EVOL_FLORA_V3", "0", "test"});
    const auto resolved = resolve_scenario(request);
    SimulationApp app;
    evolution::genetics::GenomeStorage genomes;
    setup_scenario(app, genomes, resolved.scenario);
    const auto* grid = app.world().eco_patch_grid();
    ASSERT_NE(grid, nullptr);
    EXPECT_TRUE(grid->config().enable_canopy_competition);
    std::size_t count = 0;
    for (auto entity : app.registry().view<PlantComponent, TransformComponent>()) {
        const auto& p = app.registry().get<PlantComponent>(entity);
        EXPECT_EQ(p.patch_id, grid->patch_at(app.registry().get<TransformComponent>(entity).position));
        EXPECT_LT(p.establishment_cluster, resolved.scenario.environment.plants.patch_count);
        EXPECT_GT(p.development, 0.0);
        EXPECT_LT(p.development, 1.0);
        EXPECT_GT(app.registry().get<PlantSeedParams>(entity).minimum_development, 0.0);
        ++count;
    }
    EXPECT_EQ(count, resolved.scenario.environment.plants.initial_count);
    EXPECT_EQ(app.world().plant_species_registry()->get(1).growth_form, PlantGrowthForm::Reed);
    EXPECT_EQ(app.world().plant_species_registry()->get(3).growth_form, PlantGrowthForm::Shrub);
}

TEST_F(PlantCommunityTest, ImmatureParentCannotRecruitAndFundedChildIsImmature) {
    TerrainConfig terrain{};
    terrain.width_cells = terrain.height_cells = 4;
    terrain.cell_size = 1.0;
    terrain.elevation_scale = 0.0;
    world.set_terrain(std::make_unique<Terrain>(terrain));
    auto& p = registry.get<PlantComponent>(plant);
    p.energy = 10.0;
    p.nitrogen = 0.2;
    p.seed_interval = 1.0;
    p.seed_timer = 2.0;
    registry.emplace<PlantSeedParams>(plant, PlantSeedParams{
        .seed_min_energy = 5.0, .seed_cost = 4.0, .seed_radius = 0.0,
        .establish_probability = 1.0, .minimum_development = 0.65});
    FrameCommandBuffer commands;
    SimulationContext context(registry, 1.0, 0.0, 0, FramePhase::ResolveWorld, &commands, &world);
    PlantSeedingSystem seeding(7U);
    seeding.tick(context);
    commands.apply(registry);
    ASSERT_EQ(registry.view<PlantComponent>().size(), 1U);
    p.development = 0.7;
    world.energy_economy().begin_tick(0, capture_legacy_energy_stocks(registry),
                                     capture_nitrogen_stocks(registry, world.soil_volume()));
    seeding.tick(context);
    commands.apply(registry);
    ASSERT_EQ(registry.view<PlantComponent>().size(), 2U);
    for (auto e : registry.view<PlantComponent>()) {
        if (e == plant) continue;
        const auto& child = registry.get<PlantComponent>(e);
        EXPECT_LT(child.development, 0.65);
        EXPECT_EQ(child.patch_id, PlantComponent::kNoPatch);
        EXPECT_EQ(child.establishment_cluster, PlantComponent::kNoPatch);
        EXPECT_DOUBLE_EQ(child.energy + child.resprout_reserve_energy, 4.0);
        EXPECT_DOUBLE_EQ(registry.get<PlantSeedParams>(e).minimum_development, 0.65);
    }
    world.energy_economy().finalize_tick(capture_legacy_energy_stocks(registry),
                                        capture_nitrogen_stocks(registry, world.soil_volume()));
    EXPECT_NEAR(world.energy_economy().frame()->closure_error, 0.0, 1e-12);
    EXPECT_NEAR(world.energy_economy().frame()->nitrogen_closure_error, 0.0, 1e-6);
}

}  // namespace
