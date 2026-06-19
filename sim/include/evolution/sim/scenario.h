#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/genome_ops.h"
#include "evolution/sim/adaptive_control_system.h"
#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

enum class InitialBrainKind : std::uint8_t {
    Any,
    MLP,
    NEAT,
    EvoRnn,
};

enum class MovementModel : std::uint8_t {
    LegacyImpulse,
    LocomotionV1,
};

struct CreatureHydrationConfig {
    bool enabled{false};
    double max_water{100.0};
    double basal_thirst_rate{0.05};
    double movement_thirst_scale{0.02};
    double drink_reach{1.5};
    double drink_rate{12.0};
    double drink_threshold{0.82};
    double critical_threshold{0.35};
    double dehydration_energy_drain{0.08};
    double dehydration_damage_rate{0.6};
    double lethal_dry_time_s{45.0};
};

struct PlantWaterEcologyConfig {
    bool enabled{false};
    double soil_water_max{10.0};
    double shore_recharge_radius{12.0};
    double rain_regen_rate{0.02};
    double evaporation_rate{0.005};
    std::uint32_t soil_update_interval_ticks{1};
    double plant_uptake_per_growth{0.04};
    double min_growth_multiplier{0.25};
    double max_growth_multiplier{1.20};
    double drought_stress_threshold{0.55};
};

struct WaterEcologyConfig {
    bool enabled{false};
    CreatureHydrationConfig creature_hydration{};
    PlantWaterEcologyConfig plant_water{};
    std::uint32_t telemetry_interval_ticks{120};
};

/**
 * @brief High-level configuration for running an evolution experiment.
 */
