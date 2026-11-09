#include <chrono>
#include <cmath>
#include "evolution/sim/components/disease.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>

#include <gtest/gtest.h>
#include <sqlite3.h>

#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/telemetry_system.h"

namespace {

std::filesystem::path make_temp_dir() {
  const auto base = std::filesystem::temp_directory_path();
  const auto unique = std::to_string(
      std::chrono::steady_clock::now().time_since_epoch().count());
  return base / ("telemetry_test_" + unique);
}

class SqliteDb {
public:
  explicit SqliteDb(const std::filesystem::path &path) {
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

  [[nodiscard]] sqlite3_int64 scalar_int(const char *sql) const {
    sqlite3_stmt *stmt = nullptr;
    sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    sqlite3_int64 value = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
      value = sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return value;
  }

  [[nodiscard]] double scalar_real(const char *sql) const {
    sqlite3_stmt *stmt = nullptr;
    sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    double value = 0.0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
      value = sqlite3_column_double(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return value;
  }

  [[nodiscard]] std::string scalar_text(const char *sql) const {
    sqlite3_stmt *stmt = nullptr;
    sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    std::string value;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
      const auto *text = sqlite3_column_text(stmt, 0);
      if (text != nullptr) {
        value = reinterpret_cast<const char *>(text);
      }
    }
    sqlite3_finalize(stmt);
    return value;
  }

private:
  sqlite3 *db_{nullptr};
};

} // namespace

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
  EXPECT_EQ(
      db.scalar_int("SELECT COUNT(*) FROM events WHERE type='entity_spawn';"),
      1);
  EXPECT_EQ(db.scalar_int(
                "SELECT COUNT(*) FROM pragma_table_info('reproduction_funnel') "
                "WHERE name='blocked_feeding';"),
            1);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, WritesUnsampledEnergyAccountingRows) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "energy_accounting";
  config.profile = evolution::sim::TelemetryProfile::Lean;
  evolution::sim::TelemetrySystem telemetry(config);

  entt::registry registry;
  evolution::sim::SimulationWorld world(registry);
  world.energy_economy().begin_tick(
      0, evolution::sim::EnergyStockSnapshot{.creature_metabolic = 10.0});
  world.energy_economy().record_storage_effect(
      evolution::sim::EnergyFlowKind::MetabolicDissipation, -1.0);
  world.energy_economy().record_storage_effect(
      evolution::sim::EnergyFlowKind::DigestionDissipation, -0.25);
  world.energy_economy().record_primary_production(2.0, 0.04);
  world.energy_economy().record_consumer_demand(3.0);
  world.energy_economy().set_edible_biomass_local_demand_ratio(7.0);
  world.energy_economy().record_assimilation(0.5, 0.01);
  world.energy_economy().record_reproductive_investment(0.25);
  world.energy_economy().finalize_tick(
      evolution::sim::EnergyStockSnapshot{.creature_metabolic = 8.75});

  evolution::sim::SimulationContext context(
      registry, 1.0 / 60.0, 0.0, 0,
      evolution::sim::FramePhase::Accounting, nullptr, &world);
  telemetry.tick(context);
  // Reusing live accounting storage must not alter the queued completed row.
  world.energy_economy().begin_tick(
      1, evolution::sim::EnergyStockSnapshot{.creature_metabolic = 100.0});
  telemetry.flush();

  const SqliteDb db(temp_dir / "energy_accounting" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM energy_accounting;"), 1);
  EXPECT_EQ(db.scalar_text("SELECT mode FROM energy_accounting LIMIT 1;"),
            "v2_active");
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT metabolic_dissipation FROM energy_accounting LIMIT 1;"),
      -1.0);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT digestion_dissipation FROM energy_accounting LIMIT 1;"),
      -0.25);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT closure_error FROM energy_accounting LIMIT 1;"),
      0.0);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT demand_primary_production_ratio FROM energy_accounting LIMIT 1;"),
      1.5);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT assimilation_expenditure_ratio FROM energy_accounting LIMIT 1;"),
      0.5);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT reproductive_investment_net_intake_ratio FROM energy_accounting LIMIT 1;"),
      0.5);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT edible_biomass_local_demand_ratio FROM energy_accounting LIMIT 1;"),
      7.0);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT nutrient_uptake_return_ratio FROM energy_accounting LIMIT 1;"),
      4.0);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT nitrogen_closure_error FROM energy_accounting LIMIT 1;"),
      0.0);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, ReproductionFunnelUsesSameTickPublishedReadiness) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "reproduction_readiness";
  config.profile = evolution::sim::TelemetryProfile::Lean;
  evolution::sim::TelemetrySystem telemetry(config);

  entt::registry registry;
  const entt::entity creature = registry.create();
  registry.emplace<evolution::sim::ReproductionComponent>(
      creature,
      evolution::sim::ReproductionComponent{.energy_threshold = 1.0e12});
  registry.emplace<evolution::sim::MetabolismComponent>(
      creature, evolution::sim::MetabolismComponent{.energy = 1.0});
  registry.emplace<evolution::sim::ReproductionReadinessComponent>(
      creature,
      evolution::sim::ReproductionReadinessComponent{
          .evaluation_tick = 41,
          .required_energy = 80.0,
          .available_energy = 80.0,
          .lifecycle_allowed = true,
          .density_allowed = true,
          .timer_ready = true,
          .energy_ready = true,
          .feeding_ready = true,
          .ready = true,
      });

  evolution::sim::SimulationWorld world(registry);
  evolution::sim::SimulationContext context(
      registry, 1.0 / 60.0, 41.0 / 60.0, 41,
      evolution::sim::FramePhase::Accounting, nullptr, &world);
  telemetry.tick(context);
  telemetry.flush();

  const SqliteDb db(temp_dir / "reproduction_readiness" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT adults FROM reproduction_funnel WHERE tick=41;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT energy_ok FROM reproduction_funnel WHERE tick=41;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT timer_ok FROM reproduction_funnel WHERE tick=41;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT ready FROM reproduction_funnel WHERE tick=41;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT blocked_energy FROM reproduction_funnel WHERE tick=41;"), 0);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, BrainOutputIncludesPatchFoodGradientFields) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "brain_gradient";
  config.profile = evolution::sim::TelemetryProfile::Forensic;
  evolution::sim::TelemetrySystem telemetry(config);

  evolution::sim::BrainOutputData data{};
  data.entity_id = 7;
  data.genome_id = 42;
  data.brain_kind = 2;
  data.module_count = 3;
  data.impulse_x = 1.0f;
  data.eat = true;
  data.eat_source = static_cast<std::uint8_t>(
      evolution::sim::ActionSource::Brain);
  data.move_source =
      static_cast<std::uint8_t>(evolution::sim::ActionSource::MotorBlend);
  data.patch_food_gradient_bearing_rel = 0.25f;
  data.patch_food_gradient_strength = 0.75f;
  data.patch_food_gradient_improvement = 0.20f;
  data.patch_food_gradient_dist_norm = 0.40f;
  data.patch_food_gradient_bearing_error = 0.10f;
  data.patch_food_gradient_aligned = true;
  telemetry.emit_brain_output(0.5, data);
  data = {};
  telemetry.flush();

  const SqliteDb db(temp_dir / "brain_gradient" / "telemetry.sqlite");
  EXPECT_EQ(
      db.scalar_int("SELECT COUNT(*) FROM events WHERE type='brain_output';"),
      1);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT json_extract(payload_json, '$.patch_food_gradient_strength') "
                     "FROM events WHERE type='brain_output' LIMIT 1;"),
      0.75);
  EXPECT_NEAR(
      db.scalar_real("SELECT json_extract(payload_json, '$.patch_food_gradient_improvement') "
                     "FROM events WHERE type='brain_output' LIMIT 1;"),
      0.20,
      1e-6);
  EXPECT_EQ(
      db.scalar_int("SELECT json_extract(payload_json, '$.patch_food_gradient_aligned') "
                    "FROM events WHERE type='brain_output' LIMIT 1;"),
      1);
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM pragma_table_info('brain_traces') "
                          "WHERE name='eat_source';"),
            1);
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM pragma_table_info('brain_traces') "
                          "WHERE name='move_source';"),
            1);
  EXPECT_EQ(db.scalar_int("SELECT eat_source FROM brain_traces LIMIT 1;"),
            static_cast<int>(evolution::sim::ActionSource::Brain));
  EXPECT_EQ(db.scalar_int("SELECT move_source FROM brain_traces LIMIT 1;"),
            static_cast<int>(evolution::sim::ActionSource::MotorBlend));
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.eat_source') "
                          "FROM events WHERE type='brain_output' LIMIT 1;"),
            static_cast<int>(evolution::sim::ActionSource::Brain));
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.brain_kind') "
                          "FROM brain_traces LIMIT 1;"),
            2);
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.module_count') "
                          "FROM brain_traces LIMIT 1;"),
            3);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, WritesResolvedScenarioProvenance) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::ScenarioRequest request{};
  request.scenario_name = "water_food_tradeoff";
  evolution::sim::ResolvedScenario resolved = evolution::sim::resolve_scenario(request);
  resolved.scenario.telemetry.output_dir = temp_dir;
  resolved.scenario.telemetry.run_id = "resolved_run";
  resolved.provenance.json = evolution::sim::scenario_provenance_json(resolved.scenario, resolved.provenance);
  resolved.scenario.telemetry.resolved_scenario_json = resolved.provenance.json;

  evolution::sim::TelemetrySystem telemetry(resolved.scenario.telemetry);
  telemetry.flush();

  const auto db_path = temp_dir / "resolved_run" / "telemetry.sqlite";
  const auto json_path = temp_dir / "resolved_run" / "resolved_scenario.json";
  ASSERT_TRUE(std::filesystem::exists(db_path));
  ASSERT_TRUE(std::filesystem::exists(json_path));

  const SqliteDb db(db_path);
  const std::string scenario_json = db.scalar_text("SELECT scenario_json FROM runs WHERE run_id='resolved_run';");
  EXPECT_NE(scenario_json.find("\"scenario_name\":\"water_food_tradeoff\""), std::string::npos);
  EXPECT_NE(scenario_json.find("\"seeds\""), std::string::npos);
  EXPECT_NE(scenario_json.find("\"profile\""), std::string::npos);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, WritesTickMetricsSystemTimingsAndSnapshots) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "tick_run";
  config.profile = evolution::sim::TelemetryProfile::Forensic;
  config.entity_snapshot_interval_ticks = 1;
  config.brain_trace_sample_rate = 1.0;
  config.movement_trace_sample_rate = 1.0;
  evolution::sim::TelemetrySystem telemetry(config);

  entt::registry registry;
  const entt::entity creature = registry.create();
  registry.emplace<evolution::sim::TransformComponent>(
      creature,
      evolution::sim::TransformComponent{.position = {1.0, 2.0, 3.0}});
  registry.emplace<evolution::sim::KinematicsComponent>(
      creature,
      evolution::sim::KinematicsComponent{.linear_velocity = {0.5, 0.0, 0.25}});
  registry.emplace<evolution::sim::MetabolismComponent>(creature);
  registry.emplace<evolution::sim::GenomeHandleComponent>(
      creature, evolution::sim::GenomeHandleComponent{.id = 99});
  auto& memory = registry.emplace<evolution::sim::PatchMemoryComponent>(creature);
  memory.current_patch_id = 17;
  memory.slots[0].patch_id = 17;
  memory.slots[0].visit_count = 3;
  memory.slots[0].last_energy_gain = 4.5;
  auto& experience = registry.emplace<evolution::sim::FeedingExperienceComponent>(creature);
  experience.record_successful_feed(0);
  registry.emplace<evolution::sim::EcologicalFitnessLedgerComponent>(creature);
  const entt::entity plant = registry.create();
  registry.emplace<evolution::sim::TransformComponent>(
      plant, evolution::sim::TransformComponent{.position = {2.0, 0.0, 4.0}});
  evolution::sim::PlantComponent plant_component{};
  plant_component.patch_id = 2;
  plant_component.energy = 3.0;
  registry.emplace<evolution::sim::PlantComponent>(plant, plant_component);
  const entt::entity dormant_plant = registry.create();
  evolution::sim::PlantComponent dormant_component{};
  dormant_component.patch_id = 2;
  dormant_component.alive = false;
  dormant_component.energy = 1.0;
  registry.emplace<evolution::sim::PlantComponent>(dormant_plant,
                                                   dormant_component);

  evolution::sim::JobSystem jobs(
      evolution::sim::JobSystemConfig{.worker_count = 1});
  jobs.parallel_for(4, 1, [](std::size_t) {});
  evolution::sim::SimulationContext context(
      registry, 1.0 / 60.0, 0.0, 0, evolution::sim::FramePhase::Accounting,
      nullptr, nullptr, nullptr, &jobs);
  const evolution::sim::JobSystemStats brain_job_delta{
      .worker_count = 1,
      .parallel_for_jobs = 1,
      .parallel_for_chunks = 4,
      .parallel_for_items = 4,
      .main_thread_wait_ns = 1'000'000,
      .worker_busy_ns = 2'000'000,
      .worker_idle_ns = 0,
      .queue_depth_max = 4,
  };
  context.telemetry().record_system_timing(evolution::sim::FramePhase::Decide,
                                           "brain", 0.125, &brain_job_delta);
  context.telemetry().record_subphase_timing(evolution::sim::FramePhase::Physics,
                                             "feeding.telemetry_emit", 0.025);
  context.telemetry().kernel_timings.push_back(evolution::sim::KernelTimingSample{
      .kernel_name = "feeding.interaction", .worker_count = 4, .chunks = 8,
      .items = 64, .wall_ms = 2.0, .worker_busy_ms = 5.0, .caller_busy_ms = 1.0,
      .min_chunk_ms = 0.5, .max_chunk_ms = 1.0, .total_chunk_ms = 6.0});
  telemetry.tick(context);
  // The queued writer must own the old timing vectors after the frame resets.
  context.telemetry().clear();
  registry.clear();
  telemetry.flush();

  const SqliteDb db(temp_dir / "tick_run" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM ticks;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM kernel_metrics;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT chunks FROM kernel_metrics;"), 8);
  EXPECT_EQ(db.scalar_int("SELECT items FROM kernel_metrics;"), 64);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT worker_busy_ms FROM kernel_metrics;"), 5.0);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT caller_busy_ms FROM kernel_metrics;"), 1.0);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT max_chunk_ms FROM kernel_metrics;"), 1.0);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT total_chunk_ms FROM kernel_metrics;"), 6.0);
  EXPECT_DOUBLE_EQ(db.scalar_real(
      "SELECT duration_ms FROM system_timings WHERE system_name='feeding.telemetry_emit';"),
      0.025);
  EXPECT_EQ(db.scalar_int(
      "SELECT COUNT(*) FROM system_job_metrics WHERE system_name='feeding.telemetry_emit';"),
      0);
  EXPECT_EQ(
      db.scalar_int(
          "SELECT COUNT(*) FROM system_timings WHERE system_name='brain';"),
      1);
  EXPECT_EQ(
      db.scalar_int(
          "SELECT COUNT(*) FROM system_job_metrics WHERE system_name='brain';"),
      1);
  EXPECT_EQ(db.scalar_int("SELECT parallel_for_items FROM system_job_metrics "
                          "WHERE system_name='brain';"),
            4);
  EXPECT_EQ(db.scalar_int(
                "SELECT COUNT(*) FROM runtime_metrics WHERE worker_count=1;"),
            1);
  EXPECT_EQ(db.scalar_int(
                "SELECT COUNT(*) FROM entity_snapshots WHERE kind='creature';"),
            1);
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.patch_memory.current_patch_id') "
                          "FROM entity_snapshots WHERE kind='creature';"), 17);
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.patch_memory.total_visits') "
                          "FROM entity_snapshots WHERE kind='creature';"), 3);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT json_extract(payload_json, '$.patch_memory.slots[0].last_energy_gain') "
                                 "FROM entity_snapshots WHERE kind='creature';"), 4.5);
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.selection.recent_successful_feeds_500') "
                          "FROM entity_snapshots WHERE kind='creature';"), 1);
  EXPECT_EQ(
      db.scalar_int(
          "SELECT live_plants FROM plant_patch_summaries WHERE patch_id=2;"),
      1);
  EXPECT_EQ(
      db.scalar_int(
          "SELECT dormant_plants FROM plant_patch_summaries WHERE patch_id=2;"),
      1);
  EXPECT_DOUBLE_EQ(
      db.scalar_real(
          "SELECT total_energy FROM plant_patch_summaries WHERE patch_id=2;"),
      4.0);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, WritesBrainPredictionSamples) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "prediction_run";
  config.profile = evolution::sim::TelemetryProfile::Custom;
  config.event_mode = evolution::sim::TelemetryCaptureMode::Always;
  evolution::sim::TelemetrySystem telemetry(config);

  evolution::sim::BrainPredictionSampleData sample{};
  sample.entity_id = 11;
  sample.genome_id = 42;
  sample.species_id = 7;
  sample.patch_id = 3;
  sample.hidden_state_hash0 = 0.125f;
  sample.hidden_state_hash1 = -0.25f;
  sample.pred_food_gain_32 = 0.25f;
  sample.actual_food_gain_32 = 0.50f;
  sample.abs_error_sum = 1.25f;
  sample.squared_error_sum = 0.75f;
  sample.empowerment_estimate = 0.60f;
  sample.information_gain_proxy = 0.40f;
  sample.homeostatic_deviation = 0.20f;
  telemetry.emit_brain_prediction_sample(0.5, sample);
  telemetry.flush();

  const SqliteDb db(temp_dir / "prediction_run" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM brain_prediction_samples;"), 1);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT pred_food_gain_32 FROM brain_prediction_samples;"),
      0.25);
  EXPECT_DOUBLE_EQ(
      db.scalar_real(
          "SELECT hidden_state_hash0 FROM brain_prediction_samples;"),
      0.125);
  EXPECT_DOUBLE_EQ(
      db.scalar_real(
          "SELECT hidden_state_hash1 FROM brain_prediction_samples;"),
      -0.25);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT abs_error_sum FROM brain_prediction_samples;"),
      1.25);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, WritesBrainOptionEvents) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "option_run";
  config.profile = evolution::sim::TelemetryProfile::Custom;
  config.event_mode = evolution::sim::TelemetryCaptureMode::Always;
  evolution::sim::TelemetrySystem telemetry(config);

  evolution::sim::BrainOptionEventData event{};
  event.entity_id = 11;
  event.genome_id = 42;
  event.species_id = 7;
  event.old_option = 0;
  event.new_option = 2;
  event.option_age_s = 1.5f;
  event.option_strength = 0.75f;
  event.option_margin = 0.12f;
  event.patch_id = 3;
  event.energy_frac = 0.8f;
  event.hunger = 0.25f;
  event.local_grazing = 0.4f;
  event.local_danger = 0.1f;
  event.local_food_density = 0.6f;
  event.reason_code = 2;
  telemetry.emit_brain_option_event(0.5, event);
  telemetry.flush();

  const SqliteDb db(temp_dir / "option_run" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM brain_option_events;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT new_option FROM brain_option_events;"), 2);
  EXPECT_NEAR(db.scalar_real("SELECT option_margin FROM brain_option_events;"),
              0.12, 1e-6);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, WritesPatchMemoryEvents) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "patch_memory_run";
  config.profile = evolution::sim::TelemetryProfile::Custom;
  config.event_mode = evolution::sim::TelemetryCaptureMode::Always;
  evolution::sim::TelemetrySystem telemetry(config);

  evolution::sim::PatchMemoryEventData event{};
  event.entity_id = 11;
  event.genome_id = 42;
  event.species_id = 7;
  event.event_type = 2;
  event.slot_index = 3;
  event.patch_id = 99;
  event.old_expected_food = 0.2f;
  event.new_expected_food = 0.7f;
  event.old_expected_risk = 0.1f;
  event.new_expected_risk = 0.4f;
  event.visit_count = 5;
  event.time_since_last_visit = 240;
  event.food_gain_since_entry = 1.25f;
  event.hazard_since_entry = 0.05f;
  event.grazing_at_entry = 0.3f;
  event.grazing_at_exit = 0.6f;
  event.plant_density_at_entry = 0.8f;
  event.plant_density_at_exit = 0.5f;
  telemetry.emit_patch_memory_event(0.5, event);
  telemetry.flush();

  const SqliteDb db(temp_dir / "patch_memory_run" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM patch_memory_events;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT patch_id FROM patch_memory_events;"), 99);
  EXPECT_EQ(db.scalar_int("SELECT visit_count FROM patch_memory_events;"), 5);
  EXPECT_NEAR(
      db.scalar_real("SELECT new_expected_food FROM patch_memory_events;"), 0.7,
      1e-6);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, WritesPatchEcologySnapshotsEventsAndPayloadFields) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "patch_ecology_run";
  config.profile = evolution::sim::TelemetryProfile::Forensic;
  evolution::sim::TelemetrySystem telemetry(config);

  evolution::sim::PatchTelemetrySnapshot snapshot{};
  snapshot.tick = 12;
  snapshot.window_id = 4;
  snapshot.sim_time = 0.2;
  snapshot.patch_id = 3;
  snapshot.ix = 1;
  snapshot.iz = 2;
  snapshot.biome_id = 2;
  snapshot.water_zone = 1;
  snapshot.stage = evolution::sim::EcoPatchStage::CorpseBloom;
  snapshot.nutrient_fast = 1.25;
  snapshot.nutrient_slow = 0.75;
  snapshot.moisture = 0.8;
  snapshot.grazing_short = 0.4;
  snapshot.grazing_long = 0.2;
  snapshot.traffic = 0.1;
  snapshot.danger = 0.3;
  snapshot.corpse_nutrients = 2.5;
  snapshot.disturbance = 0.6;
  snapshot.total_biomass = 9.5;
  snapshot.plant_count = 11;
  snapshot.creature_density = 0.25;
  snapshot.recent_visits = 3.0;
  snapshot.carrying_capacity = 80.0;
  snapshot.recent_food_gain = 4.0;
  snapshot.recent_births = 2.0;
  snapshot.recent_deaths = 1.0;
  snapshot.version = 7;
  snapshot.biomass[0] = 5.0;
  snapshot.seed_bank[0] = 1.5;
  telemetry.record_patch_snapshot(snapshot);
  snapshot = {}; // The queued snapshot must own the original arrays and scalars.

  evolution::sim::PatchImpact impact{};
  impact.tick = 12;
  impact.patch_id = 3;
  impact.kind = evolution::sim::PatchImpactKind::Graze;
  impact.source_entity_id = 11;
  impact.source_stable_id = 42;
  impact.target_entity_id = 12;
  impact.target_stable_id = 84;
  impact.lineage_id = 9;
  impact.founder_lineage = 5;
  impact.generation = 3;
  impact.plant_species_id = 6;
  impact.resource_guild = 6;
  impact.amount_milli = 1500;
  impact.energy_milli = 2500;
  impact.pre_stage = evolution::sim::EcoPatchStage::GrassForb;
  impact.post_stage = evolution::sim::EcoPatchStage::DegradedOvergrazed;
  impact.pre_total_biomass = 11.0;
  impact.post_total_biomass = 9.5;
  impact.pre_grazing = 0.1;
  impact.post_grazing = 0.6;
  impact.pre_corpse = 0.2;
  impact.post_corpse = 0.25;
  telemetry.emit_patch_event(0.2, impact);
  impact = {};

  evolution::sim::FeedingEventData feeding{};
  feeding.actor_id = 7;
  feeding.target_id = 8;
  feeding.resource_guild = 6;
  feeding.pre_patch_total_biomass = 11.0;
  feeding.post_patch_total_biomass = 9.5;
  feeding.pre_patch_grazing_short = 0.1;
  feeding.pre_patch_grazing_long = 0.05;
  feeding.pre_patch_corpse = 0.2;
  feeding.pre_patch_danger = 0.3;
  feeding.eco_patch_id = 3;
  feeding.patch_stage = static_cast<std::uint8_t>(evolution::sim::EcoPatchStage::CorpseBloom);
  feeding.patch_total_biomass = 9.5;
  feeding.patch_grazing_short = 0.4;
  feeding.patch_grazing_long = 0.2;
  feeding.patch_corpse_nutrients = 2.5;
  feeding.patch_danger = 0.3;
  feeding.patch_moisture = 0.8;
  feeding.energy_transferred = 2.5;
  feeding.eat_source =
      static_cast<std::uint8_t>(evolution::sim::ActionSource::Brain);
  telemetry.emit_feeding(0.2, feeding);

  evolution::sim::DeathEventData death{};
  death.entity_id = 9;
  death.genome_id = 98;
  death.lineage_id = 76;
  death.founder_lineage = 5;
  death.generation = 2;
  death.cause = evolution::sim::DeathCause::STARVATION;
  death.diet = static_cast<std::uint8_t>(evolution::sim::DietType::Herbivore);
  death.life_stage = 1;
  death.reproduction_allowed = true;
  death.successful_feeds = 17;
  death.brain_attributed_successful_feeds = 11;
  death.net_resource_energy = 23.5;
  death.movement_cost = 7.25;
  telemetry.emit_death(0.2, death);

  evolution::sim::SpawnEventData spawn{};
  spawn.entity_id = 10;
  spawn.genome_id = 99;
  spawn.birth_patch_id = 3;
  spawn.birth_patch_stage = static_cast<std::uint8_t>(evolution::sim::EcoPatchStage::CorpseBloom);
  spawn.birth_patch_food_density = 9.5;
  spawn.birth_patch_grazing = 0.6;
  spawn.birth_patch_danger = 0.3;
  spawn.offspring_investment_energy = 4.5;
  spawn.lineage_id = 77;
  spawn.founder_lineage = 5;
  spawn.generation = 3;
  telemetry.emit_spawn(0.2, spawn);
  telemetry.emit_lineage(
      0.2,
      evolution::sim::LineageLinkEventData{
          .child_genome_id = 99,
          .parent_a_genome_id = 88,
          .parent_b_genome_id = 0,
          .asexual = true,
          .lineage_id = 77,
          .founder_lineage = 5,
          .generation = 3,
          .birth_patch_id = 3,
          .parent_a_patch_id = 3,
          .birth_patch_stage = static_cast<std::uint8_t>(
              evolution::sim::EcoPatchStage::CorpseBloom),
          .birth_patch_food_density = 9.5,
          .birth_patch_danger = 0.3,
          .birth_patch_grazing = 0.6,
          .offspring_investment_energy = 4.5,
      });
  telemetry.emit_offspring_matured(
      0.2,
      evolution::sim::OffspringMaturedEventData{
          .entity_id = 10,
          .genome_id = 99,
          .lineage_id = 77,
          .founder_lineage = 5,
          .generation = 3,
          .birth_patch_id = 3,
          .birth_patch_stage = static_cast<std::uint8_t>(
              evolution::sim::EcoPatchStage::CorpseBloom),
          .birth_patch_food_density = 9.5,
          .birth_patch_grazing = 0.6,
          .birth_patch_danger = 0.3,
          .offspring_investment_energy = 4.5,
          .age_at_maturity = 30.0,
          .energy_at_maturity = 120.0,
      });
  telemetry.emit_offspring_cold_start(
      0.2,
      evolution::sim::OffspringColdStartEventData{
          .entity_id = 10,
          .genome_id = 99,
          .lineage_id = 77,
          .founder_lineage = 5,
          .generation = 3,
          .birth_patch_id = 3,
          .birth_patch_stage = static_cast<std::uint8_t>(
              evolution::sim::EcoPatchStage::CorpseBloom),
          .birth_patch_food_density = 9.5,
          .birth_patch_grazing = 0.6,
          .birth_patch_danger = 0.3,
          .offspring_investment_energy = 4.5,
          .spawn_energy_fraction = 0.42,
          .spawn_hunger = 0.58,
          .child_max_energy = 12.0,
          .child_start_energy_fraction = 0.375,
          .parent_energy_before = 40.0,
          .parent_energy_after = 35.5,
          .parent_successful_feeds = 9,
          .effective_reproduction_threshold = 18.0,
          .nearest_reachable_plant_distance = 1.25,
          .parent_lifetime_feed_count = 9,
          .parent_brain_attributed_feed_fraction = 0.75,
      });
  telemetry.emit_offspring_first_feed(
      0.2,
      evolution::sim::OffspringFirstFeedEventData{
          .entity_id = 10,
          .genome_id = 99,
          .lineage_id = 77,
          .founder_lineage = 5,
          .generation = 3,
          .birth_patch_id = 3,
          .ticks_to_first_feed = 24.0,
          .eat_source = static_cast<std::uint8_t>(evolution::sim::ActionSource::Brain),
          .energy_transferred = 2.25,
          .death_before_feed = false,
      });
  telemetry.flush();

  const SqliteDb db(temp_dir / "patch_ecology_run" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM patch_snapshots;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM patch_events;"), 1);
  EXPECT_EQ(db.scalar_text("SELECT stage FROM patch_snapshots;"), "corpse_bloom");
  EXPECT_EQ(db.scalar_text("SELECT run_id FROM patch_snapshots;"),
            "patch_ecology_run");
  EXPECT_EQ(db.scalar_int("SELECT window_id FROM patch_snapshots;"), 4);
  EXPECT_EQ(db.scalar_int("SELECT biome_id FROM patch_snapshots;"), 2);
  EXPECT_EQ(db.scalar_int("SELECT water_zone FROM patch_snapshots;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT plant_count FROM patch_snapshots;"), 11);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT biomass_g0 FROM patch_snapshots;"),
                   5.0);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT seed_bank_g0 FROM patch_snapshots;"),
                   1.5);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT patch_carrying_capacity FROM patch_snapshots;"),
      80.0);
  EXPECT_EQ(db.scalar_text("SELECT event_type FROM patch_events;"), "graze");
  EXPECT_EQ(db.scalar_int("SELECT source_entity_id FROM patch_events;"), 11);
  EXPECT_EQ(db.scalar_int("SELECT target_entity_id FROM patch_events;"), 12);
  EXPECT_EQ(db.scalar_int("SELECT founder_lineage FROM patch_events;"), 5);
  EXPECT_EQ(db.scalar_int("SELECT generation FROM patch_events;"), 3);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT amount FROM patch_events;"), 1.5);
  EXPECT_EQ(db.scalar_text("SELECT pre_stage FROM patch_events;"), "grass_forb");
  EXPECT_EQ(db.scalar_text("SELECT post_stage FROM patch_events;"),
            "degraded_overgrazed");
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT pre_total_biomass FROM patch_events;"),
                   11.0);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT post_total_biomass FROM patch_events;"),
                   9.5);
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.eco_patch_id') "
                          "FROM events WHERE type='feeding_event' LIMIT 1;"),
            3);
  EXPECT_EQ(
      db.scalar_int("SELECT json_extract(payload_json, '$.resource_guild') "
                    "FROM events WHERE type='feeding_event' LIMIT 1;"),
      6);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT json_extract(payload_json, '$.pre_patch_total_biomass') "
                     "FROM events WHERE type='feeding_event' LIMIT 1;"),
      11.0);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT json_extract(payload_json, '$.post_patch_total_biomass') "
                     "FROM events WHERE type='feeding_event' LIMIT 1;"),
      9.5);
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.birth_patch_id') "
                          "FROM events WHERE type='entity_spawn' LIMIT 1;"),
            3);
  EXPECT_EQ(
      db.scalar_int("SELECT json_extract(payload_json, '$.founder_lineage') "
                    "FROM events WHERE type='lineage_link' LIMIT 1;"),
      5);
  EXPECT_EQ(
      db.scalar_int("SELECT json_extract(payload_json, '$.birth_patch_id') "
                    "FROM events WHERE type='lineage_link' LIMIT 1;"),
      3);
  EXPECT_EQ(
      db.scalar_int("SELECT json_extract(payload_json, '$.founder_lineage') "
                    "FROM events WHERE type='offspring_matured' LIMIT 1;"),
      5);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT json_extract(payload_json, '$.age_at_maturity') "
                     "FROM events WHERE type='offspring_matured' LIMIT 1;"),
      30.0);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT json_extract(payload_json, '$.spawn_hunger') "
                     "FROM events WHERE type='offspring_cold_start' LIMIT 1;"),
      0.58);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT json_extract(payload_json, '$.parent_brain_attributed_feed_fraction') "
                     "FROM events WHERE type='offspring_cold_start' LIMIT 1;"),
      0.75);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT json_extract(payload_json, '$.child_start_energy_fraction') "
                     "FROM events WHERE type='offspring_cold_start' LIMIT 1;"),
      0.375);
  EXPECT_EQ(
      db.scalar_int("SELECT json_extract(payload_json, '$.parent_successful_feeds') "
                    "FROM events WHERE type='offspring_cold_start' LIMIT 1;"),
      9);
  EXPECT_EQ(
      db.scalar_int("SELECT json_extract(payload_json, '$.eat_source') "
                    "FROM events WHERE type='offspring_first_feed' LIMIT 1;"),
      static_cast<int>(evolution::sim::ActionSource::Brain));
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT json_extract(payload_json, '$.ticks_to_first_feed') "
                     "FROM events WHERE type='offspring_first_feed' LIMIT 1;"),
      24.0);
  EXPECT_EQ(
      db.scalar_int("SELECT json_extract(payload_json, '$.eat_source') "
                    "FROM events WHERE type='feeding_event' LIMIT 1;"),
      static_cast<int>(evolution::sim::ActionSource::Brain));
  EXPECT_EQ(
      db.scalar_int("SELECT json_extract(payload_json, '$.generation') "
                    "FROM events WHERE type='entity_death' LIMIT 1;"),
      2);
  EXPECT_EQ(
      db.scalar_int("SELECT json_extract(payload_json, '$.successful_feeds') "
                    "FROM events WHERE type='entity_death' LIMIT 1;"),
      17);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT json_extract(payload_json, '$.net_resource_energy') "
                     "FROM events WHERE type='entity_death' LIMIT 1;"),
      23.5);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT json_extract(payload_json, '$.movement_cost') "
                     "FROM events WHERE type='entity_death' LIMIT 1;"),
      7.25);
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
  EXPECT_EQ(lean.event_mode, evolution::sim::TelemetryCaptureMode::Important);
  EXPECT_EQ(lean.system_timing_mode, evolution::sim::TelemetryCaptureMode::Off);
  EXPECT_FALSE(lean.runtime_metrics_enabled);

  evolution::sim::TelemetryConfig summary{};
  summary.profile = evolution::sim::TelemetryProfile::Summary;
  summary = evolution::sim::resolve_telemetry_config(summary);
  EXPECT_EQ(summary.system_timing_mode,
            evolution::sim::TelemetryCaptureMode::Always);
  EXPECT_TRUE(summary.runtime_metrics_enabled);

  evolution::sim::TelemetryConfig sampled{};
  sampled.profile = evolution::sim::TelemetryProfile::Sampled;
  sampled = evolution::sim::resolve_telemetry_config(sampled);
  EXPECT_EQ(sampled.event_mode, evolution::sim::TelemetryCaptureMode::Sampled);
  EXPECT_GT(sampled.feeding_event_sample_rate, 0.0);
  EXPECT_LT(sampled.feeding_event_sample_rate, 1.0);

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

  EXPECT_FALSE(
      std::filesystem::exists(temp_dir / "disabled" / "telemetry.sqlite"));

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, ImportantProfileDropsDebugFeedingEvents) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "important_filter";
  config.profile = evolution::sim::TelemetryProfile::Summary;
  evolution::sim::TelemetrySystem telemetry(config);

  evolution::sim::FeedingEventData feeding{};
  feeding.actor_id = 7;
  feeding.energy_transferred = 1.0;
  telemetry.emit_feeding(0.5, feeding);

  evolution::sim::SpawnEventData spawn{};
  spawn.entity_id = 1;
  telemetry.emit_spawn(0.5, spawn);
  telemetry.emit_brain_prediction_sample(
      0.5, evolution::sim::BrainPredictionSampleData{});
  telemetry.emit_brain_option_event(
      0.5, evolution::sim::BrainOptionEventData{});
  telemetry.emit_patch_memory_event(
      0.5, evolution::sim::PatchMemoryEventData{});
  telemetry.flush();

  const SqliteDb db(temp_dir / "important_filter" / "telemetry.sqlite");
  EXPECT_EQ(
      db.scalar_int("SELECT COUNT(*) FROM events WHERE type='feeding_event';"),
      0);
  EXPECT_EQ(
      db.scalar_int("SELECT COUNT(*) FROM events WHERE type='entity_spawn';"),
      1);
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM brain_prediction_samples;"), 0);
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM brain_option_events;"), 0);
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM patch_memory_events;"), 0);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, SampledProfileKeepsRareFeedingEvents) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "sampled_rare";
  config.profile = evolution::sim::TelemetryProfile::Sampled;
  config.feeding_event_sample_rate = 0.0;
  config.debug_event_sample_rate = 0.0;
  config.rare_event_damage_threshold = 0.25;
  evolution::sim::TelemetrySystem telemetry(config);

  evolution::sim::FeedingEventData routine{};
  routine.actor_id = 7;
  routine.energy_transferred = 1.0;
  telemetry.emit_feeding(0.5, routine);

  evolution::sim::FeedingEventData rare{};
  rare.actor_id = 8;
  rare.energy_transferred = 1.0;
  rare.thorn_damage = 0.5;
  telemetry.emit_feeding(0.5, rare);
  telemetry.flush();

  const SqliteDb db(temp_dir / "sampled_rare" / "telemetry.sqlite");
  EXPECT_EQ(
      db.scalar_int("SELECT COUNT(*) FROM events WHERE type='feeding_event';"),
      1);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, WritesMemoryGridSummaries) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "memory_grid";
  config.profile = evolution::sim::TelemetryProfile::Custom;
  evolution::sim::TelemetrySystem telemetry(config);

  evolution::sim::EcologicalMemoryConfig memory_config{};
  memory_config.width_cells = 10;
  memory_config.height_cells = 5;
  memory_config.cell_size = 2.0;

  evolution::sim::EcologicalMemoryTelemetry grid{};
  grid.update_ms = 0.25;
  grid.perception_samples = 17;
  grid.plant_samples = 9;
  auto &danger = grid.traces[static_cast<std::size_t>(
      evolution::sim::EcologicalMemoryTrace::Danger)];
  danger.mean = 0.5;
  danger.max = 3.0;
  danger.p95 = 2.0;
  danger.deposited = 7.0;
  danger.active_cells = 10;
  danger.hotspot = evolution::sim::Vec3{12.0, 0.0, 8.0};

  telemetry.record_memory_grid(42, 0.7, grid, memory_config);
  telemetry.flush();

  const SqliteDb db(temp_dir / "memory_grid" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM memory_grid_summaries;"), 4);
  EXPECT_EQ(
      db.scalar_text("SELECT trace FROM memory_grid_summaries WHERE max=3.0;"),
      "danger");
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT active_cell_fraction FROM memory_grid_summaries "
                     "WHERE trace='danger';"),
      0.2);
  EXPECT_DOUBLE_EQ(
      db.scalar_real("SELECT p95_over_mean FROM memory_grid_summaries WHERE "
                     "trace='danger';"),
      4.0);
  EXPECT_EQ(db.scalar_int("SELECT perception_samples FROM "
                          "memory_grid_summaries WHERE trace='danger';"),
            17);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, NonFiniteEventTimeDoesNotBreakPersistence) {
  const auto temp_dir = make_temp_dir();

  evolution::sim::TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "nonfinite";
  config.profile = evolution::sim::TelemetryProfile::Custom;
  evolution::sim::TelemetrySystem telemetry(config);

  telemetry.record_event(evolution::sim::TelemetryEventType::ANOMALY, 7,
                         std::numeric_limits<double>::quiet_NaN(), 0, 0, 0, 0,
                         "warn", "{\"source\":\"test\"}");
  telemetry.flush();

  const SqliteDb db(temp_dir / "nonfinite" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM events WHERE type='anomaly';"),
            1);
  EXPECT_EQ(
      db.scalar_int("SELECT COUNT(*) FROM events WHERE sim_time IS NULL;"), 0);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, AsyncEventsPersistOnDestructionWithoutExplicitFlush) {
  const auto temp_dir = make_temp_dir();

  {
    evolution::sim::TelemetryConfig config{};
    config.output_dir = temp_dir;
    config.run_id = "async_destructor";
    config.profile = evolution::sim::TelemetryProfile::Custom;
    evolution::sim::TelemetrySystem telemetry(config);

    for (std::uint64_t tick = 0; tick < 64; ++tick) {
      telemetry.record_event(evolution::sim::TelemetryEventType::ANOMALY, tick,
                             static_cast<double>(tick), 0, 0, 0, 0, "warn",
                             "{\"source\":\"async_destructor\"}");
    }
  }

  const SqliteDb db(temp_dir / "async_destructor" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM events WHERE type='anomaly';"),
            64);

  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, DeferredFeedingOwnsPayloadAndPreservesEventOrder) {
  const auto temp_dir = make_temp_dir();
  {
    evolution::sim::TelemetryConfig config{};
    config.output_dir = temp_dir;
    config.run_id = "deferred_feeding";
    config.profile = evolution::sim::TelemetryProfile::Sampled;
    config.feeding_event_sample_rate = 0.0;
    evolution::sim::TelemetrySystem telemetry(config);
    evolution::sim::FeedingEventData event{};
    event.actor_id = 7;
    telemetry.emit_feeding(0.25, event);
    EXPECT_EQ(telemetry.events_sampled_out_total(), 1U);
    for (std::uint32_t i = 0; i < 128; ++i) {
      event.actor_id = i;
      event.target_id = i + 1000;
      event.actor_genome = i + 2000;
      event.actor_species = 3;
      event.energy_transferred = i + 0.25;
      event.thorn_damage = 0.5;  // Rare events must survive a zero sample rate.
      event.patch_total_biomass = i + 0.5;
      event.x = static_cast<float>(i);
      event.z = -static_cast<float>(i);
      telemetry.emit_feeding(0.5, event);
      event = {};  // Writer cannot retain a reference into this reused record.
    }
    // Destruction, without explicit flush, must drain every copied event.
  }
  {
    const SqliteDb db(temp_dir / "deferred_feeding" / "telemetry.sqlite");
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM events WHERE type='feeding_event'"), 128);
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM events WHERE related_entity_id=entity_id+1000 "
                            "AND genome_id=entity_id+2000 AND species_id=3 AND sim_time=0.5"), 128);
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM events WHERE "
                            "json_extract(payload_json,'$.energy_transferred')=entity_id+0.25 "
                            "AND json_extract(payload_json,'$.patch_total_biomass')=entity_id+0.5 "
                            "AND json_extract(payload_json,'$.x')=entity_id "
                            "AND json_extract(payload_json,'$.z')=-entity_id"), 128);
    EXPECT_EQ(db.scalar_int("SELECT entity_id FROM events ORDER BY rowid LIMIT 1"), 0);
    EXPECT_EQ(db.scalar_int("SELECT entity_id FROM events ORDER BY rowid DESC LIMIT 1"), 127);
  }
  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, QueuedPeriodicCommitsPreserveTickRowsThroughShutdown) {
  const auto temp_dir = make_temp_dir();
  {
    evolution::sim::TelemetryConfig config{};
    config.output_dir = temp_dir;
    config.run_id = "periodic_commit";
    config.profile = evolution::sim::TelemetryProfile::Custom;
    config.flush_interval_ticks = 1;
    config.fail_on_db_error = true;
    evolution::sim::TelemetrySystem telemetry(config);
    entt::registry registry;
    for (std::uint64_t tick = 0; tick < 10; ++tick) {
      evolution::sim::SimulationContext context(
          registry, 1.0 / 60.0, tick / 60.0, tick,
          evolution::sim::FramePhase::Accounting, nullptr);
      telemetry.tick(context);
    }
    // Destruction must drain interval-one commits and the rows queued after them.
  }
  {
    SqliteDb db(temp_dir / "periodic_commit" / "telemetry.sqlite");
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM ticks;"), 10);
    EXPECT_EQ(db.scalar_int("SELECT SUM(tick) FROM ticks;"), 45);
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM system_timings WHERE system_name='telemetry';"), 10);
  }
  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, CompletedFrameTimingIsSeparateFromPartialSystemSum) {
  const auto temp_dir = make_temp_dir();
  {
    evolution::sim::TelemetryConfig config{};
    config.output_dir = temp_dir;
    config.run_id = "completed_frame";
    config.profile = evolution::sim::TelemetryProfile::Custom;
    evolution::sim::TelemetrySystem telemetry(config);
    entt::registry registry;
    evolution::sim::SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, evolution::sim::FramePhase::Accounting, nullptr);
    context.telemetry().record_system_timing(
        evolution::sim::FramePhase::Decide, "brain", 2.0);
    telemetry.tick(context);
    telemetry.record_completed_frame(0, 7.5);
    context.telemetry().clear();
    telemetry.flush();
    const SqliteDb db(temp_dir / "completed_frame" / "telemetry.sqlite");
    EXPECT_DOUBLE_EQ(db.scalar_real("SELECT wall_ms FROM ticks WHERE tick=0;"), 2.0);
    EXPECT_DOUBLE_EQ(db.scalar_real("SELECT duration_ms FROM frame_timings WHERE tick=0;"), 7.5);
    EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM frame_timings;"), 1);
  }
  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, LeanDiseaseSummariesCaptureCadenceAndIntervalCounts) {
  using namespace evolution::sim;
  const auto temp_dir = make_temp_dir();
  TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "disease_lean";
  config.profile = TelemetryProfile::Lean;
  TelemetrySystem telemetry(config);
  entt::registry registry;
  registry.ctx().emplace<DiseaseConfig>(DiseaseConfig{.enabled = true});
  auto& disease = registry.ctx().emplace<DiseaseState>(DiseaseState{
      .introduction_done = true, .total_infections = 4,
      .total_recoveries = 2, .total_deaths = 1, .last_update_tick = 6});
  const auto infected = registry.create();
  registry.emplace<MetabolismComponent>(infected, MetabolismComponent{.energy = 10.0});
  registry.emplace<ImmunityComponent>(infected, ImmunityComponent{{0U, 0xff000000U}, 0.2F});
  registry.emplace<InfectionComponent>(infected, InfectionComponent{
      .strain = PathogenStrain{.antigen = 123U, .virulence = 0.4F}, .load = 0.5});
  const auto healthy = registry.create();
  registry.emplace<MetabolismComponent>(healthy, MetabolismComponent{.energy = 10.0});
  registry.emplace<ImmunityComponent>(healthy, ImmunityComponent{{0U, 0xff000000U}, 0.6F});
  SimulationWorld world(registry);
  SimulationContext first(registry, 1.0 / 60.0, 0.1, 6, FramePhase::Accounting,
                          nullptr, &world);
  telemetry.tick(first);
  SimulationContext skipped(registry, 1.0 / 60.0, 7.0 / 60.0, 7, FramePhase::Accounting,
                            nullptr, &world);
  telemetry.tick(skipped);
  disease.total_infections = 7;
  disease.total_recoveries = 3;
  disease.last_update_tick = 12;
  SimulationContext second(registry, 1.0 / 60.0, 0.2, 12, FramePhase::Accounting,
                           nullptr, &world);
  telemetry.tick(second);
  // Queued observations must survive changes to the registry and cumulative counters.
  registry.clear();
  disease = {};
  telemetry.flush();
  const SqliteDb db(temp_dir / "disease_lean" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM disease_summaries;"), 2);
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM disease_summaries WHERE tick=7;"), 0);
  EXPECT_EQ(db.scalar_int("SELECT new_infections FROM disease_summaries WHERE tick=6;"), 4);
  EXPECT_EQ(db.scalar_int("SELECT new_infections FROM disease_summaries WHERE tick=12;"), 3);
  EXPECT_EQ(db.scalar_int("SELECT recoveries FROM disease_summaries WHERE tick=12;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT deaths FROM disease_summaries WHERE tick=12;"), 0);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT prevalence FROM disease_summaries WHERE tick=6;"), 0.5);
  EXPECT_NEAR(db.scalar_real("SELECT mean_virulence FROM disease_summaries WHERE tick=6;"), 0.4, 1e-7);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT sd_virulence FROM disease_summaries WHERE tick=6;"), 0.0);
  EXPECT_NEAR(db.scalar_real("SELECT mean_investment FROM disease_summaries WHERE tick=6;"), 0.4, 1e-7);
  EXPECT_NEAR(db.scalar_real("SELECT host_receptor_diversity FROM disease_summaries WHERE tick=6;"),
              std::log(2.0), 1e-12);
  EXPECT_EQ(db.scalar_int("SELECT distinct_antigens FROM disease_summaries WHERE tick=6;"), 1);
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.antigen_one_bits[0]') "
                         "FROM disease_summaries WHERE tick=6;"), 1);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT json_extract(payload_json, '$.disease.prevalence') "
                                 "FROM events WHERE tick=6 AND type='tick_snapshot' "
                                 "AND json_type(payload_json, '$.disease') IS NOT NULL;"), 0.5);
  EXPECT_EQ(db.scalar_int("SELECT COUNT(*) FROM entity_snapshots;"), 0);
  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, CreatureSnapshotsCopyDiseaseState) {
  using namespace evolution::sim;
  const auto temp_dir = make_temp_dir();
  TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "disease_snapshot";
  config.profile = TelemetryProfile::Forensic;
  TelemetrySystem telemetry(config);
  entt::registry registry;
  const auto creature = registry.create();
  registry.emplace<TransformComponent>(creature);
  registry.emplace<MetabolismComponent>(creature, MetabolismComponent{.energy = 10.0});
  registry.emplace<ImmunityComponent>(creature, ImmunityComponent{{11U, 22U}, 0.6F});
  registry.emplace<InfectionComponent>(creature, InfectionComponent{
      .strain = PathogenStrain{.antigen = 123U, .virulence = 0.4F}, .load = 0.5});
  registry.emplace<ImmuneMemoryComponent>(creature, ImmuneMemoryComponent{{3U, 4U, 0U, 0U}, 2, 2});
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0, FramePhase::Accounting, nullptr);
  telemetry.tick(context);
  registry.clear();
  telemetry.flush();
  const SqliteDb db(temp_dir / "disease_snapshot" / "telemetry.sqlite");
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.disease.infected') FROM entity_snapshots;"), 1);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT json_extract(payload_json, '$.disease.load') FROM entity_snapshots;"), 0.5);
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.disease.antigen') FROM entity_snapshots;"), 123);
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.disease.receptors[1]') FROM entity_snapshots;"), 22);
  EXPECT_EQ(db.scalar_int("SELECT json_extract(payload_json, '$.disease.memory_count') FROM entity_snapshots;"), 2);
  std::filesystem::remove_all(temp_dir);
}

