#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <random>
#include <utility>
#include <vector>

#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/creature_death_settlement.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/flora_v3.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/motor_system.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/state_digest.h"
#include "evolution/sim/telemetry_system.h"
#include "evolution/sim_api/evolution_sim.h"
#include "test_fixtures.h"

namespace evolution::sim {
namespace {

namespace bio = biomechanics_v2;

bio::BodyBudgetV2 runner_budget() {
    bio::Genome allocation{1.0, {.38, .06, .16, .08, .17, .15}, .75};
    bio::allocate(allocation.f);
    return {1000, bio::capacity(1000, allocation), 0, allocation};
}

TEST(BiomechanicsV2, ExpressesExactSharesAndMechanicalTerminalSpeeds) {
    const auto runner = runner_budget();
    EXPECT_EQ(std::accumulate(runner.allocation.f.begin(), runner.allocation.f.end(), 0.0), 1.0);
    for (const double share : runner.allocation.f) {
        EXPECT_EQ(std::ldexp(share, 36), std::floor(std::ldexp(share, 36)));
    }

    bio::Genome tank{64.0, {.09, .57, .09, .045, .12, .085}, .75};
    bio::allocate(tank.f);
    EXPECT_NEAR(bio::express(runner).terminal, 8.705, .0005);
    EXPECT_NEAR(bio::express({64000, 0, 0, tank}).terminal, 6.873, .0005);
    EXPECT_DOUBLE_EQ(bio::lifespan(100.0, 16.0), 200.0);
}

TEST(BiomechanicsV2, ProjectsTheWholeWrenchAndAccountsForKineticEnergy) {
    const auto shape = bio::express(runner_budget());
    bio::Motion straight, turning, empty;
    const auto forward = bio::step(shape, straight, {shape.force, 0.0, 0.0}, bio::uj(100));
    const auto combined =
        bio::step(shape, turning, {shape.force, 0.0, shape.force * shape.arm}, bio::uj(100));
    const auto unfunded = bio::step(shape, empty, {shape.force, shape.force, shape.force * shape.arm}, 0);
    EXPECT_NEAR(turning.vx / straight.vx, .500012, .000001);
    EXPECT_GT(turning.omega, 0.0);
    EXPECT_EQ(forward.debit, forward.heat + bio::kinetic(shape, straight));
    EXPECT_EQ(combined.debit, combined.heat + bio::kinetic(shape, turning));
    EXPECT_EQ(unfunded.debit, 0);
    EXPECT_EQ(bio::kinetic(shape, empty), 0);

    auto charge = bio::uj(1e6);
    bio::Motion trajectory;
    for (int tick = 0; tick < 10800; ++tick) {
        const auto work = bio::step(shape, trajectory, {shape.force, 0.0, 0.0}, charge);
        charge -= work.debit;
    }
    EXPECT_NEAR(trajectory.vx, 8.692, .001);
}

TEST(BiomechanicsV2, BudgetsApertureAndNeuralWorkTogether) {
    auto runner = runner_budget();
    const auto shape = bio::express(runner);
    const auto funded = bio::sensory_grant(runner, shape, 64, 10000, bio::dt);
    EXPECT_EQ(funded.rays, 12);
    EXPECT_EQ(funded.network_ops, 10000);
    EXPECT_EQ(funded.debit_uJ, 10384);
    runner.charge_uJ = 0;
    const auto dry = bio::sensory_grant(runner, shape, 64, 10000, bio::dt);
    EXPECT_EQ(dry.rays, 0);
    EXPECT_EQ(dry.network_ops, 0);
    EXPECT_EQ(dry.debit_uJ, 0);
}

TEST(BiomechanicsV2, ResistsAbrasionAndRecyclesSerialCarcassBitesExactly) {
    const auto soft = bio::express(runner_budget());
    bio::Genome armored{64.0, {.09, .57, .09, .045, .12, .085}, .75};
    const auto plated = bio::express({64000, 0, 0, armored});
    const bio::Genome jaws{64.0, {.15, .10, .10, .08, .42, .15}, .25};
    const auto skull = bio::express({64000, 0, 0, jaws});
    EXPECT_DOUBLE_EQ(skull.gut_g_s, 460.8);
    EXPECT_NEAR(bio::jaw_cut_rate(skull, bio::surface_resistance(soft)), 454.752, .001);
    EXPECT_NEAR(bio::jaw_cut_rate(skull, bio::surface_resistance(plated)), 71.136, .001);
    EXPECT_NEAR(bio::oral_rate(skull, jaws, bio::surface_resistance(soft), false), 342.18680, .00001);
    EXPECT_NEAR(bio::oral_rate(skull, jaws, bio::surface_resistance(plated), false), 67.65461, .00001);
    const auto work = bio::cutting_work(4, 230.0);
    EXPECT_GT(bio::contact_wound(work, 230.0, bio::surface_resistance(soft)), 0);
    EXPECT_EQ(bio::contact_wound(work, 230.0, bio::surface_resistance(plated)), 0);

    bio::CarcassPoolV2 pool{42, 2347, 123456789, bio::surface_resistance(soft)};
    const auto first = bio::take(pool, 13);
    const auto next = bio::take(pool, 9);
    int settled_g = first.grams + next.grams;
    bio::Count settled_uJ = first.energy_uJ + next.energy_uJ;
    while (pool.grams > 0) {
        const auto mineral = bio::take(pool, (pool.grams + 12) / 13);
        settled_g += mineral.grams;
        settled_uJ += mineral.energy_uJ;
    }
    EXPECT_EQ(pool.id, 42);
    EXPECT_EQ(pool.grams, 0);
    EXPECT_EQ(pool.energy_uJ, 0);
    EXPECT_EQ(settled_g, 2347);
    EXPECT_EQ(settled_uJ, 123456789);
}

// The 1.85 kg reference adult: jaw load 282.348 N/m, gape 24.956 g/s, gut 21.312 g/s, skin 123.925 N/m.
bio::Genome reference_with(double fibre, std::array<double, bio::tissues> f = bio::reference_genome().f) {
    auto g = bio::reference_genome();
    g.f = f;
    bio::allocate(g.f);
    g.fibre = fibre;
    return g;
}

constexpr std::array<double, bio::tissues> kGutToShell{.30, .24, 0.0, .08, .23, .15};
constexpr std::array<double, bio::tissues> kArmored{.09, .57, .09, .045, .12, .085};

TEST(BiomechanicsV2, HeldBolusOralRateTradeOffAndJawCutIndependence) {
    const auto g = reference_with(0.75);
    const auto s = bio::express({1850, 0, 0, g});
    const double meat_y = bio::surface_resistance(s);
    const double leaf_y = 74.0;
    EXPECT_NEAR(meat_y, 123.925, .001);
    EXPECT_NEAR(s.gut_g_s, 21.312, 1e-6);
    const double meat_cut = bio::jaw_cut_rate(s, meat_y);
    const double leaf_cut = bio::jaw_cut_rate(s, leaf_y);
    EXPECT_NEAR(meat_cut, 14.002611, 1e-6);
    EXPECT_NEAR(leaf_cut, 18.415333, 1e-6);
    const auto oral = [&](double fibre, double y, bool plant) {
        return bio::oral_rate(s, reference_with(fibre), y, plant);
    };

    // A pure specialist's bolus always meets its catalyst: the old jaw-limited rate, bit for bit.
    EXPECT_EQ(oral(0.0, meat_y, false), meat_cut);
    EXPECT_EQ(oral(1.0, leaf_y, true), leaf_cut);
    EXPECT_EQ(oral(0.0, leaf_y, true), 0.0);
    EXPECT_EQ(oral(1.0, meat_y, false), 0.0);

    // A mixed gut holds each unmatched bolus, so it falls below the old min(J, G a) envelope.
    EXPECT_NEAR(oral(0.25, meat_y, false), 11.48687, 5e-6);
    EXPECT_NEAR(oral(0.25, leaf_y, true), 5.12641, 5e-6);
    EXPECT_LT(oral(0.25, meat_y, false), std::min(meat_cut, s.gut_g_s * 0.75));
    EXPECT_LT(oral(0.25, leaf_y, true), std::min(leaf_cut, s.gut_g_s * 0.25));
    EXPECT_GT(oral(0.0, meat_y, false), oral(0.01, meat_y, false));
    EXPECT_GT(oral(0.01, meat_y, false), oral(0.25, meat_y, false));
    EXPECT_GT(oral(0.01, leaf_y, true), 0.0);

    // Load at or below the material's line resistance cuts nothing.
    EXPECT_EQ(bio::jaw_cut_rate(s, s.line_load), 0.0);
    EXPECT_EQ(bio::jaw_cut_rate(s, 2.0 * s.line_load), 0.0);
    EXPECT_EQ(oral(0.0, s.line_load, false), 0.0);

    // Without a gut the jaw still cuts at the same rate, but nothing is received.
    const auto hollow_g = reference_with(0.0, kGutToShell);
    const auto hollow = bio::express({1850, 0, 0, hollow_g});
    EXPECT_EQ(hollow.gut_g_s, 0.0);
    EXPECT_EQ(bio::jaw_cut_rate(hollow, meat_y), meat_cut);
    EXPECT_EQ(bio::oral_rate(hollow, hollow_g, meat_y, false), 0.0);

    // Without a jaw nothing is cut, whatever the gut.
    const auto gummy_g = reference_with(0.5, {.38, .08, .16, .08, 0.0, .30});
    const auto gummy = bio::express({1850, 0, 0, gummy_g});
    EXPECT_GT(gummy.gut_g_s, 0.0);
    EXPECT_EQ(bio::jaw_cut_rate(gummy, 38.0), 0.0);
    EXPECT_EQ(bio::oral_rate(gummy, gummy_g, 38.0, true), 0.0);
    EXPECT_EQ(bio::oral_rate(gummy, gummy_g, meat_y, false), 0.0);
}

// A reference adult through the phenotype path: 1,850 g funded soma, no brood or gut food,
// 70% funded charge, intact health, not eating.
entt::entity spawn_reference_adult(test::SimulationFixture& fixture, const Vec3& at, const bio::Genome& genome) {
    auto& registry = fixture.app().registry();
    const auto entity = fixture.spawn_herbivore(at, fixture.storage().create_random(19));
    auto& body = registry.get<BiomechanicsV2>(entity);
    // These assays pin the budget-only law's exact contact numbers.
    body.has_plan = false;
    body.budget.grams = 1850;
    body.budget.brood_g = 0;
    body.food_g = 0;
    body.budget.allocation = genome;
    body.budget.charge_uJ = bio::capacity(1850, genome) * 7 / 10;
    refresh_biomechanics(registry, entity, body, 1.0);
    auto& health = registry.get<HealthComponent>(entity);
    health.health = health.max_health;
    registry.get<FeedingIntent>(entity).request_eat = false;
    return entity;
}

struct StrikeTrace {
    std::vector<double> victim_health;
    std::vector<bio::Count> killer_charge;
    int death_tick{-1};
    bio::Count debit_uJ{0};
    bio::Count heat_uJ{0};
    int killer_food_g{0};
    int corpse_g{0};
    bool operator==(const StrikeTrace&) const = default;
};

// The killer requests an attack every tick and never eats; the victim stands at rest within reach.
StrikeTrace strike_until_death(const bio::Genome& killer_genome) {
    test::SimulationFixture fixture;
    auto& app = fixture.app();
    auto& registry = app.registry();
    app.world().initialize_spatial_indexes(2.0);
    const auto killer = spawn_reference_adult(fixture, {1.5, 0.0, 1.5}, killer_genome);
    const auto victim = spawn_reference_adult(fixture, {1.6, 0.0, 1.5}, reference_with(0.75));
    CarcassSystem carcasses;
    carcasses.publish(registry);
    auto& field = *registry.ctx().get<CarcassField*>();
    field.initialize_v2(registry);
    DerivedStateRefreshSystem refresh;
    FeedingSystem feeding;
    const auto& body = registry.get<BiomechanicsV2>(killer);
    const auto charge = body.budget.charge_uJ;
    const auto heat = body.heat_uJ;

    StrikeTrace trace;
    for (int tick = 0; tick < 1400 && trace.death_tick < 0; ++tick) {
        FrameCommandBuffer commands;
        SimulationContext context(registry, bio::dt, tick * bio::dt, static_cast<std::size_t>(tick),
                                  FramePhase::ResolveEcology, &commands, &app.world());
        refresh.tick(context);
        auto& decision = context.decisions().get_or_create(killer);
        decision.valid = true;
        decision.attack = true;
        feeding.tick(context);
        commands.apply(registry);
        trace.killer_charge.push_back(body.budget.charge_uJ);
        if (registry.valid(victim)) {
            trace.victim_health.push_back(registry.get<HealthComponent>(victim).health);
        } else {
            trace.death_tick = tick;
        }
        EXPECT_EQ(field.balance(registry).grams, 0);
        EXPECT_EQ(field.balance(registry).energy_uJ, 0);
    }
    trace.debit_uJ = charge - body.budget.charge_uJ;
    trace.heat_uJ = body.heat_uJ - heat;
    trace.killer_food_g = body.food_g;
    trace.corpse_g = field.carcasses.empty() ? 0 : field.carcasses.front().pool.grams;
    EXPECT_TRUE(std::is_sorted(trace.killer_charge.rbegin(), trace.killer_charge.rend()));
    return trace;
}

// One mouth over a soft low herb on FloraV3 land, lying on the corpse of a 1.85 kg body.
struct CorpseBesideLeaves {
    test::SimulationFixture fixture;
    flora_v3::World grid;
    CarcassSystem carcasses;
    DerivedStateRefreshSystem refresh;
    FeedingSystem feeding;
    CarcassField* field{nullptr};
    entt::entity actor{entt::null};
    static constexpr flora_v3::Id kHerb = 3;

