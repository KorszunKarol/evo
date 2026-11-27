#include "evolution/sim/scenario.h"
#include "evolution/sim/state_digest.h"

#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/environment/ecological_memory.h"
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

void Terrain::append_state_digest(StateDigestBuilder& digest) const {
    [[maybe_unused]] const auto& [
        state_config, state_width_cells, state_height_cells, state_cell_size,
        state_inv_cell_size, state_samples, state_min_height, state_max_height
    ] = *this;
    digest.fields(state_config, state_width_cells, state_height_cells, state_cell_size, state_inv_cell_size,
                  state_samples, state_min_height, state_max_height);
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

std::vector<NamedStateDigest> digest_environment_state(const SimulationWorld& world) {
    std::vector<NamedStateDigest> result;
    const auto append = [&](std::string_view name, const auto* owner) {
        StateDigestBuilder digest;
        digest.add(owner != nullptr);
        if (owner != nullptr) owner->append_state_digest(digest);
        result.push_back({std::string(name), digest.finish()});
    };
    append("terrain", world.terrain());
    append("soil_volume", world.soil_volume());
    append("biomes", world.biome_map());
    append("water", world.water_map());
    append("ecological_memory", world.ecological_memory());
    return result;
}

}  // namespace evolution::sim
