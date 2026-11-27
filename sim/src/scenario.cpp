#include "evolution/sim/scenario.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

#include <spdlog/spdlog.h>

#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/digestion_system.h"
#include "evolution/sim/disease_system.h"
#include "evolution/sim/scent_system.h"
#include "evolution/sim/flora_v2_system.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/game_trail_system.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/energy_accounting_system.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/soil_system.h"
#include "evolution/sim/environment/water_ecology_system.h"
#include "evolution/sim/maturity_tracking_system.h"
#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/motor_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/physics/simple_backend.h"
#include "evolution/sim/physics_system.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/reproduction_system.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/stats_system.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

[[nodiscard]] Vec3 random_position_on_terrain(const Terrain& terrain,
                                              std::mt19937_64& rng) {
    std::uniform_real_distribution<double> dist_x(
        0.0, static_cast<double>(terrain.width() - 1) * terrain.cell_size());
    std::uniform_real_distribution<double> dist_z(
        0.0, static_cast<double>(terrain.height_cells() - 1) * terrain.cell_size());

    const double x = dist_x(rng);
    const double z = dist_z(rng);
    const double y = terrain.height(x, z);
    return Vec3{x, y, z};
}

[[nodiscard]] Vec3 random_position_near_plants(entt::registry& registry,
                                               const Terrain& terrain,
                                               std::mt19937_64& rng,
                                               const std::vector<Vec3>& plant_positions) {
    if (plant_positions.empty()) {
        return random_position_on_terrain(terrain, rng);
    }

    std::uniform_int_distribution<std::size_t> pick_plant(0, plant_positions.size() - 1);
    std::uniform_real_distribution<double> jitter_angle(0.0, 2.0 * std::numbers::pi_v<double>);
    std::uniform_real_distribution<double> jitter_radius(0.0, 0.75);

    const Vec3 base = plant_positions[pick_plant(rng)];
    const double angle = jitter_angle(rng);
    const double radius = jitter_radius(rng);
    const double max_x = static_cast<double>(terrain.width() - 1) * terrain.cell_size();
    const double max_z = static_cast<double>(terrain.height_cells() - 1) * terrain.cell_size();
    const double x = std::clamp(base.x + std::cos(angle) * radius, 0.0, max_x);
    const double z = std::clamp(base.z + std::sin(angle) * radius, 0.0, max_z);
    const double y = terrain.height(x, z);
    return Vec3{x, y, z};
}

void attach_water_ecology_components(entt::registry& registry,
                                     const WaterEcologyConfig& config) {
    if (!config.enabled) {
        return;
    }
    if (config.plant_water.enabled) {
        auto plants = registry.view<PlantComponent>();
        for (auto entity : plants) {
            [[maybe_unused]] auto& water = registry.get_or_emplace<PlantWaterComponent>(entity);
        }
    }
    if (config.creature_hydration.enabled) {
        auto creatures = registry.view<MetabolismComponent>();
        for (auto entity : creatures) {
            auto& hydration = registry.get_or_emplace<HydrationComponent>(entity);
            hydration.max_water = std::max(1.0, config.creature_hydration.max_water);
            hydration.water = hydration.max_water;
            hydration.basal_thirst_rate = config.creature_hydration.basal_thirst_rate;
            hydration.movement_thirst_scale = config.creature_hydration.movement_thirst_scale;
            auto& drink = registry.get_or_emplace<DrinkIntent>(entity);
            drink.reach = config.creature_hydration.drink_reach;
            drink.rate = config.creature_hydration.drink_rate;
            drink.drink_threshold = config.creature_hydration.drink_threshold;
            drink.critical_reflex_threshold = config.creature_hydration.critical_threshold;
        }
    }
}

void apply_founder_maturity(entt::registry& registry,
                            entt::entity entity,
                            const genetics::GenomeStorage& storage,
                            genetics::GenomeId genome_id,
                            const EvolutionTuning* tuning) {
    auto* lifecycle = registry.try_get<LifecycleComponent>(entity);
    auto* metabolism = registry.try_get<MetabolismComponent>(entity);
    auto* reproduction = registry.try_get<ReproductionComponent>(entity);
    if (lifecycle == nullptr || metabolism == nullptr) {
        return;
    }

    const auto* genome = storage.get(genome_id);
    if (genome == nullptr || genome->life_stages() == nullptr || genome->life_stages()->size() == 0) {
        return;
    }

    const auto* life_stages = genome->life_stages();
    std::uint32_t target_stage_index = life_stages->size() - 1;
    for (std::uint32_t idx = 0; idx < life_stages->size(); ++idx) {
        const auto* stage = life_stages->Get(idx);
        if (stage != nullptr && stage->reproduction_allowed()) {
            target_stage_index = idx;
            break;
        }
    }

    const auto* stage = life_stages->Get(target_stage_index);
    if (stage == nullptr) {
        return;
    }

    lifecycle->stage_index = target_stage_index;
    lifecycle->age = std::max(0.0, static_cast<double>(stage->age()));
    lifecycle->energy_scale = stage->energy_scale();
    lifecycle->size_scale = stage->size_scale();
    lifecycle->reproduction_allowed = stage->reproduction_allowed();
    if (lifecycle->base_max_energy > 0.0) {
        metabolism->max_energy = std::max(1.0, lifecycle->base_max_energy * lifecycle->energy_scale);
    }
    if (lifecycle->base_basal_rate > 0.0) {
        const double stage_metabolic_scale =
            std::clamp(lifecycle->energy_scale * lifecycle->size_scale, 0.35, 1.25);
        metabolism->basal_rate = std::max(0.01, lifecycle->base_basal_rate * stage_metabolic_scale);
    }
    const double start_fraction =
        tuning != nullptr ? std::clamp(tuning->starting_energy_fraction, 0.0, 1.0) : 1.0;
    metabolism->energy = metabolism->max_energy * start_fraction;
    metabolism->age = lifecycle->age;

    if (reproduction != nullptr) {
        if (lifecycle->reproduction_allowed) {
            const std::uint64_t mixed = genome_id * 11400714819323198485ull + 0x9E3779B97F4A7C15ull;
            const double phase =
                static_cast<double>((mixed >> 40U) & 0xFFFFFFU) /
                static_cast<double>(0x1000000U);
            reproduction->timer = std::max(0.0, reproduction->cooldown * phase);
        } else {
            reproduction->timer = std::numeric_limits<double>::infinity();
        }
    }
}

[[nodiscard]] bool spawn_founder_creature(entt::registry& registry,
                                          SimulationWorld& world,
                                          genetics::GenomeStorage& storage,
                                          genetics::GenomeId genome_id,
                                          const Terrain& terrain,
                                          std::mt19937_64& rng,
                                          const std::vector<Vec3>& plant_positions,
                                          bool mature_founder,
                                          double& nearest_plant_dist_sum,
                                          double& nearest_plant_dist_max,
                                          std::size_t& nearest_plant_samples) {
    const entt::entity entity = world.create_entity();
    const auto build_result =
        genetics::PhenotypeBuilder::build(genome_id, registry, entity, storage, &world);
    if (!build_result.ok) {
        spdlog::warn("Failed to build phenotype: {}", build_result.msg);
        registry.destroy(entity);
        return false;
    }

    auto& transform = registry.get<TransformComponent>(entity);
    transform.position = random_position_near_plants(registry, terrain, rng, plant_positions);
    if (mature_founder) {
        apply_founder_maturity(registry,
                               entity,
                               storage,
                               genome_id,
                               world.evolution_tuning());
    }
    if (auto* body = registry.try_get<BiomechanicsV2>(entity)) {
        const auto& tuning = *world.evolution_tuning();
        if (mature_founder) {
            body->budget.grams = static_cast<int>(std::round(body->budget.allocation.adult_kg * 1000.0));
            // The mature-founder contract starts at the first reproductive stage.
            // Fund its already developed brood in the opening mass/energy inventory.
            body->budget.brood_g = body->birth_g;
        }
        body->budget.charge_uJ = static_cast<biomechanics_v2::Count>(
            biomechanics_v2::capacity(body->budget.grams, body->budget.allocation) *
            std::clamp(tuning.starting_energy_fraction, 0.0, 1.0));
        refresh_biomechanics(registry, entity, *body, tuning.basal_rate_scale);
    }
    if (auto* metabolism = registry.try_get<MetabolismComponent>(entity)) {
        metabolism->energy = std::clamp(metabolism->energy, 0.0, metabolism->max_energy);
    }
    if (!plant_positions.empty()) {
        double min_dist_sq = std::numeric_limits<double>::infinity();
        for (const Vec3& plant_pos : plant_positions) {
            const double dx = transform.position.x - plant_pos.x;
            const double dz = transform.position.z - plant_pos.z;
            const double dist_sq = dx * dx + dz * dz;
            min_dist_sq = std::min(min_dist_sq, dist_sq);
        }
        const double min_dist = std::sqrt(std::max(0.0, min_dist_sq));
        nearest_plant_dist_sum += min_dist;
        nearest_plant_dist_max = std::max(nearest_plant_dist_max, min_dist);
        ++nearest_plant_samples;
    }

    const std::string name = "creature_" + std::to_string(genome_id);
    registry.emplace_or_replace<NameComponent>(entity, NameComponent{.value = name});
    world.ensure_lineage_registry();
    if (auto* lineage_registry = world.lineage_registry()) {
        const LineageId lineage_id = lineage_registry->create_founder(genome_id);
        lineage_registry->record_birth(lineage_id);
        registry.emplace_or_replace<LineageComponent>(
            entity,
            LineageComponent{.lineage_id = lineage_id,
                             .founder_lineage = lineage_id,
                             .genome_id = genome_id,
                             .founder_genome = genome_id});
    }
    return true;
}

}  // namespace

