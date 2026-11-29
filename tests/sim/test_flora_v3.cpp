#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <numbers>
#include <numeric>
#include <vector>

#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/optics.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/canopy_gi.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/environment_colors.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/state_digest.h"
#include "evolution/sim_api/evolution_sim.h"
#include "test_fixtures.h"

namespace evolution::sim {
namespace flora_v3_fixture {

namespace bio = biomechanics_v2;
namespace flora = flora_v3;

StateDigest digest_of(const flora::World& w) {
    StateDigestBuilder digest;
    w.append_state_digest(digest);
    return digest.finish();
}

/// A funded woody plant with all foliage in one band.
flora::Plant tree(flora::Id id, int wood, int leaves, int band = 5) {
    flora::Plant p{};
    p.id = id;
    p.lineage = id;
    p.wood = wood;
    p.roots = 1200;
    p.leaf[band] = leaves;
    p.reserve = 20;
    return p;
}

flora::World land(int width, int depth) {
    flora::World w;
    w.reset(width, depth, 1.0, 1729, {});
    for (auto& c : w.cells) c.rain = 900;
    return w;
}

TEST(FloraV3, MorphologyPodIsElevenLockedTexels) {
    static_assert(sizeof(PlantMorphologyV3) == 176);
    static_assert(offsetof(PlantMorphologyV3, leaf_0) == 35 * sizeof(float));
    flora::Plant p = tree(1, 20000, 1300);
    p.flesh = 8;
    p.embryo = flora::kEmbryoLots;
    const auto f = flora::shape(p, 1.0);
    const auto m = flora::express(p, f, 0.4);
    const auto lanes = std::bit_cast<std::array<float, 44>>(m);
    EXPECT_EQ(lanes[0], m.height);
    EXPECT_EQ(lanes[15], 1.0F);  // ripe_count
    EXPECT_EQ(lanes[40], m.leaf_5);
    EXPECT_EQ(m.ripe_count, 1.0F);
    EXPECT_GT(m.fruit_radius, 0.0F);
    EXPECT_GT(m.base_radius, m.tip_radius);
    EXPECT_EQ(m.browse_floor, flora::kLevels[std::min(5, f.top_band)]);
    EXPECT_NEAR(m.leaf_area, 1300.0 / f.lma, 1e-5);
    float bands = 0.0F;
    for (int b = 0; b < flora::kBands; ++b) bands += lanes[35 + b];
    EXPECT_NEAR(bands, m.leaf_area, 1e-5);
}

TEST(FloraV3, ZeroWoodCannotGrowTallOrFruitForFree) {
    flora::Plant p{};
    p.id = 1;
    p.g.lma = 255;
    for (const int leaves : {1, 100, 100000}) {
        p.leaf[0] = leaves;
        const auto f = flora::shape(p, 1.0);
        EXPECT_LT(f.height, 0.481);
        EXPECT_EQ(f.stems, 0);
        EXPECT_EQ(f.disk, 0);
        const auto m = flora::express(p, f, 1.0);
        EXPECT_EQ(m.ripe_count, 0.0F);
        EXPECT_EQ(m.base_radius, 0.0F);
        EXPECT_EQ(m.stem_count, 0.0F);
    }
}

TEST(FloraV3, CornerCrownsConserveAreaAndPhotons) {
    auto w = land(12, 12);
    for (const int s : {0, 1, 26}) w.plants[s] = tree(s + 1, 20000, 1300);
    w.illuminate(2200, true, nullptr);
    flora::Q all = 0;
    for (const int g : w.ground_light) all += g;
    for (const auto& credits : w.photons) {
        for (const int c : credits) all += c;
    }
    EXPECT_EQ(all, 2200 * 144);
    for (const int s : {0, 1, 26}) {
        flora::Layers spatial{};
        for (const auto& e : w.edges) {
            if (e.seat != s) continue;
            const auto& f = w.shapes[s];
            for (int b = 0; b < flora::kBands; ++b) spatial[b] += f.area[b] / f.count + (e.ordinal < f.area[b] % f.count);
        }
        EXPECT_EQ(spatial, w.shapes[s].area);
        EXPECT_GT(w.shapes[s].disk, 0);
    }
}

TEST(FloraV3, CanopyOpticsPreserveReceiverAreaMomentsAndDigest) {
    auto control = land(12, 12);
    control.plants[0] = tree(1, 20000, 1300);
    control.plants[0].g.lma = 191;
    control.plants[1] = tree(2, 0, 40, 6);  // Unsupported leaf area folds into the herb band.
    control.plants[1].g.lma = 64;
    control.publish(nullptr);
    control.open_ledger();
    auto observed = control;
    const auto packet = observed.canopy_optics();
    EXPECT_EQ(digest_of(control), digest_of(observed));
    EXPECT_EQ(packet->commit_tick, 0U);
    EXPECT_EQ(packet->width, 12);
    EXPECT_EQ(packet->depth, 12);
    EXPECT_DOUBLE_EQ(packet->cell_m, 1.0);
    canopy_gi::Bands totals{}, moments{};
    double herbs = 0;
    for (std::size_t i = 0; i < control.cells.size(); ++i) {
        for (int b = 0; b < flora::kBands; ++b) {
            totals[b] += packet->band_lai[i * flora::kBands + b];
            moments[b] += packet->band_lma_moment[i * flora::kBands + b];
        }
        herbs += packet->herb_area[i];
    }
    canopy_gi::Bands expected{}, expected_moments{};
    for (const auto& f : {control.shapes[0], control.shapes[1]}) {
        for (int b = 0; b < flora::kBands; ++b) {
            const auto band = std::min(b, f.top_band);
            expected[band] += f.area[b] / 1024.0F;
            expected_moments[band] += f.area[b] * ((f.lma - 40) / (1024.0F * 200.0F));
        }
    }
    for (int b = 0; b < flora::kBands; ++b) {
        EXPECT_NEAR(totals[b], expected[b], 1e-5);
        EXPECT_NEAR(moments[b], expected_moments[b], 1e-5);
    }
    EXPECT_DOUBLE_EQ(herbs, control.shapes[1].area[6] / 1024.0);
    EXPECT_EQ(observed.canopy_optics(), packet);

    for (int r = 0; r < 8; ++r) {
        control.update(0.8, nullptr);
        observed.update(0.8, nullptr);
        EXPECT_EQ(digest_of(control), digest_of(observed));
        EXPECT_EQ(observed.residual(), flora::Inventory{});
        EXPECT_EQ(observed.canopy_optics()->commit_tick, 1U + r * observed.config.cadence_ticks);
    }
    EXPECT_EQ(packet->commit_tick, 0U);
    EXPECT_NE(observed.canopy_optics(), packet);
}

TEST(FloraV3, CanopyGiMatchesIndependentEnergyIntegralAndDarkensWithDensity) {
    const canopy_gi::Bands lai{0.55F, 0.3F, 0.9F, 0.45F, 1.0F, 0.3F, 0.4F};
    const canopy_gi::Rgb soil{0.105, 0.062, 0.034};
    constexpr double mu = 0.65;
    canopy_gi::Bands moment{}, sparse{}, sparse_moment{};
    for (std::size_t b = 0; b < lai.size(); ++b) {
        moment[b] = lai[b] * (0.1F + 0.1F * b);
        sparse[b] = lai[b] * 0.02F;
        sparse_moment[b] = moment[b] * 0.02F;
    }
    const auto dense = canopy_gi::solve_column(lai, moment, soil, mu);
    const auto thin = canopy_gi::solve_column(sparse, sparse_moment, soil, mu);
    EXPECT_LT(dense.direct_gap, thin.direct_gap);
    EXPECT_LT(dense.ground_sky, thin.ground_sky);
    EXPECT_LT(dense.ground_sky, dense.mid_sky);
    const double green = dense.ground_down[1] - dense.ground_down_uncollided;
    const double thin_green = thin.ground_down[1] - thin.ground_down_uncollided;
    for (int c : {0, 2}) {
        const double other = dense.ground_down[c] - dense.ground_down_uncollided;
        const double thin_other = thin.ground_down[c] - thin.ground_down_uncollided;
        EXPECT_GT(green, other);
        EXPECT_GT(green * thin_other, thin_green * other);
    }

    double max_residual = 0;
    for (int c = 0; c < 3; ++c) {
        // Integrate the differential equations from the solved soil boundary back to the sky.
        // The fourth lane integrates local absorption, independently of the boundary flux.
        const double ground_beam = mu * dense.direct_gap;
        using Flux = std::array<double, 4>;
        Flux state{ground_beam, dense.ground_down[c], dense.ground_up[c],
                   (1 - soil[c]) * (dense.ground_down[c] + ground_beam)};
        for (std::size_t b = 0; b < lai.size(); ++b) {
            if (b == 4) {
                EXPECT_NEAR(state[1], dense.mid_down[c], 1e-8);
            }
            const double x = static_cast<double>(moment[b]) / lai[b];
            const double rho = canopy_gi::Rgb{.095, .23, .065}[c] - canopy_gi::Rgb{.035, .10, .020}[c] * x;
            const double tau = canopy_gi::Rgb{.15, .24, .10}[c] - canopy_gi::Rgb{.085, .135, .065}[c] * x;
            const auto derivative = [&](const Flux& f) -> Flux {
                const auto& [beam, down, up, absorbed] = f;
                const double incident = beam / mu;
                return {incident, std::numbers::sqrt3 * ((1 - tau) * down - rho * up) - tau * incident,
                        std::numbers::sqrt3 * (rho * down - (1 - tau) * up) + rho * incident,
                        (1 - rho - tau) * (incident + std::numbers::sqrt3 * (down + up))};
            };
            constexpr int steps = 128;
            const double step = std::log1p(static_cast<double>(lai[b])) / steps;
            const auto advance = [&](const Flux& slope, double fraction) {
                Flux f = state;
                for (std::size_t j = 0; j < f.size(); ++j) f[j] += slope[j] * step * fraction;
                return f;
            };
            for (int s = 0; s < steps; ++s) {
                const auto k1 = derivative(state);
                const auto k2 = derivative(advance(k1, 0.5));
                const auto k3 = derivative(advance(k2, 0.5));
                const auto k4 = derivative(advance(k3, 1.0));
                for (std::size_t j = 0; j < state.size(); ++j) {
                    state[j] += (k1[j] + 2 * k2[j] + 2 * k3[j] + k4[j]) * step / 6;
                }
            }
        }
        EXPECT_NEAR(state[0], mu, 1e-8);
        EXPECT_NEAR(state[1], 1.0, 1e-8);
        EXPECT_NEAR(state[2], dense.top_up[c], 1e-8);
        max_residual = std::max(max_residual, std::abs(1 + mu - dense.top_up[c] - state[3]));
    }
    RecordProperty("max_energy_residual", max_residual);
    EXPECT_LT(max_residual, 1e-6);
}

TEST(FloraV3, CanopyGridClipsOddFootprintAndGatesNightBeam) {
    sim_api::CanopyOpticalSnapshot packet{};
    packet.width = 3;
    packet.depth = 1;
    packet.band_lai.assign(21, 0);
    packet.band_lma_moment.assign(21, 0);
    packet.band_lai[14] = 1;
    const std::array<float, 9> soil{};
    std::array<canopy_gi::Texel, 2> down{}, up{}, mid{};
    canopy_gi::solve_grid(packet, soil, 1, down, up, mid);
    EXPECT_EQ(down[0], (canopy_gi::Texel{0, 0, 0, 1}));
    EXPECT_EQ(mid[1], (canopy_gi::Texel{0, 0, 0, 1}));
    EXPECT_FLOAT_EQ(up[0][3], 1);
    EXPECT_FLOAT_EQ(up[1][3], 0.5F);
    EXPECT_GT(down[1][1], down[1][0]);
    const float daylight_green = down[1][1];
    canopy_gi::solve_grid(packet, soil, 0, down, up, mid);
    EXPECT_FLOAT_EQ(up[0][3], 0);
    EXPECT_FLOAT_EQ(up[1][3], 0);
    EXPECT_LT(down[1][1], daylight_green);
}

TEST(FloraV3, CanopyGridFullSizeBenchmarkMatchesSerial) {
    constexpr int width = 160;
    constexpr std::size_t cells = width * width;
    sim_api::CanopyOpticalSnapshot packet{};
    packet.width = packet.depth = width;
    packet.band_lai.resize(cells * flora::kBands);
    packet.band_lma_moment.resize(packet.band_lai.size());
    for (std::size_t i = 0; i < packet.band_lai.size(); ++i) {
        packet.band_lai[i] = static_cast<float>(1 + i % 319) * 0.002F;
        packet.band_lma_moment[i] = packet.band_lai[i] * static_cast<float>(i % 101) * 0.01F;
    }
    const std::vector<float> soil(cells * 3, 0.1F);
    const auto pages = [] { return std::vector<canopy_gi::Texel>(cells / 4); };
    auto down = pages(), up = pages(), mid = pages();
    auto serial_down = pages(), serial_up = pages(), serial_mid = pages();
    constexpr double mu = 83.0 / 128;
    canopy_gi::solve_grid(packet, soil, mu, serial_down, serial_up, serial_mid);
    JobSystem jobs;
    canopy_gi::solve_grid(packet, soil, mu, down, up, mid, &jobs);
    std::array<double, 41> timings{};
    for (auto& ms : timings) {
        const auto begin = std::chrono::steady_clock::now();
        canopy_gi::solve_grid(packet, soil, mu, down, up, mid, &jobs);
        ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
    }
    EXPECT_EQ(down, serial_down);
    EXPECT_EQ(up, serial_up);
    EXPECT_EQ(mid, serial_mid);
    std::sort(timings.begin(), timings.end());
    RecordProperty("grid_p50_ms", timings[20]);
    RecordProperty("grid_p95_ms", timings[38]);
    RecordProperty("grid_workers", jobs.worker_count());
}

// The 60 s acceptance microcosm: 24 x 24 m of land, 120 half-second commits, opening inventory
// pre-funded, independent 1- and 4-worker runs compared after every commit.
TEST(FloraV3, MicrocosmClosesEveryRoundAndMatchesAcrossWorkers) {
    std::vector<StateDigest> traces[2];
    for (const int k : {0, 1}) {
        JobSystemConfig config{};
        config.worker_count = k == 0 ? 0 : 4;
        JobSystem jobs(config);
        auto w = land(24, 24);
        w.seed_founders();
        // Single and clustered funded trees at a land edge and a corner, two equal competitors.
        for (const int s : {0, 2, 48, 46 * 24 + 1, 2 * (24 * 12 + 12), 2 * (24 * 12 + 12) + 1}) {
            w.plants[s] = tree(100000 + s, 20000, 1300);
        }
        w.plants[2 * (24 * 6 + 6)] = flora::Plant{};
        w.plants[2 * (24 * 6 + 6)].id = 200000;
        w.plants[2 * (24 * 6 + 6)].leaf[0] = 100000;  // zero-wood super-leaf mutant
        w.plants[2 * (24 * 6 + 6)].roots = 50;
        w.publish(&jobs);
        w.open_ledger();
        for (int round = 0; round < 120; ++round) {
            w.update(0.6 + 0.4 * std::cos(round * 0.26), &jobs);
            ASSERT_TRUE(w.balanced()) << "round " << round;
            for (std::size_t s = 0; s < w.plants.size(); ++s) {
                if (w.plants[s].id != 0 && w.plants[s].wood == 0) { ASSERT_LT(w.shapes[s].height, 0.481); }
            }
            traces[k].push_back(digest_of(w));
        }
        EXPECT_GT(w.totals().births, 0);
        EXPECT_GT(w.totals().deaths, 0);
        EXPECT_GT(w.totals().fallen, 0);
    }
    EXPECT_EQ(traces[0], traces[1]);
}

TEST(FloraV3, LastLeafRetiresAndDarkBandSelfPrunes) {
    // One remaining dark-independent high-LMA leaf: base turnover alone retires it within 103 rounds.
    auto w = land(1, 1);
    w.plants[0].id = 1;
    w.plants[0].g.lma = 255;
    w.plants[0].leaf[3] = 1;
    w.open_ledger();
    int rounds = 0;
    w.illuminate(0, true, nullptr);
    while (w.plants[0].id != 0 && w.plants[0].leaf[3] != 0 && rounds < 200) {
        w.local(0);
        ++rounds;
    }
    EXPECT_EQ(rounds, 103);
    EXPECT_EQ(w.plants[0].leaf[3], 0);
    EXPECT_TRUE(w.balanced());

    // A lit crown above its own dark lower band: the shaded band loses paid lots faster.
    auto lit = land(1, 1);
    lit.plants[0] = tree(1, 20000, 1300);
    lit.plants[0].leaf[0] = 600;
    lit.open_ledger();
    lit.illuminate(2200, true, nullptr);
    ASSERT_LT(lit.photons[0][0], lit.plants[0].leaf[0] / 3);
    ASSERT_GE(lit.photons[0][5], lit.plants[0].leaf[5] / 3);
    const int low = lit.plants[0].leaf[0];
    const int high = lit.plants[0].leaf[5];
    lit.local(0);
    EXPECT_GT(static_cast<double>(low - lit.plants[0].leaf[0]) / low,
              static_cast<double>(high - lit.plants[0].leaf[5]) / high);
}

TEST(FloraV3, OralResistanceBrowseFloorAndSplitBites) {
    flora::Plant soft{};
    soft.id = 1;
    soft.leaf = {40, 40, 0, 0, 0, 0, 0};
    flora::Plant tough = soft;
    tough.g.lma = 255;
    flora::Plant thorny = soft;
    thorny.thorn = 40;
    EXPECT_DOUBLE_EQ(flora::leaf_resistance(soft), 38.0);
    EXPECT_GT(flora::leaf_resistance(tough), flora::leaf_resistance(soft));
    EXPECT_GT(flora::leaf_resistance(thorny), flora::leaf_resistance(soft));
    bio::BodyBudgetV2 budget{1850, 0, 0, bio::reference_genome()};
    const auto shape = bio::express(budget);
    EXPECT_LT(bio::oral_rate(shape, budget.allocation, flora::leaf_resistance(tough), true),
              bio::oral_rate(shape, budget.allocation, flora::leaf_resistance(soft), true));

    // Same aggregate tissue and attached prickles for one bite of 20 and four of 5.
    auto w = land(2, 1);
    for (const int s : {0, 2}) {
        w.plants[s] = thorny;
        w.plants[s].id = s + 1;
        w.plants[s].thorn = 13;
    }
    w.illuminate(2200, true, nullptr);
    w.local(0);
    w.local(1);
    w.open_ledger();
    const auto whole = w.commit({.seat = 0, .plant_id = 1, .reach = 1.0, .service = 20}, nullptr);
    flora::BiteQuote split{};
    while (split.leaf < whole.leaf) {
        const flora::BiteRequest request{.seat = 2, .plant_id = 3, .reach = 1.0, .service = 5};
        const auto preview = w.quote(request);
        const auto moved = w.commit(request, nullptr);
        EXPECT_EQ(preview.leaf, moved.leaf);
        EXPECT_EQ(preview.thorn, moved.thorn);
        split.leaf += moved.leaf;
        split.thorn += moved.thorn;
    }
    // Prefix apportionment: the attached prickles depend only on the eaten leaf total.
    ASSERT_EQ(split.leaf, whole.leaf);
    EXPECT_EQ(split.thorn, whole.thorn);
    EXPECT_EQ(whole.thorn, 13 * whole.leaf / 80);
    EXPECT_EQ(w.plants[0].leaf, w.plants[2].leaf);
    EXPECT_EQ(w.plants[0].thorn, w.plants[2].thorn);
    EXPECT_TRUE(w.balanced());

    // Stale and out-of-height requests move nothing.
    EXPECT_EQ(w.commit({.seat = 0, .plant_id = 99, .reach = 1.0, .service = 20}, nullptr).service(), 0);
    auto high = land(1, 1);
    high.plants[0] = tree(7, 20000, 1300);
    high.publish(nullptr);
    high.open_ledger();
    EXPECT_GT(high.morphology[0].browse_floor, 1.0F);
    EXPECT_EQ(high.commit({.seat = 0, .plant_id = 7, .reach = 1.0, .service = 50}, nullptr).service(), 0);
    EXPECT_TRUE(high.balanced());

    // The published floor rises only when the lowest occupied band is exhausted.
    auto herb = land(1, 1);
    herb.plants[0].id = 9;
    herb.plants[0].leaf = {5, 50, 0, 0, 0, 0, 0};
    herb.publish(nullptr);
    herb.open_ledger();
    const float floor = herb.morphology[0].browse_floor;
    herb.commit({.seat = 0, .plant_id = 9, .reach = 0.1, .service = 3}, nullptr);
    EXPECT_EQ(herb.morphology[0].browse_floor, floor);
    herb.commit({.seat = 0, .plant_id = 9, .reach = 0.1, .service = 3}, nullptr);
    EXPECT_GT(herb.morphology[0].browse_floor, floor);
    EXPECT_EQ(herb.totals().browse_raises, 1);
    EXPECT_TRUE(herb.balanced());
}

TEST(FloraV3, FruitIsEarnedMaturityGatedAndCustodyIsExact) {
    for (const int age : {0, 20}) {
        for (const int pulp : {0, 215}) {
            auto w = land(4, 4);
            auto& p = w.plants[0];
            p.id = 1;
            p.age = age;
            p.g.pulp = static_cast<std::uint8_t>(pulp);
            p.roots = 100;
            p.leaf[0] = 150;
            p.reserve = 180;
            w.illuminate(0, true, nullptr);
            w.open_ledger();
            w.local(0);
            EXPECT_TRUE(w.balanced());
            EXPECT_EQ(p.flesh, age != 0 && pulp != 0 ? 8 : 0) << age << ' ' << pulp;
            EXPECT_EQ(p.embryo + w.packets[0].lots, age != 0 ? flora::kEmbryoLots : 0);
            w.publish(nullptr);
            EXPECT_EQ(w.morphology[0].ripe_count, age != 0 && pulp != 0 ? 1.0F : 0.0F);
        }
    }

    // A ripe fruit above a leafless branch: a full gut leaves it intact; a free slot takes pulp
    // and the one funded embryo together.
    auto w = land(3, 3);
    auto& p = w.plants[8];
    p.id = 5;
    p.wood = 30;
    p.roots = 40;
    p.flesh = 8;
    p.embryo = flora::kEmbryoLots;
    w.publish(nullptr);
    w.open_ledger();
    const flora::BiteRequest full{.seat = 8, .plant_id = 5, .reach = 2.0, .service = 60, .gut_slot_free = false};
    EXPECT_EQ(w.quote(full).service(), 0);
    flora::Id handle = 0;
    auto free = full;
    free.gut_slot_free = true;
    const auto moved = w.commit(free, &handle);
    EXPECT_EQ(moved.pulp, 8);
    EXPECT_EQ(moved.embryo, flora::kEmbryoLots);
    EXPECT_EQ(moved.leaf, 0);
    EXPECT_NE(handle & flora::kHandleTag, 0U);
    EXPECT_EQ(p.flesh + p.embryo, 0);
    EXPECT_EQ(w.exported, flora::lot_atoms(8));
    EXPECT_TRUE(w.balanced());
    // Stale, foreign and replayed handles change nothing.
    EXPECT_FALSE(w.drop_packet(handle & ~flora::kHandleTag, 0));
    EXPECT_FALSE(w.drop_packet(handle + 2, 0));
    EXPECT_TRUE(w.drop_packet(handle, 0));
    EXPECT_FALSE(w.drop_packet(handle, 1));
    w.round += 1;
    w.settle();
    w.settle();
    EXPECT_EQ(w.totals().births, 1);
    EXPECT_EQ(w.totals().carried_births, 1);
    EXPECT_EQ(w.plants[0].id, handle & ~flora::kHandleTag);
    EXPECT_TRUE(w.balanced());

    // Three packets into one two-seat vacancy: two seedlings, one embryo to litter.
    auto bank = land(4, 1);
    for (int s = 0; s < 3; ++s) bank.packets[s] = {flora::Id(51 + s), 1, {}, 0, flora::kEmbryoLots, 1, 0, false, true};
    bank.open_ledger();
    bank.settle();
    bank.settle();
    EXPECT_EQ(bank.totals().births, 2);
    EXPECT_EQ(bank.cells[0].litter, flora::kEmbryoLots);
    EXPECT_TRUE(bank.balanced());
    // A reachable ripe fruit engages the contact: its pulp is eaten bite by bite, no leaf is cut, and
    // the embryo goes with the last pulp.
    auto mixed = land(1, 1);
    auto& bush = mixed.plants[0];
    bush.id = 2;
    bush.roots = 40;
    bush.leaf[0] = 20;
    bush.flesh = 8;
    bush.embryo = flora::kEmbryoLots;
    mixed.publish(nullptr);
    mixed.open_ledger();
    const flora::BiteRequest partial{.seat = 0, .plant_id = 2, .reach = 0.3, .service = 5, .gut_slot_free = true};
    const auto bite = mixed.quote(partial);
    EXPECT_EQ(bite.pulp, 5);
    EXPECT_EQ(bite.leaf + bite.embryo, 0);
    EXPECT_EQ(mixed.commit(partial, nullptr).pulp, 5);
    EXPECT_EQ(bush.flesh, 3);
    mixed.publish(nullptr);
    EXPECT_GT(mixed.morphology[0].ripe_count, 0.0F);
    EXPECT_TRUE(mixed.balanced());
    auto ample = partial;
    ample.service = 45;
    const auto fruit = mixed.quote(ample);
    EXPECT_EQ(fruit.pulp, 3);
    EXPECT_EQ(fruit.embryo, flora::kEmbryoLots);
    EXPECT_EQ(fruit.leaf, 0);
    auto gut_full = partial;
    gut_full.gut_slot_free = false;
    EXPECT_EQ(mixed.quote(gut_full).leaf, 5);
}


// A rain strip of the round equations, v = x / (W - 1), rain = 18 + 2450 v^2: the wet end grows
// tall single-stem crowns and closes the ground; the dry, dry-season-limited end stays open.
TEST(FloraV3, RainGradientOpensDryGroundAndGrowsWetWoodland) {
    constexpr int W = 120, D = 8;
    auto w = land(W, D);
    for (int z = 0; z < D; ++z) {
        for (int x = 0; x < W; ++x) {
            const double v = x / double(W - 1);
            w.cells[z * W + x].rain = static_cast<int>(18 + 2450 * v * v);
        }
    }
    w.seed_founders();
    PrimaryProductionConfig production{};
    for (int r = 0; r < 360; ++r) {
        w.update(solar_daylight(production, r * 0.5), nullptr);
        ASSERT_TRUE(w.balanced()) << "round " << r;
    }
    struct Band {
        double light{0.0}, herb{0.0}, area{0.0};
        std::vector<double> heights;
    };
    // v < 0.25 (rain < 171) and v > 0.8 (rain > 1586).
    Band dry, wet;
    for (int z = 0; z < D; ++z) {
        for (int x = 0; x < W; ++x) {
            const double v = x / double(W - 1);
            Band* band = v < 0.25 ? &dry : v > 0.8 ? &wet : nullptr;
            if (band == nullptr) continue;
            band->light += w.irradiance[z * W + x];
            for (int k = 0; k < flora::kSlots; ++k) {
                const int s = flora::kSlots * (z * W + x) + k;
                const auto& p = w.plants[s];
                if (p.id == 0) continue;
                const double area = flora::leaf_lots(p) / double(w.shapes[s].lma);
                band->area += area;
                band->herb += p.wood == 0 ? area : 0.0;
                band->heights.push_back(w.shapes[s].height);
            }
        }
    }
    const auto p95 = [](std::vector<double> h) {
        std::sort(h.begin(), h.end());
        return h.empty() ? 0.0 : h[(h.size() - 1) * 95 / 100];
    };
    const double dry_cells = 0.25 * W * D, wet_cells = 0.2 * W * D;
    EXPECT_GT(dry.light / dry_cells, 0.5);
    EXPECT_LT(wet.light / wet_cells, 0.15);
    EXPECT_GT(p95(wet.heights), 4.5);
    EXPECT_LT(p95(dry.heights), 4.0);
    EXPECT_GT(dry.herb / dry.area, wet.herb / wet.area);
}

// product_viewer: the moisture index ranks land by height, so uplands sit in the dry-season-
// limited regime and the lowest forest and wetland in the tall-woodland regime. Littoral beds and
// cove mats are saturated water cells outside that ranking, so the regimes are measured on dry land.
TEST(FloraV3, ProductViewerRainSpansUplandMeadowToValleyWoodland) {
    ScenarioRequest request{.scenario_name = "product_viewer"};
    request.raw_overrides.push_back({"EVOL_FLORA_V3", "1", "test"});
    const auto scenario = resolve_scenario(request).scenario;
    SimulationApp app(SimulationConfig{});
    genetics::GenomeStorage genomes;
    setup_scenario(app, genomes, scenario);
    const auto& grid = *app.registry().ctx().get<FloraV3View>().world;
    std::size_t land = 0, dry = 0, wet = 0;
    std::size_t littoral = 0, cove = 0;
    for (const auto& c : grid.cells) {
        if (c.open_water) continue;
        if (c.water_depth > 0.0) {
            EXPECT_EQ(c.wetness, 1.0);
            ++(flora::floating_mat(c) ? cove : littoral);
            continue;
        }
        ++land;
        EXPECT_GE(c.wetness, 0.0);
        EXPECT_LE(c.wetness, 1.0);
        const double law = 18 + 2450 * c.wetness * c.wetness;
        EXPECT_GE(c.rain, static_cast<int>(law));
        EXPECT_LE(c.rain, static_cast<int>(law + 15));
        dry += c.rain < 200 ? 1 : 0;
        wet += c.rain > 1100 ? 1 : 0;
    }
    ASSERT_GT(land, 0U);
    const double dry_share = static_cast<double>(dry) / static_cast<double>(land);
    const double wet_share = static_cast<double>(wet) / static_cast<double>(land);
    EXPECT_GT(dry_share, 0.30);
    EXPECT_LT(dry_share, 0.55);
    EXPECT_GT(wet_share, 0.15);
    EXPECT_GT(littoral, 0U);
    // Coves only form near shore and never deeper than kMaxFloatingMatDepth.
    for (const auto& c : grid.cells) {
        if (flora::floating_mat(c)) {
            EXPECT_LE(c.water_depth, flora::kMaxFloatingMatDepth);
        }
        if (c.water_depth > flora::kMaxFloatingMatDepth) {
            EXPECT_TRUE(c.open_water);
        }
    }
    std::printf("[flora-v3] product_viewer land=%zu littoral=%zu cove=%zu\n", land, littoral, cove);
}

struct MouthFixture {
    test::SimulationFixture fixture;
    flora::World grid;
    CarcassField ledger;
    entt::entity actor{entt::null};

