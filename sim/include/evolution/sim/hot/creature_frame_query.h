#pragma once

#include <cmath>
#include <cstddef>
#include <functional>

#include "evolution/sim/hot/creature_frame_table.h"

namespace evolution::sim {

// Read-only neighborhood adapter for immutable frame data. Callers must not
// mutate the table while iterating. Row order is stable-ID order, so reductions
// remain deterministic across worker counts.
template <typename Func>
void for_each_frame_creature_in_radius(const CreatureFrameTable& table,
                                       std::size_t observer_row,
                                       double radius, Func&& func) {
    if (observer_row >= table.size() || !std::isfinite(radius) || radius < 0.0) return;
    const double ox = table.pos_x[observer_row];
    const double oy = table.pos_y[observer_row];
    const double oz = table.pos_z[observer_row];
    const double radius_sq = radius * radius;
    for (std::size_t row = 0; row < table.size(); ++row) {
        if (row == observer_row) continue;
        const double dx = table.pos_x[row] - ox;
        const double dy = table.pos_y[row] - oy;
        const double dz = table.pos_z[row] - oz;
        const double distance_sq = dx * dx + dy * dy + dz * dz;
        if (distance_sq <= radius_sq) func(row, distance_sq);
    }
}

}  // namespace evolution::sim
