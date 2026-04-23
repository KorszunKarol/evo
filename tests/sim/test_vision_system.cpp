#include <gtest/gtest.h>

#include "evolution/sim/components.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"

using namespace evolution::sim;

namespace {

entt::entity make_creature(entt::registry& registry, const Vec3& pos, bool carnivore) {
    const entt::entity e = registry.create();
    registry.emplace<TransformComponent>(e, TransformComponent{pos});
    registry.emplace<KinematicsComponent>(e, KinematicsComponent{});
    registry.emplace<MetabolismComponent>(e, MetabolismComponent{});
    registry.emplace<VisionComponent>(e, VisionComponent{.fov_degrees = 120.0, .num_rays = 8, .max_range = 15.0, .eye_height_offset = 0.3});
    registry.emplace<HeadingComponent>(e, HeadingComponent{.forward = Vec3{1.0, 0.0, 0.0}});
    registry.emplace<DietComponent>(e, DietComponent{carnivore ? DietType::Carnivore : DietType::Herbivore});
    if (carnivore) {
        registry.emplace<CarnivoreTag>(e);
    } else {
        registry.emplace<HerbivoreTag>(e);
    }
    return e;
}

void refresh_derived_state(entt::registry& registry, SimulationWorld* world = nullptr) {
    DerivedStateRefreshSystem refresh;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, world);
    refresh.tick(context);
}

}  // namespace

TEST(VisionSystem, DetectsPlantInFrontRay) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    const entt::entity observer = make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);

    const entt::entity plant = registry.create();
    registry.emplace<TransformComponent>(plant, TransformComponent{Vec3{4.0, 0.0, 0.0}});
    registry.emplace<PlantComponent>(plant, PlantComponent{.energy = 10.0, .max_energy = 20.0, .radius = 0.5, .alive = true});

    refresh_derived_state(registry, &world);

    VisionSystem system;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
    system.tick(context);

    const auto* snap = context.perception().try_get(observer);
    ASSERT_NE(snap, nullptr);
    ASSERT_EQ(snap->active_ray_count, 8u);

    bool saw_plant = false;
    for (std::size_t i = 0; i < snap->active_ray_count; ++i) {
        const auto& ray = snap->vision_rays[i];
        if (ray.hit_type == VisionHitType::Plant) {
            saw_plant = true;
            EXPECT_LT(ray.distance_normalized, 1.0);
        }
    }
    EXPECT_TRUE(saw_plant);
}

TEST(VisionSystem, FovClippingExcludesTargetBehindObserver) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    const entt::entity observer = make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);

    const entt::entity plant = registry.create();
    registry.emplace<TransformComponent>(plant, TransformComponent{Vec3{-3.0, 0.0, 0.0}});
    registry.emplace<PlantComponent>(plant, PlantComponent{.energy = 10.0, .max_energy = 20.0, .radius = 0.5, .alive = true});

    refresh_derived_state(registry, &world);

    VisionSystem system;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
    system.tick(context);

    const auto* snap = context.perception().try_get(observer);
    ASSERT_NE(snap, nullptr);
    for (std::size_t i = 0; i < snap->active_ray_count; ++i) {
        EXPECT_NE(snap->vision_rays[i].hit_type, VisionHitType::Plant);
    }
}

TEST(VisionSystem, ClassifiesCreatureTypes) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

    const entt::entity observer = make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);
    const entt::entity herb = make_creature(registry, Vec3{5.0, 0.0, 1.0}, false);
    const entt::entity carn = make_creature(registry, Vec3{5.0, 0.0, -1.0}, true);
    (void)herb;
    (void)carn;

    refresh_derived_state(registry, &world);

    VisionSystem system;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
    system.tick(context);

    const auto* snap = context.perception().try_get(observer);
    ASSERT_NE(snap, nullptr);
    bool saw_herb = false;
    bool saw_carn = false;
    for (std::size_t i = 0; i < snap->active_ray_count; ++i) {
        saw_herb = saw_herb || snap->vision_rays[i].hit_type == VisionHitType::Herbivore;
        saw_carn = saw_carn || snap->vision_rays[i].hit_type == VisionHitType::Carnivore;
    }

    EXPECT_TRUE(saw_herb);
    EXPECT_TRUE(saw_carn);
    EXPECT_EQ(snap->active_ray_count, 8u);
}
