#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <array>
#include <unordered_map>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/genetics/genome_types.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/math_types.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

using SpeciesId = std::uint32_t;

constexpr std::uint32_t TELEMETRY_SCHEMA_VERSION = 23;

enum class TelemetryProfile : std::uint8_t {
  Off,
  Summary,
  Lean,
  Sampled,
  Standard,
  Forensic,
  Custom,
};

enum class TelemetryCaptureMode : std::uint8_t {
  Off,
  Important,
  Sampled,
  Always,
};

enum class TelemetryEventType : std::uint8_t {
  SPECIES_CREATED,
  SPECIES_EXTINCT,
  ENTITY_SPAWN,
  ENTITY_DEATH,
  FEEDING_EVENT,
  BRAIN_OUTPUT,
  BRAIN_OPTION_EVENT,
  PATCH_MEMORY_EVENT,
  ACTUATION_APPLIED,
  MOVEMENT_METRIC,
  GENOME_TRAITS,
  LINEAGE_LINK,
  TICK_SNAPSHOT,
  POPULATION_RESCUE,
  OVERPOPULATION_CULL,
  REPRODUCTION_FUNNEL,
  OFFSPRING_MATURED,
  OFFSPRING_COLD_START,
  OFFSPRING_FIRST_FEED,
  DRINK_EVENT,
  PATCH_EVENT,
  ANOMALY,
  FORAGING_VISIT,
};

enum class DeathCause : std::uint8_t {
  STARVATION,
  OLD_AGE,
  PREDATION,
  DEHYDRATION,
  PLANT_TOXIN,
  PLANT_THORNS,
  UNKNOWN,
  DISEASE,
};

struct TelemetryConfig {
  bool enabled{true};
  TelemetryProfile profile{TelemetryProfile::Standard};
  std::filesystem::path output_dir{"output/telemetry"};
  std::string run_id{"default"};
  TelemetryCaptureMode tick_metrics_mode{TelemetryCaptureMode::Always};
  TelemetryCaptureMode system_timing_mode{TelemetryCaptureMode::Always};
  TelemetryCaptureMode event_mode{TelemetryCaptureMode::Important};
  std::uint64_t entity_snapshot_interval_ticks{100};
  bool anomaly_snapshots{true};
  double plant_snapshot_sample_rate{0.05};
  double debug_event_sample_rate{0.02};
  double feeding_event_sample_rate{0.05};
  double rare_event_competition_threshold{1.0};
  double rare_event_damage_threshold{0.25};
  double brain_trace_sample_rate{0.02};
  double movement_trace_sample_rate{0.02};
  // Bulky analysis streams (tools/behaviour reads them; the OEE scorer does not):
  // per-patch plant summaries (~half of a sampled DB) and brain prediction samples.
  bool plant_patch_summaries{true};
  bool brain_prediction_samples{true};
  // Creature snapshot payload_json holds only what tools/oee/score.py reads (lineage, diet,
  // complexity): ~0.3 KB instead of ~4.7 KB per row. Snapshot columns and schema are unchanged.
  bool oee_creature_payload{false};
  std::uint64_t flush_interval_ticks{60};
  std::size_t max_buffered_events{10000};
  bool fail_on_db_error{false};
  bool runtime_metrics_enabled{true};
  std::string resolved_scenario_json{};
  double resolved_runtime_fixed_dt{1.0 / 60.0};
  std::uint32_t resolved_runtime_worker_count{0};
  bool resolved_runtime_serial_jobs{false};
};

[[nodiscard]] TelemetryConfig resolve_telemetry_config(TelemetryConfig config);
[[nodiscard]] std::string_view to_string(TelemetryProfile profile) noexcept;
[[nodiscard]] std::string_view to_string(TelemetryCaptureMode mode) noexcept;
[[nodiscard]] std::string_view to_string(TelemetryEventType type) noexcept;
[[nodiscard]] std::string_view to_string(DeathCause cause) noexcept;

