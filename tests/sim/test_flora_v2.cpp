// FloraBiomesV2 acceptance (analysis/flora_biomes_v2/findings.md): the integer ledger under
// bites, deaths, runoff and decay; the hydraulic-head fixtures (trail runoff on a rotated slope,
// nocturnal lift); the stem grammar, equivariant lean and browse floor; the nurse-log tracer;
// static-canopy optical invariance; the 96-byte render row; and product determinism.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/energy_economy.h"
#include "evolution/sim/environment/flora_v2.h"
#include "evolution/sim/environment/plant_morphology.h"
#include "evolution/sim/flora_v2_system.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/state_digest.h"
#include "evolution/sim_api/evolution_sim.h"
#include "evolution/sim_api/sim_snapshot.h"

namespace evolution::sim {
namespace flora_v2_fixture {

using namespace flora_v2;

/// A grid with paid-for terrain fields and no founders; the ledger opens on the caller's state.
World make_world(int width, int depth, Id key) {
    World w;
    w.reset(width, depth, 1.0, key, Config{});
    return w;
}

/// Admits `n` quanta of external light for one fixture step.
Q admit(World& w, Q n) {
    w.solar_input += n;
    return n;
}

struct ProductRun {
    std::vector<NamedStateDigest> ecs;
    std::vector<NamedStateDigest> systems;
    bool flora_published{false};
    bool flora_balanced{false};
    std::size_t flora_plants{0};
    Metrics flora{};
    double max_energy_closure{0.0};
    double max_nitrogen_closure{0.0};
    double max_gut_seed_n{0.0};
};

ProductRun run_product(bool flora, std::uint32_t workers, std::size_t ticks) {
    ScenarioRequest request{.scenario_name = "product_viewer"};
    request.raw_overrides.push_back({"EVOL_FLORA_V2", flora ? "1" : "0", "test"});
    const ResolvedScenario resolved = resolve_scenario(request);
    EXPECT_EQ(resolved.scenario.flora_v2_enabled, flora);
    SimulationConfig config{};
    config.jobs.worker_count = workers;
    SimulationApp app(config);
    genetics::GenomeStorage genomes;
    setup_scenario(app, genomes, resolved.scenario);
    ProductRun run;
    for (std::size_t t = 0; t < ticks; ++t) {
        app.tick();
        if (const auto* frame = app.world().energy_economy().frame(); frame != nullptr && t > 0) {
            run.max_energy_closure = std::max(run.max_energy_closure, std::abs(frame->closure_error));
            run.max_nitrogen_closure = std::max(run.max_nitrogen_closure, std::abs(frame->nitrogen_closure_error));
            run.max_gut_seed_n = std::max(run.max_gut_seed_n, frame->closing_nitrogen.gut_seed);
        }
    }
    run.ecs = digest_registry_state(app.registry());
    run.systems = app.scheduler().state_digests();
    if (const auto* view = app.registry().ctx().find<FloraV2View>(); view != nullptr && view->world != nullptr) {
        run.flora_published = true;
        run.flora_balanced = view->world->balanced();
        run.flora_plants = view->world->live_plants();
        run.flora = view->world->totals();
    }
    return run;
}

}  // namespace flora_v2_fixture

namespace fv = flora_v2_fixture;
using namespace flora_v2;

TEST(FloraV2, PlantMorphologyIsTheLocked96ByteSixTexelRow) {
    static_assert(sizeof(PlantMorphology) == 96);
    static_assert(sizeof(sim_api::PlantMorphology) == 96);
    static_assert(std::is_trivially_copyable_v<sim_api::PlantRenderInstance>);
    static_assert(offsetof(PlantMorphology, height) == 0 && offsetof(PlantMorphology, lean_x) == 20 &&
                  offsetof(PlantMorphology, tip_span) == 44 && offsetof(PlantMorphology, toxin_n) == 60 &&
                  offsetof(PlantMorphology, leaf_trans_r) == 76 && offsetof(PlantMorphology, root_depth) == 88);
    Plant p;
    p.g = genome(12);
    p.live = {12, 30, 9, 60, 3, 1, 5, 2};
    const PlantMorphology m = express(p);
    const TraitTexels t = trait_texels(m);
    EXPECT_EQ(t[0][0], m.height);
    EXPECT_EQ(t[0][2], m.browse_floor);
    EXPECT_EQ(t[1][1], m.lean_x);
    EXPECT_EQ(t[2][2], m.clearance);
    EXPECT_EQ(t[3][3], m.toxin_n);
    EXPECT_EQ(t[4][0], m.leaf_r);
    EXPECT_EQ(t[5][2], m.root_depth);
    EXPECT_EQ(t[5][3], m.fruit_count);
    EXPECT_EQ(m.fruit_count, 5.0F);
    EXPECT_EQ(m.toxin_n, 3.0F);
}

TEST(FloraV2, LedgerStaysExactUnderConcurrentBitesDeathsRunoffAndDecay) {
    World w = fv::make_world(24, 16, 7901);
    for (int i = 0; i < w.width * w.depth; ++i) {
        Cell& c = w.cells[i];
        c.z = 0.04 * (i % w.width) + 0.01 * std::cos(i / w.width);
        c.wetness = (i % w.width) < w.width / 2 ? 1.0 : 0.0;
        c.compaction = (i % 5 == 0) ? 0.9 : 0.0;
        c.log = 3 + static_cast<Q>(mix(7901 + i) % 5);
        c.surface = static_cast<Q>(mix(7901 + 3 * i) % 12);
    }
    w.config.founder_fraction = 0.45;
    w.seed_founders();
    ASSERT_TRUE(w.balanced());
    std::vector<BiteClaim> claims;
    claims.reserve(64);
    for (int t = 0; t < 72; ++t) {
        claims.clear();
        // Three claimants race for the same plants, out of order; the commit sorts them.
        for (int s = static_cast<int>(w.seats.size()) - 1; s >= 0 && claims.size() + 3 <= claims.capacity(); s -= 37) {
            if (w.seats[s].id == 0) continue;
            for (const Id claimant : {Id{9}, Id{2}, Id{5}}) {
                claims.push_back({s, w.seats[s].id, claimant, static_cast<std::uint32_t>(t % 3), 0.45, 3, 9});
            }
        }
        w.commit_bites(claims);
        ASSERT_TRUE(w.balanced()) << "after bites, round " << t;
        w.update((t % 6) < 4 ? 1.0 : 0.0, nullptr);
        ASSERT_TRUE(w.balanced()) << "after update, round " << t;
    }
    const Metrics all = w.totals();
    EXPECT_GT(all.bites, 0);
    EXPECT_GT(all.runoff, 0);
    EXPECT_GT(all.decay, 0);
    EXPECT_GT(all.fallen, 0);
    EXPECT_GT(all.deaths, 0);
    EXPECT_GT(all.births, 0);
    EXPECT_GT(all.wood_growth, 0);
    // Element totals other than energy never change; energy grows exactly by admitted light.
    const Elements now = w.inventory();
    for (int j = 0; j < kElements; ++j) {
        EXPECT_EQ(now[j], w.opening[j] + (j == kEnergy ? w.solar_input : 0)) << j;
    }
}

TEST(FloraV2, CommitBitesIsIndependentOfClaimOrder) {
    const auto run = [](bool reversed) {
        World w = fv::make_world(6, 6, 37);
        w.config.founder_fraction = 1.0;
        w.seed_founders();
        std::vector<BiteClaim> claims;
        for (int s = 0; s < static_cast<int>(w.seats.size()); s += 3) {
            for (std::uint32_t k = 0; k < 3; ++k) claims.push_back({s, w.seats[s].id, Id{7} + k, k, 2.0, 4, 9});
        }
        if (reversed) std::reverse(claims.begin(), claims.end());
        w.commit_bites(claims);
        StateDigestBuilder digest;
        w.append_state_digest(digest);
        return digest.finish();
    };
    EXPECT_EQ(run(false), run(true));
}

TEST(FloraV2, TrailRunoffMovesTheWetPatchWhenTheSlopeRotates) {
    // Findings section 2: paired control (compaction 0) and trail (0.94) source cell on a slope
    // falling east, north, or obliquely. Only the source compaction differs between arms.
    for (int turn = 0; turn < 3; ++turn) {
        SCOPED_TRACE(turn);
        std::array<Q, 2> entry{}, moist{}, growth{}, secondary{}, other{};
        constexpr int w = 7;
        constexpr int center = 24;
        const int step = turn == 1 ? w : 1;
        for (int trail = 0; trail < 2; ++trail) {
            World a = fv::make_world(w, w, 11);
            for (int i = 0; i < w * w; ++i) {
                Cell& c = a.cells[i];
                c.log = 3 + static_cast<Q>(mix(11 + i) % 5);
                c.top = 3;
                c.z = -(turn == 1 ? i / w : i % w) - (turn == 2 ? 0.4 * (i / w) : 0.0);
                Plant& p = a.seats[2 * i];
                p.g = genome(27);
                p.id = 1;
                p.live[low] = 16;
                p.live[root] = 12;
                p.live[wood] = 4;
            }
            Cell& source = a.cells[center];
            source.compaction = trail * 0.94;
            move(source.sky_water, source.surface, 120);
            a.open_ledger();
            entry[trail] = infiltration(source, a.seats[2 * center].live[root]);
            const Route r = a.drains(center);
            for (int e = 0; e < 2; ++e) {
                if (r.q[e] != 0) move(source.surface, a.cells[r.to[e]].surface, r.q[e]);
            }
            Cell& dest = a.cells[center + step];
            infiltration(dest, a.seats[2 * (center + step)].live[root]);
            moist[trail] = dest.top;
            other[trail] = a.cells[center + (turn == 1 ? 1 : w)].top;
            secondary[trail] = a.cells[center + 1 + w].surface;
            const Plant& receiver = a.seats[2 * (center + step)];
            const Q initial = total(receiver.live);
            a.local(center + step, fv::admit(a, 720));
            growth[trail] = total(receiver.live) - initial;
            EXPECT_TRUE(a.balanced());
        }
        EXPECT_EQ(entry[0], 120);
        EXPECT_EQ(entry[1], 0);
        EXPECT_GT(moist[1], moist[0]);
        EXPECT_GT(growth[1], growth[0]);
        if (turn < 2) {
            // Findings: the first downslope cell reached 123 vs 3 water and gained 11 vs 1 lots,
            // and the same gain moved to the north cell when the slope rotated by 90 degrees.
            EXPECT_EQ(moist[0], 3);
            EXPECT_EQ(moist[1], 123);
            EXPECT_EQ(growth[0], 1);
            EXPECT_EQ(growth[1], 11);
            EXPECT_EQ(other[1], 3) << "the cross-slope neighbour stays dry";
        } else {
            EXPECT_GT(secondary[1], 0);
            EXPECT_LT(secondary[1], 120);
        }
    }
}

TEST(FloraV2, NocturnalHydraulicLiftWatersTheMorningSeedling) {
    std::array<Q, 2> night{}, morning{}, growth{};
    Q day = 0;
    for (int attached = 0; attached < 2; ++attached) {
        World a = fv::make_world(1, 1, 1);
        Cell& c = a.cells[0];
        c.top = 24;
        c.deep = 260;
        a.seats[0].live[root] = 40;  // the nurse's paid roots, identical in both arms
        a.open_ledger();
        day = root_exchange(c, 40, 24);
        night[attached] = root_exchange(c, attached != 0 ? 40 : 0, 0);
        morning[attached] = c.top;
        Q light = fv::admit(a, 200);
        growth[attached] = fix(c, light, a.seats[1], low, 40);
        move(light, c.heat, light);
        EXPECT_TRUE(a.balanced());
    }
    // Findings: daytime top withdrawal 4, nighttime release 11, morning water 20 vs 31 and
    // 6 vs 10 new seedling lots.
    EXPECT_EQ(day, -4);
    EXPECT_EQ(night[0], 0);
    EXPECT_EQ(night[1], 11);
    EXPECT_EQ(morning[0], 20);
    EXPECT_EQ(morning[1], 31);
    EXPECT_EQ(growth[0], 6);
    EXPECT_EQ(growth[1], 10);
}

TEST(FloraV2, SerialBasalBitesRaiseTheBrowseFloorAndLeaveApicalFoliage) {
    World a = fv::make_world(1, 1, 17);
    Plant& tree = a.seats[0];
    tree.id = 1;
    tree.g = genome(1);
    tree.live[wood] = 80;
    tree.live[low] = 10;
    tree.live[high] = 30;
    tree.live[toxin] = 8;
    tree.live[spine] = 4;
    a.open_ledger();
    const double h = express(tree).height;
    Lots& mouth = a.cells[0].animal;
    const Q b1 = bite(tree, mouth, 0.3 * h, 8);
    const Q b2 = bite(tree, mouth, 0.3 * h, 20);
    const Q b3 = bite(tree, mouth, 0.3 * h, 99);
    EXPECT_EQ(b1, 7);
    EXPECT_EQ(b2, 3);
    EXPECT_EQ(b3, 0);
    EXPECT_EQ(tree.live[high], 30) << "zero apical foliage above reach";
    EXPECT_EQ(tree.live[low], 0);
    const PlantMorphology m = express(tree);
    EXPECT_EQ(m.browse_floor, m.height);
    EXPECT_NEAR(m.browse_floor, 2.143197298, 1e-6);
    EXPECT_TRUE(a.balanced());

    // A series of one-lot bites carries exactly the defence of one eight-lot bite.
    Plant split = tree, grouped = tree;
    split.live = grouped.live = {10, 30, 0, 80, 0, 8, 0, 0};
    split.attachment_leaves = grouped.attachment_leaves = 0;
    split.consumed_leaves = grouped.consumed_leaves = 0;
    Lots many{}, one{};
    for (int n = 0; n < 8; ++n) bite(split, many, h, 1, 1000);
    bite(grouped, one, h, 8, 1000);
    EXPECT_EQ(many, one);
    EXPECT_GT(many[toxin], 0);
}

TEST(FloraV2, TwoTipStemSharesAtTheCubeRootCrossoverAndLeansEquivariantly) {
    EXPECT_NEAR(shared_saving(), 0.206299474016, 1e-12);
    Plant p;
    p.id = 1;
    p.g = genome(1);
    p.live = {10, 30, 0, 80, 4, 8, 0, 0};
    // Shared trunk carrying both tip flows: (2q)^(2/3) = 2^(-1/3) of two separate segments.
    const double a = kAreaUnit * std::pow(tip_flux(p.g), 2.0 / 3.0);
    EXPECT_NEAR(a * std::cbrt(4.0) / (2.0 * a), std::cbrt(0.5), 1e-15);

    const double critical = std::sqrt(std::pow((3.0 - std::cbrt(4.0)) / 2.0, 2) - 0.25);
    EXPECT_NEAR(critical, 0.498857642013, 1e-12);
    p.g.spread = critical - 1e-6;
    const PlantMorphology shared = express(p);
    p.g.spread = critical + 1e-6;
    const PlantMorphology separate = express(p);
    EXPECT_EQ(shared.stem_spacing, 0.0F);
    EXPECT_EQ(shared.clearance, 0.0F) << "a single trunk has no inner passage";
    EXPECT_GT(shared.junction_height, 0.0F);
    EXPECT_GT(separate.stem_spacing, 0.0F);
    EXPECT_EQ(separate.junction_height, 0.0F);

    Plant mirror = p;
    std::array<double, 3> gradient{0.7, 0.1, -0.4};
    p.tangent = steer(p.tangent, gradient, 0.19);
    gradient[0] = -gradient[0];
    mirror.tangent = steer(mirror.tangent, gradient, 0.19);
    const PlantMorphology m = express(p);
    const PlantMorphology r = express(mirror);
    EXPECT_NE(m.lean_x, 0.0F);
    EXPECT_EQ(m.lean_x, -r.lean_x);
    EXPECT_EQ(m.lean_z, r.lean_z);
    EXPECT_EQ(m.height, r.height);
    // Steering is projected: a gradient along the tangent leaves the tangent unchanged.
    const std::array<double, 3> axial = steer({0.0, 1.0, 0.0}, {0.0, 3.0, 0.0}, 0.5);
    EXPECT_EQ(axial[1], 1.0);
}

TEST(FloraV2, NurseLogReleasesTracedNitrogenToTheLocalSeedling) {
    std::array<Q, 2> acquired{}, tag{}, released{}, fibres{};
    for (int log = 0; log < 2; ++log) {
        World w = fv::make_world(2, 1, 3);
        Cell& cell = w.cells[0];
        cell.mineral = 1;
        cell.top = 200;
        w.cells[1].log = 3 + static_cast<Q>(mix(3 + 1) % 5);
        w.seats[0].live[wood] = 48;
        w.open_ledger();
        mortality(w.seats[0], cell);
        move(cell.snag, cell.log, cell.snag);
        if (log == 0) move(cell.log, w.cells[1].log, cell.log);  // removal control
        for (int t = 0; t < 20; ++t) {
            w.round = t;
            w.organic(0);
            Q light = fv::admit(w, 20);
            acquired[log] += fix(cell, light, w.seats[1], low, 2);
            move(light, cell.heat, light);
            ASSERT_TRUE(w.balanced());
            ASSERT_EQ(cell.released, cell.mineral_tag + cell.acquired);
        }
        tag[log] = cell.acquired;
        released[log] = cell.released;
        fibres[log] = cell.humus;
    }
    EXPECT_GT(acquired[1], acquired[0]);
    EXPECT_GT(tag[1], 0);
    EXPECT_LE(tag[1], released[1]);
    // Findings: 1 vs 40 N acquired, 39 of them first-passage wood tracer, 39 released, 30 humus.
    EXPECT_EQ(acquired[0], 1);
    EXPECT_EQ(acquired[1], 40);
    EXPECT_EQ(tag[1], 39);
    EXPECT_EQ(released[1], 39);
    EXPECT_EQ(fibres[1], 30);
}

TEST(FloraV2, CanopyConservesPhotonsAndAStaticRefreshPublishesIdenticalBits) {
    Plant p;
    p.id = 1;
    p.g = genome(12);
    p.live = {12, 30, 9, 60, 3, 1, 5, 2};
    Plant q = p;
    q.id = 2;
    q.live = {30, 5, 4, 10, 0, 0, 0, 0};
    for (const Q incident : {Q{0}, Q{7}, Q{720}, Q{2400}}) {
        Column col;
        const SkyStrip sky = illuminate(col, {&p, &q}, incident, 40);
        Q remaining = 0;
        for (const auto& bands : sky.down) {
            for (const Q band : bands) remaining += band;
        }
        // Every quantum leaves as escaped reflection, booked transmission, heat or plant absorption.
        EXPECT_EQ(sky.reflected + sky.transmitted + sky.soil_heat + col.absorbed[0] + col.absorbed[1], incident);
        EXPECT_GE(remaining, 0);
    }
    EXPECT_LT(soil_color(40)[0], soil_color(0)[0]);
    EXPECT_GT(Cell{.humus = 100}.cap(), Cell{}.cap());

    World w = fv::make_world(8, 8, 5);
    w.config.founder_fraction = 0.8;
    w.seed_founders();
    w.update(1.0, nullptr);
    const std::vector<double> irradiance = w.irradiance;
    const std::vector<double> cover = w.cover;
    std::vector<TraitTexels> texels;
    for (const PlantMorphology& m : w.morphology) texels.push_back(trait_texels(m));
    for (int refresh = 0; refresh < 3; ++refresh) {
        w.publish(nullptr);
        EXPECT_EQ(w.irradiance, irradiance);
        EXPECT_EQ(w.cover, cover);
        for (std::size_t s = 0; s < w.morphology.size(); ++s) {
            ASSERT_EQ(trait_texels(w.morphology[s]), texels[s]);
        }
    }
    // A real removal of basal leaves changes the published field.
    int seat = -1;
    for (std::size_t s = 0; s < w.seats.size() && seat < 0; ++s) {
        if (w.seats[s].id != 0 && w.seats[s].live[low] > 2) seat = static_cast<int>(s);
    }
    ASSERT_GE(seat, 0);
    std::array<BiteClaim, 1> claim{BiteClaim{seat, w.seats[seat].id, 1, 0, 1000.0, 1000, 1000}};
    EXPECT_GT(w.commit_bites(claim), 0);
    w.publish(nullptr);
    EXPECT_NE(trait_texels(w.morphology[seat]), texels[seat]);
    EXPECT_GT(w.irradiance[seat / 2], irradiance[seat / 2]);
    EXPECT_TRUE(w.balanced());
}

TEST(FloraV2, ProductViewerIsDeterministicAcrossWorkersAndConservesTheLedger) {
    const auto serial = fv::run_product(true, 1, 1800);
    const auto parallel = fv::run_product(true, 4, 1800);
    ASSERT_TRUE(serial.flora_published);
    EXPECT_TRUE(serial.flora_balanced);
    EXPECT_TRUE(parallel.flora_balanced);
    EXPECT_GT(serial.flora_plants, 0U);
    EXPECT_GT(serial.flora.runoff, 0);
    EXPECT_GT(serial.flora.decay, 0);
    EXPECT_EQ(serial.ecs, parallel.ecs);
    EXPECT_EQ(serial.systems, parallel.systems);
    EXPECT_EQ(serial.flora_plants, parallel.flora_plants);

    const auto legacy_serial = fv::run_product(false, 1, 1800);
    const auto legacy_parallel = fv::run_product(false, 4, 1800);
    EXPECT_FALSE(legacy_serial.flora_published);
    EXPECT_EQ(legacy_serial.ecs, legacy_parallel.ecs);
    EXPECT_EQ(legacy_serial.systems, legacy_parallel.systems);
    EXPECT_EQ(legacy_serial.max_gut_seed_n, 0.0);
    // Conserved gut seeds keep both ledgers as closed as the legacy accounting.
    EXPECT_LT(serial.max_nitrogen_closure, std::max(1e-6, 2.0 * legacy_serial.max_nitrogen_closure));
    EXPECT_LT(serial.max_energy_closure, std::max(1e-6, 2.0 * legacy_serial.max_energy_closure));
}

TEST(FloraV2, GutSeedsStayOnTheLedgerThroughTransitReleaseAndCarrierDeath) {
    // Astra's leak: legacy gut seeds leave every stock at ingestion and vanish if they fail or
    // their carrier dies. With EVOL_FLORA_V2 a packet is a stock until it germinates (internal
    // transfer) or decays (N to the soil, energy respired), including on its carrier's death.
    ScenarioRequest request{.scenario_name = "product_viewer"};
    request.raw_overrides.push_back({"EVOL_FLORA_V2", "1", "test"});
    const ResolvedScenario resolved = resolve_scenario(request);
    SimulationConfig config{};
    config.jobs.serial_mode = true;
    SimulationApp app(config);
    genetics::GenomeStorage genomes;
    setup_scenario(app, genomes, resolved.scenario);
    app.run_for_steps(2);
    auto& registry = app.registry();
    std::vector<entt::entity> carriers;
    for (const auto [entity, metabolism, transform] : registry.view<MetabolismComponent, TransformComponent>().each()) {
        if (carriers.size() < 2) carriers.push_back(entity);
    }
    ASSERT_EQ(carriers.size(), 2U);
    const std::uint64_t now = app.tick_count();
    constexpr double kSeedEnergy = 3.0;
    constexpr double kSeedNitrogen = 0.2;
    auto& released = registry.get_or_emplace<GutSeedComponent>(carriers[0]);
    released.packets[0] = GutSeedPacket{.energy = kSeedEnergy, .nitrogen = kSeedNitrogen, .release_tick = now + 3};
    released.count = 1;
    auto& doomed = registry.get_or_emplace<GutSeedComponent>(carriers[1]);
    doomed.packets[0] = GutSeedPacket{.energy = kSeedEnergy, .nitrogen = kSeedNitrogen, .release_tick = now + 100000};
    doomed.count = 1;

    double max_energy_error = 0.0;
    double max_nitrogen_error = 0.0;
    double stock_seen = 0.0;
    for (int t = 0; t < 12; ++t) {
        if (t == 6 && registry.valid(carriers[1])) registry.get<MetabolismComponent>(carriers[1]).max_age = 1e-9;
        app.tick();
        const auto* frame = app.world().energy_economy().frame();
        ASSERT_NE(frame, nullptr);
        if (t > 0) {
            max_energy_error = std::max(max_energy_error, std::abs(frame->closure_error));
            max_nitrogen_error = std::max(max_nitrogen_error, std::abs(frame->nitrogen_closure_error));
        }
        stock_seen = std::max(stock_seen, frame->closing_nitrogen.gut_seed);
    }
    EXPECT_NEAR(stock_seen, 2.0 * kSeedNitrogen, 1e-12);
    EXPECT_FALSE(registry.valid(carriers[1])) << "the aged carrier died";
    EXPECT_EQ(registry.get<GutSeedComponent>(carriers[0]).count, 0) << "the released packet left the gut";
    const auto* frame = app.world().energy_economy().frame();
    EXPECT_EQ(frame->closing_nitrogen.gut_seed, 0.0);
    EXPECT_EQ(frame->closing.gut_seed_stored, 0.0);
    // A dropped 0.2 N packet would show as a closure error of 0.2; soil floats round at ~1e-5.
    EXPECT_LT(max_nitrogen_error, 1e-3);
    EXPECT_LT(max_energy_error, 1e-6);
}

TEST(FloraV2, SnapshotCarriesFloraRowsAndLandscapeFieldsOnlyWhenEnabled) {
    for (const bool flora : {false, true}) {
        SCOPED_TRACE(flora);
        sim_api::SimConfig config{};
        config.scenario_name = "product_viewer";
        config.serial_jobs = true;
        config.telemetry_enabled = false;
        config.raw_overrides.push_back({"EVOL_FLORA_V2", flora ? "1" : "0", "test"});
        // The rows are static between physiology updates only without browsing.
        config.raw_overrides.push_back({"SIM_INITIAL_POPULATION", "0", "test"});
        sim_api::EvolutionSim sim(config);
        sim.tick_n(31);
        const sim_api::WorldSnapshot a = sim.build_world_snapshot();
        ASSERT_FALSE(a.plants.empty());
        // Legacy plants always carry the projected row.
        EXPECT_EQ(a.plants.front().morphology.height, a.plants.front().height);
        EXPECT_EQ(a.plants.front().morphology.crown_radius, a.plants.front().crown_radius);
        EXPECT_EQ(a.flora_v2_plants.empty(), !flora);
        EXPECT_EQ(a.landscape.width, flora ? 160 : 0);
        if (!flora) continue;
        const std::size_t cells = 160U * 160U;
        EXPECT_EQ(a.landscape.humus.size(), cells);
        EXPECT_EQ(a.landscape.soil_moisture.size(), cells);
        EXPECT_EQ(a.landscape.compaction_trail.size(), cells);
        EXPECT_EQ(a.landscape.canopy_shade.size(), cells);
        EXPECT_EQ(a.landscape.soil_linear_rgb.size(), 3 * cells);
        for (const auto& plant : a.flora_v2_plants) {
            ASSERT_NE(plant.id & sim_api::kFloraV2IdBit, 0U);
            ASSERT_EQ(plant.height, plant.morphology.height);
        }
        // Between coarse updates the published rows and fields are bit-identical.
        sim.tick_n(5);
        const sim_api::WorldSnapshot b = sim.build_world_snapshot();
        ASSERT_EQ(a.flora_v2_plants.size(), b.flora_v2_plants.size());
        for (std::size_t i = 0; i < a.flora_v2_plants.size(); ++i) {
            ASSERT_EQ(trait_texels(a.flora_v2_plants[i].morphology), trait_texels(b.flora_v2_plants[i].morphology));
        }
        EXPECT_EQ(a.landscape.canopy_shade, b.landscape.canopy_shade);
        EXPECT_EQ(a.landscape.soil_linear_rgb, b.landscape.soil_linear_rgb);
    }
}

}  // namespace evolution::sim
