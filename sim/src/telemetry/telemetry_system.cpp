#include "evolution/sim/telemetry_system.h"
#include "evolution/sim/environment/plant_genetics.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"

#include <algorithm>
#include <chrono>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <numeric>
#include <optional>
#include <variant>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <sqlite3.h>

#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

namespace {

using Json = nlohmann::json;

constexpr const char *kSchemaSql = R"sql(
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

CREATE TABLE IF NOT EXISTS disease_summaries (
    tick INTEGER PRIMARY KEY,
    sim_time REAL NOT NULL,
    population INTEGER NOT NULL,
    infected INTEGER NOT NULL,
    prevalence REAL NOT NULL,
    new_infections INTEGER NOT NULL,
    recoveries INTEGER NOT NULL,
    deaths INTEGER NOT NULL,
    infections_total INTEGER NOT NULL,
    recoveries_total INTEGER NOT NULL,
    deaths_total INTEGER NOT NULL,
    distinct_antigens INTEGER NOT NULL,
    mean_virulence REAL NOT NULL,
    sd_virulence REAL NOT NULL,
    host_receptor_diversity REAL NOT NULL,
    mean_investment REAL NOT NULL,
    payload_json TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS energy_accounting (
    tick INTEGER PRIMARY KEY,
    mode TEXT NOT NULL,
    opening_creature_energy REAL NOT NULL,
    opening_gut_substrate REAL NOT NULL,
    opening_plant_energy REAL NOT NULL,
    closing_creature_energy REAL NOT NULL,
    closing_gut_substrate REAL NOT NULL,
    closing_plant_energy REAL NOT NULL,
    opening_creature_count INTEGER NOT NULL,
    opening_plant_count INTEGER NOT NULL,
    closing_creature_count INTEGER NOT NULL,
    closing_plant_count INTEGER NOT NULL,
    opening_discontinuity REAL NOT NULL,
    observed_storage_delta REAL NOT NULL,
    tracked_storage_delta REAL NOT NULL,
    closure_error REAL NOT NULL,
    external_input REAL NOT NULL,
    metabolic_dissipation REAL NOT NULL,
    locomotion_dissipation REAL NOT NULL,
    hydration_dissipation REAL NOT NULL,
    herbivory_conversion REAL NOT NULL,
    digestion_dissipation REAL NOT NULL,
    predation_conversion REAL NOT NULL,
    reproduction_conversion REAL NOT NULL,
    lifecycle_adjustment REAL NOT NULL,
    plant_seeding_adjustment REAL NOT NULL,
    death_export REAL NOT NULL,
    plant_cleanup_export REAL NOT NULL,
    population_control_adjustment REAL NOT NULL,
    god_tool_adjustment REAL NOT NULL,
    primary_production REAL NOT NULL,
    consumer_demand REAL NOT NULL,
    assimilated_energy REAL NOT NULL,
    metabolic_movement_expenditure REAL NOT NULL,
    reproductive_investment REAL NOT NULL,
    nutrient_uptake REAL NOT NULL,
    nutrient_return REAL NOT NULL,
    demand_primary_production_ratio REAL NOT NULL,
    assimilation_expenditure_ratio REAL NOT NULL,
    reproductive_investment_net_intake_ratio REAL NOT NULL,
    edible_biomass_local_demand_ratio REAL NOT NULL,
    nutrient_uptake_return_ratio REAL NOT NULL,
    resource_recovery_ticks REAL NOT NULL,
    resource_recovery_active INTEGER NOT NULL,
    opening_soil_mineral_nitrogen REAL NOT NULL,
    opening_plant_nitrogen REAL NOT NULL,
    opening_gut_nitrogen REAL NOT NULL,
    closing_soil_mineral_nitrogen REAL NOT NULL,
    closing_plant_nitrogen REAL NOT NULL,
    closing_gut_nitrogen REAL NOT NULL,
    nitrogen_opening_discontinuity REAL NOT NULL,
    external_nitrogen_input REAL NOT NULL,
    nitrogen_export REAL NOT NULL,
    observed_nitrogen_delta REAL NOT NULL,
    nitrogen_closure_error REAL NOT NULL,
    disease_dissipation REAL NOT NULL DEFAULT 0
);

-- simulation_app_tick_v1: caller stopwatch around the complete SimulationApp::tick.
CREATE TABLE IF NOT EXISTS frame_timings (
    tick INTEGER PRIMARY KEY,
    duration_ms REAL NOT NULL
);

CREATE TABLE IF NOT EXISTS system_timings (
    tick INTEGER NOT NULL,
    phase INTEGER NOT NULL,
    system_name TEXT NOT NULL,
    duration_ms REAL NOT NULL
);

CREATE TABLE IF NOT EXISTS system_job_metrics (
    tick INTEGER NOT NULL,
    phase INTEGER NOT NULL,
    system_name TEXT NOT NULL,
    worker_count INTEGER NOT NULL,
    parallel_for_calls INTEGER NOT NULL,
    parallel_for_chunks INTEGER NOT NULL,
    parallel_for_items INTEGER NOT NULL,
    main_thread_wait_ms REAL NOT NULL,
    worker_busy_ms REAL NOT NULL,
    queue_depth_max INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS kernel_metrics (
    tick INTEGER NOT NULL,
    kernel_name TEXT NOT NULL,
    worker_count INTEGER NOT NULL,
    chunks INTEGER NOT NULL,
    items INTEGER NOT NULL,
    wall_ms REAL NOT NULL,
    worker_busy_ms REAL NOT NULL,
    caller_busy_ms REAL NOT NULL,
    min_chunk_ms REAL NOT NULL,
    max_chunk_ms REAL NOT NULL,
    total_chunk_ms REAL NOT NULL
);

CREATE TABLE IF NOT EXISTS runtime_metrics (
    tick INTEGER PRIMARY KEY,
    worker_count INTEGER NOT NULL,
    parallel_for_calls INTEGER NOT NULL,
    parallel_for_chunks INTEGER NOT NULL,
    parallel_for_items INTEGER NOT NULL,
    main_thread_wait_ms REAL NOT NULL,
    worker_busy_ms REAL NOT NULL,
    worker_idle_ms REAL NOT NULL,
    queue_depth_max INTEGER NOT NULL,
    systems_due INTEGER NOT NULL,
    systems_skipped INTEGER NOT NULL,
    telemetry_queue_depth_max INTEGER NOT NULL DEFAULT 0,
    telemetry_enqueued INTEGER NOT NULL DEFAULT 0,
    telemetry_completed INTEGER NOT NULL DEFAULT 0,
    telemetry_dropped INTEGER NOT NULL DEFAULT 0,
    telemetry_enqueue_wait_ms REAL NOT NULL DEFAULT 0,
    telemetry_writer_busy_ms REAL NOT NULL DEFAULT 0
    ,telemetry_sampled_out INTEGER NOT NULL DEFAULT 0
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
    eat_source INTEGER NOT NULL DEFAULT 0,
    attack INTEGER NOT NULL,
    move_source INTEGER NOT NULL DEFAULT 0,
    fresh_decision INTEGER NOT NULL,
    payload_json TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS brain_prediction_samples (
    tick INTEGER NOT NULL,
    entity_id INTEGER NOT NULL,
    genome_id INTEGER NOT NULL,
    species_id INTEGER NOT NULL,
    patch_id INTEGER NOT NULL,
    energy_frac REAL NOT NULL,
    hunger REAL NOT NULL,
    hidden_state_norm REAL NOT NULL,
    hidden_state_hash0 REAL NOT NULL DEFAULT 0.0,
    hidden_state_hash1 REAL NOT NULL DEFAULT 0.0,
    pred_food_gain_32 REAL NOT NULL,
    actual_food_gain_32 REAL NOT NULL,
    pred_hazard_32 REAL NOT NULL,
    actual_hazard_32 REAL NOT NULL,
    pred_energy_32 REAL NOT NULL,
    actual_energy_32 REAL NOT NULL,
    pred_patch_value_256 REAL NOT NULL,
    actual_patch_value_256 REAL NOT NULL,
    pred_local_plant_density_256 REAL NOT NULL,
    actual_local_plant_density_256 REAL NOT NULL,
    pred_alive_256 REAL NOT NULL,
    actual_alive_256 REAL NOT NULL,
    abs_error_sum REAL NOT NULL,
    squared_error_sum REAL NOT NULL,
    empowerment_estimate REAL NOT NULL,
    information_gain_proxy REAL NOT NULL,
    homeostatic_deviation REAL NOT NULL
);

CREATE TABLE IF NOT EXISTS brain_option_events (
    tick INTEGER NOT NULL,
    entity_id INTEGER NOT NULL,
    genome_id INTEGER NOT NULL,
    species_id INTEGER NOT NULL,
    old_option INTEGER NOT NULL,
    new_option INTEGER NOT NULL,
    option_age_s REAL NOT NULL,
    option_strength REAL NOT NULL,
    option_margin REAL NOT NULL,
    patch_id INTEGER NOT NULL,
    energy_frac REAL NOT NULL,
    hunger REAL NOT NULL,
    local_grazing REAL NOT NULL,
    local_danger REAL NOT NULL,
    local_food_density REAL NOT NULL,
    reason_code INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS patch_memory_events (
    tick INTEGER NOT NULL,
    entity_id INTEGER NOT NULL,
    genome_id INTEGER NOT NULL,
    species_id INTEGER NOT NULL,
    event_type INTEGER NOT NULL,
    slot_index INTEGER NOT NULL,
    patch_id INTEGER NOT NULL,
    old_expected_food REAL NOT NULL,
    new_expected_food REAL NOT NULL,
    old_expected_risk REAL NOT NULL,
    new_expected_risk REAL NOT NULL,
    visit_count INTEGER NOT NULL,
    time_since_last_visit INTEGER NOT NULL,
    food_gain_since_entry REAL NOT NULL,
    hazard_since_entry REAL NOT NULL,
    grazing_at_entry REAL NOT NULL,
    grazing_at_exit REAL NOT NULL,
    plant_density_at_entry REAL NOT NULL,
    plant_density_at_exit REAL NOT NULL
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
    blocked_energy INTEGER NOT NULL,
    blocked_feeding INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS memory_grid_summaries (
    tick INTEGER NOT NULL,
    sim_time REAL NOT NULL,
    trace TEXT NOT NULL,
    mean REAL NOT NULL,
    max REAL NOT NULL,
    p95 REAL NOT NULL,
    deposited REAL NOT NULL,
    active_cells INTEGER NOT NULL,
    total_cells INTEGER NOT NULL,
    active_cell_fraction REAL NOT NULL,
    p95_over_mean REAL NOT NULL,
    hotspot_x REAL NOT NULL,
    hotspot_z REAL NOT NULL,
    update_ms REAL NOT NULL,
    perception_samples INTEGER NOT NULL,
    plant_samples INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS plant_patch_summaries (
    tick INTEGER NOT NULL,
    sim_time REAL NOT NULL,
    patch_id INTEGER NOT NULL,
    live_plants INTEGER NOT NULL,
    dormant_plants INTEGER NOT NULL,
    total_energy REAL NOT NULL,
    mean_energy REAL NOT NULL,
    max_energy REAL NOT NULL
);

CREATE TABLE IF NOT EXISTS patch_snapshots (
    run_id TEXT NOT NULL,
    tick INTEGER NOT NULL,
    window_id INTEGER NOT NULL,
    sim_time REAL NOT NULL,
    patch_id INTEGER NOT NULL,
    ix INTEGER NOT NULL,
    iz INTEGER NOT NULL,
    biome_id INTEGER NOT NULL,
    water_zone INTEGER NOT NULL,
    stage TEXT NOT NULL,
    nutrient_fast REAL NOT NULL,
    nutrient_slow REAL NOT NULL,
    moisture REAL NOT NULL,
    grazing_short REAL NOT NULL,
    grazing_long REAL NOT NULL,
    traffic REAL NOT NULL,
    danger REAL NOT NULL,
    corpse_nutrients REAL NOT NULL,
    disturbance REAL NOT NULL,
    total_biomass REAL NOT NULL,
    biomass_g0 REAL NOT NULL,
    biomass_g1 REAL NOT NULL,
    biomass_g2 REAL NOT NULL,
    biomass_g3 REAL NOT NULL,
    biomass_g4 REAL NOT NULL,
    biomass_g5 REAL NOT NULL,
    biomass_g6 REAL NOT NULL,
    biomass_g7 REAL NOT NULL,
    seed_bank_g0 REAL NOT NULL,
    seed_bank_g1 REAL NOT NULL,
    seed_bank_g2 REAL NOT NULL,
    seed_bank_g3 REAL NOT NULL,
    seed_bank_g4 REAL NOT NULL,
    seed_bank_g5 REAL NOT NULL,
    seed_bank_g6 REAL NOT NULL,
    seed_bank_g7 REAL NOT NULL,
    biomass_json TEXT NOT NULL,
    seed_bank_json TEXT NOT NULL,
    plant_count INTEGER NOT NULL,
    creature_density REAL NOT NULL,
    recent_visits REAL NOT NULL,
    recent_food_gain REAL NOT NULL,
    recent_births REAL NOT NULL,
    recent_deaths REAL NOT NULL,
    patch_carrying_capacity REAL NOT NULL,
    patch_version INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS patch_events (
    tick INTEGER NOT NULL,
    sim_time REAL NOT NULL,
    patch_id INTEGER NOT NULL,
    event_type TEXT NOT NULL,
    source_entity_id INTEGER NOT NULL,
    source_stable_id INTEGER NOT NULL,
    target_entity_id INTEGER NOT NULL,
    target_stable_id INTEGER NOT NULL,
    lineage_id INTEGER NOT NULL,
    founder_lineage INTEGER NOT NULL,
    generation INTEGER NOT NULL,
    plant_species_id INTEGER NOT NULL,
    resource_guild INTEGER NOT NULL,
    amount REAL NOT NULL,
    energy_delta REAL NOT NULL,
    damage_delta REAL NOT NULL,
    pre_stage TEXT NOT NULL,
    post_stage TEXT NOT NULL,
    pre_total_biomass REAL NOT NULL,
    post_total_biomass REAL NOT NULL,
    pre_grazing REAL NOT NULL,
    post_grazing REAL NOT NULL,
    pre_corpse REAL NOT NULL,
    post_corpse REAL NOT NULL
);

CREATE TABLE IF NOT EXISTS anomalies (
    tick INTEGER NOT NULL,
    severity TEXT NOT NULL,
    code TEXT NOT NULL,
    message TEXT NOT NULL,
    payload_json TEXT NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_system_timings_tick ON system_timings(tick);
CREATE INDEX IF NOT EXISTS idx_system_job_metrics_tick ON system_job_metrics(tick);
CREATE INDEX IF NOT EXISTS idx_runtime_metrics_tick ON runtime_metrics(tick);
CREATE INDEX IF NOT EXISTS idx_events_tick ON events(tick);
CREATE INDEX IF NOT EXISTS idx_events_entity_tick ON events(entity_id, tick);
CREATE INDEX IF NOT EXISTS idx_events_type_tick ON events(type, tick);
CREATE INDEX IF NOT EXISTS idx_snapshots_tick ON entity_snapshots(tick);
CREATE INDEX IF NOT EXISTS idx_patch_snapshots_tick ON patch_snapshots(tick);
CREATE INDEX IF NOT EXISTS idx_patch_events_tick ON patch_events(tick);
CREATE INDEX IF NOT EXISTS idx_snapshots_entity_tick ON entity_snapshots(entity_id, tick);
CREATE INDEX IF NOT EXISTS idx_brain_traces_entity_tick ON brain_traces(entity_id, tick);
CREATE INDEX IF NOT EXISTS idx_brain_prediction_entity_tick ON brain_prediction_samples(entity_id, tick);
CREATE INDEX IF NOT EXISTS idx_brain_prediction_genome_tick ON brain_prediction_samples(genome_id, tick);
CREATE INDEX IF NOT EXISTS idx_brain_option_entity_tick ON brain_option_events(entity_id, tick);
CREATE INDEX IF NOT EXISTS idx_brain_option_genome_tick ON brain_option_events(genome_id, tick);
CREATE INDEX IF NOT EXISTS idx_patch_memory_entity_tick ON patch_memory_events(entity_id, tick);
CREATE INDEX IF NOT EXISTS idx_patch_memory_patch_tick ON patch_memory_events(patch_id, tick);
CREATE INDEX IF NOT EXISTS idx_memory_grid_tick ON memory_grid_summaries(tick);
CREATE INDEX IF NOT EXISTS idx_memory_grid_trace_tick ON memory_grid_summaries(trace, tick);
CREATE INDEX IF NOT EXISTS idx_plant_patch_tick ON plant_patch_summaries(tick);
CREATE INDEX IF NOT EXISTS idx_plant_patch_id_tick ON plant_patch_summaries(patch_id, tick);
CREATE INDEX IF NOT EXISTS idx_anomalies_code_tick ON anomalies(code, tick);
)sql";

[[nodiscard]] std::string SqliteMessage(sqlite3 *db) {
  return db != nullptr ? sqlite3_errmsg(db) : "sqlite database is not open";
}

[[nodiscard]] int BoolInt(bool value) noexcept { return value ? 1 : 0; }

[[nodiscard]] std::uint32_t EntityId(entt::entity entity) noexcept {
  return entity == entt::null ? 0U : static_cast<std::uint32_t>(entity);
}

[[nodiscard]] double Sq(double value) noexcept { return value * value; }

void BindText(sqlite3_stmt *stmt, int index, std::string_view value) {
  sqlite3_bind_text(stmt, index, value.data(), static_cast<int>(value.size()),
                    SQLITE_TRANSIENT);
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
  return negative ? -std::numeric_limits<double>::max()
                  : std::numeric_limits<double>::max();
}

void BindReal(sqlite3_stmt *stmt, int index, double value) {
  sqlite3_bind_double(stmt, index, StoreableReal(value));
}

void StepAndReset(sqlite3 *db, sqlite3_stmt *stmt, std::string_view operation) {
  const int rc = sqlite3_step(stmt);
  if (rc != SQLITE_DONE) {
    std::string message =
        std::string(operation) + " failed: " + SqliteMessage(db);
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
  Statement(sqlite3 *db, const char *sql) { prepare(db, sql); }
  ~Statement() { finalize(); }

  Statement(const Statement &) = delete;
  Statement &operator=(const Statement &) = delete;

  Statement(Statement &&other) noexcept
      : db_(std::exchange(other.db_, nullptr)),
        stmt_(std::exchange(other.stmt_, nullptr)) {}

  Statement &operator=(Statement &&other) noexcept {
    if (this != &other) {
      finalize();
      db_ = std::exchange(other.db_, nullptr);
      stmt_ = std::exchange(other.stmt_, nullptr);
    }
    return *this;
  }

  void prepare(sqlite3 *db, const char *sql) {
    finalize();
    db_ = db;
    const int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt_, nullptr);
    if (rc != SQLITE_OK) {
      throw std::runtime_error("sqlite prepare failed: " + SqliteMessage(db_));
    }
  }

  [[nodiscard]] sqlite3_stmt *get() noexcept { return stmt_; }

  void step(std::string_view operation) { StepAndReset(db_, stmt_, operation); }

private:
  void finalize() noexcept {
    if (stmt_ != nullptr) {
      sqlite3_finalize(stmt_);
      stmt_ = nullptr;
    }
  }

  sqlite3 *db_{nullptr};
  sqlite3_stmt *stmt_{nullptr};
};

struct EnergyStats {
  std::size_t count{0};
  double mean{0.0};
  double min{0.0};
  double max{0.0};
  double stddev{0.0};
};

[[nodiscard]] EnergyStats ComputeEnergyStats(entt::registry &registry) {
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
  const double variance =
      std::max(0.0, sum_sq / static_cast<double>(stats.count) - Sq(stats.mean));
  stats.stddev = std::sqrt(variance);
  return stats;
}

[[nodiscard]] std::size_t CountAlivePlants(entt::registry &registry) {
  std::size_t count = 0;
  auto view = registry.view<PlantComponent>();
  for (auto entity : view) {
    if (view.get<PlantComponent>(entity).alive) {
      ++count;
    }
  }
  return count;
}

[[nodiscard]] double TotalFrameMs(const FrameTelemetry &telemetry) {
  double total = 0.0;
  for (const auto &sample : telemetry.system_timings) {
    total += sample.duration_ms;
  }
  return total;
}

[[nodiscard]] bool IsDebugSeverity(std::string_view severity) noexcept {
  return severity == "debug";
}

[[nodiscard]] std::string ScenarioJson(const TelemetryConfig &config) {
  Json j;
  j["schema_version"] = TELEMETRY_SCHEMA_VERSION;
  j["profile"] = to_string(config.profile);
  j["tick_metrics_mode"] = to_string(config.tick_metrics_mode);
  j["system_timing_mode"] = to_string(config.system_timing_mode);
  j["event_mode"] = to_string(config.event_mode);
  j["entity_snapshot_interval_ticks"] = config.entity_snapshot_interval_ticks;
  j["anomaly_snapshots"] = config.anomaly_snapshots;
  j["plant_snapshot_sample_rate"] = config.plant_snapshot_sample_rate;
  j["debug_event_sample_rate"] = config.debug_event_sample_rate;
  j["feeding_event_sample_rate"] = config.feeding_event_sample_rate;
  j["rare_event_competition_threshold"] =
      config.rare_event_competition_threshold;
  j["rare_event_damage_threshold"] = config.rare_event_damage_threshold;
  j["brain_trace_sample_rate"] = config.brain_trace_sample_rate;
  j["movement_trace_sample_rate"] = config.movement_trace_sample_rate;
  j["flush_interval_ticks"] = config.flush_interval_ticks;
  j["max_buffered_events"] = config.max_buffered_events;
  j["runtime_metrics_enabled"] = config.runtime_metrics_enabled;
  if (!config.resolved_scenario_json.empty()) {
    try {
      return Json::parse(config.resolved_scenario_json).dump();
    } catch (const std::exception &e) {
      spdlog::warn("[TelemetrySystem] resolved scenario JSON was invalid: {}", e.what());
    }
  }
  return j.dump();
}

} // namespace

struct TelemetrySystem::Impl {
  sqlite3 *db{nullptr};
  bool transaction_open{false};
  std::atomic<std::uint64_t> buffered_writes{0};
  std::uint64_t write_batch_limit{10000};
  std::mutex db_mutex;
  std::mutex queue_mutex;
  std::condition_variable queue_cv;
  std::deque<std::function<void(Impl&)>> queue;
  std::jthread writer_thread;
  bool stopping{false};
  std::size_t active_writes{0};
  std::atomic<std::uint64_t> enqueued_tasks{0};
  std::atomic<std::uint64_t> completed_tasks{0};
  std::atomic<std::uint64_t> dropped_tasks{0};
  std::atomic<std::uint64_t> queue_depth_max{0};
  std::atomic<std::uint64_t> enqueue_wait_ns{0};
  std::atomic<std::uint64_t> writer_busy_ns{0};
  std::atomic<std::uint64_t> writer_errors{0};
  std::mutex writer_error_mutex;
  std::string last_writer_error{};

  Statement insert_run;
  Statement insert_tick;
  Statement insert_frame_timing;
  Statement insert_energy_accounting;
  Statement insert_disease_summary;
  Statement insert_system_timing;
  Statement insert_system_job_metric;
  Statement insert_kernel_metric;
  Statement insert_runtime_metrics;
  Statement insert_event;
  Statement insert_snapshot;
  Statement insert_brain_trace;
  Statement insert_brain_prediction;
  Statement insert_brain_option;
  Statement insert_patch_memory;
  Statement insert_funnel;
  Statement insert_memory_grid;
  Statement insert_plant_patch;
  Statement insert_patch_snapshot;
  Statement insert_patch_event;
  Statement insert_anomaly;

  ~Impl() {
    try {
      stop_writer();
      commit();
    } catch (...) {
    }
    if (db != nullptr) {
      // Statement members finalize after this destructor body. Defer closing
      // the connection until the last statement is gone; close() returns BUSY
      // here and would leak the connection instead.
      sqlite3_close_v2(db);
      db = nullptr;
    }
  }

  void exec(const char *sql) {
    char *err = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
      std::string message = err != nullptr ? err : SqliteMessage(db);
      sqlite3_free(err);
      throw std::runtime_error(message);
    }
  }

  void try_exec(const char *sql) noexcept {
    char *err = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK && err != nullptr) {
      sqlite3_free(err);
      return;
    }
    sqlite3_free(err);
  }

  void open(const std::filesystem::path &path) {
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
    try_exec("ALTER TABLE energy_accounting ADD COLUMN disease_dissipation REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE reproduction_funnel ADD COLUMN blocked_feeding "
             "INTEGER NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE brain_traces ADD COLUMN eat_source "
             "INTEGER NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE brain_traces ADD COLUMN move_source "
             "INTEGER NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN opening_gut_substrate "
             "REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN closing_gut_substrate "
             "REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN digestion_dissipation "
             "REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN primary_production REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN consumer_demand REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN assimilated_energy REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN metabolic_movement_expenditure REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN reproductive_investment REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN nutrient_uptake REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN nutrient_return REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN demand_primary_production_ratio REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN assimilation_expenditure_ratio REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN reproductive_investment_net_intake_ratio REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN edible_biomass_local_demand_ratio REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN nutrient_uptake_return_ratio REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN resource_recovery_ticks REAL NOT NULL DEFAULT -1;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN resource_recovery_active INTEGER NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN opening_soil_mineral_nitrogen REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN opening_plant_nitrogen REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN opening_gut_nitrogen REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN closing_soil_mineral_nitrogen REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN closing_plant_nitrogen REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN closing_gut_nitrogen REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN nitrogen_opening_discontinuity REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN external_nitrogen_input REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN nitrogen_export REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN observed_nitrogen_delta REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE energy_accounting ADD COLUMN nitrogen_closure_error REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE runtime_metrics ADD COLUMN telemetry_queue_depth_max INTEGER NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE runtime_metrics ADD COLUMN telemetry_enqueued INTEGER NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE runtime_metrics ADD COLUMN telemetry_completed INTEGER NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE runtime_metrics ADD COLUMN telemetry_dropped INTEGER NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE runtime_metrics ADD COLUMN telemetry_enqueue_wait_ms REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE runtime_metrics ADD COLUMN telemetry_writer_busy_ms REAL NOT NULL DEFAULT 0;");
    try_exec("ALTER TABLE runtime_metrics ADD COLUMN telemetry_sampled_out INTEGER NOT NULL DEFAULT 0;");
    const std::string schema_sql =
        "INSERT OR REPLACE INTO meta(key, value) VALUES ('schema_version', '" +
        std::to_string(TELEMETRY_SCHEMA_VERSION) + "');";
    exec(schema_sql.c_str());
    prepare_statements();
    begin();
    start_writer();
  }

  // Called with db_mutex held by the writer. Payloads are owned by the task.
  void write_event(std::uint64_t tick, double sim_time, std::string_view type,
                   std::uint32_t entity_id, std::uint32_t related_entity_id,
                   genetics::GenomeId genome_id, SpeciesId species_id,
                   std::string_view severity, const std::string& payload_json) {
    auto *stmt = insert_event.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    BindReal(stmt, 2, sim_time);
    BindText(stmt, 3, type);
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(entity_id));
    sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(related_entity_id));
    sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(genome_id));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(species_id));
    BindText(stmt, 8, severity);
    BindText(stmt, 9, payload_json);
    insert_event.step("insert event");
    ++buffered_writes;
  }

  void start_writer() {
    writer_thread = std::jthread([this](std::stop_token token) {
      while (!token.stop_requested()) {
        std::function<void(Impl&)> task;
        {
          std::unique_lock lock(queue_mutex);
          queue_cv.wait(lock, [&] { return stopping || token.stop_requested() || !queue.empty(); });
          if ((stopping || token.stop_requested()) && queue.empty()) {
            break;
          }
          task = std::move(queue.front());
          queue.pop_front();
          ++active_writes;
        }
        try {
          const auto write_start = std::chrono::steady_clock::now();
          std::lock_guard db_lock(db_mutex);
          task(*this);
          if (buffered_writes >= write_batch_limit) {
            commit_and_restart();
          }
          const auto write_end = std::chrono::steady_clock::now();
          writer_busy_ns.fetch_add(static_cast<std::uint64_t>(
              std::chrono::duration_cast<std::chrono::nanoseconds>(write_end - write_start).count()),
              std::memory_order_relaxed);
          completed_tasks.fetch_add(1, std::memory_order_relaxed);
        } catch (const std::exception& e) {
          {
            std::lock_guard error_lock(writer_error_mutex);
            last_writer_error = e.what();
          }
          ++writer_errors;
        } catch (...) {
          {
            std::lock_guard error_lock(writer_error_mutex);
            last_writer_error = "unknown telemetry writer error";
          }
          ++writer_errors;
        }
        {
          std::lock_guard lock(queue_mutex);
          --active_writes;
        }
        queue_cv.notify_all();
      }
    });
  }

  [[nodiscard]] bool enqueue(std::function<void(Impl&)> task,
                             std::size_t max_buffered_tasks) {
    const auto wait_start = std::chrono::steady_clock::now();
    {
      std::lock_guard lock(queue_mutex);
      const auto wait_end = std::chrono::steady_clock::now();
      enqueue_wait_ns.fetch_add(static_cast<std::uint64_t>(
          std::chrono::duration_cast<std::chrono::nanoseconds>(wait_end - wait_start).count()),
          std::memory_order_relaxed);
      if (queue.size() + active_writes >= max_buffered_tasks) {
        dropped_tasks.fetch_add(1, std::memory_order_relaxed);
        return false;
      }
      queue.push_back(std::move(task));
      enqueued_tasks.fetch_add(1, std::memory_order_relaxed);
      std::uint64_t observed = queue_depth_max.load(std::memory_order_relaxed);
      const auto depth = static_cast<std::uint64_t>(queue.size());
      while (observed < depth &&
             !queue_depth_max.compare_exchange_weak(observed, depth,
                                                     std::memory_order_relaxed)) {}
    }
    queue_cv.notify_one();
    return true;
  }

  void drain_queue() {
    std::unique_lock lock(queue_mutex);
    queue_cv.wait(lock, [&] { return queue.empty() && active_writes == 0; });
  }

  void stop_writer() {
    if (!writer_thread.joinable()) {
      return;
    }
    drain_queue();
    {
      std::lock_guard lock(queue_mutex);
      stopping = true;
    }
    queue_cv.notify_all();
    writer_thread.request_stop();
    writer_thread.join();
  }

  void prepare_statements() {
    insert_run.prepare(db,
                       "INSERT OR REPLACE INTO runs(run_id, schema_version, "
                       "telemetry_profile, output_dir, scenario_json) "
                       "VALUES (?, ?, ?, ?, ?);");
    insert_kernel_metric.prepare(db, "INSERT INTO kernel_metrics VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_frame_timing.prepare(db, "INSERT INTO frame_timings(tick, duration_ms) VALUES (?, ?);");
    insert_tick.prepare(
        db, "INSERT OR REPLACE INTO ticks(tick, sim_time, fixed_dt, wall_ms, "
            "registry_size, creature_count, "
            "plant_count, births_delta, deaths_delta, births_total, "
            "deaths_total, mean_energy, min_energy, "
            "max_energy, stddev_energy, soil_mean_nitrogen, anomaly_flags) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_disease_summary.prepare(db,
        "INSERT OR REPLACE INTO disease_summaries VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_energy_accounting.prepare(
        db, "INSERT OR REPLACE INTO energy_accounting("
            "tick, mode, opening_creature_energy, opening_gut_substrate, opening_plant_energy, "
            "closing_creature_energy, closing_gut_substrate, closing_plant_energy, "
            "opening_creature_count, opening_plant_count, closing_creature_count, closing_plant_count, "
            "opening_discontinuity, observed_storage_delta, tracked_storage_delta, closure_error, "
            "external_input, metabolic_dissipation, locomotion_dissipation, hydration_dissipation, "
            "herbivory_conversion, digestion_dissipation, predation_conversion, reproduction_conversion, lifecycle_adjustment, "
            "plant_seeding_adjustment, death_export, plant_cleanup_export, population_control_adjustment, "
            "god_tool_adjustment, primary_production, consumer_demand, assimilated_energy, "
            "metabolic_movement_expenditure, reproductive_investment, nutrient_uptake, nutrient_return, "
            "demand_primary_production_ratio, assimilation_expenditure_ratio, "
            "reproductive_investment_net_intake_ratio, edible_biomass_local_demand_ratio, "
            "nutrient_uptake_return_ratio, resource_recovery_ticks, resource_recovery_active, "
            "opening_soil_mineral_nitrogen, opening_plant_nitrogen, opening_gut_nitrogen, "
            "closing_soil_mineral_nitrogen, closing_plant_nitrogen, closing_gut_nitrogen, "
            "nitrogen_opening_discontinuity, external_nitrogen_input, nitrogen_export, "
            "observed_nitrogen_delta, nitrogen_closure_error, disease_dissipation) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
            "?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_system_timing.prepare(
        db, "INSERT INTO system_timings(tick, phase, system_name, duration_ms) "
            "VALUES (?, ?, ?, ?);");
    insert_system_job_metric.prepare(
        db, "INSERT INTO system_job_metrics(tick, phase, system_name, "
            "worker_count, parallel_for_calls, "
            "parallel_for_chunks, parallel_for_items, main_thread_wait_ms, "
            "worker_busy_ms, queue_depth_max) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_runtime_metrics.prepare(
        db, "INSERT OR REPLACE INTO runtime_metrics(tick, worker_count, "
            "parallel_for_calls, "
            "parallel_for_chunks, parallel_for_items, main_thread_wait_ms, "
            "worker_busy_ms, worker_idle_ms, "
        "queue_depth_max, systems_due, systems_skipped, telemetry_queue_depth_max, "
        "telemetry_enqueued, telemetry_completed, telemetry_dropped, telemetry_enqueue_wait_ms, "
        "telemetry_writer_busy_ms, telemetry_sampled_out) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_event.prepare(
        db, "INSERT INTO events(tick, sim_time, type, entity_id, "
            "related_entity_id, genome_id, species_id, "
            "severity, payload_json) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_snapshot.prepare(
        db, "INSERT INTO entity_snapshots(tick, entity_id, kind, genome_id, "
            "species_id, x, y, z, vx, vy, vz, "
            "energy, age, stage, alive, reason, payload_json) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_brain_trace.prepare(
        db,
        "INSERT INTO brain_traces(tick, entity_id, genome_id, species_id, "
        "impulse_x, impulse_z, eat, eat_source, attack, move_source, "
        "fresh_decision, payload_json) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_brain_prediction.prepare(
        db, "INSERT INTO brain_prediction_samples(tick, entity_id, genome_id, "
            "species_id, patch_id, "
            "energy_frac, hunger, hidden_state_norm, hidden_state_hash0, "
            "hidden_state_hash1, "
            "pred_food_gain_32, actual_food_gain_32, "
            "pred_hazard_32, actual_hazard_32, pred_energy_32, "
            "actual_energy_32, pred_patch_value_256, "
            "actual_patch_value_256, pred_local_plant_density_256, "
            "actual_local_plant_density_256, "
            "pred_alive_256, actual_alive_256, abs_error_sum, "
            "squared_error_sum, empowerment_estimate, "
            "information_gain_proxy, homeostatic_deviation) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
            "?, ?, ?, ?, ?, ?, ?, ?);");
    insert_brain_option.prepare(
        db, "INSERT INTO brain_option_events(tick, entity_id, genome_id, "
            "species_id, old_option, new_option, "
            "option_age_s, option_strength, option_margin, patch_id, "
            "energy_frac, hunger, local_grazing, "
            "local_danger, local_food_density, reason_code) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_patch_memory.prepare(
        db,
        "INSERT INTO patch_memory_events(tick, entity_id, genome_id, "
        "species_id, event_type, slot_index, "
        "patch_id, old_expected_food, new_expected_food, old_expected_risk, "
        "new_expected_risk, visit_count, "
        "time_since_last_visit, food_gain_since_entry, hazard_since_entry, "
        "grazing_at_entry, grazing_at_exit, "
        "plant_density_at_entry, plant_density_at_exit) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_funnel.prepare(
        db,
        "INSERT OR REPLACE INTO reproduction_funnel(tick, juveniles, adults, "
        "energy_ok, timer_ok, ready, "
        "attempted, succeeded, blocked_density, blocked_mate, blocked_energy, blocked_feeding) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_memory_grid.prepare(
        db, "INSERT INTO memory_grid_summaries(tick, sim_time, trace, mean, "
            "max, p95, deposited, "
            "active_cells, total_cells, active_cell_fraction, p95_over_mean, "
            "hotspot_x, hotspot_z, "
            "update_ms, perception_samples, plant_samples) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_plant_patch.prepare(
        db, "INSERT INTO plant_patch_summaries(tick, sim_time, patch_id, "
            "live_plants, dormant_plants, "
            "total_energy, mean_energy, max_energy) VALUES (?, ?, ?, ?, ?, ?, "
            "?, ?);");
    insert_patch_snapshot.prepare(
        db, "INSERT INTO patch_snapshots(run_id, tick, window_id, sim_time, patch_id, ix, iz, "
            "biome_id, water_zone, stage, nutrient_fast, nutrient_slow, moisture, grazing_short, "
            "grazing_long, traffic, danger, corpse_nutrients, disturbance, "
            "total_biomass, biomass_g0, biomass_g1, biomass_g2, biomass_g3, biomass_g4, biomass_g5, biomass_g6, biomass_g7, "
            "seed_bank_g0, seed_bank_g1, seed_bank_g2, seed_bank_g3, seed_bank_g4, seed_bank_g5, seed_bank_g6, seed_bank_g7, "
            "biomass_json, seed_bank_json, plant_count, creature_density, recent_visits, recent_food_gain, "
            "recent_births, recent_deaths, patch_carrying_capacity, patch_version) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_patch_event.prepare(
        db, "INSERT INTO patch_events(tick, sim_time, patch_id, event_type, "
            "source_entity_id, source_stable_id, target_entity_id, target_stable_id, lineage_id, founder_lineage, generation, plant_species_id, "
            "resource_guild, amount, energy_delta, damage_delta, pre_stage, post_stage, pre_total_biomass, "
            "post_total_biomass, pre_grazing, post_grazing, pre_corpse, post_corpse) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_anomaly.prepare(db,
                           "INSERT INTO anomalies(tick, severity, code, "
                           "message, payload_json) VALUES (?, ?, ?, ?, ?);");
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

  [[nodiscard]] std::string consume_writer_error() {
    if (writer_errors.exchange(0) == 0) {
      return {};
    }
    std::lock_guard lock(writer_error_mutex);
    return last_writer_error;
  }
};

std::string_view to_string(TelemetryProfile profile) noexcept {
  switch (profile) {
  case TelemetryProfile::Off:
    return "off";
  case TelemetryProfile::Summary:
    return "summary";
  case TelemetryProfile::Lean:
    return "lean";
  case TelemetryProfile::Sampled:
    return "sampled";
  case TelemetryProfile::Standard:
    return "standard";
  case TelemetryProfile::Forensic:
    return "forensic";
  case TelemetryProfile::Custom:
    return "custom";
  }
  return "unknown";
}

std::string_view to_string(TelemetryCaptureMode mode) noexcept {
  switch (mode) {
  case TelemetryCaptureMode::Off:
    return "off";
  case TelemetryCaptureMode::Important:
    return "important";
  case TelemetryCaptureMode::Sampled:
    return "sampled";
  case TelemetryCaptureMode::Always:
    return "always";
  }
  return "unknown";
}

std::string_view to_string(TelemetryEventType type) noexcept {
  switch (type) {
  case TelemetryEventType::SPECIES_CREATED:
    return "species_created";
  case TelemetryEventType::SPECIES_EXTINCT:
    return "species_extinct";
  case TelemetryEventType::ENTITY_SPAWN:
    return "entity_spawn";
  case TelemetryEventType::ENTITY_DEATH:
    return "entity_death";
  case TelemetryEventType::FEEDING_EVENT:
    return "feeding_event";
  case TelemetryEventType::BRAIN_OUTPUT:
    return "brain_output";
  case TelemetryEventType::BRAIN_OPTION_EVENT:
    return "brain_option_event";
  case TelemetryEventType::PATCH_MEMORY_EVENT:
    return "patch_memory_event";
  case TelemetryEventType::ACTUATION_APPLIED:
    return "actuation_applied";
  case TelemetryEventType::MOVEMENT_METRIC:
    return "movement_metric";
  case TelemetryEventType::GENOME_TRAITS:
    return "genome_traits";
  case TelemetryEventType::LINEAGE_LINK:
    return "lineage_link";
  case TelemetryEventType::TICK_SNAPSHOT:
    return "tick_snapshot";
  case TelemetryEventType::POPULATION_RESCUE:
    return "population_rescue";
  case TelemetryEventType::OVERPOPULATION_CULL:
    return "overpopulation_cull";
  case TelemetryEventType::REPRODUCTION_FUNNEL:
    return "reproduction_funnel";
  case TelemetryEventType::OFFSPRING_MATURED:
    return "offspring_matured";
  case TelemetryEventType::OFFSPRING_COLD_START:
    return "offspring_cold_start";
  case TelemetryEventType::OFFSPRING_FIRST_FEED:
    return "offspring_first_feed";
  case TelemetryEventType::DRINK_EVENT:
    return "drink_event";
  case TelemetryEventType::PATCH_EVENT:
    return "patch_event";
  case TelemetryEventType::ANOMALY:
    return "anomaly";
  case TelemetryEventType::FORAGING_VISIT:
    return "foraging_visit";
  }
  return "unknown";
}

std::string_view to_string(DeathCause cause) noexcept {
  switch (cause) {
  case DeathCause::STARVATION:
    return "starvation";
  case DeathCause::OLD_AGE:
    return "old_age";
  case DeathCause::PREDATION:
    return "predation";
  case DeathCause::DEHYDRATION:
    return "dehydration";
  case DeathCause::PLANT_TOXIN:
    return "plant_toxin";
  case DeathCause::PLANT_THORNS:
    return "plant_thorns";
  case DeathCause::UNKNOWN:
    return "unknown";
  case DeathCause::DISEASE:
    return "disease";
  }
  return "unknown";
}

TelemetryConfig resolve_telemetry_config(TelemetryConfig config) {
  if (!config.enabled || config.profile == TelemetryProfile::Off) {
    if (std::getenv("SIM_TELEMETRY_TIMING_ONLY") != nullptr) {
      config.enabled = true;
      config.tick_metrics_mode = TelemetryCaptureMode::Always;
      config.system_timing_mode = TelemetryCaptureMode::Always;
      config.event_mode = TelemetryCaptureMode::Off;
      config.entity_snapshot_interval_ticks = 0;
      return config;
    }
    config.enabled = false;
    config.tick_metrics_mode = TelemetryCaptureMode::Off;
    config.system_timing_mode = TelemetryCaptureMode::Off;
    config.event_mode = TelemetryCaptureMode::Off;
    config.entity_snapshot_interval_ticks = 0;
    config.plant_snapshot_sample_rate = 0.0;
    config.debug_event_sample_rate = 0.0;
    config.feeding_event_sample_rate = 0.0;
    config.brain_trace_sample_rate = 0.0;
    config.movement_trace_sample_rate = 0.0;
    return config;
  }

  if (config.profile == TelemetryProfile::Lean ||
      config.profile == TelemetryProfile::Summary) {
    config.tick_metrics_mode = TelemetryCaptureMode::Always;
    config.system_timing_mode = config.profile == TelemetryProfile::Lean
                                    ? TelemetryCaptureMode::Off
                                    : TelemetryCaptureMode::Always;
    config.event_mode = TelemetryCaptureMode::Important;
    config.entity_snapshot_interval_ticks = 0;
    config.plant_snapshot_sample_rate = 0.0;
    config.debug_event_sample_rate = 0.0;
    config.feeding_event_sample_rate = 0.0;
    config.brain_trace_sample_rate = 0.0;
    config.movement_trace_sample_rate = 0.0;
    if (config.profile == TelemetryProfile::Lean) {
      config.runtime_metrics_enabled = false;
    }
    config.flush_interval_ticks = std::max<std::uint64_t>(config.flush_interval_ticks, 4096);
    config.max_buffered_events = std::max<std::uint64_t>(config.max_buffered_events, 200000);
  } else if (config.profile == TelemetryProfile::Standard ||
             config.profile == TelemetryProfile::Sampled) {
    config.tick_metrics_mode = TelemetryCaptureMode::Always;
    config.system_timing_mode = TelemetryCaptureMode::Always;
    config.event_mode = TelemetryCaptureMode::Sampled;
    if (config.entity_snapshot_interval_ticks == 0) {
      config.entity_snapshot_interval_ticks = 100;
    }
    config.plant_snapshot_sample_rate =
        std::clamp(config.plant_snapshot_sample_rate, 0.0, 1.0);
    config.debug_event_sample_rate =
        std::clamp(config.debug_event_sample_rate, 0.0, 1.0);
    config.feeding_event_sample_rate =
        std::clamp(config.feeding_event_sample_rate, 0.0, 1.0);
    config.brain_trace_sample_rate =
        std::max(0.0, config.brain_trace_sample_rate);
    config.movement_trace_sample_rate =
        std::max(0.0, config.movement_trace_sample_rate);
  } else if (config.profile == TelemetryProfile::Forensic) {
    config.tick_metrics_mode = TelemetryCaptureMode::Always;
    config.system_timing_mode = TelemetryCaptureMode::Always;
    config.event_mode = TelemetryCaptureMode::Always;
    config.entity_snapshot_interval_ticks = 10;
    config.plant_snapshot_sample_rate = 1.0;
    config.debug_event_sample_rate = 1.0;
    config.feeding_event_sample_rate = 1.0;
    config.brain_trace_sample_rate = 1.0;
    config.movement_trace_sample_rate = 1.0;
  }

  config.plant_snapshot_sample_rate =
      std::clamp(config.plant_snapshot_sample_rate, 0.0, 1.0);
  config.debug_event_sample_rate =
      std::clamp(config.debug_event_sample_rate, 0.0, 1.0);
  config.feeding_event_sample_rate =
      std::clamp(config.feeding_event_sample_rate, 0.0, 1.0);
  config.rare_event_competition_threshold =
      std::max(0.0, config.rare_event_competition_threshold);
  config.rare_event_damage_threshold =
      std::max(0.0, config.rare_event_damage_threshold);
  config.brain_trace_sample_rate =
      std::clamp(config.brain_trace_sample_rate, 0.0, 1.0);
  config.movement_trace_sample_rate =
      std::clamp(config.movement_trace_sample_rate, 0.0, 1.0);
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
    impl_->write_batch_limit = config_.max_buffered_events;
    impl_->open(database_path_);

    std::lock_guard db_lock(impl_->db_mutex);
    auto *stmt = impl_->insert_run.get();
    BindText(stmt, 1, config_.run_id);
    sqlite3_bind_int(stmt, 2, static_cast<int>(TELEMETRY_SCHEMA_VERSION));
    BindText(stmt, 3, to_string(config_.profile));
    BindText(stmt, 4, config_.output_dir.string());
    const std::string scenario_json = ScenarioJson(config_);
    BindText(stmt, 5, scenario_json);
    impl_->insert_run.step("insert run");
    ++impl_->buffered_writes;
    if (!config_.resolved_scenario_json.empty()) {
      const auto resolved_path = database_path_.parent_path() / "resolved_scenario.json";
      std::ofstream out(resolved_path);
      out << config_.resolved_scenario_json << '\n';
    }

    spdlog::info("[TelemetrySystem] SQLite telemetry enabled: {}",
                 database_path_.string());
  } catch (const std::exception &e) {
    delete impl_;
    impl_ = nullptr;
    config_.enabled = false;
    HandleError("open telemetry database", e.what());
  }
}

TelemetrySystem::TelemetrySystem(const std::filesystem::path &output_dir,
                                 std::string_view run_id)
    : TelemetrySystem(TelemetryConfig{.output_dir = output_dir,
                                      .run_id = std::string(run_id)}) {}

TelemetrySystem::~TelemetrySystem() {
  try {
    flush();
  } catch (const std::exception &e) {
    spdlog::warn("[TelemetrySystem] flush during destruction failed: {}",
                 e.what());
  }
  delete impl_;
  impl_ = nullptr;
}

// Patch visits for foraging analysis (marginal value theorem): a visit opens when a
// creature is first sampled inside an eco patch and closes when it is sampled in another
// one. Intake is cumulative ingested energy (plants + prey) from the fitness ledger, so the
// exit window gives the gain rate at the moment of leaving. Visits cut short by death or by
// the end of the run are not emitted.
void TelemetrySystem::RecordForagingVisits(SimulationContext &context) {
  if (config_.event_mode == TelemetryCaptureMode::Off ||
      context.tick_count() % kForagingSampleTicks != 0) {
    return;
  }
  const auto *grid = context.world().eco_patch_grid();
  if (grid == nullptr || !grid->enabled()) {
    return;
  }
  constexpr auto kAllPlantGuilds = std::numeric_limits<std::uint8_t>::max();
  const std::uint64_t tick = context.tick_count();
  const double dt = context.fixed_dt();
  const auto *species_index = context.world().species_index_system();
  auto &registry = context.registry();
  auto view = registry.view<TransformComponent, EcologicalFitnessLedgerComponent, DietComponent>();
  for (auto entity : view) {
    const auto id = static_cast<std::uint32_t>(entt::to_integral(entity));
    const auto &ledger = view.get<EcologicalFitnessLedgerComponent>(entity);
    double intake = ledger.prey_energy_gained;
    for (const double gross : ledger.gross_resource_energy) {
      intake += gross;
    }
    const EcoPatchId patch = grid->patch_at(view.get<TransformComponent>(entity).position);
    auto [it, opened] = foraging_visits_.try_emplace(id);
    ForagingVisit &visit = it->second;
    // An entity id reused after a death must not continue the dead creature's visit.
    const bool stale = !opened && visit.seen_tick + kForagingSampleTicks != tick;
    if (!opened && !stale && patch != visit.patch_id && visit.samples > 0) {
      const std::size_t window = std::min<std::size_t>(visit.samples, kForagingExitWindow);
      const double window_start =
          visit.intake_ring[(visit.samples - window) % kForagingExitWindow];
      const double window_s = static_cast<double>(window * kForagingSampleTicks) * dt;
      const double residence_s = static_cast<double>(tick - visit.entry_tick) * dt;
      const auto *genome = registry.try_get<GenomeHandleComponent>(entity);
      const genetics::GenomeId genome_id = genome != nullptr ? genome->id : 0;
      const auto *metabolism = registry.try_get<MetabolismComponent>(entity);
      const double energy_frac =
          metabolism != nullptr ? metabolism->energy / std::max(1e-6, metabolism->max_energy) : 0.0;
      Json payload{{"patch_id", visit.patch_id == kInvalidEcoPatchId ? -1 : static_cast<std::int64_t>(visit.patch_id)},
                   {"next_patch_id", patch == kInvalidEcoPatchId ? -1 : static_cast<std::int64_t>(patch)},
                   {"residence_s", residence_s},
                   {"intake", intake - visit.entry_intake},
                   {"exit_rate", window_s > 0.0 ? (intake - window_start) / window_s : 0.0},
                   {"entry_biomass", visit.entry_biomass},
                   {"exit_biomass", visit.patch_id == kInvalidEcoPatchId
                                        ? 0.0
                                        : grid->sample(visit.patch_id, kAllPlantGuilds).total_biomass},
                   {"energy_frac", energy_frac},
                   {"herbivore", view.get<DietComponent>(entity).type == DietType::Herbivore}};
      record_event(TelemetryEventType::FORAGING_VISIT, tick, context.simulation_time(), id, 0,
                   genome_id,
                   species_index != nullptr ? species_index->get_species(genome_id) : 0,
                   "info", payload.dump());
    }
    if (opened || stale || patch != visit.patch_id) {
      visit = ForagingVisit{};
      visit.patch_id = patch;
      visit.entry_tick = tick;
      visit.entry_intake = intake;
      visit.entry_biomass =
          patch == kInvalidEcoPatchId ? 0.0 : grid->sample(patch, kAllPlantGuilds).total_biomass;
    }
    visit.intake_ring[visit.samples % kForagingExitWindow] = intake;
    ++visit.samples;
    visit.seen_tick = tick;
  }
  if (tick % (kForagingSampleTicks * 200) == 0) {
    std::erase_if(foraging_visits_, [&](const auto &entry) {
      return entry.second.seen_tick != tick;
    });
  }
}

void TelemetrySystem::tick(SimulationContext &context) {
  if (!config_.enabled || impl_ == nullptr) {
    return;
  }

  using Clock = std::chrono::steady_clock;
  using Ms = std::chrono::duration<double, std::milli>;
  const auto telemetry_t0 = Clock::now();

  tick_counter_ = context.tick_count();
  DetectAnomalies(context);
  RecordTick(context);
  RecordDiseaseSummary(context);
  RecordEnergyAccounting(context);
  RecordSystemTimings(context);
  RecordRuntimeMetrics(context);
  RecordReproductionFunnel(context);
  RecordForagingVisits(context);
  if (auto *grid = context.world().eco_patch_grid();
      grid != nullptr && grid->enabled()) {
    const auto& patch_config = grid->config();
    const std::uint64_t interval = std::max<std::uint64_t>(1, patch_config.telemetry_interval_ticks);
    if (context.tick_count() % interval == 0) {
      for (const PatchImpact& impact : grid->last_resolved_impacts()) {
        emit_patch_event(context.simulation_time(), impact);
      }
      std::vector<std::uint32_t> plant_counts(grid->patch_count(), 0);
      std::vector<std::uint32_t> creature_counts(grid->patch_count(), 0);
      auto plant_view = context.registry().view<TransformComponent, PlantComponent>();
      for (auto entity : plant_view) {
        const auto& transform = plant_view.get<TransformComponent>(entity);
        const auto& plant = plant_view.get<PlantComponent>(entity);
        if (!plant.alive) {
          continue;
        }
        const EcoPatchId patch_id = grid->patch_at(transform.position);
        if (patch_id != kInvalidEcoPatchId && patch_id < plant_counts.size()) {
          ++plant_counts[patch_id];
        }
      }
      auto creature_view = context.registry().view<TransformComponent, MetabolismComponent>();
      for (auto entity : creature_view) {
        const auto& transform = creature_view.get<TransformComponent>(entity);
        const EcoPatchId patch_id = grid->patch_at(transform.position);
        if (patch_id != kInvalidEcoPatchId && patch_id < creature_counts.size()) {
          ++creature_counts[patch_id];
        }
      }

      auto rows = grid->collect_telemetry(context.tick_count(),
                                          context.simulation_time(),
                                          std::max<std::uint32_t>(1, patch_config.telemetry_top_patch_count));
      const auto* biome_map = context.world().biome_map();
      const auto* water_map = context.world().water_map();
      const double patch_area = std::max(1e-6, grid->cell_size() * grid->cell_size());
      for (PatchTelemetrySnapshot& row : rows) {
        row.window_id = context.tick_count() / interval;
        if (row.patch_id != kInvalidEcoPatchId && row.patch_id < plant_counts.size()) {
          row.plant_count = plant_counts[row.patch_id];
          row.creature_density = static_cast<double>(creature_counts[row.patch_id]) / patch_area;
        }
        row.recent_visits = row.traffic;
        row.carrying_capacity = patch_config.carrying_capacity_per_patch;
        const Vec3 center = grid->patch_center(row.patch_id);
        if (biome_map != nullptr) {
          row.biome_id = static_cast<std::uint8_t>(biome_map->sample(center.x, center.z));
        }
        if (water_map != nullptr) {
          row.water_zone = static_cast<std::uint8_t>(classify_water_zone(*water_map, center.x, center.z));
        }
        record_patch_snapshot(row);
      }
      grid->clear_interval_counters();
    }
  }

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

  // Periodic persistence belongs to the writer; only explicit flush/shutdown drains.
  if ((context.tick_count() + 1) % config_.flush_interval_ticks == 0) {
    if (!impl_->enqueue([](Impl& impl) { impl.commit_and_restart(); },
                        config_.max_buffered_events)) {
      ++events_dropped_total_;
    }
  }

  if (config_.system_timing_mode != TelemetryCaptureMode::Off) {
    const double wall_ms = Ms(Clock::now() - telemetry_t0).count();
    if (!impl_->enqueue([tick = context.tick_count(), name = name_, wall_ms](Impl& impl) {
      auto *stmt = impl.insert_system_timing.get();
      sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
      sqlite3_bind_int(stmt, 2, static_cast<int>(FramePhase::Accounting));
      BindText(stmt, 3, name);
      BindReal(stmt, 4, wall_ms);
      impl.insert_system_timing.step("insert telemetry self timing");
      ++impl.buffered_writes;
    }, config_.max_buffered_events)) {
      ++events_dropped_total_;
    }
  }

  tick_counter_ = context.tick_count() + 1;
}

void TelemetrySystem::record_completed_frame(std::uint64_t tick, double duration_ms) {
  if (!config_.enabled || impl_ == nullptr ||
      config_.system_timing_mode == TelemetryCaptureMode::Off) {
    return;
  }
  if (!impl_->enqueue([tick, duration_ms](Impl& impl) {
    auto *stmt = impl.insert_frame_timing.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    BindReal(stmt, 2, duration_ms);
    impl.insert_frame_timing.step("insert completed frame timing");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::record_event(TelemetryEventType type, std::uint64_t tick,
                                   double sim_time, std::uint32_t entity_id,
                                   std::uint32_t related_entity_id,
                                   genetics::GenomeId genome_id,
                                   SpeciesId species_id,
                                   std::string_view severity,
                                   std::string payload_json,
                                   bool sample_already_checked) {
  if (!config_.enabled || impl_ == nullptr ||
      config_.event_mode == TelemetryCaptureMode::Off) {
    ++events_dropped_total_;
    return;
  }
  if (config_.event_mode == TelemetryCaptureMode::Important &&
      IsDebugSeverity(severity)) {
    ++events_dropped_total_;
    return;
  }
  if (!sample_already_checked &&
      config_.event_mode == TelemetryCaptureMode::Sampled &&
      type != TelemetryEventType::FEEDING_EVENT && IsDebugSeverity(severity) &&
      !ShouldCaptureSample(config_.debug_event_sample_rate, entity_id)) {
    // Sampling is an intentional loss and is reported through the same explicit
    // counter as bounded-queue drops so runs cannot silently undercount events.
    ++events_dropped_total_;
    ++events_sampled_out_total_;
    return;
  }

  const std::string severity_copy(severity);
  const std::string type_copy(to_string(type));
  if (!impl_->enqueue([tick,
                  sim_time,
                  type_copy,
                  entity_id,
                  related_entity_id,
                  genome_id,
                  species_id,
                  severity_copy,
                  payload_json = std::move(payload_json)](Impl& impl) {
    impl.write_event(tick, sim_time, type_copy, entity_id, related_entity_id,
                     genome_id, species_id, severity_copy, payload_json);
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
  ++events_written_total_;
}

void TelemetrySystem::emit_spawn(double sim_time, const SpawnEventData &d) {
  Json payload{{"parent_a", d.parent_a},
               {"parent_b", d.parent_b},
               {"asexual", d.asexual},
               {"x", d.x},
               {"z", d.z},
               {"birth_patch_id", d.birth_patch_id},
               {"parent_a_patch_id", d.parent_a_patch_id},
               {"parent_b_patch_id", d.parent_b_patch_id},
               {"birth_patch_stage", d.birth_patch_stage},
               {"birth_patch_food_density", d.birth_patch_food_density},
               {"birth_patch_grazing", d.birth_patch_grazing},
               {"birth_patch_danger", d.birth_patch_danger},
               {"offspring_investment_energy", d.offspring_investment_energy},
               {"lineage_id", d.lineage_id},
               {"founder_lineage", d.founder_lineage},
               {"generation", d.generation}};
  record_event(TelemetryEventType::ENTITY_SPAWN, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "info",
               payload.dump());
}

void TelemetrySystem::emit_death(double sim_time, const DeathEventData &d) {
  Json payload{{"cause", to_string(d.cause)},
               {"lineage_id", d.lineage_id},
               {"founder_lineage", d.founder_lineage},
               {"generation", d.generation},
               {"diet", d.diet},
               {"life_stage", d.life_stage},
               {"reproduction_allowed", d.reproduction_allowed},
               {"age", d.age},
               {"energy", d.energy},
               {"max_energy", d.max_energy},
               {"offspring_count", d.offspring_count},
               {"successful_feeds", d.successful_feeds},
               {"brain_attributed_successful_feeds", d.brain_attributed_successful_feeds},
               {"net_resource_energy", d.net_resource_energy},
               {"movement_cost", d.movement_cost},
               {"x", d.x},
               {"z", d.z}};
  record_event(TelemetryEventType::ENTITY_DEATH, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "info",
               payload.dump());
}

bool TelemetrySystem::should_emit_feeding(std::uint32_t actor_id,
                                          double competition_pressure,
                                          double damage) noexcept {
  if (config_.event_mode == TelemetryCaptureMode::Important ||
      config_.event_mode == TelemetryCaptureMode::Off) {
    return false;
  }
  if (config_.event_mode != TelemetryCaptureMode::Sampled) return true;
  const bool rare = competition_pressure >= config_.rare_event_competition_threshold ||
                    damage >= config_.rare_event_damage_threshold;
  if (!rare && !ShouldCaptureSample(config_.feeding_event_sample_rate, actor_id)) {
    ++events_sampled_out_total_;
    return false;
  }
  return true;
}

void TelemetrySystem::emit_feeding(double sim_time, const FeedingEventData &d) {
  emit_feeding(sim_time, d, false);
}

void TelemetrySystem::emit_feeding(double sim_time, const FeedingEventData &d,
                                   bool sample_already_checked) {
  if (config_.event_mode == TelemetryCaptureMode::Important) return;
  if (!sample_already_checked && config_.event_mode == TelemetryCaptureMode::Sampled) {
    if (!should_emit_feeding(d.actor_id, d.local_competition_pressure,
                             d.toxin_damage + d.thorn_damage)) return;
  }

  if (!config_.enabled || impl_ == nullptr ||
      config_.event_mode == TelemetryCaptureMode::Off) {
    ++events_dropped_total_;
    return;
  }
  // Capture values only: the caller may reuse the record or destroy its entity
  // as soon as this call returns. JSON allocation stays on the writer thread.
  if (!impl_->enqueue([tick = tick_counter_, sim_time, d](Impl& impl) {
    Json payload{{"is_carnivore", d.is_carnivore},
                 {"plant_species_id", d.plant_species_id},
                 {"plant_patch_id", d.plant_patch_id},
                 {"eco_patch_id", d.eco_patch_id},
                 {"patch_stage", d.patch_stage},
                 {"resource_guild", d.resource_guild},
                 {"pre_patch_total_biomass", d.pre_patch_total_biomass},
                 {"post_patch_total_biomass", d.post_patch_total_biomass},
                 {"pre_patch_grazing_short", d.pre_patch_grazing_short},
                 {"pre_patch_grazing_long", d.pre_patch_grazing_long},
                 {"pre_patch_corpse", d.pre_patch_corpse},
                 {"pre_patch_danger", d.pre_patch_danger},
                 {"patch_total_biomass", d.patch_total_biomass},
                 {"patch_grazing_short", d.patch_grazing_short},
                 {"patch_grazing_long", d.patch_grazing_long},
                 {"patch_corpse_nutrients", d.patch_corpse_nutrients},
                 {"patch_danger", d.patch_danger},
                 {"patch_moisture", d.patch_moisture},
                 {"patch_recovery_score", d.patch_recovery_score},
                 {"distance_from_birth_patch", d.distance_from_birth_patch},
                 {"distance_from_last_feed_patch", d.distance_from_last_feed_patch},
                 {"energy_transferred", d.energy_transferred},
                 {"feeding_access", d.feeding_access},
                 {"local_competition_pressure", d.local_competition_pressure},
                 {"toxin_damage", d.toxin_damage},
                 {"thorn_damage", d.thorn_damage},
                 {"eat_source", d.eat_source},
                 {"actor_energy_before", d.actor_energy_before},
                 {"target_energy_before", d.target_energy_before},
                 {"x", d.x},
                 {"z", d.z}};
    impl.write_event(tick, sim_time, to_string(TelemetryEventType::FEEDING_EVENT),
                     d.actor_id, d.target_id, d.actor_genome, d.actor_species,
                     "debug", payload.dump());
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
  ++events_written_total_;
}

void TelemetrySystem::emit_drink(double sim_time, const DrinkEventData &d) {
  if (config_.event_mode == TelemetryCaptureMode::Off) {
    return;
  }
  if (config_.event_mode == TelemetryCaptureMode::Sampled &&
      !ShouldCaptureSample(config_.feeding_event_sample_rate, d.entity_id)) {
    return;
  }

  Json payload{{"amount", d.amount},
               {"hydration", d.hydration},
               {"max_hydration", d.max_hydration},
               {"water_zone", static_cast<int>(d.zone)},
               {"depth", d.depth},
               {"shore_distance", d.shore_distance},
               {"x", d.x},
               {"z", d.z}};
  record_event(TelemetryEventType::DRINK_EVENT, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "info",
               payload.dump());
}

void TelemetrySystem::emit_species_created(double sim_time,
                                           const SpeciesCreatedData &d) {
  Json payload{{"founding_genome", d.founding_genome},
               {"threshold", d.threshold}};
  record_event(TelemetryEventType::SPECIES_CREATED, tick_counter_, sim_time, 0,
               0, d.founding_genome, d.species_id, "info", payload.dump());
}

void TelemetrySystem::emit_species_extinct(double sim_time,
                                           const SpeciesExtinctData &d) {
  Json payload{{"last_population", d.last_population},
               {"lifetime_ticks", d.lifetime_ticks}};
  record_event(TelemetryEventType::SPECIES_EXTINCT, tick_counter_, sim_time, 0,
               0, 0, d.species_id, "warn", payload.dump());
}

void TelemetrySystem::emit_brain_output(double sim_time,
                                        const BrainOutputData &d) {
  if (!ShouldCaptureSample(config_.brain_trace_sample_rate, d.entity_id) &&
      config_.profile != TelemetryProfile::Forensic) {
    return;
  }

  Json payload{{"brain_kind", d.brain_kind},
               {"module_count", d.module_count},
               {"jump", d.jump},
               {"hunger", d.hunger},
               {"energy_frac", d.energy_frac},
               {"speed", d.speed},
               {"raw_impulse_x", d.raw_impulse_x},
               {"raw_impulse_z", d.raw_impulse_z},
               {"raw_turn", d.raw_turn},
               {"raw_throttle", d.raw_throttle},
               {"raw_brake", d.raw_brake},
               {"raw_strafe", d.raw_strafe},
               {"raw_eat", d.raw_eat},
               {"eat_source", d.eat_source},
               {"move_source", d.move_source},
               {"raw_attack", d.raw_attack},
               {"final_impulse_x", d.impulse_x},
               {"final_impulse_z", d.impulse_z},
               {"final_turn", d.final_turn},
               {"final_throttle", d.final_throttle},
               {"final_brake", d.final_brake},
               {"final_strafe", d.final_strafe},
               {"desired_speed", d.desired_speed},
               {"final_eat", d.eat},
               {"final_attack", d.attack},
               {"forage_option", d.forage_option},
               {"leave_patch_option", d.leave_patch_option},
               {"travel_to_memory_option", d.travel_to_memory_option},
               {"avoid_danger_option", d.avoid_danger_option},
               {"explore_option", d.explore_option},
               {"current_option", d.current_option},
               {"option_age_s", d.option_age_s},
               {"option_strength", d.option_strength},
               {"current_patch_id", d.current_patch_id},
               {"best_patch_id", d.best_patch_id},
               {"best_patch_score", d.best_patch_score},
               {"food_payoff_bearing_rel", d.food_payoff_bearing_rel},
               {"food_payoff_strength", d.food_payoff_strength},
               {"nearest_positive_food_dist_norm", d.nearest_positive_food_dist_norm},
               {"positive_food_confidence", d.positive_food_confidence},
               {"reachable_food_bearing_rel", d.reachable_food_bearing_rel},
               {"reachable_food_strength", d.reachable_food_strength},
               {"reachable_food_dist_norm", d.reachable_food_dist_norm},
               {"reachable_food_confidence", d.reachable_food_confidence},
               {"food_payoff_bearing_error", d.food_payoff_bearing_error},
               {"food_payoff_aligned", d.food_payoff_aligned},
               {"food_payoff_anti_aligned", d.food_payoff_anti_aligned},
               {"distant_food_bearing_rel", d.distant_food_bearing_rel},
               {"distant_food_dist_norm", d.distant_food_dist_norm},
               {"distant_food_bearing_error", d.distant_food_bearing_error},
               {"distant_food_aligned", d.distant_food_aligned},
               {"distant_food_anti_aligned", d.distant_food_anti_aligned},
               {"patch_food_gradient_bearing_rel", d.patch_food_gradient_bearing_rel},
               {"patch_food_gradient_strength", d.patch_food_gradient_strength},
               {"patch_food_gradient_improvement", d.patch_food_gradient_improvement},
               {"patch_food_gradient_dist_norm", d.patch_food_gradient_dist_norm},
               {"patch_food_gradient_bearing_error", d.patch_food_gradient_bearing_error},
               {"patch_food_gradient_aligned", d.patch_food_gradient_aligned},
               {"patch_food_gradient_anti_aligned", d.patch_food_gradient_anti_aligned},
               {"water_bearing_rel", d.water_bearing_rel},
               {"water_dist_norm", d.water_dist_norm},
               {"water_confidence", d.water_confidence}};
  // Already sampled by brain_trace_sample_rate; do not sample it again as debug.
  record_event(TelemetryEventType::BRAIN_OUTPUT, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "debug",
               payload.dump(), true);

  if (impl_ == nullptr) {
    return;
  }
  // Specialized tables are reserved for forensic capture; normal profiles use the
  // bounded asynchronous event queue above so the simulation thread never waits on SQLite.
  if (config_.profile != TelemetryProfile::Forensic &&
      config_.event_mode != TelemetryCaptureMode::Always) {
    return;
  }

  if (!impl_->enqueue([tick = tick_counter_, d, payload = std::move(payload)](Impl& impl) {
    auto *stmt = impl.insert_brain_trace.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int64(stmt, 2, d.entity_id);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(d.genome_id));
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(d.species_id));
    BindReal(stmt, 5, d.impulse_x);
    BindReal(stmt, 6, d.impulse_z);
    sqlite3_bind_int(stmt, 7, BoolInt(d.eat));
    sqlite3_bind_int(stmt, 8, d.eat_source);
    sqlite3_bind_int(stmt, 9, BoolInt(d.attack));
    sqlite3_bind_int(stmt, 10, d.move_source);
    sqlite3_bind_int(stmt, 11, 1);
    BindText(stmt, 12, payload.dump());
    impl.insert_brain_trace.step("insert brain trace");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::emit_brain_prediction_sample(
    double sim_time, const BrainPredictionSampleData &d) {
  if (impl_ == nullptr || !config_.enabled || !config_.brain_prediction_samples ||
      config_.event_mode == TelemetryCaptureMode::Off ||
      config_.event_mode == TelemetryCaptureMode::Important) {
    return;
  }

  Json payload{
      {"patch_id", d.patch_id},
      {"energy_frac", d.energy_frac},
      {"hunger", d.hunger},
      {"hidden_state_norm", d.hidden_state_norm},
      {"hidden_state_hash0", d.hidden_state_hash0},
      {"hidden_state_hash1", d.hidden_state_hash1},
      {"pred_food_gain_32", d.pred_food_gain_32},
      {"actual_food_gain_32", d.actual_food_gain_32},
      {"pred_hazard_32", d.pred_hazard_32},
      {"actual_hazard_32", d.actual_hazard_32},
      {"pred_energy_32", d.pred_energy_32},
      {"actual_energy_32", d.actual_energy_32},
      {"pred_patch_value_256", d.pred_patch_value_256},
      {"actual_patch_value_256", d.actual_patch_value_256},
      {"pred_local_plant_density_256", d.pred_local_plant_density_256},
      {"actual_local_plant_density_256", d.actual_local_plant_density_256},
      {"pred_alive_256", d.pred_alive_256},
      {"actual_alive_256", d.actual_alive_256},
      {"abs_error_sum", d.abs_error_sum},
      {"squared_error_sum", d.squared_error_sum},
      {"empowerment_estimate", d.empowerment_estimate},
      {"information_gain_proxy", d.information_gain_proxy},
      {"homeostatic_deviation", d.homeostatic_deviation}};
  // Already sampled by brain_trace_sample_rate; do not sample it again as debug.
  record_event(TelemetryEventType::BRAIN_OUTPUT, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "debug",
               payload.dump(), true);

  // Specialized tables are reserved for forensic capture; normal profiles use the
  // bounded asynchronous event queue above so the simulation thread never waits on SQLite.
  if (config_.profile != TelemetryProfile::Forensic &&
      config_.event_mode != TelemetryCaptureMode::Always) {
    return;
  }

  if (!impl_->enqueue([tick = tick_counter_, d](Impl& impl) {
    auto *stmt = impl.insert_brain_prediction.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int64(stmt, 2, d.entity_id);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(d.genome_id));
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(d.species_id));
    sqlite3_bind_int64(stmt, 5, d.patch_id);
    BindReal(stmt, 6, d.energy_frac);
    BindReal(stmt, 7, d.hunger);
    BindReal(stmt, 8, d.hidden_state_norm);
    BindReal(stmt, 9, d.hidden_state_hash0);
    BindReal(stmt, 10, d.hidden_state_hash1);
    BindReal(stmt, 11, d.pred_food_gain_32);
    BindReal(stmt, 12, d.actual_food_gain_32);
    BindReal(stmt, 13, d.pred_hazard_32);
    BindReal(stmt, 14, d.actual_hazard_32);
    BindReal(stmt, 15, d.pred_energy_32);
    BindReal(stmt, 16, d.actual_energy_32);
    BindReal(stmt, 17, d.pred_patch_value_256);
    BindReal(stmt, 18, d.actual_patch_value_256);
    BindReal(stmt, 19, d.pred_local_plant_density_256);
    BindReal(stmt, 20, d.actual_local_plant_density_256);
    BindReal(stmt, 21, d.pred_alive_256);
    BindReal(stmt, 22, d.actual_alive_256);
    BindReal(stmt, 23, d.abs_error_sum);
    BindReal(stmt, 24, d.squared_error_sum);
    BindReal(stmt, 25, d.empowerment_estimate);
    BindReal(stmt, 26, d.information_gain_proxy);
    BindReal(stmt, 27, d.homeostatic_deviation);
    impl.insert_brain_prediction.step("insert brain prediction sample");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::emit_brain_option_event(double sim_time,
                                              const BrainOptionEventData &d) {
  if (impl_ == nullptr || !config_.enabled ||
      config_.event_mode == TelemetryCaptureMode::Off ||
      config_.event_mode == TelemetryCaptureMode::Important) {
    return;
  }

  Json payload{{"old_option", d.old_option},
               {"new_option", d.new_option},
               {"option_age_s", d.option_age_s},
               {"option_strength", d.option_strength},
               {"option_margin", d.option_margin},
               {"patch_id", d.patch_id},
               {"energy_frac", d.energy_frac},
               {"hunger", d.hunger},
               {"local_grazing", d.local_grazing},
               {"local_danger", d.local_danger},
               {"local_food_density", d.local_food_density},
               {"reason_code", d.reason_code}};
  record_event(TelemetryEventType::BRAIN_OPTION_EVENT, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "debug",
               payload.dump());

  // Specialized tables are reserved for forensic capture; normal profiles use the
  // bounded asynchronous event queue above so the simulation thread never waits on SQLite.
  if (config_.profile != TelemetryProfile::Forensic &&
      config_.event_mode != TelemetryCaptureMode::Always) {
    return;
  }

  if (!impl_->enqueue([tick = tick_counter_, d](Impl& impl) {
    auto *stmt = impl.insert_brain_option.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int64(stmt, 2, d.entity_id);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(d.genome_id));
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(d.species_id));
    sqlite3_bind_int(stmt, 5, d.old_option);
    sqlite3_bind_int(stmt, 6, d.new_option);
    BindReal(stmt, 7, d.option_age_s);
    BindReal(stmt, 8, d.option_strength);
    BindReal(stmt, 9, d.option_margin);
    sqlite3_bind_int64(stmt, 10, d.patch_id);
    BindReal(stmt, 11, d.energy_frac);
    BindReal(stmt, 12, d.hunger);
    BindReal(stmt, 13, d.local_grazing);
    BindReal(stmt, 14, d.local_danger);
    BindReal(stmt, 15, d.local_food_density);
    sqlite3_bind_int(stmt, 16, d.reason_code);
    impl.insert_brain_option.step("insert brain option event");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::emit_patch_memory_event(double sim_time,
                                              const PatchMemoryEventData &d) {
  if (impl_ == nullptr || !config_.enabled ||
      config_.event_mode == TelemetryCaptureMode::Off ||
      config_.event_mode == TelemetryCaptureMode::Important) {
    return;
  }
  if (config_.event_mode == TelemetryCaptureMode::Sampled &&
      !ShouldCaptureSample(config_.debug_event_sample_rate, d.entity_id)) {
    ++events_sampled_out_total_;
    return;
  }

  Json payload{{"event_type", d.event_type},
               {"slot_index", d.slot_index},
               {"patch_id", d.patch_id},
               {"old_expected_food", d.old_expected_food},
               {"new_expected_food", d.new_expected_food},
               {"old_expected_risk", d.old_expected_risk},
               {"new_expected_risk", d.new_expected_risk},
               {"visit_count", d.visit_count},
               {"time_since_last_visit", d.time_since_last_visit},
               {"food_gain_since_entry", d.food_gain_since_entry},
               {"hazard_since_entry", d.hazard_since_entry},
               {"grazing_at_entry", d.grazing_at_entry},
               {"grazing_at_exit", d.grazing_at_exit},
               {"plant_density_at_entry", d.plant_density_at_entry},
               {"plant_density_at_exit", d.plant_density_at_exit}};
  record_event(TelemetryEventType::PATCH_MEMORY_EVENT, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "debug",
               payload.dump(), true);

  // Specialized tables are reserved for forensic capture; normal profiles use the
  // bounded asynchronous event queue above so the simulation thread never waits on SQLite.
  if (config_.profile != TelemetryProfile::Forensic &&
      config_.event_mode != TelemetryCaptureMode::Always) {
    return;
  }

  if (!impl_->enqueue([tick = tick_counter_, d](Impl& impl) {
    auto *stmt = impl.insert_patch_memory.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int64(stmt, 2, d.entity_id);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(d.genome_id));
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(d.species_id));
    sqlite3_bind_int(stmt, 5, d.event_type);
    sqlite3_bind_int(stmt, 6, d.slot_index);
    sqlite3_bind_int64(stmt, 7, d.patch_id);
    BindReal(stmt, 8, d.old_expected_food);
    BindReal(stmt, 9, d.new_expected_food);
    BindReal(stmt, 10, d.old_expected_risk);
    BindReal(stmt, 11, d.new_expected_risk);
    sqlite3_bind_int64(stmt, 12, d.visit_count);
    sqlite3_bind_int64(stmt, 13,
                       static_cast<sqlite3_int64>(d.time_since_last_visit));
    BindReal(stmt, 14, d.food_gain_since_entry);
    BindReal(stmt, 15, d.hazard_since_entry);
    BindReal(stmt, 16, d.grazing_at_entry);
    BindReal(stmt, 17, d.grazing_at_exit);
    BindReal(stmt, 18, d.plant_density_at_entry);
    BindReal(stmt, 19, d.plant_density_at_exit);
    impl.insert_patch_memory.step("insert patch memory event");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::emit_actuation(double sim_time, const ActuationData &d) {
  if (!ShouldCaptureSample(config_.movement_trace_sample_rate, d.entity_id) &&
      config_.profile != TelemetryProfile::Forensic) {
    return;
  }

  Json payload{{"force_x", d.force_x},
               {"force_z", d.force_z},
               {"turn", d.turn},
               {"throttle", d.throttle},
               {"brake", d.brake},
               {"strafe", d.strafe},
               {"desired_speed", d.desired_speed},
               {"speed_fraction", d.speed_fraction},
               {"stuck_time_s", d.stuck_time_s},
               {"water_alignment", d.water_alignment},
               {"movement_model", d.movement_model},
               {"locomotion_mode", d.locomotion_mode},
               {"movement_cost", d.movement_cost},
               {"jumped", d.jumped}};
  record_event(TelemetryEventType::ACTUATION_APPLIED, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, 0, "debug", payload.dump());
}

void TelemetrySystem::emit_lineage(double sim_time, genetics::GenomeId child,
                                   genetics::GenomeId parent_a,
                                   genetics::GenomeId parent_b, bool asexual) {
  emit_lineage(sim_time, LineageLinkEventData{.child_genome_id = child,
                                              .parent_a_genome_id = parent_a,
                                              .parent_b_genome_id = parent_b,
                                              .asexual = asexual});
}

void TelemetrySystem::emit_lineage(double sim_time,
                                   const LineageLinkEventData &data) {
  Json payload{{"child_genome_id", data.child_genome_id},
               {"parent_a_genome_id", data.parent_a_genome_id},
               {"parent_b_genome_id", data.parent_b_genome_id},
               {"child", data.child_genome_id},
               {"parent_a", data.parent_a_genome_id},
               {"parent_b", data.parent_b_genome_id},
               {"asexual", data.asexual},
               {"lineage_id", data.lineage_id},
               {"founder_lineage", data.founder_lineage},
               {"generation", data.generation},
               {"birth_patch_id", data.birth_patch_id},
               {"parent_a_patch_id", data.parent_a_patch_id},
               {"parent_b_patch_id", data.parent_b_patch_id},
               {"birth_patch_stage", data.birth_patch_stage},
               {"birth_patch_food_density", data.birth_patch_food_density},
               {"birth_patch_danger", data.birth_patch_danger},
               {"birth_patch_grazing", data.birth_patch_grazing},
               {"offspring_investment_energy", data.offspring_investment_energy}};
  record_event(TelemetryEventType::LINEAGE_LINK, tick_counter_, sim_time, 0, 0,
               data.child_genome_id, 0, "info", payload.dump());
}

void TelemetrySystem::emit_offspring_matured(
    double sim_time, const OffspringMaturedEventData &data) {
  Json payload{{"entity_id", data.entity_id},
               {"genome_id", data.genome_id},
               {"lineage_id", data.lineage_id},
               {"founder_lineage", data.founder_lineage},
               {"generation", data.generation},
               {"birth_patch_id", data.birth_patch_id},
               {"birth_patch_stage", data.birth_patch_stage},
               {"birth_patch_food_density", data.birth_patch_food_density},
               {"birth_patch_grazing", data.birth_patch_grazing},
               {"birth_patch_danger", data.birth_patch_danger},
               {"offspring_investment_energy", data.offspring_investment_energy},
               {"age_at_maturity", data.age_at_maturity},
               {"energy_at_maturity", data.energy_at_maturity}};
  record_event(TelemetryEventType::OFFSPRING_MATURED, tick_counter_, sim_time,
               data.entity_id, 0, data.genome_id, 0, "info", payload.dump());
}

void TelemetrySystem::emit_offspring_cold_start(
    double sim_time, const OffspringColdStartEventData &data) {
  Json payload{{"entity_id", data.entity_id},
               {"genome_id", data.genome_id},
               {"lineage_id", data.lineage_id},
               {"founder_lineage", data.founder_lineage},
               {"generation", data.generation},
               {"birth_patch_id", data.birth_patch_id},
               {"birth_patch_stage", data.birth_patch_stage},
               {"birth_patch_food_density", data.birth_patch_food_density},
               {"birth_patch_grazing", data.birth_patch_grazing},
               {"birth_patch_danger", data.birth_patch_danger},
               {"offspring_investment_energy", data.offspring_investment_energy},
               {"spawn_energy_fraction", data.spawn_energy_fraction},
               {"spawn_hunger", data.spawn_hunger},
               {"child_max_energy", data.child_max_energy},
               {"child_start_energy_fraction", data.child_start_energy_fraction},
               {"parent_energy_before", data.parent_energy_before},
               {"parent_energy_after", data.parent_energy_after},
               {"parent_successful_feeds", data.parent_successful_feeds},
               {"effective_reproduction_threshold", data.effective_reproduction_threshold},
               {"nearest_reachable_plant_distance", data.nearest_reachable_plant_distance},
               {"parent_lifetime_feed_count", data.parent_lifetime_feed_count},
               {"parent_brain_attributed_feed_fraction", data.parent_brain_attributed_feed_fraction}};
  record_event(TelemetryEventType::OFFSPRING_COLD_START, tick_counter_, sim_time,
               data.entity_id, 0, data.genome_id, data.species_id, "info",
               payload.dump());
}

void TelemetrySystem::emit_offspring_first_feed(
    double sim_time, const OffspringFirstFeedEventData &data) {
  Json payload{{"entity_id", data.entity_id},
               {"genome_id", data.genome_id},
               {"lineage_id", data.lineage_id},
               {"founder_lineage", data.founder_lineage},
               {"generation", data.generation},
               {"birth_patch_id", data.birth_patch_id},
               {"ticks_to_first_feed", data.ticks_to_first_feed},
               {"eat_source", data.eat_source},
               {"energy_transferred", data.energy_transferred},
               {"death_before_feed", data.death_before_feed},
               {"death_cause", to_string(data.death_cause)}};
  record_event(TelemetryEventType::OFFSPRING_FIRST_FEED, tick_counter_, sim_time,
               data.entity_id, 0, data.genome_id, data.species_id, "info",
               payload.dump());
}

void TelemetrySystem::emit_traits(double sim_time, genetics::GenomeId genome_id,
                                  const std::vector<float> &traits) {
  Json payload;
  payload["traits"] = traits;
  record_event(TelemetryEventType::GENOME_TRAITS, tick_counter_, sim_time, 0, 0,
               genome_id, 0, "debug", payload.dump());
}

void TelemetrySystem::record_memory_grid(
    std::uint64_t tick, double sim_time,
    const EcologicalMemoryTelemetry &telemetry,
    const EcologicalMemoryConfig &memory_config) {
  if (!config_.enabled || impl_ == nullptr) {
    return;
  }

  const std::uint64_t total_cells =
      static_cast<std::uint64_t>(
          std::max<std::uint32_t>(1, memory_config.width_cells)) *
      static_cast<std::uint64_t>(
          std::max<std::uint32_t>(1, memory_config.height_cells));

  if (!impl_->enqueue([tick, sim_time, telemetry, total_cells](Impl& impl) {
    for (std::size_t i = 0; i < kEcologicalMemoryTraceCount; ++i) {
      const auto trace = static_cast<EcologicalMemoryTrace>(i);
      const auto &summary = telemetry.traces[i];
      const double active_fraction =
          total_cells > 0 ? static_cast<double>(summary.active_cells) /
                                static_cast<double>(total_cells)
                          : 0.0;
      const double p95_over_mean =
          summary.mean > 1e-9 ? summary.p95 / summary.mean : 0.0;

      auto *stmt = impl.insert_memory_grid.get();
      sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
      BindReal(stmt, 2, sim_time);
      BindText(stmt, 3, to_string(trace));
      BindReal(stmt, 4, summary.mean);
      BindReal(stmt, 5, summary.max);
      BindReal(stmt, 6, summary.p95);
      BindReal(stmt, 7, summary.deposited);
      sqlite3_bind_int64(stmt, 8,
                         static_cast<sqlite3_int64>(summary.active_cells));
      sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(total_cells));
      BindReal(stmt, 10, active_fraction);
      BindReal(stmt, 11, p95_over_mean);
      BindReal(stmt, 12, summary.hotspot.x);
      BindReal(stmt, 13, summary.hotspot.z);
      BindReal(stmt, 14, telemetry.update_ms);
      sqlite3_bind_int64(
          stmt, 15, static_cast<sqlite3_int64>(telemetry.perception_samples));
      sqlite3_bind_int64(stmt, 16,
                         static_cast<sqlite3_int64>(telemetry.plant_samples));
      impl.insert_memory_grid.step("insert memory grid summary");
      ++impl.buffered_writes;
    }
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::emit_patch_event(double sim_time, const PatchImpact &impact) {
  if (!config_.enabled || impl_ == nullptr || config_.event_mode == TelemetryCaptureMode::Off) {
    return;
  }
  Json payload{{"patch_id", impact.patch_id},
               {"event_type", to_string(impact.kind)},
               {"source_entity_id", impact.source_entity_id},
               {"source_stable_id", impact.source_stable_id},
               {"target_entity_id", impact.target_entity_id},
               {"target_stable_id", impact.target_stable_id},
               {"lineage_id", impact.lineage_id},
               {"founder_lineage", impact.founder_lineage},
               {"generation", impact.generation},
               {"plant_species_id", impact.plant_species_id},
               {"resource_guild", impact.resource_guild},
               {"amount", static_cast<double>(impact.amount_milli) / 1000.0},
               {"energy_delta", static_cast<double>(impact.energy_milli) / 1000.0},
               {"damage_delta", static_cast<double>(impact.damage_milli) / 1000.0},
               {"pre_stage", to_string(impact.pre_stage)},
               {"post_stage", to_string(impact.post_stage)},
               {"pre_total_biomass", impact.pre_total_biomass},
               {"post_total_biomass", impact.post_total_biomass},
               {"pre_grazing", impact.pre_grazing},
               {"post_grazing", impact.post_grazing},
               {"pre_corpse", impact.pre_corpse},
               {"post_corpse", impact.post_corpse}};
  record_event(TelemetryEventType::PATCH_EVENT,
               impact.tick,
               sim_time,
               0,
               0,
               0,
               0,
               "debug",
               payload.dump());
  if (!impl_->enqueue([sim_time, impact](Impl& impl) {
    auto *stmt = impl.insert_patch_event.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(impact.tick));
    BindReal(stmt, 2, sim_time);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(impact.patch_id));
    BindText(stmt, 4, to_string(impact.kind));
    sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(impact.source_entity_id));
    sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(impact.source_stable_id));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(impact.target_entity_id));
    sqlite3_bind_int64(stmt, 8, static_cast<sqlite3_int64>(impact.target_stable_id));
    sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(impact.lineage_id));
    sqlite3_bind_int64(stmt, 10, static_cast<sqlite3_int64>(impact.founder_lineage));
    sqlite3_bind_int64(stmt, 11, static_cast<sqlite3_int64>(impact.generation));
    sqlite3_bind_int64(stmt, 12, static_cast<sqlite3_int64>(impact.plant_species_id));
    sqlite3_bind_int64(stmt, 13, static_cast<sqlite3_int64>(impact.resource_guild));
    BindReal(stmt, 14, static_cast<double>(impact.amount_milli) / 1000.0);
    BindReal(stmt, 15, static_cast<double>(impact.energy_milli) / 1000.0);
    BindReal(stmt, 16, static_cast<double>(impact.damage_milli) / 1000.0);
    BindText(stmt, 17, to_string(impact.pre_stage));
    BindText(stmt, 18, to_string(impact.post_stage));
    BindReal(stmt, 19, impact.pre_total_biomass);
    BindReal(stmt, 20, impact.post_total_biomass);
    BindReal(stmt, 21, impact.pre_grazing);
    BindReal(stmt, 22, impact.post_grazing);
    BindReal(stmt, 23, impact.pre_corpse);
    BindReal(stmt, 24, impact.post_corpse);
    impl.insert_patch_event.step("insert patch event");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::record_patch_snapshot(const PatchTelemetrySnapshot &snapshot) {
  if (!config_.enabled || impl_ == nullptr) {
    return;
  }
  if (!impl_->enqueue([snapshot, run_id = config_.run_id](Impl& impl) {
    Json biomass = Json::array();
    Json seed_bank = Json::array();
    for (std::size_t i = 0; i < snapshot.biomass.size(); ++i) {
      biomass.push_back(snapshot.biomass[i]);
      seed_bank.push_back(snapshot.seed_bank[i]);
    }
    auto *stmt = impl.insert_patch_snapshot.get();
    BindText(stmt, 1, run_id);
    sqlite3_bind_int64(stmt, 2, static_cast<sqlite3_int64>(snapshot.tick));
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(snapshot.window_id));
    BindReal(stmt, 4, snapshot.sim_time);
    sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(snapshot.patch_id));
    sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(snapshot.ix));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(snapshot.iz));
    sqlite3_bind_int64(stmt, 8, static_cast<sqlite3_int64>(snapshot.biome_id));
    sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(snapshot.water_zone));
    BindText(stmt, 10, to_string(snapshot.stage));
    BindReal(stmt, 11, snapshot.nutrient_fast);
    BindReal(stmt, 12, snapshot.nutrient_slow);
    BindReal(stmt, 13, snapshot.moisture);
    BindReal(stmt, 14, snapshot.grazing_short);
    BindReal(stmt, 15, snapshot.grazing_long);
    BindReal(stmt, 16, snapshot.traffic);
    BindReal(stmt, 17, snapshot.danger);
    BindReal(stmt, 18, snapshot.corpse_nutrients);
    BindReal(stmt, 19, snapshot.disturbance);
    BindReal(stmt, 20, snapshot.total_biomass);
    for (std::size_t i = 0; i < snapshot.biomass.size(); ++i) {
      BindReal(stmt, static_cast<int>(21 + i), snapshot.biomass[i]);
    }
    for (std::size_t i = 0; i < snapshot.seed_bank.size(); ++i) {
      BindReal(stmt, static_cast<int>(29 + i), snapshot.seed_bank[i]);
    }
    BindText(stmt, 37, biomass.dump());
    BindText(stmt, 38, seed_bank.dump());
    sqlite3_bind_int64(stmt, 39, static_cast<sqlite3_int64>(snapshot.plant_count));
    BindReal(stmt, 40, snapshot.creature_density);
    BindReal(stmt, 41, snapshot.recent_visits);
    BindReal(stmt, 42, snapshot.recent_food_gain);
    BindReal(stmt, 43, snapshot.recent_births);
    BindReal(stmt, 44, snapshot.recent_deaths);
    BindReal(stmt, 45, snapshot.carrying_capacity);
    sqlite3_bind_int64(stmt, 46, static_cast<sqlite3_int64>(snapshot.version));
    impl.insert_patch_snapshot.step("insert patch snapshot");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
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
    impl_->drain_queue();
    if (const std::string writer_error = impl_->consume_writer_error();
        !writer_error.empty()) {
      throw std::runtime_error(writer_error);
    }
    std::lock_guard db_lock(impl_->db_mutex);
    impl_->commit_and_restart();
  } catch (const std::exception &e) {
    HandleError("flush", e.what());
  }
}

void TelemetrySystem::RecordTick(SimulationContext &context) {
  if (config_.tick_metrics_mode == TelemetryCaptureMode::Off) {
    return;
  }

  auto &registry = context.registry();
  const EnergyStats energy = ComputeEnergyStats(registry);
  const std::size_t plants = CountAlivePlants(registry);
  const std::size_t creatures = energy.count;
  std::uint64_t births_total = 0;
  std::uint64_t deaths_total = 0;
  if (const auto *counters = context.world().population_event_counters()) {
    births_total = counters->births_total;
    deaths_total = counters->deaths_total;
  }
  const std::uint64_t births_delta = births_total - prev_births_total_;
  const std::uint64_t deaths_delta = deaths_total - prev_deaths_total_;
  prev_births_total_ = births_total;
  prev_deaths_total_ = deaths_total;

  double soil_mean = 0.0;
  if (const auto *volume = context.world().soil_volume()) {
    soil_mean = volume->mean_nitrogen();
  }

  if (!impl_->enqueue([tick = context.tick_count(), sim_time = context.simulation_time(),
                       fixed_dt = context.fixed_dt(), wall_ms = TotalFrameMs(context.telemetry()),
                       registry_size = registry.storage<entt::entity>().in_use(),
                       forced_snapshot = forced_snapshot_reason_.empty() ? 0 : 1,
                       creatures, plants, births_delta, deaths_delta, births_total,
                       deaths_total, energy, soil_mean](Impl& impl) {
    auto *stmt = impl.insert_tick.get();
    sqlite3_bind_int64(stmt, 1,
                       static_cast<sqlite3_int64>(tick));
    BindReal(stmt, 2, sim_time);
    BindReal(stmt, 3, fixed_dt);
    BindReal(stmt, 4, wall_ms);
    sqlite3_bind_int64(
        stmt, 5,
        static_cast<sqlite3_int64>(registry_size));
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
    sqlite3_bind_int(stmt, 17, forced_snapshot);
    impl.insert_tick.step("insert tick");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }

  if (context.tick_count() %
          std::max<std::uint64_t>(1, config_.entity_snapshot_interval_ticks) ==
      0) {
    double hydration_sum = 0.0;
    double hydration_p10 = 1.0;
    std::uint64_t hydration_count = 0;
    std::uint64_t thirsty_count = 0;
    std::uint64_t dehydrated_count = 0;
    auto hydration_view = registry.view<HydrationComponent>();
    std::vector<double> hydration_values;
    for (auto entity : hydration_view) {
      const auto &hydration = hydration_view.get<HydrationComponent>(entity);
      const double fraction = std::clamp(
          hydration.water / std::max(1.0, hydration.max_water), 0.0, 1.0);
      hydration_sum += fraction;
      hydration_values.push_back(fraction);
      ++hydration_count;
      if (fraction < 0.50)
        ++thirsty_count;
      if (hydration.dehydrated)
        ++dehydrated_count;
    }
    if (!hydration_values.empty()) {
      std::sort(hydration_values.begin(), hydration_values.end());
      hydration_p10 =
          hydration_values[static_cast<std::size_t>(std::min<std::uint64_t>(
              hydration_values.size() - 1,
              static_cast<std::uint64_t>(hydration_values.size() / 10)))];
    }

    double plant_water_sum = 0.0;
    double plant_stress_sum = 0.0;
    std::uint64_t plant_water_count = 0;
    std::uint64_t drought_count = 0;
    auto plant_water_view = registry.view<PlantWaterComponent>();
    for (auto entity : plant_water_view) {
      const auto &water = plant_water_view.get<PlantWaterComponent>(entity);
      plant_water_sum += water.availability;
      plant_stress_sum += water.stress;
      ++plant_water_count;
      if (water.drought_time > 0.0)
        ++drought_count;
    }

    const auto* environment_stats = context.world().environment_stats();
    if (hydration_count > 0 || plant_water_count > 0 || environment_stats != nullptr) {
      Json payload{
          {"mean_hydration",
           hydration_count > 0
               ? hydration_sum / static_cast<double>(hydration_count)
               : 1.0},
          {"p10_hydration", hydration_p10},
          {"thirsty_count", thirsty_count},
          {"dehydrated_count", dehydrated_count},
          {"mean_plant_water_availability",
           plant_water_count > 0
               ? plant_water_sum / static_cast<double>(plant_water_count)
               : 1.0},
          {"mean_plant_water_stress",
           plant_water_count > 0
               ? plant_stress_sum / static_cast<double>(plant_water_count)
               : 0.0},
          {"drought_stressed_plants", drought_count},
      };
      if (environment_stats != nullptr) {
        const auto& d = environment_stats->demography;  // Cumulative since tick 0.
        payload["plant_demography"] = {
            {"seed_attempts", d.seed_attempts},
            {"rejected_crowded", d.rejected_crowded},
            {"rejected_terrain", d.rejected_terrain},
            {"rejected_capacity", d.rejected_capacity},
            {"rejected_establishment", d.rejected_establishment},
            {"rejected_soil", d.rejected_soil},
            {"wind_established", d.wind_established},
            {"gut_seeds_carried", d.gut_seeds_carried},
            {"gut_established", d.gut_established},
            {"gut_failed", d.gut_failed},
            {"deaths_drought", d.deaths_drought},
            {"deaths_other", d.deaths_other},
        };
      }
      record_event(TelemetryEventType::TICK_SNAPSHOT, context.tick_count(),
                   context.simulation_time(), 0, 0, 0, 0, "info",
                   payload.dump());
    }
  }

  if (config_.profile == TelemetryProfile::Lean || !config_.plant_patch_summaries) {
    return;
  }

  struct PatchSummary {
    std::uint64_t live{0};
    std::uint64_t dormant{0};
    double total_energy{0.0};
    double max_energy{0.0};
  };
  std::map<std::uint32_t, PatchSummary> patches;
  auto plant_view = registry.view<PlantComponent>();
  for (auto entity : plant_view) {
    const auto &plant = plant_view.get<PlantComponent>(entity);
    if (plant.patch_id == PlantComponent::kNoPatch) {
      continue;
    }
    auto &summary = patches[plant.patch_id];
    if (plant.alive) {
      ++summary.live;
    } else {
      ++summary.dormant;
    }
    summary.total_energy += plant.energy;
    summary.max_energy = std::max(summary.max_energy, plant.energy);
  }
  if (!patches.empty() && !impl_->enqueue([tick = context.tick_count(),
      sim_time = context.simulation_time(), patches = std::move(patches)](Impl& impl) {
    for (const auto &[patch_id, summary] : patches) {
      const std::uint64_t plant_total = summary.live + summary.dormant;
      auto *stmt = impl.insert_plant_patch.get();
      sqlite3_bind_int64(stmt, 1,
                         static_cast<sqlite3_int64>(tick));
      BindReal(stmt, 2, sim_time);
      sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(patch_id));
      sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(summary.live));
      sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(summary.dormant));
      BindReal(stmt, 6, summary.total_energy);
      BindReal(stmt, 7,
               plant_total > 0
                   ? summary.total_energy / static_cast<double>(plant_total)
                   : 0.0);
      BindReal(stmt, 8, summary.max_energy);
      impl.insert_plant_patch.step("insert plant patch summary");
      ++impl.buffered_writes;
    }
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::RecordDiseaseSummary(SimulationContext &context) {
  if (config_.tick_metrics_mode == TelemetryCaptureMode::Off) {
    return;
  }
  auto& registry = context.registry();
  const auto* config = registry.ctx().find<DiseaseConfig>();
  const auto* state = registry.ctx().find<DiseaseState>();
  if (config == nullptr || !config->enabled || state == nullptr ||
      state->last_update_tick != context.tick_count()) {
    return;
  }

  struct Summary {
    std::uint64_t tick{0};
    double sim_time{0.0};
    std::uint64_t population{0}, infected{0}, immune_hosts{0}, distinct_antigens{0};
    std::uint64_t infections{0}, recoveries{0}, deaths{0};
    DiseaseState totals{};
    double mean_virulence{0.0}, virulence_m2{0.0};
    double investment_sum{0.0}, receptor_diversity{0.0};
    // Fixed high-byte partitions provide a stable, explicit clustering across runs.
    std::array<std::uint64_t, 256> receptor_clusters{}, antigen_clusters{};
    std::array<std::uint64_t, 32> receptor_one_bits{}, antigen_one_bits{};
  } data;
  data.tick = context.tick_count();
  data.sim_time = context.simulation_time();
  data.totals = *state;
  data.infections = state->total_infections - prev_disease_infections_;
  data.recoveries = state->total_recoveries - prev_disease_recoveries_;
  data.deaths = state->total_deaths - prev_disease_deaths_;
  prev_disease_infections_ = state->total_infections;
  prev_disease_recoveries_ = state->total_recoveries;
  prev_disease_deaths_ = state->total_deaths;
  disease_antigens_.clear();
  auto creatures = registry.view<MetabolismComponent>();
  for (const auto entity : creatures) {
    if (creatures.get<MetabolismComponent>(entity).energy <= 0.0) {
      continue;
    }
    ++data.population;
    if (const auto* immunity = registry.try_get<ImmunityComponent>(entity)) {
      ++data.immune_hosts;
      data.investment_sum += immunity->investment;
      for (const auto receptor : immunity->receptors) {
        ++data.receptor_clusters[receptor >> 24U];
        for (unsigned bit = 0; bit < 32; ++bit) {
          data.receptor_one_bits[bit] += (receptor >> bit) & 1U;
        }
      }
    }
    if (const auto* infection = registry.try_get<InfectionComponent>(entity)) {
      ++data.infected;
      const double delta = infection->strain.virulence - data.mean_virulence;
      data.mean_virulence += delta / static_cast<double>(data.infected);
      data.virulence_m2 += delta * (infection->strain.virulence - data.mean_virulence);
      const auto antigen = infection->strain.antigen;
      disease_antigens_.push_back(antigen);
      ++data.antigen_clusters[antigen >> 24U];
      for (unsigned bit = 0; bit < 32; ++bit) {
        data.antigen_one_bits[bit] += (antigen >> bit) & 1U;
      }
    }
  }
  std::sort(disease_antigens_.begin(), disease_antigens_.end());
  data.distinct_antigens = static_cast<std::uint64_t>(
      std::unique(disease_antigens_.begin(), disease_antigens_.end()) - disease_antigens_.begin());
  if (data.immune_hosts > 0) {
    for (const auto count : data.receptor_clusters) {
      if (count == 0) continue;
      const double frequency = static_cast<double>(count) / (2.0 * data.immune_hosts);
      data.receptor_diversity -= frequency * std::log(frequency);
    }
  }
  // Only copied observation data crosses the writer boundary, never ECS pointers.
  if (!impl_->enqueue([data, emit_event = config_.event_mode != TelemetryCaptureMode::Off](Impl& impl) {
    Json receptor_clusters = Json::array(), antigen_clusters = Json::array();
    for (std::size_t cluster = 0; cluster < data.receptor_clusters.size(); ++cluster) {
      if (data.receptor_clusters[cluster] > 0) {
        receptor_clusters.push_back({cluster, data.receptor_clusters[cluster]});
      }
      if (data.antigen_clusters[cluster] > 0) {
        antigen_clusters.push_back({cluster, data.antigen_clusters[cluster]});
      }
    }
    const Json payload{
        {"cluster_definition", "most_significant_8_bits"},
        {"receptor_clusters", std::move(receptor_clusters)},
        {"antigen_clusters", std::move(antigen_clusters)},
        {"receptor_one_bits", data.receptor_one_bits},
        {"antigen_one_bits", data.antigen_one_bits},
        {"receptor_count", 2 * data.immune_hosts},
    };
    auto* stmt = impl.insert_disease_summary.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(data.tick));
    BindReal(stmt, 2, data.sim_time);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(data.population));
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(data.infected));
    BindReal(stmt, 5, data.population > 0 ? static_cast<double>(data.infected) / data.population : 0.0);
    sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(data.infections));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(data.recoveries));
    sqlite3_bind_int64(stmt, 8, static_cast<sqlite3_int64>(data.deaths));
    sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(data.totals.total_infections));
    sqlite3_bind_int64(stmt, 10, static_cast<sqlite3_int64>(data.totals.total_recoveries));
    sqlite3_bind_int64(stmt, 11, static_cast<sqlite3_int64>(data.totals.total_deaths));
    sqlite3_bind_int64(stmt, 12, static_cast<sqlite3_int64>(data.distinct_antigens));
    BindReal(stmt, 13, data.mean_virulence);
    BindReal(stmt, 14, data.infected > 0 ? std::sqrt(data.virulence_m2 / data.infected) : 0.0);
    BindReal(stmt, 15, data.receptor_diversity);
    BindReal(stmt, 16, data.immune_hosts > 0 ? data.investment_sum / data.immune_hosts : 0.0);
    BindText(stmt, 17, payload.dump());
    impl.insert_disease_summary.step("insert disease summary");
    ++impl.buffered_writes;
    if (emit_event) {
      Json disease = payload;
      disease["prevalence"] = data.population > 0 ? static_cast<double>(data.infected) / data.population : 0.0;
      disease["infected"] = data.infected;
      disease["new_infections"] = data.infections;
      disease["recoveries"] = data.recoveries;
      disease["deaths"] = data.deaths;
      disease["infections_total"] = data.totals.total_infections;
      disease["recoveries_total"] = data.totals.total_recoveries;
      disease["deaths_total"] = data.totals.total_deaths;
      disease["distinct_antigens"] = data.distinct_antigens;
      disease["mean_virulence"] = data.mean_virulence;
      disease["sd_virulence"] = data.infected > 0 ? std::sqrt(data.virulence_m2 / data.infected) : 0.0;
      disease["host_receptor_diversity"] = data.receptor_diversity;
      disease["mean_investment"] = data.immune_hosts > 0 ? data.investment_sum / data.immune_hosts : 0.0;
      impl.write_event(data.tick, data.sim_time, "tick_snapshot", 0, 0, 0, 0,
                       "info", Json{{"disease", std::move(disease)}}.dump());
    }
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::RecordEnergyAccounting(SimulationContext &context) {
  const EnergyAccountingFrame *frame = context.world().energy_economy().frame();
  if (frame == nullptr || !frame->finalized || frame->tick != context.tick_count()) {
    return;
  }

  if (!impl_->enqueue([data = *frame](Impl& impl) {
    const auto* frame = &data;
    const auto effect = [&](EnergyFlowKind kind) {
      return frame->tracked_storage_effects[static_cast<std::size_t>(kind)];
    };
    auto *stmt = impl.insert_energy_accounting.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(frame->tick));
    BindText(stmt, 2, "v2_active");  // schema column; V2 is the only energy model
    BindReal(stmt, 3, frame->opening.creature_metabolic);
    BindReal(stmt, 4, frame->opening.creature_gut_substrate);
    BindReal(stmt, 5, frame->opening.plant_stored);
    BindReal(stmt, 6, frame->closing.creature_metabolic);
    BindReal(stmt, 7, frame->closing.creature_gut_substrate);
    BindReal(stmt, 8, frame->closing.plant_stored);
    sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(frame->opening.creature_count));
    sqlite3_bind_int64(stmt, 10, static_cast<sqlite3_int64>(frame->opening.plant_count));
    sqlite3_bind_int64(stmt, 11, static_cast<sqlite3_int64>(frame->closing.creature_count));
    sqlite3_bind_int64(stmt, 12, static_cast<sqlite3_int64>(frame->closing.plant_count));
    BindReal(stmt, 13, frame->opening_discontinuity);
    BindReal(stmt, 14, frame->observed_storage_delta);
    BindReal(stmt, 15, frame->tracked_storage_delta);
    BindReal(stmt, 16, frame->closure_error);
    BindReal(stmt, 17, effect(EnergyFlowKind::ExternalInput));
    BindReal(stmt, 18, effect(EnergyFlowKind::MetabolicDissipation));
    BindReal(stmt, 19, effect(EnergyFlowKind::LocomotionDissipation));
    BindReal(stmt, 20, effect(EnergyFlowKind::HydrationDissipation));
    BindReal(stmt, 21, effect(EnergyFlowKind::HerbivoryConversion));
    BindReal(stmt, 22, effect(EnergyFlowKind::DigestionDissipation));
    BindReal(stmt, 23, effect(EnergyFlowKind::PredationConversion));
    BindReal(stmt, 24, effect(EnergyFlowKind::ReproductionConversion));
    BindReal(stmt, 25, effect(EnergyFlowKind::LifecycleAdjustment));
    BindReal(stmt, 26, effect(EnergyFlowKind::PlantSeedingAdjustment));
    BindReal(stmt, 27, effect(EnergyFlowKind::DeathExport));
    BindReal(stmt, 28, effect(EnergyFlowKind::PlantCleanupExport));
    BindReal(stmt, 29, effect(EnergyFlowKind::PopulationControlAdjustment));
    BindReal(stmt, 30, effect(EnergyFlowKind::GodToolAdjustment));
    BindReal(stmt, 31, frame->primary_production);
    BindReal(stmt, 32, frame->consumer_demand);
    BindReal(stmt, 33, frame->assimilated_energy);
    BindReal(stmt, 34, frame->metabolic_movement_expenditure);
    BindReal(stmt, 35, frame->reproductive_investment);
    BindReal(stmt, 36, frame->nutrient_uptake);
    BindReal(stmt, 37, frame->nutrient_return);
    BindReal(stmt,
             38,
             frame->primary_production > 0.0
                 ? frame->consumer_demand / frame->primary_production
                 : 0.0);
    BindReal(stmt,
             39,
             frame->metabolic_movement_expenditure > 0.0
                 ? frame->assimilated_energy /
                       frame->metabolic_movement_expenditure
                 : 0.0);
    BindReal(stmt,
             40,
             frame->cumulative_assimilated_energy > 0.0
                 ? frame->cumulative_reproductive_investment /
                       frame->cumulative_assimilated_energy
                 : 0.0);
    BindReal(stmt, 41, frame->edible_biomass_local_demand_ratio);
    BindReal(stmt,
             42,
             frame->nutrient_return > 0.0
                 ? frame->nutrient_uptake / frame->nutrient_return
                 : 0.0);
    BindReal(stmt, 43, frame->resource_recovery_ticks);
    sqlite3_bind_int(stmt, 44, frame->resource_recovery_active ? 1 : 0);
    BindReal(stmt, 45, frame->opening_nitrogen.soil_mineral);
    BindReal(stmt, 46, frame->opening_nitrogen.plant_stored);
    BindReal(stmt, 47, frame->opening_nitrogen.creature_gut);
    BindReal(stmt, 48, frame->closing_nitrogen.soil_mineral);
    BindReal(stmt, 49, frame->closing_nitrogen.plant_stored);
    BindReal(stmt, 50, frame->closing_nitrogen.creature_gut);
    BindReal(stmt, 51, frame->nitrogen_opening_discontinuity);
    BindReal(stmt, 52, frame->external_nitrogen_input);
    BindReal(stmt, 53, frame->nitrogen_export);
    BindReal(stmt, 54, frame->observed_nitrogen_delta);
    BindReal(stmt, 55, frame->nitrogen_closure_error);
    BindReal(stmt, 56, effect(EnergyFlowKind::DiseaseDissipation));
    impl.insert_energy_accounting.step("insert energy accounting");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::RecordSystemTimings(SimulationContext &context) {
  if (config_.system_timing_mode == TelemetryCaptureMode::Off) {
    return;
  }

  // The writer owns a completed copy, never a live SimulationContext reference.
  if (!impl_->enqueue([tick = context.tick_count(), telemetry = context.telemetry()](Impl& impl) {
    for (const auto &timing : telemetry.system_timings) {
      auto *stmt = impl.insert_system_timing.get();
      sqlite3_bind_int64(stmt, 1,
                         static_cast<sqlite3_int64>(tick));
      sqlite3_bind_int(stmt, 2, static_cast<int>(timing.phase));
      BindText(stmt, 3, timing.system_name);
      BindReal(stmt, 4, timing.duration_ms);
      impl.insert_system_timing.step("insert system timing");
      ++impl.buffered_writes;

      if (timing.has_job_delta && (timing.job_delta.parallel_for_jobs > 0 ||
                                   timing.job_delta.parallel_for_items > 0)) {
        auto *job_stmt = impl.insert_system_job_metric.get();
        sqlite3_bind_int64(job_stmt, 1,
                           static_cast<sqlite3_int64>(tick));
        sqlite3_bind_int(job_stmt, 2, static_cast<int>(timing.phase));
        BindText(job_stmt, 3, timing.system_name);
        sqlite3_bind_int64(
            job_stmt, 4,
            static_cast<sqlite3_int64>(timing.job_delta.worker_count));
        sqlite3_bind_int64(
            job_stmt, 5,
            static_cast<sqlite3_int64>(timing.job_delta.parallel_for_jobs));
        sqlite3_bind_int64(
            job_stmt, 6,
            static_cast<sqlite3_int64>(timing.job_delta.parallel_for_chunks));
        sqlite3_bind_int64(
            job_stmt, 7,
            static_cast<sqlite3_int64>(timing.job_delta.parallel_for_items));
        BindReal(job_stmt, 8,
                 static_cast<double>(timing.job_delta.main_thread_wait_ns) /
                     1'000'000.0);
        BindReal(job_stmt, 9,
                 static_cast<double>(timing.job_delta.worker_busy_ns) /
                     1'000'000.0);
        sqlite3_bind_int64(
            job_stmt, 10,
            static_cast<sqlite3_int64>(timing.job_delta.queue_depth_max));
        impl.insert_system_job_metric.step("insert system job metric");
        ++impl.buffered_writes;
      }
    }
    for (const auto& kernel : telemetry.kernel_timings) {
      auto* stmt = impl.insert_kernel_metric.get();
      sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
      BindText(stmt, 2, kernel.kernel_name);
      sqlite3_bind_int64(stmt, 3, kernel.worker_count);
      sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(kernel.chunks));
      sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(kernel.items));
      BindReal(stmt, 6, kernel.wall_ms);
      BindReal(stmt, 7, kernel.worker_busy_ms);
      BindReal(stmt, 8, kernel.caller_busy_ms);
      BindReal(stmt, 9, kernel.min_chunk_ms);
      BindReal(stmt, 10, kernel.max_chunk_ms);
      BindReal(stmt, 11, kernel.total_chunk_ms);
      impl.insert_kernel_metric.step("insert kernel metric");
      ++impl.buffered_writes;
    }
    for (const auto &timing : telemetry.subphase_timings) {
      auto *stmt = impl.insert_system_timing.get();
      sqlite3_bind_int64(stmt, 1,
                         static_cast<sqlite3_int64>(tick));
      sqlite3_bind_int(stmt, 2, static_cast<int>(timing.phase));
      BindText(stmt, 3, timing.system_name);
      BindReal(stmt, 4, timing.duration_ms);
      impl.insert_system_timing.step("insert subphase timing");
      ++impl.buffered_writes;
    }
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::RecordRuntimeMetrics(SimulationContext &context) {
  if (!config_.runtime_metrics_enabled || context.jobs() == nullptr) {
    return;
  }

  if (!impl_->enqueue([tick = context.tick_count(),
                       stats = context.jobs()->stats(),
                       due = context.telemetry().systems_due,
                       skipped = context.telemetry().systems_skipped,
                       sampled_out = events_sampled_out_total_,
                       queue_depth_max = impl_->queue_depth_max.load(),
                       enqueued_tasks = impl_->enqueued_tasks.load(),
                       completed_tasks = impl_->completed_tasks.load(),
                       dropped_tasks = impl_->dropped_tasks.load(),
                       enqueue_wait_ns = impl_->enqueue_wait_ns.load(),
                       writer_busy_ns = impl_->writer_busy_ns.load()](Impl& impl) {
    auto *stmt = impl.insert_runtime_metrics.get();
    sqlite3_bind_int64(stmt, 1,
                       static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int64(stmt, 2, static_cast<sqlite3_int64>(stats.worker_count));
    sqlite3_bind_int64(stmt, 3,
                       static_cast<sqlite3_int64>(stats.parallel_for_jobs));
    sqlite3_bind_int64(stmt, 4,
                       static_cast<sqlite3_int64>(stats.parallel_for_chunks));
    sqlite3_bind_int64(stmt, 5,
                       static_cast<sqlite3_int64>(stats.parallel_for_items));
    BindReal(stmt, 6,
             static_cast<double>(stats.main_thread_wait_ns) / 1'000'000.0);
    BindReal(stmt, 7, static_cast<double>(stats.worker_busy_ns) / 1'000'000.0);
    BindReal(stmt, 8, static_cast<double>(stats.worker_idle_ns) / 1'000'000.0);
    sqlite3_bind_int64(stmt, 9,
                       static_cast<sqlite3_int64>(stats.queue_depth_max));
    sqlite3_bind_int64(
        stmt, 10, static_cast<sqlite3_int64>(due));
    sqlite3_bind_int64(
        stmt, 11,
        static_cast<sqlite3_int64>(skipped));
    sqlite3_bind_int64(stmt, 12,
                       static_cast<sqlite3_int64>(queue_depth_max));
    sqlite3_bind_int64(stmt, 13,
                       static_cast<sqlite3_int64>(enqueued_tasks));
    sqlite3_bind_int64(stmt, 14,
                       static_cast<sqlite3_int64>(completed_tasks));
    sqlite3_bind_int64(stmt, 15,
                       static_cast<sqlite3_int64>(dropped_tasks));
    BindReal(stmt, 16,
             static_cast<double>(enqueue_wait_ns) / 1'000'000.0);
    BindReal(stmt, 17,
             static_cast<double>(writer_busy_ns) / 1'000'000.0);
    sqlite3_bind_int64(stmt, 18,
                       static_cast<sqlite3_int64>(sampled_out));
    impl.insert_runtime_metrics.step("insert runtime metrics");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::RecordReproductionFunnel(SimulationContext &context) {
  int juveniles = 0;
  int adults = 0;
  int energy_ok = 0;
  int timer_ok = 0;
  int ready = 0;
  int blocked_density = 0;
  int blocked_mate = 0;
  int blocked_energy = 0;
  int blocked_feeding = 0;

  auto &registry = context.registry();
  const std::uint64_t tick = context.tick_count();
  auto view = registry.view<ReproductionReadinessComponent>();
  for (auto entity : view) {
    const auto &snapshot = view.get<ReproductionReadinessComponent>(entity);
    if (snapshot.evaluation_tick != tick) {
      continue;
    }
    if (!snapshot.lifecycle_allowed) {
      ++juveniles;
      continue;
    }
    ++adults;
    if (!snapshot.density_allowed) {
      ++blocked_density;
    }
    if (snapshot.density_allowed && !snapshot.energy_ready) {
      ++blocked_energy;
    }
    energy_ok += BoolInt(snapshot.energy_ready);
    timer_ok += BoolInt(snapshot.timer_ready);
    if (snapshot.density_allowed && snapshot.energy_ready &&
        snapshot.timer_ready && !snapshot.feeding_ready) {
      ++blocked_feeding;
    }
    if (snapshot.ready) {
      ++ready;
    }
  }

  int attempts = std::max(0, ready - blocked_mate);
  int successes = 0;
  if (const auto *counters = context.world().population_event_counters()) {
    auto delta = [](std::uint64_t current, std::uint64_t &previous) {
      const std::uint64_t value =
          current >= previous ? current - previous : current;
      previous = current;
      return static_cast<int>(std::min<std::uint64_t>(
          value, static_cast<std::uint64_t>(std::numeric_limits<int>::max())));
    };
    (void)delta(counters->reproduction_energy_ok_total,
                prev_reproduction_energy_ok_total_);
    (void)delta(counters->reproduction_timer_ok_total,
                prev_reproduction_timer_ok_total_);
    (void)delta(counters->reproduction_ready_total,
                prev_reproduction_ready_total_);
    (void)delta(counters->reproduction_blocked_density_total,
                prev_reproduction_blocked_density_total_);
    blocked_mate = delta(counters->reproduction_blocked_mate_total,
                         prev_reproduction_blocked_mate_total_);
    (void)delta(counters->reproduction_blocked_energy_total,
                prev_reproduction_blocked_energy_total_);
    (void)delta(counters->reproduction_blocked_feeding_total,
                prev_reproduction_blocked_feeding_total_);
    attempts = delta(counters->reproduction_attempts_total,
                               prev_reproduction_attempts_total_);
    successes = delta(counters->reproduction_successes_total,
                                prev_reproduction_successes_total_);

  }

  if (!impl_->enqueue([tick, juveniles, adults, energy_ok, timer_ok, ready,
                       attempts, successes, blocked_density, blocked_mate,
                       blocked_energy, blocked_feeding](Impl& impl) {
    auto *stmt = impl.insert_funnel.get();
    sqlite3_bind_int64(stmt, 1,
                       static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int(stmt, 2, juveniles);
    sqlite3_bind_int(stmt, 3, adults);
    sqlite3_bind_int(stmt, 4, energy_ok);
    sqlite3_bind_int(stmt, 5, timer_ok);
    sqlite3_bind_int(stmt, 6, ready);
    sqlite3_bind_int(stmt, 7, attempts);
    sqlite3_bind_int(stmt, 8, successes);
    sqlite3_bind_int(stmt, 9, blocked_density);
    sqlite3_bind_int(stmt, 10, blocked_mate);
    sqlite3_bind_int(stmt, 11, blocked_energy);
    sqlite3_bind_int(stmt, 12, blocked_feeding);
    impl.insert_funnel.step("insert reproduction funnel");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::MaybeRecordEntitySnapshots(SimulationContext &context,
                                                 std::string_view reason) {
  auto &registry = context.registry();

  // Copy all live state before enqueueing; the writer never touches the registry.
  struct PatchSnapshotValues {
    EcoPatchId id;
    PatchGrowthFactors sample;
  };
  struct CreaturePayloadValues {
    std::optional<ReproductionComponent> reproduction;
    std::optional<ActuationComponent> actuation;
    std::optional<FitnessComponent> fitness;
    std::optional<EcologicalFitnessLedgerComponent> ledger;
    std::optional<FeedingExperienceComponent> feeding_experience;
    std::optional<HydrationComponent> hydration;
    std::optional<EcologicalTraitComponent> ecology;
    std::optional<PatchStrategyTraitsComponent> patch_strategy;
    std::optional<EcologySignatureComponent> signature;
    std::optional<BrainOptionStateComponent> option_state;
    std::optional<PatchMemoryComponent> patch_memory;
    std::optional<PatchLifeHistoryComponent> life_history;
    std::optional<LineageComponent> lineage;
    std::optional<PatchSnapshotValues> patch;
    std::optional<BrainComponent> brain;
    std::optional<MorphologyComponent> morphology;
    std::optional<ImmunityComponent> immunity;
    std::optional<InfectionComponent> infection;
    std::optional<ImmuneMemoryComponent> immune_memory;
  };
  struct PlantPayloadValues {
    double seed_timer;
    double radius;
    std::uint8_t species_id;
    std::optional<PlantWaterComponent> water;
    std::optional<PlantSpeciesTraits> traits;
    std::optional<PatchSnapshotValues> patch;
    std::optional<PlantGenome> genome;
    double fruit_energy{0.0};
    std::uint8_t death_cause{0};
  };
  struct SnapshotRow {
    std::uint32_t entity_id;
    bool plant;
    genetics::GenomeId genome_id;
    std::uint32_t species_id;
    Vec3 position;
    Vec3 velocity;
    double energy;
    double age;
    std::uint32_t stage;
    bool alive;
    std::variant<CreaturePayloadValues, PlantPayloadValues> payload;
  };
  const auto creature_payload = [](const CreaturePayloadValues& data, std::uint64_t tick) {
    const auto& reproduction = data.reproduction;
    const auto& actuation = data.actuation;
    const auto& fitness = data.fitness;
    const auto& ledger = data.ledger;
    const auto& feeding_experience = data.feeding_experience;
    Json payload;
    const auto& infection = data.infection;
    payload["disease"] = {
        {"infected", infection.has_value()},
        {"load", infection ? infection->load : 0.0},
        {"antigen", infection ? infection->strain.antigen : 0U},
        {"virulence", infection ? infection->strain.virulence : 0.0F},
        {"transmissibility", infection ? infection->strain.transmissibility : 0.0F},
        {"lineage", infection ? infection->strain.lineage : 0ULL},
        {"generation", infection ? infection->strain.generation : 0ULL},
        {"time_infected", infection ? infection->time_infected : 0.0},
        {"memory_count", data.immune_memory ? data.immune_memory->count : 0U},
        {"investment", data.immunity ? data.immunity->investment : 0.0F},
        {"receptors", data.immunity ? data.immunity->receptors : std::array<std::uint32_t, 2>{}},
    };
    if (reproduction.has_value()) {
      payload["repro_timer"] = reproduction->timer;
      payload["repro_threshold"] = reproduction->energy_threshold;
      if (reproduction->reserve_horizon_s >= 0.0) {
        payload["reserve_horizon_s"] = reproduction->reserve_horizon_s;
      }
    }
    if (actuation.has_value()) {
      payload["eat"] = actuation->eat;
      payload["attack"] = actuation->attack;
      payload["impulse_x"] = actuation->impulse_x;
      payload["impulse_z"] = actuation->impulse_z;
    }
    if (fitness.has_value()) {
      payload["offspring_count"] = fitness->offspring_count;
    }
    if (const auto& hydration = data.hydration) {
      payload["hydration"] = {
          {"water", hydration->water},
          {"max_water", hydration->max_water},
          {"fraction",
           hydration->water / std::max(1.0, hydration->max_water)},
          {"dry_time", hydration->dry_time},
          {"time_since_drink", hydration->time_since_drink},
          {"last_drink_amount", hydration->last_drink_amount},
          {"dehydrated", hydration->dehydrated},
          {"last_water_zone", hydration->last_water_zone},
      };
    }
    if (const auto& ecology = data.ecology) {
      payload["ecology_traits"] = {
          {"reach", ecology->reach},
          {"bite_force", ecology->bite_force},
          {"gut_efficiency", ecology->gut_efficiency},
          {"detox_capacity", ecology->detox_capacity},
          {"armor", ecology->armor},
          {"water_mobility", ecology->water_mobility},
          {"movement_efficiency", ecology->movement_efficiency},
          {"sensory_acuity", ecology->sensory_acuity},
          {"niche_width", ecology->niche_width},
          {"resource_specialization", ecology->resource_specialization},
          {"danger_memory_sensitivity", ecology->danger_memory_sensitivity},
          {"grazing_memory_avoidance", ecology->grazing_memory_avoidance},
          {"corpse_nutrient_attraction", ecology->corpse_nutrient_attraction},
          {"traffic_following_bias", ecology->traffic_following_bias},
          {"memory_gradient_following", ecology->memory_gradient_following},
          {"exploration_when_memory_flat",
           ecology->exploration_when_memory_flat},
      };
    }
    if (const auto& patch_strategy = data.patch_strategy) {
      payload["patch_strategy_traits"] = {
          {"patch_memory_sensitivity", patch_strategy->patch_memory_sensitivity},
          {"grazing_avoidance_bias", patch_strategy->grazing_avoidance_bias},
          {"corpse_bloom_attraction", patch_strategy->corpse_bloom_attraction},
          {"danger_avoidance_bias", patch_strategy->danger_avoidance_bias},
          {"traffic_following_bias", patch_strategy->traffic_following_bias},
          {"recovery_gradient_sensitivity", patch_strategy->recovery_gradient_sensitivity},
          {"resource_selectivity", patch_strategy->resource_selectivity},
          {"juvenile_resource_need", patch_strategy->juvenile_resource_need},
          {"offspring_investment_bias", patch_strategy->offspring_investment_bias},
      };
    }
    if (const auto& signature = data.signature) {
      const double event_count = static_cast<double>(
          std::max<std::uint32_t>(1, signature->feeding_events));
      payload["ecology_signature"] = {
          {"grass_energy", signature->grass_energy},
          {"toxic_energy", signature->toxic_energy},
          {"hard_plant_energy", signature->hard_plant_energy},
          {"shoreline_energy", signature->shoreline_energy},
          {"aquatic_energy", signature->aquatic_energy},
          {"toxin_damage_taken", signature->toxin_damage_taken},
          {"thorn_damage_taken", signature->thorn_damage_taken},
          {"time_drinking", signature->time_drinking},
          {"time_dehydrated", signature->time_dehydrated},
          {"time_in_drinkable_water", signature->time_in_drinkable_water},
          {"mean_competition",
           signature->local_competition_accum / event_count},
          {"mean_access", signature->feeding_access_accum / event_count},
          {"feeding_events", signature->feeding_events},
      };
    }
    // Open-endedness telemetry (tools/oee): diet from realised energy and
    // structural complexity of brain and body, per snapshot.
    if (ledger.has_value()) {
      payload["diet"] = {
          {"plant_energy", std::accumulate(ledger->net_resource_energy.begin(),
                                           ledger->net_resource_energy.end(), 0.0)},
          {"prey_energy", ledger->prey_energy_gained},
      };
      // Predation funnel (cumulative); only on creatures that hunted or were hit.
      if (ledger->hunt_target_time > 0.0 || ledger->hits_taken > 0) {
        payload["predation"] = {
            {"target_s", ledger->hunt_target_time},
            {"reach_s", ledger->hunt_reach_time},
            {"intent_in_reach_s", ledger->hunt_intent_in_reach_time},
            {"hits", ledger->hunt_hits},
            {"kills", ledger->hunt_kills},
            {"kill_energy_offered", ledger->kill_energy_offered},
            {"kill_energy_retained", ledger->kill_energy_retained},
            {"hits_taken", ledger->hits_taken},
            {"damage_taken", ledger->predation_damage_taken},
        };
      }
    }
    if (data.brain.has_value() || data.morphology.has_value()) {
      payload["complexity"] = {
          {"brain_modules", data.brain ? data.brain->modules : 0U},
          {"brain_hidden_units", data.brain ? data.brain->hidden_units : 0U},
          {"brain_connections", data.brain ? data.brain->connections : 0U},
          {"body_segments", data.morphology ? static_cast<unsigned>(data.morphology->segment_count) : 0U},
          {"legs", data.morphology ? 2U * data.morphology->leg_pairs : 0U},
      };
    }
    if (ledger.has_value()) {
      const double event_count = static_cast<double>(
          std::max<std::uint32_t>(1, ledger->feeding_events));
      const double energy_return =
          std::accumulate(ledger->net_resource_energy.begin(),
                          ledger->net_resource_energy.end(), 0.0) +
          ledger->prey_energy_gained - ledger->movement_cost;
      const double damage_burden = ledger->toxin_damage +
                                   ledger->thorn_damage +
                                   ledger->predation_damage_taken;
      const auto dominant_it =
          std::max_element(ledger->net_resource_energy.begin(),
                           ledger->net_resource_energy.end());
      payload["selection"] = {
          {"dominant_resource_bucket",
           static_cast<int>(std::distance(ledger->net_resource_energy.begin(),
                                          dominant_it))},
          {"energy_return", energy_return},
          {"damage_burden", damage_burden},
          {"dehydration_time", ledger->dehydration_time},
          {"water_intake", ledger->water_intake},
          {"drink_events", ledger->drink_events},
          {"successful_feeds",
           feeding_experience.has_value()
               ? feeding_experience->successful_feeds
               : 0U},
          {"recent_successful_feeds_500",
           feeding_experience.has_value()
               ? feeding_experience->recent_successful_feeds(
                     tick, 500)
               : 0U},
          {"mean_competition", ledger->competition_integral / event_count},
          {"matured_offspring", ledger->matured_offspring},
      };
    }
    if (const auto& option_state = data.option_state) {
      payload["brain_options"] = {
          {"current_option", static_cast<int>(option_state->current)},
          {"age_s", option_state->age_s},
          {"strength", option_state->strength},
          {"forage_here", option_state->forage_here},
          {"leave_patch", option_state->leave_patch},
          {"travel_to_memory", option_state->travel_to_memory},
          {"avoid_danger", option_state->avoid_danger},
          {"explore", option_state->explore},
      };
    }
    if (const auto& patch_memory = data.patch_memory) {
      Json slots = Json::array();
      std::uint32_t total_visits = 0;
      auto patch_entropy = [&](std::uint64_t window_ticks) {
        double total = 0.0;
        std::array<double, PatchMemoryComponent::kSlotCount> weights{};
        for (std::size_t i = 0; i < patch_memory->slots.size(); ++i) {
          const auto &slot = patch_memory->slots[i];
          if (slot.patch_id == PlantComponent::kNoPatch ||
              slot.visit_count == 0 ||
              tick < slot.last_visit_tick ||
              tick - slot.last_visit_tick > window_ticks) {
            continue;
          }
          weights[i] = std::max(0.0, slot.last_energy_gain) +
                       static_cast<double>(slot.visit_count) * 1e-3;
          total += weights[i];
        }
        if (total <= 1e-12) {
          return 0.0;
        }
        double entropy = 0.0;
        std::size_t active = 0;
        for (const double weight : weights) {
          if (weight <= 0.0) {
            continue;
          }
          ++active;
          const double p = weight / total;
          entropy -= p * std::log(p);
        }
        return active > 1 ? entropy / std::log(static_cast<double>(active)) : 0.0;
      };
      std::uint32_t dominant_patch_id = PlantComponent::kNoPatch;
      double dominant_patch_weight = -1.0;
      std::uint32_t depleted_revisits = 0;
      std::uint32_t recovered_revisits = 0;
      std::uint32_t danger_entries = 0;
      std::uint32_t active_slots = 0;
      for (const auto &slot : patch_memory->slots) {
        if (slot.patch_id == PlantComponent::kNoPatch ||
            slot.visit_count == 0) {
          continue;
        }
        ++active_slots;
        total_visits += slot.visit_count;
        const double slot_weight = std::max(0.0, slot.last_energy_gain) +
                                   static_cast<double>(slot.visit_count) * 1e-3;
        if (slot_weight > dominant_patch_weight) {
          dominant_patch_weight = slot_weight;
          dominant_patch_id = slot.patch_id;
        }
        depleted_revisits += slot.last_grazing_level > 0.65 ? 1U : 0U;
        recovered_revisits +=
            (slot.last_grazing_level < 0.25 && slot.last_energy_gain > 0.0)
                ? 1U
                : 0U;
        danger_entries += slot.last_hazard_damage > 0.05 ? 1U : 0U;
        slots.push_back({
            {"patch_id", slot.patch_id},
            {"last_visit_tick", slot.last_visit_tick},
            {"last_feed_rate", slot.last_feed_rate},
            {"last_hazard_damage", slot.last_hazard_damage},
            {"last_grazing_level", slot.last_grazing_level},
            {"last_energy_gain", slot.last_energy_gain},
            {"visit_count", slot.visit_count},
        });
      }
      payload["patch_memory"] = {
          {"current_patch_id", patch_memory->current_patch_id},
          {"previous_patch_id", patch_memory->previous_patch_id},
          {"current_patch_entry_tick",
           patch_memory->current_patch_entry_tick},
          {"last_patch_switch_tick", patch_memory->last_patch_switch_tick},
          {"total_visits", total_visits},
          {"slots", slots},
      };
      const double denom = static_cast<double>(std::max<std::uint32_t>(1, active_slots));
      payload["patch_window_metrics"] = {
          {"dominant_patch_id_window",
           dominant_patch_id == PlantComponent::kNoPatch ? 0 : dominant_patch_id},
          {"patch_use_entropy_300", patch_entropy(300)},
          {"patch_use_entropy_1800", patch_entropy(1800)},
          {"depleted_patch_revisit_rate",
           static_cast<double>(depleted_revisits) / denom},
          {"recovered_patch_revisit_rate",
           static_cast<double>(recovered_revisits) / denom},
          {"danger_patch_entry_rate", static_cast<double>(danger_entries) / denom},
      };
    }
    if (data.patch) {
      const auto patch_id = data.patch->id;
      const auto& sample = data.patch->sample;
      payload["patch_ecology"] = {
          {"current_patch_id", patch_id == kInvalidEcoPatchId ? 0 : patch_id},
          {"patch_stage", static_cast<std::uint8_t>(sample.stage)},
          {"patch_food_density", sample.total_biomass},
          {"patch_grazing", sample.grazing_short + sample.grazing_long},
          {"patch_danger", sample.danger},
          {"patch_corpse_nutrients", sample.corpse_nutrients},
          {"patch_moisture", sample.moisture},
      };
      payload["patch_window_metrics"]["corpse_bloom_entry_rate"] =
          sample.corpse_nutrients > 0.20 ? 1.0 : 0.0;
    }
    if (ledger.has_value()) {
      auto resource_entropy = [&]() {
        double total = 0.0;
        for (const double value : ledger->net_resource_energy) {
          total += std::max(0.0, value);
        }
        if (total <= 1e-12) {
          return 0.0;
        }
        double entropy = 0.0;
        std::size_t active = 0;
        for (const double value : ledger->net_resource_energy) {
          const double weight = std::max(0.0, value);
          if (weight <= 0.0) {
            continue;
          }
          ++active;
          const double p = weight / total;
          entropy -= p * std::log(p);
        }
        return active > 1 ? entropy / std::log(static_cast<double>(active)) : 0.0;
      };
      const double food_gain =
          std::accumulate(ledger->net_resource_energy.begin(),
                          ledger->net_resource_energy.end(), 0.0) +
          ledger->prey_energy_gained;
      const double movement_cost = std::max(0.0, ledger->movement_cost);
      payload["patch_window_metrics"]["resource_use_entropy_300"] = resource_entropy();
      payload["patch_window_metrics"]["resource_use_entropy_1800"] = resource_entropy();
      payload["patch_window_metrics"]["food_gain_per_meter_300"] =
          food_gain / std::max(1e-6, movement_cost);
      payload["patch_window_metrics"]["movement_cost_per_food_300"] =
          movement_cost / std::max(1e-6, food_gain);
      payload["patch_window_metrics"]["mature_offspring_count"] =
          ledger->matured_offspring;
    }
    if (const auto& life_history = data.life_history) {
      payload["patch_life_history"] = {
          {"birth_patch_id", life_history->birth_patch_id},
          {"birth_patch_stage", life_history->birth_patch_stage},
          {"birth_patch_food_density", life_history->birth_patch_food_density},
          {"birth_patch_grazing", life_history->birth_patch_grazing},
          {"birth_patch_danger", life_history->birth_patch_danger},
          {"offspring_investment_energy", life_history->offspring_investment_energy},
          {"offspring_survived_to_maturity", life_history->survived_to_maturity},
          {"age_at_maturity", life_history->age_at_maturity},
          {"energy_at_maturity", life_history->energy_at_maturity},
      };
    }
    if (const auto& lineage = data.lineage) {
      payload["lineage"] = {
          {"lineage_id", lineage->lineage_id},
          {"founder_lineage", lineage->founder_lineage},
          {"parent_lineage_a", lineage->parent_lineage_a},
          {"parent_lineage_b", lineage->parent_lineage_b},
          {"generation", lineage->generation},
      };
    }

    return payload;
  };
  const auto plant_payload = [](const PlantPayloadValues& data) {
    Json payload{{"seed_timer", data.seed_timer}, {"radius", data.radius}};
    if (data.patch) {
      const auto patch_id = data.patch->id;
      const auto& sample = data.patch->sample;
      payload["patch_ecology"] = {
          {"patch_id", patch_id == kInvalidEcoPatchId ? 0 : patch_id},
          {"resource_guild", static_cast<std::uint8_t>(data.species_id % kEcoPatchGuildCount)},
          {"patch_stage", static_cast<std::uint8_t>(sample.stage)},
          {"patch_grazing_short", sample.grazing_short},
          {"patch_grazing_long", sample.grazing_long},
          {"patch_moisture", sample.moisture},
          {"patch_nutrient_fast", sample.nutrient_fast},
          {"patch_corpse", sample.corpse_nutrients},
          {"local_biomass_same_guild", sample.guild_biomass},
          {"local_biomass_total", sample.total_biomass},
      };
    }
    if (const auto& water = data.water) {
      payload["plant_water"] = {
          {"availability", water->availability},
          {"stress", water->stress},
          {"growth_multiplier", water->growth_multiplier},
          {"drought_time", water->drought_time},
          {"water_zone", water->water_zone},
      };
    }
    if (data.traits) {
      const auto& traits = *data.traits;
      payload["traits"] = {
          {"energy_density", traits.energy_density},
          {"digestibility", traits.digestibility},
          {"hardness", traits.hardness},
          {"toxicity", traits.toxicity},
          {"height", traits.height},
          {"water_affinity", traits.water_affinity},
          {"handling_time", traits.handling_time},
          {"thorn_damage", traits.thorn_damage},
          {"regrowth_efficiency", traits.regrowth_efficiency},
      };
    }
    payload["death_cause"] = data.death_cause;  // 0 living, 1 depletion, 2 drought.
    if (data.genome) {
      const auto& g = *data.genome;
      payload["genome"] = {
          {"lineage", g.lineage},
          {"generation", g.generation},
          {"seed_provision", g.seed_provision},
          {"fruit_investment", g.fruit_investment},
          {"seed_coat", g.seed_coat},
          {"fruit_energy", data.fruit_energy},
      };
    }

    return payload;
  };
  const auto copy_component = [&registry]<typename T>(entt::entity entity) -> std::optional<T> {
    if (const auto* value = registry.try_get<T>(entity)) {
      return *value;
    }
    return std::nullopt;
  };
  const auto copy_patch = [&context](const Vec3& position, std::uint8_t species_id)
      -> std::optional<PatchSnapshotValues> {
    if (const auto* grid = context.world().eco_patch_grid(); grid != nullptr && grid->enabled()) {
      const auto id = grid->patch_at(position);
      return PatchSnapshotValues{id, grid->sample(id, species_id)};
    }
    return std::nullopt;
  };
  std::vector<SnapshotRow> rows;
  rows.reserve(registry.view<MetabolismComponent>().size());
  {
    auto creature_view =
        registry.view<TransformComponent, MetabolismComponent>();
    for (auto entity : creature_view) {
      const auto &transform = creature_view.get<TransformComponent>(entity);
      const auto &metabolism = creature_view.get<MetabolismComponent>(entity);
      const auto *kinematics = registry.try_get<KinematicsComponent>(entity);
      const auto *genome = registry.try_get<GenomeHandleComponent>(entity);
      const auto *lifecycle = registry.try_get<LifecycleComponent>(entity);
      CreaturePayloadValues payload{
          copy_component.operator()<ReproductionComponent>(entity),
          copy_component.operator()<ActuationComponent>(entity),
          copy_component.operator()<FitnessComponent>(entity),
          copy_component.operator()<EcologicalFitnessLedgerComponent>(entity),
          copy_component.operator()<FeedingExperienceComponent>(entity),
          copy_component.operator()<HydrationComponent>(entity),
          copy_component.operator()<EcologicalTraitComponent>(entity),
          copy_component.operator()<PatchStrategyTraitsComponent>(entity),
          copy_component.operator()<EcologySignatureComponent>(entity),
          copy_component.operator()<BrainOptionStateComponent>(entity),
          copy_component.operator()<PatchMemoryComponent>(entity),
          copy_component.operator()<PatchLifeHistoryComponent>(entity),
          copy_component.operator()<LineageComponent>(entity),
          copy_patch(transform.position, 0),
          copy_component.operator()<BrainComponent>(entity),
          copy_component.operator()<MorphologyComponent>(entity),
          copy_component.operator()<ImmunityComponent>(entity),
          copy_component.operator()<InfectionComponent>(entity),
          copy_component.operator()<ImmuneMemoryComponent>(entity)};
      // Species from the live species index (was a literal 0, so every creature
      // snapshot reported one species and snapshot-based diversity read zero).
      const auto* species_index = context.world().species_index_system();
      const SpeciesId species =
          (genome != nullptr && species_index != nullptr) ? species_index->get_species(genome->id) : 0;
      rows.push_back(SnapshotRow{
          EntityId(entity), false, genome != nullptr ? genome->id : 0, species,
          transform.position,
          kinematics != nullptr ? kinematics->linear_velocity : Vec3{0.0, 0.0, 0.0},
          metabolism.energy, lifecycle != nullptr ? lifecycle->age : metabolism.age,
          lifecycle != nullptr ? lifecycle->stage_index : 0U,
          metabolism.energy > 0.0, std::move(payload)});
    }

    auto plant_view = registry.view<TransformComponent, PlantComponent>();
    for (auto entity : plant_view) {
      if (config_.profile != TelemetryProfile::Forensic &&
          !ShouldCaptureSample(config_.plant_snapshot_sample_rate,
                               EntityId(entity))) {
        continue;
      }

      const auto &transform = plant_view.get<TransformComponent>(entity);
      const auto &plant = plant_view.get<PlantComponent>(entity);
      PlantPayloadValues payload{
          plant.seed_timer, plant.radius, plant.species_id,
          copy_component.operator()<PlantWaterComponent>(entity), std::nullopt,
          copy_patch(transform.position, plant.species_id)};
      if (const auto* species = context.world().plant_species_registry()) {
        payload.traits = plant_ecology_traits(registry, entity, species->get(plant.species_id));
      }
      payload.genome = copy_component.operator()<PlantGenome>(entity);
      payload.death_cause = plant.death_cause;
      if (const auto* own = registry.try_get<PlantTraitsComponent>(entity)) {
        payload.fruit_energy = own->fruit_energy;
      }
      rows.push_back(SnapshotRow{
          EntityId(entity), true, 0, plant.species_id, transform.position,
          Vec3{0.0, 0.0, 0.0}, plant.energy, plant.age_seconds, 0, plant.alive, std::move(payload)});
    }
  }
  if (rows.empty()) {
    return;
  }
  if (!impl_->enqueue([tick = context.tick_count(), reason = std::string(reason),
                       rows = std::move(rows), creature_payload, plant_payload](Impl& impl) {
    for (const auto& row : rows) {
      auto *stmt = impl.insert_snapshot.get();
      sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
      sqlite3_bind_int64(stmt, 2, row.entity_id);
      BindText(stmt, 3, row.plant ? "plant" : "creature");
      sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(row.genome_id));
      sqlite3_bind_int64(stmt, 5, row.species_id);
      BindReal(stmt, 6, row.position.x);
      BindReal(stmt, 7, row.position.y);
      BindReal(stmt, 8, row.position.z);
      BindReal(stmt, 9, row.velocity.x);
      BindReal(stmt, 10, row.velocity.y);
      BindReal(stmt, 11, row.velocity.z);
      BindReal(stmt, 12, row.energy);
      BindReal(stmt, 13, row.age);
      sqlite3_bind_int64(stmt, 14, row.stage);
      sqlite3_bind_int(stmt, 15, BoolInt(row.alive));
      BindText(stmt, 16, reason);
      // Construct one JSON tree at a time, after all live-state reads have ended.
      const Json payload = row.plant
          ? plant_payload(std::get<PlantPayloadValues>(row.payload))
          : creature_payload(std::get<CreaturePayloadValues>(row.payload), tick);
      BindText(stmt, 17, payload.dump());
      impl.insert_snapshot.step("insert entity snapshot");
      ++impl.buffered_writes;
    }
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::DetectAnomalies(SimulationContext &context) {
  const double wall_ms = TotalFrameMs(context.telemetry());
  const std::size_t creatures = ComputeEnergyStats(context.registry()).count;

  auto emit_anomaly = [&](std::string_view code, std::string_view message,
                          const Json &payload) {
    const std::string payload_json = payload.dump();
    if (!impl_->enqueue([tick = context.tick_count(), code = std::string(code),
                         message = std::string(message), payload_json](Impl& impl) {
      auto *stmt = impl.insert_anomaly.get();
      sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
      BindText(stmt, 2, "warn");
      BindText(stmt, 3, code);
      BindText(stmt, 4, message);
      BindText(stmt, 5, payload_json);
      impl.insert_anomaly.step("insert anomaly");
      ++impl.buffered_writes;
    }, config_.max_buffered_events)) {
      ++events_dropped_total_;
    }
    record_event(TelemetryEventType::ANOMALY, context.tick_count(),
                 context.simulation_time(), 0, 0, 0, 0, "warn", payload_json);
    force_snapshot(std::string(code));
  };

  if (recent_tick_wall_ms_.size() >= 30) {
    std::vector<double> sorted = recent_tick_wall_ms_;
    std::sort(sorted.begin(), sorted.end());
    const double median = sorted[sorted.size() / 2];
    const double absolute_threshold_ms =
        config_.profile == TelemetryProfile::Forensic ? 10.0 : 25.0;
    if (median > 0.0 && wall_ms > median * 10.0 &&
        wall_ms > absolute_threshold_ms) {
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
      emit_anomaly(
          "population_drop",
          "population dropped by more than 50 percent over recent window",
          Json{{"old_population", old}, {"current_population", creatures}});
    }
  }
  recent_populations_.push_back(creatures);
  if (recent_populations_.size() > 10) {
    recent_populations_.erase(recent_populations_.begin());
  }
}

void TelemetrySystem::HandleError(std::string_view operation,
                                  std::string_view message) {
  if (config_.fail_on_db_error) {
    throw std::runtime_error(std::string(operation) + ": " +
                             std::string(message));
  }
  spdlog::warn("[TelemetrySystem] {} failed: {}", operation, message);
}

bool TelemetrySystem::ShouldCaptureSample(
    double rate, std::uint32_t entity_id) const noexcept {
  if (rate >= 1.0) {
    return true;
  }
  if (rate <= 0.0) {
    return false;
  }
  const std::uint32_t bucket =
      static_cast<std::uint32_t>(std::max(1.0, 1.0 / rate));
  return ((entity_id + static_cast<std::uint32_t>(tick_counter_)) % bucket) ==
         0;
}

} // namespace evolution::sim
