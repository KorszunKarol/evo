#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <entt/entity/entity.hpp>
#include "evolution/sim/math_types.h"

namespace evolution::sim {

using LineageId = std::uint64_t;

using EntityStableId = std::uint64_t;

///
/// @brief Stable product/runtime identity for entities exposed outside the ECS registry.
///
/// @details EnTT entity handles are implementation details that can be recycled. Product
///          frontends, inspectors, command logs, and replay tooling should use this ID
///          when referring to simulation entities across ticks.
///
struct EntityStableIdComponent {
    EntityStableId id{0};
};

constexpr std::size_t kMaxPlantSpecies = 8;

constexpr std::size_t kMaxEcologyResourceBuckets = kMaxPlantSpecies;

constexpr double kDefaultPlantNitrogenPerEnergy = 0.02;

enum class EcologyResourceBucket : std::uint8_t {
    Grass = 0,
    MossFungus = 1,
    Shoreline = 2,
    Aquatic = 3,
    TallFruit = 4,
    HardShrub = 5,
    ToxicFern = 6,
    ThornBush = 7,
};

enum class ActionSource : std::uint8_t {
    // Codes are persisted in telemetry and digests; never renumber.
    Brain = 0,
    MotorBlend = 4,
    None = 6,
};

///
/// @brief Stores spatial information for an entity within the simulation world.
///
/// @note Currently encapsulates only position; rotation and scaling are deferred until morphology demands it.
/// @notthreadsafe Mutations require external synchronization in multithreaded contexts.
struct TransformComponent {
    /// @brief World-space position in meters.
    Vec3 position{0.0, 0.0, 0.0};
};

///
/// @brief Contains velocity and force accumulation for simple integration.
///
/// @note Applied forces are reset each tick after integration.
/// @warning Ensure inverse_mass is positive; zero implies immovable body.
/// @notthreadsafe Not inherently synchronized; protect when accessed from multiple threads.
struct KinematicsComponent {
    /// @brief Current linear velocity in meters per second.
    Vec3 linear_velocity{0.0, 0.0, 0.0};
    /// @brief Forces accumulated during a tick; cleared post-integration.
    Vec3 accumulated_force{0.0, 0.0, 0.0};
    /// @brief Reciprocal of mass; simplifies integration math.
    double inverse_mass{1.0};
    /// @brief Exponential damping factor applied each tick to linear velocity.
    /// @note Effective multiplier per tick is (1 - linear_damping * dt); values should remain in [0, 1].
    double linear_damping{0.05};
    /// @brief Coefficient of restitution used for collision response (0 = inelastic, 1 = perfectly elastic).
    double restitution{0.0};
    /// @brief Coulomb-style friction coefficient acting against tangential motion on contact.
    /// @warning Simplified implementation assumes isotropic friction; advanced models should replace it.
    double friction{0.6};
};

///
/// @brief Heading vector used by directional senses (vision, threat bearing).
///
/// @note Represents a normalized planar direction in XZ space.
struct HeadingComponent {
    /// @brief Unit forward direction in world-space XZ projection.
    Vec3 forward{1.0, 0.0, 0.0};
};

///
/// @brief Associates an entity with a genome stored in external storage.
///
/// @note Genome lookup will retrieve data via this identifier in later milestones.
/// @notthreadsafe Treat as non-thread-safe due to expected mutations during reproduction.
struct GenomeHandleComponent {
    /// @brief Unique identifier referencing genome storage.
    std::uint64_t id{0};
};

///
/// @brief Optional human-readable name for debug visualization.
///
/// @notthreadsafe Typically manipulated on the main simulation thread.
struct NameComponent {
    /// @brief UTF-8 encoded entity label.
    std::string value;
};


/**
 * @brief Enumerates supported diet types for entities.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Used by FeedingSystem to select plant vs prey sources.
 * @warning Ensure matching tags/components align with this setting.
 * @threadsafe @threadsafe Read-only enum.
 */
enum class DietType : std::uint8_t {
    Herbivore = 0, ///< Consumes plants.
    Carnivore = 1  ///< Consumes other entities.
};

///
/// @brief Coarse classification for vision ray hits.
///
enum class VisionHitType : std::uint8_t {
    Nothing = 0,
    Plant = 1,
    Herbivore = 2,
    Carnivore = 3,
    Terrain = 4,
};

///
/// @brief Single vision ray sample generated each tick.
///
struct VisionRaySample {
    double distance_normalized{1.0};
    VisionHitType hit_type{VisionHitType::Nothing};
    double hit_energy_fraction{0.0};
};

}  // namespace evolution::sim
