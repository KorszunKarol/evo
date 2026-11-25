#pragma once

#include <cstddef>

#include <entt/entity/fwd.hpp>

namespace evolution::sim {
class SimulationWorld;
}

// Read-only plant logs. They never change simulation results.
namespace evolution::sim::diagnostics {

/// One PlantGrowthSystem step's production budget: where energy is lost between the growth law
/// (npp_base) and realised growth.
struct PlantProductionSample {
    double now;
    double dt;
    std::size_t live_plants;
    std::size_t full_plants;
    double npp_base;
    double npp_water;
    double npp_light;
    double npp_mineral;
    double npp_potential;
    double npp_headroom;
    double realised;
};

/// Prints "[npp]" and "[plant-stock]" on the step that crosses each 30 s boundary.
void LogPlantProductionIfDue(const entt::registry& registry, const SimulationWorld& world,
                             const PlantProductionSample& sample);

}  // namespace evolution::sim::diagnostics