struct SimulationScenario {
    EnvironmentConfig environment{};        ///< Terrain/soil/plants configuration.
    genetics::ReproConfig reproduction{};   ///< Reproduction and mutation parameters.
    std::size_t initial_population{24};     ///< Number of randomly generated creatures at start.
    std::uint64_t genome_seed{2025};        ///< Seed for initial genome generation.
    std::uint64_t reproduction_seed{0xBEEFu}; ///< Global reproduction system seed.
    InitialBrainKind initial_brain_kind{InitialBrainKind::Any}; ///< Optional seed-population brain-family filter.
    bool enable_species_index{true};        ///< Run species clustering system.
    bool enable_population_system{true};    ///< Run population monitoring/control system.
    PopulationConfig population{};          ///< Population dynamics and safety-net configuration.
    TelemetryConfig telemetry{};           ///< SQLite telemetry capture configuration.
    double species_index_interval_s{5.0};  ///< Cadence for expensive species clustering updates.
    std::size_t species_index_max_genomes_per_tick{16}; ///< Amortized clustering budget; 0 means full pass.
    double stats_interval_s{2.0};          ///< Stats emission interval in seconds.
    bool enable_feeding_debug{false};      ///< Enables periodic feeding diagnostic logs.
    double feeding_debug_interval_s{5.0};  ///< Feeding debug log interval in seconds.
    bool enable_species_info_logs{false};  ///< Enables species index info-level clustering logs.
    AdaptiveControlConfig adaptive_control{}; ///< Closed-loop ecological control tuning.
    EcologicalSelectionConfig ecological_selection{}; ///< Shadow/active ecological selection tuning.
    double predation_damage_scale{1.0}; ///< Scalar for carnivore damage application.
    double predation_conversion_efficiency_scale{1.0}; ///< Scalar for carnivore harvest efficiency.
    double pursuit_timeout_scale{1.0}; ///< Scalar for pursuit timeout windows.
    double attack_cooldown_scale{1.0}; ///< Scalar for attack cooldown.
    double basal_rate_scale{2.0}; ///< Multiplier on basal metabolic drain (higher = faster starvation).
    double plant_growth_scale{0.18}; ///< Multiplier on plant nutrient-to-energy conversion.
    double max_age_seconds{160.0}; ///< Maximum creature age before death (0 = disabled).
    double starting_energy_fraction{0.70}; ///< Fraction of max_energy at birth.
    double feeding_rate_scale{1.0}; ///< Multiplier on phenotype feeding transfer rate.
    double reproduction_energy_threshold_scale{1.0}; ///< Multiplier on phenotype reproduction energy gate.
    bool heritable_diet{true}; ///< Use mass_density threshold for diet instead of hash.
    double forage_radius{128.0}; ///< Search radius for herbivore plant foraging (meters).
    double niche_competition_alpha{0.08}; ///< Strength of same-niche feeding competition (0 disables ablation).
    bool enable_personal_patch_memory{true}; ///< Attach bounded per-creature patch memory to new phenotypes.
    bool enable_option_persistence{true}; ///< Attach persistent option state to new phenotypes.
    bool enable_patch_sensors{true}; ///< Expose EcoPatchGrid signals to brain inputs.
    bool enable_patch_food_gradient_sensors{true}; ///< Expose patch-grid food opportunity gradient to brain inputs.
    bool enable_food_payoff_sensors{false}; ///< Expose reachable plant payoff gradients to brain inputs.
    bool enable_plant_defense_costs{true}; ///< Apply plant hardness/toxin/thorn costs in feeding.
    bool enable_reproduction_density_gate{true}; ///< Enforce local/global density reproduction gates.
    double motor_blend{0.0}; ///< 0.0 = full hardcoded foraging, 1.0 = full brain control.
    MovementModel movement_model{MovementModel::LegacyImpulse}; ///< Movement/action execution contract.
    bool brain_foraging{true}; ///< When true, BrainInferenceSystem overrides herbivore movement toward plants.
    BrainInferenceSystem::ForagingScaffoldMode foraging_scaffold{
        BrainInferenceSystem::ForagingScaffoldMode::FullOverride}; ///< Curriculum mode for legacy foraging help.
    BrainInferenceSystem::ForagingScaffoldMode water_movement_scaffold{
        BrainInferenceSystem::ForagingScaffoldMode::Off}; ///< Diagnostic water-navigation scaffold.
    bool asexual_fallback{true}; ///< When true, creatures clone themselves if no mate is found.
    std::uint32_t min_successful_feeds_for_reproduction{0}; ///< Lifetime successful feeds required before reproduction.
    std::uint32_t min_recent_successful_feeds_for_reproduction{0}; ///< Recent successful feeds required before reproduction.
    std::uint32_t successful_feed_window_ticks{0}; ///< Tick window for the recent feeding gate; 0 disables it.
    double predation_locomotion_pursuit_blend{0.0}; ///< LocomotionV1 predator steering assist, 0 keeps pure brain control.
    std::uint32_t vision_interval_ticks{1}; ///< Creature vision bucket interval; 1 updates every creature each tick.
    std::uint32_t brain_interval_ticks{1}; ///< Creature brain bucket interval; 1 preserves legacy brain accumulators.
    double max_perception_age_s{0.25}; ///< Maximum cached perception age accepted by brain consumers.
    EcologicalMemoryConfig ecological_memory{}; ///< Optional world-owned ecological trace field.
    PatchEcologyConfig patch_ecology{}; ///< Successional patch ecology substrate.
    WaterEcologyConfig water_ecology{}; ///< Optional hydration and plant-water ecology loop.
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
[[nodiscard]] SimulationScenario make_memory_ablation_scenario();
[[nodiscard]] SimulationScenario make_memory_showcase_scenario();
[[nodiscard]] SimulationScenario make_memory_microcosm_ablation_scenario();
[[nodiscard]] SimulationScenario make_memory_microcosm_showcase_scenario();
[[nodiscard]] SimulationScenario make_memory_patch_ablation_scenario();
[[nodiscard]] SimulationScenario make_memory_patch_showcase_scenario();
[[nodiscard]] SimulationScenario make_memory_patch_inputs_only_scenario();
[[nodiscard]] SimulationScenario make_memory_patch_heritable_scenario();
[[nodiscard]] SimulationScenario make_brain_delayed_regrowth_scenario();
[[nodiscard]] SimulationScenario make_brain_risky_feast_scenario();
[[nodiscard]] SimulationScenario make_brain_corpse_bloom_scenario();
[[nodiscard]] SimulationScenario make_brain_invisible_depletion_scenario();
[[nodiscard]] SimulationScenario make_brain_sparse_uniform_scenario();
[[nodiscard]] SimulationScenario make_brain_over_dense_scenario();
[[nodiscard]] SimulationScenario make_brain_random_memory_field_scenario();
[[nodiscard]] SimulationScenario make_brain_no_depletion_scenario();
[[nodiscard]] SimulationScenario make_water_ecology_scenario();
[[nodiscard]] SimulationScenario make_water_food_tradeoff_scenario();
[[nodiscard]] SimulationScenario make_patch_succession_microcosm_scenario();
[[nodiscard]] SimulationScenario make_patch_overgraze_recovery_scenario();
[[nodiscard]] SimulationScenario make_patch_mosaic_validation_scenario();
[[nodiscard]] SimulationScenario make_patch_autonomous_strategy_validation_scenario();
[[nodiscard]] SimulationScenario make_patch_autonomous_strategy_no_scaffold_scenario();
[[nodiscard]] SimulationScenario make_uniform_resource_negative_control_scenario();
[[nodiscard]] SimulationScenario make_patch_no_depletion_scenario();
[[nodiscard]] SimulationScenario make_patch_no_recovery_lag_scenario();
[[nodiscard]] SimulationScenario make_patch_no_succession_stage_scenario();
[[nodiscard]] SimulationScenario make_patch_no_corpse_nutrients_scenario();
[[nodiscard]] SimulationScenario make_patch_no_patch_sensors_scenario();
[[nodiscard]] SimulationScenario make_patch_no_personal_patch_memory_scenario();
[[nodiscard]] SimulationScenario make_patch_no_plant_defense_costs_scenario();
[[nodiscard]] SimulationScenario make_patch_no_reproduction_density_gate_scenario();

}  // namespace evolution::sim
