#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "evolution/sim/components/core.h"

namespace evolution::sim {

struct ScentFieldsView;

/// Brains with this many inputs or more carry the scent layout: 20 features appended after the
/// 156-input layout (goals/advisors/2026-11-13_scent_v1_spec.md).
inline constexpr std::uint32_t kScentLayoutInputCount = 176;
inline constexpr std::uint32_t kScentLayoutOutputCount = 18;
inline constexpr std::size_t kScentFeatureCount = 20;
inline constexpr std::size_t kScentReceptorGroups = 6;  ///< ground plant/meat, air plant/meat/S1/S2
/// Signal outputs: 16 drives signal 1, 17 drives signal 2.
inline constexpr std::size_t kSignal1Output = 16;
inline constexpr std::size_t kSignal2Output = 17;

/// Receptor responses from the previous brain step, for the temporal difference.
struct ScentReceptorComponent {
    std::array<float, kScentReceptorGroups> previous{};
};

/// Signal emission level in [0, 1] chosen by the brain this step; ScentSystem emits and charges it.
struct SignalEmissionComponent {
    float signal1{0.0F};
    float signal2{0.0F};
};

/// Receptor constants per medium, from analysis/scent_v1 (A0) and Astra's per-medium scaling.
struct ScentReceptorConstants {
    double floor0;  ///< detection floor at acuity 0; floor = floor0 (1 - 0.8 acuity)
    double half;    ///< response scale
    double sat;     ///< saturation
};
// Ground: A0's values / 3. A0 calibrated a straight trail through cell centres; a curving trail
// spreads over several 1 m cells and bilinear reads halve it, so A0's floor left a 25 s-old trail
// unreadable even on its line (tests/sim/test_scent.cpp trail follower).
inline constexpr ScentReceptorConstants kGroundReceptor{0.0538198 / 3.0, 0.0322919 / 3.0, 0.322919 / 3.0};  // units/m^2
inline constexpr ScentReceptorConstants kAirReceptor{0.00144815, 0.000868891, 0.00868891};  // units/m^3
/// v1 uses one fixed acuity; the heritable acuity gene is a follow-up (needs a genome field).
inline constexpr double kFixedOlfactoryAcuity = 0.5;

/// Receptor response in [0, 1] to concentration `c`.
[[nodiscard]] double scent_receptor_response(double c, const ScentReceptorConstants& k, double acuity) noexcept;

/// Writes the 20 scent features for an animal at `position` facing `forward`, with nostrils
/// +/- `nostril_offset` sideways, and updates `state` to this step's responses. Reads the fields
/// only. With `fields == nullptr` or masked inputs, writes zeros and leaves `state` unchanged.
void compute_scent_features(const ScentFieldsView* fields, const Vec3& position, const Vec3& forward,
                            double nostril_offset, std::uint64_t tick, ScentReceptorComponent& state,
                            std::span<double, kScentFeatureCount> out) noexcept;

/// Writes the 6 raw L/R bilateral receptor responses and egocentric wind (forward, lateral) directly.
void compute_bilateral_scent_receptors(const ScentFieldsView* fields, const Vec3& position, const Vec3& forward,
                                       double nostril_offset, std::uint64_t tick,
                                       std::span<float, kScentReceptorGroups> left_out,
                                       std::span<float, kScentReceptorGroups> right_out,
                                       float& wind_forward_out,
                                       float& wind_lateral_out) noexcept;

}  // namespace evolution::sim
