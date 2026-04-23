#include "evolution/sim/telemetry_system.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <sqlite3.h>

#include "evolution/sim/components.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/species_index_system.h"

namespace evolution::sim {

namespace {

using Json = nlohmann::json;

constexpr const char* kSchemaSql = R"sql(
CREATE TABLE IF NOT EXISTS meta (
    key TEXT PRIMARY KEY,
    value TEXT NOT NULL
) WITHOUT ROWID;

CREATE TABLE IF NOT EXISTS runs (
    run_id TEXT PRIMARY KEY,
    schema_version INTEGER NOT NULL,
    telemetry_profile TEXT NOT NULL,
    output_dir TEXT NOT NULL,
    scenario_json TEXT NOT NULL,
    started_unix_s INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))
) WITHOUT ROWID;

CREATE TABLE IF NOT EXISTS ticks (
    tick INTEGER PRIMARY KEY,
    sim_time REAL NOT NULL,
    fixed_dt REAL NOT NULL,
    wall_ms REAL NOT NULL,
    registry_size INTEGER NOT NULL,
    creature_count INTEGER NOT NULL,
    plant_count INTEGER NOT NULL,
    births_delta INTEGER NOT NULL,
    deaths_delta INTEGER NOT NULL,
    births_total INTEGER NOT NULL,
    deaths_total INTEGER NOT NULL,
    mean_energy REAL NOT NULL,
    min_energy REAL NOT NULL,
    max_energy REAL NOT NULL,
    stddev_energy REAL NOT NULL,
    soil_mean_nitrogen REAL NOT NULL,
    anomaly_flags INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS system_timings (
    tick INTEGER NOT NULL,
    phase INTEGER NOT NULL,
    system_name TEXT NOT NULL,
    duration_ms REAL NOT NULL
);

CREATE TABLE IF NOT EXISTS events (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    tick INTEGER NOT NULL,
    sim_time REAL NOT NULL,
    type TEXT NOT NULL,
    entity_id INTEGER NOT NULL,
    related_entity_id INTEGER NOT NULL,
    genome_id INTEGER NOT NULL,
    species_id INTEGER NOT NULL,
    severity TEXT NOT NULL,
    payload_json TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS entity_snapshots (
    tick INTEGER NOT NULL,
    entity_id INTEGER NOT NULL,
    kind TEXT NOT NULL,
    genome_id INTEGER NOT NULL,
    species_id INTEGER NOT NULL,
    x REAL NOT NULL,
    y REAL NOT NULL,
    z REAL NOT NULL,
    vx REAL NOT NULL,
    vy REAL NOT NULL,
    vz REAL NOT NULL,
    energy REAL NOT NULL,
    age REAL NOT NULL,
    stage INTEGER NOT NULL,
    alive INTEGER NOT NULL,
    reason TEXT NOT NULL,
    payload_json TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS brain_traces (
    tick INTEGER NOT NULL,
    entity_id INTEGER NOT NULL,
    genome_id INTEGER NOT NULL,
    species_id INTEGER NOT NULL,
    impulse_x REAL NOT NULL,
    impulse_z REAL NOT NULL,
    eat INTEGER NOT NULL,
    attack INTEGER NOT NULL,
    fresh_decision INTEGER NOT NULL,
    payload_json TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS reproduction_funnel (
    tick INTEGER PRIMARY KEY,
    juveniles INTEGER NOT NULL,
    adults INTEGER NOT NULL,
    energy_ok INTEGER NOT NULL,
    timer_ok INTEGER NOT NULL,
    ready INTEGER NOT NULL,
    attempted INTEGER NOT NULL,
    succeeded INTEGER NOT NULL,
    blocked_density INTEGER NOT NULL,
    blocked_mate INTEGER NOT NULL,
    blocked_energy INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS anomalies (
    tick INTEGER NOT NULL,
    severity TEXT NOT NULL,
    code TEXT NOT NULL,
    message TEXT NOT NULL,
    payload_json TEXT NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_system_timings_tick ON system_timings(tick);
CREATE INDEX IF NOT EXISTS idx_events_tick ON events(tick);
CREATE INDEX IF NOT EXISTS idx_events_entity_tick ON events(entity_id, tick);
CREATE INDEX IF NOT EXISTS idx_events_type_tick ON events(type, tick);
CREATE INDEX IF NOT EXISTS idx_snapshots_tick ON entity_snapshots(tick);
CREATE INDEX IF NOT EXISTS idx_snapshots_entity_tick ON entity_snapshots(entity_id, tick);
CREATE INDEX IF NOT EXISTS idx_brain_traces_entity_tick ON brain_traces(entity_id, tick);
CREATE INDEX IF NOT EXISTS idx_anomalies_code_tick ON anomalies(code, tick);
)sql";

[[nodiscard]] std::string SqliteMessage(sqlite3* db) {
    return db != nullptr ? sqlite3_errmsg(db) : "sqlite database is not open";
}

[[nodiscard]] int BoolInt(bool value) noexcept {
    return value ? 1 : 0;
}

[[nodiscard]] std::uint32_t EntityId(entt::entity entity) noexcept {
    return entity == entt::null ? 0U : static_cast<std::uint32_t>(entity);
}

[[nodiscard]] double Sq(double value) noexcept {
    return value * value;
}

void BindText(sqlite3_stmt* stmt, int index, std::string_view value) {
    sqlite3_bind_text(stmt, index, value.data(), static_cast<int>(value.size()), SQLITE_TRANSIENT);
}

[[nodiscard]] double StoreableReal(double value) noexcept {
    const auto bits = std::bit_cast<std::uint64_t>(value);
    const auto exponent = bits & 0x7FF0000000000000ULL;
    if (exponent != 0x7FF0000000000000ULL) {
        return value;
    }

    const auto mantissa = bits & 0x000FFFFFFFFFFFFFULL;
    if (mantissa != 0ULL) {
        return 0.0;
    }

    const bool negative = (bits & 0x8000000000000000ULL) != 0ULL;
    return negative ? -std::numeric_limits<double>::max() : std::numeric_limits<double>::max();
}

void BindReal(sqlite3_stmt* stmt, int index, double value) {
    sqlite3_bind_double(stmt, index, StoreableReal(value));
}

void StepAndReset(sqlite3* db, sqlite3_stmt* stmt, std::string_view operation) {
    const int rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        std::string message = std::string(operation) + " failed: " + SqliteMessage(db);
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);
        throw std::runtime_error(message);
    }
    sqlite3_reset(stmt);
    sqlite3_clear_bindings(stmt);
}

class Statement {
public:
    Statement() = default;
    Statement(sqlite3* db, const char* sql) { prepare(db, sql); }
    ~Statement() { finalize(); }

    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    Statement(Statement&& other) noexcept
        : db_(std::exchange(other.db_, nullptr)),
          stmt_(std::exchange(other.stmt_, nullptr)) {}

    Statement& operator=(Statement&& other) noexcept {
        if (this != &other) {
            finalize();
            db_ = std::exchange(other.db_, nullptr);
            stmt_ = std::exchange(other.stmt_, nullptr);
        }
        return *this;
    }

    void prepare(sqlite3* db, const char* sql) {
        finalize();
        db_ = db;
        const int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt_, nullptr);
        if (rc != SQLITE_OK) {
            throw std::runtime_error("sqlite prepare failed: " + SqliteMessage(db_));
        }
    }

    [[nodiscard]] sqlite3_stmt* get() noexcept { return stmt_; }

    void step(std::string_view operation) {
        StepAndReset(db_, stmt_, operation);
    }

private:
    void finalize() noexcept {
        if (stmt_ != nullptr) {
            sqlite3_finalize(stmt_);
            stmt_ = nullptr;
        }
    }

    sqlite3* db_{nullptr};
    sqlite3_stmt* stmt_{nullptr};
};

struct EnergyStats {
    std::size_t count{0};
    double mean{0.0};
    double min{0.0};
    double max{0.0};
    double stddev{0.0};
};

[[nodiscard]] EnergyStats ComputeEnergyStats(entt::registry& registry) {
    EnergyStats stats;
    double sum = 0.0;
    double sum_sq = 0.0;
    stats.min = std::numeric_limits<double>::infinity();
    stats.max = -std::numeric_limits<double>::infinity();

    auto view = registry.view<MetabolismComponent>();
    for (auto entity : view) {
        const double energy = view.get<MetabolismComponent>(entity).energy;
        ++stats.count;
        sum += energy;
        sum_sq += energy * energy;
        stats.min = std::min(stats.min, energy);
        stats.max = std::max(stats.max, energy);
    }

    if (stats.count == 0) {
        stats.min = 0.0;
        stats.max = 0.0;
        return stats;
    }

    stats.mean = sum / static_cast<double>(stats.count);
    const double variance = std::max(0.0, sum_sq / static_cast<double>(stats.count) - Sq(stats.mean));
    stats.stddev = std::sqrt(variance);
    return stats;
}

[[nodiscard]] std::size_t CountAlivePlants(entt::registry& registry) {
    std::size_t count = 0;
    auto view = registry.view<PlantComponent>();
    for (auto entity : view) {
        if (view.get<PlantComponent>(entity).alive) {
            ++count;
        }
    }
    return count;
}

[[nodiscard]] double TotalFrameMs(const FrameTelemetry& telemetry) {
    double total = 0.0;
    for (const auto& sample : telemetry.system_timings) {
        total += sample.duration_ms;
    }
    return total;
}

[[nodiscard]] std::string ScenarioJson(const TelemetryConfig& config) {
    Json j;
    j["schema_version"] = TELEMETRY_SCHEMA_VERSION;
    j["profile"] = to_string(config.profile);
    j["tick_metrics_mode"] = to_string(config.tick_metrics_mode);
    j["system_timing_mode"] = to_string(config.system_timing_mode);
    j["event_mode"] = to_string(config.event_mode);
    j["entity_snapshot_interval_ticks"] = config.entity_snapshot_interval_ticks;
    j["anomaly_snapshots"] = config.anomaly_snapshots;
    j["plant_snapshot_sample_rate"] = config.plant_snapshot_sample_rate;
    j["brain_trace_sample_rate"] = config.brain_trace_sample_rate;
    j["movement_trace_sample_rate"] = config.movement_trace_sample_rate;
    j["flush_interval_ticks"] = config.flush_interval_ticks;
    j["max_buffered_events"] = config.max_buffered_events;
    return j.dump();
}

}  // namespace

struct TelemetrySystem::Impl {
    sqlite3* db{nullptr};
    bool transaction_open{false};
    std::uint64_t buffered_writes{0};

    Statement insert_run;
    Statement insert_tick;
    Statement insert_system_timing;
    Statement insert_event;
    Statement insert_snapshot;
    Statement insert_brain_trace;
    Statement insert_funnel;
    Statement insert_anomaly;

    ~Impl() {
        try {
            commit();
        } catch (...) {
        }
        if (db != nullptr) {
            sqlite3_close(db);
            db = nullptr;
        }
    }

    void exec(const char* sql) {
        char* err = nullptr;
        const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
        if (rc != SQLITE_OK) {
            std::string message = err != nullptr ? err : SqliteMessage(db);
            sqlite3_free(err);
            throw std::runtime_error(message);
        }
    }

    void open(const std::filesystem::path& path) {
        const int rc = sqlite3_open(path.string().c_str(), &db);
        if (rc != SQLITE_OK) {
            throw std::runtime_error("sqlite open failed: " + SqliteMessage(db));
        }
        sqlite3_busy_timeout(db, 250);
        exec("PRAGMA journal_mode=WAL;");
        exec("PRAGMA synchronous=NORMAL;");
        exec("PRAGMA foreign_keys=ON;");
        exec("PRAGMA temp_store=MEMORY;");
        exec(kSchemaSql);
        exec("INSERT OR REPLACE INTO meta(key, value) VALUES ('schema_version', '1');");
        prepare_statements();
        begin();
    }

    void prepare_statements() {
        insert_run.prepare(db,
            "INSERT OR REPLACE INTO runs(run_id, schema_version, telemetry_profile, output_dir, scenario_json) "
            "VALUES (?, ?, ?, ?, ?);");
        insert_tick.prepare(db,
            "INSERT OR REPLACE INTO ticks(tick, sim_time, fixed_dt, wall_ms, registry_size, creature_count, "
            "plant_count, births_delta, deaths_delta, births_total, deaths_total, mean_energy, min_energy, "
            "max_energy, stddev_energy, soil_mean_nitrogen, anomaly_flags) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
        insert_system_timing.prepare(db,
            "INSERT INTO system_timings(tick, phase, system_name, duration_ms) VALUES (?, ?, ?, ?);");
        insert_event.prepare(db,
            "INSERT INTO events(tick, sim_time, type, entity_id, related_entity_id, genome_id, species_id, "
            "severity, payload_json) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);");
        insert_snapshot.prepare(db,
            "INSERT INTO entity_snapshots(tick, entity_id, kind, genome_id, species_id, x, y, z, vx, vy, vz, "
            "energy, age, stage, alive, reason, payload_json) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
        insert_brain_trace.prepare(db,
            "INSERT INTO brain_traces(tick, entity_id, genome_id, species_id, impulse_x, impulse_z, eat, attack, "
            "fresh_decision, payload_json) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
        insert_funnel.prepare(db,
            "INSERT OR REPLACE INTO reproduction_funnel(tick, juveniles, adults, energy_ok, timer_ok, ready, "
            "attempted, succeeded, blocked_density, blocked_mate, blocked_energy) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
        insert_anomaly.prepare(db,
            "INSERT INTO anomalies(tick, severity, code, message, payload_json) VALUES (?, ?, ?, ?, ?);");
    }

    void begin() {
        if (!transaction_open) {
            exec("BEGIN IMMEDIATE;");
            transaction_open = true;
        }
    }

    void commit() {
        if (transaction_open) {
            exec("COMMIT;");
            transaction_open = false;
            buffered_writes = 0;
        }
    }

    void commit_and_restart() {
        commit();
        begin();
    }
};

std::string_view to_string(TelemetryProfile profile) noexcept {
    switch (profile) {
        case TelemetryProfile::Off: return "off";
        case TelemetryProfile::Lean: return "lean";
        case TelemetryProfile::Standard: return "standard";
        case TelemetryProfile::Forensic: return "forensic";
        case TelemetryProfile::Custom: return "custom";
    }
    return "unknown";
}

std::string_view to_string(TelemetryCaptureMode mode) noexcept {
    switch (mode) {
        case TelemetryCaptureMode::Off: return "off";
        case TelemetryCaptureMode::Important: return "important";
        case TelemetryCaptureMode::Sampled: return "sampled";
        case TelemetryCaptureMode::Always: return "always";
    }
    return "unknown";
}

std::string_view to_string(TelemetryEventType type) noexcept {
    switch (type) {
        case TelemetryEventType::SPECIES_CREATED: return "species_created";
        case TelemetryEventType::SPECIES_EXTINCT: return "species_extinct";
        case TelemetryEventType::ENTITY_SPAWN: return "entity_spawn";
        case TelemetryEventType::ENTITY_DEATH: return "entity_death";
        case TelemetryEventType::FEEDING_EVENT: return "feeding_event";
        case TelemetryEventType::BRAIN_OUTPUT: return "brain_output";
        case TelemetryEventType::ACTUATION_APPLIED: return "actuation_applied";
        case TelemetryEventType::MOVEMENT_METRIC: return "movement_metric";
        case TelemetryEventType::GENOME_TRAITS: return "genome_traits";
        case TelemetryEventType::LINEAGE_LINK: return "lineage_link";
        case TelemetryEventType::TICK_SNAPSHOT: return "tick_snapshot";
        case TelemetryEventType::POPULATION_RESCUE: return "population_rescue";
        case TelemetryEventType::OVERPOPULATION_CULL: return "overpopulation_cull";
        case TelemetryEventType::REPRODUCTION_FUNNEL: return "reproduction_funnel";
        case TelemetryEventType::ANOMALY: return "anomaly";
    }
    return "unknown";
}

std::string_view to_string(DeathCause cause) noexcept {
    switch (cause) {
        case DeathCause::STARVATION: return "starvation";
        case DeathCause::OLD_AGE: return "old_age";
        case DeathCause::PREDATION: return "predation";
        case DeathCause::UNKNOWN: return "unknown";
    }
    return "unknown";
}

TelemetryConfig resolve_telemetry_config(TelemetryConfig config) {
    if (!config.enabled || config.profile == TelemetryProfile::Off) {
        config.enabled = false;
        config.tick_metrics_mode = TelemetryCaptureMode::Off;
        config.system_timing_mode = TelemetryCaptureMode::Off;
        config.event_mode = TelemetryCaptureMode::Off;
        config.entity_snapshot_interval_ticks = 0;
        config.plant_snapshot_sample_rate = 0.0;
        config.brain_trace_sample_rate = 0.0;
        config.movement_trace_sample_rate = 0.0;
        return config;
    }

    if (config.profile == TelemetryProfile::Lean) {
        config.tick_metrics_mode = TelemetryCaptureMode::Always;
        config.system_timing_mode = TelemetryCaptureMode::Always;
        config.event_mode = TelemetryCaptureMode::Important;
        config.entity_snapshot_interval_ticks = 0;
        config.plant_snapshot_sample_rate = 0.0;
        config.brain_trace_sample_rate = 0.0;
        config.movement_trace_sample_rate = 0.0;
    } else if (config.profile == TelemetryProfile::Standard) {
        config.tick_metrics_mode = TelemetryCaptureMode::Always;
        config.system_timing_mode = TelemetryCaptureMode::Always;
        config.event_mode = TelemetryCaptureMode::Important;
        if (config.entity_snapshot_interval_ticks == 0) {
            config.entity_snapshot_interval_ticks = 100;
        }
        config.plant_snapshot_sample_rate = std::clamp(config.plant_snapshot_sample_rate, 0.0, 1.0);
        config.brain_trace_sample_rate = std::max(0.0, config.brain_trace_sample_rate);
        config.movement_trace_sample_rate = std::max(0.0, config.movement_trace_sample_rate);
    } else if (config.profile == TelemetryProfile::Forensic) {
        config.tick_metrics_mode = TelemetryCaptureMode::Always;
        config.system_timing_mode = TelemetryCaptureMode::Always;
        config.event_mode = TelemetryCaptureMode::Always;
        config.entity_snapshot_interval_ticks = 10;
        config.plant_snapshot_sample_rate = 1.0;
        config.brain_trace_sample_rate = 1.0;
        config.movement_trace_sample_rate = 1.0;
    }

    config.plant_snapshot_sample_rate = std::clamp(config.plant_snapshot_sample_rate, 0.0, 1.0);
    config.brain_trace_sample_rate = std::clamp(config.brain_trace_sample_rate, 0.0, 1.0);
    config.movement_trace_sample_rate = std::clamp(config.movement_trace_sample_rate, 0.0, 1.0);
    if (config.flush_interval_ticks == 0) {
        config.flush_interval_ticks = 60;
    }
    if (config.max_buffered_events == 0) {
        config.max_buffered_events = 10000;
    }
    return config;
}

TelemetrySystem::TelemetrySystem(TelemetryConfig config)
    : config_(resolve_telemetry_config(std::move(config))) {
    if (!config_.enabled) {
        return;
    }

    database_path_ = config_.output_dir / config_.run_id / "telemetry.sqlite";
    try {
        std::filesystem::create_directories(database_path_.parent_path());
        impl_ = new Impl();
        impl_->open(database_path_);

        auto* stmt = impl_->insert_run.get();
        BindText(stmt, 1, config_.run_id);
        sqlite3_bind_int(stmt, 2, static_cast<int>(TELEMETRY_SCHEMA_VERSION));
        BindText(stmt, 3, to_string(config_.profile));
        BindText(stmt, 4, config_.output_dir.string());
        const std::string scenario_json = ScenarioJson(config_);
        BindText(stmt, 5, scenario_json);
        impl_->insert_run.step("insert run");
        ++impl_->buffered_writes;

        spdlog::info("[TelemetrySystem] SQLite telemetry enabled: {}", database_path_.string());
    } catch (const std::exception& e) {
        delete impl_;
        impl_ = nullptr;
        config_.enabled = false;
        HandleError("open telemetry database", e.what());
    }
}

TelemetrySystem::TelemetrySystem(const std::filesystem::path& output_dir, std::string_view run_id)
    : TelemetrySystem(TelemetryConfig{.output_dir = output_dir, .run_id = std::string(run_id)}) {}

TelemetrySystem::~TelemetrySystem() {
    try {
        flush();
    } catch (const std::exception& e) {
        spdlog::warn("[TelemetrySystem] flush during destruction failed: {}", e.what());
    }
    delete impl_;
    impl_ = nullptr;
}

void TelemetrySystem::tick(SimulationContext& context) {
    if (!config_.enabled || impl_ == nullptr) {
        return;
    }

    using Clock = std::chrono::high_resolution_clock;
    using Ms = std::chrono::duration<double, std::milli>;
    const auto telemetry_t0 = Clock::now();

    tick_counter_ = context.tick_count();
    DetectAnomalies(context);
    RecordTick(context);
    RecordSystemTimings(context);
    RecordReproductionFunnel(context);

    const bool periodic_snapshot =
        config_.entity_snapshot_interval_ticks > 0 &&
        (context.tick_count() % config_.entity_snapshot_interval_ticks) == 0;
    if (periodic_snapshot) {
        MaybeRecordEntitySnapshots(context, "periodic");
    }
    if (!forced_snapshot_reason_.empty()) {
        MaybeRecordEntitySnapshots(context, forced_snapshot_reason_);
        forced_snapshot_reason_.clear();
    }

    if ((context.tick_count() + 1) % config_.flush_interval_ticks == 0 ||
        impl_->buffered_writes >= config_.max_buffered_events) {
        flush();
    }

    try {
        const auto telemetry_t1 = Clock::now();
        auto* stmt = impl_->insert_system_timing.get();
        sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(context.tick_count()));
        sqlite3_bind_int(stmt, 2, static_cast<int>(FramePhase::Accounting));
        BindText(stmt, 3, name_);
        BindReal(stmt, 4, Ms(telemetry_t1 - telemetry_t0).count());
        impl_->insert_system_timing.step("insert telemetry self timing");
        ++impl_->buffered_writes;
    } catch (const std::exception& e) {
        HandleError("record telemetry self timing", e.what());
    }

    tick_counter_ = context.tick_count() + 1;
}

void TelemetrySystem::record_event(TelemetryEventType type,
                                   std::uint64_t tick,
                                   double sim_time,
                                   std::uint32_t entity_id,
                                   std::uint32_t related_entity_id,
                                   genetics::GenomeId genome_id,
                                   SpeciesId species_id,
                                   std::string_view severity,
                                   std::string payload_json) {
    if (!config_.enabled || impl_ == nullptr || config_.event_mode == TelemetryCaptureMode::Off) {
        ++events_dropped_total_;
        return;
    }

    try {
        auto* stmt = impl_->insert_event.get();
        sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
        BindReal(stmt, 2, sim_time);
        BindText(stmt, 3, to_string(type));
        sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(entity_id));
        sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(related_entity_id));
        sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(genome_id));
        sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(species_id));
        BindText(stmt, 8, severity);
        BindText(stmt, 9, payload_json);
        impl_->insert_event.step("insert event");
        ++impl_->buffered_writes;
        ++events_written_total_;
    } catch (const std::exception& e) {
        ++events_dropped_total_;
        HandleError("record event", e.what());
    }
}

