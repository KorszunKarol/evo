#include "telemetry_internal.h"

namespace evolution::sim {

namespace {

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

}  // namespace

void TelemetrySystem::Impl::open(const std::filesystem::path &path) {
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
  std::string schema_sql = "INSERT OR REPLACE INTO meta(key, value) VALUES ('schema_version', '";
  schema_sql += std::to_string(TELEMETRY_SCHEMA_VERSION);
  schema_sql += "');";
  exec(schema_sql.c_str());
  prepare_statements();
  begin();
  start_writer();
}

void TelemetrySystem::Impl::prepare_statements() {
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

} // namespace evolution::sim
