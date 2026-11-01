#pragma once

#include <memory>

#include <entt/entt.hpp>

#include "evolution/sim/action_observation.h"
#include "evolution/sim/components.h"
#include "evolution/sim/energy_economy.h"

namespace evolution::sim {

struct AdaptiveControlConfig;
struct AdaptiveControlState;
class BiomeMap;
struct EnvironmentStats;
struct EvolutionTuning;
struct FeedingStatistics;
struct EcologicalMemoryConfig;
class EcoPatchGrid;
struct CreatureFrameTable;
struct PlantFrameTable;
class PlantSpeciesRegistry;
struct PopulationConfig;
struct PopulationEventCounters;
struct PopulationMonitor;
class SoilGrid;
class Terrain;
class WaterMap;
class CreatureSpatialIndex;
class EcologicalMemoryField;
class PlantSpatialIndex;
class SoilVolume;
class SpeciesIndexSystem;
class TelemetrySystem;
class LineageRegistry;
class StateDigestBuilder;

///
/// @brief Typed facade over runtime world services and derived-state access.
///
/// @details Systems should prefer this facade over reaching into `registry.ctx()` directly.
/// The current implementation centralizes lookups and runtime-owned pointers so the backing
/// storage can be narrowed later without another wide system rewrite.
///
class SimulationWorld {
public:
    void append_control_state_digest(StateDigestBuilder& digest) const;

    SimulationWorld();
    explicit SimulationWorld(entt::registry& registry) noexcept;
    ~SimulationWorld();

    void bind_registry(entt::registry& registry) noexcept { registry_ = &registry; }

    [[nodiscard]] entt::registry* registry() noexcept { return registry_; }
    [[nodiscard]] const entt::registry* registry() const noexcept { return registry_; }

    [[nodiscard]] entt::entity create_entity();
    [[nodiscard]] static entt::entity create_entity(entt::registry& registry);
    [[nodiscard]] EntityStableId assign_stable_id(entt::entity entity);
    [[nodiscard]] static EntityStableId assign_stable_id(entt::registry& registry,
                                                         entt::entity entity);

    void set_telemetry_system(TelemetrySystem* telemetry) noexcept { telemetry_system_ = telemetry; }
    [[nodiscard]] TelemetrySystem* telemetry_system() noexcept;
    [[nodiscard]] const TelemetrySystem* telemetry_system() const noexcept;

    void set_species_index_system(const SpeciesIndexSystem* species_index) noexcept {
        species_index_system_ = species_index;
    }
    [[nodiscard]] const SpeciesIndexSystem* species_index_system() const noexcept;

    void set_terrain(std::unique_ptr<Terrain> terrain) noexcept;
    void set_soil_grid(std::unique_ptr<SoilGrid> soil_grid) noexcept;
    void set_soil_volume(std::unique_ptr<SoilVolume> soil_volume) noexcept;
    void set_biome_map(std::unique_ptr<BiomeMap> biome_map) noexcept;
    void set_water_map(std::unique_ptr<WaterMap> water_map) noexcept;
    [[nodiscard]] std::uint64_t water_map_revision() const noexcept { return water_map_revision_; }
    void set_plant_species_registry(std::unique_ptr<PlantSpeciesRegistry> plant_species_registry) noexcept;
    void set_evolution_tuning(std::unique_ptr<EvolutionTuning> evolution_tuning) noexcept;
    void set_ecological_memory(std::unique_ptr<EcologicalMemoryField> ecological_memory) noexcept;
    void set_eco_patch_grid(std::unique_ptr<EcoPatchGrid> eco_patch_grid) noexcept;

    void set_forage_radius(double radius) noexcept { forage_radius_ = radius; }
    [[nodiscard]] double forage_radius() const noexcept;

    void ensure_population_state(const PopulationConfig& config);
    void ensure_adaptive_control_state(const AdaptiveControlConfig& config);
    void initialize_spatial_indexes(double plant_cell_size,
                                    int plant_grid_dim_x,
                                    int plant_grid_dim_z,
                                    double creature_cell_size);
    void ensure_feeding_statistics();
    void ensure_environment_stats();
    void ensure_hot_frame_tables();

    [[nodiscard]] Terrain* terrain() noexcept;
    [[nodiscard]] const Terrain* terrain() const noexcept;

    [[nodiscard]] SoilGrid* soil_grid() noexcept;
    [[nodiscard]] const SoilGrid* soil_grid() const noexcept;

    [[nodiscard]] SoilVolume* soil_volume() noexcept;
    [[nodiscard]] const SoilVolume* soil_volume() const noexcept;

    [[nodiscard]] BiomeMap* biome_map() noexcept;
    [[nodiscard]] const BiomeMap* biome_map() const noexcept;

    [[nodiscard]] WaterMap* water_map() noexcept;
    [[nodiscard]] const WaterMap* water_map() const noexcept;

    [[nodiscard]] PlantSpeciesRegistry* plant_species_registry() noexcept;
    [[nodiscard]] const PlantSpeciesRegistry* plant_species_registry() const noexcept;

