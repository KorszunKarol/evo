#include "evolution/sim/environment/plant_systems.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <sstream>
#include <locale>
#include <vector>

#include <spdlog/spdlog.h>

#include "evolution/sim/components.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/adaptive_control_system.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim/population_monitor.h"

namespace evolution::sim {

StateDigestCoverage PlantSeedingSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [tuning, multiplier, accumulator, pending_energy, rng] = *this;
    const auto& [seed, interval] = tuning;
    digest.fields(seed, interval, multiplier, accumulator);
    std::ostringstream engine;
    engine.imbue(std::locale::classic());
    engine << rng;
    digest.add(engine.str());
    // pending_patch_seed_energy_ is assigned before reads in each seeding tick.
    return StateDigestCoverage::Covered;
}


namespace {

[[nodiscard]] double safe_ratio(double numerator, double denominator) noexcept {
    if (std::abs(denominator) < 1e-9) {
        return 0.0;
    }
    return numerator / denominator;
}

[[nodiscard]] double smoothstep(double edge0, double edge1, double x) noexcept {
    if (edge1 <= edge0) {
        return x >= edge1 ? 1.0 : 0.0;
    }
    const double t = std::clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

struct PlantGrowthRecord {
    entt::entity entity{entt::null};
    Vec3 position{};
    std::uint8_t species_id{0};
    double energy{0.0};
    double max_energy{0.0};
    double growth_rate{0.0};
    bool alive{false};
    double time_since_depleted{0.0};
};

struct PlantGrowthDelta {
    double uptake{0.0};
    int soil_x{0};
    int soil_y{0};
    int soil_z{0};
};

struct PatchColonizationCandidate {
    EcoPatchId patch_id{kInvalidEcoPatchId};
    std::uint8_t species_id{0};
    Vec3 center{};
    double score{0.0};
};

}  // namespace

PlantGrowthSystem::PlantGrowthSystem(double nutrient_to_energy) noexcept
    : nutrient_to_energy_(nutrient_to_energy) {}

PlantGrowthSystem::PlantGrowthSystem(double nutrient_to_energy, PlantWaterEcologyConfig water_config) noexcept
    : nutrient_to_energy_(nutrient_to_energy), water_config_(water_config) {}

namespace {

[[nodiscard]] double clamp01_local(double v) noexcept {
    return std::clamp(v, 0.0, 1.0);
}

[[nodiscard]] double plant_water_availability(const SimulationWorld& world,
                                             const Vec3& position,
                                             const PlantWaterEcologyConfig& config) noexcept {
    double soil_water = 0.0;
    if (const auto* volume = world.soil_volume()) {
        soil_water = clamp01_local(static_cast<double>(volume->sample(position).water) /
                                   std::max(0.1, config.soil_water_max));
    }
    double map_water = 1.0;
    if (const auto* water_map = world.water_map()) {
        const WaterZone zone = classify_water_zone(*water_map, position.x, position.z);
        if (zone == WaterZone::Aquatic) {
            map_water = 1.0;
        } else if (zone == WaterZone::Shoreline) {
            map_water = 0.9;
        } else {
            map_water = clamp01_local(1.0 - water_map->shore_distance(position.x, position.z) /
                                             std::max(0.1, config.shore_recharge_radius));
        }
    }
    return std::max(soil_water, map_water);
}

[[nodiscard]] double plant_water_multiplier(double availability,
                                            double water_affinity,
                                            const PlantWaterEcologyConfig& config) noexcept {
    const double tolerance = 0.42;
    const double stress = clamp01_local(std::abs(availability - std::clamp(water_affinity, 0.0, 1.0)) / tolerance);
    const double multiplier = config.max_growth_multiplier -
                              stress * (config.max_growth_multiplier - config.min_growth_multiplier);
    return std::clamp(multiplier, config.min_growth_multiplier, config.max_growth_multiplier);
}

void update_plant_water_component(entt::registry& registry,
                                  entt::entity entity,
                                  const SimulationWorld& world,
                                  const Vec3& position,
                                  std::uint8_t species_id,
                                  double dt,
                                  const PlantWaterEcologyConfig& config,
                                  double multiplier) {
    auto& water = registry.get_or_emplace<PlantWaterComponent>(entity);
    const auto* water_map = world.water_map();
    water.water_zone = water_map != nullptr
                           ? static_cast<std::uint8_t>(classify_water_zone(*water_map, position.x, position.z))
                           : static_cast<std::uint8_t>(WaterZone::Terrestrial);
    water.availability = plant_water_availability(world, position, config);
    double affinity = 0.0;
    if (const auto* species = world.plant_species_registry()) {
        affinity = species->get(species_id).traits.water_affinity;
    }
    water.stress = clamp01_local(std::abs(water.availability - affinity) / 0.42);
    water.growth_multiplier = multiplier;
    if (water.stress >= config.drought_stress_threshold) {
        water.drought_time += dt;
    } else {
        water.drought_time = 0.0;
    }
}

}  // namespace

void PlantGrowthSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    SoilVolume* volume = world.soil_volume();
    SoilGrid* soil_grid = world.soil_grid();
    auto* ecological_memory = world.ecological_memory();
    auto* patch_grid = world.eco_patch_grid();

