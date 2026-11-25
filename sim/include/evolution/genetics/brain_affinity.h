/**
 * @file brain_affinity.h
 * @brief Dominant-channel developmental receptor-ligand bilateral CTRNN genome & compiled CSR runtime.
 */

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "evolution/genetics/rng.h"
#include "evolution/sim/brain_contract.h"
#include "genome_generated.h"

namespace evolution::genetics {

inline constexpr std::uint8_t kDefaultAffinityHiddenPairs = 6;
inline constexpr std::uint8_t kDefaultAffinityDim = 8;  ///< 4 symmetric [0..3], 4 antisymmetric [4..7]
inline constexpr std::size_t kAffinityModCount = 4;     ///< hunger, thirst, valence (intake-pain), pain
inline constexpr std::size_t kAffinityCurlCount = 6;    ///< upper triangle of one 4x4 skew curl block
inline constexpr std::size_t kAffinityProbeCount = 8;   ///< canonical sensory histories in the signature

/// Quantized motor outputs of the 8 canonical probes, [probe * 8 + output] in [0, 255].
using AffinityBehavioralSignature = std::array<std::uint8_t, kAffinityProbeCount * sim::kBilateralOutputCount>;

struct AffinityBrainStats {
    std::uint32_t physical_synapses{0};
    std::uint32_t plastic_synapses{0};
    std::uint32_t hidden_units{0};
    std::uint32_t active_channels{0};
    double metabolic_cost{0.0};
};

struct CompiledAffinityEdge {
    std::uint16_t src{0};
    std::uint8_t channel{0};
    std::uint8_t flags{0};
    float w0{0.0f};
};

/// Immutable per-genome compiled CSR brain (cached by GenomeId, thread-safe read-only).
struct CompiledAffinityBrain {
    std::uint16_t input_count{sim::kBilateralInputCount};
    std::uint16_t hidden_count{kDefaultAffinityHiddenPairs * 2};
    std::uint16_t output_count{sim::kBilateralOutputCount};
    std::uint8_t affinity_dim{kDefaultAffinityDim};

    std::uint16_t non_input_count() const noexcept { return static_cast<std::uint16_t>(hidden_count + output_count); }
    std::uint16_t total_node_count() const noexcept {
        return static_cast<std::uint16_t>(input_count + hidden_count + output_count);
    }

    // Destination-ordered CSR over non-input rows [0..non_input_count):
    // rows [0..hidden_count) are bilateral hidden pairs (2k = L, 2k+1 = R),
    // rows [hidden_count..hidden_count+output_count) are outputs [0..output_count).
    std::vector<std::uint32_t> row_ptr{};
    std::vector<CompiledAffinityEdge> edges{};

    std::vector<float> biases{};  // size = non_input_count
    std::vector<float> taus{};    // size = non_input_count
    std::vector<std::int8_t> node_side{};  // -1 L, 0 mid, +1 R

    // Slow midline internal modulators (4)
    std::array<float, kAffinityModCount> mod_bias{};
    std::array<float, kAffinityModCount> mod_tau{};

    // Per-channel neuromodulation & opt-in 3-factor associative plasticity
    std::array<float, 8> ch_base{};
    std::array<float, 32> ch_u{};     // [ch * 4 + m]
    std::array<float, 8> ch_eta{};
    std::array<std::uint8_t, 8> ch_lmod{};
    std::array<float, 8> ch_lam{};
    std::array<float, 8> ch_tau_e{};
    bool has_mod_u{false};
    std::uint8_t plastic_channel_mask{0};

    // Unsigned input affinity magnitudes for symmetric channel presence p_c (bias-free, size input_count * dim)
    std::vector<float> in_abs_tx{};

    AffinityBrainStats stats{};

    /// What the brain does, not what its genes are: final outputs after each canonical probe.
    AffinityBehavioralSignature behavioral_signature{};
};

/// Inline per-entity runtime state for an AffinityBrain (no heap allocations).
struct AffinityBrainState {
    static constexpr std::size_t kMaxNonInput = 32;
    static constexpr std::size_t kMaxChannels = 8;

