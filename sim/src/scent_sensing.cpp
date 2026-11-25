#include "evolution/sim/scent_sensing.h"

#include <algorithm>
#include <cmath>

#include "evolution/sim/scent_system.h"

namespace evolution::sim {

double scent_receptor_response(double c, const ScentReceptorConstants& k, double acuity) noexcept {
    const double floor = k.floor0 * (1.0 - 0.8 * std::clamp(acuity, 0.0, 1.0));
    const double excess = std::max(0.0, c - floor);
    return std::clamp(std::log1p(excess / k.half) / std::log1p(k.sat / k.half), 0.0, 1.0);
}

void compute_scent_features(const ScentFieldsView* fields, const Vec3& position, const Vec3& forward,
                            double nostril_offset, std::uint64_t tick, ScentReceptorComponent& state,
                            std::span<double, kScentFeatureCount> out) noexcept {
    std::fill(out.begin(), out.end(), 0.0);
    if (fields == nullptr || fields->config == nullptr || fields->config->mask_inputs) return;
    // Planar heading and its left normal (positive lateral = left, as the other egocentric senses).
    const double fl = std::hypot(forward.x, forward.z);
    const double fx = fl > 1e-9 ? forward.x / fl : 1.0;
    const double fz = fl > 1e-9 ? forward.z / fl : 0.0;
    const double lx = -fz, lz = fx;
    const double left_x = position.x + lx * nostril_offset, left_z = position.z + lz * nostril_offset;
    const double right_x = position.x - lx * nostril_offset, right_z = position.z - lz * nostril_offset;

    std::array<double, kScentReceptorGroups> left{}, right{};
    if (fields->trail != nullptr) {
        for (std::size_t c = 0; c < 2; ++c) {
            const auto ch = static_cast<TrailChannel>(c);
            left[c] = scent_receptor_response(fields->trail->sample(ch, left_x, left_z, tick), kGroundReceptor,
                                              kFixedOlfactoryAcuity);
            right[c] = scent_receptor_response(fields->trail->sample(ch, right_x, right_z, tick), kGroundReceptor,
                                               kFixedOlfactoryAcuity);
        }
    }
    if (fields->air != nullptr) {
        for (std::size_t c = 0; c < kAirChannelCount; ++c) {
            const auto ch = static_cast<AirChannel>(c);
            left[2 + c] = scent_receptor_response(fields->air->concentration(ch, left_x, left_z), kAirReceptor,
                                                  kFixedOlfactoryAcuity);
            right[2 + c] = scent_receptor_response(fields->air->concentration(ch, right_x, right_z), kAirReceptor,
                                                   kFixedOlfactoryAcuity);
        }
    }
    for (std::size_t g = 0; g < kScentReceptorGroups; ++g) {
        const double mean = 0.5 * (left[g] + right[g]);
        out[g * 3 + 0] = mean;
        out[g * 3 + 1] = left[g] - right[g];
        out[g * 3 + 2] = mean - static_cast<double>(state.previous[g]);
        state.previous[g] = static_cast<float>(mean);
    }
    // Felt wind, relative to heading, scaled so 3 m/s reads as 1.
    if (fields->wind != nullptr) {
        const double ux = fields->wind->ux(), uz = fields->wind->uz();
        out[18] = std::clamp((ux * fx + uz * fz) / 3.0, -1.0, 1.0);
        out[19] = std::clamp((ux * lx + uz * lz) / 3.0, -1.0, 1.0);
    }
}

void compute_bilateral_scent_receptors(const ScentFieldsView* fields, const Vec3& position, const Vec3& forward,
                                       double nostril_offset, std::uint64_t tick,
                                       std::span<float, kScentReceptorGroups> left_out,
                                       std::span<float, kScentReceptorGroups> right_out,
                                       float& wind_forward_out,
                                       float& wind_lateral_out) noexcept {
    std::fill(left_out.begin(), left_out.end(), 0.0f);
    std::fill(right_out.begin(), right_out.end(), 0.0f);
    wind_forward_out = 0.0f;
    wind_lateral_out = 0.0f;
    if (fields == nullptr || fields->config == nullptr || fields->config->mask_inputs) return;

    const double fl = std::hypot(forward.x, forward.z);
    const double fx = fl > 1e-9 ? forward.x / fl : 1.0;
    const double fz = fl > 1e-9 ? forward.z / fl : 0.0;
    const double lx = -fz, lz = fx;
    const double left_x = position.x + lx * nostril_offset, left_z = position.z + lz * nostril_offset;
    const double right_x = position.x - lx * nostril_offset, right_z = position.z - lz * nostril_offset;

    if (fields->trail != nullptr) {
        for (std::size_t c = 0; c < 2; ++c) {
            const auto ch = static_cast<TrailChannel>(c);
            left_out[c] = static_cast<float>(scent_receptor_response(
                fields->trail->sample(ch, left_x, left_z, tick), kGroundReceptor, kFixedOlfactoryAcuity));
            right_out[c] = static_cast<float>(scent_receptor_response(
                fields->trail->sample(ch, right_x, right_z, tick), kGroundReceptor, kFixedOlfactoryAcuity));
        }
    }
    if (fields->air != nullptr) {
        for (std::size_t c = 0; c < kAirChannelCount; ++c) {
            const auto ch = static_cast<AirChannel>(c);
            left_out[2 + c] = static_cast<float>(scent_receptor_response(
                fields->air->concentration(ch, left_x, left_z), kAirReceptor, kFixedOlfactoryAcuity));
            right_out[2 + c] = static_cast<float>(scent_receptor_response(
                fields->air->concentration(ch, right_x, right_z), kAirReceptor, kFixedOlfactoryAcuity));
        }
    }
    // Biological olfactory-bulb divisive lateral inhibition: preserves exact presence on
    // symmetric stimuli (L==R) and exact bitwise L<->R symmetry while amplifying the ~1-3%
    // inter-nostril contrast on wide diffused plumes into the neural dynamic range.
    constexpr float kLateralInhibitionGain = 1.5f;
    constexpr float kLateralInhibitionEps = 0.02f;
    for (std::size_t g = 0; g < kScentReceptorGroups; ++g) {
        const float l = left_out[g];
        const float r = right_out[g];
        const float contrast = (l - r) / (l + r + kLateralInhibitionEps);
        left_out[g] = std::clamp(l + kLateralInhibitionGain * contrast, 0.0f, 1.0f);
        right_out[g] = std::clamp(r - kLateralInhibitionGain * contrast, 0.0f, 1.0f);
    }
    if (fields->wind != nullptr) {
        const double ux = fields->wind->ux(), uz = fields->wind->uz();
        wind_forward_out = static_cast<float>(std::clamp((ux * fx + uz * fz) / 3.0, -1.0, 1.0));
        wind_lateral_out = static_cast<float>(std::clamp((ux * lx + uz * lz) / 3.0, -1.0, 1.0));
    }
}

}  // namespace evolution::sim