    if (volume == nullptr && soil_grid == nullptr) {
        return;
    }

    const double dt = context.effective_dt();

    auto view = registry.view<TransformComponent, PlantComponent>();
    auto* jobs = context.jobs();
    constexpr std::size_t kParallelPlantThreshold = 4096;

    if (!water_config_.enabled &&
        (patch_grid == nullptr || !patch_grid->enabled() || !patch_grid->config().affect_plant_growth) &&
        jobs != nullptr && jobs->worker_count() >= 2 && view.size_hint() >= kParallelPlantThreshold) {
        std::vector<PlantGrowthRecord> records;
        records.reserve(view.size_hint());
        for (auto entity : view) {
            const auto& transform = view.get<TransformComponent>(entity);
            const auto& plant = view.get<PlantComponent>(entity);
            records.push_back(PlantGrowthRecord{
                .entity = entity,
                .position = transform.position,
                .species_id = plant.species_id,
                .energy = plant.energy,
                .max_energy = plant.max_energy,
                .growth_rate = plant.growth_rate,
                .alive = plant.alive,
                .time_since_depleted = plant.time_since_depleted,
            });
        }

        std::vector<PlantGrowthDelta> deltas(records.size());
        const auto* species_registry = world.plant_species_registry();

        jobs->parallel_for(records.size(), 256, [&](std::size_t index) {
            const auto& record = records[index];
            auto& delta = deltas[index];
            double soil_value = 0.0;
            if (volume != nullptr) {
                soil_value = static_cast<double>(volume->sample(record.position).nitrogen);

                delta.soil_x = static_cast<int>(record.position.x / volume->voxel_size());
                delta.soil_y = static_cast<int>(record.position.y / volume->voxel_size());
                delta.soil_z = static_cast<int>(record.position.z / volume->voxel_size());
                delta.soil_x = std::clamp(delta.soil_x, 0, volume->width() - 1);
                delta.soil_y = std::clamp(delta.soil_y, 0, volume->height() - 1);
                delta.soil_z = std::clamp(delta.soil_z, 0, volume->depth() - 1);
            } else {
                soil_value = static_cast<double>(soil_grid->sample(record.position.x, record.position.z));

                const double cell_size = soil_grid->cell_size();
                delta.soil_x = std::clamp(static_cast<int>(record.position.x / cell_size), 0, soil_grid->width() - 1);
                delta.soil_z = std::clamp(static_cast<int>(record.position.z / cell_size), 0, soil_grid->height() - 1);
            }

            double regrowth_efficiency = 1.0;
            if (species_registry != nullptr) {
                regrowth_efficiency = species_registry->get(record.species_id).traits.regrowth_efficiency;
            }
            const double dormant_multiplier = record.alive ? 1.0 : 0.65;
            const double uptake_capacity =
                record.growth_rate * regrowth_efficiency * dt * nutrient_to_energy_ * dormant_multiplier;
            delta.uptake = std::min(soil_value, uptake_capacity);
        });

        for (std::size_t index = 0; index < records.size(); ++index) {
            const auto& record = records[index];
            auto& plant = registry.get<PlantComponent>(record.entity);

            if (!plant.alive) {
                plant.time_since_depleted += dt;
            }

            if (plant.alive) {
                plant.seed_timer += dt;
            }

            const auto& delta = deltas[index];
            if (delta.uptake > 0.0) {
                const double new_energy = std::min(plant.max_energy, plant.energy + delta.uptake);
                const double applied = new_energy - plant.energy;
                plant.energy = new_energy;

                if (volume != nullptr) {
                    auto voxel = volume->at(delta.soil_x, delta.soil_y, delta.soil_z);
                    const double current_n = static_cast<double>(voxel.nitrogen);
                    voxel.nitrogen = static_cast<float>(std::max(0.0, current_n - applied));
                    if (water_config_.enabled) {
                        volume->mark_soil_water_active_region(record.position);
                    }
                } else {
                    auto& cell = soil_grid->at(delta.soil_x, delta.soil_z);
                    cell = std::max(0.0F, cell - static_cast<float>(applied));
                }
            }

            if (!plant.alive && plant.energy >= std::min(1.5, plant.max_energy * 0.08)) {
                plant.alive = true;
                plant.seed_timer = 0.0;
                plant.time_since_depleted = 0.0;
            } else if (plant.energy <= 0.0) {
                plant.energy = 0.0;
                const bool was_alive = plant.alive;
                plant.alive = false;
                if (was_alive) {
                    plant.time_since_depleted = 0.0;
                }
            } else if (plant.alive) {
                plant.time_since_depleted = 0.0;
            }
        }
        return;
    }

