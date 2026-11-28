// The modern stack enabled together: FloraV3, BiomechanicsV2, RawOpticsV1, carcasses, scent and
// game trails. These tests hold the seams between the pillars: animal nitrogen returns to the
// FloraV3 ledger exactly, fallen fruit is visible and touchable, and the whole stack replays
// bit for bit across worker counts.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/optics.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/creature_death_settlement.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/compaction_grid.h"
#include "evolution/sim/environment/environment_colors.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/scent_field.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/scent_system.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/state_digest.h"
#include "test_fixtures.h"

namespace evolution::sim {
namespace canonical_stack {

namespace bio = biomechanics_v2;
namespace flora = flora_v3;

flora::World land(int width, int depth) {
    flora::World w;
    w.reset(width, depth, 1.0, 1729, {});
    for (auto& c : w.cells) c.rain = 900;
    return w;
}

/// One BiomechanicsV2 herbivore over a 3 x 3 FloraV3 microcosm, with the V2 carcass ledger.
struct StackMicrocosm {
    test::SimulationFixture fixture;
    flora::World grid = land(3, 3);
    CarcassSystem carcasses{};
    entt::entity actor{entt::null};

    StackMicrocosm() {
        auto& registry = fixture.app().registry();
        auto tuning = std::make_unique<EvolutionTuning>();
        tuning->flora_v3 = true;
        fixture.app().world().set_evolution_tuning(std::move(tuning));
        const auto genome = fixture.storage().create_random(19);
        actor = fixture.spawn_herbivore({1.5, 0.0, 1.5}, genome);
        auto& body = registry.get<BiomechanicsV2>(actor);
        body.budget.grams = 1850;
        body.budget.allocation = bio::reference_genome();
        body.budget.charge_uJ = bio::capacity(body.budget.grams, body.budget.allocation) / 2;
        refresh_biomechanics(registry, actor, body, 1.0);
        registry.get<DietComponent>(actor).type = DietType::Herbivore;
        registry.get<FeedingIntent>(actor).request_eat = true;
        registry.ctx().insert_or_assign(FloraV3View{&grid});
        carcasses.publish(registry);
        field().initialize_v2(registry);
    }
    CarcassField& field() { return **fixture.app().registry().ctx().find<CarcassField*>(); }
    SimulationContext context(std::uint64_t tick, FrameCommandBuffer* commands = nullptr) {
        return {fixture.app().registry(), 1.0 / 60.0, 0.0, tick, FramePhase::ResolveEcology, commands,
                &fixture.app().world()};
    }
    void expect_closed() {
        EXPECT_TRUE(grid.balanced());
        EXPECT_EQ(grid.residual(), flora::Inventory{});
        EXPECT_EQ(field().balance(fixture.app().registry()).grams, 0);
        EXPECT_EQ(field().balance(fixture.app().registry()).energy_uJ, 0);
    }
};

// Graze -> body -> death -> V2 carcass -> mineralisation -> FloraV3 mineral store. Every grazed N
// quantum comes back as exactly one imported quantum, with all four FloraV3 residuals and the
// body ledger (grams, microjoules) at zero throughout.
TEST(CanonicalStack, GrazedNitrogenReturnsToFloraV3ThroughCarcassExactly) {
    StackMicrocosm m;
    auto& registry = m.fixture.app().registry();
    auto& herb = m.grid.plants[8];
    herb.id = 3;
    herb.roots = 20;
    herb.leaf[0] = 60;
    m.grid.publish(nullptr);
    m.grid.open_ledger();
    {
        DerivedStateRefreshSystem refresh;
        FeedingSystem feeding;
        auto context = m.context(0);
        refresh.tick(context);
        for (int tick = 0; tick < 600; ++tick) feeding.tick(context);
    }
    const flora::Q grazed = m.grid.exported[flora::kN];
    ASSERT_GT(grazed, 0);
    const double gut = registry.get<DigestionComponent>(m.actor).nitrogen_by_plant_species[0];
    EXPECT_EQ(gut, static_cast<double>(grazed) * flora::kLotNitrogen);  // 1/32 steps are exact
    m.expect_closed();

    FrameCommandBuffer commands;
    auto death = m.context(1, &commands);
    defer_creature_death_settlement(death, m.actor, DeathCause::STARVATION);
    commands.apply(registry);
    ASSERT_FALSE(registry.valid(m.actor));
    ASSERT_EQ(m.field().carcasses.size(), 1U);
    EXPECT_EQ(m.field().carcasses[0].nitrogen, gut);
    EXPECT_EQ(m.grid.imported[flora::kN], 0);
    m.expect_closed();

    const auto* soil = m.fixture.app().world().soil_volume();
    const double soil_before = soil != nullptr ? soil->total_nitrogen() : 0.0;
    int rounds = 0;
    for (std::uint64_t tick = 1800; !m.field().carcasses.empty(); tick += 1800, ++rounds) {
        auto context = m.context(tick);
        m.carcasses.tick(context);
        m.expect_closed();
        ASSERT_LT(rounds, 400);
    }
    EXPECT_EQ(m.grid.imported[flora::kC], 4 * grazed);
    EXPECT_EQ(m.grid.imported[flora::kN], grazed);
    EXPECT_EQ(m.grid.imported[flora::kWater], grazed);
    EXPECT_EQ(m.grid.imported[flora::kEnergy], 0);
    EXPECT_LT(std::abs(m.grid.import_carry), 1e-6);
    if (soil != nullptr) {
        EXPECT_EQ(soil->total_nitrogen(), soil_before) << "FloraV3 takes it, not the legacy soil";
    }
    std::printf("[N-LOOP] grazed=%lld quanta (%.6f animal N) imported=%lld carry=%.3g mineralisation rounds=%d\n",
                static_cast<long long>(grazed), gut, static_cast<long long>(m.grid.imported[flora::kN]),
                m.grid.import_carry, rounds);
}

struct EyeMicrocosm {
    entt::registry registry;
    SimulationWorld world{registry};
    flora::World grid = land(8, 3);
    entt::entity eye{entt::null};
    VisionSystem vision;

