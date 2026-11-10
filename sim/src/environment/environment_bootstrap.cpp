#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/plant_genetics.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/plant.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <vector>

#include <spdlog/spdlog.h>

#include "evolution/sim/environment/plant_structure.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/soil_volume.h"

namespace evolution::sim {

namespace {

[[nodiscard]] bool should_place_on_normal(const Vec3& normal) noexcept {
    constexpr double min_dot = 0.45;  // Reject slopes steeper than ~63 degrees.
    return normal.y >= min_dot;
}

[[nodiscard]] const PlantSpecies& select_species_for_location(const PlantSpeciesRegistry& registry,
                                                             BiomeId biome,
                                                             WaterZone zone,
                                                             double depth,
                                                             double shore_distance,
                                                             std::mt19937& rng) {
    std::vector<std::uint8_t> candidates;
    candidates.reserve(registry.count());
    for (std::uint8_t id = 0; id < registry.count(); ++id) {
        const auto& species = registry.get(id);
        if (species_allows_location(species, biome, zone, depth, shore_distance)) {
            candidates.push_back(id);
        }
    }

    if (candidates.empty()) {
        return registry.get(0);
    }

    std::uniform_int_distribution<std::size_t> choice(0, candidates.size() - 1);
    return registry.get(candidates[choice(rng)]);
}

}  // namespace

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
    // Default runtime soil is a root-accessible ecological substrate, not a
    // forensic 3D chemistry volume. Plants sample and consume the surface
    // layer, so allocating/updating 16 vertical layers burns CPU on state that
    // does not currently feed behavior.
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
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());

    const int spatial_dim_x = static_cast<int>(std::ceil(
        static_cast<double>(config.terrain.width_cells) * config.terrain.cell_size /
        config.plant_spatial_cell_size));
    const int spatial_dim_z = static_cast<int>(std::ceil(
        static_cast<double>(config.terrain.height_cells) * config.terrain.cell_size /
        config.plant_spatial_cell_size));
    world.initialize_spatial_indexes(config.plant_spatial_cell_size,
                                     spatial_dim_x,
                                     spatial_dim_z,
                                     config.plant_spatial_cell_size);
    world.ensure_feeding_statistics();
    world.ensure_environment_stats();
}

void seed_initial_plants(entt::registry& registry, const EnvironmentConfig& config) {
    SimulationWorld inline_world{registry};
    seed_initial_plants(registry, inline_world, config);
}