void seed_initial_population(entt::registry& registry,
                             genetics::GenomeStorage& storage,
                             const SimulationScenario& scenario) {
    SimulationWorld world{registry};
    seed_initial_population(registry, world, storage, scenario);
}

void seed_initial_population(entt::registry& registry,
                             SimulationWorld& world,
                             genetics::GenomeStorage& storage,
                             const SimulationScenario& scenario) {
    const auto* terrain = world.terrain();
    if (terrain == nullptr) {
        spdlog::warn("Cannot spawn population: terrain service missing");
        return;
    }

    std::mt19937_64 rng(scenario.genome_seed);
    std::vector<Vec3> plant_positions;
    if (const auto* flora = registry.ctx().find<FloraV3View>(); flora != nullptr && flora->world != nullptr) {
        // No legacy plants: founders start beside living V3 anchors, which are all on land.
        const auto& grid = *flora->world;
        for (std::size_t seat = 0; seat < grid.plants.size(); ++seat) {
            if (grid.plants[seat].id == 0) continue;
            const double x = grid.anchor_x(static_cast<int>(seat));
            const double z = grid.anchor_z(static_cast<int>(seat));
            plant_positions.push_back(Vec3{x, terrain->height(x, z), z});
        }
    } else {
        auto plants = registry.view<TransformComponent, PlantComponent>();
        plant_positions.reserve(plants.size_hint());
        for (auto entity : plants) {
            const auto& plant = plants.get<PlantComponent>(entity);
            if (!plant.alive) {
                continue;
            }
            plant_positions.push_back(plants.get<TransformComponent>(entity).position);
        }
    }
    spdlog::info("Initial population seed context: sampled_plant_positions={}", plant_positions.size());
    double nearest_plant_dist_sum = 0.0;
    double nearest_plant_dist_max = 0.0;
    std::size_t nearest_plant_samples = 0;
    std::vector<genetics::GenomeId> founder_genomes;

    if (!scenario.imported_genome_cohort.empty()) {
        founder_genomes = storage.import_genomes(scenario.imported_genome_cohort,
                                                 scenario.initial_population);
        spdlog::info("Imported {} founder genomes from {}",
                     founder_genomes.size(),
                     scenario.imported_genome_cohort.string());
    }

    // The reserve gene draws from its own stream so the founders' other genes are unchanged.
    const bool founder_reserve_gene = scenario.reserve_horizon_founder_max_s >= 0.0;
    std::mt19937_64 reserve_rng(scenario.genome_seed ^ 0x510E527FADE682D1ULL);
    const auto with_founder_reserve = [&](genetics::GenomeId id) {
        const double lo = std::max(0.0, scenario.reserve_horizon_founder_min_s);
        const double hi = std::max(lo, scenario.reserve_horizon_founder_max_s);
        const double unit = static_cast<double>(reserve_rng() >> 11U) * 0x1.0p-53;
        evolution::genome::GenomeT genome;
        storage.get(id)->UnPackTo(&genome);
        genome.reserve_horizon_s = static_cast<float>(lo + (hi - lo) * unit);
        return storage.insert(std::move(genome));
    };

    std::size_t spawned = 0;
    if (founder_genomes.empty()) {
        for (std::size_t i = 0; i < scenario.initial_population; ++i) {
            genetics::GenomeId genome_id = 0;
            // With founder_carnivores set, the first N founders are carnivores (heritable diet:
            // body mass_density > 780) and the rest herbivores.
            const bool control_diet = scenario.founder_carnivores >= 0;
            const bool want_carnivore =
                control_diet && i < static_cast<std::size_t>(scenario.founder_carnivores);
            for (int attempt = 0; attempt < (control_diet ? 512 : 1); ++attempt) {
                genome_id = storage.create_random(rng(), genetics::FounderPriorOptions{
                    .scent_seeded = scenario.scent.founder_seeded,
                    .raw_optics = scenario.brain_contract == BrainContractVersion::RawOpticsV1,
                    .biomechanics_v2 = scenario.biomechanics_v2_enabled});
                const auto* genome = storage.get(genome_id);
                const bool carnivore = genome != nullptr && genome->body() != nullptr &&
                                       genome->body()->mass_density() > 780.0f;
                if (!control_diet || carnivore == want_carnivore) {
                    break;
                }
            }
            if (founder_reserve_gene && storage.get(genome_id) != nullptr) {
                genome_id = with_founder_reserve(genome_id);
            }
            if (spawn_founder_creature(registry,
                                       world,
                                       storage,
                                       genome_id,
                                       *terrain,
                                       rng,
                                       plant_positions,
                                       scenario.mature_initial_founders,
                                       nearest_plant_dist_sum,
                                       nearest_plant_dist_max,
                                       nearest_plant_samples)) {
                ++spawned;
            }
        }
    } else {
        for (genetics::GenomeId genome_id : founder_genomes) {
            if (storage.get(genome_id)->affinity() == nullptr) {
                spdlog::warn("Skipping imported genome {} without an AffinityBrain", genome_id);
                continue;
            }
            if (spawn_founder_creature(registry,
                                       world,
                                       storage,
                                       genome_id,
                                       *terrain,
                                       rng,
                                       plant_positions,
                                       scenario.mature_initial_founders,
                                       nearest_plant_dist_sum,
                                       nearest_plant_dist_max,
                                       nearest_plant_samples)) {
                ++spawned;
            }
        }
    }

    if (nearest_plant_samples > 0) {
        spdlog::info("Initial population spawn diagnostics: avg_nearest_plant={:.3f}m max_nearest_plant={:.3f}m samples={}",
                     nearest_plant_dist_sum / static_cast<double>(nearest_plant_samples),
                     nearest_plant_dist_max,
                     nearest_plant_samples);
    }
    spdlog::info("Seeded {} initial genomes", spawned);
}

std::size_t export_alive_genome_cohort(const entt::registry& registry,
                                       const genetics::GenomeStorage& storage,
                                       const std::filesystem::path& path,
                                       std::size_t max_count) {
    struct Candidate {
        genetics::GenomeId genome_id{0};
        EntityStableId stable_id{0};
        double age{0.0};
        std::uint32_t generation{0};
        std::uint32_t successful_feeds{0};
        std::uint32_t brain_feeds{0};
        bool reproduction_allowed{true};
    };

    std::vector<Candidate> candidates;
    candidates.reserve(registry.view<GenomeHandleComponent, MetabolismComponent>().size_hint());
    auto view = registry.view<GenomeHandleComponent, MetabolismComponent>();
    for (auto entity : view) {
        const auto& handle = view.get<GenomeHandleComponent>(entity);
        if (handle.id == 0) {
            continue;
        }
        const auto& metabolism = view.get<MetabolismComponent>(entity);
        if (metabolism.energy <= 0.0) {
            continue;
        }
        if (const auto* health = registry.try_get<HealthComponent>(entity);
            health != nullptr && health->health <= 0.0) {
            continue;
        }
        const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
        if (stable == nullptr || stable->id == 0) {
            continue;
        }
        const auto* lineage = registry.try_get<LineageComponent>(entity);
        const auto* experience = registry.try_get<FeedingExperienceComponent>(entity);
        const auto* lifecycle = registry.try_get<LifecycleComponent>(entity);
        candidates.push_back(Candidate{
            .genome_id = handle.id,
            .stable_id = stable->id,
            .age = metabolism.age,
            .generation = lineage != nullptr ? lineage->generation : 0U,
            .successful_feeds = experience != nullptr ? experience->successful_feeds : 0U,
            .brain_feeds = experience != nullptr
                               ? experience->brain_attributed_successful_feeds
                               : 0U,
            .reproduction_allowed = lifecycle == nullptr || lifecycle->reproduction_allowed,
        });
    }

    std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        if (a.reproduction_allowed != b.reproduction_allowed) {
            return a.reproduction_allowed && !b.reproduction_allowed;
        }
        if (a.brain_feeds != b.brain_feeds) {
            return a.brain_feeds > b.brain_feeds;
        }
        if (a.successful_feeds != b.successful_feeds) {
            return a.successful_feeds > b.successful_feeds;
        }
        if (a.generation != b.generation) {
            return a.generation > b.generation;
        }
        if (std::abs(a.age - b.age) > 1e-9) {
            return a.age > b.age;
        }
        if (a.genome_id != b.genome_id) {
            return a.genome_id < b.genome_id;
        }
        return a.stable_id < b.stable_id;
    });

    std::vector<genetics::GenomeId> ids;
    ids.reserve(max_count > 0 ? std::min(max_count, candidates.size()) : candidates.size());
    std::unordered_set<genetics::GenomeId> exported;
    exported.reserve(candidates.size());
    for (const Candidate& candidate : candidates) {
        if (!exported.insert(candidate.genome_id).second) {
            continue;
        }
        ids.push_back(candidate.genome_id);
        if (max_count > 0 && ids.size() >= max_count) {
            break;
        }
    }
    return storage.export_genomes(path, std::span<const genetics::GenomeId>{ids.data(), ids.size()});
}

