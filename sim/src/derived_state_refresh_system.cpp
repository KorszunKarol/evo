#include "evolution/sim/derived_state_refresh_system.h"

#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/environment.h"

namespace evolution::sim {

DerivedStateRefreshSystem::DerivedStateRefreshSystem(Mode mode,
                                                     PopulationConfig population_config) noexcept
    : mode_(mode),
      population_config_(population_config) {}

void DerivedStateRefreshSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();

    if (auto* plant_index = world.plant_spatial_index()) {
        plant_index->rebuild(registry);
    }
    if (auto* creature_index = world.creature_spatial_index()) {
        creature_index->rebuild(registry);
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
