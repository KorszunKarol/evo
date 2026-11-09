#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/hot/creature_phase_queries.h"

#include <algorithm>
#include <map>
#include <limits>
#include <utility>
#include <unordered_map>

#include "evolution/sim/environment/creature_spatial_index.h"

namespace evolution::sim {

void CreatureFrameTable::clear_keep_capacity() {
    spatial_source = nullptr;
    spatial_revision = 0;
    entity.clear();
    query_position.clear();
    query_state.clear();
    stable_id.clear();
    pos_x.clear(); pos_y.clear(); pos_z.clear();
    vel_x.clear(); vel_y.clear(); vel_z.clear();
    heading_x.clear(); heading_z.clear();
    energy.clear(); max_energy.clear(); age.clear();
    radius.clear(); inverse_mass.clear();
    vision_range.clear(); fov_degrees.clear();
    genome_id.clear(); brain_type.clear(); diet.clear();
    sensory_acuity.clear(); niche_width.clear(); resource_specialization.clear();
    reproduction_ready.clear(); mate_signal_ready.clear();
    vision_bucket.clear(); brain_bucket.clear();
    spatial_cell_x.clear(); spatial_cell_z.clear();
    spatial_offsets.clear(); spatial_rows.clear();
    row_by_entity_index.clear();
}

void rebuild_creature_frame_table(entt::registry& registry,
                                  CreatureFrameTable& table,
                                  std::uint32_t vision_interval_ticks,
                                  std::uint32_t brain_interval_ticks,
                                  const CreatureSpatialIndex* index) {
    table.clear_keep_capacity();
    auto view = registry.view<TransformComponent, MetabolismComponent>();
    table.entity.reserve(view.size_hint());

    // Snapshot sort keys once: comparison must not repeatedly probe sparse ECS
    // storage. Stable sorting retains registry order for duplicate IDs.
    std::vector<std::pair<EntityStableId, entt::entity>> ordered;
    ordered.reserve(view.size_hint());
    for (auto entity : view) {
        const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
        ordered.emplace_back(stable != nullptr ? stable->id
                             : static_cast<EntityStableId>(entt::to_integral(entity)), entity);
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
        return a.first < b.first;
    });
    for (const auto& [id, entity] : ordered) {
        table.entity.push_back(entity);
    }

    const auto reserve = table.entity.size();
    table.stable_id.reserve(reserve);
    table.query_position.reserve(reserve);
    table.query_state.reserve(reserve);
    table.pos_x.reserve(reserve); table.pos_y.reserve(reserve); table.pos_z.reserve(reserve);
    table.vel_x.reserve(reserve); table.vel_y.reserve(reserve); table.vel_z.reserve(reserve);
    table.heading_x.reserve(reserve); table.heading_z.reserve(reserve);
    table.energy.reserve(reserve); table.max_energy.reserve(reserve); table.age.reserve(reserve);
    table.radius.reserve(reserve); table.inverse_mass.reserve(reserve);
    table.vision_range.reserve(reserve); table.fov_degrees.reserve(reserve);
    table.genome_id.reserve(reserve); table.brain_type.reserve(reserve); table.diet.reserve(reserve);
    table.sensory_acuity.reserve(reserve); table.niche_width.reserve(reserve); table.resource_specialization.reserve(reserve);
    table.reproduction_ready.reserve(reserve); table.mate_signal_ready.reserve(reserve);
    table.vision_bucket.reserve(reserve); table.brain_bucket.reserve(reserve);

    const std::uint32_t vision_mod = std::max<std::uint32_t>(1, vision_interval_ticks);
    const std::uint32_t brain_mod = std::max<std::uint32_t>(1, brain_interval_ticks);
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
        const auto& metabolism = registry.get<MetabolismComponent>(entity);
        const auto* genome = registry.try_get<GenomeHandleComponent>(entity);
        const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
        const auto* kinematics = registry.try_get<KinematicsComponent>(entity);
        const auto* heading = registry.try_get<HeadingComponent>(entity);
        const auto* collider = registry.try_get<ColliderComponent>(entity);
        const auto* vision = registry.try_get<VisionComponent>(entity);
        const auto* brain = registry.try_get<BrainComponent>(entity);
        const auto* diet = registry.try_get<DietComponent>(entity);
        const auto* ecology = registry.try_get<EcologicalTraitComponent>(entity);
        const auto* readiness = registry.try_get<ReproductionReadinessComponent>(entity);
        const EntityStableId id = stable != nullptr ? stable->id : static_cast<EntityStableId>(entt::to_integral(entity));

