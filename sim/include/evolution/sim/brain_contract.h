/**
 * @file brain_contract.h
 * @brief Stable 45-input / 8-output bilateral sensor-actuator contract and deterministic math.
 */

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace evolution::sim {

inline constexpr std::uint16_t kBilateralInputCount = 45;
inline constexpr std::uint16_t kBilateralOutputCount = 8;

/// Ports 12..23 carry the RawOpticsV1 retina pools (red, green, blue, contrast, change, extent
/// per hemifield); their legacy enumerator names below are kept only as stable ids.
inline constexpr std::size_t kRawOpticalInputStart = 12;
inline constexpr std::array<std::string_view, 12> kRawOpticalInputNames{{
    "red_l", "red_r", "green_l", "green_r", "blue_l", "blue_r",
    "contrast_l", "contrast_r", "change_l", "change_r", "extent_l", "extent_r",
}};

/// Stable input port IDs (never reuse an ID; new senses append at the end).
enum class InputPort : std::uint8_t {
    // Interoception (6 midline symmetric)
    Energy = 0,
    Hydration = 1,
    Damage = 2,
    PainTrace = 3,
    IntakeTrace = 4,
    ReproReady = 5,

    // Body kinematics & contact (2 midline + 1 L/R pair)
    Speed = 6,
    YawRate = 7,   // midline antisymmetric (positive = turning left)
    ContactL = 8,
    ContactR = 9,

    // Mouth / contact reach (2 midline symmetric)
    FoodInReach = 10,
    WaterInReach = 11,

    // Vision hemifield salience pools (5 L/R pairs)
    VisPlantL = 12,
    VisPlantR = 13,
    VisSmallAnimalL = 14,
    VisSmallAnimalR = 15,
    VisLargeAnimalL = 16,
    VisLargeAnimalR = 17,
    VisWaterL = 18,
    VisWaterR = 19,
    VisObstacleL = 20,
    VisObstacleR = 21,

    // Conspecific visual colour similarity (1 L/R pair)
    VisConspecificColorL = 22,
    VisConspecificColorR = 23,

    // Cover / canopy (1 L/R pair + 1 midline symmetric)
    CoverCanopyL = 24,
    CoverCanopyR = 25,
    UnderCover = 26,

    // Olfaction: 6 receptor groups (6 L/R pairs)
    ScentGroundPlantL = 27,
    ScentGroundPlantR = 28,
    ScentGroundMeatL = 29,
    ScentGroundMeatR = 30,
    ScentAirPlantL = 31,
    ScentAirPlantR = 32,
    ScentAirMeatL = 33,
    ScentAirMeatR = 34,
    ScentAirSignal1L = 35,
    ScentAirSignal1R = 36,
    ScentAirSignal2L = 37,
    ScentAirSignal2R = 38,

    // Felt wind (2 midline: forward S, lateral A)
    WindForward = 39,
    WindLateral = 40,  // midline antisymmetric (positive = blowing from right to left / left normal)

    // Predation reach (1 midline symmetric): 1 when the pursued or nearest seen herbivore is at contact.
    PreyInReach = 41,

    // Water depth 2 m ahead along the boundary whiskers (1 L/R pair), saturating at 1 m.
    WaterDepthL = 42,
    WaterDepthR = 43,
    // Floated trunk fraction in the water column (1 midline symmetric), as the motor medium sees it.
    Immersion = 44,
};

/// Stable output port IDs.
enum class OutputPort : std::uint8_t {
    Thrust = 0,     // S: [0, 1] via 0.5 * (x + 1)
    Turn = 1,       // A: [-1, 1] directly (+1 = turn left)
    Brake = 2,      // S: [0, 1] via max(0, x)
    Eat = 3,        // S: fires on x > 0
    Attack = 4,     // S: fires on x > 0
    Courtship = 5,  // S: fires on x > 0
    Signal1 = 6,    // S: [0, 1] via max(0, x)
    Signal2 = 7,    // S: [0, 1] via max(0, x)
};

struct PortMirror {
    std::uint8_t mate{0};
    float sign{1.0f};  ///< +1.0 symmetric, -1.0 antisymmetric under L<->R reflection
    std::int8_t side{0};  ///< -1 left, 0 midline, +1 right
};

inline constexpr std::array<PortMirror, kBilateralInputCount> kInputMirror{{
    {0, +1.0f, 0},   // 0 Energy
    {1, +1.0f, 0},   // 1 Hydration
    {2, +1.0f, 0},   // 2 Damage
    {3, +1.0f, 0},   // 3 PainTrace
    {4, +1.0f, 0},   // 4 IntakeTrace
    {5, +1.0f, 0},   // 5 ReproReady
    {6, +1.0f, 0},   // 6 Speed
    {7, -1.0f, 0},   // 7 YawRate (antisymmetric!)
    {9, +1.0f, -1},  // 8 ContactL
    {8, +1.0f, +1},  // 9 ContactR
    {10, +1.0f, 0},  // 10 FoodInReach
    {11, +1.0f, 0},  // 11 WaterInReach
    {13, +1.0f, -1}, // 12 VisPlantL
    {12, +1.0f, +1}, // 13 VisPlantR
    {15, +1.0f, -1}, // 14 VisSmallAnimalL
    {14, +1.0f, +1}, // 15 VisSmallAnimalR
    {17, +1.0f, -1}, // 16 VisLargeAnimalL
    {16, +1.0f, +1}, // 17 VisLargeAnimalR
    {19, +1.0f, -1}, // 18 VisWaterL
    {18, +1.0f, +1}, // 19 VisWaterR
    {21, +1.0f, -1}, // 20 VisObstacleL
    {20, +1.0f, +1}, // 21 VisObstacleR
    {23, +1.0f, -1}, // 22 VisConspecificColorL
    {22, +1.0f, +1}, // 23 VisConspecificColorR
    {25, +1.0f, -1}, // 24 CoverCanopyL
    {24, +1.0f, +1}, // 25 CoverCanopyR
    {26, +1.0f, 0},  // 26 UnderCover
    {28, +1.0f, -1}, // 27 ScentGroundPlantL
    {27, +1.0f, +1}, // 28 ScentGroundPlantR
    {30, +1.0f, -1}, // 29 ScentGroundMeatL
    {29, +1.0f, +1}, // 30 ScentGroundMeatR
    {32, +1.0f, -1}, // 31 ScentAirPlantL
    {31, +1.0f, +1}, // 32 ScentAirPlantR
    {34, +1.0f, -1}, // 33 ScentAirMeatL
    {33, +1.0f, +1}, // 34 ScentAirMeatR
    {36, +1.0f, -1}, // 35 ScentAirSignal1L
    {35, +1.0f, +1}, // 36 ScentAirSignal1R
    {38, +1.0f, -1}, // 37 ScentAirSignal2L
    {37, +1.0f, +1}, // 38 ScentAirSignal2R
    {39, +1.0f, 0},  // 39 WindForward
    {40, -1.0f, 0},  // 40 WindLateral (antisymmetric!)
    {41, +1.0f, 0},  // 41 PreyInReach
    {43, +1.0f, -1}, // 42 WaterDepthL
    {42, +1.0f, +1}, // 43 WaterDepthR
    {44, +1.0f, 0},  // 44 Immersion
}};

inline constexpr std::array<PortMirror, kBilateralOutputCount> kOutputMirror{{
    {0, +1.0f, 0},  // 0 Thrust
    {1, -1.0f, 0},  // 1 Turn (antisymmetric!)
    {2, +1.0f, 0},  // 2 Brake
    {3, +1.0f, 0},  // 3 Eat
    {4, +1.0f, 0},  // 4 Attack
    {5, +1.0f, 0},  // 5 Courtship
    {6, +1.0f, 0},  // 6 Signal1
    {7, +1.0f, 0},  // 7 Signal2
}};

inline constexpr std::array<std::string_view, kBilateralInputCount> kInputPortNames{{
    "energy", "hydration", "damage", "pain_trace", "intake_trace", "repro_ready",
    "speed", "yaw_rate", "contact_l", "contact_r", "food_in_reach", "water_in_reach",
    "vis_plant_l", "vis_plant_r", "vis_small_l", "vis_small_r", "vis_large_l", "vis_large_r",
    "vis_water_l", "vis_water_r", "vis_obstacle_l", "vis_obstacle_r",
    "vis_conspecific_l", "vis_conspecific_r",
    "cover_l", "cover_r", "under_cover",
    "scent_g_plant_l", "scent_g_plant_r", "scent_g_meat_l", "scent_g_meat_r",
    "scent_a_plant_l", "scent_a_plant_r", "scent_a_meat_l", "scent_a_meat_r",
    "scent_a_sig1_l", "scent_a_sig1_r", "scent_a_sig2_l", "scent_a_sig2_r",
    "wind_fwd", "wind_lat", "prey_in_reach",
    "water_depth_l", "water_depth_r", "immersion",
}};

inline constexpr std::array<std::string_view, kBilateralOutputCount> kOutputPortNames{{
    "thrust", "turn", "brake", "eat", "attack", "courtship", "signal1", "signal2",
}};

/// Cross-platform bit-deterministic odd rational tanh (Padé [5/4] clamped to [-1, 1], exact f(-x) == -f(x)).
[[nodiscard]] inline constexpr float DeterministicTanh(float x) noexcept {
    if (!(x == x)) return 0.0f;  // NaN guard
    if (x >= 4.5f) return 1.0f;
    if (x <= -4.5f) return -1.0f;
    const float x2 = x * x;
    const float num = x * (945.0f + x2 * (105.0f + x2));
    const float den = 945.0f + x2 * (420.0f + 15.0f * x2);
    const float v = num / den;
    return v > 1.0f ? 1.0f : (v < -1.0f ? -1.0f : v);
}

/// Cross-platform deterministic decay exp(-u) for u >= 0 (exact 1 at 0, strictly decreasing, O(dt) accurate).
[[nodiscard]] inline float DeterministicExpNeg(float u) noexcept {
    if (!(u == u) || u <= 0.0f) return 1.0f;
    if (u >= 20.0f) return 0.0f;
    return std::exp(-u);
}

/// Cross-platform deterministic 1 - exp(-u) for u >= 0.
[[nodiscard]] inline float DeterministicOneMinusExpNeg(float u) noexcept {
    if (!(u == u) || u <= 0.0f) return 0.0f;
    if (u >= 20.0f) return 1.0f;
    return -std::expm1(-u);
}

}  // namespace evolution::sim
