#include "evolution/sim/scent_sensing.h"

#include <algorithm>
#include <cmath>

#include "evolution/sim/scent_system.h"

namespace evolution::sim {

namespace {

/// Regional wind felt at `position`: the two-mode field's face velocities when it drives the air,
/// else the uniform wind. False when there is no wind.
bool felt_wind(const ScentFieldsView& fields, const Vec3& position, double& ux, double& uz) noexcept {
    if (fields.air != nullptr && fields.air->two_mode_wind()) {
        fields.air->two_mode_wind_at(position.x, position.z, ux, uz);
        return true;
    }
    if (fields.wind == nullptr) return false;
    ux = fields.wind->ux();
    uz = fields.wind->uz();
    return true;
}

}  // namespace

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
    if (double ux = 0.0, uz = 0.0; felt_wind(*fields, position, ux, uz)) {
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
    if (double ux = 0.0, uz = 0.0; felt_wind(*fields, position, ux, uz)) {
        wind_forward_out = static_cast<float>(std::clamp((ux * fx + uz * fz) / 3.0, -1.0, 1.0));
        wind_lateral_out = static_cast<float>(std::clamp((ux * lx + uz * lz) / 3.0, -1.0, 1.0));
    }
}

FoldChangePair fold_change_step(double c_left, double c_right, double eps, double gamma, float& background,
                                bool& initialized) noexcept {
    const double target = 0.5 * (c_left + c_right);
    if (!initialized) {
        background = static_cast<float>(target);
        initialized = true;
    }
    const double m = static_cast<double>(background);
    const double log_m = std::log(m + eps);
    const FoldChangePair y{std::log(c_left + eps) - log_m, std::log(c_right + eps) - log_m};
    background = static_cast<float>(m + gamma * (target - m));
    return y;
}

void compute_fold_change_air_receptors(const ScentFieldsView* fields, const Vec3& position, const Vec3& forward,
                                       double nostril_offset, double dt_brain, AirOlfactionBackgroundComponent& state,
                                       std::span<float, kAirReceptorGroups> left_out,
                                       std::span<float, kAirReceptorGroups> right_out) noexcept {
    std::fill(left_out.begin(), left_out.end(), 0.0f);
    std::fill(right_out.begin(), right_out.end(), 0.0f);
    if (fields == nullptr || fields->config == nullptr || fields->config->mask_inputs || fields->air == nullptr) return;
    const double fl = std::hypot(forward.x, forward.z);
    const double fx = fl > 1e-9 ? forward.x / fl : 1.0;
    const double fz = fl > 1e-9 ? forward.z / fl : 0.0;
    const double lx = -fz, lz = fx;
    const double left_x = position.x + lx * nostril_offset, left_z = position.z + lz * nostril_offset;
    const double right_x = position.x - lx * nostril_offset, right_z = position.z - lz * nostril_offset;
    const double floor = kAirReceptor.floor0 * (1.0 - 0.8 * kFixedOlfactoryAcuity);
    const double gamma = -std::expm1(-std::max(0.0, dt_brain) / std::max(1e-6, fields->config->fold_change_tau_s));
    for (std::size_t c = 0; c < kAirReceptorGroups; ++c) {
        const auto ch = static_cast<AirChannel>(c);
        const double cl = fields->air->concentration(ch, left_x, left_z);
        const double cr = fields->air->concentration(ch, right_x, right_z);
        const auto bit = static_cast<std::uint8_t>(1U << c);
        bool initialized = (state.initialized & bit) != 0;
        const FoldChangePair y = fold_change_step(cl, cr, floor, gamma, state.background[c], initialized);
        if (initialized) state.initialized = static_cast<std::uint8_t>(state.initialized | bit);
        if (std::max(cl, cr) > floor) {
            left_out[c] = static_cast<float>(0.5 * (1.0 + std::tanh(y.left)));
            right_out[c] = static_cast<float>(0.5 * (1.0 + std::tanh(y.right)));
        }
    }
}

}  // namespace evolution::sim
