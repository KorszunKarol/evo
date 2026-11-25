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

/// A flat 64 m world of 4 m patches with canopy stealth on and a published compaction grid.
struct CoverProbe {
    entt::registry registry;
    SimulationWorld world{registry};
    CompactionGrid trails = make_grid(64, 64);
    std::vector<entt::entity> canopy{};

    CoverProbe() {
        world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
        world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());
        PatchEcologyConfig config{};
        config.enabled = true;
        config.cell_size = 4.0;
        auto grid = std::make_unique<EcoPatchGrid>(config);
        grid->resize_for_world(64.0, 64.0);
        world.set_eco_patch_grid(std::move(grid));
        auto tuning = std::make_unique<EvolutionTuning>();
        tuning->canopy_stealth = true;
        world.set_evolution_tuning(std::move(tuning));
        registry.ctx().insert_or_assign(CompactionGridView{&trails});
    }

    // Grass (0.25 m tall, the low band) gives the patch holding `pos` cover c; the plants are then
    // killed so they cannot block a ray, leaving only the cached canopy.
    double set_low_cover(const Vec3& pos, double cover) {
        auto* grid = world.eco_patch_grid();
        const auto refresh = [&] {
            for (const entt::entity plant : canopy) registry.get<PlantComponent>(plant).alive = true;
            grid->refresh_plant_aggregates(registry, 4.0, world.plant_species_registry());
        };
        const entt::entity probe = registry.create();
        registry.emplace<TransformComponent>(probe, TransformComponent{pos});
        registry.emplace<PlantComponent>(
            probe, PlantComponent{.energy = 20.0, .max_energy = 20.0, .alive = true, .development = 1.0});
        refresh();
        const double lai_one = -std::log(1.0 - grid->canopy_cover(grid->patch_at(pos)));
        const double lai_target = -std::log(1.0 - cover);
        const int plants = static_cast<int>(std::ceil(lai_target / lai_one));
        registry.get<PlantComponent>(probe).energy = 20.0 * lai_target / (plants * lai_one);
        canopy.push_back(probe);
        for (int i = 1; i < plants; ++i) {
            const entt::entity extra = registry.create();
            registry.emplace<TransformComponent>(extra, TransformComponent{pos});
            registry.emplace<PlantComponent>(extra, registry.get<PlantComponent>(probe));
            canopy.push_back(extra);
        }
        refresh();
        for (const entt::entity plant : canopy) registry.get<PlantComponent>(plant).alive = false;
        return grid->canopy_cover(grid->patch_at(pos));
    }

    bool sees(entt::entity observer, VisionHitType type) {
        DerivedStateRefreshSystem refresh;
        SimulationContext refresh_context(registry, kTick, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
        refresh.tick(refresh_context);
        VisionSystem vision;
        SimulationContext context(registry, kTick, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
        vision.tick(context);
        const auto* snap = context.perception().try_get(observer);
        EXPECT_NE(snap, nullptr);
        if (snap == nullptr) return false;
        for (std::size_t i = 0; i < snap->active_ray_count; ++i) {
            if (snap->vision_rays[i].hit_type == type) return true;
        }
        return false;
    }
};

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

TEST(GameTrails, GroundGaitDiscountIsExactAndEveryEnergyLossIsBooked) {
    // Reference probes at cruise (pace 1, no effort): one on a cell with x = 1/2, one off trail,
    // one airborne over a trail, and an underfunded one on a trail.
    entt::registry registry;
    SimulationWorld world{registry};
    CompactionGrid trails = tf::make_grid(64, 64);
    trails.set_cell(10, 10, 0.5, true, 0);
    trails.set_cell(30, 10, 0.5, true, 0);
    trails.set_cell(40, 10, 0.5, true, 0);
    registry.ctx().insert_or_assign(CompactionGridView{&trails});
    constexpr double kBasal = 0.0921824;
    constexpr double kTransport = 1.0 / 1.13;
    const double cruise = 11.5 * 0.45;
    MotorSystem motor;
    SimulationContext context(registry, tf::kTick, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);
    const auto probe = [&](const Vec3& position, double energy) {
        const entt::entity e = registry.create();
        registry.emplace<TransformComponent>(e, TransformComponent{position});
        auto& kinematics = registry.emplace<KinematicsComponent>(e);
        kinematics.linear_velocity = Vec3{cruise, 0.0, 0.0};
        kinematics.inverse_mass = 1.0 / tf::kReferenceMass;
        registry.emplace<MetabolismComponent>(
            e, MetabolismComponent{.energy = energy, .max_energy = 200.0, .basal_rate = kBasal});
        auto& traits = registry.emplace<LocomotionTraitsComponent>(e);
        traits.max_speed = 11.5;
        traits.transport_cost_scale = kTransport;
        registry.emplace<HeadingComponent>(e, HeadingComponent{.forward = Vec3{1.0, 0.0, 0.0}});
        auto& decision = context.decisions().get_or_create(e);
        decision.desired_speed = 0.45;
        decision.valid = true;
        return e;
    };
    const entt::entity on_trail = probe({10.5, 0.0, 10.5}, 100.0);
    const entt::entity off_trail = probe({20.5, 0.0, 10.5}, 100.0);
    const entt::entity airborne = probe({30.5, 2.0, 10.5}, 100.0);
    const entt::entity starving = probe({40.5, 0.0, 10.5}, 1e-6);
    const entt::entity probes[] = {on_trail, off_trail, airborne, starving};
    double stored_before = 0.0;
    for (const entt::entity e : probes) stored_before += registry.get<MetabolismComponent>(e).energy;
    double heat = 0.0;
    const auto locomotion = static_cast<std::size_t>(EnergyFlowKind::LocomotionDissipation);
    for (std::uint64_t n = 0; n < 60; ++n) {
        world.energy_economy().begin_tick(n, EnergyStockSnapshot{});
        motor.tick(context);
        heat -= world.energy_economy().frame()->tracked_storage_effects[locomotion];
    }
    const auto energy = [&](entt::entity e) { return registry.get<MetabolismComponent>(e).energy; };
    // Matched motion: the same force and target speed on and off the trail.
    const auto& force_on = registry.get<KinematicsComponent>(on_trail).accumulated_force;
    const auto& force_off = registry.get<KinematicsComponent>(off_trail).accumulated_force;
    EXPECT_EQ(force_on.x, force_off.x);
    EXPECT_EQ(force_on.z, force_off.z);
    EXPECT_EQ(registry.get<LocomotionIntentComponent>(on_trail).desired_speed,
              registry.get<LocomotionIntentComponent>(off_trail).desired_speed);
    // 1 s at x = 1/2 saves eps x T B = 0.113 * 0.5 * 0.0921824 / 1.13 = 0.00460912 EU.
    EXPECT_NEAR(energy(on_trail) - energy(off_trail), 0.00460912, 1e-12);
    EXPECT_NEAR(100.0 - energy(off_trail), kTransport * kBasal, 1e-12);
    // No discount off the ground, and an empty store pays only what it held.
    EXPECT_EQ(energy(airborne), energy(off_trail));
    EXPECT_EQ(energy(starving), 0.0);
    double stored_after = 0.0;
    for (const entt::entity e : probes) stored_after += energy(e);
    EXPECT_LT(std::abs((stored_after - stored_before) + heat), 1e-9);
}

TEST(GameTrails, FlattenedLowCoverExposesATargetOnTheTrailOnly) {
    // Low-band LAI = ln 2 (c = 1/2) over the target, R = 12 m, d = 8 m: reach R(1 - c) = 6 m
    // off the trail, 12 * 2^-0.5 = 8.485 m on a trail cell with x = 1/2.
    const Vec3 eye{20.5, 0.0, 22.0};
    const Vec3 target_pos{28.5, 0.0, 22.0};
    const auto trial = [&](bool on_trail, bool facing_target) {
        tf::CoverProbe probe;
        const entt::entity observer = tf::make_viewer(probe.registry, eye, true, 12.0);
        (void)tf::make_viewer(probe.registry, target_pos, false, 12.0);
        if (!facing_target) {
            probe.registry.get<HeadingComponent>(observer).forward = Vec3{-1.0, 0.0, 0.0};
        }
        EXPECT_NEAR(probe.set_low_cover(target_pos, 0.5), 0.5, 1e-12);
        const auto* patches = probe.world.eco_patch_grid();
        const CanopyOpticalDepth bands = patches->canopy_optical_depth(patches->patch_at(target_pos));
        EXPECT_NEAR(bands.low, std::numbers::ln2, 1e-12);
        EXPECT_EQ(bands.mid, 0.0);
        EXPECT_EQ(bands.upper, 0.0);
        EXPECT_NEAR(bands.cover(0.5), 1.0 - std::sqrt(0.5), 1e-12);
        if (on_trail) probe.trails.set_cell(28, 22, 0.5, true, 0);
        return probe.sees(observer, VisionHitType::Herbivore);
    };
    EXPECT_FALSE(trial(false, true));
    EXPECT_TRUE(trial(true, true));
    EXPECT_FALSE(trial(true, false));  // negative control: the rays miss the target
}

TEST(GameTrails, SwitchIsOffByDefaultObservesOnlyUntilTrailsOpenAndIsWorkerIndependent) {
    EXPECT_FALSE(resolve_scenario(ScenarioRequest{.scenario_name = "product_viewer"}).scenario.game_trails);
    // Opening a cell within 2 s takes about 28 reference-body metres walked inside that 1 m cell,
    // and an open cell needs over a minute idle to close. With no cell open at the end, the
    // writer and its readers must not have moved any ECS state: on and off agree. With trails on,
    // 1 and 8 workers agree everywhere.
    const tf::ProductRun off = tf::run_product(false, 1, 120);
    const tf::ProductRun on_serial = tf::run_product(true, 1, 120);
    const tf::ProductRun on_parallel = tf::run_product(true, 8, 120);
    EXPECT_FALSE(off.published);
    EXPECT_TRUE(on_serial.published);
    EXPECT_GT(on_serial.loaded_cells, 0U);
    ASSERT_EQ(on_serial.open_cells, 0U);
    EXPECT_EQ(on_serial.loaded_cells, on_parallel.loaded_cells);
    EXPECT_EQ(off.ecs, on_serial.ecs);
    EXPECT_EQ(on_serial.ecs, on_parallel.ecs);
    EXPECT_EQ(on_serial.systems, on_parallel.systems);
    EXPECT_NE(off.systems, on_serial.systems);
}

}  // namespace evolution::sim
