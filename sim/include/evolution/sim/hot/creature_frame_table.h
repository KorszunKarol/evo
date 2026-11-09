#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/genetics/genome_types.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"

namespace evolution::sim {

class CreatureSpatialIndex;

// Exact scientific values for neighborhood kernels. Packed legacy columns
// remain available to consumers whose established arithmetic uses floats.
struct CreatureQueryState {
    double energy{0.0};
    double max_energy{0.0};
    std::uint64_t readiness_tick{0};
    bool carnivore{false};
    bool mate_signal_ready{false};
    bool has_ecology{false};
    EcologicalTraitComponent ecology{};
};

struct CreatureFrameTable {
    std::vector<entt::entity> entity;
    std::vector<EntityStableId> stable_id;
    std::vector<float> pos_x, pos_y, pos_z;
    // Scientific queries retain ECS precision; packed floats serve existing consumers.
    std::vector<Vec3> query_position;
    std::vector<CreatureQueryState> query_state;
    std::vector<float> vel_x, vel_y, vel_z;
    std::vector<float> heading_x, heading_z;
    std::vector<float> energy, max_energy, age;
    std::vector<float> radius, inverse_mass;
    std::vector<float> vision_range, fov_degrees;
    std::vector<genetics::GenomeId> genome_id;
    std::vector<std::uint8_t> brain_type;
    std::vector<std::uint8_t> diet;
    std::vector<float> sensory_acuity, niche_width, resource_specialization;
    std::vector<std::uint8_t> reproduction_ready, mate_signal_ready;
    std::vector<std::uint8_t> vision_bucket;
    std::vector<std::uint8_t> brain_bucket;
    // CSR spatial index over stable row indices; cells are sorted (z, x).
    const CreatureSpatialIndex* spatial_source{nullptr};
    std::uint64_t spatial_revision{0};
    double spatial_cell_size{4.0};
    std::vector<std::int32_t> spatial_cell_x, spatial_cell_z;
    std::vector<std::uint32_t> spatial_offsets;
    std::vector<std::uint32_t> spatial_rows;
    std::vector<std::uint32_t> row_by_entity_index;

    void clear_keep_capacity();
    [[nodiscard]] std::size_t size() const noexcept { return entity.size(); }
};

void rebuild_creature_frame_table(entt::registry& registry,
                                  CreatureFrameTable& table,
                                  std::uint32_t vision_interval_ticks,
                                  std::uint32_t brain_interval_ticks,
                                  const CreatureSpatialIndex* index = nullptr);

}  // namespace evolution::sim
