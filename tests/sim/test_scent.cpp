#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/components/energy.h"
#include "genome_generated.h"
#include "evolution/sim/environment/scent_field.h"
#include "evolution/sim/scent_sensing.h"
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


TEST(ScentAir, LedgerClosesAndStaysPositive) {
    ScentAirGrid air;
    air.reset(40, 40, 4.0, 1.0, 2.05, 20.0);
    for (int t = 0; t < 600; ++t) {
        air.deposit(AirChannel::Plant, 20.0 + 0.1 * t, 80.0, 0.01);
        air.deposit(AirChannel::Signal1, 150.0, 150.0, 0.02);
        air.step(0.1, 3.0, -2.0);  // strong wind toward the map edge
    }
    for (const auto ch : {AirChannel::Plant, AirChannel::Signal1}) {
        EXPECT_NEAR(air.emitted(ch), air.stock(ch) + air.lost(ch) + air.outflow(ch), 1e-10);
        EXPECT_GT(air.outflow(ch), 0.0);
    }
    for (int iz = 0; iz < 40; ++iz)
        for (int ix = 0; ix < 40; ++ix) EXPECT_GE(air.cell_amount(AirChannel::Plant, ix, iz), 0.0);
}

TEST(ScentAir, PuffTravelsWithTheWind) {
    ScentAirGrid air;
    air.reset(60, 20, 4.0, 1.0, 0.0, 0.0);  // no diffusion, no loss: pure transport
    air.deposit(AirChannel::Meat, 20.0, 40.0, 1.0);
    for (int t = 0; t < 400; ++t) air.step(0.1, 1.5, 0.0);  // 40 s at 1.5 m/s: 60 m
    double mass = 0.0, moment = 0.0;
    for (int ix = 0; ix < 60; ++ix) {
        const double a = air.cell_amount(AirChannel::Meat, ix, 10);
        mass += a;
        moment += a * (ix + 0.5) * 4.0;
    }
    EXPECT_NEAR(mass, 1.0, 1e-9);
    EXPECT_NEAR(moment / mass, 22.0 + 60.0, 1e-9);  // donor cell moves the centroid exactly: cell 5 centre 22 m + 60 m
}

TEST(ScentAir, ReadsArePureAndConcentrationUsesDepth) {
    ScentAirGrid air;
    air.reset(10, 10, 4.0, 2.0, 1.0, 20.0);
    air.deposit(AirChannel::Plant, 18.0, 18.0, 32.0);  // cell (4,4) centre (18,18)
    StateDigestBuilder a;
    air.append_state_digest(a);
    EXPECT_NEAR(air.concentration(AirChannel::Plant, 18.0, 18.0), 32.0 / (16.0 * 2.0), 1e-12);
    StateDigestBuilder b;
    air.append_state_digest(b);
    EXPECT_EQ(a.finish().hex(), b.finish().hex());
}

TEST(ScentWind, OrnsteinUhlenbeckStatisticsAndDeterminism) {
    RegionalWind wind;
    wind.reset(42, 1.5, 300.0, 1.0);
    double sum_sq = 0.0, lag_sum = 0.0;
    std::vector<double> xs;
    for (int t = 1; t <= 200000; ++t) {
        wind.advance_to(static_cast<double>(t));
        xs.push_back(wind.ux());
        sum_sq += wind.ux() * wind.ux();
    }
    for (std::size_t i = 0; i + 300 < xs.size(); ++i) lag_sum += xs[i] * xs[i + 300];
    const double var = sum_sq / static_cast<double>(xs.size());
    EXPECT_NEAR(std::sqrt(var), 1.5, 0.15);
    EXPECT_NEAR(lag_sum / static_cast<double>(xs.size() - 300) / var, std::exp(-1.0), 0.1);
    RegionalWind again;
    again.reset(42, 1.5, 300.0, 1.0);
    again.advance_to(200000.0);
    EXPECT_EQ(again.ux(), wind.ux());
    EXPECT_EQ(again.uz(), wind.uz());
}


