#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <numeric>
#include <utility>
#include <vector>

#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/flora_v3.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/state_digest.h"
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

}  // namespace
}  // namespace evolution::sim
