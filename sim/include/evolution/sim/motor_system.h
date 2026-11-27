/**
 * @file motor_system.h
 * @brief Converts brain thrust, turn and brake into BiomechanicsV2 locomotion.
 */

#pragma once

#include <string_view>

#include "evolution/sim/scheduler.h"

namespace evolution::sim {

/**
 * @brief Applies forces/impulses based on brain outputs and charges metabolic cost.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity Construction is O(1).
 * @note Designed to run immediately after BrainInferenceSystem.
 * @warning Not thread-safe; operates on mutable ECS state.
 * @threadsafe @notthreadsafe.
 */
class MotorSystem final : public ISystem {
public:
    /**
     * @brief Apply forces derived from ActuationComponent and deduct energy cost.
     * @param context SimulationContext& Supplies registry and timestep.
     * @return None.
     * @throws None.
     * @complexity O(N) where N equals number of active actuators.
     * @note Resets actuation commands after application.
     * @warning Requires single-thread execution due to shared registry mutation.
     * @threadsafe @notthreadsafe.
     */
    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;

    /**
     * @brief Human-readable system label.
     * @param None.
     * @return std::string_view Constant literal.
     * @throws None.
     * @complexity O(1).
     * @note Used by diagnostics/logging.
     * @warning None.
     * @threadsafe Thread-safe for concurrent reads.
     */
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "motor";
};

}  // namespace evolution::sim