TEST(ScentSensing, ReceptorHasFloorAndSaturates) {
    const double floor = kGroundReceptor.floor0 * (1.0 - 0.8 * 0.5);
    EXPECT_EQ(scent_receptor_response(0.0, kGroundReceptor, 0.5), 0.0);
    EXPECT_EQ(scent_receptor_response(floor * 0.999, kGroundReceptor, 0.5), 0.0);
    EXPECT_GT(scent_receptor_response(floor * 1.5, kGroundReceptor, 0.5), 0.0);
    EXPECT_DOUBLE_EQ(scent_receptor_response(floor + kGroundReceptor.sat, kGroundReceptor, 0.5), 1.0);
    EXPECT_DOUBLE_EQ(scent_receptor_response(1e6, kGroundReceptor, 0.5), 1.0);
    // Higher acuity lowers the floor.
    EXPECT_GT(scent_receptor_response(floor * 0.9, kGroundReceptor, 1.0), 0.0);
}

TEST(ScentSensing, FeaturesPointToTheSideOfTheTrailAndMaskZeroes) {
    ScentTrailGrid trail;
    trail.reset(40, 40, 1.0, 20.0, kDt);
    // A trail in cell row 20 (z 20-21), to the left of an animal at z = 20 facing +x (left is +z).
    trail.deposit_segment(TrailChannel::Plant, {5.0, 0.0, 20.7}, {35.0, 0.0, 20.7}, 3.0, 10);  // in cell row 20, under the left nostril
    ScentConfig config;
    ScentFieldsView view{&trail, nullptr, nullptr, &config};
    ScentReceptorComponent state;
    std::array<double, kScentFeatureCount> out{};
    compute_scent_features(&view, {20.0, 0.0, 20.0}, {1.0, 0.0, 0.0}, 0.5, 10, state, out);
    EXPECT_GT(out[0], 0.0);              // ground plant mean
    EXPECT_GT(out[1], 0.0);              // left minus right: the trail is to the left
    EXPECT_DOUBLE_EQ(out[2], out[0]);    // first step: change from 0
    EXPECT_EQ(out[3], 0.0);              // no meat trail
    compute_scent_features(&view, {20.0, 0.0, 20.0}, {1.0, 0.0, 0.0}, 0.5, 10, state, out);
    EXPECT_NEAR(out[2], 0.0, 1e-6);      // unchanged reading: no temporal change (state is float)
    // Facing -x puts the trail on the right.
    compute_scent_features(&view, {20.0, 0.0, 20.0}, {-1.0, 0.0, 0.0}, 0.5, 10, state, out);
    EXPECT_LT(out[1], 0.0);
    config.mask_inputs = true;
    compute_scent_features(&view, {20.0, 0.0, 20.0}, {1.0, 0.0, 0.0}, 0.5, 10, state, out);
    for (const double v : out) EXPECT_EQ(v, 0.0);
}


TEST(ScentTrail, SegmentsAreClippedToTheMap) {
    ScentTrailGrid grid;
    grid.reset(10, 10, 1.0, 20.0, kDt);
    grid.deposit_segment(TrailChannel::Plant, {-5.0, 0.0, 2.5}, {-1.0, 0.0, 2.5}, 1.0, 0);  // all outside
    EXPECT_EQ(grid.deposited(TrailChannel::Plant), 0.0);
    grid.deposit_segment(TrailChannel::Plant, {-2.0, 0.0, 2.5}, {2.0, 0.0, 2.5}, 1.0, 0);   // half inside
    EXPECT_NEAR(grid.deposited(TrailChannel::Plant), 0.5, 1e-9);
    EXPECT_NEAR(grid.stock(TrailChannel::Plant, 0), 0.5, 1e-9);
    grid.deposit_segment(TrailChannel::Meat, {1e300, 0.0, 2.0}, {3.0, 0.0, 2.0}, 1.0, 0);  // huge but finite
    EXPECT_LE(grid.deposited(TrailChannel::Meat), 1.0);
}

