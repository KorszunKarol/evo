#include <gtest/gtest.h>

#include <numeric>

#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/state_digest.h"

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
    EXPECT_NEAR(bio::oral_rate(skull, jaws, bio::surface_resistance(soft), false), 345.600, .001);
    EXPECT_NEAR(bio::oral_rate(skull, jaws, bio::surface_resistance(plated), false), 71.136, .001);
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

TEST(BiomechanicsV2, TransfersBroodAndChargeThenSettlesDeathWithoutResidual) {
    SimulationApp app;
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->biomechanics_v2_enabled = true;
    app.world().set_evolution_tuning(std::move(tuning));
    genetics::GenomeStorage genomes;
    const auto id = genomes.create_random(19, {.biomechanics_v2 = true});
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
        .raw_overrides = {{"EVOL_BIOMECHANICS_V2", "1", "test"}},
    };
    auto scenario = resolve_scenario(request).scenario;
    ASSERT_TRUE(scenario.biomechanics_v2_enabled);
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