    for (auto entity : view) {
        auto& transform = view.get<TransformComponent>(entity);
        auto& plant = view.get<PlantComponent>(entity);

        if (!plant.alive) {
            plant.time_since_depleted += dt;
        } else {
            plant.seed_timer += dt;
        }

        double soil_value = 0.0;
        if (volume) {
            // Use nitrogen as primary nutrient
            soil_value = static_cast<double>(volume->sample(transform.position).nitrogen);
        } else {
            soil_value = static_cast<double>(soil_grid->sample(transform.position.x, transform.position.z));
        }

        double regrowth_efficiency = 1.0;
        double water_multiplier = 1.0;
        if (const auto* species_registry = world.plant_species_registry()) {
            const auto& traits = species_registry->get(plant.species_id).traits;
            regrowth_efficiency = traits.regrowth_efficiency;
            if (water_config_.enabled) {
                const double availability = plant_water_availability(world, transform.position, water_config_);
                water_multiplier = plant_water_multiplier(availability, traits.water_affinity, water_config_);
            }
        }
        if (water_config_.enabled) {
            update_plant_water_component(registry,
                                         entity,
                                         world,
                                         transform.position,
                                         plant.species_id,
                                         dt,
                                         water_config_,
                                         water_multiplier);
        }
        double memory_multiplier = 1.0;
        if (ecological_memory != nullptr && ecological_memory->enabled()) {
            const double corpse = ecological_memory->sample(EcologicalMemoryTrace::CorpseNutrients, transform.position) /
                                  ecological_memory->config().max_value[static_cast<std::size_t>(EcologicalMemoryTrace::CorpseNutrients)];
            const double grazing = ecological_memory->sample(EcologicalMemoryTrace::Grazing, transform.position) /
                                   ecological_memory->config().max_value[static_cast<std::size_t>(EcologicalMemoryTrace::Grazing)];
            const double influence = std::clamp(ecological_memory->config().plant_growth_influence, 0.0, 1.0);
            memory_multiplier = std::clamp(1.0 + corpse * influence - grazing * influence * 0.55, 0.55, 1.35);
            ecological_memory->record_plant_sample();
        }
        const double dormant_multiplier = plant.alive ? 1.0 : 0.65;
        double patch_multiplier = 1.0;
        if (patch_grid != nullptr && patch_grid->enabled() && patch_grid->config().affect_plant_growth) {
            patch_multiplier = patch_grid->sample(transform.position, plant.species_id).growth_multiplier;
        }
        const double uptake_capacity =
            plant.growth_rate * regrowth_efficiency * dt * nutrient_to_energy_ * memory_multiplier *
            water_multiplier * patch_multiplier * dormant_multiplier;
        const double uptake = std::min(soil_value, uptake_capacity);

        if (uptake > 0.0) {
            // Clamp to max energy while still reducing soil nutrients.
            const double new_energy = std::min(plant.max_energy, plant.energy + uptake);
            const double applied = new_energy - plant.energy;
            plant.energy = new_energy;

            if (volume) {
                // Discrete update
                int ix = static_cast<int>(transform.position.x / volume->voxel_size());
                int iy = static_cast<int>(transform.position.y / volume->voxel_size());
                int iz = static_cast<int>(transform.position.z / volume->voxel_size());
                
                ix = std::clamp(ix, 0, volume->width() - 1);
                iy = std::clamp(iy, 0, volume->height() - 1);
                iz = std::clamp(iz, 0, volume->depth() - 1);
                
                auto voxel = volume->at(ix, iy, iz);
                const double current_n = static_cast<double>(voxel.nitrogen);
                voxel.nitrogen = static_cast<float>(std::max(0.0, current_n - applied));
                if (water_config_.enabled) {
                    const double water_used = applied * std::max(0.0, water_config_.plant_uptake_per_growth);
                    voxel.water = static_cast<float>(std::max(0.0, static_cast<double>(voxel.water) - water_used));
                }
                if (water_config_.enabled) {
                    volume->mark_soil_water_active_region(transform.position);
                }
            } else {
                const double cell_size = soil_grid->cell_size();
                const int ix = std::clamp(static_cast<int>(transform.position.x / cell_size), 0, soil_grid->width() - 1);
                const int iz = std::clamp(static_cast<int>(transform.position.z / cell_size), 0, soil_grid->height() - 1);
                auto& cell = soil_grid->at(ix, iz);
                cell = std::max(0.0F, cell - static_cast<float>(applied));
            }
        }

        if (!plant.alive && plant.energy >= std::min(1.5, plant.max_energy * 0.08)) {
            plant.alive = true;
            plant.seed_timer = 0.0;
            plant.time_since_depleted = 0.0;
        } else if (plant.energy <= 0.0) {
            plant.energy = 0.0;
            const bool was_alive = plant.alive;
            plant.alive = false;
            if (was_alive) {
                plant.time_since_depleted = 0.0;
            }
        } else if (plant.alive) {
            plant.time_since_depleted = 0.0;
        }
    }
}