TEST(ScentFounders, DiscoverFoundersHaveNoScentWiringAndSilentSignals) {
    genetics::GenomeStorage storage;
    const genetics::FounderPriorOptions options{.search = false, .scent_inputs = true, .scent_seeded = false};
    std::array<int, 3> seen{};
    for (std::uint64_t seed = 1; seed < 60; ++seed) {
        const auto genome = storage.get(storage.create_random(seed, options))->UnPack();
        for (const auto& module : genome->modules) {
            if (module->mlp) {
                const auto& mlp = *module->mlp;
                ASSERT_EQ(mlp.input_count, 176U);
                ASSERT_EQ(mlp.output_count, 18U);
                const std::size_t first_hidden = mlp.hidden_layers.empty() ? mlp.output_count : mlp.hidden_layers[0];
                for (std::size_t to = 0; to < first_hidden; ++to)
                    for (std::size_t from = 156; from < 176; ++from) EXPECT_EQ(mlp.weights[to * 176 + from], 0.0f);
                ++seen[0];
            } else if (module->neat) {
                for (const auto& conn : module->neat->conns) {
                    if (conn->in >= 156 || conn->out >= 176 + 16) EXPECT_EQ(conn->weight, 0.0f);
                }
                ++seen[1];
            } else if (module->evornn) {
                const auto& rnn = *module->evornn;
                const std::size_t stride = rnn.input_count + rnn.hidden_count;
                for (std::size_t i = 0; i < stride; ++i) {
                    EXPECT_EQ(rnn.output_weights[16 * stride + i], 0.0f);
                    EXPECT_EQ(rnn.output_weights[17 * stride + i], 0.0f);
                }
                EXPECT_LT(rnn.output_biases[16], 0.0f);
                ++seen[2];
            }
        }
    }
    EXPECT_GT(seen[0], 0);
    EXPECT_GT(seen[1], 0);
    EXPECT_GT(seen[2], 0);
}

// A walker lays a curving trail at about 1 m/s for 60 s. A follower that starts 0.2 m beside
// the trail where it is 25 s old (A0: trails read about 30 m back), facing along it, and
// steers only by its ground left-right difference must close on the walker. Masked, the
// same controller holds its heading and drifts off the curve.
double trail_z(double x) { return 80.0 + 15.0 * std::sin((x - 20.0) / 15.0); }

double follow_trail(bool masked, double kOffset) {
    ScentTrailGrid trail;
    trail.reset(160, 160, 1.0, 20.0, kDt);
    ScentConfig config;
    config.mask_inputs = masked;
    const ScentFieldsView view{&trail, nullptr, nullptr, &config};
    const double mass = 2.0;  // founder prey mean mass
    Vec3 walker{20.0, 0.0, trail_z(20.0)};
    std::uint64_t tick = 0;
    for (; tick < 60 * 60; ++tick) {
        const double x = walker.x + kDt;
        const Vec3 next{x, 0.0, trail_z(x)};
        trail.deposit_segment(TrailChannel::Plant, walker, next, config.emission_per_kg_s * mass * kDt, tick);
        walker = next;
    }
    const double x0 = walker.x - 25.0;
    const double slope = std::cos((x0 - 20.0) / 15.0);
    double heading = std::atan2(slope, 1.0);
    Vec3 follower{x0 - kOffset * std::sin(heading), 0.0, trail_z(x0) + kOffset * std::cos(heading)};
    ScentReceptorComponent state;
    std::array<double, kScentFeatureCount> out{};
    double closest = std::hypot(follower.x - walker.x, follower.z - walker.z);
    for (int step = 0; step < 20 * 20; ++step, tick += 3) {  // 20 s, brain every 3 ticks
        compute_scent_features(&view, follower, {std::cos(heading), 0.0, std::sin(heading)}, 0.15, tick, state, out);
        heading += 4.0 * out[1] * 0.05;  // turn toward the stronger nostril
        follower.x += 2.0 * std::cos(heading) * 0.05;
        follower.z += 2.0 * std::sin(heading) * 0.05;
        closest = std::min(closest, std::hypot(follower.x - walker.x, follower.z - walker.z));
    }
    return closest;
}

TEST(ScentSensing, TrailFollowerClosesOnTheWalkerOnlyWhenItCanSmell) {
    const double smelled = follow_trail(false, 0.2);
    const double masked = follow_trail(true, 0.2);
    // Measured: 0.37 m smelling, 4.26 m masked.
    EXPECT_LT(smelled, 1.0);
    EXPECT_GT(masked, 3.0);
}

}  // namespace
}  // namespace evolution::sim
