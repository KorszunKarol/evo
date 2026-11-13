#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "evolution/sim/scenario_resolution.h"

namespace evolution::sim_api {

struct SimConfig {
    double fixed_dt{1.0 / 60.0};
    std::uint32_t worker_count{0};
    bool serial_jobs{false};
    std::string scenario_name{"default"};
    sim::ScenarioOverrides overrides{};
    /// Named switches as the headless runs take them from the environment (EVOL_SCENT=1, ...).
    std::vector<sim::ScenarioOverrideRecord> raw_overrides{};
    std::optional<sim::TelemetryProfile> telemetry_profile{};
    std::optional<bool> telemetry_enabled{};
    bool enable_product_commands{true};
};

}  // namespace evolution::sim_api
