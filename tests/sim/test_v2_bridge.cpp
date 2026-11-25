#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/optics.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/energy_economy.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/flora_v2_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/state_digest.h"
#include "test_fixtures.h"

namespace evolution::sim {
namespace bridge_fixture {

namespace bio = biomechanics_v2;
namespace flora = flora_v2;

TEST(V2Bridge, MouthCommitsBasalLotsAndCarriesFundedSeed) {
    test::SimulationFixture fixture;
    auto& app = fixture.app();
    auto& registry = app.registry();
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->biomechanics_v2_enabled = true;
    tuning->flora_v2 = true;
    app.world().set_evolution_tuning(std::move(tuning));
    const auto genome = fixture.storage().create_random(19, {.biomechanics_v2 = true});
    const auto actor = fixture.spawn_herbivore({0.5, 0.0, 0.5}, genome);
    auto& body = registry.get<BiomechanicsV2>(actor);
    body.budget.grams = 1850;
    body.budget.allocation = bio::reference_genome();
    body.budget.charge_uJ = bio::capacity(body.budget.grams, body.budget.allocation) / 2;
    refresh_biomechanics(registry, actor, body, 1.0);
    registry.get<DietComponent>(actor).type = DietType::Herbivore;
    registry.get<FeedingIntent>(actor).request_eat = true;

    flora::World grid;
    grid.reset(1, 1, 1.0, 3, {});
    auto& plant = grid.seats[0];
    plant.id = 1;
    plant.g = flora::genome(1);
    const double reach = bio::visual(body.budget, body.shape).width_m;
    // One short fruiting stem and a taller one with foliage above the mouth.
    plant.live = {2, 3, 1, 2, 0, 0, 2, 8};
    while (flora::express(plant).height > reach) --plant.live[flora::wood];
    grid.next_id = 2;
    grid.publish(nullptr);
    grid.open_ledger();
    registry.ctx().insert_or_assign(FloraV2View{&grid});
    CarcassField ledger;
    ledger.initialize_v2(registry);
    registry.ctx().insert_or_assign(&ledger);

    DerivedStateRefreshSystem refresh;
    FeedingSystem feeding;
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                              FramePhase::ResolveEcology, nullptr, &app.world());
    refresh.tick(context);
    for (int tick = 0; tick < 480; ++tick) feeding.tick(context);
    const auto& gut = registry.get<GutSeedComponent>(actor);
    ASSERT_GT(gut.count, 0);
    ASSERT_NE(gut.packets[0].flora_packet_id, 0);
    EXPECT_EQ(plant.live[flora::fruit], 0);
    EXPECT_EQ(ledger.forage_g, grid.exported[flora::kC] / 4);
    EXPECT_EQ(ledger.forage_uJ, grid.exported[flora::kEnergy] * (bio::plant_energy / 4));
    EXPECT_EQ(ledger.balance(registry).grams, 0);
    EXPECT_EQ(ledger.balance(registry).energy_uJ, 0);
    EXPECT_TRUE(grid.balanced());
    grid.drop_packet(gut.packets[0].flora_packet_id, 0);
    EXPECT_TRUE(grid.balanced());