    explicit MouthFixture(int grams = 1850) {
        auto& registry = fixture.app().registry();
        auto tuning = std::make_unique<EvolutionTuning>();
        tuning->flora_v3 = true;
        fixture.app().world().set_evolution_tuning(std::move(tuning));
        const auto genome = fixture.storage().create_random(19);
        actor = fixture.spawn_herbivore({1.5, 0.0, 1.5}, genome);
        auto& body = registry.get<BiomechanicsV2>(actor);
        body.budget.grams = grams;
        body.budget.allocation = bio::reference_genome();
        body.budget.charge_uJ = bio::capacity(body.budget.grams, body.budget.allocation) / 2;
        refresh_biomechanics(registry, actor, body, 1.0);
        registry.get<DietComponent>(actor).type = DietType::Herbivore;
        registry.get<FeedingIntent>(actor).request_eat = true;
        grid = land(3, 3);
        registry.ctx().insert_or_assign(FloraV3View{&grid});
        ledger.initialize_v2(registry);
        registry.ctx().insert_or_assign(&ledger);
    }
    void feed(int ticks) {
        auto& registry = fixture.app().registry();
        DerivedStateRefreshSystem refresh;
        FeedingSystem feeding;
        SimulationContext context(registry, 1.0 / 60.0, 0.0, 0, FramePhase::ResolveEcology, nullptr,
                                  &fixture.app().world());
        refresh.tick(context);
        for (int tick = 0; tick < ticks; ++tick) feeding.tick(context);
    }
    /// Re-books the opening for a scripted change, keeping the exports already on the body ledger.
    void reopen() {
        const auto exported = grid.exported;
        grid.open_ledger();
        grid.exported = exported;
        for (int j = 0; j < 4; ++j) grid.opening[j] += exported[j];
    }
    void expect_closed() {
        auto& registry = fixture.app().registry();
        EXPECT_TRUE(grid.balanced());
        EXPECT_EQ(ledger.forage_g, grid.exported[flora::kC] / 4);
        EXPECT_EQ(ledger.forage_uJ, grid.exported[flora::kEnergy] * (bio::plant_energy / 4));
        EXPECT_EQ(ledger.balance(registry).grams, 0);
        EXPECT_EQ(ledger.balance(registry).energy_uJ, 0);
    }
};

TEST(FloraV3, MouthBrowsesThroughBodyLedgerAndCarriesFundedEmbryo) {
    MouthFixture m;
    auto& registry = m.fixture.app().registry();
    auto& body = registry.get<BiomechanicsV2>(m.actor);
    // A soft low herb under the mouth.
    auto& herb = m.grid.plants[8];
    herb.id = 3;
    herb.roots = 20;
    herb.leaf[0] = 30;
    m.grid.publish(nullptr);
    m.grid.open_ledger();
    const auto heat = body.heat_uJ;
    m.feed(240);
    EXPECT_LT(flora::leaf_lots(herb), 30);
    EXPECT_GT(body.heat_uJ, heat);
    m.expect_closed();

    // No charge: no transfer.
    const auto before = m.grid.exported;
    const auto charge = body.budget.charge_uJ;
    body.budget.charge_uJ = 0;
    m.feed(120);
    EXPECT_EQ(m.grid.exported, before);
    body.budget.charge_uJ = charge;

    // A ripe fruit above a leafless branch goes into the gut as a handle to the funded packet.
    herb = flora::Plant{};
    herb.id = 4;
    herb.roots = 20;
    herb.flesh = 8;
    herb.embryo = flora::kEmbryoLots;
    m.grid.publish(nullptr);
    m.reopen();
    m.feed(1200);
    auto& gut = registry.get<GutSeedComponent>(m.actor);
    ASSERT_EQ(gut.count, 1);
    EXPECT_NE(gut.packets[0].flora_packet_id & flora::kHandleTag, 0U);
    EXPECT_EQ(herb.flesh + herb.embryo, 0);
    EXPECT_EQ(m.grid.packets[8].lots, flora::kEmbryoLots);
    m.expect_closed();

    // Expiry deposits the packet at the carrier exactly once.
    SeedDispersalSystem dispersal{};
    SimulationContext later(registry, 1.0 / 60.0, 0.0, gut.packets[0].release_tick, FramePhase::ResolveWorld,
                            nullptr, &m.fixture.app().world());
    const auto handle = gut.packets[0].flora_packet_id;
    dispersal.tick(later);
    EXPECT_EQ(gut.count, 0);
    EXPECT_EQ(m.grid.packets[8].due, m.grid.round + 1);
    EXPECT_FALSE(m.grid.drop_packet(handle, 0));
    m.expect_closed();
}

// Swallowed leaf grams stay in the gut as carried mass: each one adds 1 g to the inertial body
// without adding tissue to wound or heal. Leaves join at rest, so a moving browser keeps its planar
// and yaw momentum and books the inelastic kinetic loss as heat; a browser at rest stays at rest.
TEST(FloraV3, SwallowedPlantGramsHaveMechanicalMass) {
    for (const double speed : {0.0, 0.5}) {
        MouthFixture fixture;
        auto& registry = fixture.fixture.app().registry();
        auto& body = registry.get<BiomechanicsV2>(fixture.actor);
        auto& kinematics = registry.get<KinematicsComponent>(fixture.actor);
        auto& herb = fixture.grid.plants[8];
        herb.id = 3;
        herb.roots = 20;
        herb.leaf[0] = 30;
        fixture.grid.publish(nullptr);
        fixture.grid.open_ledger();
        kinematics.linear_velocity = {0.6 * speed, 0.0, -0.8 * speed};
        body.yaw_rate = speed;
        body.kinetic_uJ = bio::kinetic(body.shape, {.vx = 0.6 * speed, .vy = -0.8 * speed, .omega = speed});
        fixture.ledger.opening_uJ += body.kinetic_uJ;
        const auto initial_health_capacity = registry.get<HealthComponent>(fixture.actor).max_health;
        const double initial_mass = body.shape.kg, initial_inertia = body.shape.inertia;
        const auto initial_kinetic = body.kinetic_uJ;
        const int initial_food = body.food_g;
        fixture.feed(3600);
        const int swallowed = body.food_g - initial_food;
        ASSERT_GT(swallowed, 0);
        EXPECT_EQ(swallowed, 30 - herb.leaf[0]);
        EXPECT_NEAR(body.shape.kg, initial_mass + 0.001 * swallowed, 1e-12);
        EXPECT_NEAR(kinematics.inverse_mass, 1.0 / body.shape.kg, 1e-12);
        EXPECT_DOUBLE_EQ(registry.get<HealthComponent>(fixture.actor).max_health, initial_health_capacity);
        const auto& v = kinematics.linear_velocity;
        EXPECT_NEAR(body.shape.kg * v.x, initial_mass * 0.6 * speed, 1e-12);
        EXPECT_NEAR(body.shape.kg * v.z, initial_mass * -0.8 * speed, 1e-12);
        EXPECT_NEAR(body.shape.inertia * body.yaw_rate, initial_inertia * speed, 1e-12);
        EXPECT_EQ(body.kinetic_uJ, bio::kinetic(body.shape, {.vx = v.x, .vy = v.z, .omega = body.yaw_rate}));
        if (speed == 0.0) {
            EXPECT_EQ(v.x, 0.0);
            EXPECT_EQ(v.z, 0.0);
            EXPECT_EQ(body.yaw_rate, 0.0);
            EXPECT_EQ(body.kinetic_uJ, 0);
        } else {
            EXPECT_LT(body.kinetic_uJ, initial_kinetic);
        }
        fixture.expect_closed();
    }
}

// Rearing and the leg-spring jump push on the ground. A legged founder floating over a 0.90 m
// littoral bed reaches only its standing mouth height above its waterline lift: the 0.55 m band,
// not the 1.20 m reed band its grounded reach plus the lift would meet. On a dry woody shrub the
// same body, standing on the ground, still rears to the 0.55 m band above its standing mouth.
TEST(FloraV3, AfloatLeggedBrowserReachesOnlyItsUnsupportedMouthHeight) {
    for (int band : {2, 3}) {
        MouthFixture fixture(1850);
        auto& registry = fixture.fixture.app().registry();
        auto& body = registry.get<BiomechanicsV2>(fixture.actor);
        auto& plan = body.plan;
        plan.segment_count = 2;
        plan.segments.fill({.29f, .21f, true, .48f, .07f});
        plan.neck_length = .42f;
        plan.tail_length = .32f;
        plan.armour = .65f;
        plan.mouth = .78f;
        body.has_plan = true;
        refresh_biomechanics(registry, fixture.actor, body, 1.0);
        auto& cell = fixture.grid.cells[4];
        cell.water_depth = 0.90;
        auto& herb = fixture.grid.plants[8];
        herb.id = 9;
        herb.roots = 30;
        herb.leaf[band] = 160;
        fixture.grid.publish(nullptr);
        fixture.grid.open_ledger();
        ASSERT_FLOAT_EQ(fixture.grid.morphology[8].browse_floor, flora::kLevels[band]);
        const auto& g = body.geometry;
        const double clearance = g.hip_m + 0.5 * g.trunk_width_m;
        const double lift = cell.water_depth - std::max(0.02, g.hip_m + 0.85 * g.trunk_width_m);
        ASSERT_GT(lift, kGroundContactTolerance);
        const auto* terrain = fixture.fixture.app().world().terrain();
        const double bed = terrain != nullptr ? terrain->height(1.5, 1.5) : 0.0;
        registry.get<TransformComponent>(fixture.actor).position = {1.5, bed + lift + clearance, 1.5};
        const double passive = lift + bio::standing_reach_m(g);
        ASSERT_GT(passive, flora::kLevels[2]);
        ASSERT_LT(passive, flora::kLevels[3]);
        ASSERT_GT(lift + g.reach_height_m, flora::kLevels[3]);
        fixture.feed(3600);
        if (band == 2) EXPECT_GT(fixture.ledger.forage_g, 0);
        else EXPECT_EQ(fixture.ledger.forage_g, 0);
        fixture.expect_closed();
    }

    MouthFixture dry(1850);
    auto& registry = dry.fixture.app().registry();
    auto& body = registry.get<BiomechanicsV2>(dry.actor);
    body.plan.segment_count = 2;
    body.plan.segments.fill({.29f, .21f, true, .48f, .07f});
    body.plan.neck_length = .42f;
    body.plan.tail_length = .32f;
    body.plan.armour = .65f;
    body.plan.mouth = .78f;
    body.has_plan = true;
    refresh_biomechanics(registry, dry.actor, body, 1.0);
    auto& shrub = dry.grid.plants[8];
    shrub.id = 10;
    shrub.roots = 30;
    shrub.wood = 10;
    shrub.leaf[2] = 160;
    dry.grid.publish(nullptr);
    dry.grid.open_ledger();
    ASSERT_FLOAT_EQ(dry.grid.morphology[8].browse_floor, flora::kLevels[2]);
    ASSERT_LT(bio::standing_reach_m(body.geometry), flora::kLevels[2]);
    ASSERT_GE(body.geometry.reach_height_m, flora::kLevels[2]);
    dry.feed(3600);
    EXPECT_GT(dry.ledger.forage_g, 0);
    dry.expect_closed();
}


// The funded mouth landmark sets the browse band: a long-legged, long-necked 2.5 kg plan reaches
// shrub fruit at 0.55 m that a short plan of the same mass does not; the crown fruit of a tall
// tree stays out of reach on the branch.
TEST(FloraV3, PhysicalReachEatsShrubFruitNotTreeCrownFruit) {
    const auto plan = [](std::uint8_t segments, float girth, float leg, float leg_t, float neck) {
        genetics::BodyPlanGenes p{};
        p.segment_count = segments;
        p.segments.fill({0.30f, girth, true, leg, leg_t});
        p.neck_length = neck;
        p.tail_length = 0.1f;
        p.armour = 0.3f;
        p.mouth = 0.6f;
        return p;
    };
    for (const bool tall : {true, false}) {
        MouthFixture m(2500);
        auto& registry = m.fixture.app().registry();
        auto& body = registry.get<BiomechanicsV2>(m.actor);
        body.plan = tall ? plan(1, 0.15f, 1.2f, 0.10f, 0.8f) : plan(2, 0.35f, 0.10f, 0.05f, 0.0f);
        refresh_biomechanics(registry, m.actor, body, 1.0);
        auto& shrub = m.grid.plants[8];
        shrub.id = 6;
        shrub.wood = 10;
        shrub.roots = 40;
        shrub.flesh = 8;
        shrub.embryo = flora::kEmbryoLots;
        m.grid.publish(nullptr);
        const float fruit_height = m.grid.morphology[8].fruit_height;
        ASSERT_EQ(fruit_height, flora::kLevels[2]);
        EXPECT_EQ(body.geometry.reach_height_m >= fruit_height, tall);
        m.grid.open_ledger();
        m.feed(1200);
        const auto& gut = registry.get<GutSeedComponent>(m.actor);
        ASSERT_EQ(gut.count, tall ? 1 : 0);
        EXPECT_EQ(shrub.flesh + shrub.embryo, tall ? 0 : 8 + flora::kEmbryoLots);
        EXPECT_EQ(m.grid.totals().swallowed, tall ? 1 : 0);
        m.expect_closed();
    }

    // A 5 m crown fruit: nothing is eaten from the branch.
    MouthFixture t(5000);
    t.grid.plants[8] = tree(7, 20000, 0);
    t.grid.plants[8].flesh = 8;
    t.grid.plants[8].embryo = flora::kEmbryoLots;
    t.grid.publish(nullptr);
    ASSERT_GE(t.grid.morphology[8].fruit_height, 5.0F);
    t.grid.open_ledger();
    t.feed(600);
    EXPECT_EQ(t.fixture.app().registry().get<GutSeedComponent>(t.actor).count, 0);
    EXPECT_EQ(t.grid.plants[8].flesh, 8);
    t.expect_closed();
}

// An uneaten fleshy fruit falls from a tall crown and lies intact on its landing cell for
// kFallenRounds: a ground mouth takes the pulp and the same funded embryo handle, and uneaten
// pulp rots to the landing cell's litter while the embryo settles.
TEST(FloraV3, FallenTreeFruitIsEatenWithExactCustodyOrRotsToLitter) {
    for (const bool eat : {true, false}) {
        auto w = land(3, 3);
        auto& p = w.plants[8];
        p = tree(9, 20000, 1300);
        p.flesh = 8;
        p.embryo = flora::kEmbryoLots;
        p.ripe_age = flora::kRipeRounds - 1;
        w.publish(nullptr);
        ASSERT_GT(w.shapes[8].height, 5.0);
        w.open_ledger();
        w.illuminate(0, true, nullptr);
        w.local(4);
        const auto& pack = w.packets[8];
        ASSERT_EQ(pack.lots, flora::kEmbryoLots);
        EXPECT_EQ(pack.pulp, 8);
        EXPECT_EQ(pack.due, w.round + 1 + flora::kFallenRounds);
        EXPECT_EQ(p.flesh + p.embryo, 0);
        EXPECT_EQ(w.totals().fallen, 1);
        EXPECT_TRUE(w.balanced());
        const int landing = pack.destination;
        const auto litter = w.cells[landing].litter;
        const flora::BiteRequest ground{.seat = 8, .plant_id = pack.id, .reach = 0.06, .service = 40,
                                        .gut_slot_free = true, .fallen = true};
        auto stale = ground;
        stale.plant_id = p.id;
        EXPECT_EQ(w.quote(stale).service(), 0);
        // A bite short of the pulp leaves the rest, embryo included, on the ground.
        auto hungry = ground;
        hungry.service = 5;
        EXPECT_EQ(w.commit(hungry, nullptr).pulp, 5);
        EXPECT_EQ(w.packets[8].pulp, 3);
        EXPECT_EQ(w.packets[8].due, w.round + 1 + flora::kFallenRounds);
        EXPECT_TRUE(w.balanced());
        auto low = ground;
        low.reach = 0.04;
        EXPECT_EQ(w.quote(low).service(), 0);
        if (eat) {
            flora::Id handle = 0;
            const auto moved = w.commit(ground, &handle);
            EXPECT_EQ(moved.pulp, 3);
            EXPECT_EQ(moved.embryo, flora::kEmbryoLots);
            EXPECT_EQ(handle, flora::kHandleTag | pack.id);
            EXPECT_EQ(w.packets[8].pulp, 0);
            EXPECT_EQ(w.exported, flora::lot_atoms(8));
            EXPECT_EQ(w.quote(ground).service(), 0);
            EXPECT_EQ(w.totals().fallen_swallowed, 1);
            EXPECT_TRUE(w.balanced());
            EXPECT_TRUE(w.drop_packet(handle, 0));
            EXPECT_FALSE(w.drop_packet(handle, 0));
        }
        for (int r = 0; r <= flora::kFallenRounds; ++r) {
            ++w.round;
            w.settle();
            EXPECT_TRUE(w.balanced());
        }
        EXPECT_EQ(w.packets[8].lots, 0);
        EXPECT_EQ(w.totals().births, 1);
        EXPECT_EQ(w.totals().carried_births, eat ? 1 : 0);
        EXPECT_EQ(w.cells[landing].litter, litter + (eat ? 0 : 3));
    }
}

// The same fallen fruit through the body ledger: grams and microjoules close exactly.
TEST(FloraV3, MouthEatsFallenFruitThroughBodyLedger) {
    MouthFixture m;
    auto& registry = m.fixture.app().registry();
    // Fallen from a seat of the corner cell onto the cell under the mouth.
    m.grid.packets[0] = {77, 1, {}, 4, flora::kEmbryoLots, 1, m.grid.round + 1 + flora::kFallenRounds, false, true, 8};
    m.grid.publish(nullptr);
    m.grid.open_ledger();
    m.feed(1200);
    const auto& gut = registry.get<GutSeedComponent>(m.actor);
    ASSERT_EQ(gut.count, 1);
    EXPECT_EQ(gut.packets[0].flora_packet_id, flora::kHandleTag | 77);
    EXPECT_EQ(m.grid.packets[0].pulp, 0);
    EXPECT_EQ(m.grid.packets[0].due, flora::kInGut);
    EXPECT_EQ(m.grid.exported, flora::lot_atoms(8));
    m.expect_closed();
}

TEST(FloraV3, LowEyeSeesThroughClearUnderstoreyTallEyeSeesCrown) {
    entt::registry registry;
    SimulationWorld world(registry);
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->flora_v3 = true;
    world.set_evolution_tuning(std::move(tuning));
    auto grid = land(8, 3);
    registry.ctx().insert_or_assign(FloraV3View{&grid});
    // A tall single-stem tree at (2.5, 1.5) with all foliage in the 5 m band.
    grid.plants[2 * (8 + 2)] = tree(1, 20000, 1300);
    grid.publish(nullptr);
    const auto& crown = grid.morphology[2 * (8 + 2)];
    ASSERT_GT(crown.crown_radius, 1.5F);
    ASSERT_EQ(crown.browse_floor, 5.0F);

    const auto eye = registry.create();
    auto& transform = registry.emplace<TransformComponent>(eye, TransformComponent{Vec3{0.5, 0.0, 2.5}});
    registry.emplace<HeadingComponent>(eye, HeadingComponent{.forward = Vec3{1.0, 0.0, 0.0}});
    registry.emplace<VisionComponent>(eye, VisionComponent{.fov_degrees = 1, .num_rays = 1, .max_range = 6.0});
    registry.emplace<MetabolismComponent>(eye);
    auto& retina = registry.emplace<RawOpticsComponent>(eye);
    auto& body = registry.emplace<BiomechanicsV2>(eye);
    body.budget = {1850, 32, 0, bio::reference_genome()};
    body.shape = bio::express(body.budget);
    VisionSystem vision;
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
    const auto look = [&](double y, double z) {
        transform.position = Vec3{0.5, y, z};
        retina.previous_ray_count = 0;
        body.budget.charge_uJ = 32;
        vision.tick(context);
        EXPECT_EQ(retina.previous_ray_count, 1);
        return retina.retina[0];
    };
    // Eye 0.3 m above ground, 1 m beside the trunk line, beneath the crown: the ray ends on ground.
    const auto low = look(0.0, 2.5);
    const int end = grid.cell_at(0.5 + 6.0, 2.5);
    auto ground = soil_color(grid.cells[end].litter);
    for (double& band : ground) band *= grid.irradiance[end];
    EXPECT_NEAR(low[0], ground[0], 1e-6);
    EXPECT_GT(std::abs(low[0] - crown.leaf_r), 0.1);
    // Eye at the 5 m band: the crown material.
    const auto high = look(5.0 - 0.3, 2.5);
    EXPECT_NEAR(high[0], crown.leaf_r, 1e-6);
    EXPECT_NEAR(high[1], crown.leaf_g, 1e-6);
    EXPECT_NEAR(high[2], crown.leaf_b, 1e-6);
    // The same low eye on the trunk line meets the funded stem.
    const auto trunk = look(0.0, 1.5);
    EXPECT_NEAR(trunk[0], crown.bark_r, 1e-6);
    EXPECT_NEAR(trunk[1], crown.bark_g, 1e-6);
}

TEST(FloraV3, ProductViewerReplayFloraV3AllPillars) {
    const auto scenario = resolve_scenario(ScenarioRequest{.scenario_name = "product_viewer"}).scenario;
    std::vector<NamedStateDigest> baseline;
    for (const std::uint32_t workers : {1U, 4U}) {
        SimulationConfig config{};
        config.jobs.worker_count = workers;
        SimulationApp app(config);
        genetics::GenomeStorage genomes;
        setup_scenario(app, genomes, scenario);
        auto& registry = app.registry();
        const auto* flora = registry.ctx().get<FloraV3View>().world;
        ASSERT_NE(flora, nullptr);
        if (workers == 4) {
            ASSERT_TRUE(flora->canopy_optics());  // Compare full replay with the projection active.
        }
        app.run_for_steps(1800);
        EXPECT_EQ(flora->residual(), flora::Inventory{});
        EXPECT_TRUE(flora->balanced());
        const auto* carcasses = registry.ctx().get<CarcassField*>();
        EXPECT_EQ(carcasses->balance(registry).grams, 0);
        EXPECT_EQ(carcasses->balance(registry).energy_uJ, 0);
        EXPECT_EQ(carcasses->forage_g, flora->exported[flora::kC] / 4);
        EXPECT_GT(carcasses->forage_g, 0);
        EXPECT_GT(flora->totals().births, 0);
        auto digest = digest_registry_state(registry);
        for (const auto& part : {digest_live_ai_state(registry, app.ai_state()), digest_environment_state(app.world()),
                                 digest_world_control_state(app.world()), app.scheduler().state_digests()})
            digest.insert(digest.end(), part.begin(), part.end());
        if (workers == 1) baseline = std::move(digest);
        else EXPECT_EQ(digest, baseline);
    }
}

TEST(FloraV3, SnapshotRowsMatchLedgerAndObserversChangeNothing) {
    std::vector<std::uint32_t> finals[2];
    for (const bool observe : {false, true}) {
        sim_api::SimConfig config{};
        config.scenario_name = "product_viewer";
        config.serial_jobs = true;
        config.telemetry_enabled = false;
        config.raw_overrides.push_back({"EVOL_FLORA_V3", "1", "test"});
        sim_api::EvolutionSim sim(config);
        std::uint64_t previous_commit = 0;
        for (int step = 0; step < 4; ++step) {
            sim.tick_n(31);
            const auto snapshot = sim.build_world_snapshot({.include_landscape = observe});
            ASSERT_FALSE(snapshot.flora_v3_plants.empty());
            if (!observe) {
                EXPECT_FALSE(snapshot.canopy_optics);
                continue;
            }
            EXPECT_EQ(snapshot.landscape.width, 160);
            ASSERT_TRUE(snapshot.canopy_optics);
            const auto& optics = *snapshot.canopy_optics;
            const auto cells = static_cast<std::size_t>(optics.width) * optics.depth;
            EXPECT_EQ(optics.band_lai.size(), cells * 7);
            EXPECT_EQ(optics.band_lma_moment.size(), cells * 7);
            EXPECT_EQ(optics.herb_area.size(), cells);
            EXPECT_LE(optics.commit_tick, snapshot.tick_count);
            EXPECT_GT(optics.commit_tick, previous_commit);
            previous_commit = optics.commit_tick;
            for (const auto& row : snapshot.flora_v3_plants) {
                ASSERT_NE(row.id & sim_api::kFloraV3IdBit, 0U);
                const auto& m = row.morphology;
                const float bands = m.leaf_0 + m.leaf_1 + m.leaf_2 + m.leaf_3 + m.leaf_4 + m.leaf_5 + m.leaf_6;
                ASSERT_NEAR(bands, m.leaf_area, 1e-3F * std::max(1.0F, m.leaf_area));
                if (m.ripe_count == 0.0F) { ASSERT_EQ(m.fruit_radius, 0.0F); }
            }
        }
        // Final committed rows and bodies, bit for bit.
        const auto snapshot = sim.build_world_snapshot({.include_landscape = observe});
        auto& out = finals[observe ? 1 : 0];
        for (const auto& row : snapshot.flora_v3_plants) {
            out.push_back(static_cast<std::uint32_t>(row.id));
            for (const auto lane : std::bit_cast<std::array<std::uint32_t, 44>>(row.morphology)) out.push_back(lane);
        }
        for (const auto& creature : snapshot.creatures) {
            out.push_back(static_cast<std::uint32_t>(creature.id));
            out.push_back(std::bit_cast<std::uint32_t>(static_cast<float>(creature.position.x)));
            out.push_back(std::bit_cast<std::uint32_t>(static_cast<float>(creature.position.z)));
        }
    }
    EXPECT_FALSE(finals[0].empty());
    EXPECT_EQ(finals[0], finals[1]);
}

// Shallow littoral cells (0 < water_depth <= kMaxAquaticRootDepth) grow buoyant emergent reeds
// with exact (0,0,0,0) CNWE conservation under Beer-Lambert attenuation and anoxic wood turnover,
// while deeper water stays unrootable and a buoyant legless swimmer floating at the waterline
// browses emergent reed foliage and records aquatic_energy.
TEST(FloraV3, ShallowWaterGrowsEmergentReedsConservesCNWEAndSwimmerBrowsesThem) {
    // 1. Mixed dry / shallow-water / deep-water strip over 40 rounds: exact CNWE conservation,
    // emergent reed height above waterline, and woody turnover in anoxic submerged sediment.
    flora::World w;
    w.reset(6, 1, 1.0, 4242, {});
    for (int x = 0; x < 6; ++x) {
        auto& c = w.cells[x];
        c.wetness = 1.0;
        c.rain = 2468;
        if (x >= 2 && x <= 3) c.water_depth = 0.65;
        if (x >= 4) {
            c.water_depth = 1.60;
            c.open_water = true;
        }
    }
    // Cell 2: herbaceous reed genome (cambium=0 -> wood=0); Cell 3: woody genome (cambium=240).
    flora::Plant reed{};
    reed.id = 1;
    reed.lineage = 1;
    reed.g = flora::Genome{.lma = 40, .cambium = 0, .branching = 0, .basal = 220, .dissection = 0, .pulp = 0, .prickle = 0};
    reed.leaf[0] = 24;
    reed.roots = 20;
    reed.reserve = 12;
    w.plants[2 * flora::kSlots] = reed;

    flora::Plant woody{};
    woody.id = 2;
    woody.lineage = 2;
    woody.g = flora::Genome{.lma = 120, .cambium = 240, .branching = 128, .basal = 30, .dissection = 0, .pulp = 0, .prickle = 0};
    woody.leaf[0] = 24;
    woody.wood = 80;
    woody.roots = 20;
    woody.reserve = 12;
    w.plants[3 * flora::kSlots] = woody;

    w.publish(nullptr);
    w.open_ledger();
    for (int r = 0; r < 40; ++r) {
        w.update(1.0, nullptr);
        ASSERT_TRUE(w.balanced()) << "round=" << r;
        const auto res = w.residual();
        EXPECT_EQ(res, (flora::Inventory{0, 0, 0, 0}));
    }
    const auto& final_reed = w.plants[2 * flora::kSlots];
    const auto& final_woody = w.plants[3 * flora::kSlots];
    EXPECT_GT(flora::living(final_reed), 80);
    EXPECT_GT(w.morphology[2 * flora::kSlots].height, 0.65F);  // emerges above the 0.65 m waterline
    EXPECT_LT(final_woody.wood, 80);  // anoxic submerged sediment erodes woody stems
    EXPECT_EQ(w.plants[4 * flora::kSlots].id, 0U);  // deep open_water stays unrootable
    EXPECT_EQ(w.plants[5 * flora::kSlots].id, 0U);

    // 2. Buoyant legless swimmer floating at 0.65 m waterline browses an emergent 0.55 m reed leaf
    // that it could never reach on dry land (base reach < 0.15 m), recording aquatic_energy > 0.
    MouthFixture m(1850);
    auto& registry = m.fixture.app().registry();
    auto& body = registry.get<BiomechanicsV2>(m.actor);
    genetics::BodyPlanGenes eel{};
    eel.segment_count = 6;
    eel.segments.fill({0.25f, 0.14f, false, 0.0f, 0.0f});
    eel.neck_length = 0.0f;
    eel.tail_length = 0.7f;
    eel.armour = 0.0f;
    eel.mouth = 0.6f;
    body.plan = eel;
    refresh_biomechanics(registry, m.actor, body, 1.0);
    ASSERT_LT(body.geometry.reach_height_m, 0.20);

    // Put emergent reed in cell 4 (anchor 1.5, 1.5) with 0.65 m water depth and leaves at 0.55 m.
    m.grid.cells[4].water_depth = 0.65;
    flora::Plant emergent{};
    emergent.id = 9;
    emergent.lineage = 9;
    emergent.g = reed.g;
    emergent.leaf[2] = 60;  // Band 2 = 0.55 m (waterline emergent foliage)
    emergent.roots = 30;
    emergent.reserve = 10;
    m.grid.plants[8] = emergent;
    m.grid.publish(nullptr);
    ASSERT_EQ(m.grid.morphology[8].browse_floor, flora::kLevels[2]);
    m.grid.open_ledger();

    // Float the swimmer at the 0.65 m waterline (support plane ~0.55 m above bed at y=0).
    const auto& col = registry.get<ColliderComponent>(m.actor);
    registry.get<TransformComponent>(m.actor).position = {1.5, 0.55 + col.sphere.radius - col.offset.y, 1.5};
    m.feed(600);
    EXPECT_GT(body.food_g, 0);
    EXPECT_GT(registry.get<EcologySignatureComponent>(m.actor).aquatic_energy, 0.0);
    m.expect_closed();
}

namespace cove {

constexpr double kCoveDepth = 1.60;
const flora::Genome kSoft{.lma = 20, .cambium = 40, .branching = 0, .basal = 200, .dissection = 0, .pulp = 0, .prickle = 0};
const flora::Genome kWoody{.lma = 200, .cambium = 240, .branching = 128, .basal = 30, .dissection = 0, .pulp = 0, .prickle = 0};

int surface_band(double depth) {
    int b = 0;
    while (b + 1 < flora::kBands && flora::kLevels[b + 1] <= depth) ++b;
    return b;
}

/// Cell 0 dry, 1 littoral (0.65 m), 2..9 cove (1.60 m), 10..11 exposed open water (3 m).
flora::World strip() {
    flora::World w;
    w.reset(12, 1, 1.0, 9191, {});
    for (int x = 0; x < 12; ++x) {
        auto& c = w.cells[x];
        c.wetness = 1.0;
        c.rain = 2468;
        c.water_depth = x == 0 ? 0.0 : x == 1 ? 0.65 : x < 10 ? kCoveDepth : 3.0;
        c.open_water = x >= 10;
    }
    return w;
}

flora::Plant plant(flora::Id id, const flora::Genome& g, int band) {
    flora::Plant p{};
    p.id = id;
    p.lineage = id;
    p.g = g;
    p.leaf[band] = 24;
    p.roots = 20;
    p.reserve = 12;
    return p;
}

}  // namespace cove

// Nearshore coves (kMaxAquaticRootDepth < depth <= kMaxFloatingMatDepth) hold rootless floating
// mats: foliage rides the surface in full light, only soft unlignified genomes settle there (the
// rest drown into litter), wood never forms, and the C/N/W/E ledger closes exactly every round.
TEST(FloraV3, CoveFloatingMatsAdmitOnlySoftUnlignifiedPlantsAndConserveCNWE) {
    using namespace cove;
    const int top = surface_band(kCoveDepth);
    ASSERT_EQ(top, 3);
    ASSERT_TRUE(flora::floats(kSoft));
    ASSERT_FALSE(flora::floats(kWoody));
    {
        auto w = strip();
        EXPECT_FALSE(flora::floating_mat(w.cells[0]));
        EXPECT_FALSE(flora::floating_mat(w.cells[1]));
        EXPECT_TRUE(flora::floating_mat(w.cells[2]));
        EXPECT_FALSE(flora::floating_mat(w.cells[10]));
    }

    // 1. Light: a mat at the surface band catches exactly what the same herb catches on dry land;
    // the same foliage held at the lakebed is attenuated by 1.55 m of water.
    {
        auto w = strip();
        w.plants[0 * flora::kSlots] = plant(1, kSoft, 0);
        w.plants[2 * flora::kSlots] = plant(2, kSoft, top);
        w.plants[4 * flora::kSlots] = plant(3, kSoft, 0);
        w.illuminate(2200, true, nullptr);
        const auto caught = [&](int cell) {
            const auto& l = w.photons[cell * flora::kSlots];
            return std::accumulate(l.begin(), l.end(), 0);
        };
        EXPECT_GT(caught(0), 0);
        EXPECT_EQ(caught(2), caught(0));
        EXPECT_LT(caught(4), caught(0) / 2);
        EXPECT_GT(w.shapes[2 * flora::kSlots].height, kCoveDepth);
        EXPECT_LT(w.shapes[2 * flora::kSlots].height, flora::kLevels[top + 1]);
        EXPECT_EQ(w.shapes[2 * flora::kSlots].top_band, top);
    }

    // 2. Settlement: a woody embryo drowns in the cove, a soft one unfurls at the surface, and a
    // woody one still roots on dry land.
    {
        auto w = strip();
        w.publish(nullptr);
        const auto packet = [](flora::Id id, const flora::Genome& g, int destination) {
            flora::Packet p{};
            p.id = id;
            p.lineage = id;
            p.genome = g;
            p.destination = destination;
            p.lots = flora::kEmbryoLots;
            p.generation = 1;
            p.due = 0;
            return p;
        };
        w.packets[0] = packet(11, kWoody, 4);
        w.packets[2] = packet(12, kSoft, 5);
        w.packets[4] = packet(13, kWoody, 0);
        w.packets[6] = packet(14, kSoft, 10);
        w.open_ledger();
        const auto litter = w.cells[4].litter;
        w.settle();
        EXPECT_TRUE(w.balanced());
        EXPECT_EQ(w.residual(), (flora::Inventory{0, 0, 0, 0}));
        EXPECT_EQ(w.plants[4 * flora::kSlots].id, 0U);
        EXPECT_EQ(w.cells[4].litter, litter + flora::kEmbryoLots);
        const auto& mat = w.plants[5 * flora::kSlots];
        ASSERT_EQ(mat.id, 12U);
        EXPECT_EQ(mat.leaf[0], 0);
        EXPECT_EQ(mat.leaf[top], 12);
        EXPECT_EQ(w.plants[0].id, 13U);
        EXPECT_EQ(w.plants[0].leaf[0], 12);
        EXPECT_EQ(w.plants[10 * flora::kSlots].id, 0U);
        EXPECT_EQ(w.settled.births, 2);
        EXPECT_EQ(w.settled.drowned, 2);
    }

    // 3. Dynamics: 60 rounds of mats beside one grandfathered woody plant, exact ledger throughout.
    auto w = strip();
    constexpr flora::Id kWoodyId = 100;
    for (int x = 2; x < 10; ++x) {
        for (int k = 0; k < flora::kSlots; ++k) {
            w.plants[x * flora::kSlots + k] = plant(1 + x * flora::kSlots + k, kSoft, top);
        }
    }
    auto& woody = w.plants[2 * flora::kSlots + 1];
    woody = plant(kWoodyId, kWoody, top);
    woody.wood = 80;
    w.publish(nullptr);
    w.open_ledger();
    for (int r = 0; r < 60; ++r) {
        w.update(1.0, nullptr);
        ASSERT_TRUE(w.balanced()) << "round=" << r;
        ASSERT_EQ(w.residual(), (flora::Inventory{0, 0, 0, 0})) << "round=" << r;
    }
    int mats = 0;
    for (int x = 2; x < 10; ++x) {
        for (int k = 0; k < flora::kSlots; ++k) {
            const int s = x * flora::kSlots + k;
            const auto& p = w.plants[s];
            if (p.id == 0) continue;
            if (p.id == kWoodyId) {
                EXPECT_LT(p.wood, 80);
                continue;
            }
            ++mats;
            EXPECT_TRUE(flora::floats(p.g)) << "seat=" << s;
            EXPECT_EQ(p.wood, 0) << "seat=" << s;
            EXPECT_GT(w.morphology[s].height, kCoveDepth) << "seat=" << s;
            if (w.morphology[s].leaf_area > 0.0F) {
                EXPECT_GE(w.morphology[s].browse_floor, flora::kLevels[top]) << "seat=" << s;
            }
        }
    }
    EXPECT_GT(mats, 0);
    for (int x = 10; x < 12; ++x) {
        for (int k = 0; k < flora::kSlots; ++k) EXPECT_EQ(w.plants[x * flora::kSlots + k].id, 0U);
    }
}

// A buoyant swimmer floating at the cove surface browses a floating mat; the same body sunk on the
// lakebed cannot reach it. What moves is booked exactly on both ledgers.
TEST(FloraV3, BuoyantSwimmerBrowsesCoveMatThatASunkenBodyCannotReach) {
    using namespace cove;
    MouthFixture m(1850);
    auto& registry = m.fixture.app().registry();
    auto& body = registry.get<BiomechanicsV2>(m.actor);
    genetics::BodyPlanGenes eel{};
    eel.segment_count = 6;
    eel.segments.fill({0.25f, 0.14f, false, 0.0f, 0.0f});
    eel.neck_length = 0.0f;
    eel.tail_length = 0.7f;
    eel.armour = 0.0f;
    eel.mouth = 0.6f;
    body.plan = eel;
    refresh_biomechanics(registry, m.actor, body, 1.0);
    ASSERT_LT(body.geometry.reach_height_m, 0.20);

    m.grid.cells[4].water_depth = kCoveDepth;
    ASSERT_TRUE(flora::floating_mat(m.grid.cells[4]));
    flora::Plant mat = plant(9, kSoft, surface_band(kCoveDepth));
    mat.leaf[surface_band(kCoveDepth)] = 60;
    mat.roots = 30;
    m.grid.plants[8] = mat;
    m.grid.publish(nullptr);
    ASSERT_EQ(m.grid.morphology[8].browse_floor, flora::kLevels[3]);
    ASSERT_GT(m.grid.morphology[8].height, static_cast<float>(kCoveDepth));
    m.grid.open_ledger();

    const auto& col = registry.get<ColliderComponent>(m.actor);
    auto& position = registry.get<TransformComponent>(m.actor).position;
    position = {1.5, col.sphere.radius - col.offset.y, 1.5};  // support plane on the bed
    const int food = body.food_g;
    m.feed(300);
    EXPECT_EQ(body.food_g, food);
    EXPECT_EQ(m.grid.exported, (flora::Inventory{}));

    position = {1.5, 1.5 + col.sphere.radius - col.offset.y, 1.5};  // floating 1.5 m above the bed
    m.feed(600);
    EXPECT_GT(body.food_g, food);
    EXPECT_GT(registry.get<EcologySignatureComponent>(m.actor).aquatic_energy, 0.0);
    m.expect_closed();
}

}  // namespace flora_v3_fixture
}  // namespace evolution::sim