void TelemetrySystem::emit_spawn(double sim_time, const SpawnEventData& d) {
    Json payload{{"parent_a", d.parent_a}, {"parent_b", d.parent_b}, {"asexual", d.asexual}, {"x", d.x}, {"z", d.z}};
    record_event(TelemetryEventType::ENTITY_SPAWN, tick_counter_, sim_time, d.entity_id, 0, d.genome_id,
                 d.species_id, "info", payload.dump());
}

void TelemetrySystem::emit_death(double sim_time, const DeathEventData& d) {
    Json payload{{"cause", to_string(d.cause)},
                 {"age", d.age},
                 {"energy", d.energy},
                 {"max_energy", d.max_energy},
                 {"offspring_count", d.offspring_count},
                 {"fitness", d.fitness},
                 {"x", d.x},
                 {"z", d.z}};
    record_event(TelemetryEventType::ENTITY_DEATH, tick_counter_, sim_time, d.entity_id, 0, d.genome_id,
                 d.species_id, "info", payload.dump());
}

void TelemetrySystem::emit_feeding(double sim_time, const FeedingEventData& d) {
    Json payload{{"is_carnivore", d.is_carnivore},
                 {"energy_transferred", d.energy_transferred},
                 {"actor_energy_before", d.actor_energy_before},
                 {"target_energy_before", d.target_energy_before},
                 {"x", d.x},
                 {"z", d.z}};
    record_event(TelemetryEventType::FEEDING_EVENT, tick_counter_, sim_time, d.actor_id, d.target_id,
                 d.actor_genome, d.actor_species, "debug", payload.dump());
}

