#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/perception/vision_system.h"

namespace evolution::sim {
namespace brain_input_features {

constexpr double kImpulseClamp = 1.0;
constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kContextFeatureCount = 6;
constexpr std::size_t kCoreProprioFeatureCount = 8;
constexpr std::size_t kContactFeatureCount = 4;
constexpr std::size_t kThreatFeatureCount = 1;
constexpr std::size_t kPursuitFeatureCount = 2;
constexpr std::size_t kVisionRayFeatureSlots = 16 * 3;
constexpr std::size_t kAggregateFeatureCount = 24;
constexpr std::size_t kEnvironmentalMemoryFeatureCount = 15;
constexpr std::size_t kPersonalHistoryFeatureCount = 3;
constexpr std::size_t kMemoryFeatureCount =
    kEnvironmentalMemoryFeatureCount + kPersonalHistoryFeatureCount;
constexpr std::size_t kPatchMemoryFeatureCount = 8;
constexpr std::size_t kPatchEcologyFeatureCount = 10;
constexpr std::size_t kEcoInformationalFeatureCount = 10;
constexpr std::size_t kWaterEcologyFeatureCount = 15;
constexpr std::size_t kPatchFoodGradientFeatureCount = 2;
constexpr std::size_t kMateNavigationFeatureCount = 2;
constexpr std::size_t kDistantFoodFeatureCount = 2;
constexpr std::size_t kLocomotionFeedbackFeatureCount = 2;
// Mild hunger floor for conversion-safe eat reflexes. These paths only set eat=true when
// food is actually reachable, so they are not "if hungry then eat" overrides; the floor
// prevents fully satiated grazing while preserving useful opportunistic feeding. Telemetry
// treats this helper/reflex path separately from raw brain eat intent because all-sample
// final eat is confounded by food opportunity (well-fed creatures are often near food).

[[nodiscard]] inline double SafeDivide(double numerator, double denominator, double default_value) noexcept {
    if (std::abs(denominator) < 1e-9) {
        return default_value;
    }
    return numerator / denominator;
}

[[nodiscard]] inline double SafeFinite(double value, double fallback = 0.0) noexcept {
    return std::isfinite(value) ? value : fallback;
}

[[nodiscard]] inline double WorldToHeadingBearing(const Vec3& heading_forward,
                                            const Vec3& world_dir) noexcept {
    const double dot = heading_forward.x * world_dir.x + heading_forward.z * world_dir.z;
    const double cross = heading_forward.x * world_dir.z - heading_forward.z * world_dir.x;
    const double angle = std::atan2(cross, dot);
    return std::clamp(angle / M_PI, -1.0, 1.0);
}

[[nodiscard]] inline Vec3 NormalizePlanar(Vec3 v) noexcept {
    const double len = std::sqrt(v.x * v.x + v.z * v.z);
    if (len <= 1e-9 || !std::isfinite(len)) {
        return Vec3{0.0, 0.0, 0.0};
    }
    v.x /= len;
    v.y = 0.0;
    v.z /= len;
    return v;
}

[[nodiscard]] inline Vec3 HeadingRelativeDirection(const Vec3& heading_forward,
                                            double bearing_norm) noexcept {
    const double angle = std::clamp(bearing_norm, -1.0, 1.0) * M_PI;
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    Vec3 out{
        heading_forward.x * c - heading_forward.z * s,
        0.0,
        heading_forward.x * s + heading_forward.z * c,
    };
    const double len = std::sqrt(out.x * out.x + out.z * out.z);
    if (len <= 1e-9 || !std::isfinite(len)) {
        return Vec3{0.0, 0.0, 0.0};
    }
    out.x /= len;
    out.z /= len;
    return out;
}

struct LocomotionCommand {
    double turn{0.0};
    double throttle{0.0};
    double brake{0.0};
    double strafe{0.0};
    double desired_speed{0.0};
};

constexpr double kTurnGain = 4.0;

[[nodiscard]] inline LocomotionCommand CommandFromWorldImpulse(const Vec3& heading_forward,
                                                        double impulse_x,
                                                        double impulse_z) noexcept {
    const double magnitude = std::clamp(std::sqrt(impulse_x * impulse_x + impulse_z * impulse_z), 0.0, 1.0);
    if (magnitude <= 1e-8) {
        return {};
    }
    const Vec3 desired{impulse_x / magnitude, 0.0, impulse_z / magnitude};
    const double bearing = WorldToHeadingBearing(heading_forward, desired);
    const double forward_dot = std::clamp(heading_forward.x * desired.x + heading_forward.z * desired.z, -1.0, 1.0);
    // Full turn rate from 45 deg of heading error (bearing/pi alone gave 0.25 at 45 deg, so
    // steering saturated only for targets behind; Codex arena 2: best tested gain, k = 4).
    return LocomotionCommand{
        .turn = std::clamp(bearing * kTurnGain, -1.0, 1.0),
        .throttle = std::clamp(magnitude * std::max(0.0, forward_dot), 0.0, 1.0),
        .brake = std::clamp(magnitude * std::max(0.0, -forward_dot), 0.0, 1.0),
        .strafe = std::clamp(bearing * magnitude, -1.0, 1.0),
        .desired_speed = magnitude,
    };
}

[[nodiscard]] inline double ComputeSlopeMagnitude(const TransformComponent& transform,
                                           const Terrain* terrain) noexcept {
    if (terrain == nullptr) {
        return 0.0;
    }
    const Vec3 normal = terrain->normal(transform.position.x, transform.position.z);
    const double vertical = std::clamp(normal.y, -1.0, 1.0);
    return std::clamp(std::sqrt(std::max(0.0, 1.0 - vertical * vertical)), 0.0, 1.0);
}

[[nodiscard]] inline double SampleSoilNutrient(const TransformComponent& transform,
                                        const SoilVolume* soil) noexcept {
    if (soil == nullptr) {
        return 0.0;
    }
    const float raw = soil->sample(transform.position).nitrogen;
    const float max_value = std::max(soil->max_nutrient(), 1.0F);
    return std::clamp(static_cast<double>(raw) / static_cast<double>(max_value), 0.0, 1.0);
}

[[nodiscard]] inline bool IsOnGround(const TransformComponent& transform,
                              const Terrain* terrain) noexcept {
    const double ground_y = terrain ? terrain->height(transform.position.x, transform.position.z)
                                    : 0.0;
    return transform.position.y - ground_y <= 0.2;
}

[[nodiscard]] inline double SpeedMagnitudeNormalized(const KinematicsComponent& kinematics) noexcept {
    const double vx = kinematics.linear_velocity.x;
    const double vz = kinematics.linear_velocity.z;
    const double speed = std::sqrt(vx * vx + vz * vz);
    return std::clamp(speed / 12.0, 0.0, 1.0);
}

[[nodiscard]] inline double Sigmoid(double value) noexcept {
    value = std::clamp(value, -20.0, 20.0);
    return 1.0 / (1.0 + std::exp(-value));
}

}  // namespace brain_input_features
}
