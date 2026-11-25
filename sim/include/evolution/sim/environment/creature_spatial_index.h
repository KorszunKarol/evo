#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

struct CreatureFrameTable;

class CreatureSpatialIndex {
public:
    explicit CreatureSpatialIndex(double cell_size = 4.0) noexcept;

    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }
    void clear() noexcept;
    void rebuild(entt::registry& registry, bool include_depleted = false);
    void copy_grid_to_frame(CreatureFrameTable& table) const;

    template <typename Func>
    void for_each_in_radius(entt::registry& registry,
                            const Vec3& position,
                            double radius,
                            Func&& func, bool include_depleted = false) const;

    struct CellKey {
        int ix{0};
        int iz{0};

        [[nodiscard]] bool operator==(const CellKey& other) const noexcept {
            return ix == other.ix && iz == other.iz;
        }
    };

private:
    struct CellHasher {
        [[nodiscard]] std::size_t operator()(const CellKey& cell) const noexcept {
            const std::uint64_t x = static_cast<std::uint64_t>(cell.ix) * 73856093u;
            const std::uint64_t z = static_cast<std::uint64_t>(cell.iz) * 83492791u;
            return static_cast<std::size_t>(x ^ z);
        }
    };

    void insert(entt::entity entity, const Vec3& position);

    std::uint64_t revision_{1};
    double cell_size_{4.0};
    double inv_cell_size_{0.25};
    std::unordered_map<CellKey, std::vector<entt::entity>, CellHasher> grid_{};
    int min_ix_{0};
    int max_ix_{-1};
    int min_iz_{0};
    int max_iz_{-1};
};

}  // namespace evolution::sim

template <typename Func>
void evolution::sim::CreatureSpatialIndex::for_each_in_radius(entt::registry& registry,
                                                              const Vec3& position,
                                                              double radius,
                                                              Func&& func, bool include_depleted) const {
    if (grid_.empty() || !std::isfinite(position.x) || !std::isfinite(position.z) ||
        !std::isfinite(radius) || radius < 0.0 || max_ix_ < min_ix_ || max_iz_ < min_iz_) {
        return;
    }
    const double radius_sq = radius * radius;
    const int min_ix = std::max(min_ix_,
                                static_cast<int>(std::floor(position.x * inv_cell_size_ -
                                                            radius * inv_cell_size_)));
    const int max_ix = std::min(max_ix_,
                                static_cast<int>(std::floor(position.x * inv_cell_size_ +
                                                            radius * inv_cell_size_)));
    const int min_iz = std::max(min_iz_,
                                static_cast<int>(std::floor(position.z * inv_cell_size_ -
                                                            radius * inv_cell_size_)));
    const int max_iz = std::min(max_iz_,
                                static_cast<int>(std::floor(position.z * inv_cell_size_ +
                                                            radius * inv_cell_size_)));
    if (min_ix > max_ix || min_iz > max_iz) {
        return;
    }

    for (int iz = min_iz; iz <= max_iz; ++iz) {
        for (int ix = min_ix; ix <= max_ix; ++ix) {
            const CellKey key{ix, iz};
            const auto it = grid_.find(key);
            if (it == grid_.end()) {
                continue;
            }
            for (const entt::entity entity : it->second) {
                if (!registry.valid(entity)) {
                    continue;
                }
                const auto* transform = registry.try_get<TransformComponent>(entity);
                const auto* metabolism = registry.try_get<MetabolismComponent>(entity);
                if (transform == nullptr || metabolism == nullptr || (!include_depleted && metabolism->energy <= 0.0)) {
                    continue;
                }
                const Vec3 delta = transform->position - position;
                const double dist_sq = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
                if (dist_sq <= radius_sq) {
                    func(entity, dist_sq);
                }
            }
        }
    }
}
