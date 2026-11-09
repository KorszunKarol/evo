#include <algorithm>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/plant.h"
#include <cmath>
#include <vector>

#include <gtest/gtest.h>

#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/simulation_context.h"

using namespace evolution::sim;

namespace {

PatchEcologyConfig test_config() {
    PatchEcologyConfig config{};
    config.enabled = true;
    config.cell_size = 4.0;
    config.width_cells = 2;
    config.height_cells = 2;
    config.carrying_capacity_per_patch = 10.0;
    config.succession_interval_ticks = 1;
    config.telemetry_top_patch_count = 4;
    return config;
}

EcoPatchGrid make_grid() {
    EcoPatchGrid grid(test_config());
    grid.resize_for_world(8.0, 8.0);
    return grid;
}

std::vector<PatchTelemetrySnapshot> snapshot(EcoPatchGrid& grid, std::uint64_t tick = 1) {
    return grid.collect_telemetry(tick, static_cast<double>(tick) / 60.0, 16);
}

const PatchTelemetrySnapshot& row_for_patch(const std::vector<PatchTelemetrySnapshot>& rows, EcoPatchId id) {
    const auto it = std::find_if(rows.begin(), rows.end(), [&](const PatchTelemetrySnapshot& row) {
        return row.patch_id == id;
    });
    EXPECT_NE(it, rows.end());
    return *it;
}

}  // namespace

TEST(PatchEcologyGrid, MapsPositionsToStablePatchIds) {
    EcoPatchGrid grid = make_grid();

    EXPECT_EQ(grid.patch_count(), 4U);
    EXPECT_EQ(grid.patch_at(Vec3{0.25, 0.0, 0.25}), 0U);
    EXPECT_EQ(grid.patch_at(Vec3{4.25, 0.0, 0.25}), 1U);
    EXPECT_EQ(grid.patch_at(Vec3{0.25, 0.0, 4.25}), 2U);
    EXPECT_EQ(grid.patch_at(Vec3{99.0, 0.0, 99.0}), 3U);
}

TEST(PatchEcologyGrid, ResolvesImpactsDeterministicallyIndependentOfQueueOrder) {
    EcoPatchGrid a = make_grid();
    EcoPatchGrid b = make_grid();
    const std::vector<PatchImpact> impacts{
        PatchImpact{.tick = 4, .patch_id = 1, .kind = PatchImpactKind::Graze, .source_stable_id = 40, .plant_species_id = 3, .amount_milli = 2000, .energy_milli = 900},
        PatchImpact{.tick = 4, .patch_id = 1, .kind = PatchImpactKind::CorpseNutrientPulse, .source_stable_id = 10, .energy_milli = 6000},
        PatchImpact{.tick = 4, .patch_id = 0, .kind = PatchImpactKind::PredationDanger, .source_stable_id = 22, .damage_milli = 1500},
        PatchImpact{.tick = 3, .patch_id = 1, .kind = PatchImpactKind::SeedDispersal, .source_stable_id = 12, .plant_species_id = 5, .amount_milli = 3000},
    };
    for (const PatchImpact& impact : impacts) {
        a.queue_impact(impact);
    }
    for (auto it = impacts.rbegin(); it != impacts.rend(); ++it) {
        b.queue_impact(*it);
    }

    a.apply_queued_impacts();
    b.apply_queued_impacts();
    const auto rows_a = snapshot(a);
    const auto rows_b = snapshot(b);

    ASSERT_EQ(rows_a.size(), rows_b.size());
    for (std::size_t i = 0; i < rows_a.size(); ++i) {
        EXPECT_EQ(rows_a[i].patch_id, rows_b[i].patch_id);
        EXPECT_DOUBLE_EQ(rows_a[i].grazing_short, rows_b[i].grazing_short);
        EXPECT_DOUBLE_EQ(rows_a[i].corpse_nutrients, rows_b[i].corpse_nutrients);
        EXPECT_DOUBLE_EQ(rows_a[i].danger, rows_b[i].danger);
        EXPECT_DOUBLE_EQ(rows_a[i].total_biomass, rows_b[i].total_biomass);
    }
}