struct SpawnEventData {
  std::uint32_t entity_id{0};
  genetics::GenomeId genome_id{0};
  std::uint32_t parent_a{0};
  std::uint32_t parent_b{0};
  bool asexual{false};
  SpeciesId species_id{0};
  float x{0.0f};
  float z{0.0f};
  std::uint32_t birth_patch_id{0};
  std::uint32_t parent_a_patch_id{0};
  std::uint32_t parent_b_patch_id{0};
  std::uint8_t birth_patch_stage{0};
  double birth_patch_food_density{0.0};
  double birth_patch_grazing{0.0};
  double birth_patch_danger{0.0};
  double offspring_investment_energy{0.0};
  std::uint64_t lineage_id{0};
  std::uint64_t founder_lineage{0};
  std::uint32_t generation{0};
};

struct LineageLinkEventData {
  genetics::GenomeId child_genome_id{0};
  genetics::GenomeId parent_a_genome_id{0};
  genetics::GenomeId parent_b_genome_id{0};
  bool asexual{false};
  std::uint64_t lineage_id{0};
  std::uint64_t founder_lineage{0};
  std::uint32_t generation{0};
  std::uint32_t birth_patch_id{0};
  std::uint32_t parent_a_patch_id{0};
  std::uint32_t parent_b_patch_id{0};
  std::uint8_t birth_patch_stage{0};
  double birth_patch_food_density{0.0};
  double birth_patch_danger{0.0};
  double birth_patch_grazing{0.0};
  double offspring_investment_energy{0.0};
};

struct OffspringMaturedEventData {
  std::uint32_t entity_id{0};
  genetics::GenomeId genome_id{0};
  std::uint64_t lineage_id{0};
  std::uint64_t founder_lineage{0};
  std::uint32_t generation{0};
  std::uint32_t birth_patch_id{0};
  std::uint8_t birth_patch_stage{0};
  double birth_patch_food_density{0.0};
  double birth_patch_grazing{0.0};
  double birth_patch_danger{0.0};
  double offspring_investment_energy{0.0};
  double age_at_maturity{0.0};
  double energy_at_maturity{0.0};
};

struct OffspringColdStartEventData {
  std::uint32_t entity_id{0};
  genetics::GenomeId genome_id{0};
  SpeciesId species_id{0};
  std::uint64_t lineage_id{0};
  std::uint64_t founder_lineage{0};
  std::uint32_t generation{0};
  std::uint32_t birth_patch_id{0};
  std::uint8_t birth_patch_stage{0};
  double birth_patch_food_density{0.0};
  double birth_patch_grazing{0.0};
  double birth_patch_danger{0.0};
  double offspring_investment_energy{0.0};
  double spawn_energy_fraction{0.0};
  double spawn_hunger{0.0};
  double child_max_energy{0.0};
  double child_start_energy_fraction{0.0};
  double parent_energy_before{0.0};
  double parent_energy_after{0.0};
  std::uint32_t parent_successful_feeds{0};
  double effective_reproduction_threshold{0.0};
  double nearest_reachable_plant_distance{0.0};
  std::uint32_t parent_lifetime_feed_count{0};
  double parent_brain_attributed_feed_fraction{0.0};
};

struct OffspringFirstFeedEventData {
  std::uint32_t entity_id{0};
  genetics::GenomeId genome_id{0};
  SpeciesId species_id{0};
  std::uint64_t lineage_id{0};
  std::uint64_t founder_lineage{0};
  std::uint32_t generation{0};
  std::uint32_t birth_patch_id{0};
  double ticks_to_first_feed{0.0};
  std::uint8_t eat_source{0};
  double energy_transferred{0.0};
  bool death_before_feed{false};
  DeathCause death_cause{DeathCause::UNKNOWN};
};

