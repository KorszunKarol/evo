/**
 * @file main.cpp
 * @brief Headless entry point that runs the default evolution scenario harness.
 */

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"

int main() {
    using namespace evolution::sim;

    spdlog::set_level(spdlog::level::info);
    spdlog::info("Launching evolution scenario");

    SimulationApp app;
    evolution::genetics::GenomeStorage genome_storage;

    SimulationScenario scenario = make_default_scenario();

    if (const char* v = std::getenv("EVOL_BASAL_SCALE"); v && *v) {
        try { scenario.basal_rate_scale = std::stod(v); } catch (...) {}
    }
    if (const char* v = std::getenv("EVOL_PLANT_GROWTH_SCALE"); v && *v) {
        try { scenario.plant_growth_scale = std::stod(v); } catch (...) {}
    }
    if (const char* v = std::getenv("EVOL_MAX_AGE"); v && *v) {
        try { scenario.max_age_seconds = std::stod(v); } catch (...) {}
    }
    if (const char* v = std::getenv("EVOL_STARTING_ENERGY_FRAC"); v && *v) {
        try { scenario.starting_energy_fraction = std::clamp(std::stod(v), 0.05, 1.0); } catch (...) {}
    }
    if (const char* v = std::getenv("EVOL_HERITABLE_DIET"); v && *v) {
        scenario.heritable_diet = (std::string(v) == "1" || std::string(v) == "true");
    }
    if (const char* v = std::getenv("EVOL_FORAGE_RADIUS"); v && *v) {
        try { scenario.forage_radius = std::stod(v); } catch (...) {}
    }

    const std::string preset = std::getenv("SIM_PRESET") != nullptr ? std::getenv("SIM_PRESET") : "default";
    if (const char* out_dir = std::getenv("SIM_OUTPUT_DIR"); out_dir != nullptr && *out_dir != '\0') {
        scenario.telemetry.output_dir = out_dir;
    }
    if (const char* run_id = std::getenv("SIM_RUN_ID"); run_id != nullptr && *run_id != '\0') {
        scenario.telemetry.run_id = run_id;
    }
    if (const char* sampling = std::getenv("SIM_TELEMETRY_BRAIN_SAMPLE_RATE"); sampling != nullptr && *sampling != '\0') {
        try {
            scenario.telemetry.brain_trace_sample_rate = std::clamp(std::stod(sampling), 0.0, 1.0);
        } catch (...) {
            spdlog::warn("Invalid SIM_TELEMETRY_BRAIN_SAMPLE_RATE '{}', keeping default {}",
                         sampling,
                         scenario.telemetry.brain_trace_sample_rate);
        }
    }
    if (const char* movement_sampling = std::getenv("SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE");
        movement_sampling != nullptr && *movement_sampling != '\0') {
        try {
            scenario.telemetry.movement_trace_sample_rate = std::clamp(std::stod(movement_sampling), 0.0, 1.0);
        } catch (...) {
            spdlog::warn("Invalid SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE '{}', keeping default {}",
                         movement_sampling,
                         scenario.telemetry.movement_trace_sample_rate);
        }
    }
    if (const char* flush_ticks = std::getenv("SIM_TELEMETRY_FLUSH_INTERVAL_TICKS");
        flush_ticks != nullptr && *flush_ticks != '\0') {
        try {
            scenario.telemetry.flush_interval_ticks = static_cast<std::uint64_t>(std::stoull(flush_ticks));
        } catch (...) {
            spdlog::warn("Invalid SIM_TELEMETRY_FLUSH_INTERVAL_TICKS '{}', keeping default {}",
                         flush_ticks,
                         scenario.telemetry.flush_interval_ticks);
        }
    }
    if (const char* profile_env = std::getenv("SIM_TELEMETRY_PROFILE");
        profile_env != nullptr && *profile_env != '\0') {
        std::string mode(profile_env);
        std::transform(mode.begin(), mode.end(), mode.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (mode == "off") {
            scenario.telemetry.profile = TelemetryProfile::Off;
            scenario.telemetry.enabled = false;
        } else if (mode == "lean") {
            scenario.telemetry.profile = TelemetryProfile::Lean;
        } else if (mode == "standard") {
            scenario.telemetry.profile = TelemetryProfile::Standard;
        } else if (mode == "forensic") {
            scenario.telemetry.profile = TelemetryProfile::Forensic;
        } else {
            spdlog::warn("Invalid SIM_TELEMETRY_PROFILE '{}', expected off|lean|standard|forensic", profile_env);
        }
    }
    if (preset == "stability_low_resources") {
        scenario.environment.soil.regeneration_rate = 0.04F;
        scenario.environment.soil.baseline_nutrient = 3.0F;
        scenario.environment.plants.initial_count = 500;
    } else if (preset == "stability_high_density") {
        scenario.initial_population = 180;
        scenario.population.hard_cap = 2600;
        scenario.population.target_cap = 1800;
        scenario.population.max_carry_capacity = 1500;
        scenario.environment.plants.initial_count = 1400;
    } else if (preset == "stability_predator_pressure") {
        scenario.predation_damage_scale = 1.25;
        scenario.predation_conversion_efficiency_scale = 0.85;
        scenario.attack_cooldown_scale = 0.85;
    }

    setup_scenario(app, genome_storage, scenario);

    std::size_t kSteps = 10800;
    if (const char* steps_env = std::getenv("SIM_STEPS"); steps_env != nullptr && *steps_env != '\0') {
        try {
            kSteps = static_cast<std::size_t>(std::stoull(steps_env));
        } catch (...) {
            spdlog::warn("Invalid SIM_STEPS value '{}', using default {}", steps_env, kSteps);
        }
    }
    spdlog::info("Using preset '{}'", preset);
    spdlog::info("Executing scenario for {} steps", kSteps);
    app.run_for_steps(kSteps);
    spdlog::info("Scenario complete at t={}s", app.simulation_time());
    return 0;
}