void setup_scenario(SimulationApp& app,
                    genetics::GenomeStorage& storage,
                    const SimulationScenario& scenario) {
    if (scenario.disease.enabled) {
        app.registry().ctx().emplace<DiseaseConfig>(scenario.disease);
        app.registry().ctx().emplace<DiseaseState>();
    }
    spdlog::info("Initializing environment");
    initialize_environment(app.registry(), app.world(), scenario.environment);
    app.world().ensure_lineage_registry();
    {
        EvolutionTuning tuning{};
        tuning.basal_rate_scale = scenario.basal_rate_scale;
        tuning.max_age_seconds = scenario.max_age_seconds;
        tuning.starting_energy_fraction = scenario.starting_energy_fraction;
        tuning.feeding_rate_scale = scenario.feeding_rate_scale;
        tuning.reproduction_energy_threshold_scale = scenario.reproduction_energy_threshold_scale;
        tuning.asexual_offspring_start_energy_fraction = scenario.asexual_offspring_start_energy_fraction;
        tuning.sexual_offspring_start_energy_fraction = scenario.sexual_offspring_start_energy_fraction;
        tuning.heritable_diet = scenario.heritable_diet;
        tuning.morphology_neutral = scenario.morphology_neutral;
        tuning.forage_radius = scenario.forage_radius;
        tuning.niche_competition_alpha = scenario.niche_competition_alpha;
        tuning.enable_personal_patch_memory = scenario.enable_personal_patch_memory;
        tuning.enable_patch_sensors = scenario.enable_patch_sensors;
        // The ray food sense removes the engine's biomass gradient from the brain inputs too.
        tuning.enable_patch_food_gradient_sensors =
            scenario.enable_patch_food_gradient_sensors && !scenario.ray_food_sense;
        tuning.enable_food_payoff_sensors = scenario.enable_food_payoff_sensors;
        tuning.enable_plant_defense_costs = scenario.enable_plant_defense_costs;
        tuning.plant_evolution = scenario.plant_evolution;
        tuning.carnivores_allowed = scenario.carnivores_allowed;
        tuning.ray_prey_sense = scenario.ray_prey_sense;
        tuning.canopy_stealth = scenario.canopy_stealth;
        tuning.juveniles_are_prey = scenario.juveniles_are_prey;
        tuning.ray_mate_cue = scenario.ray_mate_cue;
        tuning.repair_rate_per_min = scenario.repair_rate_per_min;
        tuning.brain_contract = scenario.brain_contract;
        tuning.ray_food_sense = scenario.ray_food_sense;
        tuning.scripted_drives = scenario.scripted_drives;
        tuning.biomechanics_v2_enabled = scenario.biomechanics_v2_enabled;
        tuning.paid_bodies = scenario.paid_bodies;
        // Exactly one flora system owns the terrain: V3 supersedes V2.
        tuning.flora_v2 = scenario.flora_v2_enabled && !scenario.flora_v3_enabled;
        tuning.flora_v3 = scenario.flora_v3_enabled;
        app.world().set_evolution_tuning(std::make_unique<EvolutionTuning>(tuning));
        spdlog::info("Evolution tuning: basal_scale={} plant_growth_scale={} max_age={}s start_energy_frac={} heritable_diet={}",
                     tuning.basal_rate_scale, scenario.plant_growth_scale,
                     tuning.max_age_seconds, tuning.starting_energy_fraction,
                     tuning.heritable_diet);
    }
    std::unique_ptr<FloraV3System> flora_v3{};
    if (scenario.flora_v3_enabled) {
        // Built before the founders so they are placed beside its land anchors.
        flora_v3 = std::make_unique<FloraV3System>(flora_v3::Config{}, app.world(),
                                                   scenario.environment.plants.seed ^ 0xF10AB10E5ULL,
                                                   scenario.primary_production.solar_day_length_s,
                                                   scenario.primary_production.minimum_light_fraction);
        flora_v3->publish(app.registry());
    } else {
        seed_initial_plants(app.registry(), app.world(), scenario.environment);
    }
    if (scenario.primary_production.plant_development_enabled) {
        for (auto entity : app.registry().view<PlantComponent>()) {
            auto& plant = app.registry().get<PlantComponent>(entity);
            if (auto* seeds = app.registry().try_get<PlantSeedParams>(entity)) {
                seeds->minimum_development = 0.65;
            }
            plant.development = std::clamp(
                (plant.energy + plant.resprout_reserve_energy) / plant.max_energy, 0.05, 1.0);
        }
    }
    seed_initial_population(app.registry(), app.world(), storage, scenario);
    if (scenario.paid_bodies && !scenario.biomechanics_v2_enabled) {
        // Founders' tissue is an endowment: it is in the opening stock, like their reserve.
        for (auto [entity, handle, lifecycle, metabolism] :
             app.registry().view<GenomeHandleComponent, LifecycleComponent, MetabolismComponent>().each()) {
            if (const auto* genome = storage.get(handle.id); genome != nullptr && lifecycle.base_max_energy > 0.0) {
                const double adult_kg = lifecycle.base_max_energy / kCapacityPerTissueKg;
                InitPaidBody(app.registry(), entity, *genome,
                             adult_kg * std::min(1.0, metabolism.max_energy / lifecycle.base_max_energy));
            }
        }
    }
    attach_water_ecology_components(app.registry(), scenario.water_ecology);

    const Terrain* terrain = app.world().terrain();
    if (terrain == nullptr) {
        throw std::runtime_error("Scenario setup requires initialized terrain");
    }
    if (scenario.ecological_memory.enabled) {
        EcologicalMemoryConfig memory_config = scenario.ecological_memory;
        if (memory_config.width_cells == 0) {
            memory_config.width_cells = static_cast<std::uint32_t>(
                std::ceil(static_cast<double>(terrain->width()) * terrain->cell_size() / memory_config.cell_size));
        }
        if (memory_config.height_cells == 0) {
            memory_config.height_cells = static_cast<std::uint32_t>(
                std::ceil(static_cast<double>(terrain->height_cells()) * terrain->cell_size() / memory_config.cell_size));
        }
        app.world().set_ecological_memory(std::make_unique<EcologicalMemoryField>(memory_config));
        spdlog::info("Ecological memory enabled: grid={}x{} cell_size={} interval_ticks={}",
                     memory_config.width_cells,
                     memory_config.height_cells,
                     memory_config.cell_size,
                     memory_config.telemetry_interval_ticks);
    }

    if (scenario.patch_ecology.enabled) {
        auto patch_config = scenario.patch_ecology;
        auto grid = std::make_unique<EcoPatchGrid>(patch_config);
        grid->resize_for_world(static_cast<double>(terrain->width()) * terrain->cell_size(),
                               static_cast<double>(terrain->height_cells()) * terrain->cell_size());
        grid->refresh_plant_aggregates(app.registry(), 128.0, app.world().plant_species_registry());
        app.world().set_eco_patch_grid(std::move(grid));
        for (auto entity : app.registry().view<PlantComponent, TransformComponent>()) {
            auto& plant = app.registry().get<PlantComponent>(entity);
            plant.patch_id = app.world().eco_patch_grid()->patch_at(
                app.registry().get<TransformComponent>(entity).position);
        }
        spdlog::info("Patch ecology enabled: cell_size={} interval_ticks={}",
                     patch_config.cell_size,
                     patch_config.telemetry_interval_ticks);
    }

    SimplePhysicsConfig physics_config{};
    physics_config.gravity = -9.81;
    physics_config.ground_height = terrain->min_y();
    physics_config.core.cell_size = 1.0;
    physics_config.core.solver_iterations = 4;
    physics_config.core.baumgarte = 0.25;
    physics_config.core.penetration_slop = 0.01;
    physics_config.enable_heightfield = true;

    auto backend = std::make_unique<SimplePhysicsBackend>(physics_config);

    app.scheduler().add_system(
        Scheduler::SystemStage::Bootstrap,
        std::make_unique<EnergyAccountingSystem>(EnergyAccountingSystem::Pass::BeginTick));

    auto soil_system = std::make_unique<SoilSystem>();
    soil_system->set_tick_interval(0.1);
    app.scheduler().add_system(Scheduler::SystemStage::WorldUpdate, std::move(soil_system));
    if (scenario.ecological_memory.enabled) {
        app.scheduler().add_system(Scheduler::SystemStage::WorldUpdate,
                                   std::make_unique<EcologicalMemorySystem>(scenario.ecological_memory));
    }
    if (scenario.water_ecology.enabled && scenario.water_ecology.plant_water.enabled) {
        app.scheduler().add_system(Scheduler::SystemStage::WorldUpdate,
                                   std::make_unique<SoilWaterSystem>(scenario.water_ecology.plant_water));
    }
    // FloraV3 replaces every legacy plant tick; SeedDispersalSystem stays for gut packets.
    const bool legacy_plants = !scenario.flora_v3_enabled;
    // Plant growth acts on minute timescales; 10 Hz with the accumulated dt keeps its budget
    // while costing a sixth of the per-tick work (4k+ plants).
    if (legacy_plants) {
        app.scheduler().add_system(Scheduler::SystemStage::WorldUpdate,
                                   std::make_unique<PlantGrowthSystem>(scenario.plant_growth_scale,
                                                                       scenario.water_ecology.plant_water,
                                                                       scenario.primary_production),
                                   SystemTimingPolicy{.mode = CadenceMode::FixedIntervalTicks,
                                                      .interval_ticks = std::max<std::uint32_t>(1, scenario.plant_growth_interval_ticks)});
    }
    if (legacy_plants && scenario.patch_ecology.enabled) {
        // Growth consumes the previous tick's derived light/space cache. The
        // refreshed cache then feeds this tick's brain inputs and telemetry.
        app.scheduler().add_system(Scheduler::SystemStage::WorldUpdate,
                                   std::make_unique<PatchResourceSystem>(scenario.patch_ecology));
    }
    PlantSeedingSystem::Tuning plant_seeding_tuning{};
    if (scenario.primary_production.plant_development_enabled) {
        plant_seeding_tuning.establishment_water = scenario.water_ecology.plant_water;
    }
    plant_seeding_tuning.seed = scenario.environment.plants.seed + 7;
    plant_seeding_tuning.update_interval_s = std::max(0.0, scenario.population.seeding_update_interval_s);
    if (legacy_plants) {
        app.scheduler().add_system(Scheduler::SystemStage::ResolveWorld,
                                   std::make_unique<PlantSeedingSystem>(plant_seeding_tuning));
    }
    app.scheduler().add_system(Scheduler::SystemStage::ResolveWorld,
                               std::make_unique<SeedDispersalSystem>(plant_seeding_tuning.establishment_water));
    if (legacy_plants) {
        app.scheduler().add_system(Scheduler::SystemStage::ResolveWorld, std::make_unique<PlantCleanupSystem>());
    }
    app.scheduler().add_system(Scheduler::SystemStage::RefreshDerivedState,
                               std::make_unique<DerivedStateRefreshSystem>(
                                   DerivedStateRefreshSystem::Mode::SpatialOnly,
                                   PopulationConfig{},
                                   std::max<std::uint32_t>(1, scenario.vision_interval_ticks),
                                   std::max<std::uint32_t>(1, scenario.brain_interval_ticks)));
    app.scheduler().add_system(
        Scheduler::SystemStage::RefreshDerivedState,
        std::make_unique<VisionSystem>(VisionSystem::Timing{
            .interval_ticks = std::max<std::uint32_t>(1, scenario.vision_interval_ticks),
            .bucket_salt = 0xA11CEU,
            .max_snapshot_age_s = scenario.max_perception_age_s,
        }));
    FeedingSystem::Tuning feeding_tuning{};
    feeding_tuning.enable_debug = scenario.enable_feeding_debug;
    feeding_tuning.debug_interval_s = scenario.feeding_debug_interval_s;
    feeding_tuning.predation_damage_scale = scenario.predation_damage_scale;
    feeding_tuning.predation_conversion_efficiency_scale = scenario.predation_conversion_efficiency_scale;
    feeding_tuning.pursuit_timeout_scale = scenario.pursuit_timeout_scale;
    feeding_tuning.engage_distance_scale = scenario.predation_engage_distance_scale;
    feeding_tuning.attack_cooldown_scale = scenario.attack_cooldown_scale;
    feeding_tuning.carnivores_are_prey = scenario.predation_carnivore_prey;
    feeding_tuning.ray_prey_sense = scenario.ray_prey_sense;
    feeding_tuning.juveniles_are_prey = scenario.juveniles_are_prey;
    app.scheduler().add_system(Scheduler::SystemStage::Decide,
                               std::make_unique<LifecycleUpdateSystem>(storage));
    app.scheduler().add_system(Scheduler::SystemStage::Decide,
                                std::make_unique<BrainInferenceSystem>(
                                    storage,
                                    BrainInferenceSystem::Timing{
                                        .interval_ticks = std::max<std::uint32_t>(1, scenario.brain_interval_ticks),
                                        .bucket_salt = 0xB0A17U,
                                        .max_perception_age_s = scenario.max_perception_age_s,
                                        .affinity_curl = scenario.reproduction.affinity_curl,
                                    }));
    app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology,
                               std::make_unique<MotorSystem>(90.0,
                                    scenario.brain_contract == BrainContractVersion::RawOpticsV1
                                        ? 0.0 : scenario.predation_locomotion_pursuit_blend));
    app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology,
                               std::make_unique<FeedingSystem>(feeding_tuning));
    if (scenario.carcasses.enabled || scenario.biomechanics_v2_enabled) {
        auto carcasses = std::make_unique<CarcassSystem>(scenario.carcasses);
        carcasses->publish(app.registry());
        if (scenario.biomechanics_v2_enabled) {
            app.registry().ctx().get<CarcassField*>()->initialize_v2(app.registry());
        }
        app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology, std::move(carcasses));
    }
    if (scenario.disease.enabled) {
        SystemTimingPolicy timing{};
        timing.mode = CadenceMode::FixedIntervalTicks;
        timing.interval_ticks = std::max<std::uint32_t>(1, scenario.disease.cadence_ticks);
        timing.max_effective_dt_s = 1.0e9; // Do not discard disease time at long cadences.
        app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology,
                                  std::make_unique<DiseaseSystem>(), timing);
    }
    app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology,
                               std::make_unique<DigestionSystem>());
    if (scenario.water_ecology.enabled && scenario.water_ecology.creature_hydration.enabled) {
        app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology,
                                   std::make_unique<HydrationSystem>(scenario.water_ecology.creature_hydration));
    }
    app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology, std::make_unique<MetabolismSystem>());
    auto reproduction_system =
        std::make_unique<ReproductionSystem>(storage, scenario.reproduction, scenario.reproduction_seed);
    reproduction_system->set_asexual_fallback(scenario.asexual_fallback);
    reproduction_system->set_cross_diet_mating(scenario.cross_diet_mating);
    reproduction_system->set_courtship_action(scenario.courtship_action);
    reproduction_system->set_freeze_evolution(scenario.freeze_evolution);
    reproduction_system->set_density_gate_enabled(scenario.enable_reproduction_density_gate);
    reproduction_system->set_state_log_interval(scenario.stats_interval_s);
    reproduction_system->set_min_successful_feeds(scenario.min_successful_feeds_for_reproduction);
    reproduction_system->set_recent_successful_feed_gate(
        scenario.min_recent_successful_feeds_for_reproduction,
        scenario.successful_feed_window_ticks);
    reproduction_system->set_require_brain_attributed_feeds(
        scenario.require_brain_attributed_feeds_for_reproduction);
    app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology, std::move(reproduction_system));
    if (scenario.patch_ecology.enabled) {
        app.scheduler().add_system(Scheduler::SystemStage::CommitEcology,
                                   std::make_unique<PatchImpactResolveSystem>());
    }
    if (scenario.enable_population_system) {
        app.scheduler().add_system(Scheduler::SystemStage::RefreshPopulationState,
                                   std::make_unique<PopulationSystem>(scenario.population));
    }
    SpeciesIndexSystem* species_index_ptr = nullptr;
    std::unique_ptr<SpeciesIndexSystem> species_index{};
    if (scenario.enable_species_index) {
        species_index = std::make_unique<SpeciesIndexSystem>(storage,
                                                             scenario.reproduction,
                                                             10,
                                                             3.0,
                                                             scenario.species_index_interval_s,
                                                             scenario.enable_species_info_logs,
                                                             scenario.species_index_max_genomes_per_tick);
        species_index_ptr = species_index.get();
    }
    app.scheduler().add_system(Scheduler::SystemStage::Physics, std::make_unique<PhysicsSystem>(std::move(backend)));
    if (scenario.scent.enabled) {
        const auto& terrain = scenario.environment.terrain;
        auto scent = std::make_unique<ScentSystem>(scenario.scent, terrain.width_cells * terrain.cell_size,
                                                   terrain.height_cells * terrain.cell_size, app.fixed_dt(),
                                                   scenario.genome_seed ^ 0x5745415448455231ULL);
        scent->publish(app.registry());
        app.scheduler().add_system(Scheduler::SystemStage::Physics, std::move(scent));
    }
    if (scenario.game_trails) {
        const auto& terrain = scenario.environment.terrain;
        auto trails = std::make_unique<GameTrailSystem>(CompactionConfig{}, terrain.width_cells * terrain.cell_size,
                                                        terrain.height_cells * terrain.cell_size, app.fixed_dt());
        trails->publish(app.registry());
        app.scheduler().add_system(Scheduler::SystemStage::Physics, std::move(trails));
    }
    if (flora_v3) {
        // Coarse physiology after physics, so the trail grid it samples is this tick's commit.
        const auto cadence = flora_v3->world().config.cadence_ticks;
        app.scheduler().add_system(Scheduler::SystemStage::Physics, std::move(flora_v3),
                                   SystemTimingPolicy{.mode = CadenceMode::FixedIntervalTicks, .interval_ticks = cadence});
    } else if (scenario.flora_v2_enabled) {
        // Coarse physiology after physics, so the trail grid it samples is this tick's commit.
        const flora_v2::Config flora_config{};
        auto flora = std::make_unique<FloraV2System>(flora_config, app.world(),
                                                     scenario.environment.plants.seed ^ 0xF10AB10E5ULL,
                                                     scenario.primary_production.solar_day_length_s,
                                                     scenario.primary_production.minimum_light_fraction);
        flora->publish(app.registry());
        app.scheduler().add_system(Scheduler::SystemStage::Physics, std::move(flora),
                                   SystemTimingPolicy{.mode = CadenceMode::FixedIntervalTicks,
                                                      .interval_ticks = flora_config.cadence_ticks});
    }
    app.scheduler().add_system(
        Scheduler::SystemStage::Accounting,
        std::make_unique<DerivedStateRefreshSystem>(DerivedStateRefreshSystem::Mode::SpatialAndPopulation,
                                                    scenario.population));
    if (species_index) {
        app.scheduler().add_system(Scheduler::SystemStage::Accounting, std::move(species_index));
    }
    app.scheduler().add_system(Scheduler::SystemStage::Accounting,
                               std::make_unique<MaturityTrackingSystem>());
    app.scheduler().add_system(Scheduler::SystemStage::Accounting,
                               std::make_unique<StatsSystem>(scenario.stats_interval_s));

    app.scheduler().add_system(
        Scheduler::SystemStage::Accounting,
        std::make_unique<EnergyAccountingSystem>(EnergyAccountingSystem::Pass::FinalizeTick));

    TelemetrySystem* telemetry_ptr = nullptr;
    if (scenario.telemetry.enabled || std::getenv("SIM_TELEMETRY_TIMING_ONLY") != nullptr) {
        auto telemetry_config = scenario.telemetry;
        if (!telemetry_config.enabled) telemetry_config.enabled = true;
        auto telemetry = std::make_unique<TelemetrySystem>(telemetry_config);
        telemetry_ptr = telemetry.get();
        app.scheduler().add_system(Scheduler::SystemStage::Accounting, std::move(telemetry));
    }

    app.world().ensure_population_state(scenario.population);
    app.world().set_telemetry_system(telemetry_ptr);
    app.world().set_species_index_system(species_index_ptr);
    app.world().set_forage_radius(scenario.forage_radius);

    spdlog::info("Scenario ready: initial population {}", scenario.initial_population);
}

