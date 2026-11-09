#pragma once

#include <array>
#include <cstdint>
#include <entt/entity/entity.hpp>
#include "evolution/sim/components/core.h"

namespace evolution::sim {

///
/// @brief Vision sensor configuration derived from phenotype/genome traits.
///
struct VisionComponent {
    double fov_degrees{120.0};
    std::uint32_t num_rays{8};
    double max_range{15.0};
    double eye_height_offset{0.3};
};

///
/// @brief Per-tick output of the vision system.
///
/// @note `buffer` stores packed triples [distance_norm, hit_type_norm, hit_energy] per ray.
struct VisionResult {
    std::array<VisionRaySample, 64> rays{};
    std::array<double, 64 * 3> buffer{};
    std::uint32_t active_rays{0};
};

///
/// @brief Aggregated collision sense updated from physics contact events.
///
struct ContactSenseComponent {
    std::uint32_t contact_count{0};
    Vec3 contact_normal_sum{0.0, 0.0, 0.0};
    double contact_force_magnitude{0.0};
};

///
/// @brief Predation pursuit state for carnivores.
///
struct PursuitComponent {
    entt::entity target_entity{entt::null};
    double pursuit_time{0.0};
    double max_pursuit_time{5.0};
    double engage_distance{64.0};
};

///
/// @brief Threat signal applied to prey when targeted by predators.
///
struct ThreatComponent {
    entt::entity attacker_entity{entt::null};
    Vec3 threat_direction{0.0, 0.0, 0.0};
};

}  // namespace evolution::sim
