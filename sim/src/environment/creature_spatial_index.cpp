#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"

#include <algorithm>

namespace evolution::sim {

CreatureSpatialIndex::CreatureSpatialIndex(double cell_size) noexcept
    : cell_size_(std::max(cell_size, 0.1)),
      inv_cell_size_(1.0 / cell_size_) {}

void CreatureSpatialIndex::clear() noexcept {
    ++revision_;
    grid_.clear();
    min_ix_ = 0;
    max_ix_ = -1;
    min_iz_ = 0;
    max_iz_ = -1;
}

void CreatureSpatialIndex::rebuild(entt::registry& registry, bool include_depleted) {
    clear();
    auto view = registry.view<TransformComponent, MetabolismComponent>();
    for (auto entity : view) {
        const auto& metabolism = view.get<MetabolismComponent>(entity);
        if (!include_depleted && metabolism.energy <= 0.0) {
            continue;
        }
        const auto& transform = view.get<TransformComponent>(entity);
        insert(entity, transform.position);
    }
}

void CreatureSpatialIndex::insert(entt::entity entity, const Vec3& position) {
    if (!std::isfinite(position.x) || !std::isfinite(position.z)) {
        return;
    }
    const int ix = static_cast<int>(std::floor(position.x * inv_cell_size_));
    const int iz = static_cast<int>(std::floor(position.z * inv_cell_size_));
    if (grid_.empty()) {
        min_ix_ = max_ix_ = ix;
        min_iz_ = max_iz_ = iz;
    } else {
        min_ix_ = std::min(min_ix_, ix);
        max_ix_ = std::max(max_ix_, ix);
        min_iz_ = std::min(min_iz_, iz);
        max_iz_ = std::max(max_iz_, iz);
    }
    const CellKey key{ix, iz};
    grid_[key].push_back(entity);
}

}  // namespace evolution::sim