SimulationScenario make_default_scenario() {
    SimulationScenario s{};
    s.environment.terrain.width_cells = 512;
    s.environment.terrain.height_cells = 512;
    s.environment.terrain.cell_size = 2.0;
    s.environment.terrain.elevation_scale = 18.0;
    s.environment.terrain.octaves = 5;
    s.environment.terrain.base_frequency = 0.004;
    s.environment.terrain.seed = 2025;

    s.environment.soil.width_cells = 256;
    s.environment.soil.height_cells = 256;
    s.environment.soil.cell_size = 4.0;
    s.environment.soil.max_nutrient = 12.0F;
    s.environment.soil.diffusion_rate = 0.45F;
    s.environment.soil.regeneration_rate = 0.08F;
    s.environment.soil.baseline_nutrient = 5.0F;

    s.environment.plants.initial_count = 1500;
    s.environment.plants.min_initial_energy = 6.0;
    s.environment.plants.max_initial_energy = 16.0;
    s.environment.plants.seed = 1337;
    s.environment.plants.patch_count = 32;
    s.environment.plants.patch_radius = 28.0;
    s.environment.plants.patch_margin_fraction = 0.08;
    s.environment.plant_spatial_cell_size = 4.0;

    s.population.plant_soft_capacity = 3500;
    s.population.plant_high_pressure_capacity = 6500;
    s.population.min_plant_seeding_multiplier = 0.02;
    s.population.max_plant_seeding_multiplier = 1.0;
    s.population.plant_pressure_gain = 1.0;
    s.population.density_feedback_gain = 1.2;
    s.population.herbivore_pressure_gain = 0.8;
    s.population.seeding_update_interval_s = 1.0;
    s.population.hard_cap = 2000;
    s.population.target_cap = 1500;
    s.population.max_carry_capacity = 1200;

    s.initial_population = 300;
    s.genome_seed = 0xDEADBEEF;
    s.reproduction_seed = 0xBADA55;
    s.species_index_interval_s = 5.0;
    s.stats_interval_s = 2.0;
    s.enable_feeding_debug = false;
    s.feeding_debug_interval_s = 5.0;
    s.enable_species_info_logs = false;
    s.telemetry.profile = TelemetryProfile::Lean;
    s.telemetry.flush_interval_ticks = 120;
    s.telemetry.entity_snapshot_interval_ticks = 100;

    s.basal_rate_scale = 0.75;
    s.plant_growth_scale = 0.18;
    s.max_age_seconds = 160.0;
    s.starting_energy_fraction = 0.70;
    s.asexual_offspring_start_energy_fraction = 0.35;
    s.sexual_offspring_start_energy_fraction = 0.40;
    s.asexual_fallback = false;
    s.enable_reproduction_density_gate = false;
    s.enable_food_payoff_sensors = true;
    s.water_ecology.enabled = true;
    s.water_ecology.plant_water.enabled = true;
    s.water_ecology.plant_water.rain_regen_rate = 0.25;
    s.water_ecology.plant_water.evaporation_rate = 0.02;
    s.min_successful_feeds_for_reproduction = 3;
    s.min_recent_successful_feeds_for_reproduction = 1;
    s.successful_feed_window_ticks = 1200;
    s.require_brain_attributed_feeds_for_reproduction = false;
    s.predation_locomotion_pursuit_blend = 0.0;
    s.vision_interval_ticks = 1;
    s.brain_interval_ticks = 1;
    s.max_perception_age_s = 0.25;
    s.patch_ecology.enabled = true;
    s.patch_ecology.cell_size = 8.0;
    s.patch_ecology.telemetry_interval_ticks = 300;
    s.patch_ecology.telemetry_top_patch_count = 24;
    s.patch_ecology.carrying_capacity_per_patch = 80.0;

    return s;
}

