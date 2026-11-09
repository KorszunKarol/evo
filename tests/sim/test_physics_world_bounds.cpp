#include <memory>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/physics.h"
#include <cmath>

#include <gtest/gtest.h>

#include "evolution/sim/environment/environment.h"
#include "evolution/sim/physics/simple_backend.h"
#include "evolution/sim/physics_system.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"

using namespace evolution::sim;

TEST(PhysicsWorldBounds, ClampsDynamicBodyToTerrainDomainAndCapsPlanarSpeed) {
    entt::registry registry;
    SimulationWorld world{registry};

    TerrainConfig terrain_config{};
    terrain_config.width_cells = 32;
    terrain_config.height_cells = 32;
    terrain_config.cell_size = 2.0;
    terrain_config.elevation_scale = 0.0;
    terrain_config.seed = 7;
    world.set_terrain(std::make_unique<Terrain>(terrain_config));

    const entt::entity entity = registry.create();
    registry.emplace<TransformComponent>(entity, TransformComponent{Vec3{200.0, 3.0, -50.0}});
    registry.emplace<KinematicsComponent>(entity,
                                          KinematicsComponent{
                                              .linear_velocity = Vec3{120.0, 0.0, -80.0},
                                              .accumulated_force = Vec3{0.0, 0.0, 0.0},
                                              .inverse_mass = 1.0,
                                              .linear_damping = 0.0,
                                          });
    ColliderComponent collider{};
    collider.type = ShapeType::Sphere;
    collider.sphere.radius = 0.6;
    registry.emplace<ColliderComponent>(entity, collider);
    registry.emplace<RigidbodyComponent>(entity);

    auto backend = std::make_unique<SimplePhysicsBackend>(SimplePhysicsConfig{});
    PhysicsSystem physics(std::move(backend));
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 0, FramePhase::Physics, nullptr, &world);

    physics.tick(context);

    const auto* terrain = world.terrain();
    ASSERT_NE(terrain, nullptr);
    const auto& transform = registry.get<TransformComponent>(entity);
    const auto& kinematics = registry.get<KinematicsComponent>(entity);

    const double max_x = static_cast<double>(terrain->width() - 1) * terrain->cell_size();
    const double max_z = static_cast<double>(terrain->height_cells() - 1) * terrain->cell_size();
    EXPECT_GE(transform.position.x, 0.0);
    EXPECT_LE(transform.position.x, max_x);
    EXPECT_GE(transform.position.z, 0.0);
    EXPECT_LE(transform.position.z, max_z);

    const double planar_speed = std::sqrt(kinematics.linear_velocity.x * kinematics.linear_velocity.x +
                                          kinematics.linear_velocity.z * kinematics.linear_velocity.z);
    EXPECT_LE(planar_speed, 12.000001);
}

TEST(PhysicsWorldBounds, SoftBoundaryReturnPushesBodiesBackIntoDomain) {
    entt::registry registry;
    SimulationWorld world{registry};

    TerrainConfig terrain_config{};
    terrain_config.width_cells = 64;
    terrain_config.height_cells = 64;
    terrain_config.cell_size = 2.0;
    terrain_config.elevation_scale = 0.0;
    terrain_config.seed = 11;
    world.set_terrain(std::make_unique<Terrain>(terrain_config));

    const entt::entity min_edge = registry.create();
    registry.emplace<TransformComponent>(min_edge, TransformComponent{Vec3{2.0, 0.0, 40.0}});
    registry.emplace<KinematicsComponent>(
        min_edge,
        KinematicsComponent{
            .linear_velocity = Vec3{-1.0, 0.0, 0.0},
            .inverse_mass = 1.0,
        });
    ColliderComponent min_collider{};
    min_collider.type = ShapeType::Sphere;
    min_collider.sphere.radius = 0.6;
    registry.emplace<ColliderComponent>(min_edge, min_collider);
    registry.emplace<RigidbodyComponent>(min_edge);

    const entt::entity max_edge = registry.create();
    registry.emplace<TransformComponent>(max_edge, TransformComponent{Vec3{120.0, 0.0, 40.0}});
    registry.emplace<KinematicsComponent>(
        max_edge,
        KinematicsComponent{
            .linear_velocity = Vec3{1.0, 0.0, 0.0},
            .inverse_mass = 1.0,
        });
    ColliderComponent max_collider{};
    max_collider.type = ShapeType::Sphere;
    max_collider.sphere.radius = 0.6;
    registry.emplace<ColliderComponent>(max_edge, max_collider);
    registry.emplace<RigidbodyComponent>(max_edge);

    auto backend = std::make_unique<SimplePhysicsBackend>(SimplePhysicsConfig{});
    PhysicsSystem physics(std::move(backend));
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 0, FramePhase::Physics, nullptr, &world);

    physics.tick(context);

    EXPECT_GT(registry.get<KinematicsComponent>(min_edge).linear_velocity.x, 0.0);
    EXPECT_LT(registry.get<KinematicsComponent>(max_edge).linear_velocity.x, 0.0);
}

TEST(PhysicsWorldBounds, SoftBoundaryReturnStaysNearEdgesInCompactWorlds) {
    entt::registry registry;
    SimulationWorld world{registry};

    TerrainConfig terrain_config{};
    terrain_config.width_cells = 64;
    terrain_config.height_cells = 64;
    terrain_config.cell_size = 1.0;
    terrain_config.elevation_scale = 0.0;
    terrain_config.seed = 13;
    world.set_terrain(std::make_unique<Terrain>(terrain_config));

    auto add_resting_body = [&](Vec3 position) {
        const entt::entity entity = registry.create();
        registry.emplace<TransformComponent>(entity, TransformComponent{position});
        registry.emplace<KinematicsComponent>(entity, KinematicsComponent{.inverse_mass = 1.0});
        ColliderComponent collider{};
        collider.type = ShapeType::Sphere;
        collider.sphere.radius = 0.6;
        registry.emplace<ColliderComponent>(entity, collider);
        registry.emplace<RigidbodyComponent>(entity);
        return entity;
    };
    // A fixed 28 m band covered all but the central 7 m of this 63 m world.
    const entt::entity interior = add_resting_body(Vec3{22.4, 0.6, 54.4});
    const entt::entity edge = add_resting_body(Vec3{2.0, 0.6, 31.5});

    auto backend = std::make_unique<SimplePhysicsBackend>(SimplePhysicsConfig{});
    PhysicsSystem physics(std::move(backend));
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 0, FramePhase::Physics, nullptr, &world);

    physics.tick(context);

    const Vec3 interior_velocity = registry.get<KinematicsComponent>(interior).linear_velocity;
    EXPECT_NEAR(interior_velocity.x, 0.0, 1e-9);
    EXPECT_NEAR(interior_velocity.z, 0.0, 1e-9);
    EXPECT_GT(registry.get<KinematicsComponent>(edge).linear_velocity.x, 0.0);
}