    CorpseBesideLeaves(const bio::Genome& mouth, const bio::Genome& carcass) {
        auto& registry = fixture.app().registry();
        auto tuning = std::make_unique<EvolutionTuning>();
        tuning->flora_v3 = true;
        fixture.app().world().set_evolution_tuning(std::move(tuning));
        const Vec3 at{1.5, 0.0, 1.5};
        actor = spawn_reference_adult(fixture, at, mouth);
        registry.get<FeedingIntent>(actor).request_eat = true;
        const auto donor = spawn_reference_adult(fixture, at, carcass);
        grid.reset(3, 3, 1.0, 1729, {});
        for (auto& c : grid.cells) c.rain = 900;
        auto& herb = grid.plants[8];
        herb.id = kHerb;
        herb.roots = 20;
        herb.leaf[0] = 30;
        grid.publish(nullptr);
        grid.open_ledger();
        registry.ctx().insert_or_assign(FloraV3View{&grid});
        carcasses.publish(registry);
        field = registry.ctx().get<CarcassField*>();
        field->initialize_v2(registry);
        field->add_v2(at, registry.get<BiomechanicsV2>(donor), 0, 0.0, false);
        registry.destroy(donor);
        expect_closed();
    }
    BiomechanicsV2& body() { return fixture.app().registry().get<BiomechanicsV2>(actor); }
    GutSeedComponent& gut() { return fixture.app().registry().get<GutSeedComponent>(actor); }
    const Carcass& corpse() const { return field->carcasses.front(); }
    int herb_leaves() const { return flora_v3::leaf_lots(grid.plants[8]); }
    void tick(std::size_t tick) {
        auto& registry = fixture.app().registry();
        FrameCommandBuffer commands;
        SimulationContext context(registry, bio::dt, tick * bio::dt, tick, FramePhase::ResolveEcology, &commands,
                                  &fixture.app().world());
        refresh.tick(context);
        carcasses.tick(context);
        feeding.tick(context);
        commands.apply(registry);
        expect_closed();
    }
    void expect_closed() {
        const auto& registry = fixture.app().registry();
        EXPECT_EQ(field->balance(registry).grams, 0);
        EXPECT_EQ(field->balance(registry).energy_uJ, 0);
        EXPECT_EQ(grid.residual(), flora_v3::Inventory{});
        EXPECT_EQ(field->forage_g, grid.exported[flora_v3::kC] / 4);
        EXPECT_EQ(field->forage_uJ, grid.exported[flora_v3::kEnergy] * (bio::plant_energy / 4));
    }
};

TEST(BiomechanicsV2, StrikesAreFibreIndependentAndZeroRateLocksReleaseMouth) {
    // The wound is paid cutting, not digestion: every gut chemistry, and no gut at all, kills the
    // reference victim on the 1,303rd serviced tick for the same 251.154 J, and eats nothing.
    const auto reference = strike_until_death(reference_with(0.0));
    EXPECT_EQ(reference.death_tick, 1302);
    EXPECT_EQ(reference.debit_uJ, 251153856);
    EXPECT_EQ(reference.heat_uJ, reference.debit_uJ);
    EXPECT_EQ(reference.killer_food_g, 0);
    EXPECT_EQ(reference.corpse_g, 1850);
    for (const double fibre : {0.25, 0.5, 0.75, 1.0}) {
        EXPECT_EQ(strike_until_death(reference_with(fibre)), reference) << "fibre " << fibre;
    }
    EXPECT_EQ(strike_until_death(reference_with(0.0, kGutToShell)), reference);

    // A meat mouth over leaves it cannot digest drops its stale browse lock; holding a plant at the
    // start of that tick kept the corpse from it, so it takes the corpse from the next. Its
    // fractional corpse service then accrues to whole grams.
    {
        CorpseBesideLeaves m(reference_with(0.0), reference_with(0.75));
        m.gut().browse_lock = CorpseBesideLeaves::kHerb;
        m.gut().browse_carry = 0.5;
        m.body().plant_lock = CorpseBesideLeaves::kHerb;
        m.body().plant_carry_g = 0.5;
        m.tick(1);
        EXPECT_EQ(m.gut().browse_lock, 0U);
        EXPECT_EQ(m.gut().browse_carry, 0.0);
        EXPECT_EQ(m.body().plant_lock, 0U);
        EXPECT_EQ(m.body().plant_carry_g, 0.0);
        EXPECT_EQ(m.body().mouth_lock, 0U);
        m.tick(2);
        EXPECT_EQ(m.body().mouth_lock, m.corpse().id);
        EXPECT_GT(m.body().mouth_carry_g, 0.0);
        for (std::size_t tick = 3; tick <= 61; ++tick) m.tick(tick);
        EXPECT_EQ(m.body().food_g, 14);
        EXPECT_EQ(m.corpse().pool.grams, 1850 - 14);
        EXPECT_EQ(m.herb_leaves(), 30);
        EXPECT_EQ(m.grid.exported, flora_v3::Inventory{});
    }

    // Mirror: a corpse the mouth cannot take (no meat catalyst, or skin too hard for its jaw)
    // releases a stale corpse lock, and the mouth browses the leaves on the same tick.
    for (const auto& [mouth, corpse] : {std::pair{reference_with(1.0), reference_with(0.75)},
                                        std::pair{reference_with(0.75), reference_with(0.75, kArmored)}}) {
        CorpseBesideLeaves m(mouth, corpse);
        m.body().mouth_lock = m.corpse().id;
        m.body().mouth_carry_g = 0.5;
        m.tick(1);
        EXPECT_EQ(m.body().mouth_lock, 0U);
        EXPECT_EQ(m.body().mouth_carry_g, 0.0);
        EXPECT_EQ(m.body().plant_lock, CorpseBesideLeaves::kHerb);
        EXPECT_GT(m.gut().browse_carry, 0.0);
        for (std::size_t tick = 2; tick <= 240; ++tick) m.tick(tick);
        EXPECT_LT(m.herb_leaves(), 30);
        EXPECT_EQ(m.body().mouth_lock, 0U);
        EXPECT_EQ(m.corpse().pool.grams, 1850);
        EXPECT_GT(m.field->forage_g, 0);
    }
}

// A killer that requests eat and attack strikes the nearer of two live bodies in its reach. The
// kill releases its jaw on the kill tick; from the next tick its mouth holds the fresh carcass and
// eats it, and the still-attacking killer never strikes the living neighbour. Systems run in the
// product order: carcass, then feeding.
TEST(BiomechanicsV2, KillTransitionsCleanlyToCarcassLockDespiteNearbyNeighbor) {
    test::SimulationFixture fixture;
    auto& app = fixture.app();
    auto& registry = app.registry();
    app.world().initialize_spatial_indexes(2.0);
    const auto killer = spawn_reference_adult(fixture, {1.5, 0.0, 1.5}, reference_with(0.0));
    const auto victim = spawn_reference_adult(fixture, {1.6, 0.0, 1.5}, reference_with(0.75));
    const auto neighbour = spawn_reference_adult(fixture, {1.5, 0.0, 1.62}, reference_with(0.75));
    registry.get<FeedingIntent>(killer).request_eat = true;
    const double strike_reach =
        registry.get<FeedingIntent>(killer).reach + registry.get<BiomechanicsV2>(neighbour).shape.width * 0.5;
    ASSERT_LT(0.12, strike_reach) << "the neighbour must be inside strike reach";
    CarcassSystem carcasses;
    carcasses.publish(registry);
    auto& field = *registry.ctx().get<CarcassField*>();
    field.initialize_v2(registry);
    DerivedStateRefreshSystem refresh;
    FeedingSystem feeding;

    // Destroying the victim compacts the component pools, so components are fetched afresh.
    std::size_t kill_tick = 0;
    std::uint64_t corpse_id = 0;
    for (std::size_t tick = 1; tick < 1600 && (kill_tick == 0 || tick <= kill_tick + 120); ++tick) {
        FrameCommandBuffer commands;
        SimulationContext context(registry, bio::dt, tick * bio::dt, tick, FramePhase::ResolveEcology, &commands,
                                  &app.world());
        refresh.tick(context);
        auto& decision = context.decisions().get_or_create(killer);
        decision.valid = true;
        decision.attack = true;
        carcasses.tick(context);
        feeding.tick(context);
        const auto& body = registry.get<BiomechanicsV2>(killer);
        if (kill_tick == 0 && registry.get<HealthComponent>(victim).health <= 0.0) {
            kill_tick = tick;
            EXPECT_EQ(body.strike_lock, 0U);
            EXPECT_EQ(body.strike_carry_g, 0.0);
            EXPECT_EQ(body.mouth_lock, 0U);
        } else if (kill_tick != 0) {
            ASSERT_EQ(field.carcasses.size(), 1U);
            if (corpse_id == 0) corpse_id = field.carcasses.front().id;
            EXPECT_EQ(body.mouth_lock, corpse_id) << "tick " << tick;
            EXPECT_EQ(body.strike_lock, 0U) << "tick " << tick;
        } else {
            EXPECT_NE(body.strike_lock, 0U);
        }
        commands.apply(registry);
        EXPECT_EQ(registry.valid(victim), kill_tick == 0);
        const auto& neighbour_health = registry.get<HealthComponent>(neighbour);
        EXPECT_EQ(neighbour_health.health, neighbour_health.max_health) << "tick " << tick;
        EXPECT_EQ(field.balance(registry).grams, 0);
        EXPECT_EQ(field.balance(registry).energy_uJ, 0);
    }
    ASSERT_GT(kill_tick, 0U);
    ASSERT_EQ(field.carcasses.size(), 1U);
    EXPECT_GT(registry.get<BiomechanicsV2>(killer).food_g, 0);
    EXPECT_LT(field.carcasses.front().pool.grams, 1850);
}

TEST(BiomechanicsV2, TransfersBroodAndChargeThenSettlesDeathWithoutResidual) {
    SimulationApp app;
    auto tuning = std::make_unique<EvolutionTuning>();
    app.world().set_evolution_tuning(std::move(tuning));
    genetics::GenomeStorage genomes;
    const auto id = genomes.create_random(19);
    auto& registry = app.registry();
    const auto parent = app.world().create_entity();
    ASSERT_TRUE(genetics::PhenotypeBuilder::build(id, registry, parent, genomes, &app.world()).ok);
    auto& mother = registry.get<BiomechanicsV2>(parent);
    mother.budget.brood_g = mother.birth_g;
    refresh_biomechanics(registry, parent, mother, 1.0);

    CarcassField ledger;
    ledger.initialize_v2(registry);
    const auto child = app.world().create_entity();
    ASSERT_TRUE(genetics::PhenotypeBuilder::build(id, registry, child, genomes, &app.world()).ok);
    ASSERT_TRUE(fund_biomechanics_birth(registry, app.world(), child, parent, entt::null, 1.0, 0.0));
    EXPECT_EQ(mother.budget.brood_g, 0);
    EXPECT_EQ(ledger.balance(registry).grams, 0);
    EXPECT_EQ(ledger.balance(registry).energy_uJ, 0);

    const auto& newborn = registry.get<BiomechanicsV2>(child);
    ledger.add_v2({}, newborn, 1, 0.0, false);
    registry.destroy(child);
    ASSERT_EQ(ledger.carcasses.size(), 1U);
    const auto bite = bio::take(ledger.carcasses.front().pool, 1);
    accept_food(mother, bite);
    EXPECT_EQ(ledger.balance(registry).grams, 0);
    EXPECT_EQ(ledger.balance(registry).energy_uJ, 0);
}

// Retained food is carried mass, not tissue. Carcass grams swallowed by a moving meat mouth add
// 1 g each to the inertial body at rest (planar and yaw momentum conserved, the kinetic loss booked
// as heat) without raising its health capacity. Building that food into brood moves no mass, and a
// birth takes only the funded brood, leaving the parent's retained food in place.
TEST(BiomechanicsV2, RetainedFoodIsCarriedMassAndBirthTakesOnlyFundedBrood) {
    {
        CorpseBesideLeaves m(reference_with(0.0), reference_with(0.75));
        auto& registry = m.fixture.app().registry();
        auto& body = m.body();
        auto& kinematics = registry.get<KinematicsComponent>(m.actor);
        const auto& health = registry.get<HealthComponent>(m.actor);
        kinematics.linear_velocity = {0.6, 0.0, 0.2};
        body.yaw_rate = -0.4;
        body.kinetic_uJ = bio::kinetic(body.shape, {.vx = 0.6, .vy = 0.2, .omega = -0.4});
        m.field->opening_uJ += body.kinetic_uJ;
        m.expect_closed();
        const double mass = body.shape.kg, inertia = body.shape.inertia, capacity = health.max_health;
        const auto kinetic = body.kinetic_uJ;
        for (std::size_t tick = 1; tick <= 60; ++tick) m.tick(tick);
        const int eaten = body.food_g;
        ASSERT_GT(eaten, 0);
        EXPECT_EQ(m.corpse().pool.grams, 1850 - eaten);
        EXPECT_NEAR(body.shape.kg, mass + 0.001 * eaten, 1e-12);
        EXPECT_NEAR(kinematics.inverse_mass, 1.0 / body.shape.kg, 1e-12);
        EXPECT_EQ(health.max_health, capacity);
        const auto& v = kinematics.linear_velocity;
        EXPECT_NEAR(body.shape.kg * v.x, mass * 0.6, 1e-12);
        EXPECT_NEAR(body.shape.kg * v.z, mass * 0.2, 1e-12);
        EXPECT_NEAR(body.shape.inertia * body.yaw_rate, inertia * -0.4, 1e-12);
        EXPECT_EQ(body.kinetic_uJ, bio::kinetic(body.shape, {.vx = v.x, .vy = v.z, .omega = body.yaw_rate}));
        EXPECT_LT(body.kinetic_uJ, kinetic);

        // The adult builds its retained food into brood: grams move inside the body, mass does not.
        body.birth_g = 1000;
        body.budget.brood_g = 0;
        const auto loaded = body.shape;
        const auto moving = v;
        const double yaw = body.yaw_rate;
        LifecycleUpdateSystem lifecycle(m.fixture.storage());
        FrameCommandBuffer commands;
        SimulationContext context(registry, bio::dt, 61 * bio::dt, 61, FramePhase::ResolveEcology, &commands,
                                  &m.fixture.app().world());
        lifecycle.tick(context);
        EXPECT_EQ(body.food_g, 0);
        EXPECT_EQ(body.budget.brood_g, eaten);
        EXPECT_EQ(body.shape.kg, loaded.kg);
        EXPECT_EQ(body.shape.inertia, loaded.inertia);
        EXPECT_EQ(v.x, moving.x);
        EXPECT_EQ(v.z, moving.z);
        EXPECT_EQ(body.yaw_rate, yaw);
        EXPECT_NEAR(health.max_health, capacity + 0.019 * eaten, 1e-12);
        m.expect_closed();
    }

    SimulationApp app;
    app.world().set_evolution_tuning(std::make_unique<EvolutionTuning>());
    genetics::GenomeStorage genomes;
    const auto id = genomes.create_random(19);
    auto& registry = app.registry();
    const auto parent = app.world().create_entity();
    ASSERT_TRUE(genetics::PhenotypeBuilder::build(id, registry, parent, genomes, &app.world()).ok);
    auto& mother = registry.get<BiomechanicsV2>(parent);
    mother.budget.brood_g = mother.birth_g;
    mother.food_g = 700;
    refresh_biomechanics(registry, parent, mother, 1.0);
    const double loaded_kg = mother.shape.kg;
    const double capacity = registry.get<HealthComponent>(parent).max_health;
    EXPECT_NEAR(loaded_kg, (mother.budget.grams + mother.birth_g + 700) * 0.001, 1e-12);
    CarcassField ledger;
    ledger.initialize_v2(registry);
    const auto child = app.world().create_entity();
    ASSERT_TRUE(genetics::PhenotypeBuilder::build(id, registry, child, genomes, &app.world()).ok);
    const int funded = registry.get<BiomechanicsV2>(child).birth_g;
    ASSERT_TRUE(fund_biomechanics_birth(registry, app.world(), child, parent, entt::null, 1.0, 0.0));
    EXPECT_EQ(mother.budget.brood_g, 0);
    EXPECT_EQ(mother.food_g, 700);
    EXPECT_NEAR(mother.shape.kg, loaded_kg - 0.001 * funded, 1e-12);
    EXPECT_NEAR(registry.get<HealthComponent>(parent).max_health, capacity - 0.019 * funded, 1e-12);
    EXPECT_EQ(ledger.balance(registry).grams, 0);
    EXPECT_EQ(ledger.balance(registry).energy_uJ, 0);
}

TEST(BiomechanicsV2, ProductViewer1800TickReplay) {
    const ScenarioRequest request{
        .scenario_name = "product_viewer",
    };
    auto scenario = resolve_scenario(request).scenario;
    scenario.telemetry.enabled = false;

    std::vector<NamedStateDigest> baseline;
    for (const std::uint32_t workers : {1U, 4U}) {
        SimulationConfig config{};
        config.jobs.worker_count = workers;
        SimulationApp app(config);
        genetics::GenomeStorage genomes;
        setup_scenario(app, genomes, scenario);
        app.run_for_steps(1800);
        const auto& registry = app.registry();
        const auto* carcasses = registry.ctx().get<CarcassField*>();
        EXPECT_EQ(carcasses->balance(registry).grams, 0);
        EXPECT_EQ(carcasses->balance(registry).energy_uJ, 0);
        EXPECT_GT(registry.view<const BiomechanicsV2>().size(), 0U);
        EXPECT_GT(carcasses->forage_g, 0);

        auto digest = digest_registry_state(registry);
        const auto append = [&](const std::vector<NamedStateDigest>& part) {
            digest.insert(digest.end(), part.begin(), part.end());
        };
        append(digest_live_ai_state(registry, app.ai_state()));
        append(digest_environment_state(app.world()));
        append(digest_world_control_state(app.world()));
        append(app.scheduler().state_digests());
        if (workers == 1)
            baseline = std::move(digest);
        else
            EXPECT_EQ(digest, baseline);
    }
}

// Body plans from analysis/bodyplan_physics: the founder, a legless crawler, a tall browser, an
// elongated tailed swimmer and the all-max plan. Every slot carries the same segment genes.
genetics::BodyPlanGenes plan_of(int segments, float neck, float tail, float armour, float mouth,
                                genetics::SegmentGenes segment) {
    genetics::BodyPlanGenes plan{};
    plan.segment_count = static_cast<std::uint8_t>(segments);
    plan.segments.fill(segment);
    plan.neck_length = neck;
    plan.tail_length = tail;
    plan.armour = armour;
    plan.mouth = mouth;
    return plan;
}
const genetics::BodyPlanGenes kPlanFounder = plan_of(2, .42f, .32f, .65f, .78f, {.29f, .21f, true, .48f, .07f});
const genetics::BodyPlanGenes kPlanLegless = plan_of(3, .10f, .90f, .65f, .78f, {.40f, .20f, false, .48f, .07f});
const genetics::BodyPlanGenes kPlanTall = plan_of(1, .80f, .10f, .30f, .60f, {.30f, .15f, true, 1.2f, .10f});
const genetics::BodyPlanGenes kPlanEel = plan_of(8, .20f, .90f, .30f, .60f, {.30f, .12f, false, .04f, .015f});
const genetics::BodyPlanGenes kPlanAllMax = plan_of(8, .80f, .90f, 1.0f, 1.0f, {.60f, .60f, true, 1.2f, .15f});
const std::array<const genetics::BodyPlanGenes*, 5> kPlans{&kPlanFounder, &kPlanLegless, &kPlanTall, &kPlanEel,
                                                           &kPlanAllMax};

bio::BodyBudgetV2 plan_budget(int grams, int brood_g, const bio::Genome& genome = reference_with(0.75)) {
    return {grams, bio::capacity(grams, genome), brood_g, genome};
}

// Sum of the funded primitives: trunk and leg cylinders, neck, tail and the spherical head.
double plan_volume(const bio::PlanGeometry& g) {
    constexpr double quarter_pi = 3.141592653589793 / 4;
    double volume = quarter_pi * g.neck_diameter_m * g.neck_diameter_m * g.neck_m +
                    quarter_pi * g.tail_diameter_m * g.tail_diameter_m * g.tail_m +
                    4 * quarter_pi / 3 * 4 * g.head_radius_m * g.head_radius_m * g.head_radius_m;
    for (const auto& s : g.segments) {
        volume += quarter_pi * s.diameter_m * s.diameter_m * s.length_m +
                  2 * quarter_pi * s.leg_diameter_m * s.leg_diameter_m * s.leg_length_m;
    }
    return volume;
}

bool finite_geometry(const bio::PlanGeometry& g, const bio::Shape& s) {
    for (const double v : {g.trunk_length_m, g.trunk_width_m, g.hip_m, g.com_x_m, g.length_m, g.head_top_m,
                           g.reach_height_m, g.reach_forward_m, g.arm_m, g.inertia_kg_m2, g.leg_drag_kg_m, g.shell_m,
                           g.dry.force_N, g.dry.power_W, g.dry.drag_kg_m, g.dry.terminal_m_s, g.wet.force_N,
                           g.wet.power_W, g.wet.drag_kg_m, g.wet.terminal_m_s, s.line_load, s.gape_g_s, s.shell_m}) {
        if (!std::isfinite(v) || v < 0.0) return false;
    }
    return g.trunk_width_m > 0.0 && g.arm_m > 0.0 && g.inertia_kg_m2 > 0.0 && s.kg > 0.0;
}

// Speed after 15 s of full paid thrust in one medium, stepped at 1/60 s from rest.
double paced_speed(const bio::BodyBudgetV2& budget, const bio::PlanGeometry& g, double depth) {
    const auto shape = bio::express(budget, g);
    bio::Motion motion;
    auto charge = budget.charge_uJ;
    for (int tick = 0; tick < 900; ++tick) {
        const auto load = bio::medium(g, depth, std::hypot(motion.vx, motion.vy));
        const auto before = bio::kinetic(shape, motion);
        const auto work = bio::step(shape, load, motion, {load.force_N, 0.0, 0.0}, charge);
        EXPECT_GE(work.heat, 0);
        EXPECT_EQ(work.debit + before, work.heat + bio::kinetic(shape, motion));
        charge -= work.debit;
    }
    return std::hypot(motion.vx, motion.vy);
}

TEST(BiomechanicsV2, BodyPlanPhysicsRedTeamInvariants) {
    // One body volume: soma and attached brood fill the funded primitives exactly.
    for (const auto* plan : kPlans) {
        for (const auto& [grams, brood] : {std::pair{1, 0}, std::pair{8000, 0}, std::pair{8000, 3000},
                                           std::pair{64000, 16000}}) {
            const auto g = bio::develop(plan_budget(grams, brood), *plan);
            EXPECT_NEAR(plan_volume(g), (grams + brood) * 1e-6, (grams + brood) * 1e-6 * 1e-12);
        }
    }

    // No infinite pole: the Hölder bound on mouth height holds for every sanitized plan.
    std::mt19937 rng(20261128);
    const auto uniform = [&](float lo, float hi) {
        return lo + (hi - lo) * static_cast<float>(static_cast<double>(rng()) / 4294967296.0);
    };
    std::vector<genetics::BodyPlanGenes> plans(kPlans.size());
    std::transform(kPlans.begin(), kPlans.end(), plans.begin(), [](const auto* plan) { return *plan; });
    plans.push_back(plan_of(1, .80f, 0.0f, 0.0f, .5f, {.06f, .06f, true, 1.2f, .015f}));  // thin-trunk pole
    for (int i = 0; i < 4096; ++i) {
        genetics::BodyPlanGenes plan{};
        plan.segment_count = static_cast<std::uint8_t>(1 + rng() % 8);
        for (auto& s : plan.segments) {
            s.length = uniform(.06f, .60f);
            s.girth = uniform(.06f, .60f);
            s.legs = rng() % 3 != 0;
            s.leg_length = uniform(.04f, 1.2f);
            s.leg_thickness = uniform(.015f, .15f);
        }
        plan.neck_length = uniform(0.0f, .8f);
        plan.tail_length = uniform(0.0f, .9f);
        plan.armour = uniform(0.0f, 1.0f);
        plan.mouth = uniform(.1f, 1.0f);
        plans.push_back(plan);
    }
    for (const auto& plan : plans) {
        const auto small = bio::develop(plan_budget(8000, 0), plan);
        const auto large = bio::develop(plan_budget(64000, 0), plan);
        // Exact analytic Hölder + Borelli bound for rearing + burst spring reach
        // (14.312853 * (m/rho)^(1/3) + 20.0 / 9.81 = +2.0388 m).
        EXPECT_LE(small.reach_height_m, 4.9014);
        EXPECT_LE(large.reach_height_m, 7.7639);
        // Legless bodies undulate under the Froude cap of their trunk width.
        if (small.leg_pairs == 0) {
            EXPECT_LT(small.dry.terminal_m_s, 0.61);
        }
        // Without armour no dermal sleeve forms.
        if (plan.armour == 0.0f) {
            EXPECT_EQ(bio::surface_resistance(bio::express(plan_budget(8000, 0), small)), 65.0);
        }
    }

    // Same tissues, different plans: the tailed swimmer wins in deep water, the legged browser on land.
    const auto at8 = plan_budget(8000, 0);
    const auto founder = bio::develop(at8, kPlanFounder);
    const auto eel = bio::develop(at8, kPlanEel);
    const auto legless = bio::develop(at8, kPlanLegless);
    const auto tall = bio::develop(at8, kPlanTall);
    EXPECT_GT(paced_speed(at8, eel, 10.0), 2.0 * paced_speed(at8, founder, 10.0));
    EXPECT_GT(paced_speed(at8, legless, 10.0), 2.0 * paced_speed(at8, tall, 10.0));
    EXPECT_GT(paced_speed(at8, founder, 0.0), 5.0 * paced_speed(at8, legless, 0.0));
    EXPECT_GT(paced_speed(at8, tall, 0.0), 5.0 * paced_speed(at8, eel, 0.0));
    EXPECT_LE(paced_speed(at8, founder, 0.0), founder.dry.terminal_m_s * 1.01);
    EXPECT_LE(paced_speed(at8, eel, 10.0), eel.wet.terminal_m_s * 1.01);
    // The medium mixes continuously and reproduces each endpoint exactly.
    const auto dry = bio::medium(founder, 0.0, 1.0), deep = bio::medium(founder, 10.0, 1.0);
    EXPECT_EQ(dry.drag_kg_m, founder.dry.drag_kg_m);
    EXPECT_EQ(dry.force_N, founder.dry.force_N);
    EXPECT_EQ(deep.drag_kg_m, founder.wet.drag_kg_m);
    EXPECT_EQ(deep.power_W, founder.wet.power_W);
    double last_drag = dry.drag_kg_m;
    for (int i = 1; i <= 400; ++i) {
        const auto wading = bio::medium(founder, i * 0.0025, 1.0);
        EXPECT_GE(wading.drag_kg_m, last_drag) << "depth " << i * 0.0025;
        EXPECT_GE(wading.yaw_quadratic_kg_m2, 0.0);
        EXPECT_GE(wading.yaw_linear_kg_m2_s, 0.0);
        last_drag = wading.drag_kg_m;
    }

    // Shell tissue without armour genes, or armour genes without shell tissue, is soft skin.
    auto shell_free = reference_with(0.75, {.38, 0.0, .16, .08, .23, .15});
    for (const auto* plan : kPlans) {
        const auto budget = plan_budget(8000, 0, shell_free);
        EXPECT_EQ(bio::surface_resistance(bio::express(budget, bio::develop(budget, *plan))), 65.0);
    }

    // Boundary sentinels: 1 g, 64 kg with brood, no muscle, no shell and mixed brood stay finite,
    // pay at rest, coast to heat and never move without muscle.
    const auto no_muscle = reference_with(0.75, {0.0, .20, .20, .10, .35, .15});
    const std::array<bio::BodyBudgetV2, 5> sentinels{plan_budget(1, 0), plan_budget(64000, 16000),
                                                     plan_budget(8000, 0, no_muscle),
                                                     plan_budget(8000, 0, shell_free), plan_budget(8000, 2000)};
    std::uint32_t lcg = 12345;
    const auto next = [&] {
        lcg = lcg * 1664525u + 1013904223u;
        return static_cast<double>(lcg >> 8) / 16777216.0 * 2.0 - 1.0;
    };
    for (const auto& budget : sentinels) {
        for (const auto* plan : kPlans) {
            const auto g = bio::develop(budget, *plan);
            const auto shape = bio::express(budget, g);
            ASSERT_TRUE(finite_geometry(g, shape));
            for (const bio::Count charge : {budget.charge_uJ, bio::Count{0}}) {
                bio::Motion motion{.vx = 0.5, .vy = -0.25, .omega = 0.3};
                auto available = charge;
                for (int tick = 0; tick < 180; ++tick) {
                    const double depth = (tick % 60) * 0.02;
                    const auto load = bio::medium(g, depth, std::hypot(motion.vx, motion.vy));
                    const bio::LocomotionWrenchV2 wrench{next() * load.force_N, next() * load.force_N,
                                                         next() * load.force_N * shape.arm};
                    const auto before = bio::kinetic(shape, motion);
                    const auto work = bio::step(shape, load, motion, wrench, available);
                    ASSERT_GE(work.heat, 0);
                    ASSERT_LE(work.debit, available);
                    ASSERT_EQ(work.debit + before, work.heat + bio::kinetic(shape, motion));
                    ASSERT_TRUE(std::isfinite(motion.vx) && std::isfinite(motion.vy) && std::isfinite(motion.omega));
                    available -= work.debit;
                }
                if (charge == 0) {
                    EXPECT_EQ(available, 0);
                }
            }
            if (budget.allocation.f[bio::muscle] == 0.0) {
                bio::Motion rest;
                const auto load = bio::medium(g, 0.0, 0.0);
                const auto work = bio::step(shape, load, rest, {100.0, 100.0, 100.0}, budget.charge_uJ);
                EXPECT_EQ(work.debit, 0);
                EXPECT_EQ(rest.vx, 0.0);
                EXPECT_EQ(rest.omega, 0.0);
            }
        }
    }
}

// A funded woody plant with all foliage in one band.
flora_v3::Plant plan_tree(flora_v3::Id id, int leaves, int band) {
    flora_v3::Plant p{};
    p.id = id;
    p.lineage = id;
    p.wood = 20000;
    p.roots = 1200;
    p.leaf[band] = leaves;
    p.reserve = 20;
    return p;
}

struct PlanLane {
    entt::entity entity{entt::null};
    const genetics::BodyPlanGenes* plan{nullptr};
    int medium{0};  // 0 dry, 1 wading, 2 floating trunk, 3 deep
    int replica{0};
    double depth_m{0.0};
};

struct PlanAcceptanceRun {
    std::vector<std::vector<NamedStateDigest>> digests;
    std::vector<StateDigest> flora;
    int forage_g{0};
    int drained_g{0};
    bio::Count heat_uJ{0};
    bool operator==(const PlanAcceptanceRun&) const = default;
};

// 60 simulated seconds through the phenotype, motor, feeding and death paths. Lanes hold fixed
// positions (physics is not run), so each body meets one medium while its velocity integrates.
PlanAcceptanceRun run_plan_acceptance(std::uint32_t workers) {
    constexpr bio::Count kBuildCost = bio::tissue_energy * 5 / 4;
    SimulationConfig config{};
    config.jobs.worker_count = workers;
    SimulationApp app(config);
    genetics::GenomeStorage genomes;
    auto& registry = app.registry();
    auto& world = app.world();
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->flora_v3 = true;
    world.set_evolution_tuning(std::move(tuning));
    world.set_terrain(std::make_unique<Terrain>(TerrainConfig{
        .width_cells = 64, .height_cells = 64, .elevation_scale = 8.0, .seed = 11, .octaves = 2,
        .base_frequency = 0.02}));
    const auto& terrain = *world.terrain();
    world.set_water_map(std::make_unique<WaterMap>(
        WaterConfig{.width_cells = 64, .height_cells = 64, .water_level_percentile = 0.5}, terrain));
    const auto& water = *world.water_map();

    const auto spawn = [&](const genetics::BodyPlanGenes& plan, const bio::BodyBudgetV2& budget) {
        const auto entity = world.create_entity();
        EXPECT_TRUE(genetics::PhenotypeBuilder::build(genomes.create_random(entt::to_integral(entity) + 1), registry,
                                                      entity, genomes, &world).ok);
        auto& body = registry.get<BiomechanicsV2>(entity);
        body.plan = plan;
        body.budget = budget;
        refresh_biomechanics(registry, entity, body, 1.0);
        return entity;
    };
    const auto place = [&](entt::entity entity, double x, double z, double lift = 0.0) {
        const auto& collider = registry.get<ColliderComponent>(entity);
        registry.get<TransformComponent>(entity).position = {
            x, terrain.height(x, z) + collider.sphere.radius - collider.offset.y + lift, z};
    };

    // One map scan finds, for every plan and medium, the sample nearest its target depth; the
    // replicas of a lane share its spot.
    std::vector<PlanLane> lanes;
    for (const auto* plan : kPlans) {
        const auto g = bio::develop(plan_budget(8000, 0), *plan);
        const std::array<double, 4> targets{0.0, g.hip_m > 0.0 ? 0.5 * g.hip_m : 0.25 * g.trunk_width_m,
                                            g.hip_m + 0.5 * g.trunk_width_m, g.hip_m + 2.0 * g.trunk_width_m};
        for (int medium = 0; medium < 4; ++medium) {
            for (int replica = 0; replica < 5; ++replica) {
                lanes.push_back({spawn(*plan, plan_budget(8000, 0)), plan, medium, replica, targets[medium]});
            }
        }
    }
    {
        std::vector<std::array<double, 3>> best(lanes.size(), {std::numeric_limits<double>::infinity(), 0.0, 0.0});
        for (int iz = 20; iz < 1260; ++iz) {
            for (int ix = 20; ix < 1260; ++ix) {
                const double x = ix * 0.05, z = iz * 0.05, depth = water.depth(x, z);
                for (std::size_t i = 0; i < lanes.size(); i += 5) {
                    const double miss = std::abs(depth - lanes[i].depth_m) + (lanes[i].medium == 0 && depth > 0.0);
                    if (miss < best[i][0]) best[i] = {miss, x, z};
                }
            }
        }
        for (std::size_t i = 0; i < lanes.size(); ++i) {
            const auto& spot = best[i - lanes[i].replica];
            const double x = spot[1], z = spot[2];
            place(lanes[i].entity, x, z);
            const auto& body = registry.get<BiomechanicsV2>(lanes[i].entity);
            const double depth = water.depth(x, z);
            const double u = bio::medium(body.geometry, depth, 0.0).immersion;
            lanes[i].depth_m = depth;
            switch (lanes[i].medium) {
                case 0: EXPECT_EQ(depth, 0.0); break;
                case 1: EXPECT_GT(depth, 0.0); EXPECT_LT(u, 1.0); break;
                case 2: EXPECT_GT(u, 0.0); EXPECT_LT(u, 1.0); break;
                default: EXPECT_EQ(u, 1.0); break;
            }
        }
    }
    const auto dry_spot = [&] {
        for (int i = 0; i < static_cast<int>(lanes.size()); ++i) {
            if (lanes[i].medium == 0) return registry.get<TransformComponent>(lanes[i].entity).position;
        }
        return Vec3{};
    }();
    const auto deep_spot = registry.get<TransformComponent>(lanes[3 * 5].entity).position;

    // Sentinels: 1 g, 64 kg with brood, no muscle, no shell (the carcass eater), an airborne body
    // and a deep coaster with no charge.
    const auto no_muscle = reference_with(0.75, {0.0, .20, .20, .10, .35, .15});
    const auto shell_free = reference_with(0.75, {.38, 0.0, .16, .08, .23, .15});
    const auto tiny = spawn(kPlanFounder, plan_budget(1, 0));
    const auto giant = spawn(kPlanTall, plan_budget(64000, 16000));
    const auto limp = spawn(kPlanFounder, plan_budget(8000, 0, no_muscle));
    const auto eater = spawn(kPlanEel, plan_budget(8000, 0, shell_free));
    const auto airborne = spawn(kPlanFounder, plan_budget(8000, 0));
    auto coaster_budget = plan_budget(8000, 0);
    coaster_budget.charge_uJ = 0;
    const auto coaster = spawn(kPlanFounder, coaster_budget);
    for (const auto entity : {tiny, giant, limp, eater}) place(entity, dry_spot.x, dry_spot.z);
    place(airborne, dry_spot.x, dry_spot.z, 1.0);
    place(coaster, deep_spot.x, deep_spot.z);
    {
        auto& body = registry.get<BiomechanicsV2>(coaster);
        auto& velocity = registry.get<KinematicsComponent>(coaster).linear_velocity;
        velocity.x = 1.0;
        body.kinetic_uJ = bio::kinetic(body.shape, {.vx = 1.0});
    }

    // FloraV3 crowns along one row: an 8 kg founder below 2.7 m high canopy, the 64 kg tall
    // witness at it, and three founders whose mouth is one double below, exactly on and above 0.55 m.
    auto grid = flora_v3::World{};
    grid.reset(64, 64, 1.0, 1729, {});
    for (auto& c : grid.cells) c.rain = 900;
    const std::array<int, 5> bands{4, 4, 2, 2, 2};
    std::array<int, 5> seats{};
    for (int i = 0; i < 5; ++i) {
        seats[i] = flora_v3::kSlots * (56 * grid.width + 8 + 12 * i);
        grid.plants[seats[i]] = plan_tree(static_cast<flora_v3::Id>(i + 1), 40, bands[i]);
    }
    grid.publish(nullptr);
    grid.open_ledger();
    registry.ctx().insert_or_assign(FloraV3View{&grid});
    std::array<entt::entity, 5> browsers{};
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(grid.morphology[seats[i]].browse_floor, flora_v3::kLevels[bands[i]]);
        auto budget = i == 1 ? plan_budget(64000, 0) : plan_budget(8000, 0);
        budget.charge_uJ /= 2;
        browsers[i] = spawn(i == 1 ? kPlanTall : kPlanFounder, budget);
        place(browsers[i], grid.anchor_x(seats[i]), grid.anchor_z(seats[i]));
    }
    const double band = flora_v3::kLevels[2];
    registry.get<BiomechanicsV2>(browsers[2]).geometry.reach_height_m = std::nextafter(band, 0.0);
    registry.get<BiomechanicsV2>(browsers[3]).geometry.reach_height_m = band;
    registry.get<BiomechanicsV2>(browsers[4]).geometry.reach_height_m = std::nextafter(band, 2.0);