SimulationScenario make_benchmark_scenario() {
    // Built on the product rules (V2 energy economy, brain-driven locomotion,
    // patch and water ecology); only size, tuning and telemetry differ. It used
    // to start from bare struct defaults, which silently meant the legacy energy
    // model and scripted movement for the whole research family.
    SimulationScenario s = make_default_scenario();
    s.environment.terrain.width_cells = 144;
    s.environment.terrain.height_cells = 144;
    s.environment.terrain.cell_size = 1.5f;
    s.environment.terrain.elevation_scale = 24.0f;

    s.environment.plants.initial_count = 300;
    s.environment.soil.width_cells = 72;
    s.environment.soil.height_cells = 72;
    s.environment.soil.cell_size = 3.0;

    s.initial_population = 150;
    s.population.hard_cap = 800;
    s.population.target_cap = 500;

    s.telemetry.enabled = false;
    s.telemetry.profile = TelemetryProfile::Off;
    s.stats_interval_s = 99999.0;
    s.enable_species_info_logs = false;
    s.enable_population_system = true;
    s.enable_species_index = false;

    s.asexual_fallback = true;
    s.basal_rate_scale = 2.0;
    s.plant_growth_scale = 0.20;
    s.max_age_seconds = 200.0;
    s.starting_energy_fraction = 0.70;
    s.vision_interval_ticks = 1;
    s.brain_interval_ticks = 1;
    s.max_perception_age_s = 0.25;

    return s;
}

SimulationScenario make_profile_scenario() {
    SimulationScenario s = make_benchmark_scenario();
    s.environment.plants.initial_count = 250;
    s.initial_population = 120;
    s.basal_rate_scale = 2.0;
    s.plant_growth_scale = 0.12;
    s.max_age_seconds = 80.0;
    s.starting_energy_fraction = 0.70;
    s.vision_interval_ticks = 6;
    s.brain_interval_ticks = 6;
    return s;
}

SimulationScenario make_memory_microcosm_ablation_scenario() {
    SimulationScenario s = make_benchmark_scenario();
    s.telemetry.enabled = true;
    s.telemetry.profile = TelemetryProfile::Sampled;
    s.telemetry.run_id = "memory_microcosm_ablation";
    s.telemetry.flush_interval_ticks = 30;
    s.telemetry.entity_snapshot_interval_ticks = 50;
    s.telemetry.feeding_event_sample_rate = 0.35;
    s.telemetry.debug_event_sample_rate = 0.10;
    s.telemetry.movement_trace_sample_rate = 0.10;
    s.telemetry.brain_trace_sample_rate = 0.10;

    s.environment.terrain.width_cells = 96;
    s.environment.terrain.height_cells = 96;
    s.environment.terrain.cell_size = 1.25;
    s.environment.terrain.elevation_scale = 8.0;
    s.environment.terrain.octaves = 3;
    s.environment.terrain.base_frequency = 0.010;
    s.environment.soil.width_cells = 48;
    s.environment.soil.height_cells = 48;
    s.environment.soil.cell_size = 2.5;
    s.environment.soil.baseline_nutrient = 7.0F;
    s.environment.soil.regeneration_rate = 0.10F;
    s.environment.plants.initial_count = 260;
    s.environment.plants.min_initial_energy = 10.0;
    s.environment.plants.max_initial_energy = 22.0;
    s.environment.plant_spatial_cell_size = 3.0;

    s.initial_population = 80;
    s.population.hard_cap = 500;
    s.population.target_cap = 260;
    s.population.max_carry_capacity = 360;
    s.population.plant_soft_capacity = 800;
    s.population.plant_high_pressure_capacity = 1200;

    s.stats_interval_s = 2.5;
    s.enable_species_index = true;
    s.species_index_interval_s = 2.5;
    s.heritable_diet = false;
    s.basal_rate_scale = 2.25;
    s.plant_growth_scale = 0.22;
    s.max_age_seconds = 180.0;
    s.starting_energy_fraction = 0.68;
    s.forage_radius = 72.0;
    s.niche_competition_alpha = 0.12;
    s.asexual_fallback = true;
    s.predation_damage_scale = 0.85;
    s.predation_conversion_efficiency_scale = 1.0;
    s.pursuit_timeout_scale = 1.25;
    s.attack_cooldown_scale = 1.0;
    s.vision_interval_ticks = 1;
    s.brain_interval_ticks = 1;
    s.max_perception_age_s = 0.20;
    s.ecological_memory.enabled = false;
    return s;
}