struct DeathEventData {
  std::uint32_t entity_id{0};
  genetics::GenomeId genome_id{0};
  SpeciesId species_id{0};
  std::uint64_t lineage_id{0};
  std::uint64_t founder_lineage{0};
  std::uint32_t generation{0};
  DeathCause cause{DeathCause::UNKNOWN};
  std::uint8_t diet{0};
  std::uint32_t life_stage{0};
  bool reproduction_allowed{false};
  double age{0.0};
  double energy{0.0};
  double max_energy{0.0};
  float x{0.0f};
  float z{0.0f};
  std::uint32_t offspring_count{0};
  std::uint32_t successful_feeds{0};
  std::uint32_t brain_attributed_successful_feeds{0};
  double net_resource_energy{0.0};
  double movement_cost{0.0};
};

struct FeedingEventData {
  std::uint32_t actor_id{0};
  std::uint32_t target_id{0};
  genetics::GenomeId actor_genome{0};
  SpeciesId actor_species{0};
  bool is_carnivore{false};
  std::uint8_t plant_species_id{0};
  std::uint32_t plant_patch_id{0};
  std::uint32_t eco_patch_id{0};
  std::uint8_t patch_stage{0};
  std::uint8_t resource_guild{0};
  double pre_patch_total_biomass{0.0};
  double post_patch_total_biomass{0.0};
  double pre_patch_grazing_short{0.0};
  double pre_patch_grazing_long{0.0};
  double pre_patch_corpse{0.0};
  double pre_patch_danger{0.0};
  double patch_total_biomass{0.0};
  double patch_grazing_short{0.0};
  double patch_grazing_long{0.0};
  double patch_corpse_nutrients{0.0};
  double patch_danger{0.0};
  double patch_moisture{0.0};
  double patch_recovery_score{0.0};
  double distance_from_birth_patch{0.0};
  double distance_from_last_feed_patch{0.0};
  double energy_transferred{0.0};
  double feeding_access{0.0};
  double local_competition_pressure{0.0};
  double toxin_damage{0.0};
  double thorn_damage{0.0};
  std::uint8_t eat_source{static_cast<std::uint8_t>(ActionSource::None)};
  float actor_energy_before{0.0f};
  float target_energy_before{0.0f};
  float x{0.0f};
  float z{0.0f};
};

struct DrinkEventData {
  std::uint32_t entity_id{0};
  genetics::GenomeId genome_id{0};
  SpeciesId species_id{0};
  double amount{0.0};
  double hydration{0.0};
  double max_hydration{0.0};
  WaterZone zone{WaterZone::Terrestrial};
  double depth{0.0};
  double shore_distance{0.0};
  float x{0.0f};
  float z{0.0f};
};

struct SpeciesCreatedData {
  SpeciesId species_id{0};
  genetics::GenomeId founding_genome{0};
  double threshold{0.0};
};

struct SpeciesExtinctData {
  SpeciesId species_id{0};
  std::uint32_t last_population{0};
  std::uint64_t lifetime_ticks{0};
};

