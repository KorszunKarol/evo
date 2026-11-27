#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/genome_ops.h"
#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/scent_field.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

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
    double rain_regen_rate{0.02}; ///< Fractional relaxation rate toward climate field capacity (1/s).
    double evaporation_rate{0.005}; ///< Fractional water-loss rate (1/s).
    std::uint32_t soil_update_interval_ticks{1};
    double plant_uptake_per_growth{0.04};
    double min_growth_multiplier{0.25};
    double max_growth_multiplier{1.20};
    double drought_stress_threshold{0.55};
    double lethal_stress_time_s{0.0}; ///< 0 preserves experiments without stress mortality.
};

struct WaterEcologyConfig {
    bool enabled{false};
    CreatureHydrationConfig creature_hydration{};
    PlantWaterEcologyConfig plant_water{};
    std::uint32_t telemetry_interval_ticks{120};
};

struct PrimaryProductionConfig {
    // Net primary production (NPP) injects external light energy. Plant
    // respiration is therefore already excluded and is not charged again.
    double solar_day_length_s{600.0};
    double minimum_light_fraction{0.15};
    double nitrogen_per_energy{0.02};
    double nitrogen_half_saturation{0.50};
    bool plant_development_enabled{false};
};

/**
 * @brief High-level configuration for running an evolution experiment.
 */