        table.stable_id.push_back(id);
        table.query_position.push_back(transform.position);
        table.query_state.push_back(CreatureQueryState{
            .energy = metabolism.energy,
            .max_energy = metabolism.max_energy,
            .readiness_tick = readiness != nullptr ? readiness->evaluation_tick : 0,
            .carnivore = registry.all_of<CarnivoreTag>(entity) ||
                (diet != nullptr && diet->type == DietType::Carnivore),
            .mate_signal_ready = readiness != nullptr && readiness->mate_signal_ready,
            .has_ecology = ecology != nullptr,
            .ecology = ecology != nullptr ? *ecology : EcologicalTraitComponent{},
        });
        table.pos_x.push_back(static_cast<float>(transform.position.x));
        table.pos_y.push_back(static_cast<float>(transform.position.y));
        table.pos_z.push_back(static_cast<float>(transform.position.z));
        table.vel_x.push_back(kinematics != nullptr ? static_cast<float>(kinematics->linear_velocity.x) : 0.0F);
        table.vel_y.push_back(kinematics != nullptr ? static_cast<float>(kinematics->linear_velocity.y) : 0.0F);
        table.vel_z.push_back(kinematics != nullptr ? static_cast<float>(kinematics->linear_velocity.z) : 0.0F);
        table.heading_x.push_back(heading != nullptr ? static_cast<float>(heading->forward.x) : 1.0F);
        table.heading_z.push_back(heading != nullptr ? static_cast<float>(heading->forward.z) : 0.0F);
        table.energy.push_back(static_cast<float>(metabolism.energy));
        table.max_energy.push_back(static_cast<float>(metabolism.max_energy));
        table.age.push_back(static_cast<float>(metabolism.age));
        float radius = 0.5F;
        if (collider != nullptr) {
            switch (collider->type) {
            case ShapeType::Sphere:
                radius = static_cast<float>(collider->sphere.radius);
                break;
            case ShapeType::CapsuleY:
                radius = static_cast<float>(collider->capsule.radius);
                break;
            case ShapeType::Aabb:
                radius = static_cast<float>(std::max(collider->aabb.half_extents.x, collider->aabb.half_extents.z));
                break;
            }
        }
        table.radius.push_back(radius);
        table.inverse_mass.push_back(kinematics != nullptr ? static_cast<float>(kinematics->inverse_mass) : 1.0F);
        table.vision_range.push_back(vision != nullptr ? static_cast<float>(vision->max_range) : 0.0F);
        table.fov_degrees.push_back(vision != nullptr ? static_cast<float>(vision->fov_degrees) : 0.0F);
        table.genome_id.push_back(genome != nullptr ? genome->id : genetics::GenomeId{});
        table.brain_type.push_back(brain != nullptr ? static_cast<std::uint8_t>(brain->kind) : 0U);
        table.diet.push_back(diet != nullptr ? static_cast<std::uint8_t>(diet->type)
                                             : static_cast<std::uint8_t>(DietType::Herbivore));
        table.sensory_acuity.push_back(ecology != nullptr ? static_cast<float>(ecology->sensory_acuity) : 1.0F);
        table.niche_width.push_back(ecology != nullptr ? static_cast<float>(ecology->niche_width) : 1.0F);
        table.resource_specialization.push_back(ecology != nullptr ? static_cast<float>(ecology->resource_specialization) : 0.0F);
        table.reproduction_ready.push_back(readiness != nullptr && readiness->ready ? 1U : 0U);
        table.mate_signal_ready.push_back(readiness != nullptr && readiness->mate_signal_ready ? 1U : 0U);
        table.vision_bucket.push_back(static_cast<std::uint8_t>(id % vision_mod));
        table.brain_bucket.push_back(static_cast<std::uint8_t>(id % brain_mod));
    }

    if (index != nullptr) {
        index->copy_grid_to_frame(table);
        return;
    }
    std::map<std::pair<std::int32_t, std::int32_t>, std::vector<std::uint32_t>> cells;
    constexpr float cell_size = 4.0F;
    table.spatial_cell_size = cell_size;
    std::unordered_map<entt::entity, std::uint32_t> row_by_entity;
    row_by_entity.reserve(table.size());
    for (std::uint32_t row = 0; row < table.size(); ++row) row_by_entity.emplace(table.entity[row], row);
    // Match the old grid's within-cell insertion order, including reduction order.
    for (const auto entity : registry.view<TransformComponent, MetabolismComponent>()) {
        if (registry.get<MetabolismComponent>(entity).energy <= 0.0) continue;
        const auto found = row_by_entity.find(entity);
        if (found == row_by_entity.end()) continue;
        const auto row = found->second;
        const double x = std::floor(table.query_position[row].x / cell_size);
        const double z = std::floor(table.query_position[row].z / cell_size);
        if (!std::isfinite(x) || !std::isfinite(z) || !std::isfinite(table.query_position[row].y) ||
            x < std::numeric_limits<std::int32_t>::min() ||
            x > std::numeric_limits<std::int32_t>::max() ||
            z < std::numeric_limits<std::int32_t>::min() ||
            z > std::numeric_limits<std::int32_t>::max()) continue;
        const auto cx = static_cast<std::int32_t>(x);
        const auto cz = static_cast<std::int32_t>(z);
        cells[{cz, cx}].push_back(row);
    }
    table.spatial_offsets.reserve(cells.size() + 1U);
    table.spatial_offsets.push_back(0U);
    for (const auto& [key, rows] : cells) {
        table.spatial_cell_z.push_back(key.first);
        table.spatial_cell_x.push_back(key.second);
        table.spatial_rows.insert(table.spatial_rows.end(), rows.begin(), rows.end());
        table.spatial_offsets.push_back(static_cast<std::uint32_t>(table.spatial_rows.size()));
    }
}