    // Replica 0 carries gut food for a brood it builds while turning.
    for (const auto& lane : lanes) {
        if (lane.replica == 0) registry.get<BiomechanicsV2>(lane.entity).food_g = 2000;
    }
    CarcassSystem carcasses;
    carcasses.publish(registry);
    auto& field = *registry.ctx().get<CarcassField*>();
    field.initialize_v2(registry);
    EXPECT_GE(registry.view<BiomechanicsV2>().size(), 96U);

    // The motor's dry founder lane against the same coefficients stepped directly.
    const auto twin_entity = lanes[2].entity;
    const auto twin_shape = registry.get<BiomechanicsV2>(twin_entity).shape;
    const auto twin_geometry = registry.get<BiomechanicsV2>(twin_entity).geometry;
    bio::Motion twin;
    auto twin_charge = registry.get<BiomechanicsV2>(twin_entity).budget.charge_uJ;

    const auto airborne_charge = registry.get<BiomechanicsV2>(airborne).budget.charge_uJ;
    const auto coaster_heat = registry.get<BiomechanicsV2>(coaster).heat_uJ;
    const auto coaster_kinetic = registry.get<BiomechanicsV2>(coaster).kinetic_uJ;
    std::vector<bio::Count> heat(lanes.size() + 6, 0);
    std::vector<entt::entity> tracked;
    for (const auto& lane : lanes) tracked.push_back(lane.entity);
    for (const auto entity : {tiny, giant, limp, eater, airborne, coaster}) tracked.push_back(entity);

