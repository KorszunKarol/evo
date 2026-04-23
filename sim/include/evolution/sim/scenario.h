#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/genome_ops.h"
#include "evolution/sim/adaptive_control_system.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

/**
 * @brief High-level configuration for running an evolution experiment.
 */
struct SimulationScenario {
    EnvironmentConfig environment{};        ///< Terrain/soil/plants configuration.
    genetics::ReproConfig reproduction{};   ///< Reproduction and mutation parameters.
    std::size_t initial_population{24};     ///< Number of randomly generated creatures at start.
    std::uint64_t genome_seed{2025};        ///< Seed for initial genome generation.
    std::uint64_t reproduction_seed{0xBEEFu}; ///< Global reproduction system seed.
    bool enable_species_index{true};        ///< Run species clustering system.
    bool enable_population_system{true};    ///< Run population monitoring/control system.
    PopulationConfig population{};          ///< Population dynamics and safety-net configuration.
    TelemetryConfig telemetry{};           ///< SQLite telemetry capture configuration.
    double species_index_interval_s{5.0};  ///< Cadence for expensive species clustering updates.
    double stats_interval_s{2.0};          ///< Stats emission interval in seconds.
    bool enable_feeding_debug{false};      ///< Enables periodic feeding diagnostic logs.
    double feeding_debug_interval_s{5.0};  ///< Feeding debug log interval in seconds.
    bool enable_species_info_logs{false};  ///< Enables species index info-level clustering logs.
    AdaptiveControlConfig adaptive_control{}; ///< Closed-loop ecological control tuning.
    double predation_damage_scale{1.0}; ///< Scalar for carnivore damage application.
    double predation_conversion_efficiency_scale{1.0}; ///< Scalar for carnivore harvest efficiency.
    double pursuit_timeout_scale{1.0}; ///< Scalar for pursuit timeout windows.
    double attack_cooldown_scale{1.0}; ///< Scalar for attack cooldown.
    double basal_rate_scale{2.0}; ///< Multiplier on basal metabolic drain (higher = faster starvation).
    double plant_growth_scale{0.18}; ///< Multiplier on plant nutrient-to-energy conversion.
    double max_age_seconds{160.0}; ///< Maximum creature age before death (0 = disabled).
    double starting_energy_fraction{0.70}; ///< Fraction of max_energy at birth.
    bool heritable_diet{true}; ///< Use mass_density threshold for diet instead of hash.
    double forage_radius{128.0}; ///< Search radius for herbivore plant foraging (meters).
    double motor_blend{0.0}; ///< 0.0 = full hardcoded foraging, 1.0 = full brain control.
    bool brain_foraging{true}; ///< When true, BrainInferenceSystem overrides herbivore movement toward plants.
    bool asexual_fallback{true}; ///< When true, creatures clone themselves if no mate is found.
};

/**
 * @brief Initializes the simulation app according to the supplied scenario.
 *
 * @param app Simulation application to configure.
 * @param storage Genome storage that outlives registered systems.
 * @param scenario Scenario configuration (environment + evolution settings).
 */
void setup_scenario(SimulationApp& app,
                    genetics::GenomeStorage& storage,
                    const SimulationScenario& scenario);

/**
 * @brief Seeds an initial population of randomly generated genomes.
 *
 * @param registry Registry receiving the entities.
 * @param storage Genome storage used to create genomes.
 * @param scenario Scenario configuration for spawn counts.
 */
void seed_initial_population(entt::registry& registry,
                              genetics::GenomeStorage& storage,
                              const SimulationScenario& scenario);
void seed_initial_population(entt::registry& registry,
                              SimulationWorld& world,
                              genetics::GenomeStorage& storage,
                              const SimulationScenario& scenario);

/**
 * @brief Preset: large-world default scenario (headless main entry).
 *
 * 512x512 terrain, 800 plants, 24 creatures, telemetry on, species indexing on.
 * Environment overrides (EVOL_BASAL_SCALE, EVOL_PLANT_GROWTH_SCALE, etc.)
 * should be applied after this preset.
 */
[[nodiscard]] SimulationScenario make_default_scenario();

/**
 * @brief Preset: evolutionary benchmark scenario.
 *
 * 144x144 terrain, 300 plants, 150 creatures, no telemetry, no species index.
 * Callers should set motor_blend and brain_foraging after this preset.
 */
[[nodiscard]] SimulationScenario make_benchmark_scenario();

/**
 * @brief Preset: lightweight profiler scenario.
 *
 * 144x144 terrain, 250 plants, 120 creatures, no telemetry, no species index.
 * Optimized for fast frame profiling.
 */
[[nodiscard]] SimulationScenario make_profile_scenario();

}  // namespace evolution::sim
