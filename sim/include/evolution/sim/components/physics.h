#pragma once

#include <cstdint>
#include "evolution/sim/math_types.h"

namespace evolution::sim {

///
/// @brief Surface interaction coefficients used during collision resolution.
///
/// @note These values override the defaults stored on KinematicsComponent when a collider is present.
/// @notthreadsafe Treated as immutable after assignment; external synchronization required for changes at runtime.
///
struct PhysicsMaterial {
    /// @brief Dimensionless coefficient controlling tangential impulse limits.
    double friction{0.6};
    /// @brief Coefficient of restitution determining post-impact normal velocity ratio.
    double restitution{0.0};
};

///
/// @brief Collision filtering mask that controls which entities interact.
///
/// @note `category` identifies the collider's group; `mask` enumerates categories it will collide with.
///
struct CollisionFilter {
    /// @brief Category bits associated with this collider.
    std::uint32_t category{0x1};
    /// @brief Bitmask of categories this collider should overlap with.
    std::uint32_t mask{0xFFFFFFFF};
    /// @brief When true, contacts fire events but do not generate impulses.
    bool is_trigger{false};
};

///
/// @brief Enumerates supported analytic collider shape types.
///
enum class ShapeType {
    Sphere,   ///< Spherical collider defined by radius.
    Aabb,     ///< Axis-aligned bounding box.
    CapsuleY  ///< Upright capsule aligned with the world Y axis.
};

///
/// @brief Parameters for a spherical collider.
///
struct SphereCollider {
    /// @brief Radius measured in meters.
    double radius{0.5};
};

///
/// @brief Parameters for an axis-aligned box collider.
///
struct AabbCollider {
    /// @brief Half extents for each axis in meters.
    Vec3 half_extents{0.5, 0.5, 0.5};
};

///
/// @brief Parameters for an upright capsule aligned with the Y axis.
///
struct CapsuleYCollider {
    /// @brief Radius of the spherical caps in meters.
    double radius{0.3};
    /// @brief Half of the cylindrical section height in meters.
    double half_height{0.7};
};

///
/// @brief Collider definition combining shape data, materials, and filters.
///
/// @note The collider's world-space pose is derived by offsetting the owning entity's transform.
///
struct ColliderComponent {
    /// @brief Shape type enumerator selecting which payload is active.
    ShapeType type{ShapeType::Sphere};
    /// @brief Local-space offset applied relative to the entity's transform position.
    Vec3 offset{0.0, 0.0, 0.0};
    /// @brief Surface material parameters used for contact response.
    PhysicsMaterial material{};
    /// @brief Collision filtering and trigger settings.
    CollisionFilter filter{};
    /// @brief Sphere shape payload; valid when type == ShapeType::Sphere.
    SphereCollider sphere{};
    /// @brief AABB shape payload; valid when type == ShapeType::Aabb.
    AabbCollider aabb{};
    /// @brief Capsule shape payload; valid when type == ShapeType::CapsuleY.
    CapsuleYCollider capsule{};
};

///
/// @brief Optional rigid body flags controlling simulation behavior.
///
struct RigidbodyComponent {
    /// @brief Marks entities that should never move regardless of forces.
    bool is_static{false};
    /// @brief Marks bodies driven externally; collisions fire events but no impulses are applied.
    bool is_kinematic{false};
};

}  // namespace evolution::sim
