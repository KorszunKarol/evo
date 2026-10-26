#pragma once

#include <cmath>
#include <cstddef>
#include <algorithm>
#include <span>

#include "evolution/sim/hot/creature_frame_table.h"

namespace evolution::sim {


struct CreatureFrameCandidate {
    std::size_t row{0};
    EntityStableId stable_id{0};
    entt::entity entity{entt::null};
    Vec3 position{};
    double energy{0.0};
    double max_energy{0.0};
    std::uint8_t diet{0};
    float sensory_acuity{1.0F};
    float niche_width{1.0F};
    float resource_specialization{0.0F};
    bool reproduction_ready{false};
    bool mate_signal_ready{false};
};

[[nodiscard]] inline CreatureFrameCandidate frame_candidate(const CreatureFrameTable& table,
                                                             std::size_t row) noexcept {
    return CreatureFrameCandidate{
        row, table.stable_id[row], table.entity[row],
        table.query_position[row],
        table.energy[row], table.max_energy[row], table.diet[row],
        table.sensory_acuity[row], table.niche_width[row], table.resource_specialization[row],
        table.reproduction_ready[row] != 0, table.mate_signal_ready[row] != 0};
}

// Read-only neighborhood adapter for immutable frame data. Callers must not
// mutate the table while iterating. Cells are visited in (z, x) order and
// rows within a cell in the legacy ECS insertion order.
template <typename Func>
void for_each_frame_creature_row_in_radius(const CreatureFrameTable& table,
                                       std::span<const Vec3> positions, const Vec3& origin,
                                       double radius, Func&& func) {
    if (!std::isfinite(radius) || radius < 0.0) return;
    const double ox = origin.x;
    const double oy = origin.y;
    const double oz = origin.z;
    if (!std::isfinite(ox) || !std::isfinite(oy) || !std::isfinite(oz)) return;
    const double radius_sq = radius * radius;
    const double inv_cell = 1.0 / std::max(1e-6, table.spatial_cell_size);
    const auto min_x = std::floor(ox * inv_cell - radius * inv_cell);
    const auto max_x = std::floor(ox * inv_cell + radius * inv_cell);
    const auto min_z = std::floor(oz * inv_cell - radius * inv_cell);
    const auto max_z = std::floor(oz * inv_cell + radius * inv_cell);
    // Sorted CSR cells let us skip whole Z bands without changing traversal or
    // floating-point reduction order within the requested neighborhood.
    const auto first = std::lower_bound(table.spatial_cell_z.begin(),
                                        table.spatial_cell_z.end(), min_z);
    for (std::size_t cell = static_cast<std::size_t>(first - table.spatial_cell_z.begin());
         cell + 1 < table.spatial_offsets.size() && table.spatial_cell_z[cell] <= max_z;
         ++cell) {
        if (table.spatial_cell_x[cell] < min_x || table.spatial_cell_x[cell] > max_x) continue;
        for (std::uint32_t k = table.spatial_offsets[cell]; k < table.spatial_offsets[cell + 1]; ++k) {
            const auto row = table.spatial_rows[k];
            const double dx = positions[row].x - ox;
            const double dy = positions[row].y - oy;
            const double dz = positions[row].z - oz;
            const double distance_sq = dx * dx + dy * dy + dz * dz;
            if (distance_sq <= radius_sq) func(row, distance_sq);
        }
    }
}

template <typename Func>
void for_each_frame_creature_in_radius(const CreatureFrameTable& table,
                                       std::size_t observer_row,
                                       double radius, Func&& func) {
    if (observer_row >= table.size()) return;
    for_each_frame_creature_row_in_radius(table, table.query_position,
        table.query_position[observer_row], radius, [&](std::size_t row, double distance_sq) {
            if (row != observer_row) func(frame_candidate(table, row), distance_sq);
        });
}

}  // namespace evolution::sim