TEST(TelemetrySystem, DiseaseEnergyHasItsOwnAccountingColumn) {
  using namespace evolution::sim;
  const auto temp_dir = make_temp_dir();
  TelemetryConfig config{};
  config.output_dir = temp_dir;
  config.run_id = "disease_energy";
  config.profile = TelemetryProfile::Lean;
  TelemetrySystem telemetry(config);
  entt::registry registry;
  SimulationWorld world(registry);
  world.energy_economy().begin_tick(0, EnergyStockSnapshot{.creature_metabolic = 10.0});
  world.energy_economy().record_storage_effect(EnergyFlowKind::DiseaseDissipation, -0.5);
  world.energy_economy().finalize_tick(EnergyStockSnapshot{.creature_metabolic = 9.5});
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0, FramePhase::Accounting,
                            nullptr, &world);
  telemetry.tick(context);
  telemetry.flush();
  const SqliteDb db(temp_dir / "disease_energy" / "telemetry.sqlite");
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT disease_dissipation FROM energy_accounting;"), -0.5);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT metabolic_dissipation FROM energy_accounting;"), 0.0);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT closure_error FROM energy_accounting;"), 0.0);
  EXPECT_DOUBLE_EQ(db.scalar_real("SELECT nitrogen_closure_error FROM energy_accounting;"), 0.0);
  std::filesystem::remove_all(temp_dir);
}
