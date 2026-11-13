#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

#include "evolution/sim/components/energy.h"
#include "evolution/sim/environment/scent_field.h"
#include "evolution/sim/scent_system.h"
#include "evolution/sim/state_digest.h"

namespace evolution::sim {
namespace {

constexpr double kDt = 1.0 / 60.0;

std::string digest_of(const ScentTrailGrid& grid) {
    StateDigestBuilder digest;
    grid.append_state_digest(digest);
    return digest.finish().hex();
}

TEST(ScentTrail, DecaysExactlyByHalfLife) {
    ScentTrailGrid grid;
    grid.reset(8, 8, 1.0, 30.0, kDt);
    grid.deposit_segment(TrailChannel::Plant, {2.5, 0.0, 2.5}, {2.5, 0.0, 2.5}, 1.0, 0);
    EXPECT_DOUBLE_EQ(grid.cell_value(TrailChannel::Plant, 2, 2, 0), 1.0);
    EXPECT_NEAR(grid.cell_value(TrailChannel::Plant, 2, 2, 1800), 0.5, 1e-12);  // 30 s
    EXPECT_NEAR(grid.cell_value(TrailChannel::Plant, 2, 2, 3600), 0.25, 1e-12);
    EXPECT_EQ(grid.cell_value(TrailChannel::Meat, 2, 2, 0), 0.0);
}

TEST(ScentTrail, SegmentSpreadsAmountByLengthInEachCell) {
    ScentTrailGrid grid;
    grid.reset(8, 8, 1.0, 30.0, kDt);
    grid.deposit_segment(TrailChannel::Meat, {0.5, 0.0, 0.5}, {3.5, 0.0, 0.5}, 3.0, 10);
    EXPECT_NEAR(grid.cell_value(TrailChannel::Meat, 0, 0, 10), 0.5, 1e-12);
    EXPECT_NEAR(grid.cell_value(TrailChannel::Meat, 1, 0, 10), 1.0, 1e-12);
    EXPECT_NEAR(grid.cell_value(TrailChannel::Meat, 2, 0, 10), 1.0, 1e-12);
    EXPECT_NEAR(grid.cell_value(TrailChannel::Meat, 3, 0, 10), 0.5, 1e-12);
    EXPECT_NEAR(grid.stock(TrailChannel::Meat, 10), 3.0, 1e-12);
    // A diagonal segment conserves the total too.
    grid.deposit_segment(TrailChannel::Plant, {0.2, 0.0, 0.3}, {5.7, 0.0, 4.1}, 2.0, 10);
    EXPECT_NEAR(grid.stock(TrailChannel::Plant, 10), 2.0, 1e-12);
}

TEST(ScentTrail, LedgerStockEqualsDecayedDeposits) {
    ScentTrailGrid grid;
    grid.reset(16, 16, 1.0, 20.0, kDt);
    const double lambda = std::numbers::ln2 / 20.0;
    double expected_at_end = 0.0;
    const std::uint64_t end = 6000;
    for (std::uint64_t tick = 0; tick < 3000; tick += 7) {
        const double x = 1.0 + 0.004 * static_cast<double>(tick);
        grid.deposit_segment(TrailChannel::Plant, {x, 0.0, 3.0}, {x + 0.03, 0.0, 3.1}, 0.01, tick);
        expected_at_end += 0.01 * std::exp(-lambda * static_cast<double>(end - tick) * kDt);
    }
    EXPECT_NEAR(grid.stock(TrailChannel::Plant, end), expected_at_end, 1e-12);
    EXPECT_GT(grid.deposited(TrailChannel::Plant), grid.stock(TrailChannel::Plant, end));
}

TEST(ScentTrail, ReadsDoNotChangeState) {
    ScentTrailGrid grid;
    grid.reset(8, 8, 1.0, 30.0, kDt);
    grid.deposit_segment(TrailChannel::Plant, {1.0, 0.0, 1.0}, {4.0, 0.0, 2.0}, 1.0, 5);
    const std::string before = digest_of(grid);
    for (std::uint64_t tick = 5; tick < 500; tick += 13) {
        (void)grid.sample(TrailChannel::Plant, 2.3, 1.4, tick);
        (void)grid.stock(TrailChannel::Plant, tick);
    }
    EXPECT_EQ(digest_of(grid), before);
}

TEST(ScentTrail, BilinearSampleMatchesCellAtCentre) {
    ScentTrailGrid grid;
    grid.reset(8, 8, 1.0, 30.0, kDt);
    grid.deposit_segment(TrailChannel::Plant, {3.5, 0.0, 3.5}, {3.5, 0.0, 3.5}, 1.0, 0);
    EXPECT_NEAR(grid.sample(TrailChannel::Plant, 3.5, 3.5, 0), 1.0, 1e-12);
    EXPECT_NEAR(grid.sample(TrailChannel::Plant, 4.0, 3.5, 0), 0.5, 1e-12);
    EXPECT_EQ(grid.sample(TrailChannel::Plant, -50.0, 3.5, 0), 0.0);
}

TEST(ScentTrail, MeatShareAndIntakeDecay) {
    EXPECT_DOUBLE_EQ(ScentSystem::meat_share(0.0, 0.0), 0.5);
    EXPECT_DOUBLE_EQ(ScentSystem::meat_share(3.0, 0.0), 0.0);
    EXPECT_DOUBLE_EQ(ScentSystem::meat_share(0.0, 2.0), 1.0);
    EXPECT_DOUBLE_EQ(ScentSystem::meat_share(1.0, 3.0), 0.75);
    const MeatIntakeComponent intake{10.0, 100};
    EXPECT_DOUBLE_EQ(recent_meat_eu(intake, 100, kDt, 60.0), 10.0);
    EXPECT_NEAR(recent_meat_eu(intake, 100 + 3600, kDt, 60.0), 10.0 * std::exp(-1.0), 1e-12);
}

}  // namespace
}  // namespace evolution::sim