PlantSeedingSystem::PlantSeedingSystem() noexcept
    : PlantSeedingSystem(Tuning{}) {}

PlantSeedingSystem::PlantSeedingSystem(Tuning tuning) noexcept
    : tuning_(tuning), rng_(tuning.seed) {}

PlantSeedingSystem::PlantSeedingSystem(unsigned int seed) noexcept
    : PlantSeedingSystem(Tuning{.seed = seed}) {}

void PlantSeedingSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    const auto* terrain_ptr = world.terrain();
    if (terrain_ptr == nullptr) {
        return;
    }
    SoilVolume* volume = world.soil_volume();
    SoilGrid* soil_grid = world.soil_grid();

    if (volume == nullptr && soil_grid == nullptr) {
        return;
    }

    PopulationConfig population_config{};
    PopulationSnapshot population_snapshot{};
    if (const auto* monitor = world.population_monitor()) {
        population_config = monitor->config;
        population_snapshot = monitor->latest;
    }

    const auto compute_soil_fraction = [&]() {
        if (soil_grid != nullptr) {
            const double max_nutrient = std::max(1.0, static_cast<double>(soil_grid->config().max_nutrient));
            return std::clamp(soil_grid->mean_nutrient() / max_nutrient, 0.0, 1.0);
        }
        if (volume != nullptr) {
            // SoilVolume regeneration currently tends toward biome baselines around ~3-6 nitrogen.
            return std::clamp(volume->mean_nitrogen() / 6.0, 0.0, 1.0);
        }
        return 1.0;
    };
    const double soil_fraction = compute_soil_fraction();
    const double depletion_threshold =
        std::clamp(population_config.soil_depletion_threshold, 0.01, 1.0);
    const double min_multiplier =
        std::clamp(population_config.min_plant_seeding_multiplier, 0.0, 1.0);
    const double max_multiplier =
        std::clamp(population_config.max_plant_seeding_multiplier, min_multiplier, 1.0);

    const auto* biome_map = world.biome_map();
    const auto* water_map = world.water_map();
    const auto* species_registry = world.plant_species_registry();
    auto* patch_grid = world.eco_patch_grid();

    if (species_registry == nullptr) {
        spdlog::warn("PlantSeedingSystem missing PlantSpeciesRegistry");
        return;
    }
    const Terrain& terrain = *terrain_ptr;

    std::uniform_real_distribution<double> angle_dist(0.0, 2.0 * std::numbers::pi_v<double>);
    std::uniform_real_distribution<double> radius_dist(0.0, 1.0);
    std::uniform_real_distribution<double> energy_dist(3.0, 8.0);
    std::uniform_real_distribution<double> probability(0.0, 1.0);

    std::size_t active_plants = 0;
    {
        auto plants = registry.view<PlantComponent>();
        plants.each([&](const PlantComponent& plant) {
            if (plant.alive) {
                ++active_plants;
            }
        });
    }
    const auto herbivore_count = population_snapshot.herbivore_count > 0
                                     ? population_snapshot.herbivore_count
                                     : registry.view<MetabolismComponent, HerbivoreTag>().size_hint();

    pressure_accumulator_ += context.fixed_dt();
    const double pressure_update_interval =
        std::max(0.0, std::min(population_config.seeding_update_interval_s, tuning_.update_interval_s));
    if (pressure_update_interval <= 0.0 || pressure_accumulator_ + 1e-9 >= pressure_update_interval) {
        if (pressure_update_interval > 0.0) {
            pressure_accumulator_ = std::fmod(pressure_accumulator_, pressure_update_interval);
        } else {
            pressure_accumulator_ = 0.0;
        }

        const double plant_pressure =
            std::clamp(population_config.plant_pressure_gain, 0.0, 4.0) *
            smoothstep(static_cast<double>(population_config.plant_soft_capacity),
                       static_cast<double>(population_config.plant_high_pressure_capacity),
                       static_cast<double>(active_plants));
        constexpr double kTargetHerbivoreToPlantRatio = 0.02;
        const double herbivore_to_plant = safe_ratio(static_cast<double>(herbivore_count),
                                                     static_cast<double>(std::max<std::size_t>(1, active_plants)));
        const double grazing_relief =
            std::clamp(population_config.herbivore_pressure_gain, 0.0, 4.0) *
            std::clamp(herbivore_to_plant / kTargetHerbivoreToPlantRatio, 0.0, 1.0);
        const double density_feedback =
            std::clamp(population_config.density_feedback_gain, 0.0, 4.0) *
            std::clamp((kTargetHerbivoreToPlantRatio - herbivore_to_plant) /
                           kTargetHerbivoreToPlantRatio,
                       0.0,
                       1.0);
        const double soil_term =
            std::clamp(soil_fraction / std::max(1e-6, depletion_threshold), 0.0, 1.0);
        const double raw_multiplier =
            (1.0 - plant_pressure - density_feedback + grazing_relief) * soil_term;
        pressure_multiplier_ = active_plants >= population_config.plant_high_pressure_capacity
                                   ? 0.0
                                   : std::clamp(raw_multiplier, min_multiplier, max_multiplier);
    }
    double seeding_multiplier = pressure_multiplier_;
    if (const auto* adaptive = world.adaptive_control_state()) {
        if (adaptive->plant_seeding_multiplier_override > 0.0) {
            seeding_multiplier =
                std::clamp(adaptive->plant_seeding_multiplier_override, min_multiplier, max_multiplier);
        }
    }
    if (active_plants >= population_config.plant_high_pressure_capacity) {
        seeding_multiplier = 0.0;
    }

    const std::size_t plant_capacity = std::max(population_config.plant_soft_capacity,
                                                population_config.plant_high_pressure_capacity);
    std::size_t spawn_budget =
        active_plants < plant_capacity ? (plant_capacity - active_plants) : 0;
    if (seeding_multiplier <= 0.0 || spawn_budget == 0) {
        update_environment_stats(registry, context.world());
        return;
    }

    const auto* spatial_index = world.plant_spatial_index();

    const auto patch_colonization = [&]() {
        if (patch_grid == nullptr || !patch_grid->enabled()) {
            return;
        }
        const std::size_t colonization_threshold =
            std::max<std::size_t>(24, population_config.plant_soft_capacity / 6);
        if (active_plants >= colonization_threshold || spawn_budget == 0) {
            return;
        }

        auto snapshots = patch_grid->collect_telemetry(context.tick_count(),
                                                       context.simulation_time(),
                                                       static_cast<std::uint32_t>(patch_grid->patch_count()));
        if (snapshots.empty()) {
            return;
        }

        std::vector<PatchColonizationCandidate> candidates;
        candidates.reserve(snapshots.size());
        const double world_max_x = static_cast<double>(terrain.width() - 1) * terrain.cell_size();
        const double world_max_z = static_cast<double>(terrain.height_cells() - 1) * terrain.cell_size();

        for (const auto& snap : snapshots) {
            const Vec3 center = patch_grid->patch_center(snap.patch_id);
            const double x = std::clamp(center.x, 0.0, world_max_x);
            const double z = std::clamp(center.z, 0.0, world_max_z);
            const Vec3 normal = terrain.normal(x, z);
            if (normal.y < 0.45) {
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

            std::uint8_t best_species = 0;
            double best_species_score = -std::numeric_limits<double>::infinity();
            for (std::uint8_t species_id = 0; species_id < species_registry->count(); ++species_id) {
                const PlantSpecies& species = species_registry->get(species_id);
                if (!species_allows_location(species, biome, zone, depth, shore_distance)) {
                    continue;
                }
                const double score = snap.seed_bank[species_id % kEcoPatchGuildCount] * 2.0 +
                                     snap.biomass[species_id % kEcoPatchGuildCount] * 0.08;
                if (score > best_species_score) {
                    best_species_score = score;
                    best_species = species_id;
                }
            }
            if (best_species_score <= 0.02) {
                continue;
            }

            const double recovery =
                snap.nutrient_fast * 0.40 + snap.nutrient_slow * 0.20 + snap.moisture * 0.25 +
                snap.corpse_nutrients * 0.08 + snap.total_biomass * 0.01 - snap.grazing_long * 0.18 -
                snap.grazing_short * 0.12 - snap.danger * 0.03;
            if (recovery <= 0.05) {
                continue;
            }
            candidates.push_back(PatchColonizationCandidate{
                .patch_id = snap.patch_id,
                .species_id = best_species,
                .center = Vec3{x, terrain.height(x, z), z},
                .score = recovery + best_species_score,
            });
        }

        std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
            if (std::abs(a.score - b.score) > 1e-9) {
                return a.score > b.score;
            }
            return a.patch_id < b.patch_id;
        });

        const std::size_t colonization_budget = std::min<std::size_t>(
            spawn_budget,
            std::min<std::size_t>(96, std::max<std::size_t>(4, (plant_capacity - active_plants) / 20)));
        std::uniform_real_distribution<double> jitter(-0.45, 0.45);
        std::size_t spawned_from_patches = 0;
        for (const auto& candidate : candidates) {
            if (spawned_from_patches >= colonization_budget || spawn_budget == 0) {
                break;
            }
            const PlantSpecies& species = species_registry->get(candidate.species_id);
            const double world_x = std::clamp(candidate.center.x + jitter(rng_) * patch_grid->cell_size(),
                                             0.0,
                                             world_max_x);
            const double world_z = std::clamp(candidate.center.z + jitter(rng_) * patch_grid->cell_size(),
                                             0.0,
                                             world_max_z);
            const Vec3 normal = terrain.normal(world_x, world_z);
            if (normal.y < 0.45) {
                continue;
            }
            const BiomeId biome = biome_map != nullptr ? biome_map->sample(world_x, world_z) : BiomeId::Plains;
            double depth = 0.0;
            double shore_distance = std::numeric_limits<double>::infinity();
            WaterZone zone = WaterZone::Terrestrial;
            if (water_map != nullptr) {
                depth = water_map->depth(world_x, world_z);
                shore_distance = water_map->shore_distance(world_x, world_z);
                zone = classify_water_zone(*water_map, world_x, world_z);
            }
            if (!species_allows_location(species, biome, zone, depth, shore_distance)) {
                continue;
            }
            if (spatial_index != nullptr) {
                bool too_crowded = false;
                spatial_index->for_each_in_radius(registry,
                                                  Vec3{world_x, 0.0, world_z},
                                                  species.radius * 1.35,
                                                  [&too_crowded](entt::entity, double) {
                                                      too_crowded = true;
                                                  });
                if (too_crowded) {
                    continue;
                }
            }
            float soil_sample = 1.0F;
            if (volume) {
                soil_sample = volume->sample(Vec3{world_x, candidate.center.y, world_z}).nitrogen;
            } else if (soil_grid) {
                soil_sample = soil_grid->sample(world_x, world_z);
            }
            if (soil_sample < 0.35F) {
                continue;
            }

            TransformComponent child_transform{};
            child_transform.position = Vec3{world_x, terrain.height(world_x, world_z), world_z};
            PlantComponent child_component{};
            child_component.species_id = species.id;
            child_component.patch_id = candidate.patch_id;
            child_component.max_energy = species.max_energy;
            child_component.energy = std::clamp(species.max_energy * 0.22, 2.0, species.max_energy);
            child_component.radius = species.radius;
            child_component.growth_rate = species.growth_rate;
            child_component.seed_interval = species.seed_interval;
            child_component.cleanup_delay = 14.0;

            PlantSeedParams child_params{};
            child_params.seed_min_energy = std::max(1.0, species.max_energy * 0.6);
            child_params.seed_cost = std::max(0.5, species.max_energy * 0.25);
            child_params.seed_radius = species.seed_radius;
            child_params.establish_probability = species.establish_prob;

            context.commands().queue_plant_spawn(
                [child_transform, child_component, child_params](entt::registry& apply_registry,
                                                                  entt::entity child) {
                    apply_registry.emplace<TransformComponent>(child, child_transform);
                    apply_registry.emplace<PlantComponent>(child, child_component);
                    apply_registry.emplace<PlantSeedParams>(child, child_params);
                    apply_registry.emplace<NameComponent>(child, NameComponent{.value = "plant"});
                    return true;
                });

            patch_grid->queue_impact(PatchImpact{
                .tick = context.tick_count(),
                .patch_id = candidate.patch_id,
                .kind = PatchImpactKind::Colonization,
                .plant_species_id = species.id,
                .resource_guild = static_cast<std::uint8_t>(species.id % kEcoPatchGuildCount),
                .amount_milli = 1000,
            });
            --spawn_budget;
            ++active_plants;
            ++spawned_from_patches;
        }
    };

    patch_colonization();

    auto view = registry.view<TransformComponent, PlantComponent, PlantSeedParams>();

    for (auto entity : view) {
        auto& transform = view.get<TransformComponent>(entity);
        auto& plant = view.get<PlantComponent>(entity);
        auto& params = view.get<PlantSeedParams>(entity);

        if (!plant.alive) {
            continue;
        }
        if (plant.energy < params.seed_min_energy) {
            continue;
        }
        if (plant.seed_timer + 1e-9 < plant.seed_interval) {
            continue;
        }

        plant.seed_timer = 0.0;

        if (spawn_budget == 0) {
            continue;
        }

        const double angle = angle_dist(rng_);
        const double radius = std::sqrt(radius_dist(rng_)) * params.seed_radius;
        const double offset_x = std::cos(angle) * radius;
        const double offset_z = std::sin(angle) * radius;

        const double target_x = transform.position.x + offset_x;
        const double target_z = transform.position.z + offset_z;
        
        // ... (Bounds checks remain the same) ...
        const double world_x = std::clamp(target_x, 0.0, static_cast<double>(terrain.width() - 1) * terrain.cell_size());
        const double world_z = std::clamp(target_z, 0.0, static_cast<double>(terrain.height_cells() - 1) * terrain.cell_size());
        
        // Density Check using Spatial Index
        if (spatial_index != nullptr) {
            bool too_crowded = false;
            // Increase spacing requirements as pressure rises to discourage local runaway patches.
            const double global_capacity_pressure =
                std::clamp(safe_ratio(static_cast<double>(active_plants),
                                      static_cast<double>(std::max<std::size_t>(1, plant_capacity))),
                           0.0,
                           1.0);
            const double pressure = std::max(1.0 - seeding_multiplier, global_capacity_pressure);
            const double check_radius = plant.radius * (0.8 + pressure * 1.4);
            spatial_index->for_each_in_radius(registry, Vec3{world_x, 0.0, world_z}, check_radius, 
                [&too_crowded](entt::entity, double) {
                    too_crowded = true;
                });
            if (too_crowded) continue;
        }

        const Vec3 normal = terrain.normal(world_x, world_z);
        if (normal.y < 0.45) {
            continue;
        }
        const auto patch_id = patch_grid != nullptr ? patch_grid->patch_at(Vec3{world_x, 0.0, world_z})
                                                    : kInvalidEcoPatchId;
        const double patch_seeding_multiplier =
            patch_grid != nullptr && patch_grid->enabled() && patch_grid->config().affect_plant_seeding
                ? patch_grid->sample(patch_id, plant.species_id).seeding_multiplier
                : 1.0;
        const double effective_establish_probability =
            std::clamp(params.establish_probability * seeding_multiplier * patch_seeding_multiplier, 0.0, 1.0);
        if (probability(rng_) > effective_establish_probability) {
            continue;
        }

        float soil_sample = 0.0F;
        if (volume) {
            // Assume surface sample or slightly below
            soil_sample = volume->sample(Vec3{world_x, transform.position.y, world_z}).nitrogen;
        } else {
            soil_sample = soil_grid->sample(world_x, world_z);
        }

        if (soil_sample < 0.5F) {
            continue;
        }

        const BiomeId biome = biome_map != nullptr ? biome_map->sample(world_x, world_z) : BiomeId::Plains;
        double depth = 0.0;
        double shore_distance = std::numeric_limits<double>::infinity();
        WaterZone zone = WaterZone::Terrestrial;
        if (water_map != nullptr) {
            depth = water_map->depth(world_x, world_z);
            shore_distance = water_map->shore_distance(world_x, world_z);
            zone = classify_water_zone(*water_map, world_x, world_z);
        }

        const PlantSpecies& parent_species = species_registry->get(plant.species_id);
        if (!species_allows_location(parent_species, biome, zone, depth, shore_distance)) {
            continue;
        }

        TransformComponent child_transform{};
        child_transform.position = Vec3{world_x, terrain.height(world_x, world_z), world_z};
        const double child_energy = std::clamp(energy_dist(rng_), 3.0, plant.max_energy * 0.6);

        PlantComponent child_component{};
        child_component.species_id = parent_species.id;
        child_component.patch_id = patch_id != kInvalidEcoPatchId ? patch_id : plant.patch_id;
        child_component.max_energy = parent_species.max_energy;
        child_component.energy = std::clamp(child_energy, 2.0, parent_species.max_energy);
        child_component.radius = parent_species.radius;
        child_component.growth_rate = parent_species.growth_rate;
        child_component.seed_interval = parent_species.seed_interval;
        child_component.cleanup_delay = plant.cleanup_delay;

        PlantSeedParams child_params{};
        child_params.seed_min_energy = std::max(1.0, parent_species.max_energy * 0.6);
        child_params.seed_cost = std::max(0.5, parent_species.max_energy * 0.25);
        child_params.seed_radius = parent_species.seed_radius;
        child_params.establish_probability = parent_species.establish_prob;
        context.commands().queue_plant_spawn(
            [child_transform,
             child_component,
             child_params,
             inherit_water = registry.all_of<PlantWaterComponent>(entity)](entt::registry& apply_registry,
                                                                           entt::entity child) {
                apply_registry.emplace<TransformComponent>(child, child_transform);
                apply_registry.emplace<PlantComponent>(child, child_component);
                apply_registry.emplace<PlantSeedParams>(child, child_params);
                if (inherit_water) {
                    apply_registry.emplace<PlantWaterComponent>(child);
                }
                apply_registry.emplace<NameComponent>(child, NameComponent{.value = "plant"});
                return true;
            });

        plant.energy = std::max(0.0, plant.energy - params.seed_cost);
        if (patch_grid != nullptr && patch_grid->enabled() && patch_id != kInvalidEcoPatchId) {
            patch_grid->queue_impact(PatchImpact{
                .tick = context.tick_count(),
                .patch_id = patch_id,
                .kind = PatchImpactKind::SeedDispersal,
                .plant_species_id = plant.species_id,
                .resource_guild = static_cast<std::uint8_t>(plant.species_id % kEcoPatchGuildCount),
                .amount_milli = 1000,
            });
        }
        --spawn_budget;
        ++active_plants;
    }

    update_environment_stats(registry, context.world());
}

void PlantCleanupSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();

    auto view = registry.view<PlantComponent>();
    std::vector<entt::entity> to_destroy;
    for (auto entity : view) {
        auto& plant = view.get<PlantComponent>(entity);
        if (plant.alive) {
            continue;
        }
        if (plant.time_since_depleted >= plant.cleanup_delay) {
            to_destroy.push_back(entity);
        }
    }

    for (const entt::entity entity : to_destroy) {
        context.commands().queue_destroy(entity);
    }
}

}  // namespace evolution::sim
