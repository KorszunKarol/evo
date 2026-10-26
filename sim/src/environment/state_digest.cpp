#include "evolution/sim/scenario.h"
#include "evolution/sim/state_digest.h"

#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/simulation_world.h"

namespace evolution::sim {

void append_state_digest(StateDigestBuilder& digest, const PlantWaterEcologyConfig& config) {
    const auto& [enabled, soil_water_max, shore_recharge_radius, rain_regen_rate, evaporation_rate,
        soil_update_interval_ticks, plant_uptake_per_growth, min_growth_multiplier,
        max_growth_multiplier, drought_stress_threshold, lethal_stress_time_s] = config;
    digest.fields(enabled, soil_water_max, shore_recharge_radius, rain_regen_rate, evaporation_rate,
        soil_update_interval_ticks, plant_uptake_per_growth, min_growth_multiplier,
        max_growth_multiplier, drought_stress_threshold, lethal_stress_time_s);
}

void append_state_digest(StateDigestBuilder& digest, const CreatureHydrationConfig& config) {
    const auto& [enabled, max_water, basal_thirst_rate, movement_thirst_scale, drink_reach, drink_rate,
        drink_threshold, critical_threshold, dehydration_energy_drain, dehydration_damage_rate,
        lethal_dry_time_s] = config;
    digest.fields(enabled, max_water, basal_thirst_rate, movement_thirst_scale, drink_reach, drink_rate,
        drink_threshold, critical_threshold, dehydration_energy_drain, dehydration_damage_rate,
        lethal_dry_time_s);
}

void append_state_digest(StateDigestBuilder& digest, const PrimaryProductionConfig& config) {
    const auto& [solar_day_length_s, minimum_light_fraction, nitrogen_per_energy,
        nitrogen_half_saturation, plant_development_enabled] = config;
    digest.fields(solar_day_length_s, minimum_light_fraction, nitrogen_per_energy, nitrogen_half_saturation, plant_development_enabled);
}

// Binding every field makes schema drift a compile error. Observation-only
// configuration is bound too, then deliberately excluded from scientific state.
void append_state_digest(StateDigestBuilder& digest, const TerrainConfig& config) {
    [[maybe_unused]] const auto& [
        width_cells, height_cells, cell_size, elevation_scale,
        seed, octaves, base_frequency, lacunarity,
        gain
    ] = config;
    digest.fields(
        width_cells, height_cells, cell_size, elevation_scale,
        seed, octaves, base_frequency, lacunarity,
        gain);
}

void append_state_digest(StateDigestBuilder& digest, const SoilConfig& config) {
    [[maybe_unused]] const auto& [
        width_cells, height_cells, cell_size, max_nutrient,
        diffusion_rate, regeneration_rate, baseline_nutrient
    ] = config;
    digest.fields(
        width_cells, height_cells, cell_size, max_nutrient,
        diffusion_rate, regeneration_rate, baseline_nutrient);
}

void append_state_digest(StateDigestBuilder& digest, const BiomeConfig& config) {
    [[maybe_unused]] const auto& [
        width_cells, height_cells, cell_size, seed,
        biome_count, octaves, base_frequency, lacunarity,
        gain, elevation_bias, alpine_threshold
    ] = config;
    digest.fields(
        width_cells, height_cells, cell_size, seed,
        biome_count, octaves, base_frequency, lacunarity,
        gain, elevation_bias, alpine_threshold);
}

void append_state_digest(StateDigestBuilder& digest, const WaterConfig& config) {
    [[maybe_unused]] const auto& [
        width_cells, height_cells, cell_size, seed,
        water_level_percentile, min_flow_accumulation, river_depth_scale, river_width_sigma,
        shore_band_max
    ] = config;
    digest.fields(
        width_cells, height_cells, cell_size, seed,
        water_level_percentile, min_flow_accumulation, river_depth_scale, river_width_sigma,
        shore_band_max);
}

void append_state_digest(StateDigestBuilder& digest, const PlantSpeciesTraits& config) {
    [[maybe_unused]] const auto& [
        energy_density, digestibility, hardness, toxicity,
        height, water_affinity, handling_time, thorn_damage,
        regrowth_efficiency, minimum_water
    ] = config;
    digest.fields(
        energy_density, digestibility, hardness, toxicity,
        height, water_affinity, handling_time, thorn_damage,
        regrowth_efficiency, minimum_water);
}

void append_state_digest(StateDigestBuilder& digest, const PlantSpecies& config) {
    [[maybe_unused]] const auto& [
        id, resource_bucket, growth_rate, max_energy,
        radius, seed_interval, seed_radius, establish_prob,
        biome_mask, zone_mask, aquatic_depth_min, shoreline_depth_max,
        shoreline_distance_min, shoreline_distance_max, traits, growth_form, crown_radius
    ] = config;
    digest.fields(
        id, resource_bucket, growth_rate, max_energy,
        radius, seed_interval, seed_radius, establish_prob,
        biome_mask, zone_mask, aquatic_depth_min, shoreline_depth_max,
        shoreline_distance_min, shoreline_distance_max, traits, growth_form, crown_radius);
}

void append_state_digest(StateDigestBuilder& digest, const SoilVolumeConfig& config) {
    [[maybe_unused]] const auto& [
        width, height, depth, voxel_size,
        diffusion_rate, max_nutrient, regeneration_rate, baseline_nutrient
    ] = config;
    digest.fields(
        width, height, depth, voxel_size,
        diffusion_rate, max_nutrient, regeneration_rate, baseline_nutrient);
}

void append_state_digest(StateDigestBuilder& digest, const EcologicalMemoryConfig& config) {
    [[maybe_unused]] const auto& [
        enabled, width_cells, height_cells, cell_size,
        half_life_s, diffusion, max_value, perception_influence,
        plant_growth_influence, behavior_influence, heritable_behavior_influence, randomize_perception_samples,
        random_field_seed, telemetry_interval_ticks
    ] = config;
    digest.fields(
        enabled, width_cells, height_cells, cell_size,
        half_life_s, diffusion, max_value, perception_influence,
        plant_growth_influence, behavior_influence, heritable_behavior_influence, randomize_perception_samples,
        random_field_seed);
}

void append_state_digest(StateDigestBuilder& digest, const PatchEcologyConfig& config) {
    [[maybe_unused]] const auto& [
        enabled, affect_plant_growth, affect_plant_seeding, enable_depletion,
        enable_recovery_lag, enable_succession_stage, enable_corpse_nutrients, cell_size,
        width_cells, height_cells, carrying_capacity_per_patch, grazing_short_half_life_s,
        grazing_long_half_life_s, corpse_half_life_s, danger_half_life_s, traffic_half_life_s,
        disturbance_half_life_s, update_interval_ticks, succession_interval_ticks, telemetry_interval_ticks,
        telemetry_top_patch_count, enable_canopy_competition
    ] = config;
    digest.fields(
        enabled, affect_plant_growth, affect_plant_seeding, enable_depletion,
        enable_recovery_lag, enable_succession_stage, enable_corpse_nutrients, cell_size,
        width_cells, height_cells, carrying_capacity_per_patch, grazing_short_half_life_s,
        grazing_long_half_life_s, corpse_half_life_s, danger_half_life_s, traffic_half_life_s,
        disturbance_half_life_s, update_interval_ticks, succession_interval_ticks, enable_canopy_competition);
}

void append_state_digest(StateDigestBuilder& digest, const PatchImpact& config) {
    [[maybe_unused]] const auto& [
        tick, patch_id, kind, source_entity_id,
        source_stable_id, target_entity_id, target_stable_id, lineage_id,
        founder_lineage, generation, plant_species_id, resource_guild,
        amount_milli, energy_milli, damage_milli, pre_stage,
        post_stage, pre_total_biomass, post_total_biomass, pre_grazing,
        post_grazing, pre_corpse, post_corpse, sequence
    ] = config;
    digest.fields(
        tick, patch_id, kind, source_entity_id,
        source_stable_id, target_entity_id, target_stable_id, lineage_id,
        founder_lineage, generation, plant_species_id, resource_guild,
        amount_milli, energy_milli, damage_milli, pre_stage,
        post_stage, pre_total_biomass, post_total_biomass, pre_grazing,
        post_grazing, pre_corpse, post_corpse, sequence);
}

void Terrain::append_state_digest(StateDigestBuilder& digest) const {
    [[maybe_unused]] const auto& [
        state_config, state_width_cells, state_height_cells, state_cell_size,
        state_inv_cell_size, state_samples, state_min_height, state_max_height
    ] = *this;
    digest.fields(state_config, state_width_cells, state_height_cells, state_cell_size, state_inv_cell_size,
                  state_samples, state_min_height, state_max_height);
}

void SoilGrid::append_state_digest(StateDigestBuilder& digest) const {
    [[maybe_unused]] const auto& [
        state_config, state_width, state_height, state_cell_size,
        state_inv_cell_size, state_nutrients, state_scratch, state_biome_idx_cache,
        state_biome_idx_cache_valid
    ] = *this;
    digest.fields(state_config, state_width, state_height, state_cell_size, state_inv_cell_size,
                  state_nutrients, state_biome_idx_cache_valid);
    if (state_biome_idx_cache_valid) digest.add(state_biome_idx_cache);
    // A valid biome cache is consumed without recomputation, so retain its values.
    // Diffusion overwrites scratch before swapping it into the authoritative field.
}

void BiomeMap::append_state_digest(StateDigestBuilder& digest) const {
    [[maybe_unused]] const auto& [
        state_config, state_width_cells, state_height_cells, state_cell_size,
        state_inv_cell_size, state_samples
    ] = *this;
    digest.fields(
        state_config, state_width_cells, state_height_cells, state_cell_size,
        state_samples);
}

void WaterMap::append_state_digest(StateDigestBuilder& digest) const {
    [[maybe_unused]] const auto& [
        state_config, state_width_cells, state_height_cells, state_cell_size,
        state_inv_cell_size, state_water_level, state_shore_band_max, state_depths,
        state_shore_distances, state_flow_accumulation
    ] = *this;
    digest.fields(state_config, state_width_cells, state_height_cells, state_cell_size, state_inv_cell_size,
                  state_water_level, state_shore_band_max, state_depths, state_shore_distances,
                  state_flow_accumulation);
}

void PlantSpeciesRegistry::append_state_digest(StateDigestBuilder& digest) const {
    [[maybe_unused]] const auto& [state_species] = *this;
    digest.add(state_species);
}

void SoilVolume::append_state_digest(StateDigestBuilder& digest) const {
    [[maybe_unused]] const auto& [
        state_config, state_nitrogen, state_phosphorus, state_potassium,
        state_ph, state_water, state_nitrogen_scratch, state_soil_water_active_columns,
        state_biome_idx_cache, state_biome_idx_cache_valid, state_cached_mean_nitrogen, state_mean_nitrogen_dirty
    ] = *this;
    digest.fields(state_config, state_nitrogen, state_phosphorus, state_potassium, state_ph, state_water,
                  state_soil_water_active_columns, state_biome_idx_cache_valid);
    if (state_biome_idx_cache_valid) digest.add(state_biome_idx_cache);
    // Exclude overwritten diffusion scratch and the lazy mean cache: merely
    // observing the mean must not change scientific-state identity.
}

void EcologicalMemoryField::append_state_digest(StateDigestBuilder& digest) const {
    [[maybe_unused]] const auto& [
        state_config, state_fields, state_scratch, state_deposited_interval,
        state_perception_samples_interval, state_plant_samples_interval
    ] = *this;
    digest.fields(state_config, state_fields);
    // Scratch is overwritten; deposited/sample interval counters are telemetry.
}

void EcoPatchGrid::append_state_digest(StateDigestBuilder& digest) const {
    [[maybe_unused]] const auto& [
        state_config, state_width, state_height, state_nutrient_fast,
        state_nutrient_slow, state_moisture, state_grazing_short, state_grazing_long,
        state_traffic, state_danger, state_corpse_nutrients, state_disturbance,
        state_biomass, state_canopy, state_food_field, state_food_field_scratch, state_food_field_prefix,
        state_food_field_support_cells, state_plant_count, state_consumer_demand_by_patch, state_recent_food_gain,
        state_recent_births, state_recent_deaths, state_stage, state_dirty,
        state_version, state_dirty_indices, state_queued_impacts, state_last_resolved_impacts,
        state_sequence_counter
    ] = *this;
    digest.fields(state_config, state_width, state_height, state_nutrient_fast, state_nutrient_slow, state_moisture,
                  state_grazing_short, state_grazing_long, state_traffic, state_danger, state_corpse_nutrients,
                  state_disturbance, state_biomass, state_canopy, state_food_field, state_food_field_support_cells,
                  state_plant_count, state_consumer_demand_by_patch, state_stage, state_queued_impacts, state_sequence_counter);
    // Exclude overwritten food-field work buffers and reporting-only interval,
    // dirty/version and last-resolved-impact records. Pending impacts are included.
}

std::vector<NamedStateDigest> digest_environment_state(const SimulationWorld& world) {
    std::vector<NamedStateDigest> result;
    const auto append = [&](std::string_view name, const auto* owner) {
        StateDigestBuilder digest;
        digest.add(owner != nullptr);
        if (owner != nullptr) owner->append_state_digest(digest);
        result.push_back({std::string(name), digest.finish()});
    };
    append("terrain", world.terrain());
    append("soil_grid", world.soil_grid());
    append("soil_volume", world.soil_volume());
    append("biomes", world.biome_map());
    append("water", world.water_map());
    append("plant_species", world.plant_species_registry());
    append("ecological_memory", world.ecological_memory());
    append("patch_ecology", world.eco_patch_grid());
    return result;
}

}  // namespace evolution::sim
