#include "evolution/sim/flora_v2_system.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/plant_genetics.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/plant_spatial_query.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <sstream>
#include <locale>
#include <vector>

#include <spdlog/spdlog.h>

#include "evolution/sim/environment/plant_structure.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/simulation_context.h"
#include "../diagnostics/plant_diagnostics.h"

namespace evolution::sim {

StateDigestCoverage PlantSeedingSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [tuning, pending_energy, rng] = *this;
    const auto& [seed, interval, water] = tuning;
    digest.fields(seed, interval, water);
    std::ostringstream engine;
    engine.imbue(std::locale::classic());
    engine << rng;
    digest.add(engine.str());
    // pending_patch_seed_energy_ is assigned before reads in each seeding tick.
    return StateDigestCoverage::Covered;
}


namespace {

constexpr double kPlantStockEpsilon = 1e-9;

[[nodiscard]] bool has_full_resprout_reserve(
    const PlantComponent& plant) noexcept {
    return plant.max_resprout_reserve_energy > kPlantStockEpsilon &&
           plant.resprout_reserve_energy >=
               plant.max_resprout_reserve_energy - kPlantStockEpsilon;
}

void split_funded_plant_stock(PlantComponent& plant,
                              double total_energy,
                              double total_nitrogen) noexcept {
    const double funded_energy = std::max(0.0, total_energy);
    const double funded_nitrogen = std::max(0.0, total_nitrogen);
    plant.resprout_reserve_energy = 0.5 * funded_energy;
    plant.max_resprout_reserve_energy = plant.resprout_reserve_energy;
    plant.resprout_reserve_nitrogen = 0.5 * funded_nitrogen;
    plant.energy = funded_energy - plant.resprout_reserve_energy;
    plant.nitrogen = funded_nitrogen - plant.resprout_reserve_nitrogen;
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

}  // namespace

double solar_day_fraction(const PrimaryProductionConfig& config, double sim_time) noexcept {
    const double day_length = config.solar_day_length_s;
    if (day_length <= 0.0) {
        return 0.0;
    }
    const double fraction = std::fmod(sim_time / day_length, 1.0);
    return fraction < 0.0 ? fraction + 1.0 : fraction;
}

double solar_daylight(const PrimaryProductionConfig& config, double sim_time) noexcept {
    const double day_length = config.solar_day_length_s;
    if (day_length <= 0.0) {
        return 1.0;
    }
    // Expression order is load-bearing: it must stay bit-identical to the
    // historical inline formula so plant capture digests do not change.
    const double phase = 2.0 * std::numbers::pi_v<double> * sim_time / day_length;
    return std::clamp(config.minimum_light_fraction +
                          (1.0 - config.minimum_light_fraction) * 0.5 * (1.0 + std::cos(phase)),
                      0.0,
                      1.0);
}

PlantGrowthSystem::PlantGrowthSystem(double solar_capture_scale) noexcept
    : solar_capture_scale_(solar_capture_scale) {}

PlantGrowthSystem::PlantGrowthSystem(
    double solar_capture_scale,
    PlantWaterEcologyConfig water_config,
    PrimaryProductionConfig primary_production) noexcept
    : solar_capture_scale_(solar_capture_scale),
      water_config_(water_config),
      primary_production_(primary_production) {}

namespace {

[[nodiscard]] double clamp01_local(double v) noexcept {
    return std::clamp(v, 0.0, 1.0);
}

[[nodiscard]] WaterZone plant_water_zone(const SimulationWorld& world, const Vec3& position) noexcept {
    const auto* water_map = world.water_map();
    return water_map != nullptr ? classify_water_zone(*water_map, position.x, position.z) : WaterZone::Terrestrial;
}

// Availability from an already-taken soil sample and water zone (the growth loop samples once).
[[nodiscard]] double plant_water_availability(const SimulationWorld& world,
                                             const Vec3& position,
                                             const PlantWaterEcologyConfig& config,
                                             float soil_water_raw,
                                             WaterZone zone) noexcept {
    const double soil_water =
        clamp01_local(static_cast<double>(soil_water_raw) / std::max(0.1, config.soil_water_max));
    double map_water = 0.0;
    if (const auto* water_map = world.water_map()) {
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

[[nodiscard]] double plant_water_availability(const SimulationWorld& world,
                                             const Vec3& position,
                                             const PlantWaterEcologyConfig& config) noexcept {
    const auto* volume = world.soil_volume();
    return plant_water_availability(world, position, config,
                                    volume != nullptr ? volume->sample(position).water : 0.0f,
                                    plant_water_zone(world, position));
}

[[nodiscard]] double plant_water_multiplier(double availability,
                                            double water_affinity,
                                            const PlantWaterEcologyConfig& config) noexcept {
    const double tolerance = 0.42;
    const double stress = clamp01_local(std::abs(availability - preferred_water_availability(water_affinity)) / tolerance);
    const double multiplier = config.max_growth_multiplier -
                              stress * (config.max_growth_multiplier - config.min_growth_multiplier);
    return std::clamp(multiplier, config.min_growth_multiplier, config.max_growth_multiplier);
}

void update_plant_water_component(entt::registry& registry,
                                  entt::entity entity,
                                  const PlantSpeciesTraits* traits,
                                  double dt,
                                  WaterZone zone,
                                  double availability,
                                  double multiplier) {
    auto& water = registry.get_or_emplace<PlantWaterComponent>(entity);
    water.water_zone = static_cast<std::uint8_t>(zone);
    water.availability = availability;
    const double affinity = traits != nullptr ? traits->water_affinity : 0.0;
    const double minimum_water = traits != nullptr ? traits->minimum_water : 0.10;
    water.stress = clamp01_local(std::abs(water.availability - preferred_water_availability(affinity)) / 0.42);
    water.growth_multiplier = multiplier;
    if (water.availability < minimum_water) {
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
    auto* patch_grid = world.eco_patch_grid();

    if (volume == nullptr) {
        return;
    }

    const double dt = context.effective_dt();
    double plant_growth_input = 0.0;
    double plant_nitrogen_uptake = 0.0;
    // Log only: where production is lost between the growth law and realised growth.
    double npp_base = 0.0, npp_potential = 0.0, npp_headroom = 0.0, npp_water = 0.0, npp_light = 0.0,
           npp_mineral = 0.0;
    std::size_t live_plants = 0, full_plants = 0;

    auto view = registry.view<TransformComponent, PlantComponent>();
    const auto* species_registry = world.plant_species_registry();
    auto& genetics_storage = registry.storage<PlantTraitsComponent>();
    const auto* tuning = world.evolution_tuning();
    const PlantEvolutionConfig plant_evolution =
        tuning != nullptr ? tuning->plant_evolution : PlantEvolutionConfig{};

    {
        const double daylight = solar_daylight(primary_production_, context.simulation_time());
        const double nitrogen_per_energy =
            std::max(1e-9, primary_production_.nitrogen_per_energy);
        const double nitrogen_half_saturation =
            std::max(1e-9, primary_production_.nitrogen_half_saturation);

        for (const entt::entity entity : view) {
            const auto& transform = view.get<TransformComponent>(entity);
            auto& plant = view.get<PlantComponent>(entity);
            if (!plant.alive) {
                plant.time_since_depleted += dt;
                continue;
            }

            // The shoot is the grazeable biomass above bite height. Grazing it to
            // zero leaves the crown and basal leaves, which keep fixing energy
            // (a grazing refuge), so herbivores harvest regrowth instead of
            // destroying primary production. A full reserve still resprouts.
            if (plant.energy <= kPlantStockEpsilon) {
                plant.energy = 0.0;
                if (has_full_resprout_reserve(plant)) {
                    plant.energy = plant.resprout_reserve_energy;
                    plant.nitrogen = plant.resprout_reserve_nitrogen;
                    plant.resprout_reserve_energy = 0.0;
                    plant.resprout_reserve_nitrogen = 0.0;
                    plant.seed_timer = 0.0;
                }
            }
            plant.seed_timer += dt;
            if (primary_production_.plant_development_enabled) plant.age_seconds += dt;

            // One soil sample and water classification per plant per tick: nothing below
            // changes the soil before the nitrogen withdrawal at the end of this iteration.
            const SoilVoxel soil = volume->sample(transform.position);
            const double soil_nitrogen = std::max(0.0, static_cast<double>(soil.nitrogen));
            const WaterZone water_zone =
                water_config_.enabled ? plant_water_zone(world, transform.position) : WaterZone::Terrestrial;
            const double availability =
                water_config_.enabled
                    ? plant_water_availability(world, transform.position, water_config_, soil.water, water_zone)
                    : 0.0;

            // The plant's own traits when it has genetics, else its growth form's template.
            PlantTraitsComponent* genetics =
                genetics_storage.contains(entity) ? &genetics_storage.get(entity) : nullptr;
            const PlantSpecies* form =
                species_registry != nullptr ? &species_registry->get(plant.species_id) : nullptr;
            const PlantSpeciesTraits* traits =
                genetics != nullptr ? &genetics->ecology : (form != nullptr ? &form->traits : nullptr);

            double regrowth_efficiency = 1.0;
            double water_multiplier = 1.0;
            if (form != nullptr) {
                regrowth_efficiency = traits->regrowth_efficiency;
                if (water_config_.enabled) {
                    water_multiplier = plant_water_multiplier(
                        availability, traits->water_affinity, water_config_);
                }
            }
            if (water_config_.enabled) {
                update_plant_water_component(registry,
                                             entity,
                                             traits,
                                             dt,
                                             water_zone,
                                             availability,
                                             water_multiplier);
                const auto& water = registry.get<PlantWaterComponent>(entity);
                if (water_config_.lethal_stress_time_s > 0.0 &&
                    water.drought_time >= water_config_.lethal_stress_time_s) {
                    // Keep all stocks until cleanup, where energy export and
                    // nitrogen return are already accounted for.
                    plant.alive = false;
                    plant.death_cause = 2;
                    plant.time_since_depleted = 0.0;
                    continue;
                }
            }
            double light_space_multiplier = 1.0;
            if (patch_grid != nullptr && patch_grid->enabled() &&
                patch_grid->config().affect_plant_growth) {
                light_space_multiplier =
                    patch_grid->sample(transform.position, plant.species_id)
                        .growth_multiplier;
                if (form != nullptr) {
                    const auto dimensions = plant_dimensions(plant, *form, traits->height);
                    light_space_multiplier *= patch_grid->light_availability(
                        transform.position, dimensions.height, dimensions.leaf_area);
                }
            }
            const double mineral_limitation =
                soil_nitrogen / (soil_nitrogen + nitrogen_half_saturation);
            const double dormant_multiplier = plant.alive ? 1.0 : 0.65;
            {
                const double base = std::max(0.0, plant.growth_rate) * std::max(0.0, regrowth_efficiency) *
                                    std::max(0.0, solar_capture_scale_) * daylight * dormant_multiplier * dt *
                                    (genetics != nullptr ? genetics->growth_multiplier : 1.0);
                npp_base += base;
                npp_water += base * std::clamp(water_multiplier, 0.0, 1.5);
                npp_light += base * std::clamp(light_space_multiplier, 0.0, 1.0);
                npp_mineral += base * mineral_limitation;
                ++live_plants;
            }
            const double potential_npp =
                std::max(0.0, plant.growth_rate) *
                std::max(0.0, regrowth_efficiency) *
                std::max(0.0, solar_capture_scale_) * daylight *
                std::clamp(water_multiplier, 0.0, 1.5) *
                std::clamp(light_space_multiplier, 0.0, 1.0) *
                mineral_limitation * dormant_multiplier * dt *
                (genetics != nullptr ? genetics->growth_multiplier : 1.0);
            // Toxins are nitrogen-rich: defended tissue needs more N per energy.
            const double plant_nitrogen_per_energy =
                genetics != nullptr ? nitrogen_per_energy * genetics->nitrogen_per_energy_multiplier
                                    : nitrogen_per_energy;
            const double shoot_headroom =
                std::max(0.0, plant.max_energy - plant.energy);
            const double reserve_headroom = std::max(
                0.0,
                plant.max_resprout_reserve_energy -
                    plant.resprout_reserve_energy);
            double energy_gain = std::min(
                potential_npp, shoot_headroom + reserve_headroom);
            npp_potential += potential_npp;
            npp_headroom += energy_gain;
            if (shoot_headroom + reserve_headroom <= 1e-9) ++full_plants;

            const int ix = std::clamp(static_cast<int>(transform.position.x / volume->voxel_size()),
                                      0, volume->width() - 1);
            const int iy = std::clamp(static_cast<int>(transform.position.y / volume->voxel_size()),
                                      0, volume->height() - 1);
            const int iz = std::clamp(static_cast<int>(transform.position.z / volume->voxel_size()),
                                      0, volume->depth() - 1);
            const double discrete_nitrogen =
                std::max(0.0, static_cast<double>(volume->at(ix, iy, iz).nitrogen));
            energy_gain = std::min(
                energy_gain, discrete_nitrogen / plant_nitrogen_per_energy);
            const double nitrogen_uptake = energy_gain * plant_nitrogen_per_energy;
            if (energy_gain > 0.0) {
                const double shoot_gain = std::min(energy_gain, shoot_headroom);
                const double reserve_gain = energy_gain - shoot_gain;
                plant.energy += shoot_gain;
                plant.nitrogen += shoot_gain * plant_nitrogen_per_energy;
                // Fruit: a share of new shoot tissue is undefended, easily digested food
                // that carries seeds (eaten first; a label inside plant.energy, not a stock).
                if (genetics != nullptr && genetics->fruit_investment > 0.0 && plant_evolution.enabled) {
                    const double cap = plant_evolution.fruit_cap_fraction * plant.max_energy;
                    genetics->fruit_energy = std::min(
                        {plant.energy, cap,
                         genetics->fruit_energy + genetics->fruit_investment * shoot_gain});
                }
                plant.resprout_reserve_energy += reserve_gain;
                plant.resprout_reserve_nitrogen +=
                    reserve_gain * plant_nitrogen_per_energy;
                if (primary_production_.plant_development_enabled) {
                    plant.development = std::min(1.0, plant.development +
                        energy_gain / std::max(1.0, plant.max_energy));
                }
                plant_growth_input += energy_gain;
                plant_nitrogen_uptake += nitrogen_uptake;
                auto voxel = volume->at(ix, iy, iz);
                voxel.nitrogen = static_cast<float>(
                    std::max(0.0, discrete_nitrogen - nitrogen_uptake));
                if (water_config_.enabled) {
                    voxel.water = static_cast<float>(std::max(
                        0.0,
                        static_cast<double>(voxel.water) -
                            energy_gain *
                                std::max(0.0,
                                         water_config_.plant_uptake_per_growth)));
                    volume->mark_soil_water_active_region(transform.position);
                }
            }

            if (plant.energy <= 0.0) {
                plant.energy = 0.0;
            } else if (plant.alive) {
                plant.time_since_depleted = 0.0;
            }
        }
        world.energy_economy().record_storage_effect(
            EnergyFlowKind::ExternalInput, plant_growth_input);
        world.energy_economy().record_primary_production(
            plant_growth_input, plant_nitrogen_uptake);
        diagnostics::LogPlantProductionIfDue(registry, world, diagnostics::PlantProductionSample{
            .now = context.simulation_time(),
            .dt = dt,
            .live_plants = live_plants,
            .full_plants = full_plants,
            .npp_base = npp_base,
            .npp_water = npp_water,
            .npp_light = npp_light,
            .npp_mineral = npp_mineral,
            .npp_potential = npp_potential,
            .npp_headroom = npp_headroom,
            .realised = plant_growth_input,
        });
        return;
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
    double seeding_storage_adjustment = 0.0;
    const auto* terrain_ptr = world.terrain();
    if (terrain_ptr == nullptr) {
        return;
    }
    SoilVolume* volume = world.soil_volume();

    if (volume == nullptr) {
        return;
    }

    PopulationConfig population_config{};
    PopulationSnapshot population_snapshot{};
    if (const auto* monitor = world.population_monitor()) {
        population_config = monitor->config;
        population_snapshot = monitor->latest;
    }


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

    // Seeding is autonomous and local (seed energy, patch capacity, crowding);
    // there is no global plant cap.
    const double seeding_multiplier = 1.0;

    std::size_t spawn_budget = std::numeric_limits<std::size_t>::max();
    if (seeding_multiplier <= 0.0 || spawn_budget == 0) {
        update_environment_stats(registry, context.world());
        return;
    }

    const auto* spatial_index = world.plant_spatial_index();
    const auto* evolution_tuning = world.evolution_tuning();
    const PlantEvolutionConfig plant_evolution =
        evolution_tuning != nullptr ? evolution_tuning->plant_evolution : PlantEvolutionConfig{};
    const auto& genome_storage = registry.storage<PlantGenome>();
    const auto& stable_storage = registry.storage<EntityStableIdComponent>();
    PlantDemography no_stats{};
    PlantDemography& demography =
        world.environment_stats() != nullptr ? world.environment_stats()->demography : no_stats;
    pending_patch_seed_energy_.assign(
        patch_grid != nullptr ? patch_grid->patch_count() : 0U, 0.0);

    auto view = registry.view<TransformComponent, PlantComponent, PlantSeedParams>();

    for (auto entity : view) {
        auto& transform = view.get<TransformComponent>(entity);
        auto& plant = view.get<PlantComponent>(entity);
        auto& params = view.get<PlantSeedParams>(entity);

        if (!plant.alive) {
            continue;
        }
        if (plant.development < params.minimum_development) continue;
        if (plant.energy < params.seed_min_energy) {
            continue;
        }
        if (plant.seed_timer + 1e-9 < plant.seed_interval) {
            continue;
        }

        plant.seed_timer = 0.0;
        ++demography.seed_attempts;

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
            const double check_radius = plant.radius * 1.35;
            spatial_index->for_each_in_radius(registry, Vec3{world_x, 0.0, world_z}, check_radius, 
                [&too_crowded](entt::entity, double) {
                    too_crowded = true;
                });
            if (too_crowded) {
                ++demography.rejected_crowded;
                continue;
            }
        }

        const Vec3 normal = terrain.normal(world_x, world_z);
        if (normal.y < 0.45) {
            ++demography.rejected_terrain;
            continue;
        }
        const auto patch_id = patch_grid != nullptr ? patch_grid->patch_at(Vec3{world_x, 0.0, world_z})
                                                    : kInvalidEcoPatchId;
        const double patch_seeding_multiplier =
            patch_grid != nullptr && patch_grid->enabled() && patch_grid->config().affect_plant_seeding
                ? patch_grid->sample(patch_id, plant.species_id).seeding_multiplier
                : 1.0;
        if (patch_grid != nullptr &&
            patch_id != kInvalidEcoPatchId) {
            const auto patch = patch_grid->sample(patch_id, plant.species_id);
            const double pending =
                patch_id < pending_patch_seed_energy_.size()
                    ? pending_patch_seed_energy_[patch_id]
                    : 0.0;
            const double seed_energy = std::min(
                std::max(0.0, plant.energy), std::max(0.0, params.seed_cost));
            const double child_shoot_energy = 0.5 * seed_energy;
            if (patch.total_biomass + pending + child_shoot_energy >
                patch_grid->config().carrying_capacity_per_patch) {
                ++demography.rejected_capacity;
                continue;
            }
        }
        // The seed's own genome: the parent's, mutated on a per-event stream (no shared RNG).
        const PlantSpecies& parent_form = species_registry->get(plant.species_id);
        PlantGenome child_genome = genome_storage.contains(entity)
                                       ? genome_storage.get(entity)
                                       : founder_plant_genome(parent_form, 0U);
        if (plant_evolution.enabled) {
            const std::uint64_t parent_key = stable_storage.contains(entity)
                                                 ? stable_storage.get(entity).id
                                                 : static_cast<std::uint64_t>(entt::to_integral(entity));
            child_genome = mutate_plant_genome(
                child_genome, plant_evolution,
                mix_seed(tuning_.seed ^ (parent_key << 20U) ^ context.tick_count()));
        }
        double habitat_suitability = 1.0;
        if (tuning_.establishment_water.enabled) {
            const double availability = plant_water_availability(
                world, Vec3{world_x, terrain.height(world_x, world_z), world_z},
                tuning_.establishment_water);
            habitat_suitability = water_habitat_match(availability, child_genome.water_affinity);
            if (patch_grid != nullptr && patch_grid->enabled()) {
                habitat_suitability *= patch_grid->light_availability(
                    Vec3{world_x, 0.0, world_z}, child_genome.height * 0.35);
                habitat_suitability *= 1.0 - patch_grid->canopy_cover(patch_id);
            }
        }
        const double effective_establish_probability =
            std::clamp(params.establish_probability * seeding_multiplier * patch_seeding_multiplier * habitat_suitability, 0.0, 1.0);
        if (probability(rng_) > effective_establish_probability) {
            ++demography.rejected_establishment;
            continue;
        }

        const float soil_sample = volume->sample(Vec3{world_x, transform.position.y, world_z}).nitrogen;

        if (soil_sample < 0.5F) {
            ++demography.rejected_soil;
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
            ++demography.rejected_terrain;
            continue;
        }

        TransformComponent child_transform{};
        child_transform.position = Vec3{world_x, terrain.height(world_x, world_z), world_z};
        const double seed_debit = std::min(
            std::max(0.0, plant.energy), std::max(0.0, params.seed_cost));
        if (seed_debit <= 0.0) {
            continue;
        }

        PlantComponent child_component{};
        child_component.species_id = parent_species.id;
        child_component.patch_id = patch_id;
        child_component.max_energy = parent_species.max_energy;
        child_component.radius = parent_species.radius;
        child_component.growth_rate = parent_species.growth_rate;
        child_component.seed_interval = plant_seed_interval(parent_species, child_genome);
        child_component.cleanup_delay = plant.cleanup_delay;
        const double parent_energy_before = plant.energy;
        const double seed_nitrogen = parent_energy_before > 0.0
                                         ? std::min(
                                               std::max(0.0, plant.nitrogen),
                                               std::max(0.0, plant.nitrogen) *
                                                   seed_debit / parent_energy_before)
                                         : 0.0;
        split_funded_plant_stock(child_component, seed_debit, seed_nitrogen);

        auto child_params = plant_seed_params(parent_species, child_genome);
        child_params.minimum_development = params.minimum_development;
        if (params.minimum_development > 0.0) {
            child_component.development = std::clamp(
                seed_debit / std::max(1.0, parent_species.max_energy), 0.05, 0.3);
        }

        context.commands().queue_plant_spawn(
            [child_transform,
             child_component,
             child_params,
             child_genome,
             child_traits = derive_plant_traits(parent_species, child_genome, plant_evolution),
             inherit_water = registry.all_of<PlantWaterComponent>(entity)](entt::registry& apply_registry,
                                                                           entt::entity child) {
                apply_registry.emplace<TransformComponent>(child, child_transform);
                apply_registry.emplace<PlantComponent>(child, child_component);
                apply_registry.emplace<PlantSeedParams>(child, child_params);
                apply_registry.emplace<PlantGenome>(child, child_genome);
                apply_registry.emplace<PlantTraitsComponent>(child, child_traits);
                if (inherit_water) {
                    apply_registry.emplace<PlantWaterComponent>(child);
                }
                apply_registry.emplace<NameComponent>(child, NameComponent{.value = "plant"});
                return true;
            });
        if (patch_id != kInvalidEcoPatchId &&
            patch_id < pending_patch_seed_energy_.size()) {
            pending_patch_seed_energy_[patch_id] += child_component.energy;
        }

        plant.energy = std::max(0.0, plant.energy - seed_debit);
        plant.nitrogen = std::max(0.0, plant.nitrogen - seed_nitrogen);
        if (auto* parent_traits = registry.try_get<PlantTraitsComponent>(entity)) {
            parent_traits->fruit_energy = std::min(parent_traits->fruit_energy, plant.energy);
        }
        seeding_storage_adjustment +=
            child_component.energy + child_component.resprout_reserve_energy +
            plant.energy - parent_energy_before;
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
        ++demography.wind_established;
    }

    world.energy_economy().record_storage_effect(
        EnergyFlowKind::PlantSeedingAdjustment, seeding_storage_adjustment);
    update_environment_stats(registry, context.world());
}

void SeedDispersalSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    if (const auto* flora = registry.ctx().find<FloraV3View>(); flora != nullptr && flora->world != nullptr) {
        // Native packets only: V3 has no legacy plants, soil species or legacy gut seeds. A stale
        // handle is acknowledged as nothing to settle and leaves both ledgers unchanged.
        const std::uint64_t tick = context.tick_count();
        for (auto [carrier, gut, transform] : registry.view<GutSeedComponent, TransformComponent>().each()) {
            std::uint8_t kept = 0;
            for (std::uint8_t i = 0; i < gut.count; ++i) {
                const GutSeedPacket packet = gut.packets[i];
                if (packet.release_tick > tick || packet.flora_packet_id == 0) {
                    gut.packets[kept++] = packet;
                    continue;
                }
                (void)flora->world->drop_packet(packet.flora_packet_id,
                                                flora->world->cell_at(transform.position.x, transform.position.z));
            }
            gut.count = kept;
        }
        return;
    }
    const auto* terrain = world.terrain();
    const auto* species_registry = world.plant_species_registry();
    SoilVolume* volume = world.soil_volume();
    if (terrain == nullptr || species_registry == nullptr || volume == nullptr) {
        return;
    }
    auto view = registry.view<GutSeedComponent, TransformComponent>();
    if (view.size_hint() == 0) {
        return;
    }
    const auto* tuning = world.evolution_tuning();
    const PlantEvolutionConfig config = tuning != nullptr ? tuning->plant_evolution : PlantEvolutionConfig{};
    const auto* biome_map = world.biome_map();
    const auto* water_map = world.water_map();
    const auto* spatial_index = world.plant_spatial_index();
    auto* patch_grid = world.eco_patch_grid();
    const std::uint64_t tick = context.tick_count();
    PlantDemography no_stats{};
    PlantDemography& demography =
        world.environment_stats() != nullptr ? world.environment_stats()->demography : no_stats;
    double germinated_energy = 0.0;
    double germinated_nitrogen = 0.0;
    // EVOL_FLORA_V2: gut packets are a ledger stock, so germination is an internal transfer.
    const bool on_ledger = tuning != nullptr && (tuning->flora_v2 || tuning->flora_v3);
    double decayed_energy = 0.0;
    double decayed_nitrogen_returned = 0.0;
    double decayed_nitrogen_exported = 0.0;

    for (const entt::entity carrier : view) {
        auto& gut = view.get<GutSeedComponent>(carrier);
        const Vec3 drop = view.get<TransformComponent>(carrier).position;
        std::uint8_t kept = 0;
        for (std::uint8_t i = 0; i < gut.count; ++i) {
            const GutSeedPacket packet = gut.packets[i];
            if (packet.release_tick > tick) {
                gut.packets[kept++] = packet;
                continue;
            }
            if (packet.flora_packet_id != 0) {
                if (const auto* flora = registry.ctx().find<FloraV2View>(); flora != nullptr && flora->world != nullptr) {
                    flora->world->drop_packet(packet.flora_packet_id, flora->world->cell_at(drop.x, drop.z));
                }
                continue;
            }
            ++demography.gut_failed;  // Undone below if the seed establishes.
            const bool established = [&]() -> bool {
                const PlantSpecies& form = species_registry->get(packet.species_id);
                const double x = std::clamp(drop.x, 0.0, static_cast<double>(terrain->width() - 1) * terrain->cell_size());
                const double z = std::clamp(drop.z, 0.0, static_cast<double>(terrain->height_cells() - 1) * terrain->cell_size());
                if (terrain->normal(x, z).y < 0.45) return false;
                if (spatial_index != nullptr) {
                    bool crowded = false;
                    spatial_index->for_each_in_radius(registry, Vec3{x, 0.0, z}, form.radius * 1.35,
                                                      [&crowded](entt::entity, double) { crowded = true; });
                    if (crowded) return false;
                }
                const BiomeId biome = biome_map != nullptr ? biome_map->sample(x, z) : BiomeId::Plains;
                double depth = 0.0;
                double shore = std::numeric_limits<double>::infinity();
                WaterZone zone = WaterZone::Terrestrial;
                if (water_map != nullptr) {
                    depth = water_map->depth(x, z);
                    shore = water_map->shore_distance(x, z);
                    zone = classify_water_zone(*water_map, x, z);
                }
                if (!species_allows_location(form, biome, zone, depth, shore)) return false;
                const Vec3 site{x, terrain->height(x, z), z};
                if (volume->sample(site).nitrogen < 0.5F) return false;
                const auto patch_id = patch_grid != nullptr ? patch_grid->patch_at(site) : kInvalidEcoPatchId;
                double suitability = 1.0;
                if (establishment_water_.enabled) {
                    suitability = water_habitat_match(plant_water_availability(world, site, establishment_water_),
                                                      packet.genome.water_affinity);
                    if (patch_grid != nullptr && patch_grid->enabled()) {
                        suitability *= patch_grid->light_availability(site, packet.genome.height * 0.35);
                        suitability *= 1.0 - patch_grid->canopy_cover(patch_id);
                    }
                }
                const PlantSeedParams params = plant_seed_params(form, packet.genome);
                const double establish = std::clamp(
                    params.establish_probability * suitability *
                        (1.0 - config.coat_germination_penalty * packet.genome.seed_coat),
                    0.0, 1.0);
                const std::uint64_t carrier_key = static_cast<std::uint64_t>(entt::to_integral(carrier));
                if (unit_from_seed(tick ^ (carrier_key << 24U) ^ (std::uint64_t{i} << 56U) ^ 0x5EEDD15CULL) >= establish) {
                    return false;  // Seed lost: off-ledger since ingestion (legacy), or decays below (V2).
                }

                PlantComponent child{};
                child.species_id = form.id;
                child.patch_id = patch_id;
                child.max_energy = form.max_energy;
                child.radius = form.radius;
                child.growth_rate = form.growth_rate;
                child.seed_interval = plant_seed_interval(form, packet.genome);
                child.cleanup_delay = 8.0;
                split_funded_plant_stock(child, packet.energy, packet.nitrogen);
                germinated_energy += child.energy + child.resprout_reserve_energy;
                --demography.gut_failed;
                ++demography.gut_established;
                germinated_nitrogen += packet.nitrogen;
                context.commands().queue_plant_spawn(
                    [site, child, params, genome = packet.genome,
                     traits = derive_plant_traits(form, packet.genome, config),
                     water = establishment_water_.enabled](entt::registry& apply_registry, entt::entity plant) {
                        apply_registry.emplace<TransformComponent>(plant, TransformComponent{.position = site});
                        apply_registry.emplace<PlantComponent>(plant, child);
                        apply_registry.emplace<PlantSeedParams>(plant, params);
                        apply_registry.emplace<PlantGenome>(plant, genome);
                        apply_registry.emplace<PlantTraitsComponent>(plant, traits);
                        if (water) apply_registry.emplace<PlantWaterComponent>(plant);
                        apply_registry.emplace<NameComponent>(plant, NameComponent{.value = "plant"});
                        return true;
                    });
                return true;
            }();
            if (!established && on_ledger) {
                // A seed that fails to establish decays where it was dropped: its N returns to
                // the soil and its chemical energy is respired.
                const double returned = volume->add_nitrogen_at(drop, packet.nitrogen);
                decayed_nitrogen_returned += returned;
                decayed_nitrogen_exported += std::max(0.0, packet.nitrogen - returned);
                decayed_energy += packet.energy;
            }
        }
        gut.count = kept;
    }
    if (on_ledger) {
        if (decayed_energy > 0.0) {
            world.energy_economy().record_storage_effect(EnergyFlowKind::PlantSeedingAdjustment, -decayed_energy);
        }
        world.energy_economy().record_nutrient_return(decayed_nitrogen_returned);
        world.energy_economy().record_nitrogen_export(decayed_nitrogen_exported);
        return;
    }
    if (germinated_energy > 0.0) {
        world.energy_economy().record_storage_effect(EnergyFlowKind::PlantSeedingAdjustment, germinated_energy);
    }
    if (germinated_nitrogen > 0.0) {
        world.energy_economy().record_external_nitrogen_input(germinated_nitrogen);
    }
}

void PlantCleanupSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();

    auto view = registry.view<PlantComponent, TransformComponent>();
    std::vector<entt::entity> to_destroy;
    for (auto entity : view) {
        auto& plant = view.get<PlantComponent>(entity);
        if (plant.alive) {
            continue;
        }
        if (plant.time_since_depleted >= plant.cleanup_delay) {
            to_destroy.push_back(entity);
            if (auto* stats = context.world().environment_stats()) {
                ++(plant.death_cause == 2 ? stats->demography.deaths_drought : stats->demography.deaths_other);
            }
        }
    }

    double cleanup_export = 0.0;
    double returned_nitrogen = 0.0;
    double exported_nitrogen = 0.0;
    for (const entt::entity entity : to_destroy) {
        auto& plant = registry.get<PlantComponent>(entity);
        cleanup_export -=
            std::max(0.0, plant.energy) +
            std::max(0.0, plant.resprout_reserve_energy);
        const double remaining_nitrogen =
            std::max(0.0, plant.nitrogen) +
            std::max(0.0, plant.resprout_reserve_nitrogen);
        double returned = 0.0;
        if (auto* soil = context.world().soil_volume()) {
            returned = soil->add_nitrogen_at(
                registry.get<TransformComponent>(entity).position,
                remaining_nitrogen);
        }
        returned_nitrogen += returned;
        exported_nitrogen +=
            std::max(0.0, remaining_nitrogen - returned);
        plant.energy = 0.0;
        plant.nitrogen = 0.0;
        plant.resprout_reserve_energy = 0.0;
        plant.resprout_reserve_nitrogen = 0.0;
        context.commands().queue_destroy(entity);
    }
    context.world().energy_economy().record_storage_effect(
        EnergyFlowKind::PlantCleanupExport, cleanup_export);
    context.world().energy_economy().record_nutrient_return(returned_nitrogen);
    context.world().energy_economy().record_nitrogen_export(exported_nitrogen);
}

}  // namespace evolution::sim