void TelemetrySystem::emit_species_created(double sim_time, const SpeciesCreatedData& d) {
    Json payload{{"founding_genome", d.founding_genome}, {"threshold", d.threshold}};
    record_event(TelemetryEventType::SPECIES_CREATED, tick_counter_, sim_time, 0, 0, d.founding_genome,
                 d.species_id, "info", payload.dump());
}

void TelemetrySystem::emit_species_extinct(double sim_time, const SpeciesExtinctData& d) {
    Json payload{{"last_population", d.last_population}, {"lifetime_ticks", d.lifetime_ticks}};
    record_event(TelemetryEventType::SPECIES_EXTINCT, tick_counter_, sim_time, 0, 0, 0, d.species_id,
                 "warn", payload.dump());
}

void TelemetrySystem::emit_brain_output(double sim_time, const BrainOutputData& d) {
    if (!ShouldCaptureSample(config_.brain_trace_sample_rate, d.entity_id) &&
        config_.profile != TelemetryProfile::Forensic) {
        return;
    }

    Json payload{{"jump", d.jump}, {"hunger", d.hunger}, {"energy_frac", d.energy_frac}, {"speed", d.speed}};
    record_event(TelemetryEventType::BRAIN_OUTPUT, tick_counter_, sim_time, d.entity_id, 0, d.genome_id,
                 d.species_id, "debug", payload.dump());

    if (impl_ == nullptr) {
        return;
    }
    try {
        auto* stmt = impl_->insert_brain_trace.get();
        sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick_counter_));
        sqlite3_bind_int64(stmt, 2, d.entity_id);
        sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(d.genome_id));
        sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(d.species_id));
        BindReal(stmt, 5, d.impulse_x);
        BindReal(stmt, 6, d.impulse_z);
        sqlite3_bind_int(stmt, 7, BoolInt(d.eat));
        sqlite3_bind_int(stmt, 8, BoolInt(d.attack));
        sqlite3_bind_int(stmt, 9, 1);
        BindText(stmt, 10, payload.dump());
        impl_->insert_brain_trace.step("insert brain trace");
        ++impl_->buffered_writes;
    } catch (const std::exception& e) {
        HandleError("record brain trace", e.what());
    }
}

