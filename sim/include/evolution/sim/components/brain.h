#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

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

enum class BrainOption : std::uint8_t {
    ForageHere = 0,
    LeavePatch = 1,
    TravelToMemory = 2,
    AvoidDanger = 3,
    Explore = 4,
};

struct BrainRuntimeMemoryComponent {
    static constexpr std::size_t kHiddenSize = 16;
    std::array<double, kHiddenSize> hidden{};
};

/// Inline per-entity state for BrainComponent::Kind::Affinity (zero heap allocation).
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

struct BrainPredictionMemoryComponent {
    bool has_pending{false};
    std::uint64_t predicted_tick{0};
    std::uint64_t due_tick{0};
    double predicted_energy{0.0};
    double predicted_food_gain{0.0};
    double predicted_hazard{0.0};
    double predicted_patch_value{0.0};
    double predicted_local_plant_density{0.0};
    double predicted_alive{1.0};
    double baseline_energy{0.0};
    double baseline_damage{0.0};
    double baseline_patch_value{0.0};
    double baseline_local_plant_density{0.0};
};

struct BrainOptionStateComponent {
    BrainOption current{BrainOption::ForageHere};
    double age_s{0.0};
    double strength{0.0};
    double forage_here{0.0};
    double leave_patch{0.0};
    double travel_to_memory{0.0};
    double avoid_danger{0.0};
    double explore{0.0};
};

/**
 * @brief Runtime metadata for the brain controller attached to an entity.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Maintains timing information for inference scheduling.
 * @warning Acts as a handle into backend storage buffers; do not mutate indiscriminately.
 * @threadsafe @notthreadsafe.
 */
struct BrainComponent {
    /// @brief Enumerates supported brain execution backends.
    enum class Kind : std::uint8_t {
        MLP,
        NEAT,
        EvoRnn,
        Affinity,
    };

    /// @brief Selected backend for runtime inference.
    Kind kind{Kind::MLP};
    /// @brief Number of sensor inputs consumed by the brain.
    std::uint32_t input_count{0};
    /// @brief Number of actuation outputs produced by the brain.
    std::uint32_t output_count{0};
    /// @brief Target interval between inference updates in seconds.
    double update_interval{0.1};
    /// @brief Accumulated time since the last inference step.
    double accumulator{0.0};
    /// @brief Index into backend-specific storage buffers (future batching).
    std::uint32_t storage_index{std::numeric_limits<std::uint32_t>::max()};
    /// @brief Structural size summed over brain modules, set at phenotype build
    /// (telemetry complexity: hidden units = MLP hidden layers + NEAT hidden nodes +
    /// recurrent units; connections = weights / enabled NEAT connections).
    std::uint32_t modules{0};
    std::uint32_t hidden_units{0};
    std::uint32_t connections{0};
};

}  // namespace evolution::sim