SimulationScenario make_memory_microcosm_showcase_scenario() {
    SimulationScenario s = make_memory_microcosm_ablation_scenario();
    s.telemetry.run_id = "memory_microcosm_showcase";
    s.ecological_memory.enabled = true;
    s.ecological_memory.width_cells = 0;
    s.ecological_memory.height_cells = 0;
    s.ecological_memory.cell_size = 2.5;
    s.ecological_memory.telemetry_interval_ticks = 150;
    s.ecological_memory.half_life_s = {35.0, 70.0, 45.0, 90.0};
    s.ecological_memory.diffusion = {0.010, 0.008, 0.006, 0.012};
    s.ecological_memory.max_value = {8.0, 10.0, 8.0, 14.0};
    s.ecological_memory.perception_influence = 0.9;
    s.ecological_memory.plant_growth_influence = 0.132;
    s.ecological_memory.behavior_influence = 0.21;
    return s;
}

SimulationScenario make_memory_patch_ablation_scenario() {
    SimulationScenario s = make_memory_microcosm_ablation_scenario();
    s.telemetry.run_id = "memory_patch_ablation";
    s.environment.terrain.width_cells = 144;
    s.environment.terrain.height_cells = 144;
    s.environment.soil.width_cells = 72;
    s.environment.soil.height_cells = 72;
    s.environment.plants.initial_count = 585;
    s.environment.plants.patch_count = 5;
    s.environment.plants.patch_radius = 14.0;
    s.environment.plants.patch_margin_fraction = 0.18;
    s.environment.plants.patch_species_ids = {0, 6, 7, 3, 5};
    s.initial_population = 180;
    s.population.hard_cap = 900;
    s.population.target_cap = 520;
    s.population.max_carry_capacity = 680;
    s.population.plant_soft_capacity = 1200;
    s.population.plant_high_pressure_capacity = 1800;
    s.forage_radius = 86.0;
    s.ecological_memory.enabled = false;
    return s;
}

SimulationScenario make_memory_patch_showcase_scenario() {
    SimulationScenario s = make_memory_patch_ablation_scenario();
    s.telemetry.run_id = "memory_patch_showcase";
    s.ecological_memory.enabled = true;
    s.ecological_memory.width_cells = 0;
    s.ecological_memory.height_cells = 0;
    s.ecological_memory.cell_size = 2.5;
    s.ecological_memory.telemetry_interval_ticks = 120;
    s.ecological_memory.half_life_s = {30.0, 65.0, 40.0, 90.0};
    s.ecological_memory.diffusion = {0.006, 0.004, 0.004, 0.006};
    s.ecological_memory.max_value = {8.0, 10.0, 8.0, 14.0};
    s.ecological_memory.perception_influence = 0.9;
    s.ecological_memory.plant_growth_influence = 0.132;
    s.ecological_memory.behavior_influence = 0.21;
    return s;
}

SimulationScenario make_memory_patch_inputs_only_scenario() {
    SimulationScenario s = make_memory_patch_showcase_scenario();
    s.telemetry.run_id = "memory_patch_inputs_only";
    s.ecological_memory.behavior_influence = 0.0;
    s.ecological_memory.plant_growth_influence = 0.0;
    return s;
}

SimulationScenario make_memory_patch_heritable_scenario() {
    SimulationScenario s = make_memory_patch_showcase_scenario();
    s.telemetry.run_id = "memory_patch_heritable";
    s.ecological_memory.heritable_behavior_influence = true;
    return s;
}

SimulationScenario make_water_ecology_scenario() {
    SimulationScenario s = make_memory_patch_inputs_only_scenario();
    s.telemetry.run_id = "water_ecology";
    s.telemetry.profile = TelemetryProfile::Standard;
    s.telemetry.entity_snapshot_interval_ticks = 80;
    s.telemetry.feeding_event_sample_rate = 0.10;
    s.telemetry.debug_event_sample_rate = 0.04;
    s.environment.water.water_level_percentile = 0.34;
    s.environment.water.river_depth_scale = 1.10;
    s.environment.water.river_width_sigma = 2.0;
    s.environment.water.shore_band_max = 3.0;
    s.environment.plants.patch_species_ids = {0, 1, 2, 6, 7};
    s.environment.plants.patch_count = 5;
    s.environment.plants.initial_count = 650;
    s.initial_population = 170;
    s.population.target_cap = 520;
    s.population.hard_cap = 900;
    s.population.plant_soft_capacity = 1300;
    s.population.plant_high_pressure_capacity = 1900;
    s.plant_growth_scale = 0.20;
    s.forage_radius = 86.0;
    s.water_ecology.enabled = true;
    s.water_ecology.creature_hydration.enabled = true;
    s.water_ecology.creature_hydration.max_water = 100.0;
    s.water_ecology.creature_hydration.basal_thirst_rate = 0.08;
    s.water_ecology.creature_hydration.movement_thirst_scale = 0.04;
    s.water_ecology.creature_hydration.drink_reach = 2.2;
    s.water_ecology.creature_hydration.drink_rate = 18.0;
    s.water_ecology.creature_hydration.lethal_dry_time_s = 55.0;
    s.water_ecology.plant_water.enabled = true;
    s.water_ecology.plant_water.soil_water_max = 10.0;
    s.water_ecology.plant_water.shore_recharge_radius = 18.0;
    s.water_ecology.plant_water.rain_regen_rate = 0.035;
    s.water_ecology.plant_water.evaporation_rate = 0.006;
    s.water_ecology.plant_water.soil_update_interval_ticks = 2;
    s.water_ecology.plant_water.plant_uptake_per_growth = 0.035;
    s.water_ecology.plant_water.min_growth_multiplier = 0.35;
    s.water_ecology.plant_water.max_growth_multiplier = 1.18;
    return s;
}

SimulationScenario make_water_food_tradeoff_scenario() {
    SimulationScenario s = make_water_ecology_scenario();
    s.telemetry.run_id = "water_food_tradeoff";
    s.telemetry.profile = TelemetryProfile::Sampled;
    s.telemetry.flush_interval_ticks = 30;
    s.telemetry.entity_snapshot_interval_ticks = 80;
    s.telemetry.brain_trace_sample_rate = 0.12;
    s.telemetry.movement_trace_sample_rate = 0.25;
    s.telemetry.feeding_event_sample_rate = 0.08;
    s.telemetry.debug_event_sample_rate = 0.05;

    s.environment.terrain.width_cells = 128;
    s.environment.terrain.height_cells = 128;
    s.environment.terrain.cell_size = 1.5;
    s.environment.terrain.elevation_scale = 10.0;
    s.environment.terrain.octaves = 3;
    s.environment.terrain.base_frequency = 0.012;
    s.environment.soil.width_cells = 64;
    s.environment.soil.height_cells = 64;
    s.environment.soil.cell_size = 3.0;
    s.environment.soil.baseline_nutrient = 6.0F;
    s.environment.soil.regeneration_rate = 0.08F;
    s.environment.water.water_level_percentile = 0.28;
    s.environment.water.river_depth_scale = 1.05;
    s.environment.water.river_width_sigma = 1.8;
    s.environment.water.shore_band_max = 2.6;
    s.environment.plants.initial_count = 220;
    s.environment.plants.patch_count = 4;
    s.environment.plants.patch_radius = 10.0;
    s.environment.plants.patch_margin_fraction = 0.20;
    s.environment.plants.patch_species_ids = {0, 3, 6, 7};
    s.environment.plant_spatial_cell_size = 3.0;

    s.initial_population = 64;
    s.population.hard_cap = 420;
    s.population.target_cap = 220;
    s.population.max_carry_capacity = 300;
    s.population.plant_soft_capacity = 480;
    s.population.plant_high_pressure_capacity = 760;
    s.population.min_plant_seeding_multiplier = 0.04;
    s.population.max_plant_seeding_multiplier = 0.65;
    s.population.seeding_update_interval_s = 1.0;

    s.basal_rate_scale = 1.55;
    s.plant_growth_scale = 0.18;
    s.starting_energy_fraction = 0.72;
    s.max_age_seconds = 180.0;
    s.forage_radius = 72.0;
    s.niche_competition_alpha = 0.10;
    s.asexual_fallback = true;
    s.vision_interval_ticks = 6;
    s.brain_interval_ticks = 3;
    s.max_perception_age_s = 0.30;
    s.enable_species_index = true;
    s.species_index_interval_s = 3.0;

    s.water_ecology.enabled = true;
    s.water_ecology.telemetry_interval_ticks = 80;
    s.water_ecology.creature_hydration.enabled = true;
    s.water_ecology.creature_hydration.max_water = 36.0;
    s.water_ecology.creature_hydration.basal_thirst_rate = 1.15;
    s.water_ecology.creature_hydration.movement_thirst_scale = 0.45;
    s.water_ecology.creature_hydration.drink_reach = 2.0;
    s.water_ecology.creature_hydration.drink_rate = 10.0;
    s.water_ecology.creature_hydration.drink_threshold = 0.82;
    s.water_ecology.creature_hydration.critical_threshold = 0.42;
    s.water_ecology.creature_hydration.dehydration_energy_drain = 0.75;
    s.water_ecology.creature_hydration.dehydration_damage_rate = 1.25;
    s.water_ecology.creature_hydration.lethal_dry_time_s = 18.0;
    s.water_ecology.plant_water.enabled = true;
    s.water_ecology.plant_water.soil_water_max = 8.0;
    s.water_ecology.plant_water.shore_recharge_radius = 12.0;
    s.water_ecology.plant_water.rain_regen_rate = 0.012;
    s.water_ecology.plant_water.evaporation_rate = 0.018;
    s.water_ecology.plant_water.soil_update_interval_ticks = 3;
    s.water_ecology.plant_water.plant_uptake_per_growth = 0.045;
    s.water_ecology.plant_water.min_growth_multiplier = 0.22;
    s.water_ecology.plant_water.max_growth_multiplier = 1.08;
    s.water_ecology.plant_water.drought_stress_threshold = 0.62;
    return s;
}