void TelemetrySystem::emit_actuation(double sim_time, const ActuationData& d) {
    if (!ShouldCaptureSample(config_.movement_trace_sample_rate, d.entity_id) &&
        config_.profile != TelemetryProfile::Forensic) {
        return;
    }

    Json payload{{"force_x", d.force_x},
                 {"force_z", d.force_z},
                 {"movement_cost", d.movement_cost},
                 {"jumped", d.jumped}};
    record_event(TelemetryEventType::ACTUATION_APPLIED, tick_counter_, sim_time, d.entity_id, 0, d.genome_id,
                 0, "debug", payload.dump());
}

void TelemetrySystem::emit_rescue(double sim_time, const RescueEventData& d) {
    Json payload{{"before_count", d.before_count},
                 {"spawned", d.spawned},
                 {"after_count", d.after_count},
                 {"grace_ticks", d.grace_ticks},
                 {"effective_min_viable", d.effective_min_viable}};
    record_event(TelemetryEventType::POPULATION_RESCUE, tick_counter_, sim_time, 0, 0, 0, 0, "warn", payload.dump());
    force_snapshot("population_rescue");
}

void TelemetrySystem::emit_cull(double sim_time, const CullEventData& d) {
    Json payload{{"before_count", d.before_count},
                 {"culled", d.culled},
                 {"after_count", d.after_count},
                 {"hard_cap", d.hard_cap},
                 {"target_cap", d.target_cap}};
    record_event(TelemetryEventType::OVERPOPULATION_CULL, tick_counter_, sim_time, 0, 0, 0, 0, "warn", payload.dump());
    force_snapshot("overpopulation_cull");
}

