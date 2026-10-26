#pragma once

#include <limits>

#include "evolution/sim/hot/creature_frame_query.h"

namespace evolution::sim {

// Phase-local values over the published CSR. The table and index must remain
// unchanged until all queries finish. No authoritative state persists here.
struct CreaturePhaseQueries {
    const CreatureFrameTable* table{nullptr};
    std::vector<Vec3> positions;
    std::vector<CreatureQueryState> states;
    // Standalone worlds may rebuild an index without publishing a frame table.
    CreatureFrameTable fallback;

    void refresh(entt::registry& registry, const CreatureSpatialIndex* index,
                 const CreatureFrameTable* published);

    template <typename Func>
    void for_each(const Vec3& origin, entt::entity subject, double radius, Func&& func) const {
        if (table == nullptr) return;
        for_each_frame_creature_row_in_radius(*table, positions, origin, radius,
            [&](std::size_t row, double distance_sq) {
                const auto entity = table->entity[row];
                if (entity != subject) func(row, entity, distance_sq);
            });
    }
};

} // namespace evolution::sim
