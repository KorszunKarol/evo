#include "evolution/sim/physics/broad_phase.h"
#include "evolution/sim/components/physics.h"

#include <algorithm>
#include <cmath>

namespace evolution::sim {

namespace {

[[nodiscard]] CellKey make_cell_key(int ix, int iy, int iz) noexcept {
    return CellKey{ix, iy, iz};
}

[[nodiscard]] std::pair<int, int> range_for_axis(double min_value, double max_value, double inv_cell) noexcept {
    const int min_cell = static_cast<int>(std::floor(min_value * inv_cell));
    const int max_cell = static_cast<int>(std::floor(max_value * inv_cell));
    return {min_cell, max_cell};
}

[[nodiscard]] std::uint64_t make_pair_key(std::uint32_t a, std::uint32_t b) noexcept {
    const std::uint64_t min_id = std::min<std::uint32_t>(a, b);
    const std::uint64_t max_id = std::max<std::uint32_t>(a, b);
    return (min_id << 32ULL) | max_id;
}

}  // namespace

SpatialHash::SpatialHash(double cell_size) noexcept
    : cell_size_(std::max(0.1, cell_size)), inv_cell_size_(1.0 / std::max(0.1, cell_size)) {}

void SpatialHash::clear() {
    cells_.clear();
}

void SpatialHash::insert(std::uint32_t body_index, const WorldAabb& bounds) {
    const auto [min_x, max_x] = range_for_axis(bounds.min.x, bounds.max.x, inv_cell_size_);
    const auto [min_y, max_y] = range_for_axis(bounds.min.y, bounds.max.y, inv_cell_size_);
    const auto [min_z, max_z] = range_for_axis(bounds.min.z, bounds.max.z, inv_cell_size_);

    for (int ix = min_x; ix <= max_x; ++ix) {
        for (int iy = min_y; iy <= max_y; ++iy) {
            for (int iz = min_z; iz <= max_z; ++iz) {
                cells_[make_cell_key(ix, iy, iz)].push_back(body_index);
            }
        }
    }
}

void SpatialHash::finalize() {
    for (auto& [key, occupants] : cells_) {
        std::sort(occupants.begin(), occupants.end());
        occupants.erase(std::unique(occupants.begin(), occupants.end()), occupants.end());
    }
}

void SpatialHash::build_candidate_pair_keys(std::vector<std::uint64_t>& out_pair_keys) const {
    for (const auto& [key, occupants] : cells_) {
        const std::size_t count = occupants.size();
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t j = i + 1; j < count; ++j) {
                out_pair_keys.push_back(make_pair_key(occupants[i], occupants[j]));
            }
        }
    }

    std::sort(out_pair_keys.begin(), out_pair_keys.end());
    out_pair_keys.erase(std::unique(out_pair_keys.begin(), out_pair_keys.end()), out_pair_keys.end());
}

WorldAabb compute_world_aabb(const ColliderComponent& collider, const Vec3& position) {
    const Vec3 center = position + collider.offset;
    switch (collider.type) {
        case ShapeType::Sphere: {
            const double r = collider.sphere.radius;
            return WorldAabb{center - Vec3{r, r, r}, center + Vec3{r, r, r}};
        }
        case ShapeType::Aabb: {
            const Vec3 he = collider.aabb.half_extents;
            return WorldAabb{center - he, center + he};
        }
        case ShapeType::CapsuleY: {
            const double r = collider.capsule.radius;
            const double h = collider.capsule.half_height;
            const Vec3 extents{r, h + r, r};
            return WorldAabb{center - extents, center + extents};
        }
        default:
            return WorldAabb{center, center};
    }
}

}  // namespace evolution::sim

