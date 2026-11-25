#include "evolution/sim/game_trail_system.h"

#include <algorithm>
#include <cmath>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/biomechanics_v2.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/state_digest.h"

namespace evolution::sim {

namespace {

/// Distance from the body origin down to its lowest support point (as MotorSystem measures it).
[[nodiscard]] double trail_support_clearance(const ColliderComponent& collider) noexcept {
    double half_height = collider.sphere.radius;
    if (collider.type == ShapeType::Aabb) {
        half_height = collider.aabb.half_extents.y;
    } else if (collider.type == ShapeType::CapsuleY) {
        half_height = collider.capsule.half_height + collider.capsule.radius;
    }
    return half_height - collider.offset.y;
}

/// MotorSystem's ground contact tolerance and minimum swimming depth.
constexpr double kTrailGroundContactTolerance = 0.25;
constexpr double kTrailMinimumSwimDepth = 0.20;

}  // namespace

GameTrailSystem::GameTrailSystem(const CompactionConfig& config, double world_width_m, double world_depth_m,
                                 double fixed_dt)
    : fixed_dt_(fixed_dt) {
    const double cell = config.cell_m > 0.0 ? config.cell_m : 1.0;
    grid_.reset(static_cast<int>(std::ceil(world_width_m / cell)), static_cast<int>(std::ceil(world_depth_m / cell)),
                config, fixed_dt_);
}

void GameTrailSystem::publish(entt::registry& registry) const {
    registry.ctx().insert_or_assign(CompactionGridView{&grid_});
}

void GameTrailSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    const auto* terrain = context.world().terrain();
    const auto* water = context.world().water_map();
    // Physics caps planar speed, so only a teleport or a placement moves a body further in a tick.
    const double max_step = 2.0 * kMaximumPlanarSpeed * fixed_dt_;
    const double reference_mass = grid_.config().reference_mass_kg;

    walkers_.clear();
    if (const auto* table = context.world().creature_frame_table(); table != nullptr && !table->entity.empty()) {
        // Rows are already in ascending stable id.
        for (const entt::entity entity : table->entity) {
            if (!registry.valid(entity)) continue;
            if (const auto* stable = registry.try_get<EntityStableIdComponent>(entity)) {
                walkers_.emplace_back(stable->id, entity);
            }
        }
    } else {
        for (auto [entity, stable] : registry.view<EntityStableIdComponent>().each()) {
            walkers_.emplace_back(stable.id, entity);
        }
        std::sort(walkers_.begin(), walkers_.end());
    }

    current_.clear();
    std::size_t prev = 0;
    for (const auto& [id, entity] : walkers_) {
        const auto* transform = registry.try_get<TransformComponent>(entity);
        const auto* kinematics = registry.try_get<KinematicsComponent>(entity);
        if (transform == nullptr || kinematics == nullptr) continue;
        const Vec3& position = transform->position;
        const auto* collider = registry.try_get<ColliderComponent>(entity);
        const auto* traits = registry.try_get<LocomotionTraitsComponent>(entity);
        const double clearance = collider != nullptr ? trail_support_clearance(*collider) : 0.0;
        const double ground_y = terrain != nullptr ? terrain->height(position.x, position.z) : 0.0;
        const double wading_depth = traits != nullptr ? traits->wading_depth : LocomotionTraitsComponent{}.wading_depth;
        const bool grounded = position.y - clearance - ground_y <= kTrailGroundContactTolerance;
        const bool swimming =
            water != nullptr && water->depth(position.x, position.z) > std::max(kTrailMinimumSwimDepth, wading_depth);
        const bool on_ground = grounded && !swimming;
        current_.push_back(Footing{id, position, on_ground});

        // The step loads only if it began and ended on dry ground; a newborn's first tick lays nothing.
        while (prev < previous_.size() && previous_[prev].id < id) ++prev;
        if (prev >= previous_.size() || previous_[prev].id != id) continue;
        const Footing& start = previous_[prev];
        if (!start.on_ground || !on_ground) continue;
        if (std::hypot(position.x - start.position.x, position.z - start.position.z) > max_step) continue;
        const auto* body = std::as_const(registry).try_get<BiomechanicsV2>(entity);
        const double mass = body != nullptr ? body->shape.kg :
            (kinematics->inverse_mass > 1e-8 ? 1.0 / kinematics->inverse_mass : 0.0);
        grid_.deposit_segment(start.position, position, mass / reference_mass);
    }
    previous_.swap(current_);
    grid_.commit_tick(context.tick_count());
}

StateDigestCoverage GameTrailSystem::append_state_digest(StateDigestBuilder& digest) const {
    digest.fields(fixed_dt_);
    grid_.append_state_digest(digest);
    digest.add(static_cast<std::uint64_t>(previous_.size()));
    for (const Footing& footing : previous_) {
        digest.fields(footing.id, footing.position.x, footing.position.y, footing.position.z, footing.on_ground);
    }
    return StateDigestCoverage::Covered;
}

}  // namespace evolution::sim