void TelemetrySystem::emit_lineage(double sim_time,
                                   genetics::GenomeId child,
                                   genetics::GenomeId parent_a,
                                   genetics::GenomeId parent_b,
                                   bool asexual) {
    Json payload{{"child", child}, {"parent_a", parent_a}, {"parent_b", parent_b}, {"asexual", asexual}};
    record_event(TelemetryEventType::LINEAGE_LINK, tick_counter_, sim_time, 0, 0, child, 0, "info", payload.dump());
}

void TelemetrySystem::emit_traits(double sim_time, genetics::GenomeId genome_id, const std::vector<float>& traits) {
    Json payload;
    payload["traits"] = traits;
    record_event(TelemetryEventType::GENOME_TRAITS, tick_counter_, sim_time, 0, 0, genome_id, 0, "debug",
                 payload.dump());
}

void TelemetrySystem::force_snapshot(std::string reason) {
    if (config_.anomaly_snapshots && forced_snapshot_reason_.empty()) {
        forced_snapshot_reason_ = std::move(reason);
    }
}

void TelemetrySystem::flush() {
    if (!config_.enabled || impl_ == nullptr) {
        return;
    }
    try {
        impl_->commit_and_restart();
    } catch (const std::exception& e) {
        HandleError("flush", e.what());
    }
}