    // At the taller stem only basal foliage is within reach.
    plant.live = {2, 3, 1, 2, 0, 0, 0, 0};
    while (flora::express(plant).height <= reach) ++plant.live[flora::wood];
    ASSERT_LT(flora::express(plant).browse_floor, reach);
    grid.publish(nullptr);
    grid.open_ledger();
    for (int tick = 0; tick < 180; ++tick) feeding.tick(context);
    EXPECT_EQ(plant.live[flora::low], 0);
    EXPECT_EQ(plant.live[flora::high], 3);
    EXPECT_EQ(grid.morphology[0].browse_floor, grid.morphology[0].height);
    EXPECT_GT(grid.totals().browse_raises, 0);
    EXPECT_TRUE(grid.balanced());
    EXPECT_EQ(ledger.balance(registry).grams, 0);
    EXPECT_EQ(ledger.balance(registry).energy_uJ, 0);
}

TEST(V2Bridge, FloraRadianceAndFundedExposureReachRetina) {
    entt::registry registry;
    SimulationWorld world(registry);
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->brain_contract = BrainContractVersion::RawOpticsV1;
    tuning->flora_v2 = true;
    tuning->biomechanics_v2_enabled = true;
    world.set_evolution_tuning(std::move(tuning));

    flora::World grid;
    grid.reset(5, 1, 1.0, 3, {});
    registry.ctx().insert_or_assign(FloraV2View{&grid});
    grid.cells[4].humus = 20;
    grid.irradiance[4] = .5;
    const auto eye = registry.create();
    registry.emplace<TransformComponent>(eye, TransformComponent{Vec3{0.5, 0.0, 0.5}});
    registry.emplace<HeadingComponent>(eye, HeadingComponent{.forward = Vec3{1.0, 0.0, 0.0}});
    registry.emplace<VisionComponent>(eye, VisionComponent{.fov_degrees = 1, .num_rays = 1, .max_range = 4.0});
    registry.emplace<MetabolismComponent>(eye);
    auto& retina = registry.emplace<RawOpticsComponent>(eye);
    auto& body = registry.emplace<BiomechanicsV2>(eye);
    body.budget = {1850, 32, 0, bio::reference_genome()};
    body.shape = bio::express(body.budget);
    VisionSystem vision;
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
    vision.tick(context);
    ASSERT_EQ(retina.previous_ray_count, 1);
    auto expected = flora::soil_color(20);
    for (double& band : expected) band *= .5;
    EXPECT_EQ(retina.retina[0], expected);
    EXPECT_EQ(body.budget.charge_uJ, 0);
    EXPECT_EQ(body.heat_uJ, 32);
    EXPECT_EQ(body.optical_ops, 32);

    auto& plant = grid.seats[2];
    plant.id = 1;
    plant.g = flora::genome(3);
    plant.live = {16, 16, 1, 10, 0, 0, 0, 0};
    grid.publish(nullptr);
    retina.previous_ray_count = 0;
    body.budget.charge_uJ = 32;
    vision.tick(context);
    const auto leaf = retina.retina[0];
    EXPECT_NEAR(leaf[0], grid.morphology[2].leaf_r, 1e-7);
    EXPECT_NEAR(leaf[1], grid.morphology[2].leaf_g, 1e-7);
    EXPECT_NEAR(leaf[2], grid.morphology[2].leaf_b, 1e-7);
    plant.live[flora::fruit] = 32;
    grid.publish(nullptr);
    retina.previous_ray_count = 0;
    body.budget.charge_uJ = 32;
    vision.tick(context);
    EXPECT_GT(retina.retina[0][0], leaf[0]);
    EXPECT_EQ(body.heat_uJ, 96);
    EXPECT_EQ(body.budget.charge_uJ, 0);

    retina.previous_ray_count = 0;
    body.budget.charge_uJ = 31;
    vision.tick(context);
    EXPECT_EQ(retina.previous_ray_count, 0);
    EXPECT_EQ(body.budget.charge_uJ, 31);
    EXPECT_EQ(body.heat_uJ, 96);
}

TEST(V2Bridge, ProductViewerReplayAllPillars) {
    for (const bool enabled : {false, true}) {
        const std::string value = enabled ? "1" : "0";
        ScenarioRequest request{.scenario_name = "product_viewer"};
        for (const auto* flag : {"EVOL_RAW_OPTICS", "EVOL_BIOMECHANICS_V2", "EVOL_FLORA_V2", "EVOL_GAME_TRAILS",
                                 "EVOL_TWO_SCALE_SIGNALS", "EVOL_INTERMITTENT_WIND", "EVOL_FOLD_CHANGE_SCENT"})
            request.raw_overrides.push_back({flag, value, "test"});
        const auto scenario = resolve_scenario(request).scenario;
        std::vector<NamedStateDigest> baseline;
        for (const std::uint32_t workers : {1U, 4U}) {
            SimulationConfig config{};
            config.jobs.worker_count = workers;
            SimulationApp app(config);
            genetics::GenomeStorage genomes;
            setup_scenario(app, genomes, scenario);
            app.run_for_steps(1800);
            auto& registry = app.registry();
            if (enabled) {
                const auto* flora = registry.ctx().get<FloraV2View>().world;
                ASSERT_NE(flora, nullptr);
                EXPECT_TRUE(flora->balanced());
                const auto* carcasses = registry.ctx().get<CarcassField*>();
                EXPECT_EQ(carcasses->balance(registry).grams, 0);
                EXPECT_EQ(carcasses->balance(registry).energy_uJ, 0);
                EXPECT_EQ(carcasses->forage_g, flora->exported[flora::kC] / 4);
                EXPECT_EQ(carcasses->forage_uJ, flora->exported[flora::kEnergy] * (bio::plant_energy / 4));
                EXPECT_GT(carcasses->forage_g, 0);
            }
            auto digest = digest_registry_state(registry);
            for (const auto& part : {digest_live_ai_state(registry, app.ai_state()),
                                     digest_environment_state(app.world()),
                                     digest_world_control_state(app.world()),
                                     app.scheduler().state_digests()})
                digest.insert(digest.end(), part.begin(), part.end());
            if (workers == 1) baseline = std::move(digest);
            else EXPECT_EQ(digest, baseline);
        }
    }
}

}  // namespace bridge_fixture
}  // namespace evolution::sim
