#include "evolution/sim/scenario.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include <spdlog/spdlog.h>

#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/adaptive_control_system.h"
#include "evolution/sim/components.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/soil_system.h"
#include "evolution/sim/fitness_update_system.h"
#include "evolution/sim/lifecycle_update_system.h"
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
    {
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

    for (std::size_t i = 0; i < scenario.initial_population; ++i) {
        const genetics::GenomeId genome_id = storage.create_random(rng());
        const entt::entity entity = registry.create();
        const auto build_result =
            genetics::PhenotypeBuilder::build(genome_id, registry, entity, storage, &world);
        if (!build_result.ok) {
            spdlog::warn("Failed to build phenotype: {}", build_result.msg);
            registry.destroy(entity);
            continue;
        }

        auto& transform = registry.get<TransformComponent>(entity);
        transform.position = random_position_near_plants(registry, *terrain, rng, plant_positions);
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
    }

    if (nearest_plant_samples > 0) {
        spdlog::info("Initial population spawn diagnostics: avg_nearest_plant={:.3f}m max_nearest_plant={:.3f}m samples={}",
                     nearest_plant_dist_sum / static_cast<double>(nearest_plant_samples),
                     nearest_plant_dist_max,
                     nearest_plant_samples);
    }
    spdlog::info("Seeded {} initial genomes", scenario.initial_population);
}

