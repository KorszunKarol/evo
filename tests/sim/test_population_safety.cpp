#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <sqlite3.h>

#include "evolution/sim/adaptive_control_system.h"
#include "evolution/sim/components.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/telemetry_system.h"
#include "test_fixtures.h"

using namespace evolution::sim;
using namespace evolution::sim::test;

namespace {

std::filesystem::path make_temp_dir() {
    const auto base = std::filesystem::temp_directory_path();
    const auto unique = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    return base / ("population_safety_test_" + unique);
}

sqlite3_int64 count_rows(const std::filesystem::path& db_path, const char* sql) {
    sqlite3* db = nullptr;
    sqlite3_open(db_path.string().c_str(), &db);
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr);
    sqlite3_int64 value = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        value = sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
    sqlite3_close(db);
    return value;
}

class PopulationSafetyFixture : public SimulationFixture {
public:
    void Initialize() { SetUp(); }
};

}  // namespace

TEST(PopulationSafety, ExtinctionRescueSpawnsConfiguredBatch) {
    PopulationSafetyFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();

    PopulationConfig config{};
    config.min_viable_population = 5;
    config.extinction_grace_ticks = 2;
    config.rescue_batch_size = 4;
    config.hard_cap = 200;
    config.target_cap = 150;

    PopulationSystem system(fixture.storage(), config, 1234);
    auto& world = fixture.app().world();
    FrameCommandBuffer commands;

    for (int i = 0; i < 3; ++i) {
        SimulationContext ctx(registry,
                              1.0 / 60.0,
                              i / 60.0,
                              static_cast<std::size_t>(i),
                              FramePhase::ResolvePopulationControl,
                              &commands,
                              &world);
        system.tick(ctx);
        commands.apply(registry);
    }

    const auto& monitor = *world.population_monitor();
    const auto& counters = *world.population_event_counters();

    EXPECT_GE(monitor.latest.creature_count, 4u);
    EXPECT_EQ(counters.rescues_total, 1u);
    EXPECT_GE(counters.births_total, 4u);
}

TEST(PopulationSafety, AdaptiveTargetRaisesRescueEligibilityAboveBareMinimum) {
    PopulationSafetyFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();

    PopulationConfig config{};
    config.min_viable_population = 5;
    config.extinction_grace_ticks = 1;
    config.rescue_batch_size = 3;
    config.hard_cap = 200;
    config.target_cap = 150;

    AdaptiveControlConfig adaptive_config{};
    adaptive_config.enabled = true;
    adaptive_config.target_population_min = 60;
    adaptive_config.target_population_max = 120;
    world.ensure_adaptive_control_state(adaptive_config);
    ASSERT_NE(world.adaptive_control_state(), nullptr);
    world.adaptive_control_state()->rescue_bias = 1.0;

    PopulationSystem system(fixture.storage(), config, 2468);
    FrameCommandBuffer commands;

    SimulationContext ctx(registry,
                          1.0 / 60.0,
                          0.0,
                          0,
                          FramePhase::ResolvePopulationControl,
                          &commands,
                          &world);
    system.tick(ctx);
    commands.apply(registry);

    const auto& counters = *world.population_event_counters();
    EXPECT_EQ(counters.rescues_total, 1u);
    EXPECT_GE(counters.births_total, config.rescue_batch_size);
}

TEST(PopulationSafety, ZeroBatchRescueIsNoOp) {
    PopulationSafetyFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();

    PopulationConfig config{};
    config.min_viable_population = 5;
    config.extinction_grace_ticks = 1;
    config.rescue_batch_size = 0;
    config.hard_cap = 200;
    config.target_cap = 150;

    PopulationSystem system(fixture.storage(), config, 1357);
    FrameCommandBuffer commands;

    SimulationContext ctx(registry,
                          1.0 / 60.0,
                          0.0,
                          0,
                          FramePhase::ResolvePopulationControl,
                          &commands,
                          &world);
    system.tick(ctx);
    commands.apply(registry);

    const auto& counters = *world.population_event_counters();
    EXPECT_EQ(counters.rescues_total, 0u);
    EXPECT_EQ(counters.births_total, 0u);
}