void CreatureSpatialIndex::copy_grid_to_frame(CreatureFrameTable& table) const {
    table.spatial_source = this;
    table.spatial_revision = revision_;
    table.spatial_cell_size = cell_size_;
    table.spatial_cell_x.clear(); table.spatial_cell_z.clear();
    table.spatial_offsets.clear(); table.spatial_rows.clear();
    using Cell = std::pair<const CellKey, std::vector<entt::entity>>;
    std::vector<const Cell*> ordered;
    ordered.reserve(grid_.size());
    for (const auto& cell : grid_) ordered.push_back(&cell);
    std::sort(ordered.begin(), ordered.end(), [](const Cell* a, const Cell* b) {
        return std::pair{a->first.iz, a->first.ix} < std::pair{b->first.iz, b->first.ix};
    });
    table.spatial_offsets.reserve(ordered.size() + 1);
    table.spatial_rows.reserve(table.size());
    table.spatial_offsets.push_back(0);
    for (const auto* cell : ordered) {
        table.spatial_cell_x.push_back(cell->first.ix);
        table.spatial_cell_z.push_back(cell->first.iz);
        for (const auto entity : cell->second) {
            const auto id = static_cast<std::size_t>(entt::to_entity(entity));
            if (id >= table.row_by_entity_index.size()) continue;
            const auto row = table.row_by_entity_index[id];
            if (row < table.size() && table.entity[row] == entity) {
                table.spatial_rows.push_back(row);
            }
        }
        table.spatial_offsets.push_back(static_cast<std::uint32_t>(table.spatial_rows.size()));
    }
}

}  // namespace evolution::sim


namespace evolution::sim {

void CreaturePhaseQueries::refresh(entt::registry& registry, const CreatureSpatialIndex* index,
                                   const CreatureFrameTable* published) {
    table = nullptr;
    if (index == nullptr) {
        positions.clear();
        states.clear();
        return;
    }
    if (published == nullptr || published->spatial_source != index ||
        published->spatial_revision != index->revision()) {
        rebuild_creature_frame_table(registry, fallback, 1, 1, index);
        published = &fallback;
    }
    table = published;
    positions.resize(table->size());
    states.resize(table->size());
    const double invalid = std::numeric_limits<double>::quiet_NaN();
    for (std::size_t row = 0; row < table->size(); ++row) {
        const auto entity = table->entity[row];
        const auto* transform = registry.valid(entity) ? registry.try_get<TransformComponent>(entity) : nullptr;
        if (transform == nullptr || !registry.all_of<MetabolismComponent>(entity)) {
            positions[row] = Vec3{invalid, invalid, invalid};
            states[row].has_ecology = false;
            continue;
        }
        positions[row] = transform->position;
        const auto* ecology = registry.try_get<EcologicalTraitComponent>(entity);
        states[row].has_ecology = ecology != nullptr;
        if (ecology != nullptr) states[row].ecology = *ecology;
    }
}

} // namespace evolution::sim