void setup_scenario(SimulationApp& app,
                    genetics::GenomeStorage& storage,
                    const SimulationScenario& scenario) {
    spdlog::info("Initializing environment");
    initialize_environment(app.registry(), app.world(), scenario.environment);
    {
        EvolutionTuning tuning{};
        tuning.basal_rate_scale = scenario.basal_rate_scale;
        tuning.max_age_seconds = scenario.max_age_seconds;
        tuning.starting_energy_fraction = scenario.starting_energy_fraction;
        tuning.heritable_diet = scenario.heritable_diet;
        tuning.forage_radius = scenario.forage_radius;
        app.world().set_evolution_tuning(std::make_unique<EvolutionTuning>(tuning));
        spdlog::info("Evolution tuning: basal_scale={} plant_growth_scale={} max_age={}s start_energy_frac={} heritable_diet={}",
                     tuning.basal_rate_scale, scenario.plant_growth_scale,
                     tuning.max_age_seconds, tuning.starting_energy_fraction,
                     tuning.heritable_diet);
    }
    seed_initial_plants(app.registry(), app.world(), scenario.environment);
    seed_initial_population(app.registry(), app.world(), storage, scenario);

    const Terrain* terrain = app.world().terrain();
    if (terrain == nullptr) {
        throw std::runtime_error("Scenario setup requires initialized terrain");
    }

    SimplePhysicsConfig physics_config{};
    physics_config.gravity = -9.81;
    physics_config.ground_height = terrain->min_y();
    physics_config.core.cell_size = 1.0;
    physics_config.core.solver_iterations = 8;
    physics_config.core.baumgarte = 0.25;
    physics_config.core.penetration_slop = 0.01;
    physics_config.enable_heightfield = true;

    auto backend = std::make_unique<SimplePhysicsBackend>(physics_config);

    auto soil_system = std::make_unique<SoilSystem>();
    soil_system->set_tick_interval(0.1);
    app.scheduler().add_system(Scheduler::SystemStage::WorldUpdate, std::move(soil_system));
    app.scheduler().add_system(Scheduler::SystemStage::WorldUpdate,
                                std::make_unique<PlantGrowthSystem>(scenario.plant_growth_scale));
    PlantSeedingSystem::Tuning plant_seeding_tuning{};
    plant_seeding_tuning.seed = scenario.environment.plants.seed + 7;
    plant_seeding_tuning.update_interval_s = std::max(0.0, scenario.population.seeding_update_interval_s);
    app.scheduler().add_system(Scheduler::SystemStage::ResolveWorld,
                               std::make_unique<PlantSeedingSystem>(plant_seeding_tuning));
    app.scheduler().add_system(Scheduler::SystemStage::ResolveWorld, std::make_unique<PlantCleanupSystem>());
    app.scheduler().add_system(Scheduler::SystemStage::RefreshDerivedState,
                               std::make_unique<DerivedStateRefreshSystem>());
    app.scheduler().add_system(Scheduler::SystemStage::RefreshDerivedState, std::make_unique<VisionSystem>());
    FeedingSystem::Tuning feeding_tuning{};
    feeding_tuning.enable_debug = scenario.enable_feeding_debug;
    feeding_tuning.debug_interval_s = scenario.feeding_debug_interval_s;
    feeding_tuning.predation_damage_scale = scenario.predation_damage_scale;
    feeding_tuning.predation_conversion_efficiency_scale = scenario.predation_conversion_efficiency_scale;
    feeding_tuning.pursuit_timeout_scale = scenario.pursuit_timeout_scale;
    feeding_tuning.attack_cooldown_scale = scenario.attack_cooldown_scale;
    app.scheduler().add_system(Scheduler::SystemStage::Decide,
                               std::make_unique<LifecycleUpdateSystem>(storage));
    app.scheduler().add_system(Scheduler::SystemStage::Decide,
                                std::make_unique<BrainInferenceSystem>(storage, scenario.brain_foraging));
    app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology,
                               std::make_unique<MotorSystem>(35.0, 90.0, scenario.motor_blend));
    app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology,
                               std::make_unique<FeedingSystem>(feeding_tuning));
    app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology, std::make_unique<MetabolismSystem>());
    auto reproduction_system =
        std::make_unique<ReproductionSystem>(storage, scenario.reproduction, scenario.reproduction_seed);
    reproduction_system->set_asexual_fallback(scenario.asexual_fallback);
    app.scheduler().add_system(Scheduler::SystemStage::ResolveEcology, std::move(reproduction_system));
    if (scenario.enable_population_system) {
        app.scheduler().add_system(Scheduler::SystemStage::RefreshPopulationState,
                                   std::make_unique<PopulationSystem>(storage,
                                                                      scenario.population,
                                                                      scenario.genome_seed,
                                                                      PopulationSystem::Mode::SnapshotOnly));
        app.scheduler().add_system(Scheduler::SystemStage::ResolvePopulationControl,
                                   std::make_unique<PopulationSystem>(storage,
                                                                      scenario.population,
                                                                      scenario.genome_seed,
                                                                      PopulationSystem::Mode::ControlOnly));
    }
    SpeciesIndexSystem* species_index_ptr = nullptr;
    std::unique_ptr<SpeciesIndexSystem> species_index{};
    if (scenario.enable_species_index) {
        species_index = std::make_unique<SpeciesIndexSystem>(storage,
                                                             scenario.reproduction,
                                                             10,
                                                             3.0,
                                                             scenario.species_index_interval_s,
                                                             scenario.enable_species_info_logs);
        species_index_ptr = species_index.get();
    }
    app.scheduler().add_system(Scheduler::SystemStage::Physics, std::make_unique<PhysicsSystem>(std::move(backend)));
    app.scheduler().add_system(
        Scheduler::SystemStage::Accounting,
        std::make_unique<DerivedStateRefreshSystem>(DerivedStateRefreshSystem::Mode::SpatialAndPopulation,
                                                    scenario.population));
    if (species_index) {
        app.scheduler().add_system(Scheduler::SystemStage::Accounting, std::move(species_index));
    }
    app.scheduler().add_system(Scheduler::SystemStage::Accounting, std::make_unique<FitnessUpdateSystem>());
    app.scheduler().add_system(Scheduler::SystemStage::Accounting,
                               std::make_unique<StatsSystem>(scenario.stats_interval_s));
    app.scheduler().add_system(Scheduler::SystemStage::Accounting,
                               std::make_unique<AdaptiveControlSystem>(scenario.adaptive_control));

    TelemetrySystem* telemetry_ptr = nullptr;
    if (scenario.telemetry.enabled) {
        auto telemetry = std::make_unique<TelemetrySystem>(scenario.telemetry);
        telemetry_ptr = telemetry.get();
        app.scheduler().add_system(Scheduler::SystemStage::Accounting, std::move(telemetry));
    }

    app.world().ensure_population_state(scenario.population);
    app.world().ensure_adaptive_control_state(scenario.adaptive_control);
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

    s.environment.plants.initial_count = 800;
    s.environment.plants.min_initial_energy = 6.0;
    s.environment.plants.max_initial_energy = 16.0;
    s.environment.plants.seed = 1337;
    s.environment.plant_spatial_cell_size = 4.0;

    s.population.plant_soft_capacity = 6000;
    s.population.plant_high_pressure_capacity = 12000;
    s.population.min_plant_seeding_multiplier = 0.02;
    s.population.max_plant_seeding_multiplier = 1.0;
    s.population.plant_pressure_gain = 1.0;
    s.population.density_feedback_gain = 1.2;
    s.population.herbivore_pressure_gain = 0.8;
    s.population.seeding_update_interval_s = 1.0;
    s.population.hard_cap = 2000;
    s.population.target_cap = 1500;
    s.population.max_carry_capacity = 1200;

    s.initial_population = 24;
    s.genome_seed = 0xDEADBEEF;
    s.reproduction_seed = 0xBADA55;
    s.species_index_interval_s = 5.0;
    s.stats_interval_s = 2.0;
    s.enable_feeding_debug = false;
    s.feeding_debug_interval_s = 5.0;
    s.enable_species_info_logs = false;
    s.telemetry.profile = TelemetryProfile::Standard;
    s.telemetry.flush_interval_ticks = 120;
    s.telemetry.entity_snapshot_interval_ticks = 100;
    s.adaptive_control.enabled = true;
    s.adaptive_control.target_population_min = 300;
    s.adaptive_control.target_population_max = 1200;
    s.adaptive_control.target_herbivore_plant_ratio_min = 0.03;
    s.adaptive_control.target_herbivore_plant_ratio_max = 0.25;
    s.adaptive_control.max_control_step_per_sec = 0.08;
    s.adaptive_control.cooldown_after_rescue_s = 20.0;

    s.basal_rate_scale = 2.0;
    s.plant_growth_scale = 0.18;
    s.max_age_seconds = 160.0;
    s.starting_energy_fraction = 0.70;
    s.motor_blend = 0.0;
    s.brain_foraging = true;
    s.asexual_fallback = true;

    return s;
}

SimulationScenario make_benchmark_scenario() {
    SimulationScenario s{};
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
    s.population.rescue_batch_size = 0;
    s.adaptive_control.enabled = false;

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

    // Callers must set motor_blend and brain_foraging after this preset.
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
    s.motor_blend = 1.0;
    s.brain_foraging = false;
    return s;
}

}  // namespace evolution::sim
