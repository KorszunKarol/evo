#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/genetics/genome_types.h"
#include "evolution/sim/math_types.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

using SpeciesId = std::uint32_t;

constexpr std::uint32_t TELEMETRY_SCHEMA_VERSION = 1;

enum class TelemetryProfile : std::uint8_t {
    Off,
    Lean,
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
    ACTUATION_APPLIED,
    MOVEMENT_METRIC,
    GENOME_TRAITS,
    LINEAGE_LINK,
    TICK_SNAPSHOT,
    POPULATION_RESCUE,
    OVERPOPULATION_CULL,
    REPRODUCTION_FUNNEL,
    ANOMALY,
};

enum class DeathCause : std::uint8_t {
    STARVATION,
    OLD_AGE,
    PREDATION,
    UNKNOWN,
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
    double brain_trace_sample_rate{0.02};
    double movement_trace_sample_rate{0.02};
    std::uint64_t flush_interval_ticks{60};
    std::size_t max_buffered_events{10000};
    bool fail_on_db_error{false};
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
};

struct DeathEventData {
    std::uint32_t entity_id{0};
    genetics::GenomeId genome_id{0};
    SpeciesId species_id{0};
    DeathCause cause{DeathCause::UNKNOWN};
    double age{0.0};
    double energy{0.0};
    double max_energy{0.0};
    float x{0.0f};
    float z{0.0f};
    std::uint32_t offspring_count{0};
    double fitness{0.0};
};

struct FeedingEventData {
    std::uint32_t actor_id{0};
    std::uint32_t target_id{0};
    genetics::GenomeId actor_genome{0};
    SpeciesId actor_species{0};
    bool is_carnivore{false};
    double energy_transferred{0.0};
    float actor_energy_before{0.0f};
    float target_energy_before{0.0f};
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
    float impulse_x{0.0f};
    float impulse_z{0.0f};
    bool jump{false};
    bool eat{false};
    bool attack{false};
    float hunger{0.0f};
    float energy_frac{0.0f};
    float speed{0.0f};
};

struct ActuationData {
    std::uint32_t entity_id{0};
    genetics::GenomeId genome_id{0};
    float force_x{0.0f};
    float force_z{0.0f};
    float movement_cost{0.0f};
    bool jumped{false};
};

struct RescueEventData {
    std::uint32_t before_count{0};
    std::uint32_t spawned{0};
    std::uint32_t after_count{0};
    std::uint32_t grace_ticks{0};
    float effective_min_viable{0.0f};
};

struct CullEventData {
    std::uint32_t before_count{0};
    std::uint32_t culled{0};
    std::uint32_t after_count{0};
    std::uint32_t hard_cap{0};
    std::uint32_t target_cap{0};
};

class TelemetrySystem final : public ISystem {
public:
    explicit TelemetrySystem(TelemetryConfig config);
    TelemetrySystem(const std::filesystem::path& output_dir, std::string_view run_id = "default");
    ~TelemetrySystem() override;

    TelemetrySystem(const TelemetrySystem&) = delete;
    TelemetrySystem& operator=(const TelemetrySystem&) = delete;

    void tick(SimulationContext& context) override;
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

    void emit_spawn(double sim_time, const SpawnEventData& data);
    void emit_death(double sim_time, const DeathEventData& data);
    void emit_feeding(double sim_time, const FeedingEventData& data);
    void emit_species_created(double sim_time, const SpeciesCreatedData& data);
    void emit_species_extinct(double sim_time, const SpeciesExtinctData& data);
    void emit_brain_output(double sim_time, const BrainOutputData& data);
    void emit_actuation(double sim_time, const ActuationData& data);
    void emit_rescue(double sim_time, const RescueEventData& data);
    void emit_cull(double sim_time, const CullEventData& data);
    void emit_lineage(double sim_time,
                      genetics::GenomeId child,
                      genetics::GenomeId parent_a,
                      genetics::GenomeId parent_b,
                      bool asexual);
    void emit_traits(double sim_time, genetics::GenomeId genome_id, const std::vector<float>& traits);

    void record_event(TelemetryEventType type,
                      std::uint64_t tick,
                      double sim_time,
                      std::uint32_t entity_id,
                      std::uint32_t related_entity_id,
                      genetics::GenomeId genome_id,
                      SpeciesId species_id,
                      std::string_view severity,
                      std::string payload_json);

    void force_snapshot(std::string reason);
    void flush();

    [[nodiscard]] const TelemetryConfig& config() const noexcept { return config_; }
    [[nodiscard]] const std::filesystem::path& database_path() const noexcept { return database_path_; }
    [[nodiscard]] std::uint64_t events_written_total() const noexcept { return events_written_total_; }
    [[nodiscard]] std::uint64_t events_dropped_total() const noexcept { return events_dropped_total_; }

private:
    static constexpr std::string_view name_ = "telemetry";

    struct Impl;

    void RecordTick(SimulationContext& context);
    void RecordSystemTimings(SimulationContext& context);
    void RecordReproductionFunnel(SimulationContext& context);
    void MaybeRecordEntitySnapshots(SimulationContext& context, std::string_view reason);
    void DetectAnomalies(SimulationContext& context);
    void HandleError(std::string_view operation, std::string_view message);
    [[nodiscard]] bool ShouldCaptureSample(double rate, std::uint32_t entity_id) const noexcept;

    TelemetryConfig config_{};
    std::filesystem::path database_path_{};
    Impl* impl_{nullptr};
    std::uint64_t tick_counter_{0};
    std::uint64_t prev_births_total_{0};
    std::uint64_t prev_deaths_total_{0};
    std::uint64_t events_written_total_{0};
    std::uint64_t events_dropped_total_{0};
    std::string forced_snapshot_reason_{};
    std::vector<std::size_t> recent_populations_{};
    std::vector<double> recent_tick_wall_ms_{};
};

}  // namespace evolution::sim
