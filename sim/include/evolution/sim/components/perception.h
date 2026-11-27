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
/// @brief Aggregated collision sense updated from physics contact events.
///
struct ContactSenseComponent {
    std::uint32_t contact_count{0};
    Vec3 contact_normal_sum{0.0, 0.0, 0.0};
    double contact_force_magnitude{0.0};
};

}  // namespace evolution::sim
