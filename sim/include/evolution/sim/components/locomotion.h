#pragma once

#include <cstdint>
#include "evolution/sim/components/core.h"

namespace evolution::sim {

/**
 * @brief Final body-relative locomotion request for a creature this tick.
 *
 * @note This is the evolvable movement contract used by locomotion_v1. Legacy
 *       world-space impulse fields remain available for compatibility.
 */
struct LocomotionIntentComponent {
    double turn{0.0};
    double throttle{0.0};
    double brake{0.0};
    double strafe{0.0};
    double desired_speed{0.0};
    bool jump{false};
};

/// Authoritative planar speed ceiling shared by phenotype, control, and physics.
inline constexpr double kMaximumPlanarSpeed = 12.0;

/// EU charged per unit of realized locomotor effort per simulated second.
inline constexpr double kLocomotionEnergyPerEffortSecond = 0.012;

/**
 * @brief Phenotype-derived locomotion capacities and terrain/water tradeoffs.
 */
struct LocomotionTraitsComponent {
    double max_speed{10.0};
    double acceleration{28.0};
    double turn_rate{3.0};
    double braking{36.0};
    double traction{1.0};
    double movement_efficiency{1.0};
    double aquatic_mobility{0.0};
    double slope_penalty{0.35};
    double lateral_power{0.35};
    double wading_depth{0.20};          ///< water shallower than this is walked, not swum
    double transport_cost_scale{1.0};   ///< energy per metre relative to the reference body
};

/**
 * @brief Developed body plan of a creature (documentation/simulation/body_plan.md).
 *
 * Computed once at phenotype build. Lengths in world metres. In neutral
 * morphology mode the physical consequences use the reference body instead,
 * but these fields still describe the creature's own plan.
 */
struct MorphologyComponent {
    double length{0.0};
    double height{0.0};
    double width{0.0};
    double trunk_length{0.0};
    double max_girth{0.0};
    double hip_height{0.0};
    double neck_length{0.0};
    double tail_length{0.0};
    double armour{0.0};
    double mouth{0.5};
    double damage_taken_scale{1.0};  ///< predation damage multiplier from armour
    std::uint8_t segment_count{1};
    std::uint8_t leg_pairs{0};
};

enum class LocomotionMode : std::uint8_t {
    Ground = 0,
    Swimming = 1,
    Airborne = 2,
};

/**
 * @brief Runtime locomotion state used for telemetry and stuck/path diagnostics.
 */
struct LocomotionStateComponent {
    LocomotionMode mode{LocomotionMode::Ground};
    double speed_fraction{0.0};
    double movement_cost_last{0.0};
    double stuck_time_s{0.0};
    double path_efficiency_accum{0.0};
    double water_alignment_accum{0.0};
    std::uint32_t water_alignment_samples{0};
    Vec3 last_position{0.0, 0.0, 0.0};
};

/**
 * @brief Pending actuation commands produced by neural controllers.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Reset every tick by the motor system after applying impulses.
 * @warning Fields are unnormalized; downstream systems must clamp as needed.
 * @threadsafe @notthreadsafe All writes expected on main simulation thread.
 */
struct ActuationComponent {
    /// @brief Desired planar impulse along the X axis (Newton seconds).
    double impulse_x{0.0};
    /// @brief Desired planar impulse along the Z axis (Newton seconds).
    double impulse_z{0.0};
    /// @brief Body-relative turn request in [-1, 1] for locomotion_v1.
    double turn{0.0};
    /// @brief Forward drive request in [0, 1] for locomotion_v1.
    double throttle{0.0};
    /// @brief Braking request in [0, 1] for locomotion_v1.
    double brake{0.0};
    /// @brief Lateral drive request in [-1, 1] for locomotion_v1.
    double strafe{0.0};
    /// @brief Desired normalized movement intensity in [0, 1].
    double desired_speed{0.0};
    /// @brief Indicates whether a jump impulse should be applied.
    bool jump{false};
    /// @brief Request to perform feeding behaviour if available.
    bool eat{false};
    /// @brief Request to attack nearby prey (carnivores only).
    bool attack{false};
    /// @brief Source that last decided the final eat command.
    ActionSource eat_source{ActionSource::None};
    /// @brief Source that last decided or modified movement commands.
    ActionSource move_source{ActionSource::None};
    /// @brief Brain-controlled throttle for skipping updates (frames).
    int update_skip{0};
};

}  // namespace evolution::sim
