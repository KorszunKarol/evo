#pragma once

#include <cstdint>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/components.h"

namespace evolution::sim {

struct PlantFrameTable {
    std::vector<entt::entity> entity;
    std::vector<EntityStableId> stable_id;
    std::vector<float> pos_x, pos_y, pos_z;
    std::vector<float> radius;
    std::vector<float> energy;
    std::vector<float> max_energy;
    std::vector<std::uint8_t> species_id;
    std::vector<std::uint32_t> patch_id;

    void clear_keep_capacity();
    [[nodiscard]] std::size_t size() const noexcept { return entity.size(); }
};

void rebuild_plant_frame_table(entt::registry& registry, PlantFrameTable& table);

}  // namespace evolution::sim
