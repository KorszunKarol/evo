#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/plant.h"

namespace evolution::sim {

class PlantSpatialIndex;

struct PlantQueryState {
    double radius{0.0};
    double energy{0.0};
    double max_energy{0.0};
    std::uint8_t species_id{0};
    bool alive{false};
    double fruit_energy{0.0};  ///< Fruit part of energy (PlantTraitsComponent); 0 without genetics.
};

struct PlantFrameTable {
    std::vector<entt::entity> entity;
    std::vector<EntityStableId> stable_id;
    // Preserve scientific precision independently of the packed display columns.
    std::vector<Vec3> query_position;
    std::vector<PlantQueryState> query_state;
    std::vector<float> pos_x, pos_y, pos_z;
    std::vector<float> radius;
    std::vector<float> energy;
    std::vector<float> max_energy;
    std::vector<std::uint8_t> species_id;
    std::vector<std::uint32_t> patch_id;
    // Own tissue traits (immutable per plant, written on full rebuilds only); has_traits = 0
    // marks plants without genetics, which use their growth form's template.
    std::vector<PlantSpeciesTraits> traits;
    std::vector<std::uint8_t> has_traits;
    // Rows within each bounded cell retain legacy index traversal order.
    int spatial_dim_x{0};
    int spatial_dim_z{0};
    double spatial_inverse_cell_size{0.0};
    std::vector<std::uint32_t> spatial_offsets;
    std::vector<std::uint32_t> spatial_rows;
    std::vector<std::uint32_t> row_by_entity_index;
    // Rebuild cache, kept across clear_keep_capacity: the view-order (stable id, entity)
    // sequence and its sorted order. The sequence only changes when plants come or go.
    std::vector<std::pair<EntityStableId, entt::entity>> keyed_view_order;
    std::vector<entt::entity> sorted_entities;

    void clear_keep_capacity();
    [[nodiscard]] std::size_t size() const noexcept { return entity.size(); }
};

void rebuild_plant_frame_table(entt::registry& registry, PlantFrameTable& table,
                               const PlantSpatialIndex* index = nullptr);

}  // namespace evolution::sim
