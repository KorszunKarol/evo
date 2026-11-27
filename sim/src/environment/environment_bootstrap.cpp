#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/components/core.h"

#include <memory>

#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/soil_volume.h"

namespace evolution::sim {

void initialize_environment(entt::registry& registry, const EnvironmentConfig& config) {
    SimulationWorld inline_world{registry};
    initialize_environment(registry, inline_world, config);
}

void initialize_environment(entt::registry& registry,
                            SimulationWorld& world,
                            const EnvironmentConfig& config) {
    world.bind_registry(registry);

    auto terrain = std::make_unique<Terrain>(config.terrain);

    BiomeConfig biome_config = config.biome;
    biome_config.width_cells = terrain->width();
    biome_config.height_cells = terrain->height_cells();
    biome_config.cell_size = terrain->cell_size();
    auto biome_map = std::make_unique<BiomeMap>(biome_config, *terrain);

    WaterConfig water_config = config.water;
    water_config.width_cells = terrain->width();
    water_config.height_cells = terrain->height_cells();
    water_config.cell_size = terrain->cell_size();
    auto water_map = std::make_unique<WaterMap>(water_config, *terrain);

    SoilVolumeConfig vol_config;
    vol_config.width = config.soil.width_cells;
    vol_config.depth = config.soil.height_cells;
    vol_config.height = 1;
    vol_config.voxel_size = config.soil.cell_size;
    vol_config.diffusion_rate = config.soil.diffusion_rate;
    vol_config.max_nutrient = config.soil.max_nutrient;
    vol_config.regeneration_rate = config.soil.regeneration_rate;
    vol_config.baseline_nutrient = config.soil.baseline_nutrient;
    auto soil_volume = std::make_unique<SoilVolume>(vol_config);

    world.set_terrain(std::move(terrain));
    world.set_biome_map(std::move(biome_map));
    world.set_water_map(std::move(water_map));
    world.set_soil_volume(std::move(soil_volume));

    world.initialize_spatial_indexes(config.plant_spatial_cell_size);
    world.ensure_environment_stats();
}

}  // namespace evolution::sim