    PlanAcceptanceRun run;
    DerivedStateRefreshSystem refresh;
    MotorSystem motor;
    FeedingSystem feeding;
    for (std::size_t tick = 0; tick < 3600 && !::testing::Test::HasFailure(); ++tick) {
        FrameCommandBuffer commands;
        SimulationContext context(registry, bio::dt, tick * bio::dt, tick, FramePhase::ResolveEcology, &commands,
                                  &world, nullptr, &app.jobs());
        refresh.tick(context);
        // Thrust, paid yaw and coast, twice; then thrust until the kills.
        const std::size_t phase = tick % 900;
        const bool coast = tick < 1800 && phase >= 700;
        const double throttle = tick >= 1800 ? 1.0 : phase < 450 ? 1.0 : 0.3;
        const double turn = tick < 1800 && phase >= 450 ? 1.0 : 0.0;
        for (const auto entity : tracked) {
            if (!registry.valid(entity)) continue;
            auto& decision = context.decisions().get_or_create(entity);
            decision.valid = !coast;
            decision.throttle = throttle;
            decision.turn = turn;
            decision.brake = 0.0;
        }
        for (const auto entity : browsers) {
            auto& decision = context.decisions().get_or_create(entity);
            decision.valid = true;
            decision.eat = true;
        }
        motor.tick(context);
        feeding.tick(context);

        if (tick < 450) {
            const auto load = bio::medium(twin_geometry, 0.0, std::hypot(twin.vx, twin.vy));
            twin_charge -= bio::step(twin_shape, load, twin, {load.force_N, 0.0, 0.0}, twin_charge).debit;
            EXPECT_EQ(registry.get<KinematicsComponent>(twin_entity).linear_velocity.x, twin.vx);
            EXPECT_EQ(registry.get<BiomechanicsV2>(twin_entity).budget.charge_uJ, twin_charge);
        }
        if (tick == 449) {
            std::array<std::array<double, 4>, 5> speed{};
            for (const auto& lane : lanes) {
                const auto& v = registry.get<KinematicsComponent>(lane.entity).linear_velocity;
                const auto& g = registry.get<BiomechanicsV2>(lane.entity).geometry;
                const double s = std::hypot(v.x, v.z);
                const auto index = std::find(kPlans.begin(), kPlans.end(), lane.plan) - kPlans.begin();
                speed[index][lane.medium] = s;
                if (lane.medium == 0) {
                    EXPECT_LE(s, 1.01 * g.dry.terminal_m_s);
                    if (g.leg_pairs == 0) {
                        EXPECT_LT(s, 0.61);
                    }
                } else if (lane.medium == 3) {
                    EXPECT_LE(s, 1.01 * g.wet.terminal_m_s);
                }
            }
            EXPECT_GT(speed[0][0], 5.0 * speed[1][0]);  // founder over legless on land
            EXPECT_GT(speed[2][0], 5.0 * speed[3][0]);  // tall over eel on land
            EXPECT_GT(speed[3][3], 2.0 * speed[0][3]);  // eel over founder in deep water
            EXPECT_GT(speed[1][3], 2.0 * speed[2][3]);  // legless over tall in deep water
        }
        if (tick == 1400) {
            // A funded brood built while rotating: the joined material starts at rest.
            for (const auto& lane : lanes) {
                if (lane.replica != 0) continue;
                auto& body = registry.get<BiomechanicsV2>(lane.entity);
                const auto kinetic = body.kinetic_uJ, before = body.heat_uJ;
                const double yaw = body.yaw_rate;
                constexpr int build = 2000;
                body.food_g -= build;
                body.budget.charge_uJ -= build * kBuildCost;
                body.budget.brood_g += build;
                body.heat_uJ += build * (kBuildCost - bio::tissue_energy);
                refresh_biomechanics(registry, lane.entity, body, 1.0);
                EXPECT_LE(body.kinetic_uJ, kinetic);
                EXPECT_LE(std::abs(body.yaw_rate), std::abs(yaw));
                EXPECT_EQ(body.heat_uJ - before, build * (kBuildCost - bio::tissue_energy) + kinetic - body.kinetic_uJ);
                EXPECT_NEAR(plan_volume(body.geometry), (8000 + build) * 1e-6, 1e-15);
            }
        }
        if (tick == 2700) {
            for (const auto& lane : lanes) {
                if (lane.replica == 1 && lane.medium == 0) {
                    defer_creature_death_settlement(context, lane.entity, DeathCause::PREDATION);
                }
            }
        }
        if (tick > 2700) {
            // Drain carcasses in unequal portions into the shell-free eater.
            for (auto& corpse : field.carcasses) {
                if (corpse.pool.grams == 0) continue;
                const auto portion = bio::take(corpse.pool, 1 + static_cast<int>((tick * 37) % 211));
                run.drained_g += portion.grams;
                accept_food(registry.get<BiomechanicsV2>(eater), portion);
                if (corpse.pool.grams == 0) {
                    EXPECT_EQ(corpse.pool.energy_uJ, 0);
                }
                break;
            }
        }
        commands.apply(registry);

        const auto balance = field.balance(registry);
        EXPECT_EQ(balance.grams, 0) << "tick " << tick;
        EXPECT_EQ(balance.energy_uJ, 0) << "tick " << tick;
        EXPECT_EQ(grid.residual(), flora_v3::Inventory{});
        EXPECT_EQ(field.forage_g, grid.exported[flora_v3::kC] / 4);
        EXPECT_EQ(field.forage_uJ, grid.exported[flora_v3::kEnergy] * (bio::plant_energy / 4));
        for (std::size_t i = 0; i < tracked.size(); ++i) {
            if (!registry.valid(tracked[i])) continue;
            const auto& body = registry.get<BiomechanicsV2>(tracked[i]);
            const auto& v = registry.get<KinematicsComponent>(tracked[i]).linear_velocity;
            EXPECT_GE(body.heat_uJ, heat[i]) << "body " << i << " tick " << tick;
            EXPECT_TRUE(std::isfinite(v.x) && std::isfinite(v.z) && std::isfinite(body.yaw_rate));
            heat[i] = body.heat_uJ;
        }
        const auto& still = registry.get<KinematicsComponent>(airborne).linear_velocity;
        EXPECT_EQ(still.x, 0.0);
        EXPECT_EQ(still.z, 0.0);
        EXPECT_EQ(registry.get<BiomechanicsV2>(airborne).budget.charge_uJ, airborne_charge);
        EXPECT_EQ(registry.get<KinematicsComponent>(limp).linear_velocity.x, 0.0);
        const auto& drifting = registry.get<BiomechanicsV2>(coaster);
        EXPECT_EQ(drifting.budget.charge_uJ, 0);
        EXPECT_EQ(drifting.heat_uJ - coaster_heat, coaster_kinetic - drifting.kinetic_uJ);
        if (tick % 600 == 599) {
            run.digests.push_back(digest_registry_state(registry));
            StateDigestBuilder flora;
            grid.append_state_digest(flora);
            run.flora.push_back(flora.finish());
        }
    }
    // The tall 64 kg mouth reaches 1.2 m foliage the 8 kg founder cannot; the gate is exact.
    EXPECT_EQ(registry.get<BiomechanicsV2>(browsers[0]).food_g, 0);
    EXPECT_GT(registry.get<BiomechanicsV2>(browsers[1]).food_g, 0);
    EXPECT_EQ(registry.get<BiomechanicsV2>(browsers[2]).food_g, 0);
    EXPECT_GT(registry.get<BiomechanicsV2>(browsers[3]).food_g, 0);
    EXPECT_GT(registry.get<BiomechanicsV2>(browsers[4]).food_g, 0);
    EXPECT_GT(run.drained_g, 8000);
    run.forage_g = field.forage_g;
    for (const auto [entity, body] : registry.view<const BiomechanicsV2>().each()) run.heat_uJ += body.heat_uJ;
    return run;
}

// A viewer bakes the unit-soma plan once per genome and expresses it per instance: scaled by
// soma_scale, the trunk dilated by brood_wide and sleeved by shell_sleeve. That split must rebuild
// the developed body to 0.1 mm across growth, brood, retained food and an unarmoured plan.
TEST(BiomechanicsV2, UnitSomaPlanTimesLiveExpressionReproducesDevelopedGeometry) {
    auto unarmoured = kPlanFounder;
    unarmoured.armour = 0.0f;
    const std::array<const genetics::BodyPlanGenes*, 5> plans{&kPlanFounder, &kPlanLegless, &kPlanTall, &kPlanEel,
                                                              &unarmoured};
    for (const auto* plan : plans) {
        const auto reference = bio::unit_soma(plan_budget(1000, 0), *plan).unit;
        for (const auto& [grams, brood, food] : {std::array{400, 0, 0}, std::array{1850, 0, 0}, std::array{8000, 3000, 0},
                                                 std::array{1850, 0, 2500}, std::array{8000, 1000, 2000}}) {
            const auto budget = plan_budget(grams, brood);
            const auto live = bio::develop(budget, *plan, food);
            const auto split = bio::unit_soma(budget, *plan, food);
            const auto& unit = split.unit;
            // The baked body depends on the plan alone.
            EXPECT_EQ(unit.length_m, reference.length_m);
            EXPECT_EQ(unit.com_x_m, reference.com_x_m);
            EXPECT_EQ(unit.trunk_width_m, reference.trunk_width_m);

            const double s = split.soma_scale, wide = split.brood_wide;
            double girth = 0.0, radius = std::numeric_limits<double>::infinity();
            for (int i = 0; i < unit.segment_count; ++i) {
                girth = std::max(girth, unit.segments[i].diameter_m);
                radius = std::min(radius, .5 * unit.segments[i].diameter_m);
            }
            EXPECT_NEAR(s * wide * girth, live.trunk_width_m, 1e-4);
            EXPECT_NEAR(s * unit.length_m, live.length_m, 1e-4);
            EXPECT_NEAR(s * unit.hip_m, live.hip_m, 1e-4);
            EXPECT_NEAR(s * (unit.hip_m + .5 * wide * girth + .6 * unit.neck_m + unit.head_radius_m), live.head_top_m,
                        1e-4);
            EXPECT_NEAR(s * wide * radius * split.shell_sleeve, live.shell_m, 1e-4);
            // Brood moves the centre of mass; the published origin offset puts the mouth back.
            const double origin_offset = unit.com_x_m * s - live.com_x_m;
            EXPECT_NEAR(s * unit.reach_forward_m + origin_offset, live.reach_forward_m, 1e-4);
            if (brood + food == 0) {
                EXPECT_EQ(wide, 1.0);
                EXPECT_NEAR(origin_offset, 0.0, 1e-9);
            } else {
                EXPECT_GT(wide, 1.0);
            }
            if (plan->armour == 0.0f) {
                EXPECT_EQ(split.shell_sleeve, 0.0);
                EXPECT_EQ(live.shell_m, 0.0);
            }
        }
    }
}

// Every expressed snapshot row rebuilds the published body envelope and support height from its
// unit-soma plan, with the plan layout the mesh baker uses (hip at 0.9 of the shortest leg).
TEST(BiomechanicsV2, SnapshotPublishesUnitSomaPlanAndLiveExpression) {
    sim_api::SimConfig config{};
    config.scenario_name = "product_viewer";
    config.serial_jobs = true;
    config.telemetry_enabled = false;
    sim_api::EvolutionSim sim(config);
    sim.tick_n(30);
    const auto snapshot = sim.build_world_snapshot();
    int expressed = 0;
    for (const auto& creature : snapshot.creatures) {
        const auto& t = creature.visual_traits;
        if (t.soma_scale <= 0.0F) continue;
        ++expressed;
        double girth = 0.0, length = 0.0, radius = std::numeric_limits<double>::infinity();
        double min_leg = std::numeric_limits<double>::infinity();
        for (int i = 0; i < t.segment_count; ++i) {
            const auto& segment = t.segments[i];
            girth = std::max<double>(girth, segment.girth);
            radius = std::min<double>(radius, .5 * segment.girth);
            length += segment.length;
            if (segment.legs) {
                min_leg = std::min<double>(min_leg, segment.leg_length);
                EXPECT_GE(segment.leg_thickness, segment.leg_length / 12 - 1e-7);
            }
        }
        const double s = t.soma_scale, wide = t.brood_wide, head = .35 * t.segments[0].girth;
        EXPECT_NEAR(t.hip_height, t.leg_pairs > 0 ? .9 * min_leg : 0.0, 1e-6);
        EXPECT_NEAR(s * wide * girth, t.body_width, 1e-4);
        EXPECT_NEAR(s * (length + .8 * t.neck_length + 2 * head + t.tail_length), t.body_length, 1e-4);
        EXPECT_NEAR(s * (t.hip_height + .5 * wide * girth + .6 * t.neck_length + head), t.body_height, 1e-4);
        EXPECT_NEAR(s * (t.hip_height + .5 * wide * girth), creature.ground_clearance, 1e-4);
        EXPECT_NEAR(s * wide * radius * t.shell_sleeve, t.shell_thickness_m, 1e-4);
        if (t.armour == 0.0F) {
            EXPECT_EQ(t.shell_sleeve, 0.0F);
        }
    }
    EXPECT_GT(expressed, 0);
}

TEST(BiomechanicsV2, BodyPlan60sMultiMediumAndFloraAcceptance) {
    const auto serial = run_plan_acceptance(1);
    ASSERT_FALSE(::testing::Test::HasFailure());
    EXPECT_EQ(serial.digests.size(), 6U);
    EXPECT_EQ(run_plan_acceptance(4), serial);
}

}  // namespace
}  // namespace evolution::sim
