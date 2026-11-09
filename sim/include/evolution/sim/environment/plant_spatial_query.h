#pragma once

#include "evolution/sim/components/plant.h"
#include "evolution/sim/environment/environment.h"

template <typename Func>
void evolution::sim::PlantSpatialIndex::for_each_in_radius(entt::registry& registry,
                                                           const Vec3& position,
                                                           double radius,
                                                           Func&& func) const {
    if (grid_size_ == 0 || !std::isfinite(position.x) || !std::isfinite(position.z) ||
        !std::isfinite(radius) || radius < 0.0) {
        return;
    }
    const double radius_sq = radius * radius;
    const int min_ix = std::max(0,
                                static_cast<int>(std::floor(position.x * inv_cell_size_ -
                                                            radius * inv_cell_size_)));
    const int max_ix = std::min(grid_dim_x_ - 1,
                                static_cast<int>(std::floor(position.x * inv_cell_size_ +
                                                            radius * inv_cell_size_)));
    const int min_iz = std::max(0,
                                static_cast<int>(std::floor(position.z * inv_cell_size_ -
                                                            radius * inv_cell_size_)));
    const int max_iz = std::min(grid_dim_z_ - 1,
                                static_cast<int>(std::floor(position.z * inv_cell_size_ +
                                                            radius * inv_cell_size_)));
    if (min_ix > max_ix || min_iz > max_iz) {
        return;
    }

    for (int iz = min_iz; iz <= max_iz; ++iz) {
        for (int ix = min_ix; ix <= max_ix; ++ix) {
            const std::size_t idx = flat_index(ix, iz);
            const auto& cell = grid_[idx];
            if (cell.empty()) {
                continue;
            }
            for (const entt::entity entity : cell) {
                const auto* transform = registry.try_get<TransformComponent>(entity);
                const auto* plant = registry.try_get<struct PlantComponent>(entity);
                if (transform == nullptr || plant == nullptr || !plant->alive) {
                    continue;
                }
                const Vec3 delta = transform->position - position;
                const double dist_sq = delta.x * delta.x + delta.z * delta.z;
                if (dist_sq <= radius_sq) {
                    func(entity, dist_sq);
                }
            }
        }
    }
}

template <typename Func>
void evolution::sim::PlantSpatialIndex::for_each_entity_in_radius(
    entt::registry& registry, const Vec3& position, double radius, Func&& func) const {
    if (grid_size_ == 0 || !std::isfinite(position.x) || !std::isfinite(position.z) ||
        !std::isfinite(radius) || radius < 0.0) return;
    const double radius_sq = radius * radius;
    const int min_ix = std::max(0, static_cast<int>(std::floor(position.x * inv_cell_size_ - radius * inv_cell_size_)));
    const int max_ix = std::min(grid_dim_x_ - 1, static_cast<int>(std::floor(position.x * inv_cell_size_ + radius * inv_cell_size_)));
    const int min_iz = std::max(0, static_cast<int>(std::floor(position.z * inv_cell_size_ - radius * inv_cell_size_)));
    const int max_iz = std::min(grid_dim_z_ - 1, static_cast<int>(std::floor(position.z * inv_cell_size_ + radius * inv_cell_size_)));
    for (int iz = min_iz; iz <= max_iz; ++iz) for (int ix = min_ix; ix <= max_ix; ++ix) {
        for (const entt::entity entity : grid_[flat_index(ix, iz)]) {
            const auto entity_index = static_cast<std::size_t>(entt::to_entity(entity));
            if (entity_index >= positions_by_index_.size() || !position_valid_[entity_index]) continue;
            const Vec3 delta = positions_by_index_[entity_index] - position;
            const double dist_sq = delta.x * delta.x + delta.z * delta.z;
            if (dist_sq <= radius_sq) func(entity, dist_sq);
        }
    }
}