void TelemetrySystem::RecordTick(SimulationContext& context) {
    if (config_.tick_metrics_mode == TelemetryCaptureMode::Off) {
        return;
    }

    auto& registry = context.registry();
    const EnergyStats energy = ComputeEnergyStats(registry);
    const std::size_t plants = CountAlivePlants(registry);
    const std::size_t creatures = energy.count;
    std::uint64_t births_total = 0;
    std::uint64_t deaths_total = 0;
    if (const auto* counters = context.world().population_event_counters()) {
        births_total = counters->births_total;
        deaths_total = counters->deaths_total;
    }
    const std::uint64_t births_delta = births_total - prev_births_total_;
    const std::uint64_t deaths_delta = deaths_total - prev_deaths_total_;
    prev_births_total_ = births_total;
    prev_deaths_total_ = deaths_total;

    double soil_mean = 0.0;
    if (const auto* volume = context.world().soil_volume()) {
        soil_mean = volume->mean_nitrogen();
    } else if (const auto* grid = context.world().soil_grid()) {
        soil_mean = grid->mean_nutrient();
    }

    try {
        auto* stmt = impl_->insert_tick.get();
        sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(context.tick_count()));
        BindReal(stmt, 2, context.simulation_time());
        BindReal(stmt, 3, context.fixed_dt());
        BindReal(stmt, 4, TotalFrameMs(context.telemetry()));
        sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(registry.storage<entt::entity>().in_use()));
        sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(creatures));
        sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(plants));
        sqlite3_bind_int64(stmt, 8, static_cast<sqlite3_int64>(births_delta));
        sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(deaths_delta));
        sqlite3_bind_int64(stmt, 10, static_cast<sqlite3_int64>(births_total));
        sqlite3_bind_int64(stmt, 11, static_cast<sqlite3_int64>(deaths_total));
        BindReal(stmt, 12, energy.mean);
        BindReal(stmt, 13, energy.min);
        BindReal(stmt, 14, energy.max);
        BindReal(stmt, 15, energy.stddev);
        BindReal(stmt, 16, soil_mean);
        sqlite3_bind_int(stmt, 17, forced_snapshot_reason_.empty() ? 0 : 1);
        impl_->insert_tick.step("insert tick");
        ++impl_->buffered_writes;
    } catch (const std::exception& e) {
        HandleError("record tick", e.what());
    }
}

