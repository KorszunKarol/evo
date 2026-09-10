#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "evolution/sim/math_types.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class StateDigestBuilder;

enum class EcologicalMemoryTrace : std::uint8_t {
    Traffic = 0,
    Grazing = 1,
    Danger = 2,
    CorpseNutrients = 3,
    Count = 4,
};

constexpr std::size_t kEcologicalMemoryTraceCount =
    static_cast<std::size_t>(EcologicalMemoryTrace::Count);

struct EcologicalMemoryConfig {
    bool enabled{false};
    std::uint32_t width_cells{128};
    std::uint32_t height_cells{128};
    double cell_size{4.0};
    std::array<double, kEcologicalMemoryTraceCount> half_life_s{45.0, 90.0, 75.0, 120.0};
    std::array<double, kEcologicalMemoryTraceCount> diffusion{0.015, 0.010, 0.012, 0.018};
    std::array<double, kEcologicalMemoryTraceCount> max_value{10.0, 12.0, 15.0, 20.0};
    double perception_influence{1.0};
    double plant_growth_influence{0.12};
    double behavior_influence{0.10};
    bool heritable_behavior_influence{false};
    bool randomize_perception_samples{false};
    std::uint64_t random_field_seed{0xEC0106u};
    std::uint64_t telemetry_interval_ticks{300};
};

struct EcologicalMemorySample {
    double traffic{0.0};
    double grazing{0.0};
    double danger{0.0};
    double corpse_nutrients{0.0};
    double grazing_contrast{0.0};
    double danger_contrast{0.0};
    double corpse_nutrients_contrast{0.0};
    double danger_gradient_magnitude{0.0};
    double corpse_nutrients_gradient_magnitude{0.0};
    double nearest_grazing_bearing{0.0};
    double nearest_grazing_distance_norm{1.0};
    double nearest_danger_bearing{0.0};
    double nearest_danger_distance_norm{1.0};
    double nearest_corpse_bearing{0.0};
    double nearest_corpse_distance_norm{1.0};
};

struct EcologicalMemoryTraceSummary {
    double mean{0.0};
    double max{0.0};
    double p95{0.0};
    double deposited{0.0};
    std::uint32_t active_cells{0};
    Vec3 hotspot{0.0, 0.0, 0.0};
};

struct EcologicalMemoryTelemetry {
    std::array<EcologicalMemoryTraceSummary, kEcologicalMemoryTraceCount> traces{};
    double update_ms{0.0};
    std::uint64_t perception_samples{0};
    std::uint64_t plant_samples{0};
};

[[nodiscard]] std::string_view to_string(EcologicalMemoryTrace trace) noexcept;

class EcologicalMemoryField {
public:
    // Read-only completed-tick verification; excludes observation counters and scratch.
    void append_state_digest(StateDigestBuilder& digest) const;

    explicit EcologicalMemoryField(EcologicalMemoryConfig config);

    [[nodiscard]] const EcologicalMemoryConfig& config() const noexcept { return config_; }
    [[nodiscard]] bool enabled() const noexcept { return config_.enabled; }
    [[nodiscard]] std::uint32_t width() const noexcept { return config_.width_cells; }
    [[nodiscard]] std::uint32_t height() const noexcept { return config_.height_cells; }
    [[nodiscard]] double cell_size() const noexcept { return config_.cell_size; }

    void deposit(EcologicalMemoryTrace trace, const Vec3& position, double amount) noexcept;
    [[nodiscard]] double sample(EcologicalMemoryTrace trace, const Vec3& position) const noexcept;
    [[nodiscard]] EcologicalMemorySample sample_all(const Vec3& position, const Vec3& heading, double radius) const noexcept;
    void update(double dt);
    [[nodiscard]] EcologicalMemoryTelemetry summarize_and_reset_interval(double update_ms) noexcept;
    void record_perception_sample() noexcept { ++perception_samples_interval_; }
    void record_plant_sample() noexcept { ++plant_samples_interval_; }

private:
    [[nodiscard]] bool world_to_cell(const Vec3& position, std::uint32_t& x, std::uint32_t& z) const noexcept;
    [[nodiscard]] std::size_t index(std::uint32_t x, std::uint32_t z) const noexcept {
        return static_cast<std::size_t>(z) * config_.width_cells + x;
    }

    EcologicalMemoryConfig config_{};
    std::array<std::vector<float>, kEcologicalMemoryTraceCount> fields_{};
    std::array<std::vector<float>, kEcologicalMemoryTraceCount> scratch_{};
    std::array<double, kEcologicalMemoryTraceCount> deposited_interval_{};
    std::uint64_t perception_samples_interval_{0};
    std::uint64_t plant_samples_interval_{0};
};

class EcologicalMemorySystem final : public ISystem {
public:
    explicit EcologicalMemorySystem(EcologicalMemoryConfig config) noexcept;
    void tick(SimulationContext& context) override;
    [[nodiscard]] std::string_view name() const noexcept override { return "ecological_memory"; }

private:
    EcologicalMemoryConfig config_{};
};

}  // namespace evolution::sim
