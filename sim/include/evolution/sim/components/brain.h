#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace evolution::sim {

///
/// @brief Simple spatial memory for learned food-seeking and threat avoidance.
///
/// @note Updated by FeedingSystem (successful feeds) and BrainInferenceSystem
///       (threat perception). Read by BrainInferenceSystem as extra inputs.
/// @notthreadsafe Mutated on simulation thread only.
struct MemoryComponent {
    /// @brief Heading-relative bearing to last food source, normalized [-1, 1].
    double last_feed_bearing{0.0};
    /// @brief Raw ticks since last successful feeding.
    std::uint32_t ticks_since_feed{0};
    /// @brief Heading-relative bearing to last threat, normalized [-1, 1].
    double last_threat_bearing{0.0};
};

/// Inline per-entity AffinityBrain state.
struct AffinityBrainStateComponent {
    static constexpr std::size_t kMaxNonInput = 32;
    static constexpr std::size_t kMaxChannels = 8;
    static constexpr std::size_t kModCount = 4;

    std::array<float, kMaxNonInput> x{};
    std::array<float, kModCount> mod{};
    std::array<float, kMaxChannels> elig{};
    std::array<float, kMaxChannels> v{};
    float last_energy_frac{-1.0f};
    float last_health_frac{-1.0f};
    float intake_trace{0.0f};
    float pain_trace{0.0f};
};

/**
 * @brief Runtime metadata for the brain controller attached to an entity.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Maintains timing information for inference scheduling.
 * @threadsafe @notthreadsafe.
 */
struct BrainComponent {
    /// @brief Number of sensor inputs consumed by the brain.
    std::uint32_t input_count{0};
    /// @brief Number of actuation outputs produced by the brain.
    std::uint32_t output_count{0};
    /// @brief Target interval between inference updates in seconds.
    double update_interval{0.1};
    /// @brief Accumulated time since the last inference step.
    double accumulator{0.0};
    /// @brief Structural counts for complexity telemetry.
    std::uint32_t modules{0};
    std::uint32_t hidden_units{0};
    std::uint32_t connections{0};
};

}  // namespace evolution::sim