    [[nodiscard]] PlantSpatialIndex* plant_spatial_index() noexcept;
    [[nodiscard]] const PlantSpatialIndex* plant_spatial_index() const noexcept;

    [[nodiscard]] CreatureSpatialIndex* creature_spatial_index() noexcept;
    [[nodiscard]] const CreatureSpatialIndex* creature_spatial_index() const noexcept;

    [[nodiscard]] CreatureFrameTable* creature_frame_table() noexcept;
    [[nodiscard]] const CreatureFrameTable* creature_frame_table() const noexcept;

    [[nodiscard]] PlantFrameTable* plant_frame_table() noexcept;
    [[nodiscard]] const PlantFrameTable* plant_frame_table() const noexcept;

    [[nodiscard]] FeedingStatistics* feeding_statistics() noexcept;
    [[nodiscard]] const FeedingStatistics* feeding_statistics() const noexcept;

    [[nodiscard]] EnvironmentStats* environment_stats() noexcept;
    [[nodiscard]] const EnvironmentStats* environment_stats() const noexcept;

    [[nodiscard]] PopulationMonitor* population_monitor() noexcept;
    [[nodiscard]] const PopulationMonitor* population_monitor() const noexcept;

    [[nodiscard]] PopulationEventCounters* population_event_counters() noexcept;
    [[nodiscard]] const PopulationEventCounters* population_event_counters() const noexcept;

    [[nodiscard]] AdaptiveControlState* adaptive_control_state() noexcept;
    [[nodiscard]] const AdaptiveControlState* adaptive_control_state() const noexcept;
    [[nodiscard]] EvolutionTuning* evolution_tuning() noexcept;
    [[nodiscard]] const EvolutionTuning* evolution_tuning() const noexcept;
    [[nodiscard]] EcologicalMemoryField* ecological_memory() noexcept;
    [[nodiscard]] const EcologicalMemoryField* ecological_memory() const noexcept;
    [[nodiscard]] EcoPatchGrid* eco_patch_grid() noexcept;
    [[nodiscard]] const EcoPatchGrid* eco_patch_grid() const noexcept;
    void ensure_lineage_registry();
    [[nodiscard]] LineageRegistry* lineage_registry() noexcept;
    [[nodiscard]] const LineageRegistry* lineage_registry() const noexcept;
    void set_ecological_selection_config(EcologicalSelectionConfig config) noexcept {
        ecological_selection_config_ = config;
    }
    [[nodiscard]] const EcologicalSelectionConfig& ecological_selection_config() const noexcept {
        return ecological_selection_config_;
    }
    void set_energy_economy_mode(EnergyEconomyMode mode) noexcept {
        energy_economy_.set_mode(mode);
    }
    [[nodiscard]] EnergyEconomyState& energy_economy() noexcept {
        return energy_economy_;
    }
    [[nodiscard]] const EnergyEconomyState& energy_economy() const noexcept {
        return energy_economy_;
    }
    /// Observation-only; written by death settlement, read by snapshot extraction.
    [[nodiscard]] DeathObservationRing& death_observations() noexcept { return death_observations_; }
    [[nodiscard]] const DeathObservationRing& death_observations() const noexcept {
        return death_observations_;
    }

private:
    struct StableIdAllocatorState {
        EntityStableId next_id{1};
    };
    [[nodiscard]] static StableIdAllocatorState& stable_id_allocator(
        entt::registry& registry);

    entt::registry* registry_{nullptr};
    TelemetrySystem* telemetry_system_{nullptr};
    const SpeciesIndexSystem* species_index_system_{nullptr};
    double forage_radius_{128.0};
    std::unique_ptr<Terrain> terrain_{};
    std::unique_ptr<SoilGrid> soil_grid_{};
    std::unique_ptr<SoilVolume> soil_volume_{};
    std::unique_ptr<BiomeMap> biome_map_{};
    std::unique_ptr<WaterMap> water_map_{};
    std::uint64_t water_map_revision_{0};
    std::unique_ptr<PlantSpeciesRegistry> plant_species_registry_{};
    std::unique_ptr<EvolutionTuning> evolution_tuning_{};
    std::unique_ptr<EcologicalMemoryField> ecological_memory_{};
    std::unique_ptr<EcoPatchGrid> eco_patch_grid_{};
    std::unique_ptr<PlantSpatialIndex> plant_spatial_index_{};
    std::unique_ptr<CreatureSpatialIndex> creature_spatial_index_{};
    std::unique_ptr<CreatureFrameTable> creature_frame_table_{};
    std::unique_ptr<PlantFrameTable> plant_frame_table_{};
    std::unique_ptr<FeedingStatistics> feeding_statistics_{};
    std::unique_ptr<EnvironmentStats> environment_stats_{};
    std::unique_ptr<PopulationMonitor> population_monitor_{};
    std::unique_ptr<PopulationEventCounters> population_event_counters_{};
    std::unique_ptr<AdaptiveControlState> adaptive_control_state_{};
    std::unique_ptr<LineageRegistry> lineage_registry_{};
    EcologicalSelectionConfig ecological_selection_config_{};
    EnergyEconomyState energy_economy_{};
    DeathObservationRing death_observations_{};
};

}  // namespace evolution::sim