struct BrainOutputData {
  std::uint32_t entity_id{0};
  genetics::GenomeId genome_id{0};
  SpeciesId species_id{0};
  std::uint8_t brain_kind{0};
  std::uint16_t module_count{0};
  float raw_impulse_x{0.0f};
  float raw_impulse_z{0.0f};
  float impulse_x{0.0f};
  float impulse_z{0.0f};
  float raw_turn{0.0f};
  float raw_throttle{0.0f};
  float raw_brake{0.0f};
  float raw_strafe{0.0f};
  float final_turn{0.0f};
  float final_throttle{0.0f};
  float final_brake{0.0f};
  float final_strafe{0.0f};
  float desired_speed{0.0f};
  bool jump{false};
  bool raw_eat{false};
  bool eat{false};
  std::uint8_t eat_source{0};
  std::uint8_t move_source{0};
  bool raw_attack{false};
  bool attack{false};
  float forage_option{0.0f};
  float leave_patch_option{0.0f};
  float travel_to_memory_option{0.0f};
  float avoid_danger_option{0.0f};
  float explore_option{0.0f};
  std::uint8_t current_option{0};
  float option_age_s{0.0f};
  float option_strength{0.0f};
  std::uint32_t current_patch_id{0};
  std::uint32_t best_patch_id{0};
  float best_patch_score{0.0f};
  float food_payoff_bearing_rel{0.0f};
  float food_payoff_strength{0.0f};
  float nearest_positive_food_dist_norm{1.0f};
  float positive_food_confidence{0.0f};
  float reachable_food_bearing_rel{0.0f};
  float reachable_food_strength{0.0f};
  float reachable_food_dist_norm{1.0f};
  float reachable_food_confidence{0.0f};
  float food_payoff_bearing_error{0.0f};
  bool food_payoff_aligned{false};
  bool food_payoff_anti_aligned{false};
  float distant_food_bearing_rel{0.0f};
  float distant_food_dist_norm{1.0f};
  float distant_food_bearing_error{0.0f};
  bool distant_food_aligned{false};
  bool distant_food_anti_aligned{false};
  float patch_food_gradient_bearing_rel{0.0f};
  float patch_food_gradient_strength{0.0f};
  float patch_food_gradient_improvement{0.0f};
  float patch_food_gradient_dist_norm{1.0f};
  float patch_food_gradient_bearing_error{0.0f};
  bool patch_food_gradient_aligned{false};
  bool patch_food_gradient_anti_aligned{false};
  float water_bearing_rel{0.0f};
  float water_dist_norm{1.0f};
  float water_confidence{0.0f};
  float hunger{0.0f};
  float energy_frac{0.0f};
  float speed{0.0f};
};

struct BrainPredictionSampleData {
  std::uint32_t entity_id{0};
  genetics::GenomeId genome_id{0};
  SpeciesId species_id{0};
  std::uint32_t patch_id{0};
  float energy_frac{0.0f};
  float hunger{0.0f};
  float hidden_state_norm{0.0f};
  float hidden_state_hash0{0.0f};
  float hidden_state_hash1{0.0f};
  float pred_food_gain_32{0.0f};
  float actual_food_gain_32{0.0f};
  float pred_hazard_32{0.0f};
  float actual_hazard_32{0.0f};
  float pred_energy_32{0.0f};
  float actual_energy_32{0.0f};
  float pred_patch_value_256{0.0f};
  float actual_patch_value_256{0.0f};
  float pred_local_plant_density_256{0.0f};
  float actual_local_plant_density_256{0.0f};
  float pred_alive_256{1.0f};
  float actual_alive_256{1.0f};
  float abs_error_sum{0.0f};
  float squared_error_sum{0.0f};
  float empowerment_estimate{0.0f};
  float information_gain_proxy{0.0f};
  float homeostatic_deviation{0.0f};
};

struct BrainOptionEventData {
  std::uint32_t entity_id{0};
  genetics::GenomeId genome_id{0};
  SpeciesId species_id{0};
  std::uint8_t old_option{0};
  std::uint8_t new_option{0};
  float option_age_s{0.0f};
  float option_strength{0.0f};
  float option_margin{0.0f};
  std::uint32_t patch_id{0};
  float energy_frac{0.0f};
  float hunger{0.0f};
  float local_grazing{0.0f};
  float local_danger{0.0f};
  float local_food_density{0.0f};
  std::uint8_t reason_code{0};
};

struct PatchMemoryEventData {
  std::uint32_t entity_id{0};
  genetics::GenomeId genome_id{0};
  SpeciesId species_id{0};
  std::uint8_t event_type{0};
  std::uint8_t slot_index{0};
  std::uint32_t patch_id{0};
  float old_expected_food{0.0f};
  float new_expected_food{0.0f};
  float old_expected_risk{0.0f};
  float new_expected_risk{0.0f};
  std::uint32_t visit_count{0};
  std::uint64_t time_since_last_visit{0};
  float food_gain_since_entry{0.0f};
  float hazard_since_entry{0.0f};
  float grazing_at_entry{0.0f};
  float grazing_at_exit{0.0f};
  float plant_density_at_entry{0.0f};
  float plant_density_at_exit{0.0f};
};

