// Game trails, Astra's microcosm 1 (analysis/ecology_trails/findings.md): the mechanical oracle,
// history hysteresis, the writer's step gates, the gait discount and its energy booking, the
// low-cover visibility link, and determinism of the scenario switch.
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <vector>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/energy_economy.h"
#include "evolution/sim/environment/compaction_grid.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/game_trail_system.h"
#include "evolution/sim/motor_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/state_digest.h"

namespace evolution::sim {
namespace trail_fixture {

constexpr double kTick = 1.0 / 60.0;
constexpr double kReferenceMass = 1.573;
constexpr double kLoadPerMetre = 0.025;
const double kRecovery = std::numbers::ln2 / 120.0;

/// One tick of the cell law under a held dose of `metres` reference-body metres.
double cell_law(double s, double metres) {
    const double loading = kLoadPerMetre * metres;
    const double rate = loading + kRecovery * kTick;
    return s + (loading / rate - s) * -std::expm1(-rate);
}

CompactionGrid make_grid(int width, int depth) {
    CompactionGrid grid;
    grid.reset(width, depth, CompactionConfig{}, kTick);
    return grid;
}

/// Lays `metres` of one reference body inside cell (ix, iz), well clear of its edges.
void load_cell(CompactionGrid& grid, int ix, int iz, double metres) {
    const double x = ix + 0.1, z = iz + 0.5;
    grid.deposit_segment({x, 0.0, z}, {x + metres, 0.0, z}, 1.0);
}

// The 24-cell transect: cells x = 60..83 on row z = 80 of the product-size map.
constexpr int kTransectStart = 60;
constexpr int kTransectRow = 80;
constexpr double kTransectSpan = 24.0;

/// One reference walker's 1 m/s step on the transect loop at phase q in [0, 24), out along +x
/// or back along -x. Leaving one end it re-enters at the other.
void walk_transect(CompactionGrid& grid, double q, bool outward) {
    const double z = kTransectRow + 0.5;
    const auto at = [&](double phase) {
        return outward ? kTransectStart + phase : kTransectStart + kTransectSpan - phase;
    };
    const double q1 = q + kTick;
    if (q1 <= kTransectSpan) {
        grid.deposit_segment({at(q), 0.0, z}, {at(q1), 0.0, z}, 1.0);
        return;
    }
    grid.deposit_segment({at(q), 0.0, z}, {at(kTransectSpan), 0.0, z}, 1.0);
    grid.deposit_segment({at(0.0), 0.0, z}, {at(q1 - kTransectSpan), 0.0, z}, 1.0);
}

std::string digest_of(const CompactionGrid& grid) {
    StateDigestBuilder digest;
    grid.append_state_digest(digest);
    return digest.finish().hex();
}

entt::entity make_walker(entt::registry& registry, std::uint64_t id, const Vec3& position) {
    const entt::entity e = registry.create();
    registry.emplace<EntityStableIdComponent>(e, EntityStableIdComponent{id});
    registry.emplace<TransformComponent>(e, TransformComponent{position});
    registry.emplace<KinematicsComponent>(e).inverse_mass = 1.0 / kReferenceMass;
    return e;
}

entt::entity make_viewer(entt::registry& registry, const Vec3& position, bool carnivore, double range) {
    const entt::entity e = registry.create();
    registry.emplace<TransformComponent>(e, TransformComponent{position});
    registry.emplace<KinematicsComponent>(e, KinematicsComponent{});
    registry.emplace<MetabolismComponent>(e, MetabolismComponent{});
    registry.emplace<VisionComponent>(
        e, VisionComponent{.fov_degrees = 120.0, .num_rays = 8, .max_range = range, .eye_height_offset = 0.3});
    registry.emplace<HeadingComponent>(e, HeadingComponent{.forward = Vec3{1.0, 0.0, 0.0}});
    registry.emplace<DietComponent>(e, DietComponent{carnivore ? DietType::Carnivore : DietType::Herbivore});
    registry.emplace<FeedingIntent>(e, FeedingIntent{.request_eat = true, .reach = 1.5, .rate = 10.0});
    if (carnivore) {
        registry.emplace<CarnivoreTag>(e);
    } else {
        registry.emplace<HerbivoreTag>(e);
    }
    registry.emplace<LifecycleComponent>(e).reproduction_allowed = true;  // huntable adult
    return e;
}

struct ProductRun {
    std::vector<NamedStateDigest> ecs;
    std::vector<NamedStateDigest> systems;
    bool published{false};
    std::size_t loaded_cells{0};
    std::size_t open_cells{0};
};

ProductRun run_product(bool trails, std::uint32_t workers, std::size_t ticks) {
    ScenarioRequest request{.scenario_name = "product_viewer"};
    request.raw_overrides.push_back({"EVOL_GAME_TRAILS", trails ? "1" : "0", "test"});
    const ResolvedScenario resolved = resolve_scenario(request);
    EXPECT_EQ(resolved.scenario.game_trails, trails);
    SimulationConfig config{};
    config.jobs.worker_count = workers;
    SimulationApp app(config);
    genetics::GenomeStorage genomes;
    setup_scenario(app, genomes, resolved.scenario);
    app.run_for_steps(ticks);
    ProductRun run{.ecs = digest_registry_state(app.registry()), .systems = app.scheduler().state_digests()};
    if (const auto* view = app.registry().ctx().find<CompactionGridView>(); view != nullptr && view->grid != nullptr) {
        run.published = true;
        run.open_cells = view->grid->open_cell_count();
        for (int iz = 0; iz < view->grid->depth(); ++iz) {
            for (int ix = 0; ix < view->grid->width(); ++ix) {
                run.loaded_cells += view->grid->compaction(ix, iz) > 0.0 ? 1 : 0;
            }
        }
    }
    return run;
}

}  // namespace trail_fixture

namespace tf = trail_fixture;

TEST(GameTrails, TransectOracleOpensAt14_6333sAndStaysOpenAfterTrafficStops) {
    // 48 reference walkers at 1 m/s, one per metre per direction: every transect cell carries
    // u = 2 reference-body m/s for 36 s, then nothing for 24 s.
    CompactionGrid grid = tf::make_grid(160, 160);
    std::vector<std::int64_t> first_open(24, -1);
    for (std::uint64_t tick = 0; tick < 3600; ++tick) {
        if (tick < 2160) {
            for (int j = 0; j < 24; ++j) {
                const double q = std::fmod(j + static_cast<double>(tick) * tf::kTick, tf::kTransectSpan);
                tf::walk_transect(grid, q, true);
                tf::walk_transect(grid, q, false);
            }
        }
        grid.commit_tick(tick);
        for (int i = 0; i < 24; ++i) {
            if (first_open[i] < 0 && grid.open(tf::kTransectStart + i, tf::kTransectRow)) {
                first_open[i] = static_cast<std::int64_t>(tick);
            }
        }
    }
    for (int i = 0; i < 24; ++i) {
        SCOPED_TRACE(i);
        // Continuous onset 14.6282 s; the first 60 Hz tick past it ends at 878/60 = 14.6333 s.
        EXPECT_EQ(first_open[i] + 1, 878);
        EXPECT_NEAR(grid.compaction(tf::kTransectStart + i, tf::kTransectRow), 0.675616, 1e-6);
        EXPECT_TRUE(grid.open(tf::kTransectStart + i, tf::kTransectRow));
    }
    EXPECT_NEAR(static_cast<double>(first_open[0] + 1) / 60.0, 14.6333, 1e-4);
    EXPECT_EQ(grid.open_cell_count(), 24U);
    EXPECT_EQ(grid.compaction(tf::kTransectStart - 1, tf::kTransectRow), 0.0);
    EXPECT_EQ(grid.compaction(tf::kTransectStart + 24, tf::kTransectRow), 0.0);
    EXPECT_EQ(grid.compaction(tf::kTransectStart, tf::kTransectRow + 1), 0.0);
}

TEST(GameTrails, UniformSpreadOfTheSameLengthStaysClosed) {
    // The transect's 48 walkers spread over all 25,600 cells: per cell u = 48 / 25,600. Cells
    // are independent, so 256 of them stand for the map.
    CompactionGrid grid = tf::make_grid(16, 16);
    const double metres = 48.0 / 25600.0 * tf::kTick;
    for (std::uint64_t tick = 0; tick < 3600; ++tick) {
        if (tick < 2160) {
            for (int iz = 0; iz < 16; ++iz) {
                for (int ix = 0; ix < 16; ++ix) tf::load_cell(grid, ix, iz, metres);
            }
        }
        grid.commit_tick(tick);
    }
    EXPECT_NEAR(grid.compaction(3, 7), 0.001325, 1e-6);
    EXPECT_EQ(grid.open_cell_count(), 0U);
}

TEST(GameTrails, EarlyPulseOpensWhereTheSameLengthSpreadDoesNot) {
    // The same 32 reference-body metres in 60 s: in the first 16 s, or evenly over 60 s.
    CompactionGrid pulse = tf::make_grid(4, 4);
    CompactionGrid spread = tf::make_grid(4, 4);
    double pulse_metres = 0.0, spread_metres = 0.0;
    for (std::uint64_t tick = 0; tick < 3600; ++tick) {
        if (tick < 960) {
            tf::load_cell(pulse, 1, 1, 2.0 * tf::kTick);
            pulse_metres += 2.0 * tf::kTick;
        }
        tf::load_cell(spread, 1, 1, 32.0 / 60.0 * tf::kTick);
        spread_metres += 32.0 / 60.0 * tf::kTick;
        pulse.commit_tick(tick);
        spread.commit_tick(tick);
    }
    EXPECT_NEAR(pulse_metres, 32.0, 1e-9);
    EXPECT_NEAR(spread_metres, 32.0, 1e-9);
    EXPECT_NEAR(pulse.compaction(1, 1), 0.410434, 1e-6);
    EXPECT_TRUE(pulse.open(1, 1));
    EXPECT_NEAR(spread.compaction(1, 1), 0.476045, 1e-6);
    EXPECT_FALSE(spread.open(1, 1));
}

TEST(GameTrails, PiecewiseHistoryMatchesTheModelAndReadCadenceChangesNothing) {
    // 30 s at u = 2, 30 s and 120 s idle, 60 s at u = 0.17. One grid is read every tick, the
    // other only every sixth; they must agree at common ticks and in state.
    CompactionGrid every_tick = tf::make_grid(4, 4);
    CompactionGrid sixth_tick = tf::make_grid(4, 4);
    struct Mark {
        std::uint64_t tick;
        double s;
        bool open;
    };
    const Mark marks[] = {{1799, 0.728241, true}, {3599, 0.612375, true}, {10799, 0.306188, false},
                          {14399, 0.359394, false}};
    std::size_t next_mark = 0;
    double model = 0.0;
    for (std::uint64_t tick = 0; tick < 14400; ++tick) {
        const double rate = tick < 1800 ? 2.0 : (tick < 10800 ? 0.0 : 0.17);
        if (rate > 0.0) {
            tf::load_cell(every_tick, 2, 2, rate * tf::kTick);
            tf::load_cell(sixth_tick, 2, 2, rate * tf::kTick);
            model = tf::cell_law(model, rate * tf::kTick);
        } else {
            model *= std::exp(-tf::kRecovery * tf::kTick);
        }
        every_tick.commit_tick(tick);
        sixth_tick.commit_tick(tick);
        const double read = every_tick.compaction(2, 2);
        (void)every_tick.open(2, 2);
        if (tick % 6 == 5) {
            EXPECT_EQ(sixth_tick.compaction(2, 2), read);
            EXPECT_EQ(sixth_tick.open(2, 2), every_tick.open(2, 2));
        }
        if (next_mark < std::size(marks) && tick == marks[next_mark].tick) {
            SCOPED_TRACE(tick);
            EXPECT_NEAR(read, marks[next_mark].s, 1e-6);
            EXPECT_NEAR(read, model, 1e-12);
            EXPECT_EQ(every_tick.open(2, 2), marks[next_mark].open);
            ++next_mark;
        }
    }
    EXPECT_EQ(next_mark, std::size(marks));
    EXPECT_EQ(tf::digest_of(every_tick), tf::digest_of(sixth_tick));
}

TEST(GameTrails, WriterLoadsOnlyContinuousStepsOnDryGround) {
    entt::registry registry;
    SimulationWorld world{registry};
    GameTrailSystem system(CompactionConfig{}, 32.0, 32.0, tf::kTick);
    system.publish(registry);
    const auto* view = registry.ctx().find<CompactionGridView>();
    ASSERT_NE(view, nullptr);
    EXPECT_EQ(view->grid, &system.grid());
    const auto tick = [&](std::uint64_t n) {
        SimulationContext context(registry, tf::kTick, static_cast<double>(n) * tf::kTick, n, FramePhase::Physics,
                                  nullptr, &world);
        system.tick(context);
    };
    const entt::entity walker = tf::make_walker(registry, 1, {5.5, 0.0, 5.5});
    const entt::entity jumper = tf::make_walker(registry, 3, {10.5, 0.0, 10.5});
    const entt::entity flier = tf::make_walker(registry, 4, {20.5, 1.0, 20.5});
    tick(0);
    registry.get<TransformComponent>(walker).position.x = 5.6;
    registry.get<TransformComponent>(jumper).position.x = 15.5;  // teleport: 5 m in one tick
    registry.get<TransformComponent>(flier).position.x = 20.6;   // 1 m above the ground
    const entt::entity newborn = tf::make_walker(registry, 2, {25.5, 0.0, 25.5});
    tick(1);
    const double step = 5.6 - 5.5;
    EXPECT_NEAR(system.grid().compaction(5, 5), tf::cell_law(0.0, step), 1e-15);
    for (int ix = 10; ix <= 15; ++ix) EXPECT_EQ(system.grid().compaction(ix, 10), 0.0);
    EXPECT_EQ(system.grid().compaction(20, 20), 0.0);
    EXPECT_EQ(system.grid().compaction(25, 25), 0.0);  // no first-tick streak from a newborn
    registry.get<TransformComponent>(newborn).position.x = 25.6;
    registry.get<TransformComponent>(walker).position.x = 5.6;  // standing still loads nothing
    tick(2);
    EXPECT_GT(system.grid().compaction(25, 25), 0.0);
    EXPECT_LT(system.grid().compaction(5, 5), tf::cell_law(0.0, step));  // only recovered
}

TEST(GameTrails, SwitchIsOnByDefaultAndIsWorkerIndependent) {
    EXPECT_TRUE(resolve_scenario(ScenarioRequest{.scenario_name = "product_viewer"}).scenario.game_trails);
    // Opening a cell within 2 s takes about 28 reference-body metres walked inside that 1 m cell,
    // and an open cell needs over a minute idle to close, so no cell is open after 2 s. FloraV3
    // reads the continuous compaction (it seals ground), so on and off differ in plant state and
    // in the system digests. With trails on, 1 and 8 workers agree everywhere.
    const tf::ProductRun off = tf::run_product(false, 1, 120);
    const tf::ProductRun on_serial = tf::run_product(true, 1, 120);
    const tf::ProductRun on_parallel = tf::run_product(true, 8, 120);
    EXPECT_FALSE(off.published);
    EXPECT_TRUE(on_serial.published);
    EXPECT_GT(on_serial.loaded_cells, 0U);
    ASSERT_EQ(on_serial.open_cells, 0U);
    EXPECT_EQ(on_serial.loaded_cells, on_parallel.loaded_cells);
    EXPECT_EQ(on_serial.ecs, on_parallel.ecs);
    EXPECT_EQ(on_serial.systems, on_parallel.systems);
    EXPECT_NE(off.systems, on_serial.systems);
}

}  // namespace evolution::sim