    std::array<float, kMaxNonInput> x{};
    std::array<float, kAffinityModCount> mod{};
    std::array<float, kMaxChannels> elig{};
    std::array<float, kMaxChannels> v{};
    float last_energy_frac{-1.0f};
    float last_health_frac{-1.0f};
    float intake_trace{0.0f};
    float pain_trace{0.0f};
};

/// Enforce exact bilateral reflection symmetry in-place on canonical AffinityBrainT genes.
void EnforceAffinitySymmetry(evolution::genome::AffinityBrainT& brain) noexcept;

/// Build a founder AffinityBrainT with minimal diet-aware reflexes (reach -> eat/attack, contact
/// avoidance, readiness -> courtship, steering toward the diet's visual target) and ZERO weights on
/// every scent, wind, cover and other unwired cue.
[[nodiscard]] evolution::genome::AffinityBrainT CreateFounderAffinityBrain(
    Pcg32& rng, bool seed_scent_signal1 = false, bool is_carnivore = false,
    bool raw_optics = false);

/// Pair-aligned, channel-coherent sexual crossover preserving exact 0.00e+00 bilateral symmetry.
[[nodiscard]] evolution::genome::AffinityBrainT CrossoverAffinityBrain(
    const evolution::genome::AffinityBrainT& a,
    const evolution::genome::AffinityBrainT& b,
    Pcg32& rng);

/// Deterministic mutation preserving exact 0.00e+00 bilateral symmetry. With `curl_enabled` false
/// the curl genes are held at 0 while drawing the same random numbers, so a curl-off run consumes
/// the identical RNG stream as its curl-on twin.
void MutateAffinityBrain(evolution::genome::AffinityBrainT& brain,
                         double rate_scale,
                         double sigma_scale,
                         Pcg32& rng,
                         bool curl_enabled = true) noexcept;

/// Symmetric compatibility distance between two AffinityBrains (for speciation).
[[nodiscard]] double AffinityBrainDistance(const evolution::genome::AffinityBrain& a,
                                           const evolution::genome::AffinityBrain& b) noexcept;

/// Compute physical synapse & metabolic cost statistics directly from table or object API.
[[nodiscard]] AffinityBrainStats ComputeAffinityBrainStats(const evolution::genome::AffinityBrain* brain) noexcept;
[[nodiscard]] AffinityBrainStats ComputeAffinityBrainStats(const evolution::genome::AffinityBrainT* brain) noexcept;

/// Compile immutable dominant-channel CSR runtime from FlatBuffer table (call once per GenomeId).
/// With `curl_enabled` false the curl genes are ignored (J = 0).
[[nodiscard]] CompiledAffinityBrain CompileAffinityBrain(const evolution::genome::AffinityBrain& brain,
                                                         bool curl_enabled = true);
[[nodiscard]] CompiledAffinityBrain CompileAffinityBrain(const evolution::genome::AffinityBrainT& brain,
                                                         bool curl_enabled = true);

/// Normalized L1 between behavioral signatures, in [0, 1]: 0 for brains that act identically on
/// every canonical probe, whatever their genes. A metric (symmetric, triangle inequality).
[[nodiscard]] double AffinityBehavioralDistance(const AffinityBehavioralSignature& a,
                                                const AffinityBehavioralSignature& b) noexcept;
[[nodiscard]] double AffinityBehavioralDistance(const CompiledAffinityBrain& a,
                                                const CompiledAffinityBrain& b) noexcept;

/// Per-channel multiplicative gains g_c = clip(base + U @ mod + v, -2, 2); an edge's effective weight is w0 * g_c.
[[nodiscard]] std::array<float, 8> AffinityChannelGains(const CompiledAffinityBrain& compiled,
                                                        const AffinityBrainState& state) noexcept;

/// Step one entity's compiled AffinityBrain synchronously by `dt` seconds (zero allocation, thread-safe).
void StepAffinityBrain(const CompiledAffinityBrain& compiled,
                       AffinityBrainState& state,
                       std::span<const float, sim::kBilateralInputCount> inputs,
                       float dt,
                       std::span<float, sim::kBilateralOutputCount> outputs_out,
                       sim::BrainContractVersion contract = sim::BrainContractVersion::SemanticV0) noexcept;

}  // namespace evolution::genetics
