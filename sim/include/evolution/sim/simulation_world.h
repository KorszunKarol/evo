#pragma once

#include <memory>

#include <entt/entt.hpp>

namespace evolution::sim {

struct AdaptiveControlConfig;
struct AdaptiveControlState;
struct BiomeMap;
struct EnvironmentStats;
struct EvolutionTuning;
struct FeedingStatistics;
struct PlantSpeciesRegistry;
struct PopulationConfig;
struct PopulationEventCounters;
struct PopulationMonitor;
struct SoilGrid;
struct Terrain;
struct WaterMap;
class CreatureSpatialIndex;
class PlantSpatialIndex;
class SoilVolume;
class SpeciesIndexSystem;
class TelemetrySystem;

///
/// @brief Typed facade over runtime world services and derived-state access.
///
/// @details Systems should prefer this facade over reaching into `registry.ctx()` directly.
/// The current implementation centralizes lookups and runtime-owned pointers so the backing
/// storage can be narrowed later without another wide system rewrite.
///
class SimulationWorld {
public:
    SimulationWorld();
    explicit SimulationWorld(entt::registry& registry) noexcept;
    ~SimulationWorld();

    void bind_registry(entt::registry& registry) noexcept { registry_ = &registry; }

    [[nodiscard]] entt::registry* registry() noexcept { return registry_; }
    [[nodiscard]] const entt::registry* registry() const noexcept { return registry_; }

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
    void set_plant_species_registry(std::unique_ptr<PlantSpeciesRegistry> plant_species_registry) noexcept;
    void set_evolution_tuning(std::unique_ptr<EvolutionTuning> evolution_tuning) noexcept;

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

private:
    entt::registry* registry_{nullptr};
    TelemetrySystem* telemetry_system_{nullptr};
    const SpeciesIndexSystem* species_index_system_{nullptr};
    double forage_radius_{128.0};
    std::unique_ptr<Terrain> terrain_{};
    std::unique_ptr<SoilGrid> soil_grid_{};
    std::unique_ptr<SoilVolume> soil_volume_{};
    std::unique_ptr<BiomeMap> biome_map_{};
    std::unique_ptr<WaterMap> water_map_{};
    std::unique_ptr<PlantSpeciesRegistry> plant_species_registry_{};
    std::unique_ptr<EvolutionTuning> evolution_tuning_{};
    std::unique_ptr<PlantSpatialIndex> plant_spatial_index_{};
    std::unique_ptr<CreatureSpatialIndex> creature_spatial_index_{};
    std::unique_ptr<FeedingStatistics> feeding_statistics_{};
    std::unique_ptr<EnvironmentStats> environment_stats_{};
    std::unique_ptr<PopulationMonitor> population_monitor_{};
    std::unique_ptr<PopulationEventCounters> population_event_counters_{};
    std::unique_ptr<AdaptiveControlState> adaptive_control_state_{};
};

}  // namespace evolution::sim
