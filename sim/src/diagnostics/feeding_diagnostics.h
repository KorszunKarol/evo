#pragma once

#include <cstddef>

#include <entt/entity/fwd.hpp>

namespace evolution::sim {
class PlantSpatialIndex;
class SimulationContext;
}

// Read-only feeding logs. They never change simulation results.
namespace evolution::sim::diagnostics {

/// FeedingSystem's per-tick counters, printed as "[feeding-debug]" when its debug log is on.
struct FeedingDebugSample {
    double sim_time;
    std::size_t actor_count;
    std::size_t herbivore_actor_count;
    std::size_t carnivore_actor_count;
    std::size_t non_finite_position_count;
    std::size_t hungry_count;
    int fed_count;
    double transferred;
    std::size_t plant_candidates_seen;
    std::size_t plant_candidates_in_reach;
    double herbivore_nearest_plant_sum;
    std::size_t herbivore_nearest_plant_samples;
    std::size_t herbivore_nearest_plant_miss;
    double herbivore_min_x;
    double herbivore_max_x;
    double herbivore_min_z;
    double herbivore_max_z;
    bool has_plant_index;
    bool has_creature_index;
};

void LogFeedingDebug(const FeedingDebugSample& sample);

void TraceHerbivoreAccess(entt::registry& registry, SimulationContext& context, const PlantSpatialIndex& plants);

}  // namespace evolution::sim::diagnostics