TEST(PatchEcologyGrid, DerivedForageCacheEqualsAuthoritativePlantEnergy) {
    EcoPatchGrid grid = make_grid();
    entt::registry registry;
    const auto grass = registry.create();
    registry.emplace<TransformComponent>(grass, TransformComponent{.position = {1.0, 0.0, 1.0}});
    registry.emplace<PlantComponent>(grass, PlantComponent{.species_id = 0, .energy = 3.0});
    const auto shrub = registry.create();
    registry.emplace<TransformComponent>(shrub, TransformComponent{.position = {1.5, 0.0, 1.5}});
    registry.emplace<PlantComponent>(shrub, PlantComponent{.species_id = 1, .energy = 4.0});
    const auto elsewhere = registry.create();
    registry.emplace<TransformComponent>(elsewhere, TransformComponent{.position = {5.0, 0.0, 1.0}});
    registry.emplace<PlantComponent>(elsewhere, PlantComponent{.species_id = 0, .energy = 6.0});

    grid.refresh_plant_aggregates(registry);
    EXPECT_DOUBLE_EQ(grid.sample(0, 0).total_biomass, 7.0);
    EXPECT_DOUBLE_EQ(grid.sample(0, 0).guild_biomass, 3.0);
    EXPECT_DOUBLE_EQ(grid.sample(0, 1).guild_biomass, 4.0);
    EXPECT_DOUBLE_EQ(grid.sample(1, 0).total_biomass, 6.0);
    EXPECT_DOUBLE_EQ(grid.sample(2, 0).total_biomass, 0.0);
    EXPECT_EQ(row_for_patch(snapshot(grid), 0).plant_count, 2U);

    registry.get<PlantComponent>(grass).energy = 1.25;
    grid.refresh_plant_aggregates(registry);
    EXPECT_DOUBLE_EQ(grid.sample(0, 0).total_biomass, 5.25);
    EXPECT_DOUBLE_EQ(grid.sample(0, 0).guild_biomass, 1.25);
}

TEST(PatchEcologyGrid, LocalFoodCoverageUsesDemandActiveAuthoritativePlantStock) {
    EcoPatchGrid grid = make_grid();
    entt::registry registry;
    const auto local = registry.create();
    registry.emplace<TransformComponent>(
        local, TransformComponent{.position = {1.0, 0.0, 1.0}});
    registry.emplace<PlantComponent>(
        local, PlantComponent{.species_id = 0, .energy = 6.0});
    const auto remote = registry.create();
    registry.emplace<TransformComponent>(
        remote, TransformComponent{.position = {5.0, 0.0, 1.0}});
    registry.emplace<PlantComponent>(
        remote, PlantComponent{.species_id = 0, .energy = 10.0});
    const auto dead = registry.create();
    registry.emplace<TransformComponent>(
        dead, TransformComponent{.position = {1.5, 0.0, 1.5}});
    registry.emplace<PlantComponent>(
        dead, PlantComponent{.species_id = 0, .energy = 20.0});
    registry.get<PlantComponent>(dead).alive = false;

    grid.refresh_plant_aggregates(registry);
    registry.get<PlantComponent>(local).energy = 5.0;
    grid.record_consumer_demand({1.0, 0.0, 1.0}, 2.0);
    EXPECT_DOUBLE_EQ(grid.edible_biomass_local_demand_ratio(registry), 2.5);

    grid.record_consumer_demand({5.0, 0.0, 1.0}, 1.0);
    EXPECT_DOUBLE_EQ(grid.edible_biomass_local_demand_ratio(registry), 5.0);

    grid.begin_consumer_demand_window();
    EXPECT_DOUBLE_EQ(grid.edible_biomass_local_demand_ratio(registry), 0.0);
}

