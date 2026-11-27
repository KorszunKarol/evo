#pragma once

#include <array>
#include <span>

namespace evolution::sim_api {
struct CanopyOpticalSnapshot;
}

namespace evolution::sim {
class JobSystem;
}

namespace evolution::sim::canopy_gi {

using Bands = std::array<float, 7>;
using Rgb = std::array<double, 3>;
using Texel = std::array<float, 4>;

inline constexpr double kMidHeightM = 1.95;  ///< Interface between FloraV3's 1.2 m and 2.7 m bands.

struct Column {
    Rgb ground_down, ground_up, mid_down, top_up;
    double ground_sky, mid_sky, direct_gap;
    double ground_down_uncollided, mid_down_uncollided;  ///< Unscattered sky in the two-stream closure.
};

/// Unit diffuse sky and unit direct-normal sunlight. Fluxes include unscattered sky;
/// the direct beam is separate, with horizontal incidence max(0, sun_elevation_sin).
[[nodiscard]] Column solve_column(const Bands& lai, const Bands& lma_moment, const Rgb& soil_albedo,
                                  double sun_elevation_sin);

/// Solves 2x2 receiver footprints (clipped at odd edges) into caller-sized coarse, row-major texels.
/// Downwelling RGB excludes unscattered sky. Alpha is sky visibility for down and direct gap for up.
void solve_grid(const sim_api::CanopyOpticalSnapshot& optics, std::span<const float> soil_linear_rgb,
                double sun_elevation_sin, std::span<Texel> ground_down, std::span<Texel> ground_up,
                std::span<Texel> mid_down, JobSystem* jobs = nullptr);

}  // namespace evolution::sim::canopy_gi