void TelemetrySystem::RecordSystemTimings(SimulationContext& context) {
    if (config_.system_timing_mode == TelemetryCaptureMode::Off) {
        return;
    }

    try {
        for (const auto& timing : context.telemetry().system_timings) {
            auto* stmt = impl_->insert_system_timing.get();
            sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(context.tick_count()));
            sqlite3_bind_int(stmt, 2, static_cast<int>(timing.phase));
            BindText(stmt, 3, timing.system_name);
            BindReal(stmt, 4, timing.duration_ms);
            impl_->insert_system_timing.step("insert system timing");
            ++impl_->buffered_writes;
        }
    } catch (const std::exception& e) {
        HandleError("record system timings", e.what());
    }
}

void TelemetrySystem::RecordReproductionFunnel(SimulationContext& context) {
    int juveniles = 0;
    int adults = 0;
    int energy_ok = 0;
    int timer_ok = 0;
    int ready = 0;

    auto view = context.registry().view<LifecycleComponent, ReproductionComponent, MetabolismComponent>();
    for (auto entity : view) {
        const auto& lifecycle = view.get<LifecycleComponent>(entity);
        const auto& reproduction = view.get<ReproductionComponent>(entity);
        const auto& metabolism = view.get<MetabolismComponent>(entity);
        if (!lifecycle.reproduction_allowed) {
            ++juveniles;
            continue;
        }
        ++adults;
        const bool has_energy = metabolism.energy >= reproduction.energy_threshold;
        const bool has_timer = reproduction.timer <= 0.0;
        energy_ok += BoolInt(has_energy);
        timer_ok += BoolInt(has_timer);
        ready += BoolInt(has_energy && has_timer);
    }

    try {
        auto* stmt = impl_->insert_funnel.get();
        sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(context.tick_count()));
        sqlite3_bind_int(stmt, 2, juveniles);
        sqlite3_bind_int(stmt, 3, adults);
        sqlite3_bind_int(stmt, 4, energy_ok);
        sqlite3_bind_int(stmt, 5, timer_ok);
        sqlite3_bind_int(stmt, 6, ready);
        sqlite3_bind_int(stmt, 7, ready);
        sqlite3_bind_int(stmt, 8, 0);
        sqlite3_bind_int(stmt, 9, 0);
        sqlite3_bind_int(stmt, 10, 0);
        sqlite3_bind_int(stmt, 11, adults - energy_ok);
        impl_->insert_funnel.step("insert reproduction funnel");
        ++impl_->buffered_writes;
    } catch (const std::exception& e) {
        HandleError("record reproduction funnel", e.what());
    }
}