    explicit EyeMicrocosm(int rays) {
        auto tuning = std::make_unique<EvolutionTuning>();
        tuning->flora_v3 = true;
        world.set_evolution_tuning(std::move(tuning));
        registry.ctx().insert_or_assign(FloraV3View{&grid});
        grid.publish(nullptr);
        eye = registry.create();
        registry.emplace<TransformComponent>(eye, TransformComponent{Vec3{0.5, 0.0, 1.5}});
        registry.emplace<HeadingComponent>(eye, HeadingComponent{.forward = Vec3{1.0, 0.0, 0.0}});
        registry.emplace<VisionComponent>(
            eye, VisionComponent{.fov_degrees = 1.0 * rays, .num_rays = static_cast<std::uint32_t>(rays), .max_range = 6.0});
        registry.emplace<MetabolismComponent>(eye);
        registry.emplace<RawOpticsComponent>(eye);
        auto& body = registry.emplace<BiomechanicsV2>(eye);
        body.budget = {1850, 32, 0, bio::reference_genome()};
        body.shape = bio::express(body.budget);
    }
    RawOpticsComponent& look(double x) {
        registry.get<TransformComponent>(eye).position = Vec3{x, 0.0, 1.5};
        auto& retina = registry.get<RawOpticsComponent>(eye);
        retina.previous_ray_count = 0;
        auto& body = registry.get<BiomechanicsV2>(eye);
        body.budget.charge_uJ = 32 * static_cast<bio::Count>(registry.get<VisionComponent>(eye).num_rays);
        SimulationContext context(registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
        vision.tick(context);
        return retina;
    }
    /// A fallen fruit with `pulp` lots, dropped from a seat of cell (3, 1) onto cell (cx, 1).
    void drop(int cx, int pulp) {
        grid.packets[2 * (8 + 3)] = {77, 1, {}, 8 + cx, flora::kEmbryoLots, 1, grid.round + 1 + flora::kFallenRounds,
                                     false, true, pulp};
    }
};

TEST(CanonicalStack, RawOpticsSeesAndTouchesFallenFruitPackets) {
    EyeMicrocosm m(1);
    // Bare ground first: the one ray ends on the litter-free soil at full irradiance.
    const auto bare = m.look(0.5).retina[0];
    const auto soil = soil_color(0.0);
    EXPECT_NEAR(bare[0], soil[0], 1e-9);
    EXPECT_FALSE(m.registry.get<RawOpticsComponent>(m.eye).plant_touch);

    // A 40 g fruit 3 m ahead fills the centre of the bin with pulp red.
    m.drop(3, 40);
    const auto& seen = m.look(0.5);
    ASSERT_EQ(seen.previous_ray_count, 1U);
    EXPECT_GT(seen.retina[0][0], bare[0] + 0.05) << "pulp is redder than soil";
    EXPECT_LT(seen.retina[0][1], bare[1]);
    EXPECT_FALSE(seen.plant_touch) << "3 m away is out of mouth reach";

    // Mouth reach (0.25 m without a collider) meets the landing cell's square, as the mouth does.
    EXPECT_TRUE(m.look(3.0 - 0.2).plant_touch);
    EXPECT_FALSE(m.look(3.0 - 0.3).plant_touch);

    // Swallowed (in a gut) or eaten down to no pulp: nothing to see or touch.
    m.grid.packets[2 * (8 + 3)].due = flora::kInGut;
    EXPECT_FALSE(m.look(3.0 - 0.2).plant_touch);
    EXPECT_NEAR(m.look(0.5).retina[0][0], bare[0], 1e-9);

    // Bilateral symmetry: a fruit dead ahead between two rays gives both the same radiance.
    EyeMicrocosm pair(2);
    pair.drop(3, 40);
    const auto& two = pair.look(0.5);
    ASSERT_EQ(two.previous_ray_count, 2U);
    EXPECT_EQ(two.retina[0], two.retina[1]);
    EXPECT_GT(two.retina[0][0], bare[0] + 0.01);
}

// The full stack on the product island, replayed at 1 and 4 workers. Midway, the herbivore that
// grazed the most FloraV3 nitrogen starves (its charge moves to heat, keeping the body ledger
// exact): its carcass must smell of meat, mineralise into FloraV3 and keep every ledger closed.
TEST(CanonicalStack, FullStackClosesLedgersAndReplaysAcrossWorkers) {
    ScenarioRequest request{.scenario_name = "product_viewer"};
    // Zero overrides: the default product world is the canonical stack.
    const auto scenario = resolve_scenario(request).scenario;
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
        auto* carcasses = registry.ctx().get<CarcassField*>();
        const auto* scent = registry.ctx().find<ScentFieldsView>();
        ASSERT_NE(scent, nullptr);
        ASSERT_NE(scent->air, nullptr);

        app.run_for_steps(900);
        entt::entity starving = entt::null;
        double most = 0.0;
        std::uint64_t lowest = 0;
        for (const auto [entity, body, digestion, id] :
             registry.view<BiomechanicsV2, DigestionComponent, EntityStableIdComponent>().each()) {
            const double n = digestion.nitrogen_by_plant_species[0];
            if (n > most || (n == most && n > 0.0 && id.id < lowest)) {
                most = n;
                lowest = id.id;
                starving = entity;
            }
        }
        ASSERT_TRUE(starving != entt::null) << "some herbivore grazed FloraV3 by step 900";
        auto& body = registry.get<BiomechanicsV2>(starving);
        body.heat_uJ += body.budget.charge_uJ;
        body.budget.charge_uJ = 0;
        project_charge(body, registry.get<MetabolismComponent>(starving));

        const std::size_t corpses_before = carcasses->carcasses.size();
        app.run_for_steps(1);
        EXPECT_FALSE(registry.valid(starving));
        ASSERT_GT(carcasses->carcasses.size(), corpses_before);
        // Carcass odour: one step's meat emission covers at least what the carcasses release
        // (meat on them only shrinks within the step, so the lower of the two bounds holds).
        const auto release = [&] {
            double total = 0.0;
            for (const auto& c : carcasses->carcasses)
                total += scent->config->air_emission_per_kg_s * c.energy / carcasses->config.energy_per_kg / 60.0;
            return total;
        };
        const double before = release();
        const double emitted = scent->air->emitted(AirChannel::Meat);
        app.run_for_steps(1);
        const double expected = std::min(before, release());
        EXPECT_GT(expected, 0.0);
        EXPECT_GE(scent->air->emitted(AirChannel::Meat) - emitted, expected * (1.0 - 1e-9));

        app.run_for_steps(1000);  // crosses the tick-1800 carcass mineralisation
        EXPECT_GT(flora->imported[flora::kN], 0) << "carcass nitrogen returned to FloraV3";
        EXPECT_EQ(flora->imported[flora::kC], 4 * flora->imported[flora::kN]) << "carcass carbon returned stoichiometrically";
        EXPECT_EQ(flora->imported[flora::kWater], flora->imported[flora::kN]) << "carcass water returned stoichiometrically";
        EXPECT_EQ(flora->residual(), flora::Inventory{});
        EXPECT_TRUE(flora->balanced());
        EXPECT_GT(flora->live_plants(), 0U);
        EXPECT_EQ(carcasses->balance(registry).grams, 0);
        EXPECT_EQ(carcasses->balance(registry).energy_uJ, 0);
        EXPECT_GT(flora->totals().bites, 0) << "live FloraV3 grazing";
        double compaction = 0.0;
        for (const auto& c : flora->cells) compaction = std::max(compaction, c.compaction);
        EXPECT_GT(compaction, 0.0) << "game trails seal FloraV3 ground";
        std::printf("[FULL-STACK w=%u] bites=%lld imported_N=%lld exported_N=%lld carcasses=%zu max_compaction=%.4f\n",
                    workers, static_cast<long long>(flora->totals().bites),
                    static_cast<long long>(flora->imported[flora::kN]),
                    static_cast<long long>(flora->exported[flora::kN]), carcasses->carcasses.size(), compaction);

        auto digest = digest_registry_state(registry);
        for (const auto& part : {digest_live_ai_state(registry, app.ai_state()), digest_environment_state(app.world()),
                                 digest_world_control_state(app.world()), app.scheduler().state_digests()})
            digest.insert(digest.end(), part.begin(), part.end());
        if (workers == 1) baseline = std::move(digest);
        else EXPECT_EQ(digest, baseline);
    }
}

// Live BiomechanicsV2 diet-scent separation: a plant-browsing V2 creature emits pure plant odour
// (meat_share == 0) while a carcass-scavenging V2 creature gets MeatIntakeComponent populated and
// emits pure meat odour (meat_share == 1) on both ground trails and airborne plumes.
TEST(CanonicalStack, BiomechanicsV2DietSeparatesPlantAndMeatScent) {
    StackMicrocosm m;
    auto& registry = m.fixture.app().registry();
    ScentConfig scent_cfg{};
    scent_cfg.enabled = true;
    scent_cfg.air_enabled = true;
    ScentSystem scent(scent_cfg, 16.0, 16.0, 1.0 / 60.0, 42);
    scent.publish(registry);

    // Plant-eating herbivore at (1.5, 1.5) over a lush herb.
    auto& herb = m.grid.plants[8];
    herb.id = 3;
    herb.roots = 20;
    herb.leaf[0] = 60;
    m.grid.publish(nullptr);
    m.grid.open_ledger();

    // Scavenger at (8.5, 8.5) beside a fresh carcass; neither actor starts with MeatIntakeComponent.
    const auto scav_genome = m.fixture.storage().create_random(29);
    const auto scavenger = m.fixture.spawn_herbivore({8.5, 0.0, 8.5}, scav_genome);
    auto& scav_body = registry.get<BiomechanicsV2>(scavenger);
    scav_body.budget.grams = 1850;
    scav_body.budget.allocation = bio::reference_genome();
    scav_body.budget.allocation.fibre = 0.25;  // meat-capable gut
    scav_body.budget.charge_uJ = bio::capacity(scav_body.budget.grams, scav_body.budget.allocation) / 2;
    refresh_biomechanics(registry, scavenger, scav_body, 1.0);
    registry.get<FeedingIntent>(scavenger).request_eat = true;
    EXPECT_EQ(registry.try_get<MeatIntakeComponent>(m.actor), nullptr);
    EXPECT_EQ(registry.try_get<MeatIntakeComponent>(scavenger), nullptr);

    // Deposit a carcass right beside the scavenger.
    BiomechanicsV2 prey{};
    prey.budget = {1850, 0, 0, bio::reference_genome()};
    prey.shape = bio::express(prey.budget);
    prey.budget.charge_uJ = bio::capacity(prey.budget.grams, prey.budget.allocation) / 2;
    m.field().add_v2({8.6, 0.0, 8.5}, prey, 0, 1.0, false);

    DerivedStateRefreshSystem refresh;
    FeedingSystem feeding;
    auto ctx0 = m.context(0);
    refresh.tick(ctx0);
    for (int t = 1; t <= 120; ++t) {
        auto ctx = m.context(static_cast<std::uint64_t>(t));
        m.carcasses.tick(ctx);
        feeding.tick(ctx);
    }

    ASSERT_GT(registry.get<BiomechanicsV2>(m.actor).recent_plant_eu, 0.0);
    const auto* scav_meat = registry.try_get<MeatIntakeComponent>(scavenger);
    ASSERT_NE(scav_meat, nullptr) << "V2 carcass scavenging must populate MeatIntakeComponent";
    EXPECT_GT(scav_meat->recent_eu, 0.0);

    // Walk both actors 1 m in separate cells and let ScentSystem emit trails and air plumes.
    auto ctx_a = m.context(121);
    scent.tick(ctx_a);
    registry.get<TransformComponent>(m.actor).position.x += 0.5;
    registry.get<TransformComponent>(scavenger).position.x += 0.5;
    auto ctx_b = m.context(122);
    scent.tick(ctx_b);

    const auto* view = registry.ctx().find<ScentFieldsView>();
    ASSERT_NE(view, nullptr);
    ASSERT_NE(view->trail, nullptr);
    // Herbivore trail cell (1, 1): plant > 0, meat == 0.
    EXPECT_GT(view->trail->cell_value(TrailChannel::Plant, 1, 1, 122), 0.0);
    EXPECT_DOUBLE_EQ(view->trail->cell_value(TrailChannel::Meat, 1, 1, 122), 0.0);
    // Scavenger trail cell (8, 8): meat > 0, plant == 0.
    EXPECT_GT(view->trail->cell_value(TrailChannel::Meat, 8, 8, 122), 0.0);
    EXPECT_DOUBLE_EQ(view->trail->cell_value(TrailChannel::Plant, 8, 8, 122), 0.0);
}

}  // namespace canonical_stack
}  // namespace evolution::sim
