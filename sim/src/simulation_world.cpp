#include "evolution/sim/simulation_world.h"
#include "evolution/sim/state_digest.h"

#include <limits>
#include <stdexcept>
#include <utility>

#include "evolution/sim/adaptive_control_system.h"
#include "evolution/sim/components.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/hot/plant_frame_table.h"
#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/population_monitor.h"

namespace evolution::sim {

void SimulationWorld::append_control_state_digest(StateDigestBuilder& digest) const {
    // Lookup only: checkpointing must not initialize an absent allocator.
    const auto* allocator = registry_ == nullptr ? nullptr
        : std::as_const(*registry_).ctx().find<StableIdAllocatorState>();
    digest.fields(registry_ != nullptr, allocator != nullptr);
    if (allocator) {
        const auto& [next_id] = *allocator;
        digest.add(next_id);
    }
    digest.fields(forage_radius_, water_map_revision_);
}

SimulationWorld::SimulationWorld() = default;
SimulationWorld::SimulationWorld(entt::registry& registry) noexcept
    : registry_(&registry) {}
SimulationWorld::~SimulationWorld() = default;

SimulationWorld::StableIdAllocatorState& SimulationWorld::stable_id_allocator(
    entt::registry& registry) {
    if (auto* allocator = registry.ctx().find<StableIdAllocatorState>()) {
        return *allocator;
    }
    return registry.ctx().emplace<StableIdAllocatorState>();
}

entt::entity SimulationWorld::create_entity() {
    if (registry_ == nullptr) {
        throw std::logic_error("SimulationWorld has no bound registry");
    }
    return create_entity(*registry_);
}

entt::entity SimulationWorld::create_entity(entt::registry& registry) {
    auto& allocator = stable_id_allocator(registry);
    if (allocator.next_id == std::numeric_limits<EntityStableId>::max()) {
        throw std::overflow_error("stable entity ID space exhausted");
    }

    const EntityStableId stable_id = allocator.next_id++;
    const entt::entity entity = registry.create();
    try {
        registry.emplace<EntityStableIdComponent>(
            entity, EntityStableIdComponent{.id = stable_id});
    } catch (...) {
        registry.destroy(entity);
        throw;
    }
    return entity;
}

EntityStableId SimulationWorld::assign_stable_id(entt::entity entity) {
    if (registry_ == nullptr) {
        throw std::logic_error("SimulationWorld has no bound registry");
    }
    return assign_stable_id(*registry_, entity);
}

EntityStableId SimulationWorld::assign_stable_id(entt::registry& registry,
                                                  entt::entity entity) {
    if (!registry.valid(entity)) {
        throw std::invalid_argument("cannot assign stable ID to an invalid entity");
    }
    if (const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
        stable != nullptr && stable->id != 0) {
        auto& allocator = stable_id_allocator(registry);
        if (stable->id >= allocator.next_id) {
            if (stable->id == std::numeric_limits<EntityStableId>::max()) {
                throw std::overflow_error("stable entity ID space exhausted");
            }
            allocator.next_id = stable->id + 1;
        }
        return stable->id;
    }

    auto& allocator = stable_id_allocator(registry);
    if (allocator.next_id == std::numeric_limits<EntityStableId>::max()) {
        throw std::overflow_error("stable entity ID space exhausted");
    }
    const EntityStableId stable_id = allocator.next_id++;
    registry.emplace_or_replace<EntityStableIdComponent>(
        entity, EntityStableIdComponent{.id = stable_id});
    return stable_id;
}

TelemetrySystem* SimulationWorld::telemetry_system() noexcept {
    return telemetry_system_;
}

const TelemetrySystem* SimulationWorld::telemetry_system() const noexcept {
    return telemetry_system_;
}

const SpeciesIndexSystem* SimulationWorld::species_index_system() const noexcept {
    return species_index_system_;
}

void SimulationWorld::set_terrain(std::unique_ptr<Terrain> terrain) noexcept {
    terrain_ = std::move(terrain);
}

void SimulationWorld::set_soil_grid(std::unique_ptr<SoilGrid> soil_grid) noexcept {
    soil_grid_ = std::move(soil_grid);
}

void SimulationWorld::set_soil_volume(std::unique_ptr<SoilVolume> soil_volume) noexcept {
    soil_volume_ = std::move(soil_volume);
}

void SimulationWorld::set_biome_map(std::unique_ptr<BiomeMap> biome_map) noexcept {
    biome_map_ = std::move(biome_map);
}

void SimulationWorld::set_water_map(std::unique_ptr<WaterMap> water_map) noexcept {
    water_map_ = std::move(water_map);
    ++water_map_revision_;
}

void SimulationWorld::set_plant_species_registry(
    std::unique_ptr<PlantSpeciesRegistry> plant_species_registry) noexcept {
    plant_species_registry_ = std::move(plant_species_registry);
}

void SimulationWorld::set_evolution_tuning(std::unique_ptr<EvolutionTuning> evolution_tuning) noexcept {
    evolution_tuning_ = std::move(evolution_tuning);
}

void SimulationWorld::set_ecological_memory(std::unique_ptr<EcologicalMemoryField> ecological_memory) noexcept {
    ecological_memory_ = std::move(ecological_memory);
}

void SimulationWorld::set_eco_patch_grid(std::unique_ptr<EcoPatchGrid> eco_patch_grid) noexcept {
    eco_patch_grid_ = std::move(eco_patch_grid);
}

double SimulationWorld::forage_radius() const noexcept {
    return forage_radius_;
}

void SimulationWorld::ensure_population_state(const PopulationConfig& config) {
    if (!population_monitor_) {
        population_monitor_ = std::make_unique<PopulationMonitor>(PopulationMonitor{.config = config});
    }
    population_monitor_->config = config;
    if (!population_event_counters_) {
        population_event_counters_ = std::make_unique<PopulationEventCounters>();
    }
}

void SimulationWorld::ensure_adaptive_control_state(const AdaptiveControlConfig& config) {
    if (!adaptive_control_state_) {
        adaptive_control_state_ = std::make_unique<AdaptiveControlState>(AdaptiveControlState{.config = config});
    }
    adaptive_control_state_->config = config;
}

void SimulationWorld::initialize_spatial_indexes(double plant_cell_size,
                                                 int plant_grid_dim_x,
                                                 int plant_grid_dim_z,
                                                 double creature_cell_size) {
    plant_spatial_index_ =
        std::make_unique<PlantSpatialIndex>(plant_cell_size, plant_grid_dim_x, plant_grid_dim_z);
    creature_spatial_index_ = std::make_unique<CreatureSpatialIndex>(creature_cell_size);
    if (creature_frame_table_) creature_frame_table_->spatial_source = nullptr;
}

void SimulationWorld::ensure_feeding_statistics() {
    if (!feeding_statistics_) {
        feeding_statistics_ = std::make_unique<FeedingStatistics>();
    } else {
        feeding_statistics_->energy_transferred_last_tick = 0.0;
    }
}

void SimulationWorld::ensure_environment_stats() {
    if (!environment_stats_) {
        environment_stats_ = std::make_unique<EnvironmentStats>();
    }
}

void SimulationWorld::ensure_hot_frame_tables() {
    if (!creature_frame_table_) {
        creature_frame_table_ = std::make_unique<CreatureFrameTable>();
    }
    if (!plant_frame_table_) {
        plant_frame_table_ = std::make_unique<PlantFrameTable>();
    }
}

Terrain* SimulationWorld::terrain() noexcept {
    return terrain_.get();
}

const Terrain* SimulationWorld::terrain() const noexcept {
    return terrain_.get();
}

SoilGrid* SimulationWorld::soil_grid() noexcept {
    return soil_grid_.get();
}

const SoilGrid* SimulationWorld::soil_grid() const noexcept {
    return soil_grid_.get();
}

SoilVolume* SimulationWorld::soil_volume() noexcept {
    return soil_volume_.get();
}

const SoilVolume* SimulationWorld::soil_volume() const noexcept {
    return soil_volume_.get();
}

BiomeMap* SimulationWorld::biome_map() noexcept {
    return biome_map_.get();
}

const BiomeMap* SimulationWorld::biome_map() const noexcept {
    return biome_map_.get();
}

WaterMap* SimulationWorld::water_map() noexcept {
    return water_map_.get();
}

const WaterMap* SimulationWorld::water_map() const noexcept {
    return water_map_.get();
}

PlantSpeciesRegistry* SimulationWorld::plant_species_registry() noexcept {
    return plant_species_registry_.get();
}

const PlantSpeciesRegistry* SimulationWorld::plant_species_registry() const noexcept {
    return plant_species_registry_.get();
}

PlantSpatialIndex* SimulationWorld::plant_spatial_index() noexcept {
    return plant_spatial_index_.get();
}

const PlantSpatialIndex* SimulationWorld::plant_spatial_index() const noexcept {
    return plant_spatial_index_.get();
}

CreatureSpatialIndex* SimulationWorld::creature_spatial_index() noexcept {
    return creature_spatial_index_.get();
}

const CreatureSpatialIndex* SimulationWorld::creature_spatial_index() const noexcept {
    return creature_spatial_index_.get();
}

CreatureFrameTable* SimulationWorld::creature_frame_table() noexcept {
    return creature_frame_table_.get();
}

const CreatureFrameTable* SimulationWorld::creature_frame_table() const noexcept {
    return creature_frame_table_.get();
}

PlantFrameTable* SimulationWorld::plant_frame_table() noexcept {
    return plant_frame_table_.get();
}

const PlantFrameTable* SimulationWorld::plant_frame_table() const noexcept {
    return plant_frame_table_.get();
}

FeedingStatistics* SimulationWorld::feeding_statistics() noexcept {
    return feeding_statistics_.get();
}

const FeedingStatistics* SimulationWorld::feeding_statistics() const noexcept {
    return feeding_statistics_.get();
}

EnvironmentStats* SimulationWorld::environment_stats() noexcept {
    return environment_stats_.get();
}

const EnvironmentStats* SimulationWorld::environment_stats() const noexcept {
    return environment_stats_.get();
}

PopulationMonitor* SimulationWorld::population_monitor() noexcept {
    return population_monitor_.get();
}

const PopulationMonitor* SimulationWorld::population_monitor() const noexcept {
    return population_monitor_.get();
}

PopulationEventCounters* SimulationWorld::population_event_counters() noexcept {
    return population_event_counters_.get();
}

const PopulationEventCounters* SimulationWorld::population_event_counters() const noexcept {
    return population_event_counters_.get();
}

AdaptiveControlState* SimulationWorld::adaptive_control_state() noexcept {
    return adaptive_control_state_.get();
}

const AdaptiveControlState* SimulationWorld::adaptive_control_state() const noexcept {
    return adaptive_control_state_.get();
}

EvolutionTuning* SimulationWorld::evolution_tuning() noexcept {
    return evolution_tuning_.get();
}

const EvolutionTuning* SimulationWorld::evolution_tuning() const noexcept {
    return evolution_tuning_.get();
}

EcologicalMemoryField* SimulationWorld::ecological_memory() noexcept {
    return ecological_memory_.get();
}

const EcologicalMemoryField* SimulationWorld::ecological_memory() const noexcept {
    return ecological_memory_.get();
}

EcoPatchGrid* SimulationWorld::eco_patch_grid() noexcept {
    return eco_patch_grid_.get();
}

const EcoPatchGrid* SimulationWorld::eco_patch_grid() const noexcept {
    return eco_patch_grid_.get();
}

void SimulationWorld::ensure_lineage_registry() {
    if (!lineage_registry_) {
        lineage_registry_ = std::make_unique<LineageRegistry>();
    }
}

LineageRegistry* SimulationWorld::lineage_registry() noexcept {
    return lineage_registry_.get();
}

const LineageRegistry* SimulationWorld::lineage_registry() const noexcept {
    return lineage_registry_.get();
}

}  // namespace evolution::sim
