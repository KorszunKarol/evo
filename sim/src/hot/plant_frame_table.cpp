#include "evolution/sim/hot/plant_frame_table.h"

#include <algorithm>

namespace evolution::sim {

void PlantFrameTable::clear_keep_capacity() {
    entity.clear();
    stable_id.clear();
    pos_x.clear(); pos_y.clear(); pos_z.clear();
    radius.clear(); energy.clear(); max_energy.clear();
    species_id.clear(); patch_id.clear();
}

void rebuild_plant_frame_table(entt::registry& registry, PlantFrameTable& table) {
    table.clear_keep_capacity();
    auto view = registry.view<TransformComponent, PlantComponent>();
    table.entity.reserve(view.size_hint());
    for (auto entity : view) {
        table.entity.push_back(entity);
    }
    std::stable_sort(table.entity.begin(), table.entity.end(), [&](entt::entity a, entt::entity b) {
        const auto* sid_a = registry.try_get<EntityStableIdComponent>(a);
        const auto* sid_b = registry.try_get<EntityStableIdComponent>(b);
        const EntityStableId id_a = sid_a != nullptr ? sid_a->id : static_cast<EntityStableId>(entt::to_integral(a));
        const EntityStableId id_b = sid_b != nullptr ? sid_b->id : static_cast<EntityStableId>(entt::to_integral(b));
        return id_a < id_b;
    });

    const auto reserve = table.entity.size();
    table.stable_id.reserve(reserve);
    table.pos_x.reserve(reserve); table.pos_y.reserve(reserve); table.pos_z.reserve(reserve);
    table.radius.reserve(reserve); table.energy.reserve(reserve); table.max_energy.reserve(reserve);
    table.species_id.reserve(reserve); table.patch_id.reserve(reserve);
    for (auto entity : table.entity) {
        const auto& transform = registry.get<TransformComponent>(entity);
        const auto& plant = registry.get<PlantComponent>(entity);
        const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
        table.stable_id.push_back(stable != nullptr ? stable->id : static_cast<EntityStableId>(entt::to_integral(entity)));
        table.pos_x.push_back(static_cast<float>(transform.position.x));
        table.pos_y.push_back(static_cast<float>(transform.position.y));
        table.pos_z.push_back(static_cast<float>(transform.position.z));
        table.radius.push_back(static_cast<float>(plant.radius));
        table.energy.push_back(static_cast<float>(plant.energy));
        table.max_energy.push_back(static_cast<float>(plant.max_energy));
        table.species_id.push_back(plant.species_id);
        table.patch_id.push_back(plant.patch_id);
    }
}

}  // namespace evolution::sim
