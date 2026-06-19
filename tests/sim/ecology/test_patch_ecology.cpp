#include <algorithm>
#include <cmath>
#include <vector>

#include <gtest/gtest.h>

#include "evolution/sim/environment/patch_ecology.h"

using namespace evolution::sim;

namespace {

PatchEcologyConfig test_config() {
    PatchEcologyConfig config{};
    config.enabled = true;
    config.cell_size = 4.0;
    config.width_cells = 2;
    config.height_cells = 2;
    config.carrying_capacity_per_patch = 10.0;
    config.nutrient_regen_rate = 0.10;
    config.moisture_regen_rate = 0.05;
    config.biomass_regrowth_rate = 0.15;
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

TEST(PatchEcologyGrid, GrazingDepressesNearFutureGrowthAndMarksDegradedStage) {
    EcoPatchGrid grid = make_grid();
    const double before = grid.sample(0, 0).growth_multiplier;

    for (int i = 0; i < 80; ++i) {
        grid.queue_impact(PatchImpact{.tick = 1, .patch_id = 0, .kind = PatchImpactKind::Graze, .plant_species_id = 0, .amount_milli = 5000, .energy_milli = 1000});
    }
    grid.apply_queued_impacts();
    grid.update_resources(1.0 / 60.0, 1);

    const auto sample = grid.sample(0, 0);
    EXPECT_LT(sample.growth_multiplier, before);
    EXPECT_GT(sample.grazing_short, 1.0);
    EXPECT_EQ(sample.stage, EcoPatchStage::DegradedOvergrazed);
}

TEST(PatchEcologyGrid, FoodGradientPointsTowardLocalOpportunityImprovement) {
    EcoPatchGrid grid = make_grid();
    const Vec3 position{1.0, 0.0, 1.0};

    const auto flat = grid.food_gradient_near(position, 8.0, 0);
    EXPECT_EQ(flat.target_patch_id, grid.patch_at(position));
    EXPECT_DOUBLE_EQ(flat.strength, 0.0);
    EXPECT_DOUBLE_EQ(flat.improvement, 0.0);

    for (int i = 0; i < 80; ++i) {
        grid.queue_impact(PatchImpact{
            .tick = 1,
            .patch_id = 0,
            .kind = PatchImpactKind::Graze,
            .plant_species_id = 0,
            .amount_milli = 5000,
            .energy_milli = 1000});
    }
    grid.apply_queued_impacts();
    grid.update_resources(1.0 / 60.0, 1);

    const auto gradient = grid.food_gradient_near(position, 8.0, 0);
    EXPECT_EQ(gradient.target_patch_id, 1U);
    EXPECT_GT(gradient.strength, 0.0);
    EXPECT_GT(gradient.improvement, 0.0);
    EXPECT_GT(gradient.target_opportunity, gradient.local_opportunity);
    EXPECT_GT(gradient.direction.x, 0.0);
    EXPECT_NEAR(gradient.direction.y, 0.0, 1e-9);
}

TEST(PatchEcologyGrid, CorpsePulseRaisesNutrientsAndCorpseBloomStage) {
    EcoPatchGrid grid = make_grid();
    const double before = row_for_patch(snapshot(grid), 0).nutrient_fast;

    grid.queue_impact(PatchImpact{.tick = 7, .patch_id = 0, .kind = PatchImpactKind::CorpseNutrientPulse, .energy_milli = 30000});
    grid.apply_queued_impacts();
    grid.update_resources(2.0, 8);
    const auto rows = snapshot(grid, 8);
    const auto& row = row_for_patch(rows, 0);

    EXPECT_GT(row.corpse_nutrients, 2.5);
    EXPECT_GT(row.nutrient_fast, before);
    EXPECT_EQ(row.stage, EcoPatchStage::CorpseBloom);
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
