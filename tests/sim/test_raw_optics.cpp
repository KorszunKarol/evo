#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <memory>

#include "evolution/genetics/brain_affinity.h"
#include "evolution/genetics/derived_traits.h"
#include "evolution/genetics/rng.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/brain_contract.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/optics.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/energy_economy.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/reproduction_system.h"
#include "genome_generated.h"
#include "test_fixtures.h"

namespace evolution::sim {
namespace {

constexpr double kOpticalTick = 1.0 / 60.0;

void set_raw_optics(SimulationWorld& world) {
    auto tuning = std::make_unique<EvolutionTuning>();
    world.set_evolution_tuning(std::move(tuning));
}

std::array<float, kBilateralInputCount> optical_inputs(const BilateralOpticalPorts& pools) {
    std::array<float, kBilateralInputCount> inputs{};
    for (std::size_t band = 0; band < pools[0].size(); ++band) {
        const float scale = band < 3 ? 1.0f : 1.0f / 255.0f;
        inputs[kRawOpticalInputStart + 2 * band] = pools[0][band] * scale;
        inputs[kRawOpticalInputStart + 2 * band + 1] = pools[1][band] * scale;
    }
    return inputs;
}

TEST(RawOptics, StaticMetamerAndLabelBlindGeometry) {
    const OpticalRgb ground{0.12, 0.70, 0.12};
    const OpticalRgb blue{0.12, 0.70, 0.76};
    const OpticalFootprintV1 view{blue, blue, ground, ground};
    for (std::uint64_t tick = 0; tick < 4096; ++tick) {
        const auto ticket = optical_tickets(611, tick, 0);
        EXPECT_EQ(expose(view, 1.0, ticket), OpticalPorts{});
        EXPECT_EQ(expose(view, 0.0, ticket)[2], 1);
    }

    const auto evaluate = [](std::uint64_t debug_id, DietType diet, double energy,
                             std::uint32_t rays, double reflection) {
        entt::registry registry;
        SimulationWorld world(registry);
        set_raw_optics(world);
        world.initialize_spatial_indexes(2.0, 16, 16, 2.0);
        const auto observer = registry.create();
        registry.emplace<TransformComponent>(observer, TransformComponent{Vec3{3.0, 0.0, 3.0}});
        registry.emplace<MetabolismComponent>(observer);
        registry.emplace<VisionComponent>(observer, VisionComponent{.num_rays = rays});
        registry.emplace<HeadingComponent>(observer, HeadingComponent{.forward = Vec3{0.8, 0, reflection * 0.6}});
        auto& optics = registry.emplace<RawOpticsComponent>(observer);
        optics.genome.red_receptor = 1.0;
        optics.ticket_seed = 6582;

        const auto target = registry.create();
        registry.emplace<TransformComponent>(target, TransformComponent{Vec3{4.0, 0.0, 3.0 + reflection * 0.25}});
        registry.emplace<MetabolismComponent>(target, MetabolismComponent{.energy = energy});
        registry.emplace<DietComponent>(target, DietComponent{diet});
        registry.emplace<EntityStableIdComponent>(target, EntityStableIdComponent{.id = debug_id});
        auto& target_optics = registry.emplace<RawOpticsComponent>(target);
        target_optics.genome = {.red_pigment = 1.0, .middle_albedo = 1.0};
        DerivedStateRefreshSystem refresh;
        VisionSystem vision;
        SimulationContext context(registry, kOpticalTick, 0.0, 0, FramePhase::RefreshDerivedState,
                                  nullptr, &world);
        refresh.tick(context);
        vision.tick(context);
        registry.get<TransformComponent>(target).position.x += 0.125;
        SimulationContext moved(registry, kOpticalTick, kOpticalTick, 1, FramePhase::RefreshDerivedState,
                                nullptr, &world);
        refresh.tick(moved);
        vision.tick(moved);

        genetics::Pcg32 rng(51);
        const auto brain = genetics::CompileAffinityBrain(genetics::CreateFounderAffinityBrain(rng, false, true));
        genetics::AffinityBrainState state;
        std::array<float, kBilateralOutputCount> outputs{};
        genetics::StepAffinityBrain(brain, state, optical_inputs(optics.pools), 0.1f, outputs, true);
        return std::pair{optics.pools, outputs};
    };

    bool observed_surface = false;
    for (std::uint32_t rays = 1; rays <= 9; ++rays) {
        const auto grazer = evaluate(50, DietType::Herbivore, 4.0, rays, 1.0);
        const auto hunter = evaluate(919, DietType::Carnivore, 0.0, rays, 1.0);
        const auto mirror = evaluate(50, DietType::Herbivore, 4.0, rays, -1.0);
        EXPECT_EQ(grazer, hunter);
        EXPECT_EQ(grazer.first[0], mirror.first[1]);
        EXPECT_EQ(grazer.first[1], mirror.first[0]);
        for (std::size_t i = 0; i < grazer.second.size(); ++i) {
            EXPECT_EQ(grazer.second[i], mirror.second[i] * kOutputMirror[i].sign);
        }
        observed_surface |= grazer.first != BilateralOpticalPorts{};
    }
    EXPECT_TRUE(observed_surface);
}

TEST(RawOptics, MirrorTicketsSwapPoolsAndPreserveMotorParity) {
    const OpticalRgb surround{0.12, 0.18, 0.12};
    const OpticalGenomeV1 coat{.red_pigment = 0.72, .middle_albedo = 0.93, .stripe_contrast = 0.78};
    genetics::Pcg32 rng(53);
    const auto brain = genetics::CompileAffinityBrain(genetics::CreateFounderAffinityBrain(rng, false, true));
    bool observed_turn = false;
    for (std::size_t n = 1; n <= 9; ++n) {
        genetics::AffinityBrainState left_state, right_state;
        for (std::uint64_t tick = 0; tick < 50; ++tick) {
            BilateralOpticalPorts original{}, reflection{};
            for (std::size_t ray = 0; ray < n; ++ray) {
                const auto opposite = n - 1 - ray;
                const OpticalFootprintV1 footprint{
                    coat.coat(-1.0), coat.coat(1.0), surround,
                    coat.coat(ray % 2 == 0 ? 1.0 : -1.0),
                    static_cast<double>((ray + tick) % 7) / 6.0, 1.0 / static_cast<double>(n),
                };
                const auto ticket = optical_tickets(81, tick, std::min(ray, opposite));
                pool_optical_ray(original, expose(footprint, 0.8, ticket), ray, n);
                pool_optical_ray(reflection, expose(footprint, 0.8, ticket), opposite, n);
            }
            ASSERT_EQ(original[0], reflection[1]);
            ASSERT_EQ(original[1], reflection[0]);
            std::array<float, kBilateralOutputCount> left{}, right{};
            genetics::StepAffinityBrain(brain, left_state, optical_inputs(original), 0.1f, left, true);
            genetics::StepAffinityBrain(brain, right_state, optical_inputs(reflection), 0.1f, right, true);
            const auto attack = static_cast<std::size_t>(OutputPort::Attack);
            const auto turn = static_cast<std::size_t>(OutputPort::Turn);
            EXPECT_EQ(left[attack], right[attack]);
            EXPECT_EQ(left[turn], -right[turn]);
            observed_turn |= left[turn] != 0.0f;
        }
    }
    EXPECT_TRUE(observed_turn);
}

TEST(RawOptics, CourtshipUsesFourVisibleContactFramesAndFundedBirths) {
    test::SimulationFixture fixture;
    auto& world = fixture.app().world();
    auto& registry = fixture.app().registry();
    set_raw_optics(world);

    TerrainConfig terrain_config{};
    terrain_config.width_cells = 5;
    terrain_config.height_cells = 5;
    terrain_config.cell_size = 0.25;
    terrain_config.elevation_scale = 0.0;
    auto terrain = std::make_unique<Terrain>(terrain_config);
    auto& heights = const_cast<std::vector<double>&>(terrain->samples());
    std::fill(heights.begin(), heights.end(), 0.0);
    world.set_terrain(std::move(terrain));

    const auto genome = fixture.storage().create_random(31);
    const auto a = fixture.spawn_herbivore(Vec3{0.375, 0.0, 0.5}, genome);
    const auto b = fixture.spawn_herbivore(Vec3{0.625, 0.0, 0.5}, genome);
    for (const auto parent : {a, b}) {
        registry.get<ReproductionComponent>(parent).reserve_horizon_s = 0.0;
        auto& optical = registry.get_or_emplace<RawOpticsComponent>(parent);
        optical.ticket_seed = 400 + entt::to_integral(parent);
        optical.courtship.tolerance = 2;
        optical.genome.middle_albedo = (0.70 - 0.10) / 0.68;
    }
    // Adult soma, one full brood and a full charge every tick: only courtship can gate a birth.
    const auto ready = [&](entt::entity parent) {
        auto& body = registry.get<BiomechanicsV2>(parent);
        body.budget.grams = static_cast<int>(std::round(1000.0 * body.budget.allocation.adult_kg));
        body.budget.brood_g = body.birth_g;
        body.budget.charge_uJ = biomechanics_v2::capacity(body.budget.grams, body.budget.allocation);
        project_charge(body, registry.get<MetabolismComponent>(parent));
        registry.get<LifecycleComponent>(parent).reproduction_allowed = true;
        registry.get<ReproductionComponent>(parent).timer = 0.0;
    };

    ReproductionSystem reproduction(fixture.storage(), genetics::ReproConfig{}, 111);
    reproduction.set_freeze_evolution(true);
    DerivedStateRefreshSystem refresh;
    std::array<int, 3> births{};
    std::array<int, 2> hits{};

    for (std::uint64_t tick = 0; tick < 3600; ++tick) {
        const auto treatment = static_cast<std::size_t>(tick / 1200);
        if (tick == 1200) registry.get<RawOpticsComponent>(b).genome.middle_albedo = (0.18 - 0.10) / 0.68;
        if (tick == 2400) {
            for (std::size_t row = 0; row < 5; ++row) heights[5 * row + 2] = 2.0;
        }
        ready(a);
        ready(b);
        if (treatment == 1) {
            const auto a_ticket = optical_tickets(registry.get<RawOpticsComponent>(a).ticket_seed, tick,
                                                  kMaxOpticalRays + 1);
            const auto b_ticket = optical_tickets(registry.get<RawOpticsComponent>(b).ticket_seed, tick,
                                                  kMaxOpticalRays + 1);
            hits[0] += a_ticket.green < 0.78;
            hits[1] += b_ticket.green < 0.78;
        }
        const bool completed = tick % 4 == 3;
        // Light coats accept each other; a dark coat is rejected unless few green frames were
        // seen; a ridge between them hides every frame.
        const bool expected_birth = completed && treatment < 2 && (treatment == 0 || (hits[0] <= 2 && hits[1] <= 2));

        SimulationContext context(registry, kOpticalTick, tick * kOpticalTick, tick, FramePhase::ResolveEcology,
                                  nullptr, &world);
        context.decisions().get_or_create(a).courtship = true;
        context.decisions().get_or_create(b).courtship = true;
        if (tick >= 1199) refresh.tick(context);
        reproduction.tick(context);
        entt::entity child = entt::null;
        for (auto entity : registry.view<GenomeHandleComponent>()) {
            if (entity != a && entity != b) child = entity;
        }
        ASSERT_EQ(child != entt::null, expected_birth) << "frame " << tick;
        if (expected_birth) {
            ++births[treatment];
            const auto& newborn = registry.get<BiomechanicsV2>(child);
            EXPECT_EQ(newborn.budget.grams, newborn.birth_g);
            EXPECT_GT(newborn.budget.charge_uJ, 0);
            EXPECT_EQ(registry.get<RawOpticsComponent>(child).mouth.expiry, (std::array<std::uint64_t, 2>{}));
            registry.destroy(child);
        }
        if (completed) hits = {};
    }
    EXPECT_EQ(births[0], 300);
    EXPECT_GT(births[1], 0);
    EXPECT_LT(births[1], births[0]);
    EXPECT_EQ(births[2], 0);
}

}  // namespace
}  // namespace evolution::sim
