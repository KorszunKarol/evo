#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"

#include <algorithm>

#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/hot/plant_frame_table.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

DerivedStateRefreshSystem::DerivedStateRefreshSystem(Mode mode,
                                                     PopulationConfig population_config,
                                                     std::uint32_t vision_interval_ticks,
                                                     std::uint32_t brain_interval_ticks) noexcept
    : mode_(mode),
      population_config_(population_config),
      vision_interval_ticks_(std::max<std::uint32_t>(1, vision_interval_ticks)),
      brain_interval_ticks_(std::max<std::uint32_t>(1, brain_interval_ticks)) {}

void DerivedStateRefreshSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    const double dt = context.fixed_dt();

    if (auto* plant_index = world.plant_spatial_index()) {
        plant_index->rebuild(registry);
    }
    if (auto* creature_index = world.creature_spatial_index()) {
        const auto* tuning = world.evolution_tuning();
        creature_index->rebuild(registry,
            tuning != nullptr && tuning->brain_contract == BrainContractVersion::RawOpticsV1);
    }
    world.ensure_hot_frame_tables();
    if (auto* creature_table = world.creature_frame_table()) {
        rebuild_creature_frame_table(registry, *creature_table, vision_interval_ticks_,
                                     brain_interval_ticks_, world.creature_spatial_index());
    }
    if (auto* plant_table = world.plant_frame_table()) {
        rebuild_plant_frame_table(registry, *plant_table, world.plant_spatial_index());
    }

    const auto* biome_map = world.biome_map();
    const auto* water_map = world.water_map();
    auto ecology_view = registry.view<TransformComponent, EcologySignatureComponent>();
    for (auto entity : ecology_view) {
        const auto& transform = ecology_view.get<TransformComponent>(entity);
        auto& signature = ecology_view.get<EcologySignatureComponent>(entity);
        if (water_map != nullptr) {
            const WaterZone zone = classify_water_zone(*water_map, transform.position.x, transform.position.z);
            if (zone != WaterZone::Terrestrial) {
                signature.time_near_water += dt;
            }
        }
        if (biome_map != nullptr) {
            const auto biome = static_cast<std::size_t>(biome_map->sample(transform.position.x,
                                                                          transform.position.z));
            if (biome < 4) {
                signature.time_by_biome[biome] += dt;
            }
        }
    }

    if (mode_ == Mode::SpatialAndPopulation) {
        world.ensure_population_state(population_config_);
        auto* monitor_ptr = world.population_monitor();
        if (monitor_ptr == nullptr) {
            return;
        }
        auto& monitor = *monitor_ptr;
        monitor.config = population_config_;
        refresh_population_snapshot(registry, world, monitor, false);
    }
}

}  // namespace evolution::sim