void seed_initial_plants(entt::registry& registry,
                         SimulationWorld& world,
                         const EnvironmentConfig& config) {
    auto* terrain = world.terrain();
    if (terrain == nullptr) {
        return;
    }
    const auto* biome_map = world.biome_map();
    const auto* water_map = world.water_map();
    auto* species_registry = world.plant_species_registry();

    std::mt19937 rng(config.plants.seed);
    std::uniform_real_distribution<double> dist_x(
        0.0, static_cast<double>(terrain->width() - 1) * terrain->cell_size());
    std::uniform_real_distribution<double> dist_z(
        0.0, static_cast<double>(terrain->height_cells() - 1) * terrain->cell_size());
    std::uniform_real_distribution<double> dist_energy(config.plants.min_initial_energy,
                                                       config.plants.max_initial_energy);
    std::uniform_real_distribution<double> jitter_radius(0.0, config.plant_spatial_cell_size);
    std::uniform_real_distribution<double> jitter_angle(0.0, 2.0 * std::numbers::pi_v<double>);
    std::uniform_real_distribution<double> energy_fraction(0.4, 0.9);
    std::uniform_int_distribution<std::uint32_t> patch_pick(
        0, config.plants.patch_count > 0 ? config.plants.patch_count - 1 : 0);

    struct PatchCenter {
        double x{0.0};
        double z{0.0};
    };
    std::vector<PatchCenter> patch_centers;
    if (config.plants.patch_count > 0) {
        const double max_x = static_cast<double>(terrain->width() - 1) * terrain->cell_size();
        const double max_z = static_cast<double>(terrain->height_cells() - 1) * terrain->cell_size();
        const double margin_x =
            std::clamp(config.plants.patch_margin_fraction, 0.0, 0.45) * max_x;
        const double margin_z =
            std::clamp(config.plants.patch_margin_fraction, 0.0, 0.45) * max_z;
        std::uniform_real_distribution<double> patch_x(margin_x, std::max(margin_x, max_x - margin_x));
        std::uniform_real_distribution<double> patch_z(margin_z, std::max(margin_z, max_z - margin_z));
        patch_centers.reserve(config.plants.patch_count);
        for (std::uint32_t i = 0; i < config.plants.patch_count; ++i) {
            patch_centers.push_back(PatchCenter{.x = patch_x(rng), .z = patch_z(rng)});
        }
    }

    std::size_t spawned = 0;
    std::size_t attempts = 0;
    constexpr std::size_t kMaxAttempts = 50000;

    while (spawned < config.plants.initial_count && attempts < kMaxAttempts) {
        ++attempts;
        std::uint32_t patch_id = PlantComponent::kNoPatch;
        double base_x = dist_x(rng);
        double base_z = dist_z(rng);
        if (!patch_centers.empty()) {
            patch_id = patch_pick(rng);
            const auto& center = patch_centers[patch_id];
            base_x = center.x;
            base_z = center.z;
        }
        const double angle = jitter_angle(rng);
        const double radius = !patch_centers.empty()
                                  ? std::sqrt(std::generate_canonical<double, 32>(rng)) *
                                        std::max(0.1, config.plants.patch_radius)
                                  : jitter_radius(rng);
        const double x = base_x + std::cos(angle) * radius;
        const double z = base_z + std::sin(angle) * radius;
        const double y = terrain->height(x, z);
        const Vec3 normal = terrain->normal(x, z);

        if (!should_place_on_normal(normal)) {
            continue;
        }

        const BiomeId biome = biome_map != nullptr ? biome_map->sample(x, z) : BiomeId::Plains;
        double depth = 0.0;
        double shore_distance = std::numeric_limits<double>::infinity();
        WaterZone zone = WaterZone::Terrestrial;
        if (water_map != nullptr) {
            depth = water_map->depth(x, z);
            shore_distance = water_map->shore_distance(x, z);
            zone = classify_water_zone(*water_map, x, z);
        }

        const PlantSpecies* selected_species = nullptr;
        if (species_registry != nullptr) {
            if (patch_id != PlantComponent::kNoPatch &&
                patch_id < config.plants.patch_species_ids.size()) {
                selected_species = &species_registry->get(config.plants.patch_species_ids[patch_id]);
                if (!species_allows_location(*selected_species, biome, zone, depth, shore_distance)) {
                    continue;
                }
            } else {
                selected_species = &select_species_for_location(*species_registry,
                                                                biome,
                                                                zone,
                                                                depth,
                                                                shore_distance,
                                                                rng);
                if (!species_allows_location(*selected_species, biome, zone, depth, shore_distance)) {
                    continue;
                }
            }
        }

        const entt::entity plant = world.create_entity();
        TransformComponent transform{};
        transform.position = Vec3{x, y, z};
        registry.emplace<TransformComponent>(plant, transform);

        PlantComponent plant_component{};
        plant_component.establishment_cluster = patch_id;
        if (selected_species != nullptr) {
            plant_component.species_id = selected_species->id;
            plant_component.max_energy = selected_species->max_energy;
            const double init_energy = selected_species->max_energy * energy_fraction(rng);
            plant_component.energy = std::clamp(init_energy, 2.0, selected_species->max_energy);
            plant_component.radius = selected_species->radius;
            plant_component.growth_rate = selected_species->growth_rate;
            plant_component.seed_interval = selected_species->seed_interval;
        } else {
            plant_component.energy = dist_energy(rng);
            plant_component.max_energy = config.plants.max_initial_energy * 1.25;
            plant_component.radius = 0.7;
            plant_component.growth_rate = 1.5;
            plant_component.seed_interval = 25.0;
        }
        plant_component.nitrogen =
            plant_component.energy * kDefaultPlantNitrogenPerEnergy;
        // Bootstrap plants receive a fixed establishment allocation. The
        // reserve is funded from the existing initial stock, never added to it.
        const double initial_energy = plant_component.energy;
        const double initial_nitrogen = plant_component.nitrogen;
        plant_component.resprout_reserve_energy = 0.5 * initial_energy;
        plant_component.max_resprout_reserve_energy =
            plant_component.resprout_reserve_energy;
        plant_component.resprout_reserve_nitrogen = 0.5 * initial_nitrogen;
        plant_component.energy = initial_energy - plant_component.resprout_reserve_energy;
        plant_component.nitrogen = initial_nitrogen - plant_component.resprout_reserve_nitrogen;
        if (config.plants.initial_shoot_scale != 1.0) {
            plant_component.energy *= config.plants.initial_shoot_scale;
            plant_component.nitrogen *= config.plants.initial_shoot_scale;
        }
        if (config.plants.initial_reserve_fill != 1.0) {
            plant_component.resprout_reserve_energy *= config.plants.initial_reserve_fill;
            plant_component.resprout_reserve_nitrogen *= config.plants.initial_reserve_fill;
        }
        plant_component.cleanup_delay = 8.0;
        registry.emplace<PlantComponent>(plant, plant_component);

        PlantSeedParams seed_params{};
        if (selected_species != nullptr) {
            seed_params = plant_seed_params(*selected_species);
        } else {
            seed_params.seed_min_energy = plant_component.energy * 0.8;
            seed_params.seed_cost = plant_component.energy * 0.25;
            seed_params.seed_radius = 6.0;
            seed_params.establish_probability = 0.6;
        }
        registry.emplace<PlantSeedParams>(plant, seed_params);
        if (selected_species != nullptr) {
            // Founder: genome copies the growth form, so its traits equal the template.
            emplace_plant_genetics(registry, plant, *selected_species,
                                   founder_plant_genome(*selected_species,
                                                        static_cast<std::uint32_t>(entt::to_integral(plant))),
                                   PlantEvolutionConfig{});
        }

        registry.emplace<NameComponent>(plant, NameComponent{.value = "plant"});
        ++spawned;
    }

    if (spawned < config.plants.initial_count) {
        spdlog::warn("Requested {} plants but only spawned {} after {} attempts",
                     config.plants.initial_count,
                     spawned,
                     attempts);
    } else {
        spdlog::info("Spawned {} plants across the terrain", spawned);
    }

    update_environment_stats(registry, world);
}

}  // namespace evolution::sim
