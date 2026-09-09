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
    const double inv_cell = 1.0 / std::max(1e-6F, table.spatial_cell_size);
    const auto min_x = static_cast<std::int32_t>(std::floor((ox - radius) * inv_cell));
    const auto max_x = static_cast<std::int32_t>(std::floor((ox + radius) * inv_cell));
    const auto min_z = static_cast<std::int32_t>(std::floor((oz - radius) * inv_cell));
    const auto max_z = static_cast<std::int32_t>(std::floor((oz + radius) * inv_cell));
    for (std::size_t cell = 0; cell + 1 < table.spatial_offsets.size(); ++cell) {
        if (table.spatial_cell_x[cell] < min_x || table.spatial_cell_x[cell] > max_x ||
            table.spatial_cell_z[cell] < min_z || table.spatial_cell_z[cell] > max_z) continue;
        for (std::uint32_t k = table.spatial_offsets[cell]; k < table.spatial_offsets[cell + 1]; ++k) {
            const auto row = table.spatial_rows[k];
            if (row == observer_row) continue;
            const double dx = table.pos_x[row] - ox;
            const double dy = table.pos_y[row] - oy;
            const double dz = table.pos_z[row] - oz;
            const double distance_sq = dx * dx + dy * dy + dz * dz;
            if (distance_sq <= radius_sq) func(row, distance_sq);
        }
    }
}

}  // namespace evolution::sim
