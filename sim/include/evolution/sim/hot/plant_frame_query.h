#pragma once

#include <algorithm>
#include <cmath>

#include "evolution/sim/hot/plant_frame_table.h"

namespace evolution::sim {

// Bounded X/Z query; unlike creature queries, plant height does not affect range.
// The published CSR preserves the legacy cell and entity reduction order.
template <typename Func>
void for_each_frame_plant_in_radius(const PlantFrameTable& table,
                                    const Vec3& position, double radius, Func&& func) {
    if (table.spatial_offsets.empty() || table.spatial_dim_x <= 0 || table.spatial_dim_z <= 0 ||
        !std::isfinite(position.x) || !std::isfinite(position.z) ||
        !std::isfinite(radius) || radius < 0.0) return;
    const double inv = table.spatial_inverse_cell_size;
    const double min_x = std::max(0.0, std::floor(position.x * inv - radius * inv));
    const double max_x = std::min(static_cast<double>(table.spatial_dim_x - 1),
                                  std::floor(position.x * inv + radius * inv));
    const double min_z = std::max(0.0, std::floor(position.z * inv - radius * inv));
    const double max_z = std::min(static_cast<double>(table.spatial_dim_z - 1),
                                  std::floor(position.z * inv + radius * inv));
    if (min_x > max_x || min_z > max_z) return;
    const double radius_sq = radius * radius;
    for (int z = static_cast<int>(min_z); z <= static_cast<int>(max_z); ++z) {
        for (int x = static_cast<int>(min_x); x <= static_cast<int>(max_x); ++x) {
            const auto cell = static_cast<std::size_t>(z) * table.spatial_dim_x + x;
            for (auto k = table.spatial_offsets[cell]; k < table.spatial_offsets[cell + 1]; ++k) {
                const auto row = table.spatial_rows[k];
                const Vec3 delta = table.query_position[row] - position;
                // Match the established plant-query contraction order.
                const double distance_sq = std::fma(delta.x, delta.x, delta.z * delta.z);
                if (distance_sq <= radius_sq) func(row, distance_sq);
            }
        }
    }
}

}  // namespace evolution::sim
