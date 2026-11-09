#include "evolution/sim/scenario_registry.h"

#include <array>
#include <stdexcept>

namespace evolution::sim {

namespace {

[[nodiscard]] SimulationScenario make_stability_low_resources_scenario() {
    SimulationScenario scenario = make_default_scenario();
    scenario.environment.soil.regeneration_rate = 0.04F;
    scenario.environment.soil.baseline_nutrient = 3.0F;
    scenario.environment.plants.initial_count = 500;
    return scenario;
}

[[nodiscard]] SimulationScenario make_product_viewer_scenario() {
    SimulationScenario scenario = make_default_scenario();
    scenario.disease.enabled = true;
    // Interactive product world: big enough to roam, forage between patchy food,
    // flee and hold territory (was 64 m: ~60 body lengths for up to 180 bodies,
    // a plant every 0.27 m, so nothing had a reason to move); small enough for
    // the viewer's close camera and a 60 fps frame.
    scenario.environment.terrain.width_cells = 160;
    scenario.environment.terrain.height_cells = 160;
    scenario.environment.terrain.cell_size = 1.0;
    scenario.environment.terrain.elevation_scale = 11.0;
    scenario.environment.terrain.octaves = 5;
    scenario.environment.terrain.base_frequency = 0.022;
    scenario.environment.biome.base_frequency = 0.022;
    scenario.environment.soil.width_cells = 80;
    scenario.environment.soil.height_cells = 80;
    scenario.environment.soil.cell_size = 2.0;
    // Patchy food: dense stands separated by open ground to cross.
    scenario.environment.plants.patch_count = 28;
    scenario.environment.plants.patch_radius = 10.0;
    scenario.initial_population = 60;
    scenario.environment.plants.initial_count = 4200;
    scenario.population.min_viable_population = 16;
    scenario.population.max_carry_capacity = 360;
    scenario.population.target_cap = 280;
    scenario.population.hard_cap = 520;
    // Capacity above the seeded stand so plants reproduce, spread and compete
    // (800 < 1680 seeded froze the plant layer at its initial count).
    scenario.population.plant_soft_capacity = 6000;
    scenario.population.plant_high_pressure_capacity = 8000;
    scenario.stats_interval_s = 99999.0;
    scenario.telemetry.enabled = false;
    scenario.telemetry.profile = TelemetryProfile::Off;
    scenario.basal_rate_scale = 0.75;
    scenario.plant_growth_scale = 0.08;
    scenario.primary_production.plant_development_enabled = true;
    scenario.patch_ecology.enable_canopy_competition = true;
    scenario.patch_ecology.carrying_capacity_per_patch = 320.0;
    scenario.water_ecology.plant_water.lethal_stress_time_s = 240.0;
    scenario.max_age_seconds = 900.0;
    scenario.species_index_interval_s = 12.0;
    scenario.vision_interval_ticks = 3;
    scenario.brain_interval_ticks = 3;
    scenario.max_perception_age_s = 0.25;
    return scenario;
}

[[nodiscard]] SimulationScenario make_stability_high_density_scenario() {
    SimulationScenario scenario = make_default_scenario();
    scenario.initial_population = 180;
    scenario.population.hard_cap = 10000;
    scenario.population.target_cap = 5000;
    scenario.population.max_carry_capacity = 4500;
    scenario.environment.plants.initial_count = 1400;
    scenario.enable_population_system = false;
    scenario.vision_interval_ticks = 6;
    scenario.brain_interval_ticks = 10;
    scenario.max_perception_age_s = 0.25;
    return scenario;
}

[[nodiscard]] SimulationScenario make_stability_predator_pressure_scenario() {
    SimulationScenario scenario = make_default_scenario();
    scenario.predation_damage_scale = 1.25;
    scenario.predation_conversion_efficiency_scale = 0.85;
    scenario.attack_cooldown_scale = 0.85;
    return scenario;
}

[[nodiscard]] SimulationScenario make_toxic_world_scenario() {
    SimulationScenario scenario = make_default_scenario();
    scenario.environment.plants.initial_count = 1200;
    scenario.environment.biome.biome_count = 3;
    scenario.environment.biome.elevation_bias = 0.1;
    scenario.environment.biome.base_frequency = 0.0045;
    scenario.environment.water.water_level_percentile = 0.32;
    scenario.environment.water.shore_band_max = 3.0;
    scenario.niche_competition_alpha = 0.10;
    return scenario;
}

[[nodiscard]] SimulationScenario make_thorn_world_scenario() {
    SimulationScenario scenario = make_default_scenario();
    scenario.environment.plants.initial_count = 1200;
    scenario.environment.biome.biome_count = 2;
    scenario.environment.biome.elevation_bias = 0.0;
    scenario.environment.water.water_level_percentile = 0.18;
    scenario.environment.water.min_flow_accumulation = 900.0;
    scenario.niche_competition_alpha = 0.10;
    return scenario;
}

[[nodiscard]] SimulationScenario make_shoreline_world_scenario() {
    SimulationScenario scenario = make_default_scenario();
    scenario.environment.plants.initial_count = 1300;
    scenario.environment.biome.biome_count = 3;
    scenario.environment.water.water_level_percentile = 0.42;
    scenario.environment.water.river_depth_scale = 1.15;
    scenario.environment.water.river_width_sigma = 2.2;
    scenario.environment.water.shore_band_max = 4.0;
    scenario.niche_competition_alpha = 0.09;
    return scenario;
}

constexpr std::array<ScenarioDefinition, 42> kScenarios{{
    {"default", ScenarioCategory::Product, ScenarioStability::Stable, "Interactive product default", "", make_default_scenario},
    {"product_viewer", ScenarioCategory::Product, ScenarioStability::Experimental, "Slower interactive viewer scenario", "", make_product_viewer_scenario},
    {"benchmark", ScenarioCategory::Benchmark, ScenarioStability::Stable, "Headless benchmark scenario", "", make_benchmark_scenario},
    {"profile", ScenarioCategory::Benchmark, ScenarioStability::Stable, "Lightweight profiler scenario", "", make_profile_scenario},
    {"memory_ablation", ScenarioCategory::Research, ScenarioStability::Stable, "Ecological memory ablation", "", make_memory_ablation_scenario},
    {"memory_showcase", ScenarioCategory::Research, ScenarioStability::Stable, "Ecological memory showcase", "", make_memory_showcase_scenario},
    {"memory_microcosm_ablation", ScenarioCategory::Research, ScenarioStability::Stable, "Compact memory microcosm ablation", "", make_memory_microcosm_ablation_scenario},
    {"memory_microcosm_showcase", ScenarioCategory::Research, ScenarioStability::Stable, "Compact memory microcosm showcase", "", make_memory_microcosm_showcase_scenario},
    {"memory_patch_ablation", ScenarioCategory::Research, ScenarioStability::Stable, "Patch-memory ablation", "", make_memory_patch_ablation_scenario},
    {"memory_patch_showcase", ScenarioCategory::Research, ScenarioStability::Stable, "Patch-memory showcase", "", make_memory_patch_showcase_scenario},
    {"memory_patch_inputs_only", ScenarioCategory::Research, ScenarioStability::Stable, "Patch-memory input-only scaffold", "", make_memory_patch_inputs_only_scenario},
    {"memory_patch_heritable", ScenarioCategory::Research, ScenarioStability::Stable, "Heritable patch-memory scenario", "", make_memory_patch_heritable_scenario},
    {"brain_delayed_regrowth", ScenarioCategory::Research, ScenarioStability::Experimental, "Delayed-regrowth brain microcosm", "", make_brain_delayed_regrowth_scenario},
    {"brain_risky_feast", ScenarioCategory::Research, ScenarioStability::Experimental, "Risky-feast brain microcosm", "", make_brain_risky_feast_scenario},
    {"brain_corpse_bloom", ScenarioCategory::Research, ScenarioStability::Experimental, "Corpse-bloom brain microcosm", "", make_brain_corpse_bloom_scenario},
    {"brain_invisible_depletion", ScenarioCategory::Research, ScenarioStability::Experimental, "Invisible-depletion brain microcosm", "", make_brain_invisible_depletion_scenario},
    {"brain_sparse_uniform", ScenarioCategory::Research, ScenarioStability::Experimental, "Sparse-uniform brain microcosm", "", make_brain_sparse_uniform_scenario},
    {"brain_over_dense", ScenarioCategory::Research, ScenarioStability::Experimental, "Over-dense brain microcosm", "", make_brain_over_dense_scenario},
    {"brain_random_memory_field", ScenarioCategory::Research, ScenarioStability::Experimental, "Random memory-field brain microcosm", "", make_brain_random_memory_field_scenario},
    {"brain_no_depletion", ScenarioCategory::Research, ScenarioStability::Experimental, "No-depletion brain microcosm", "", make_brain_no_depletion_scenario},
    {"water_ecology", ScenarioCategory::Validation, ScenarioStability::Stable, "Water ecology scenario", "water_ecology", make_water_ecology_scenario},
    {"water_food_tradeoff", ScenarioCategory::Validation, ScenarioStability::Stable, "Water-food tradeoff validation scenario", "water_food_tradeoff_matrix", make_water_food_tradeoff_scenario},
    {"patch_succession_microcosm", ScenarioCategory::Validation, ScenarioStability::Experimental, "Patch succession validation microcosm", "patch_ecology_validation", make_patch_succession_microcosm_scenario},
    {"patch_overgraze_recovery", ScenarioCategory::Validation, ScenarioStability::Experimental, "Patch overgrazing and recovery validation", "patch_ecology_validation", make_patch_overgraze_recovery_scenario},
    {"patch_mosaic_validation", ScenarioCategory::Validation, ScenarioStability::Experimental, "Patch mosaic downstream validation", "patch_ecology_validation", make_patch_mosaic_validation_scenario},
    {"patch_autonomous_strategy_validation", ScenarioCategory::Validation, ScenarioStability::Experimental, "Costed autonomous patch strategy validation with input-only scaffold", "patch_ecology_validation", make_patch_autonomous_strategy_validation_scenario},
    {"patch_autonomous_strategy_no_scaffold", ScenarioCategory::Validation, ScenarioStability::Experimental, "Costed autonomous patch strategy validation without foraging scaffold", "patch_ecology_validation", make_patch_autonomous_strategy_no_scaffold_scenario},
    {"uniform_resource_negative_control", ScenarioCategory::Validation, ScenarioStability::Experimental, "Uniform resource negative control for patch ecology", "patch_ecology_validation", make_uniform_resource_negative_control_scenario},
    {"patch_no_depletion", ScenarioCategory::Validation, ScenarioStability::Experimental, "Patch ecology ablation without depletion", "patch_ecology_ablations", make_patch_no_depletion_scenario},
    {"patch_no_recovery_lag", ScenarioCategory::Validation, ScenarioStability::Experimental, "Patch ecology ablation without recovery lag", "patch_ecology_ablations", make_patch_no_recovery_lag_scenario},
    {"patch_no_succession_stage", ScenarioCategory::Validation, ScenarioStability::Experimental, "Patch ecology ablation without succession stages", "patch_ecology_ablations", make_patch_no_succession_stage_scenario},
    {"patch_no_corpse_nutrients", ScenarioCategory::Validation, ScenarioStability::Experimental, "Patch ecology ablation without corpse nutrients", "patch_ecology_ablations", make_patch_no_corpse_nutrients_scenario},
    {"patch_no_patch_sensors", ScenarioCategory::Validation, ScenarioStability::Experimental, "Patch ecology ablation without patch sensor inputs", "patch_ecology_ablations", make_patch_no_patch_sensors_scenario},
    {"patch_no_personal_patch_memory", ScenarioCategory::Validation, ScenarioStability::Experimental, "Patch ecology ablation without personal patch memory", "patch_ecology_ablations", make_patch_no_personal_patch_memory_scenario},
    {"patch_no_plant_defense_costs", ScenarioCategory::Validation, ScenarioStability::Experimental, "Patch ecology ablation without plant defense costs", "patch_ecology_ablations", make_patch_no_plant_defense_costs_scenario},
    {"patch_no_reproduction_density_gate", ScenarioCategory::Validation, ScenarioStability::Experimental, "Patch ecology ablation without reproduction density gates", "patch_ecology_ablations", make_patch_no_reproduction_density_gate_scenario},
    {"stability_low_resources", ScenarioCategory::Validation, ScenarioStability::Stable, "Low-resource stability validation", "", make_stability_low_resources_scenario},
    {"stability_high_density", ScenarioCategory::Benchmark, ScenarioStability::Stable, "High-density stability benchmark", "", make_stability_high_density_scenario},
    {"stability_predator_pressure", ScenarioCategory::Validation, ScenarioStability::Stable, "Predator-pressure stability validation", "", make_stability_predator_pressure_scenario},
    {"toxic_world", ScenarioCategory::Research, ScenarioStability::Experimental, "Toxic-resource research world", "", make_toxic_world_scenario},
    {"thorn_world", ScenarioCategory::Research, ScenarioStability::Experimental, "Thorn-resource research world", "", make_thorn_world_scenario},
    {"shoreline_world", ScenarioCategory::Research, ScenarioStability::Experimental, "Shoreline-resource research world", "", make_shoreline_world_scenario},
}};

}  // namespace

std::string_view to_string(ScenarioCategory category) noexcept {
    switch (category) {
        case ScenarioCategory::Product: return "Product";
        case ScenarioCategory::Validation: return "Validation";
        case ScenarioCategory::Research: return "Research";
        case ScenarioCategory::Benchmark: return "Benchmark";
    }
    return "Product";
}

std::string_view to_string(ScenarioStability stability) noexcept {
    switch (stability) {
        case ScenarioStability::Stable: return "Stable";
        case ScenarioStability::Experimental: return "Experimental";
        case ScenarioStability::Deprecated: return "Deprecated";
    }
    return "Stable";
}

std::span<const ScenarioDefinition> scenario_definitions() noexcept {
    return kScenarios;
}

const ScenarioDefinition* find_scenario_definition(std::string_view name) noexcept {
    for (const ScenarioDefinition& definition : kScenarios) {
        if (definition.name == name) {
            return &definition;
        }
    }
    return nullptr;
}

SimulationScenario make_registered_scenario(std::string_view name) {
    const ScenarioDefinition* definition = find_scenario_definition(name);
    if (definition == nullptr) {
        throw std::invalid_argument("unknown scenario name");
    }
    return definition->factory();
}

}  // namespace evolution::sim