struct ActuationData {
  std::uint32_t entity_id{0};
  genetics::GenomeId genome_id{0};
  float force_x{0.0f};
  float force_z{0.0f};
  float turn{0.0f};
  float throttle{0.0f};
  float brake{0.0f};
  float strafe{0.0f};
  float desired_speed{0.0f};
  float speed_fraction{0.0f};
  float stuck_time_s{0.0f};
  float water_alignment{0.0f};
  std::uint8_t movement_model{0};
  std::uint8_t locomotion_mode{0};
  float movement_cost{0.0f};
  bool jumped{false};
};

class TelemetrySystem final : public ISystem {
public:
  explicit TelemetrySystem(TelemetryConfig config);
  TelemetrySystem(const std::filesystem::path &output_dir,
                  std::string_view run_id = "default");
  ~TelemetrySystem() override;

  TelemetrySystem(const TelemetrySystem &) = delete;
  TelemetrySystem &operator=(const TelemetrySystem &) = delete;

  void tick(SimulationContext &context) override;
  // Called by the headless runner after SimulationApp::tick returns.
  void record_completed_frame(std::uint64_t tick, double duration_ms);
  StateDigestCoverage append_state_digest(StateDigestBuilder&) const override {
    return StateDigestCoverage::Observer;
  }
  [[nodiscard]] std::string_view name() const noexcept override {
    return name_;
  }

  void emit_spawn(double sim_time, const SpawnEventData &data);
  void emit_death(double sim_time, const DeathEventData &data);
  void emit_feeding(double sim_time, const FeedingEventData &data);
  // Performs the bounded-profile decision without constructing event payload data.
  [[nodiscard]] bool should_emit_feeding(std::uint32_t actor_id,
                                          double competition_pressure,
                                          double damage) noexcept;
  void emit_feeding(double sim_time, const FeedingEventData &data,
                    bool sample_already_checked);
  void emit_drink(double sim_time, const DrinkEventData &data);
  void emit_species_created(double sim_time, const SpeciesCreatedData &data);
  void emit_species_extinct(double sim_time, const SpeciesExtinctData &data);
  void emit_brain_output(double sim_time, const BrainOutputData &data);
  void emit_brain_prediction_sample(double sim_time,
                                    const BrainPredictionSampleData &data);
  void emit_brain_option_event(double sim_time,
                               const BrainOptionEventData &data);
  void emit_patch_memory_event(double sim_time,
                               const PatchMemoryEventData &data);
  void emit_actuation(double sim_time, const ActuationData &data);
  void emit_lineage(double sim_time, genetics::GenomeId child,
                    genetics::GenomeId parent_a, genetics::GenomeId parent_b,
                    bool asexual);
  void emit_lineage(double sim_time, const LineageLinkEventData &data);
  void emit_offspring_matured(double sim_time,
                              const OffspringMaturedEventData &data);
  void emit_offspring_cold_start(double sim_time,
                                 const OffspringColdStartEventData &data);
  void emit_offspring_first_feed(double sim_time,
                                 const OffspringFirstFeedEventData &data);
  void emit_traits(double sim_time, genetics::GenomeId genome_id,
                   const std::vector<float> &traits);
  void record_memory_grid(std::uint64_t tick, double sim_time,
                          const EcologicalMemoryTelemetry &telemetry,
                          const EcologicalMemoryConfig &config);
  void emit_patch_event(double sim_time, const PatchImpact &impact);
  void record_patch_snapshot(const PatchTelemetrySnapshot &snapshot);