namespace {

void configure_patch_validation_base(SimulationScenario& s, std::string run_id) {
    s.telemetry.enabled = true;
    s.telemetry.profile = TelemetryProfile::Sampled;
    s.telemetry.run_id = std::move(run_id);
    s.telemetry.flush_interval_ticks = 30;
    s.telemetry.entity_snapshot_interval_ticks = 60;
    s.telemetry.feeding_event_sample_rate = 0.35;
    s.telemetry.debug_event_sample_rate = 0.10;
    s.telemetry.movement_trace_sample_rate = 0.08;
    s.telemetry.brain_trace_sample_rate = 0.04;

    s.patch_ecology.enabled = true;
    s.patch_ecology.affect_plant_growth = true;
    s.patch_ecology.affect_plant_seeding = true;
    s.patch_ecology.cell_size = 6.0;
    s.patch_ecology.carrying_capacity_per_patch = 52.0;
    s.patch_ecology.grazing_short_half_life_s = 24.0;
    s.patch_ecology.grazing_long_half_life_s = 180.0;
    s.patch_ecology.corpse_half_life_s = 160.0;
    s.patch_ecology.danger_half_life_s = 90.0;
    s.patch_ecology.telemetry_interval_ticks = 120;
    s.patch_ecology.telemetry_top_patch_count = 40;

    s.environment.terrain.width_cells = 120;
    s.environment.terrain.height_cells = 120;
    s.environment.terrain.cell_size = 1.5;
    s.environment.terrain.elevation_scale = 7.0;
    s.environment.terrain.octaves = 3;
    s.environment.terrain.base_frequency = 0.012;
    s.environment.soil.width_cells = 60;
    s.environment.soil.height_cells = 60;
    s.environment.soil.cell_size = 3.0;
    s.environment.soil.baseline_nutrient = 7.5F;
    s.environment.soil.regeneration_rate = 0.12F;
    s.environment.plant_spatial_cell_size = 3.0;
    s.environment.plants.initial_count = 360;
    s.environment.plants.min_initial_energy = 9.0;
    s.environment.plants.max_initial_energy = 22.0;
    s.environment.plants.patch_count = 4;
    s.environment.plants.patch_radius = 15.0;
    s.environment.plants.patch_margin_fraction = 0.18;
    s.environment.plants.patch_species_ids = {0, 3, 6, 7};

    s.initial_population = 96;
    s.population.hard_cap = 650;
    s.population.target_cap = 360;
    s.population.max_carry_capacity = 420;
    s.population.plant_soft_capacity = 900;
    s.population.plant_high_pressure_capacity = 1400;
    s.enable_population_system = true;
    s.enable_species_index = true;
    s.species_index_interval_s = 3.0;
    s.stats_interval_s = 3.0;
    s.heritable_diet = false;
    s.basal_rate_scale = 2.10;
    s.plant_growth_scale = 0.20;
    s.max_age_seconds = 190.0;
    s.starting_energy_fraction = 0.70;
    s.forage_radius = 76.0;
    s.niche_competition_alpha = 0.12;
    s.predation_damage_scale = 0.95;
    s.predation_conversion_efficiency_scale = 1.0;
    s.pursuit_timeout_scale = 1.15;
    s.attack_cooldown_scale = 1.0;
    s.predation_locomotion_pursuit_blend = 0.65;
    s.asexual_fallback = true;
    s.vision_interval_ticks = 1;
    s.brain_interval_ticks = 1;
    s.max_perception_age_s = 0.20;
    s.ecological_memory.enabled = true;
    s.ecological_memory.width_cells = 0;
    s.ecological_memory.height_cells = 0;
    s.ecological_memory.cell_size = 3.0;
    s.ecological_memory.telemetry_interval_ticks = 180;
    s.ecological_memory.perception_influence = 0.75;
    s.ecological_memory.plant_growth_influence = 0.05;
    s.ecological_memory.behavior_influence = 0.08;
}

}  // namespace

SimulationScenario make_patch_succession_microcosm_scenario() {
    SimulationScenario s = make_default_scenario();
    configure_patch_validation_base(s, "patch_succession_microcosm");
    return s;
}

SimulationScenario make_patch_overgraze_recovery_scenario() {
    SimulationScenario s = make_patch_succession_microcosm_scenario();
    s.telemetry.run_id = "patch_overgraze_recovery";
    s.initial_population = 140;
    s.environment.plants.initial_count = 320;
    s.population.target_cap = 430;
    s.patch_ecology.carrying_capacity_per_patch = 42.0;
    s.patch_ecology.grazing_short_half_life_s = 18.0;
    s.patch_ecology.grazing_long_half_life_s = 260.0;
    s.plant_growth_scale = 0.17;
    s.basal_rate_scale = 2.25;
    return s;
}

SimulationScenario make_patch_mosaic_validation_scenario() {
    SimulationScenario s = make_patch_succession_microcosm_scenario();
    s.telemetry.run_id = "patch_mosaic_validation";
    s.environment.terrain.width_cells = 144;
    s.environment.terrain.height_cells = 144;
    s.environment.soil.width_cells = 72;
    s.environment.soil.height_cells = 72;
    s.environment.plants.initial_count = 560;
    s.environment.plants.patch_count = 6;
    s.environment.plants.patch_radius = 13.0;
    s.environment.plants.patch_species_ids = {0, 1, 3, 5, 6, 7};
    s.initial_population = 160;
    s.population.hard_cap = 900;
    s.population.target_cap = 520;
    s.population.max_carry_capacity = 680;
    s.population.plant_soft_capacity = 1300;
    s.population.plant_high_pressure_capacity = 2000;
    s.patch_ecology.cell_size = 6.5;
    s.patch_ecology.telemetry_top_patch_count = 56;
    s.forage_radius = 92.0;
    return s;
}

SimulationScenario make_patch_autonomous_strategy_validation_scenario() {
    SimulationScenario s = make_patch_mosaic_validation_scenario();
    s.telemetry.run_id = "patch_autonomous_strategy_validation";
    s.initial_population = 64;
    s.environment.plants.initial_count = 900;
    s.enable_patch_sensors = true;
    s.enable_food_payoff_sensors = true;
    s.enable_personal_patch_memory = true;
    s.basal_rate_scale = 1.6;
    s.feeding_rate_scale = 2.0;
    s.reproduction_energy_threshold_scale = 0.65;
    s.max_age_seconds = 260.0;
    s.min_successful_feeds_for_reproduction = 3;
    s.min_recent_successful_feeds_for_reproduction = 1;
    s.successful_feed_window_ticks = 1200;
    s.require_brain_attributed_feeds_for_reproduction = true;
    s.reproduction.mutation_rate_scale = 0.45;
    s.reproduction.mutation_sigma_scale = 0.35;
    s.forage_radius = 96.0;
    s.predation_damage_scale = 1.20;
    s.attack_cooldown_scale = 0.90;
    s.predation_locomotion_pursuit_blend = 0.70;
    s.telemetry.feeding_event_sample_rate = 0.40;
    s.telemetry.movement_trace_sample_rate = 0.12;
    s.telemetry.brain_trace_sample_rate = 0.06;
    return s;
}

SimulationScenario make_patch_autonomous_strategy_no_scaffold_scenario() {
    SimulationScenario s = make_patch_autonomous_strategy_validation_scenario();
    s.telemetry.run_id = "patch_autonomous_strategy_no_scaffold";
    return s;
}

SimulationScenario make_uniform_resource_negative_control_scenario() {
    SimulationScenario s = make_patch_succession_microcosm_scenario();
    s.telemetry.run_id = "uniform_resource_negative_control";
    s.environment.plants.patch_count = 0;
    s.environment.plants.patch_species_ids.clear();
    s.environment.plants.initial_count = 420;
    s.niche_competition_alpha = 0.02;
    s.ecological_memory.enabled = false;
    s.patch_ecology.enabled = false;
    return s;
}