void TelemetrySystem::MaybeRecordEntitySnapshots(SimulationContext& context, std::string_view reason) {
    auto& registry = context.registry();

    try {
        auto creature_view = registry.view<TransformComponent, MetabolismComponent>();
        for (auto entity : creature_view) {
            const auto& transform = creature_view.get<TransformComponent>(entity);
            const auto& metabolism = creature_view.get<MetabolismComponent>(entity);
            const auto* kinematics = registry.try_get<KinematicsComponent>(entity);
            const auto* genome = registry.try_get<GenomeHandleComponent>(entity);
            const auto* lifecycle = registry.try_get<LifecycleComponent>(entity);
            const auto* reproduction = registry.try_get<ReproductionComponent>(entity);
            const auto* actuation = registry.try_get<ActuationComponent>(entity);

            Json payload;
            if (reproduction != nullptr) {
                payload["repro_timer"] = reproduction->timer;
                payload["repro_threshold"] = reproduction->energy_threshold;
            }
            if (actuation != nullptr) {
                payload["eat"] = actuation->eat;
                payload["attack"] = actuation->attack;
                payload["impulse_x"] = actuation->impulse_x;
                payload["impulse_z"] = actuation->impulse_z;
            }

            auto* stmt = impl_->insert_snapshot.get();
            sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(context.tick_count()));
            sqlite3_bind_int64(stmt, 2, static_cast<sqlite3_int64>(EntityId(entity)));
            BindText(stmt, 3, "creature");
            sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(genome != nullptr ? genome->id : 0));
            sqlite3_bind_int64(stmt, 5, 0);
            BindReal(stmt, 6, transform.position.x);
            BindReal(stmt, 7, transform.position.y);
            BindReal(stmt, 8, transform.position.z);
            BindReal(stmt, 9, kinematics != nullptr ? kinematics->linear_velocity.x : 0.0);
            BindReal(stmt, 10, kinematics != nullptr ? kinematics->linear_velocity.y : 0.0);
            BindReal(stmt, 11, kinematics != nullptr ? kinematics->linear_velocity.z : 0.0);
            BindReal(stmt, 12, metabolism.energy);
            BindReal(stmt, 13, lifecycle != nullptr ? lifecycle->age : metabolism.age);
            sqlite3_bind_int64(stmt, 14, lifecycle != nullptr ? lifecycle->stage_index : 0);
            sqlite3_bind_int(stmt, 15, metabolism.energy > 0.0);
            BindText(stmt, 16, reason);
            const std::string payload_json = payload.dump();
            BindText(stmt, 17, payload_json);
            impl_->insert_snapshot.step("insert creature snapshot");
            ++impl_->buffered_writes;
        }

        auto plant_view = registry.view<TransformComponent, PlantComponent>();
        for (auto entity : plant_view) {
            if (config_.profile != TelemetryProfile::Forensic &&
                !ShouldCaptureSample(config_.plant_snapshot_sample_rate, EntityId(entity))) {
                continue;
            }

            const auto& transform = plant_view.get<TransformComponent>(entity);
            const auto& plant = plant_view.get<PlantComponent>(entity);
            Json payload{{"seed_timer", plant.seed_timer}, {"radius", plant.radius}};

            auto* stmt = impl_->insert_snapshot.get();
            sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(context.tick_count()));
            sqlite3_bind_int64(stmt, 2, static_cast<sqlite3_int64>(EntityId(entity)));
            BindText(stmt, 3, "plant");
            sqlite3_bind_int64(stmt, 4, 0);
            sqlite3_bind_int64(stmt, 5, plant.species_id);
            BindReal(stmt, 6, transform.position.x);
            BindReal(stmt, 7, transform.position.y);
            BindReal(stmt, 8, transform.position.z);
            BindReal(stmt, 9, 0.0);
            BindReal(stmt, 10, 0.0);
            BindReal(stmt, 11, 0.0);
            BindReal(stmt, 12, plant.energy);
            BindReal(stmt, 13, 0.0);
            sqlite3_bind_int64(stmt, 14, 0);
            sqlite3_bind_int(stmt, 15, BoolInt(plant.alive));
            BindText(stmt, 16, reason);
            const std::string payload_json = payload.dump();
            BindText(stmt, 17, payload_json);
            impl_->insert_snapshot.step("insert plant snapshot");
            ++impl_->buffered_writes;
        }
    } catch (const std::exception& e) {
        HandleError("record entity snapshots", e.what());
    }
}

void TelemetrySystem::DetectAnomalies(SimulationContext& context) {
    const double wall_ms = TotalFrameMs(context.telemetry());
    const std::size_t creatures = ComputeEnergyStats(context.registry()).count;

    auto emit_anomaly = [&](std::string_view code, std::string_view message, const Json& payload) {
        try {
            auto* stmt = impl_->insert_anomaly.get();
            sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(context.tick_count()));
            BindText(stmt, 2, "warn");
            BindText(stmt, 3, code);
            BindText(stmt, 4, message);
            const std::string payload_json = payload.dump();
            BindText(stmt, 5, payload_json);
            impl_->insert_anomaly.step("insert anomaly");
            ++impl_->buffered_writes;
            record_event(TelemetryEventType::ANOMALY, context.tick_count(), context.simulation_time(), 0, 0, 0, 0,
                         "warn", payload_json);
            force_snapshot(std::string(code));
        } catch (const std::exception& e) {
            HandleError("record anomaly", e.what());
        }
    };

    if (recent_tick_wall_ms_.size() >= 30) {
        std::vector<double> sorted = recent_tick_wall_ms_;
        std::sort(sorted.begin(), sorted.end());
        const double median = sorted[sorted.size() / 2];
        const double absolute_threshold_ms = config_.profile == TelemetryProfile::Forensic ? 10.0 : 25.0;
        if (median > 0.0 && wall_ms > median * 10.0 && wall_ms > absolute_threshold_ms) {
            emit_anomaly("slow_tick", "tick wall time exceeded 10x rolling median",
                         Json{{"wall_ms", wall_ms}, {"median_ms", median}});
        }
    }
    recent_tick_wall_ms_.push_back(wall_ms);
    if (recent_tick_wall_ms_.size() > 60) {
        recent_tick_wall_ms_.erase(recent_tick_wall_ms_.begin());
    }

    if (recent_populations_.size() >= 10) {
        const std::size_t old = recent_populations_.front();
        if (old > 0 && creatures * 2 < old) {
            emit_anomaly("population_drop", "population dropped by more than 50 percent over recent window",
                         Json{{"old_population", old}, {"current_population", creatures}});
        }
    }
    recent_populations_.push_back(creatures);
    if (recent_populations_.size() > 10) {
        recent_populations_.erase(recent_populations_.begin());
    }
}

void TelemetrySystem::HandleError(std::string_view operation, std::string_view message) {
    if (config_.fail_on_db_error) {
        throw std::runtime_error(std::string(operation) + ": " + std::string(message));
    }
    spdlog::warn("[TelemetrySystem] {} failed: {}", operation, message);
}

bool TelemetrySystem::ShouldCaptureSample(double rate, std::uint32_t entity_id) const noexcept {
    if (rate >= 1.0) {
        return true;
    }
    if (rate <= 0.0) {
        return false;
    }
    const std::uint32_t bucket = static_cast<std::uint32_t>(std::max(1.0, 1.0 / rate));
    return ((entity_id + static_cast<std::uint32_t>(tick_counter_)) % bucket) == 0;
}

}  // namespace evolution::sim
