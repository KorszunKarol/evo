#pragma once

#include <cstdint>
#include <vector>

namespace evolution::sim {

/**
 * @brief Tracks lifecycle progression, stage state, and stage-driven gating data.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1) access; gate multipliers scale with module count.
 * @note Updated each tick to reflect age-based stage transitions.
 * @warning Gate multiplier vector resizes when module counts change.
 * @threadsafe @notthreadsafe Mutate only on the simulation thread.
 */
struct LifecycleComponent {
    /// @brief Accumulated age in simulation seconds.
    double age{0.0};
    /// @brief Baseline maximum energy prior to stage scaling.
    double base_max_energy{0.0};
    /// @brief Baseline metabolic drain prior to stage scaling.
    double base_basal_rate{0.0};
    /// @brief Current energy scaling factor applied to metabolism capacities.
    double energy_scale{1.0};
    /// @brief Current size scaling factor (hint for future rendering/physics scaling).
    double size_scale{1.0};
    /// @brief Maximum stage age used for normalising age fraction (seconds).
    double max_stage_age{60.0};
    /// @brief Active life stage index derived from genome life stage table.
    std::uint32_t stage_index{0};
    /// @brief Indicates whether reproduction is permitted in the current stage.
    bool reproduction_allowed{true};
    /// @brief Per-module gate multiplier applied post-gating network.
    std::vector<double> gate_multipliers{};
};

}  // namespace evolution::sim
