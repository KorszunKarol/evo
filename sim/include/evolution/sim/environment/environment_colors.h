#pragma once

#include <array>

namespace evolution::sim {

/// Linear reflectances shared by the simulation's optics (RawOpticsV1) and the snapshot landscape.
using LinearRgb = std::array<double, 3>;

/// Ripe fruit pulp, on the branch or fallen.
inline constexpr LinearRgb kFruitReflectance{0.73, 0.12, 0.035};

/// Linear soil reflectance darkened by humus (FloraV2) or litter (FloraV3) lots.
[[nodiscard]] inline LinearRgb soil_color(double humus) noexcept {
    const double w = humus / (20.0 + humus);
    return {0.34 - 0.27 * w, 0.23 - 0.18 * w, 0.13 - 0.095 * w};
}

}  // namespace evolution::sim
