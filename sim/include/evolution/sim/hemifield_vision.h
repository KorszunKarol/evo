#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

#include "evolution/sim/components/core.h"

namespace evolution::sim {

/// Left/right salience of each visual class: the strongest single ray per hemifield, so one visible
/// plant or animal registers at full strength however many rays see nothing.
struct HemifieldVision {
    float plant_l{0.0f}, plant_r{0.0f};
    float herbivore_l{0.0f}, herbivore_r{0.0f};
    float carnivore_l{0.0f}, carnivore_r{0.0f};
    float terrain_l{0.0f}, terrain_r{0.0f};
};

/// Rays run right (index 0) to left. The lateral coordinate u is computed from an integer numerator,
/// so mirrored rays get exactly negated u and the pooled sides swap bitwise under reflection.
[[nodiscard]] inline HemifieldVision PoolHemifieldVision(std::span<const VisionRaySample> rays) noexcept {
    HemifieldVision v{};
    const auto n = static_cast<std::int64_t>(rays.size());
    for (std::int64_t ri = 0; ri < n; ++ri) {
        const auto& ray = rays[static_cast<std::size_t>(ri)];
        if (ray.hit_type == VisionHitType::Nothing) continue;
        const float u = n > 1 ? static_cast<float>(2 * ri - (n - 1)) / static_cast<float>(n - 1) : 0.0f;
        const float sal = static_cast<float>(std::clamp(1.0 - ray.distance_normalized, 0.0, 1.0)) *
                          (1.0f - 0.5f * std::abs(u));
        const float wl = u > 0.0f ? sal : (u < 0.0f ? 0.0f : 0.5f * sal);
        const float wr = u < 0.0f ? sal : (u > 0.0f ? 0.0f : 0.5f * sal);
        auto pool = [&](float& l, float& r) {
            l = std::max(l, wl);
            r = std::max(r, wr);
        };
        switch (ray.hit_type) {
            case VisionHitType::Plant: pool(v.plant_l, v.plant_r); break;
            case VisionHitType::Herbivore: pool(v.herbivore_l, v.herbivore_r); break;
            case VisionHitType::Carnivore: pool(v.carnivore_l, v.carnivore_r); break;
            case VisionHitType::Terrain: pool(v.terrain_l, v.terrain_r); break;
            default: break;
        }
    }
    return v;
}

}  // namespace evolution::sim
