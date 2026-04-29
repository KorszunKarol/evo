/**
 * @file main.cpp
 * @brief Headless entry point for resolved evolution scenarios.
 */

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_resolution.h"

namespace {

void configure_log_level_from_env() {
    spdlog::set_level(spdlog::level::info);
    if (const char* v = std::getenv("EVOL_LOG_LEVEL"); v != nullptr && *v != '\0') {
        const std::string level(v);
        if (level == "trace") {
            spdlog::set_level(spdlog::level::trace);
        } else if (level == "debug") {
            spdlog::set_level(spdlog::level::debug);
        } else if (level == "info") {
            spdlog::set_level(spdlog::level::info);
        } else if (level == "warn" || level == "warning") {
            spdlog::set_level(spdlog::level::warn);
        } else if (level == "error") {
            spdlog::set_level(spdlog::level::err);
        } else if (level == "off") {
            spdlog::set_level(spdlog::level::off);
        } else {
            spdlog::warn("Invalid EVOL_LOG_LEVEL '{}'", level);
        }
    }
}

evolution::sim::SimulationConfig runtime_config_from_env() {
    evolution::sim::SimulationConfig sim_config{};
    if (const char* v = std::getenv("EVOL_WORKER_COUNT"); v != nullptr && *v != '\0') {
        try {
            sim_config.jobs.worker_count = static_cast<std::uint32_t>(std::stoul(v));
        } catch (...) {
            spdlog::warn("Invalid EVOL_WORKER_COUNT '{}'", v);
        }
    }
    if (const char* v = std::getenv("EVOL_JOBS_SERIAL"); v != nullptr && *v != '\0') {
        const std::string flag(v);
        sim_config.jobs.serial_mode = flag == "1" || flag == "true" || flag == "yes";
    }
    if (const char* v = std::getenv("EVOL_PERF_SUMMARY_INTERVAL_TICKS"); v != nullptr && *v != '\0') {
        try {
            sim_config.performance.summary_interval_ticks = std::max<std::uint64_t>(1, std::stoull(v));
        } catch (...) {
            spdlog::warn("Invalid EVOL_PERF_SUMMARY_INTERVAL_TICKS '{}'", v);
        }
    }
    return sim_config;
}

std::size_t steps_from_env() {
    std::size_t steps = 10800;
    if (const char* steps_env = std::getenv("SIM_STEPS"); steps_env != nullptr && *steps_env != '\0') {
        try {
            steps = static_cast<std::size_t>(std::stoull(steps_env));
        } catch (...) {
            spdlog::warn("Invalid SIM_STEPS value '{}', using default {}", steps_env, steps);
        }
    }
    return steps;
}

}  // namespace

int main() {
    using namespace evolution::sim;

    configure_log_level_from_env();
    spdlog::info("Launching evolution scenario");

    SimulationConfig sim_config = runtime_config_from_env();
    SimulationApp app(sim_config);
    evolution::genetics::GenomeStorage genome_storage;

    ScenarioRequest request = ScenarioRequest::from_environment();
    ResolvedScenario resolved = resolve_scenario(request);
    resolved.scenario.telemetry.resolved_runtime_fixed_dt = sim_config.fixed_dt;
    resolved.scenario.telemetry.resolved_runtime_worker_count = sim_config.jobs.worker_count;
    resolved.scenario.telemetry.resolved_runtime_serial_jobs = sim_config.jobs.serial_mode;
    resolved.scenario.telemetry.resolved_runtime_deterministic_parallel = sim_config.jobs.deterministic_parallel;
    resolved.provenance.json = scenario_provenance_json(resolved.scenario, resolved.provenance);
    resolved.scenario.telemetry.resolved_scenario_json = resolved.provenance.json;

    for (const ScenarioWarning& warning : resolved.provenance.warnings) {
        spdlog::warn("Scenario override warning for {}='{}': {}",
                     warning.name,
                     warning.value,
                     warning.message);
    }

    setup_scenario(app, genome_storage, resolved.scenario);

    const std::size_t steps = steps_from_env();
    spdlog::info("Using scenario '{}'", resolved.provenance.scenario_name);
    spdlog::info("Executing scenario for {} steps", steps);
    app.run_for_steps(steps);
    spdlog::info("Scenario complete at t={}s", app.simulation_time());
    return 0;
}
