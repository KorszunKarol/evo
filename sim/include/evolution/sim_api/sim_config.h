#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "evolution/sim/scenario_resolution.h"

namespace evolution::sim_api {

enum class ScenarioPreset {
    Default,
    Benchmark,
    Profile,
    MemoryAblation,
    MemoryShowcase,
};

struct SimConfig {
    double fixed_dt{1.0 / 60.0};
    std::uint32_t worker_count{0};
    bool serial_jobs{false};
    bool deterministic_parallel{true};
    ScenarioPreset preset{ScenarioPreset::Default};
    std::string scenario_name{};
    sim::ScenarioOverrides overrides{};
    std::optional<sim::TelemetryProfile> telemetry_profile{};
    std::optional<bool> telemetry_enabled{};
    bool enable_product_commands{true};
};

}  // namespace evolution::sim_api
