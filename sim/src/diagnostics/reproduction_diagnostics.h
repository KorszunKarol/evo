#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>

#include <entt/entity/fwd.hpp>

#include "evolution/sim/reproduction_system.h"

namespace evolution::sim {
class SimulationContext;
}

// Read-only reproduction logs ("[repro-state]", "[search]", "[prey-near]", "[hunt]",
// "[repro-timing]"). They never change simulation results.
namespace evolution::sim::diagnostics {

/// Wall-clock milliseconds per ReproductionSystem::tick section, printed every 1800 ticks.
struct ReproSectionTimes {
    double refresh = 0, readiness = 0, parents = 0, rest = 0, find = 0;
    std::uint64_t start = 0, builds = 0, attempts = 0;
};

inline double MsSince(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

/// Prints "[repro-timing]" and restarts the window once 1800 ticks have passed since its start.
void LogReproTimingIfDue(const SimulationContext& context, ReproSectionTimes& times, std::size_t ready_parents);

/// Prints the breeding-state, hunt, prey-distance and search lines; folds new deaths into `log`.
void LogBreedStates(entt::registry& registry, SimulationContext& context, BreedStateLog& log);

}  // namespace evolution::sim::diagnostics
