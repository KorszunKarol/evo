#include <gtest/gtest.h>

#include <memory>

#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/reproduction_system.h"
#include "test_fixtures.h"

using namespace evolution::sim;
using namespace evolution::sim::test;

class DensityReproductionFixture : public SimulationFixture {
public:
    void Initialize() { SetUp(); }
};

namespace {

void refresh_spatial_state(entt::registry& registry, SimulationWorld* world = nullptr) {
    DerivedStateRefreshSystem refresh;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, world);
    refresh.tick(context);
}

void use_low_offspring_cost_tuning(SimulationWorld& world) {
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->asexual_offspring_start_energy_fraction = 0.05;
    tuning->sexual_offspring_start_energy_fraction = 0.05;
    world.set_evolution_tuning(std::move(tuning));
}

}  // namespace

TEST(DensityReproduction, HighDensityIncreasesThresholdAndBlocksReproduction) {
    DensityReproductionFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    const auto gid = fixture.create_test_genome(1001);
    const entt::entity parent = fixture.spawn_herbivore({0.0, 0.0, 0.0}, gid);

    auto& parent_repro = registry.get<ReproductionComponent>(parent);
    parent_repro.timer = 0.0;
    parent_repro.energy_threshold = 50.0;
    parent_repro.density_sensitivity = 2.0;
    parent_repro.ideal_local_density = 2.0;
    parent_repro.density_query_radius = 3.0;
    parent_repro.critical_density_pressure = 0.5;
    auto& parent_met = registry.get<MetabolismComponent>(parent);
    parent_met.energy = 120.0;

    for (int i = 0; i < 10; ++i) {
        const entt::entity e = registry.create();
        registry.emplace<TransformComponent>(e, TransformComponent{Vec3{0.3 * i, 0.0, 0.0}});
        registry.emplace<MetabolismComponent>(e, MetabolismComponent{.energy = 20.0, .max_energy = 20.0, .basal_rate = 0.0});
    }

    auto& world = fixture.app().world();
    refresh_spatial_state(registry, &world);

    ReproductionSystem system(fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    system.set_asexual_fallback(true);

    const std::size_t before = registry.storage<entt::entity>().in_use();
    FrameCommandBuffer commands;
    SimulationContext ctx(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
    system.tick(ctx);
    const std::size_t after_tick = registry.storage<entt::entity>().in_use();
    commands.apply(registry);
    const std::size_t after_commit = registry.storage<entt::entity>().in_use();

    EXPECT_EQ(after_tick, before);
    EXPECT_EQ(after_commit, before);
}

TEST(DensityReproduction, LowDensityDoesNotPenalizeAsexualFallback) {
    DensityReproductionFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    const auto gid = fixture.create_test_genome(2002);
    const entt::entity parent = fixture.spawn_herbivore({0.0, 0.0, 0.0}, gid);
    registry.get_or_emplace<LifecycleComponent>(parent).reproduction_allowed = true;

    auto& parent_repro = registry.get<ReproductionComponent>(parent);
    parent_repro.timer = 0.0;
    parent_repro.energy_threshold = 40.0;
    parent_repro.density_sensitivity = 1.0;
    parent_repro.ideal_local_density = 8.0;
    parent_repro.density_query_radius = 3.0;
    parent_repro.critical_density_pressure = 10.0;
    auto& parent_met = registry.get<MetabolismComponent>(parent);
    parent_met.energy = 1000.0;

    auto& world = fixture.app().world();
    refresh_spatial_state(registry, &world);

    ReproductionSystem system(fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    system.set_asexual_fallback(true);

    const std::size_t before = registry.storage<entt::entity>().in_use();
    FrameCommandBuffer commands;
    SimulationContext ctx(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
    system.tick(ctx);
    const std::size_t after_tick = registry.storage<entt::entity>().in_use();
    commands.apply(registry);
    const std::size_t after_commit = registry.storage<entt::entity>().in_use();

    EXPECT_EQ(after_tick, before);
    EXPECT_GT(after_commit, before);
}

TEST(DensityReproduction, AtomicAsexualFundingPreservesParentReserve) {
    DensityReproductionFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    const auto gid = fixture.create_test_genome(2052);
    const entt::entity parent = fixture.spawn_herbivore({0.0, 0.0, 0.0}, gid);
    registry.get_or_emplace<LifecycleComponent>(parent).reproduction_allowed = true;

    auto& parent_repro = registry.get<ReproductionComponent>(parent);
    parent_repro.timer = 0.0;
    parent_repro.energy_threshold = 40.0;
    parent_repro.critical_density_pressure = 10.0;
    auto& parent_met = registry.get<MetabolismComponent>(parent);
    parent_met.energy = 45.0;
    parent_met.max_energy = 100.0;

    auto& world = fixture.app().world();
    refresh_spatial_state(registry, &world);

    ReproductionSystem system(fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    system.set_asexual_fallback(true);

    const std::size_t before = registry.storage<entt::entity>().in_use();
    FrameCommandBuffer commands;
    SimulationContext ctx(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
    system.tick(ctx);
    commands.apply(registry);

    EXPECT_EQ(registry.storage<entt::entity>().in_use(), before + 1);
    const auto& after_metabolism = registry.get<MetabolismComponent>(parent);
    double child_energy = 0.0;
    for (const entt::entity entity : registry.view<MetabolismComponent>()) {
        if (entity != parent) {
            child_energy += registry.get<MetabolismComponent>(entity).energy;
        }
    }
    EXPECT_DOUBLE_EQ(after_metabolism.energy + child_energy, 45.0);
    EXPECT_GT(after_metabolism.energy, 0.0);
    EXPECT_GT(child_energy, 0.0);
    EXPECT_LT(child_energy, 45.0);
}

TEST(DensityReproduction, FeedingExperienceGateBlocksReserveOnlyAsexualFallback) {
    DensityReproductionFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    const auto gid = fixture.create_test_genome(2102);
    const entt::entity parent = fixture.spawn_herbivore({0.0, 0.0, 0.0}, gid);
    registry.get_or_emplace<LifecycleComponent>(parent).reproduction_allowed = true;

    auto& parent_repro = registry.get<ReproductionComponent>(parent);
    parent_repro.timer = 0.0;
    parent_repro.energy_threshold = 40.0;
    parent_repro.density_sensitivity = 1.0;
    parent_repro.ideal_local_density = 8.0;
    parent_repro.density_query_radius = 3.0;
    parent_repro.critical_density_pressure = 10.0;
    auto& parent_met = registry.get<MetabolismComponent>(parent);
    parent_met.energy = 1000.0;
    registry.emplace_or_replace<FeedingExperienceComponent>(parent);

    auto& world = fixture.app().world();
    refresh_spatial_state(registry, &world);

    ReproductionSystem system(fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    system.set_asexual_fallback(true);
    system.set_min_successful_feeds(5);

    const std::size_t before = registry.storage<entt::entity>().in_use();
    FrameCommandBuffer blocked_commands;
    SimulationContext blocked_ctx(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::ResolveEcology, &blocked_commands, &world);
    system.tick(blocked_ctx);
    blocked_commands.apply(registry);
    EXPECT_EQ(registry.storage<entt::entity>().in_use(), before);

    registry.get<FeedingExperienceComponent>(parent).successful_feeds = 5;
    FrameCommandBuffer allowed_commands;
    SimulationContext allowed_ctx(
        registry, 1.0 / 60.0, 0.0, 1, FramePhase::ResolveEcology, &allowed_commands, &world);
    system.tick(allowed_ctx);
    allowed_commands.apply(registry);
    EXPECT_GT(registry.storage<entt::entity>().in_use(), before);

    bool found_child = false;
    for (auto entity : registry.view<GenomeHandleComponent, MetabolismComponent>()) {
        if (entity == parent) {
            continue;
        }
        found_child = true;
        const auto& child_metabolism = registry.get<MetabolismComponent>(entity);
        EXPECT_NEAR(child_metabolism.energy, child_metabolism.max_energy * 0.40, 1e-5);
        EXPECT_LE(child_metabolism.energy, child_metabolism.max_energy);
    }
    EXPECT_TRUE(found_child);
}

TEST(DensityReproduction, RecentFeedingGateBlocksStaleInitialFeast) {
    DensityReproductionFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    const auto gid = fixture.create_test_genome(2103);
    const entt::entity parent = fixture.spawn_herbivore({0.0, 0.0, 0.0}, gid);
    registry.get_or_emplace<LifecycleComponent>(parent).reproduction_allowed = true;

    auto& parent_repro = registry.get<ReproductionComponent>(parent);
    parent_repro.timer = 0.0;
    parent_repro.energy_threshold = 40.0;
    parent_repro.critical_density_pressure = 10.0;
    registry.get<MetabolismComponent>(parent).energy = 1000.0;

    auto& experience = registry.emplace_or_replace<FeedingExperienceComponent>(parent);
    for (std::uint64_t tick = 10; tick < 15; ++tick) {
        experience.record_successful_feed(tick);
    }

    auto& world = fixture.app().world();
    refresh_spatial_state(registry, &world);

    ReproductionSystem system(fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    system.set_asexual_fallback(true);
    system.set_min_successful_feeds(5);
    system.set_recent_successful_feed_gate(5, 500);

    const std::size_t before = registry.storage<entt::entity>().in_use();
    FrameCommandBuffer stale_commands;
    SimulationContext stale_ctx(
        registry, 1.0 / 60.0, 0.0, 900, FramePhase::ResolveEcology, &stale_commands, &world);
    system.tick(stale_ctx);
    stale_commands.apply(registry);
    EXPECT_EQ(registry.storage<entt::entity>().in_use(), before);

    for (std::uint64_t tick = 895; tick < 900; ++tick) {
        experience.record_successful_feed(tick);
    }
    FrameCommandBuffer fresh_commands;
    SimulationContext fresh_ctx(
        registry, 1.0 / 60.0, 0.0, 901, FramePhase::ResolveEcology, &fresh_commands, &world);
    system.tick(fresh_ctx);
    fresh_commands.apply(registry);
    EXPECT_GT(registry.storage<entt::entity>().in_use(), before);
}

TEST(DensityReproduction, LifecycleGateBlocksImmatureAsexualFallback) {
    DensityReproductionFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    const auto gid = fixture.create_test_genome(2202);
    const entt::entity parent = fixture.spawn_herbivore({0.0, 0.0, 0.0}, gid);

    auto& parent_lifecycle = registry.get_or_emplace<LifecycleComponent>(parent);
    parent_lifecycle.reproduction_allowed = false;

    auto& parent_repro = registry.get<ReproductionComponent>(parent);
    parent_repro.timer = 0.0;
    parent_repro.energy_threshold = 40.0;
    parent_repro.density_sensitivity = 1.0;
    parent_repro.ideal_local_density = 8.0;
    parent_repro.density_query_radius = 3.0;
    parent_repro.critical_density_pressure = 10.0;
    auto& parent_metabolism = registry.get<MetabolismComponent>(parent);
    parent_metabolism.energy = 120.0;

    auto& world = fixture.app().world();
    refresh_spatial_state(registry, &world);

    ReproductionSystem system(fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    system.set_asexual_fallback(true);

    const std::size_t before = registry.storage<entt::entity>().in_use();
    FrameCommandBuffer commands;
    SimulationContext ctx(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
    system.tick(ctx);
    commands.apply(registry);

    EXPECT_EQ(registry.storage<entt::entity>().in_use(), before)
        << "Immature creatures must survive into a reproductive stage before passing genes on";
}

TEST(DensityReproduction, DensityQueryRespectsRadius) {
    DensityReproductionFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    const auto gid = fixture.create_test_genome(3003);
    const entt::entity parent = fixture.spawn_herbivore({0.0, 0.0, 0.0}, gid);
    registry.get_or_emplace<LifecycleComponent>(parent).reproduction_allowed = true;

    auto& parent_repro = registry.get<ReproductionComponent>(parent);
    parent_repro.timer = 0.0;
    parent_repro.energy_threshold = 40.0;
    parent_repro.density_sensitivity = 2.0;
    parent_repro.ideal_local_density = 1.0;
    parent_repro.density_query_radius = 1.0;
    parent_repro.critical_density_pressure = 0.5;
    auto& parent_met = registry.get<MetabolismComponent>(parent);
    parent_met.energy = 120.0;

    const entt::entity far_dummy = registry.create();
    registry.emplace<TransformComponent>(far_dummy, TransformComponent{Vec3{5.0, 0.0, 0.0}});
    registry.emplace<MetabolismComponent>(far_dummy, MetabolismComponent{});

    auto& world = fixture.app().world();
    refresh_spatial_state(registry, &world);

    ReproductionSystem system(fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    system.set_asexual_fallback(true);

    const std::size_t before = registry.storage<entt::entity>().in_use();
    FrameCommandBuffer commands;
    SimulationContext ctx(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
    system.tick(ctx);
    const std::size_t after_tick = registry.storage<entt::entity>().in_use();
    commands.apply(registry);
    const std::size_t after_commit = registry.storage<entt::entity>().in_use();

    EXPECT_EQ(after_tick, before);
    EXPECT_GT(after_commit, before);
}

TEST(DensityReproduction, ActiveModeDoesNotThrottleNeutralAsexualFallback) {
    DensityReproductionFixture shadow_fixture;
    DensityReproductionFixture active_fixture;
    shadow_fixture.Initialize();
    active_fixture.Initialize();
    use_low_offspring_cost_tuning(shadow_fixture.app().world());
    use_low_offspring_cost_tuning(active_fixture.app().world());

    auto setup_parent = [](DensityReproductionFixture& fixture, std::uint64_t seed) {
        auto& registry = fixture.app().registry();
        const auto gid = fixture.create_test_genome(seed);
        const entt::entity parent = fixture.spawn_herbivore({0.0, 0.0, 0.0}, gid);
        registry.get_or_emplace<LifecycleComponent>(parent).reproduction_allowed = true;

        auto& repro = registry.get<ReproductionComponent>(parent);
        repro.timer = 0.0;
        repro.energy_threshold = 40.0;
        repro.density_sensitivity = 1.0;
        repro.ideal_local_density = 8.0;
        repro.density_query_radius = 3.0;
        repro.critical_density_pressure = 10.0;

        auto& metabolism = registry.get<MetabolismComponent>(parent);
        metabolism.energy = 120.0;

        registry.emplace_or_replace<EcologicalFitnessLedgerComponent>(
            parent,
            EcologicalFitnessLedgerComponent{
                .ecological_score = 0.0,
                .selection_multiplier = 1.0,
                .feeding_events = 0,
            });

        refresh_spatial_state(registry, &fixture.app().world());
        return parent;
    };

    setup_parent(shadow_fixture, 4004);
    setup_parent(active_fixture, 4004);

    auto shadow_config = shadow_fixture.app().world().ecological_selection_config();
    shadow_config.mode = EcologicalSelectionMode::Shadow;
    shadow_fixture.app().world().set_ecological_selection_config(shadow_config);

    auto active_config = active_fixture.app().world().ecological_selection_config();
    active_config.mode = EcologicalSelectionMode::Active;
    active_fixture.app().world().set_ecological_selection_config(active_config);

    ReproductionSystem shadow_system(shadow_fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    ReproductionSystem active_system(active_fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    shadow_system.set_asexual_fallback(true);
    active_system.set_asexual_fallback(true);

    FrameCommandBuffer shadow_commands;
    FrameCommandBuffer active_commands;
    SimulationContext shadow_ctx(
        shadow_fixture.app().registry(),
        1.0 / 60.0,
        0.0,
        0,
        FramePhase::ResolveEcology,
        &shadow_commands,
        &shadow_fixture.app().world());
    SimulationContext active_ctx(
        active_fixture.app().registry(),
        1.0 / 60.0,
        0.0,
        0,
        FramePhase::ResolveEcology,
        &active_commands,
        &active_fixture.app().world());

    const std::size_t shadow_before = shadow_fixture.app().registry().storage<entt::entity>().in_use();
    const std::size_t active_before = active_fixture.app().registry().storage<entt::entity>().in_use();

    shadow_system.tick(shadow_ctx);
    active_system.tick(active_ctx);
    shadow_commands.apply(shadow_fixture.app().registry());
    active_commands.apply(active_fixture.app().registry());

    const std::size_t shadow_after = shadow_fixture.app().registry().storage<entt::entity>().in_use();
    const std::size_t active_after = active_fixture.app().registry().storage<entt::entity>().in_use();

    EXPECT_GT(shadow_after, shadow_before);
    EXPECT_EQ(active_after - active_before, shadow_after - shadow_before)
        << "Active mode should not add a hidden throttle to neutral asexual fallback reproduction";
}

TEST(DensityReproduction, ActiveSelectionDoesNotChangeAsexualPhysicalAffordability) {
    DensityReproductionFixture shadow_fixture;
    DensityReproductionFixture active_fixture;
    shadow_fixture.Initialize();
    active_fixture.Initialize();
    use_low_offspring_cost_tuning(shadow_fixture.app().world());
    use_low_offspring_cost_tuning(active_fixture.app().world());

    auto setup_parent = [](DensityReproductionFixture& fixture, std::uint64_t seed) {
        auto& registry = fixture.app().registry();
        const auto gid = fixture.create_test_genome(seed);
        const entt::entity parent = fixture.spawn_herbivore({0.0, 0.0, 0.0}, gid);
        registry.get_or_emplace<LifecycleComponent>(parent).reproduction_allowed = true;

        auto& repro = registry.get<ReproductionComponent>(parent);
        repro.timer = 0.0;
        repro.energy_threshold = 100.0;
        repro.density_sensitivity = 0.0;
        repro.ideal_local_density = 8.0;
        repro.density_query_radius = 3.0;
        repro.critical_density_pressure = 10.0;

        auto& metabolism = registry.get<MetabolismComponent>(parent);
        metabolism.energy = 80.0;

        registry.emplace_or_replace<EcologicalFitnessLedgerComponent>(
            parent,
            EcologicalFitnessLedgerComponent{
                .ecological_score = 2.0,
                .selection_multiplier = 1.35,
                .feeding_events = 5,
            });
        registry.emplace_or_replace<FeedingExperienceComponent>(
            parent, FeedingExperienceComponent{.successful_feeds = 5});

        refresh_spatial_state(registry, &fixture.app().world());
        return parent;
    };

    setup_parent(shadow_fixture, 5005);
    setup_parent(active_fixture, 5005);

    auto shadow_config = shadow_fixture.app().world().ecological_selection_config();
    shadow_config.mode = EcologicalSelectionMode::Shadow;
    shadow_config.max_multiplier = 1.35;
    shadow_fixture.app().world().set_ecological_selection_config(shadow_config);

    auto active_config = active_fixture.app().world().ecological_selection_config();
    active_config.mode = EcologicalSelectionMode::Active;
    active_config.max_multiplier = 1.35;
    active_fixture.app().world().set_ecological_selection_config(active_config);

    ReproductionSystem shadow_system(shadow_fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    ReproductionSystem active_system(active_fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    shadow_system.set_asexual_fallback(true);
    active_system.set_asexual_fallback(true);

    FrameCommandBuffer shadow_commands;
    FrameCommandBuffer active_commands;
    SimulationContext shadow_ctx(
        shadow_fixture.app().registry(),
        1.0 / 60.0,
        0.0,
        0,
        FramePhase::ResolveEcology,
        &shadow_commands,
        &shadow_fixture.app().world());
    SimulationContext active_ctx(
        active_fixture.app().registry(),
        1.0 / 60.0,
        0.0,
        0,
        FramePhase::ResolveEcology,
        &active_commands,
        &active_fixture.app().world());

    const std::size_t shadow_before = shadow_fixture.app().registry().storage<entt::entity>().in_use();
    const std::size_t active_before = active_fixture.app().registry().storage<entt::entity>().in_use();

    shadow_system.tick(shadow_ctx);
    active_system.tick(active_ctx);
    shadow_commands.apply(shadow_fixture.app().registry());
    active_commands.apply(active_fixture.app().registry());

    const std::size_t shadow_after = shadow_fixture.app().registry().storage<entt::entity>().in_use();
    const std::size_t active_after = active_fixture.app().registry().storage<entt::entity>().in_use();

    EXPECT_GT(shadow_after, shadow_before);
    EXPECT_EQ(active_after - active_before, shadow_after - shadow_before)
        << "Ecological score must not create or remove physically affordable offspring";
}

TEST(DensityReproduction, ActiveSelectionLeavesAsexualProvisioningToResourceEconomy) {
    DensityReproductionFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();
    use_low_offspring_cost_tuning(world);

    auto config = world.ecological_selection_config();
    config.mode = EcologicalSelectionMode::Active;
    config.min_selection_age_s = 8.0;
    config.min_feeding_events_for_score = 2;
    config.min_net_return_for_rarity = 1.0;
    config.rarity_beta = 1.0;
    config.common_niche_penalty = 0.25;
    config.founder_diversity_gamma = 0.0;
    config.min_multiplier = 0.65;
    config.max_multiplier = 1.35;
    world.set_ecological_selection_config(config);

    auto spawn_parent = [&](Vec3 position,
                            std::uint64_t seed,
                            EcologyResourceBucket bucket,
                            double energy) {
        const auto gid = fixture.create_test_genome(seed);
        const entt::entity entity = fixture.spawn_herbivore(position, gid);
        registry.get_or_emplace<LifecycleComponent>(entity).reproduction_allowed = true;

        auto& repro = registry.get<ReproductionComponent>(entity);
        repro.timer = 0.0;
        repro.energy_threshold = 100.0;
        repro.density_sensitivity = 0.0;
        repro.ideal_local_density = 100.0;
        repro.density_query_radius = 2.0;
        repro.critical_density_pressure = 100.0;
        repro.mate_radius = 0.1;

        auto& metabolism = registry.get<MetabolismComponent>(entity);
        metabolism.energy = energy;
        metabolism.age = 40.0;

        auto& ledger = registry.emplace_or_replace<EcologicalFitnessLedgerComponent>(entity);
        ledger.net_resource_energy[static_cast<std::size_t>(bucket)] = 40.0;
        ledger.gross_resource_energy[static_cast<std::size_t>(bucket)] = 45.0;
        ledger.ecological_score = 0.0;
        ledger.selection_multiplier = 1.0;
        ledger.feeding_events = 3;
        registry.emplace_or_replace<FeedingExperienceComponent>(
            entity, FeedingExperienceComponent{.successful_feeds = 3});
        return entity;
    };

    const entt::entity common =
        spawn_parent({0.0, 0.0, 0.0}, 6101, EcologyResourceBucket::Grass, 110.0);
    const entt::entity rare =
        spawn_parent({30.0, 0.0, 0.0}, 6102, EcologyResourceBucket::ToxicFern, 110.0);
    for (int i = 0; i < 7; ++i) {
        spawn_parent({100.0 + static_cast<double>(i) * 4.0, 0.0, 0.0},
                     6200 + static_cast<std::uint64_t>(i),
                     EcologyResourceBucket::Grass,
                     20.0);
    }

    refresh_spatial_state(registry, &world);

    ReproductionSystem system(fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    system.set_asexual_fallback(true);

    FrameCommandBuffer commands;
    SimulationContext ctx(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);
    system.tick(ctx);
    commands.apply(registry);

    EXPECT_GT(registry.get<ReproductionComponent>(common).timer, 0.0)
        << "A viable common-niche parent should reproduce when it funds an offspring";
    EXPECT_GT(registry.get<ReproductionComponent>(rare).timer, 0.0)
        << "A viable rare-niche parent should reproduce under the same physical contract";
}

TEST(DensityReproduction, QueriesRefreshPositionsAndEnergyWithoutRebuildingMembership) {
    DensityReproductionFixture fixture;
    fixture.Initialize();
    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();
    const auto gid = fixture.create_test_genome(8301);
    const auto parent = fixture.spawn_herbivore(Vec3{}, gid);
    registry.get_or_emplace<LifecycleComponent>(parent).reproduction_allowed = true;
    auto& repro = registry.get<ReproductionComponent>(parent);
    repro.timer = 0.0;
    repro.ideal_local_density = 1.0;
    repro.density_query_radius = 3.0;
    repro.critical_density_pressure = 0.5;
    const auto near_a = registry.create();
    const auto near_b = registry.create();
    const auto outside = registry.create();
    for (const auto entity : {near_a, near_b, outside}) {
        registry.emplace<TransformComponent>(entity,
            TransformComponent{Vec3{entity == outside ? 30.0 : 1.0, 0.0, 0.0}});
        registry.emplace<MetabolismComponent>(entity,
            MetabolismComponent{.energy = 20.0, .max_energy = 20.0});
    }
    refresh_spatial_state(registry, &world);
    ReproductionSystem system(fixture.storage(), evolution::genetics::ReproConfig{}, 42);
    system.set_freeze_evolution(true);
    FrameCommandBuffer commands;
    const auto tick = [&](std::uint64_t number) {
        SimulationContext ctx(registry, 1.0 / 60.0, 0.0, number,
                              FramePhase::ResolveEcology, &commands, &world);
        system.tick(ctx);
        return registry.get<ReproductionReadinessComponent>(parent).density_allowed;
    };

    EXPECT_FALSE(tick(0)); // Two positive-energy neighbors exceed the density limit.
    registry.get<TransformComponent>(near_a).position.x = 30.0;
    registry.get<TransformComponent>(near_b).position.x = 30.0;
    registry.get<TransformComponent>(outside).position.x = 1.0;
    EXPECT_TRUE(tick(1)); // Current distance matters; outside's old cell stays excluded.
    registry.get<TransformComponent>(near_a).position.x = 1.0;
    registry.get<TransformComponent>(near_b).position.x = 1.0;
    registry.get<MetabolismComponent>(near_b).energy = 0.0;
    EXPECT_TRUE(tick(2)); // Depleted neighbors do not contribute density.
    registry.get<MetabolismComponent>(near_b).energy = 20.0;
    EXPECT_FALSE(tick(3));
}