  void record_event(TelemetryEventType type, std::uint64_t tick,
                    double sim_time, std::uint32_t entity_id,
                    std::uint32_t related_entity_id,
                    genetics::GenomeId genome_id, SpeciesId species_id,
                    std::string_view severity, std::string payload_json,
                    bool sample_already_checked = false);

  void force_snapshot(std::string reason);
  void flush();

  [[nodiscard]] const TelemetryConfig &config() const noexcept {
    return config_;
  }
  [[nodiscard]] const std::filesystem::path &database_path() const noexcept {
    return database_path_;
  }
  [[nodiscard]] std::uint64_t events_written_total() const noexcept {
    return events_written_total_;
  }
  [[nodiscard]] std::uint64_t events_dropped_total() const noexcept {
    return events_dropped_total_;
  }
  [[nodiscard]] std::uint64_t events_sampled_out_total() const noexcept {
    return events_sampled_out_total_;
  }

private:
  static constexpr std::string_view name_ = "telemetry";

  struct Impl;

  void RecordTick(SimulationContext &context);
  void RecordEnergyAccounting(SimulationContext &context);
  void RecordDiseaseSummary(SimulationContext &context);
  void RecordSystemTimings(SimulationContext &context);
  void RecordRuntimeMetrics(SimulationContext &context);
  void RecordReproductionFunnel(SimulationContext &context);
  void MaybeRecordEntitySnapshots(SimulationContext &context,
                                  std::string_view reason);
  void DetectAnomalies(SimulationContext &context);
  void RecordForagingVisits(SimulationContext &context);
  void HandleError(std::string_view operation, std::string_view message);
  [[nodiscard]] bool
  ShouldCaptureSample(double rate, std::uint32_t entity_id) const noexcept;

  TelemetryConfig config_{};
  std::filesystem::path database_path_{};
  Impl *impl_{nullptr};
  std::uint64_t tick_counter_{0};
  std::uint64_t prev_births_total_{0};
  std::uint64_t prev_deaths_total_{0};
  std::uint64_t prev_disease_infections_{0};
  std::uint64_t prev_disease_recoveries_{0};
  std::uint64_t prev_disease_deaths_{0};
  std::vector<std::uint32_t> disease_antigens_{};
  std::uint64_t prev_reproduction_energy_ok_total_{0};
  std::uint64_t prev_reproduction_timer_ok_total_{0};
  std::uint64_t prev_reproduction_ready_total_{0};
  std::uint64_t prev_reproduction_attempts_total_{0};
  std::uint64_t prev_reproduction_successes_total_{0};
  std::uint64_t prev_reproduction_blocked_density_total_{0};
  std::uint64_t prev_reproduction_blocked_mate_total_{0};
  std::uint64_t prev_reproduction_blocked_energy_total_{0};
  std::uint64_t prev_reproduction_blocked_feeding_total_{0};
  std::uint64_t events_written_total_{0};
  std::uint64_t events_dropped_total_{0};
  std::uint64_t events_sampled_out_total_{0};
  std::string forced_snapshot_reason_{};
  std::vector<std::size_t> recent_populations_{};
  std::vector<double> recent_tick_wall_ms_{};

  // One open patch visit per creature, sampled every kForagingSampleTicks. Telemetry-only
  // state: nothing in the simulation reads it.
  static constexpr std::uint64_t kForagingSampleTicks = 30;
  static constexpr std::size_t kForagingExitWindow = 20;  // samples: 10 s at 60 Hz
  struct ForagingVisit {
    std::uint32_t patch_id{0};
    std::uint64_t entry_tick{0};
    double entry_intake{0.0};
    double entry_biomass{0.0};
    std::array<double, kForagingExitWindow> intake_ring{};
    std::uint32_t samples{0};
    std::uint64_t seen_tick{0};
  };
  std::unordered_map<std::uint32_t, ForagingVisit> foraging_visits_{};
};

} // namespace evolution::sim