TEST(PatchEcologyGrid, BiomassFieldGradientIsDerivedAndOrderIndependent) {
    PatchEcologyConfig config = test_config();
    config.width_cells = 12;
    config.height_cells = 5;
    EcoPatchGrid a(config);
    EcoPatchGrid b(config);
    a.resize_for_world(48.0, 20.0);
    b.resize_for_world(48.0, 20.0);
    entt::registry first;
    entt::registry reversed;
    const auto add_plant = [](entt::registry& registry,
                              const Vec3& position,
                              double energy) {
        const auto entity = registry.create();
        registry.emplace<TransformComponent>(
            entity, TransformComponent{.position = position});
        registry.emplace<PlantComponent>(
            entity, PlantComponent{.species_id = 0, .energy = energy});
    };
    add_plant(first, {38.0, 0.0, 10.0}, 10.0);
    add_plant(first, {42.0, 0.0, 10.0}, 8.0);
    add_plant(reversed, {42.0, 0.0, 10.0}, 8.0);
    add_plant(reversed, {38.0, 0.0, 10.0}, 10.0);

    a.refresh_plant_aggregates(first, 32.0);
    b.refresh_plant_aggregates(reversed, 32.0);
    const auto signal_a = a.food_field_gradient({10.0, 0.0, 10.0});
    const auto signal_b = b.food_field_gradient({10.0, 0.0, 10.0});

    EXPECT_GT(signal_a.strength, 0.0);
    EXPECT_GT(signal_a.direction.x, 0.0);
    EXPECT_NEAR(signal_a.direction.z, 0.0, 1e-12);
    EXPECT_DOUBLE_EQ(signal_a.strength, signal_b.strength);
    EXPECT_DOUBLE_EQ(signal_a.direction.x, signal_b.direction.x);
    EXPECT_DOUBLE_EQ(signal_a.direction.z, signal_b.direction.z);

    first.get<PlantComponent>(first.view<PlantComponent>().front()).energy = 0.0;
    a.refresh_plant_aggregates(first, 32.0);
    const auto reduced = a.food_field_gradient({10.0, 0.0, 10.0});
    EXPECT_LT(reduced.strength, signal_a.strength);
}

TEST(PatchEcologyGrid, CorpseActivityDoesNotMintMineralNutrientsOrFood) {
    EcoPatchGrid grid = make_grid();

    grid.queue_impact(PatchImpact{.tick = 7, .patch_id = 0, .kind = PatchImpactKind::CorpseNutrientPulse, .amount_milli = 3000});
    grid.apply_queued_impacts();
    grid.update_resources(2.0, 8);
    const auto rows = snapshot(grid, 8);
    const auto& row = row_for_patch(rows, 0);

    EXPECT_GT(row.corpse_nutrients, 2.5);
    EXPECT_DOUBLE_EQ(row.nutrient_fast, 0.0);
    EXPECT_DOUBLE_EQ(row.total_biomass, 0.0);
    EXPECT_EQ(row.stage, EcoPatchStage::CorpseBloom);
}

TEST(PatchEcologyGrid, HistoryDecayUsesElapsedCadenceForEveryPatch) {
    PatchEcologyConfig config = test_config();
    config.update_interval_ticks = 4;
    config.grazing_short_half_life_s = 4.0;
    EcoPatchGrid grid(config);
    grid.resize_for_world(8.0, 8.0);
    for (EcoPatchId patch = 0; patch < grid.patch_count(); ++patch) {
        grid.queue_impact(PatchImpact{
            .tick = 0,
            .patch_id = patch,
            .kind = PatchImpactKind::Graze,
            .amount_milli = 1000,
        });
    }
    grid.apply_queued_impacts();

    const auto before = snapshot(grid, 0);
    grid.update_resources(1.0, 4);
    const auto after = snapshot(grid, 4);
    ASSERT_EQ(before.size(), after.size());
    for (EcoPatchId patch = 0; patch < grid.patch_count(); ++patch) {
        EXPECT_NEAR(row_for_patch(after, patch).grazing_short,
                    row_for_patch(before, patch).grazing_short * 0.5,
                    1e-6);
    }
}

TEST(PatchEcologyGrid, TelemetryRowsStayFiniteAndCountersCanBeCleared) {
    EcoPatchGrid grid = make_grid();
    grid.queue_impact(PatchImpact{.tick = 3, .patch_id = 2, .kind = PatchImpactKind::Birth});
    grid.queue_impact(PatchImpact{.tick = 3, .patch_id = 2, .kind = PatchImpactKind::Graze, .amount_milli = 1000, .energy_milli = 500});
    grid.apply_queued_impacts();
    auto rows = snapshot(grid, 3);
    const auto& active = row_for_patch(rows, 2);
    EXPECT_GT(active.recent_births, 0.0);
    EXPECT_GT(active.recent_food_gain, 0.0);

    for (const auto& row : rows) {
        EXPECT_TRUE(std::isfinite(row.nutrient_fast));
        EXPECT_TRUE(std::isfinite(row.moisture));
        EXPECT_TRUE(std::isfinite(row.total_biomass));
        EXPECT_GE(row.nutrient_fast, 0.0);
        EXPECT_GE(row.total_biomass, 0.0);
    }

    grid.clear_interval_counters();
    rows = snapshot(grid, 4);
    EXPECT_DOUBLE_EQ(row_for_patch(rows, 2).recent_births, 0.0);
    EXPECT_DOUBLE_EQ(row_for_patch(rows, 2).recent_food_gain, 0.0);
}
