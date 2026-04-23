#include <chrono>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>

#include <gtest/gtest.h>
#include <sqlite3.h>

#include "evolution/sim/components.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/telemetry_system.h"

namespace {

std::filesystem::path make_temp_dir() {
    const auto base = std::filesystem::temp_directory_path();
    const auto unique = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    return base / ("telemetry_test_" + unique);
}

class SqliteDb {
public:
    explicit SqliteDb(const std::filesystem::path& path) {
        const int rc = sqlite3_open(path.string().c_str(), &db_);
        if (rc != SQLITE_OK) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }
    }

    ~SqliteDb() {
        if (db_ != nullptr) {
            sqlite3_close(db_);
        }
    }

    [[nodiscard]] sqlite3_int64 scalar_int(const char* sql) const {
        sqlite3_stmt* stmt = nullptr;
        sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
        sqlite3_int64 value = 0;
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            value = sqlite3_column_int64(stmt, 0);
        }
        sqlite3_finalize(stmt);
        return value;
    }

    [[nodiscard]] std::string scalar_text(const char* sql) const {
        sqlite3_stmt* stmt = nullptr;
        sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
        std::string value;
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            const auto* text = sqlite3_column_text(stmt, 0);
            if (text != nullptr) {
                value = reinterpret_cast<const char*>(text);
            }
        }
        sqlite3_finalize(stmt);
        return value;
    }

private:
    sqlite3* db_{nullptr};
};

}  // namespace

TEST(TelemetrySystem, CreatesSqliteDatabaseAndWritesEvents) {
    const auto temp_dir = make_temp_dir();

    evolution::sim::TelemetryConfig config{};
    config.output_dir = temp_dir;
    config.run_id = "test_run";
    config.profile = evolution::sim::TelemetryProfile::Standard;
    evolution::sim::TelemetrySystem telemetry(config);

    evolution::sim::SpawnEventData spawn{};
    spawn.entity_id = 1;
    spawn.genome_id = 42;
    telemetry.emit_spawn(1.5, spawn);
    telemetry.flush();

    const auto db_path = temp_dir / "test_run" / "telemetry.sqlite";
    ASSERT_TRUE(std::filesystem::exists(db_path));

    const SqliteDb db(db_path);
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM runs;"), 1);
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM events WHERE type='entity_spawn';"), 1);

    std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, WritesTickMetricsSystemTimingsAndSnapshots) {
    const auto temp_dir = make_temp_dir();

    evolution::sim::TelemetryConfig config{};
    config.output_dir = temp_dir;
    config.run_id = "tick_run";
    config.profile = evolution::sim::TelemetryProfile::Custom;
    config.entity_snapshot_interval_ticks = 1;
    config.brain_trace_sample_rate = 1.0;
    config.movement_trace_sample_rate = 1.0;
    evolution::sim::TelemetrySystem telemetry(config);

    entt::registry registry;
    const entt::entity creature = registry.create();
    registry.emplace<evolution::sim::TransformComponent>(
        creature, evolution::sim::TransformComponent{.position = {1.0, 2.0, 3.0}});
    registry.emplace<evolution::sim::KinematicsComponent>(
        creature, evolution::sim::KinematicsComponent{.linear_velocity = {0.5, 0.0, 0.25}});
    registry.emplace<evolution::sim::MetabolismComponent>(creature);
    registry.emplace<evolution::sim::GenomeHandleComponent>(creature, evolution::sim::GenomeHandleComponent{.id = 99});

    evolution::sim::SimulationContext context(registry, 1.0 / 60.0, 0.0);
    context.telemetry().record_system_timing(evolution::sim::FramePhase::Decide, "brain", 0.125);
    telemetry.tick(context);
    telemetry.flush();

    const SqliteDb db(temp_dir / "tick_run" / "telemetry.sqlite");
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM ticks;"), 1);
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM system_timings WHERE system_name='brain';"), 1);
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM entity_snapshots WHERE kind='creature';"), 1);

    std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, ProfileResolutionControlsCaptureDetail) {
    evolution::sim::TelemetryConfig lean{};
    lean.profile = evolution::sim::TelemetryProfile::Lean;
    lean.brain_trace_sample_rate = 1.0;
    lean.entity_snapshot_interval_ticks = 100;
    lean = evolution::sim::resolve_telemetry_config(lean);
    EXPECT_EQ(lean.entity_snapshot_interval_ticks, 0u);
    EXPECT_DOUBLE_EQ(lean.brain_trace_sample_rate, 0.0);

    evolution::sim::TelemetryConfig forensic{};
    forensic.profile = evolution::sim::TelemetryProfile::Forensic;
    forensic = evolution::sim::resolve_telemetry_config(forensic);
    EXPECT_EQ(forensic.entity_snapshot_interval_ticks, 10u);
    EXPECT_DOUBLE_EQ(forensic.brain_trace_sample_rate, 1.0);

    evolution::sim::TelemetryConfig off{};
    off.profile = evolution::sim::TelemetryProfile::Off;
    off = evolution::sim::resolve_telemetry_config(off);
    EXPECT_FALSE(off.enabled);
}

TEST(TelemetrySystem, DisabledTelemetryCreatesNoDatabase) {
    const auto temp_dir = make_temp_dir();

    evolution::sim::TelemetryConfig config{};
    config.output_dir = temp_dir;
    config.run_id = "disabled";
    config.enabled = false;
    evolution::sim::TelemetrySystem telemetry(config);
    telemetry.flush();

    EXPECT_FALSE(std::filesystem::exists(temp_dir / "disabled" / "telemetry.sqlite"));

    std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, NonFiniteEventTimeDoesNotBreakPersistence) {
    const auto temp_dir = make_temp_dir();

    evolution::sim::TelemetryConfig config{};
    config.output_dir = temp_dir;
    config.run_id = "nonfinite";
    config.profile = evolution::sim::TelemetryProfile::Custom;
    evolution::sim::TelemetrySystem telemetry(config);

    telemetry.record_event(evolution::sim::TelemetryEventType::ANOMALY,
                           7,
                           std::numeric_limits<double>::quiet_NaN(),
                           0,
                           0,
                           0,
                           0,
                           "warn",
                           "{\"source\":\"test\"}");
    telemetry.flush();

    const SqliteDb db(temp_dir / "nonfinite" / "telemetry.sqlite");
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM events WHERE type='anomaly';"), 1);
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM events WHERE sim_time IS NULL;"), 0);

    std::filesystem::remove_all(temp_dir);
}