struct SimulationScenario {
    DiseaseConfig disease{};
    /// Canonical scent: trails and air odour, two signal timescales, intermittent wind and
    /// fold-change sensing.
    ScentConfig scent = [] {
        ScentConfig config{};
        config.enabled = true;
        config.two_scale_signals = true;
        config.intermittent_wind = true;
        config.fold_change_scent = true;
        return config;
    }();
    CarcassConfig carcasses{};              ///< EVOL_CARCASSES (off by default).
    bool paid_bodies{false};                ///< EVOL_PAID_BODIES: tissue is built from the reserve.
    EnvironmentConfig environment{};        ///< Terrain/soil/plants configuration.
    genetics::ReproConfig reproduction{};   ///< Reproduction and mutation parameters.
    std::size_t initial_population{24};     ///< Number of randomly generated creatures at start.
    std::filesystem::path imported_genome_cohort{}; ///< Optional founder cohort file for cold-transfer runs.
    bool mature_initial_founders{true};      ///< Spawn bootstrap founders at their first reproductive life stage.
    std::uint64_t genome_seed{2025};        ///< Seed for initial genome generation.
    std::uint64_t reproduction_seed{0xBEEFu}; ///< Global reproduction system seed.
    bool freeze_evolution{false};             ///< Exact-clone offspring control: disables crossover and mutation.
    bool enable_species_index{true};        ///< Run species clustering system.
    bool enable_population_system{true};    ///< Run population monitoring/control system.
    PopulationConfig population{};          ///< Population dynamics and safety-net configuration.
    TelemetryConfig telemetry{};           ///< SQLite telemetry capture configuration.
    PrimaryProductionConfig primary_production{}; ///< NPP and stoichiometric mineral limitation.
    double species_index_interval_s{5.0};  ///< Cadence for expensive species clustering updates.
    std::size_t species_index_max_genomes_per_tick{16}; ///< Amortized clustering budget; 0 means full pass.
    double stats_interval_s{2.0};          ///< Stats emission interval in seconds.
    bool enable_feeding_debug{false};      ///< Enables periodic feeding diagnostic logs.
    double feeding_debug_interval_s{5.0};  ///< Feeding debug log interval in seconds.
    bool enable_species_info_logs{false};  ///< Enables species index info-level clustering logs.
    double predation_damage_scale{1.0}; ///< Scalar for carnivore damage application.
    double predation_conversion_efficiency_scale{1.0}; ///< Scalar for carnivore harvest efficiency.
    double pursuit_timeout_scale{1.0}; ///< Scalar for pursuit timeout windows.
    /// Experiment switches (predator-prey stability study): scale on how far a predator
    /// senses and acquires prey (encounter rate ~ radius); exact founder carnivore count
    /// (-1 = whatever the random founders are).
    double predation_engage_distance_scale{1.0};
    int founder_carnivores{-1};
    /// Experiment switches (persisting predator-prey baseline). Defaults keep current behaviour.
    bool cross_diet_mating{true};         ///< When false, a herbivore and a carnivore cannot mate.
    /// Founders' reserve horizon gene, uniform in [min, max] seconds. Max < 0 (default): founders
    /// carry no gene and parents keep the legacy reserve.
    bool ray_prey_sense{false};    ///< Predator target and prey threat from own rays, not the engine.
    bool canopy_stealth{false};    ///< Predator or prey under canopy cover c is seen only within R(1-c).
    bool biomechanics_v2_enabled{true}; ///< Conserved gram/microjoule bodies; carcasses come with them.
    bool game_trails{true};        ///< Walked ground compacts into trails: cheaper gait, thinner low cover.
    bool flora_v3_enabled{true};   ///< FloraV3 seven-locus canopy ledger; replaces legacy plants.
    bool juveniles_are_prey{false}; ///< When true, juveniles can be hunted.
    bool ray_mate_cue{false};       ///< Ready-mate cue only from mates the animal's rays end on.
    double repair_rate_per_min{0.0}; ///< Health regained per minute at body-building energy cost.
    BrainContractVersion brain_contract{BrainContractVersion::RawOpticsV1};
    bool ray_food_sense{false};      ///< Plant traits only from plants in view or reach; no biomass compass.
    bool scripted_drives{true};      ///< Hand-written steering drives after the network, and the graze brace.
    bool courtship_action{false};    ///< Pairing needs both brains' courtship output (option 5) on.
    double reserve_horizon_founder_min_s{-1.0};
    double reserve_horizon_founder_max_s{-1.0};
    bool predation_carnivore_prey{false}; ///< When true, carnivores can be hunted like any other animal.
    bool carnivores_allowed{true};        ///< When false, no animal develops the carnivore diet.
    double attack_cooldown_scale{1.0}; ///< Scalar for attack cooldown.
    double basal_rate_scale{2.0}; ///< Multiplier on basal metabolic drain (higher = faster starvation).
    double plant_growth_scale{0.18}; ///< Multiplier on potential external-light capture by plants.
    double max_age_seconds{160.0}; ///< Maximum creature age before death (0 = disabled).
    double starting_energy_fraction{0.70}; ///< Fraction of max_energy at birth.
    double feeding_rate_scale{1.0}; ///< Multiplier on phenotype feeding transfer rate.
    double reproduction_energy_threshold_scale{1.0}; ///< Legacy compatibility scale; funded V2 offspring use conserved escrow budgets.
    double asexual_offspring_start_energy_fraction{0.40}; ///< Child max-energy fraction funded by asexual reproduction.
    double sexual_offspring_start_energy_fraction{0.45}; ///< Child max-energy fraction funded by sexual reproduction.
    bool heritable_diet{true}; ///< Use mass_density threshold for diet instead of hash.
    bool morphology_neutral{false}; ///< Control: body plans are inherited but have the reference body's physics.
    double forage_radius{128.0}; ///< Search radius for herbivore plant foraging (meters).
    double niche_competition_alpha{0.08}; ///< Strength of same-niche feeding competition (0 disables ablation).
    bool enable_personal_patch_memory{true}; ///< Attach bounded per-creature patch memory to new phenotypes.
    bool enable_patch_sensors{true}; ///< Expose EcoPatchGrid signals to brain inputs.
    bool enable_patch_food_gradient_sensors{true}; ///< Expose patch-grid food opportunity gradient to brain inputs.
    bool enable_food_payoff_sensors{false}; ///< Expose reachable plant payoff gradients to brain inputs.
    bool enable_plant_defense_costs{true}; ///< Apply plant hardness/toxin/thorn costs in feeding.
    bool enable_reproduction_density_gate{true}; ///< Enforce local/global density reproduction gates.
    bool asexual_fallback{true}; ///< When true, creatures clone themselves if no mate is found.
    std::uint32_t min_successful_feeds_for_reproduction{0}; ///< Lifetime successful feeds required before reproduction.
    std::uint32_t min_recent_successful_feeds_for_reproduction{0}; ///< Recent successful feeds required before reproduction.
    std::uint32_t successful_feed_window_ticks{0}; ///< Tick window for the recent feeding gate; 0 disables it.
    bool require_brain_attributed_feeds_for_reproduction{false}; ///< Reproduction feeding gates count only brain-sourced successful feeds.
    double predation_locomotion_pursuit_blend{0.0}; ///< LocomotionV1 predator steering assist, 0 keeps pure brain control.
    std::uint32_t plant_growth_interval_ticks{6}; ///< PlantGrowthSystem cadence (accumulated dt).
    PlantEvolutionConfig plant_evolution{};        ///< Heritable plant traits, fruit, gut dispersal.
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
 * @brief Export the currently alive creature genomes to a cohort file.
 *
 * @param registry Source registry after a run.
 * @param storage Genome storage containing the referenced serialized genomes.
 * @param path Destination binary cohort path.
 * @param max_count Optional cap on exported alive genomes; 0 exports every distinct alive genome.
 * @return Number of genomes written.
 * @throws std::runtime_error on missing genomes or I/O failure.
 */
std::size_t export_alive_genome_cohort(const entt::registry& registry,
                                       const genetics::GenomeStorage& storage,
                                       const std::filesystem::path& path,
                                       std::size_t max_count = 0);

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
 */
[[nodiscard]] SimulationScenario make_benchmark_scenario();

/**
 * @brief Preset: lightweight profiler scenario.
 *
 * 144x144 terrain, 250 plants, 120 creatures, no telemetry, no species index.
 * Optimized for fast frame profiling.
 */
[[nodiscard]] SimulationScenario make_profile_scenario();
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