TEST(PopulationSafety, OverpopulationCullRemovesLowestFitnessFirst) {
    PopulationSafetyFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();

    EcologicalMemoryConfig memory_config{};
    memory_config.enabled = true;
    memory_config.width_cells = 8;
    memory_config.height_cells = 8;
    memory_config.cell_size = 2.0;
    world.set_ecological_memory(
        std::make_unique<EcologicalMemoryField>(memory_config));

    std::vector<entt::entity> entities;
    for (int i = 0; i < 6; ++i) {
        const entt::entity e = registry.create();
        registry.emplace<MetabolismComponent>(
            e, MetabolismComponent{.energy = 20.0});
        registry.emplace<TransformComponent>(
            e, TransformComponent{.position = Vec3{2.0, 0.0, 2.0}});
        registry.emplace<FitnessComponent>(e, FitnessComponent{.last_fitness = static_cast<double>(i)});
        entities.push_back(e);
    }

    PopulationConfig config{};
    config.min_viable_population = 0;
    config.hard_cap = 5;
    config.target_cap = 3;
    config.extinction_grace_ticks = 100;

    PopulationSystem system(fixture.storage(), config, 5678);
    FrameCommandBuffer commands;
    SimulationContext ctx(registry,
                          1.0 / 60.0,
                          0.0,
                          0,
                          FramePhase::ResolvePopulationControl,
                          &commands,
                          &world);
    system.tick(ctx);

    auto creatures = registry.view<MetabolismComponent>();
    EXPECT_EQ(creatures.size(), 6u);
    commands.apply(registry);
    EXPECT_EQ(creatures.size(), 3u);
    EXPECT_DOUBLE_EQ(
        world.ecological_memory()->sample(
            EcologicalMemoryTrace::CorpseNutrients, Vec3{2.0, 0.0, 2.0}),
        0.0);

    // Should keep highest fitness entities: 3,4,5
    int kept_high = 0;
    for (auto e : creatures) {
        const auto* fit = registry.try_get<FitnessComponent>(e);
        ASSERT_NE(fit, nullptr);
        if (fit->last_fitness >= 3.0) {
            ++kept_high;
        }
    }
    EXPECT_EQ(kept_high, 3);

    const auto& counters = *world.population_event_counters();
    EXPECT_EQ(counters.culls_total, 1u);
    EXPECT_EQ(counters.deaths_total, 3u);
}

TEST(PopulationSafety, RescueAndCullEventsAreTelemetryLogged) {
    PopulationSafetyFixture fixture;
    fixture.Initialize();

    auto& registry = fixture.app().registry();
    const auto temp_dir = make_temp_dir();
    std::filesystem::create_directories(temp_dir);

    TelemetryConfig telemetry_config{};
    telemetry_config.output_dir = temp_dir;
    telemetry_config.run_id = "pop_test";
    telemetry_config.profile = TelemetryProfile::Forensic;
    TelemetrySystem telemetry(telemetry_config);
    auto& world = fixture.app().world();
    world.set_telemetry_system(&telemetry);

    PopulationConfig config{};
    config.min_viable_population = 3;
    config.extinction_grace_ticks = 1;
    config.rescue_batch_size = 2;
    config.hard_cap = 3;
    config.target_cap = 2;

    PopulationSystem system(fixture.storage(), config, 7777);
    FrameCommandBuffer commands;

    // Trigger rescue
    SimulationContext ctx0(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::ResolvePopulationControl, &commands, &world);
    system.tick(ctx0);
    commands.apply(registry);

    // Inflate population to trigger cull
    for (int i = 0; i < 6; ++i) {
        const entt::entity e = registry.create();
        registry.emplace<MetabolismComponent>(e);
        registry.emplace<FitnessComponent>(e, FitnessComponent{.last_fitness = static_cast<double>(i)});
    }

    SimulationContext ctx1(
        registry, 1.0 / 60.0, 1.0, 1, FramePhase::ResolvePopulationControl, &commands, &world);
    system.tick(ctx1);
    commands.apply(registry);

    telemetry.flush();

    const auto db_path = temp_dir / "pop_test" / "telemetry.sqlite";
    ASSERT_TRUE(std::filesystem::exists(db_path));
    EXPECT_EQ(count_rows(db_path, "SELECT COUNT(*) FROM events WHERE type='population_rescue';"), 1);
    EXPECT_EQ(count_rows(db_path, "SELECT COUNT(*) FROM events WHERE type='overpopulation_cull';"), 1);
    std::filesystem::remove_all(temp_dir);
}
