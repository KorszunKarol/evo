#include "evolution/sim/hot/plant_frame_table.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/plant.h"

#include <algorithm>
#include <limits>

#include "evolution/sim/environment/environment.h"

namespace evolution::sim {

void PlantFrameTable::clear_keep_capacity() {
    entity.clear();
    stable_id.clear();
    query_position.clear(); query_state.clear();
    pos_x.clear(); pos_y.clear(); pos_z.clear();
    radius.clear(); energy.clear(); max_energy.clear();
    species_id.clear(); patch_id.clear();
    traits.clear(); has_traits.clear();
    spatial_dim_x = 0; spatial_dim_z = 0; spatial_inverse_cell_size = 0.0;
    spatial_offsets.clear(); spatial_rows.clear(); row_by_entity_index.clear();
}

namespace {

// Same plants in the same rows: when no plant moved or changed alive state, the spatial rows
// and row map are still valid, so only the per-tick values are rewritten. Returns false (and
// the caller rebuilds everything) as soon as a position or alive flag differs.
[[nodiscard]] bool refresh_dynamic_rows(entt::registry& registry, PlantFrameTable& table) {
    const auto& transforms = registry.storage<TransformComponent>();
    const auto& plants = registry.storage<PlantComponent>();
    const auto& own_traits = registry.storage<PlantTraitsComponent>();
    for (std::size_t row = 0; row < table.size(); ++row) {
        const entt::entity entity = table.entity[row];
        const auto& position = transforms.get(entity).position;
        const auto& plant = plants.get(entity);
        const auto& cached = table.query_position[row];
        if (position.x != cached.x || position.y != cached.y || position.z != cached.z ||
            plant.alive != table.query_state[row].alive) {
            return false;
        }
        table.query_state[row] = PlantQueryState{
            plant.radius, plant.energy, plant.max_energy, plant.species_id, plant.alive,
            own_traits.contains(entity) ? own_traits.get(entity).fruit_energy : 0.0};
        table.radius[row] = static_cast<float>(plant.radius);
        table.energy[row] = static_cast<float>(plant.energy);
        table.max_energy[row] = static_cast<float>(plant.max_energy);
        table.species_id[row] = plant.species_id;
        table.patch_id[row] = plant.patch_id;
    }
    return true;
}

}  // namespace

void rebuild_plant_frame_table(entt::registry& registry, PlantFrameTable& table,
                               const PlantSpatialIndex* index) {
    auto view = registry.view<TransformComponent, PlantComponent>();
    const auto& stable_ids = registry.storage<EntityStableIdComponent>();
    thread_local std::vector<std::pair<EntityStableId, entt::entity>> keyed;
    keyed.clear();
    keyed.reserve(view.size_hint());
    for (auto entity : view) {
        const EntityStableId key = stable_ids.contains(entity)
                                       ? stable_ids.get(entity).id
                                       : static_cast<EntityStableId>(entt::to_integral(entity));
        keyed.emplace_back(key, entity);
    }
    if (keyed == table.keyed_view_order && !keyed.empty() && table.size() == keyed.size() &&
        refresh_dynamic_rows(registry, table)) {
        return;
    }
    table.clear_keep_capacity();
    // Rows are in ascending stable id (ties keep view order). Re-sort only when the keyed view
    // sequence changed since the last rebuild, i.e. a plant was added or removed.
    if (keyed != table.keyed_view_order) {
        table.keyed_view_order = keyed;
        std::stable_sort(keyed.begin(), keyed.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        table.sorted_entities.clear();
        for (const auto& [key, entity] : keyed) {
            table.sorted_entities.push_back(entity);
        }
    }
    table.entity.assign(table.sorted_entities.begin(), table.sorted_entities.end());

    const auto reserve = table.entity.size();
    table.stable_id.reserve(reserve);
    table.query_position.reserve(reserve); table.query_state.reserve(reserve);
    table.pos_x.reserve(reserve); table.pos_y.reserve(reserve); table.pos_z.reserve(reserve);
    table.radius.reserve(reserve); table.energy.reserve(reserve); table.max_energy.reserve(reserve);
    table.species_id.reserve(reserve); table.patch_id.reserve(reserve);
    table.traits.reserve(reserve); table.has_traits.reserve(reserve);
    const auto& own_traits = registry.storage<PlantTraitsComponent>();
    table.row_by_entity_index.assign(registry.storage<entt::entity>().size(),
                                     std::numeric_limits<std::uint32_t>::max());
    for (auto entity : table.entity) {
        const auto entity_index = static_cast<std::size_t>(entt::to_entity(entity));
        if (entity_index >= table.row_by_entity_index.size()) {
            table.row_by_entity_index.resize(entity_index + 1,
                                             std::numeric_limits<std::uint32_t>::max());
        }
        table.row_by_entity_index[entity_index] = static_cast<std::uint32_t>(table.query_state.size());
        const auto& transform = registry.get<TransformComponent>(entity);
        const auto& plant = registry.get<PlantComponent>(entity);
        const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
        table.stable_id.push_back(stable != nullptr ? stable->id : static_cast<EntityStableId>(entt::to_integral(entity)));
        table.query_position.push_back(transform.position);
        const PlantTraitsComponent* own = own_traits.contains(entity) ? &own_traits.get(entity) : nullptr;
        table.query_state.push_back(PlantQueryState{
            plant.radius, plant.energy, plant.max_energy, plant.species_id, plant.alive,
            own != nullptr ? own->fruit_energy : 0.0});
        // Plants still carrying their form's template use the shared species path.
        const bool own_values = own != nullptr && !own->matches_form;
        table.traits.push_back(own_values ? own->ecology : PlantSpeciesTraits{});
        table.has_traits.push_back(own_values ? 1U : 0U);
        table.pos_x.push_back(static_cast<float>(transform.position.x));
        table.pos_y.push_back(static_cast<float>(transform.position.y));
        table.pos_z.push_back(static_cast<float>(transform.position.z));
        table.radius.push_back(static_cast<float>(plant.radius));
        table.energy.push_back(static_cast<float>(plant.energy));
        table.max_energy.push_back(static_cast<float>(plant.max_energy));
        table.species_id.push_back(plant.species_id);
        table.patch_id.push_back(plant.patch_id);
    }
    if (index != nullptr) index->copy_grid_to_frame(table);
}

void PlantSpatialIndex::copy_grid_to_frame(PlantFrameTable& table) const {
    table.spatial_dim_x = grid_dim_x_;
    table.spatial_dim_z = grid_dim_z_;
    table.spatial_inverse_cell_size = inv_cell_size_;
    table.spatial_offsets.clear();
    table.spatial_rows.clear();
    table.spatial_offsets.reserve(grid_.size() + 1);
    table.spatial_rows.reserve(table.size());
    table.spatial_offsets.push_back(0);
    for (const auto& cell : grid_) {
        for (const auto entity : cell) {
            const auto id = static_cast<std::size_t>(entt::to_entity(entity));
            if (id >= table.row_by_entity_index.size()) continue;
            const auto row = table.row_by_entity_index[id];
            if (row < table.size() && table.entity[row] == entity && table.query_state[row].alive) {
                table.spatial_rows.push_back(row);
            }
        }
        table.spatial_offsets.push_back(static_cast<std::uint32_t>(table.spatial_rows.size()));
    }
}

}  // namespace evolution::sim