SimulationScenario make_patch_no_depletion_scenario() {
    SimulationScenario s = make_patch_mosaic_validation_scenario();
    s.telemetry.run_id = "patch_no_depletion";
    s.patch_ecology.enable_depletion = false;
    return s;
}

SimulationScenario make_patch_no_recovery_lag_scenario() {
    SimulationScenario s = make_patch_mosaic_validation_scenario();
    s.telemetry.run_id = "patch_no_recovery_lag";
    s.patch_ecology.enable_recovery_lag = false;
    return s;
}

SimulationScenario make_patch_no_succession_stage_scenario() {
    SimulationScenario s = make_patch_mosaic_validation_scenario();
    s.telemetry.run_id = "patch_no_succession_stage";
    s.patch_ecology.enable_succession_stage = false;
    return s;
}

SimulationScenario make_patch_no_corpse_nutrients_scenario() {
    SimulationScenario s = make_patch_mosaic_validation_scenario();
    s.telemetry.run_id = "patch_no_corpse_nutrients";
    s.patch_ecology.enable_corpse_nutrients = false;
    return s;
}

SimulationScenario make_patch_no_patch_sensors_scenario() {
    SimulationScenario s = make_patch_mosaic_validation_scenario();
    s.telemetry.run_id = "patch_no_patch_sensors";
    s.enable_patch_sensors = false;
    return s;
}

SimulationScenario make_patch_no_personal_patch_memory_scenario() {
    SimulationScenario s = make_patch_mosaic_validation_scenario();
    s.telemetry.run_id = "patch_no_personal_patch_memory";
    s.enable_personal_patch_memory = false;
    return s;
}

SimulationScenario make_patch_no_plant_defense_costs_scenario() {
    SimulationScenario s = make_patch_mosaic_validation_scenario();
    s.telemetry.run_id = "patch_no_plant_defense_costs";
    s.enable_plant_defense_costs = false;
    return s;
}

SimulationScenario make_patch_no_reproduction_density_gate_scenario() {
    SimulationScenario s = make_patch_mosaic_validation_scenario();
    s.telemetry.run_id = "patch_no_reproduction_density_gate";
    s.enable_reproduction_density_gate = false;
    return s;
}

namespace {

[[nodiscard]] SimulationScenario make_brain_microcosm_base(const std::string& run_id) {
    SimulationScenario s = make_memory_patch_inputs_only_scenario();
    s.telemetry.run_id = run_id;
    s.telemetry.profile = TelemetryProfile::Standard;
    s.telemetry.flush_interval_ticks = 120;
    s.telemetry.entity_snapshot_interval_ticks = 80;
    s.telemetry.brain_trace_sample_rate = 0.04;
    s.telemetry.debug_event_sample_rate = 0.0;
    s.telemetry.feeding_event_sample_rate = 0.0;
    s.telemetry.movement_trace_sample_rate = 0.0;
    s.initial_population = 150;
    s.population.hard_cap = 850;
    s.population.target_cap = 520;
    s.population.max_carry_capacity = 680;
    s.environment.plants.initial_count = 520;
    s.environment.plants.patch_count = 4;
    s.environment.plants.patch_radius = 12.0;
    s.environment.plants.patch_margin_fraction = 0.20;
    s.environment.plants.patch_species_ids = {3, 0, 6, 7};
    s.environment.soil.baseline_nutrient = 7.0F;
    s.environment.soil.regeneration_rate = 0.08F;
    s.environment.soil.max_nutrient = 11.0F;
    s.plant_growth_scale = 0.18;
    s.basal_rate_scale = 2.15;
    s.max_age_seconds = 210.0;
    s.starting_energy_fraction = 0.68;
    s.niche_competition_alpha = 0.12;
    s.ecological_memory.enabled = true;
    s.ecological_memory.width_cells = 0;
    s.ecological_memory.height_cells = 0;
    s.ecological_memory.cell_size = 2.5;
    s.ecological_memory.telemetry_interval_ticks = 120;
    s.ecological_memory.half_life_s = {30.0, 75.0, 55.0, 120.0};
    s.ecological_memory.diffusion = {0.006, 0.004, 0.004, 0.006};
    s.ecological_memory.max_value = {8.0, 12.0, 10.0, 16.0};
    s.ecological_memory.perception_influence = 0.9;
    s.ecological_memory.plant_growth_influence = 0.10;
    s.ecological_memory.behavior_influence = 0.0;
    return s;
}

}  // namespace

SimulationScenario make_brain_delayed_regrowth_scenario() {
    SimulationScenario s = make_brain_microcosm_base("brain_delayed_regrowth");
    s.environment.plants.patch_count = 2;
    s.environment.plants.patch_radius = 13.0;
    s.environment.plants.patch_species_ids = {3, 0};
    s.environment.plants.initial_count = 420;
    s.environment.soil.regeneration_rate = 0.065F;
    s.plant_growth_scale = 0.16;
    s.niche_competition_alpha = 0.16;
    return s;
}

SimulationScenario make_brain_risky_feast_scenario() {
    SimulationScenario s = make_brain_microcosm_base("brain_risky_feast");
    s.environment.plants.patch_count = 2;
    s.environment.plants.patch_radius = 13.0;
    s.environment.plants.patch_species_ids = {0, 6};
    s.environment.plants.initial_count = 430;
    s.predation_damage_scale = 0.95;
    s.ecological_memory.half_life_s = {25.0, 70.0, 90.0, 100.0};
    s.ecological_memory.max_value = {8.0, 12.0, 14.0, 16.0};
    return s;
}

SimulationScenario make_brain_corpse_bloom_scenario() {
    SimulationScenario s = make_brain_microcosm_base("brain_corpse_bloom");
    s.environment.plants.patch_count = 4;
    s.environment.plants.patch_radius = 11.0;
    s.environment.plants.patch_species_ids = {0, 3, 5, 6};
    s.environment.plants.initial_count = 500;
    s.ecological_memory.plant_growth_influence = 0.18;
    s.ecological_memory.half_life_s = {25.0, 60.0, 65.0, 180.0};
    s.ecological_memory.diffusion = {0.006, 0.004, 0.005, 0.014};
    s.ecological_memory.max_value = {8.0, 10.0, 10.0, 22.0};
    s.max_age_seconds = 170.0;
    return s;
}

SimulationScenario make_brain_invisible_depletion_scenario() {
    SimulationScenario s = make_brain_microcosm_base("brain_invisible_depletion");
    s.environment.plants.patch_count = 2;
    s.environment.plants.patch_radius = 13.0;
    s.environment.plants.patch_species_ids = {0, 0};
    s.environment.plants.initial_count = 430;
    s.environment.soil.regeneration_rate = 0.045F;
    s.plant_growth_scale = 0.13;
    s.niche_competition_alpha = 0.18;
    s.ecological_memory.half_life_s = {25.0, 110.0, 40.0, 90.0};
    s.ecological_memory.max_value = {8.0, 14.0, 8.0, 14.0};
    return s;
}

SimulationScenario make_brain_sparse_uniform_scenario() {
    SimulationScenario s = make_brain_microcosm_base("brain_sparse_uniform");
    s.environment.plants.patch_count = 0;
    s.environment.plants.patch_species_ids.clear();
    s.environment.plants.initial_count = 190;
    s.initial_population = 95;
    s.forage_radius = 72.0;
    s.niche_competition_alpha = 0.06;
    return s;
}

SimulationScenario make_brain_over_dense_scenario() {
    SimulationScenario s = make_brain_microcosm_base("brain_over_dense");
    s.environment.plants.patch_count = 0;
    s.environment.plants.patch_species_ids.clear();
    s.environment.plants.initial_count = 1200;
    s.population.plant_soft_capacity = 2200;
    s.population.plant_high_pressure_capacity = 3000;
    s.initial_population = 190;
    s.niche_competition_alpha = 0.04;
    s.plant_growth_scale = 0.24;
    return s;
}

SimulationScenario make_brain_random_memory_field_scenario() {
    SimulationScenario s = make_brain_microcosm_base("brain_random_memory_field");
    s.environment.plants.patch_count = 4;
    s.environment.plants.patch_radius = 12.0;
    s.environment.plants.patch_species_ids = {3, 0, 6, 7};
    s.ecological_memory.randomize_perception_samples = true;
    s.ecological_memory.random_field_seed = 0xBAD5EEDu;
    s.ecological_memory.plant_growth_influence = 0.0;
    s.ecological_memory.behavior_influence = 0.0;
    return s;
}

SimulationScenario make_brain_no_depletion_scenario() {
    SimulationScenario s = make_brain_microcosm_base("brain_no_depletion");
    s.environment.plants.patch_count = 4;
    s.environment.plants.patch_radius = 14.0;
    s.environment.plants.patch_species_ids = {0, 0, 0, 0};
    s.environment.plants.initial_count = 760;
    s.environment.soil.baseline_nutrient = 10.0F;
    s.environment.soil.regeneration_rate = 0.18F;
    s.plant_growth_scale = 0.32;
    s.niche_competition_alpha = 0.0;
    return s;
}

}  // namespace evolution::sim
