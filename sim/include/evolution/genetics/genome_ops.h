/**
 * @file genome_ops.h
 * @brief Mutation, crossover, and distance metrics for genomes.
 */

#pragma once

#include <cstdint>
#include <optional>

#include "evolution/genetics/genome_types.h"
#include "evolution/genetics/rng.h"
#include "genome_generated.h"

namespace evolution::genetics {

/**
 * @brief Configuration parameters controlling stochastic genetic operations.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Values tuned for prototype populations; expect future iteration.
 * @warning Rates outside [0,1] lead to undefined behaviour in mutation routines.
 * @threadsafe @notthreadsafe Mutate values only on simulation thread.
 */
/// How speciation measures the distance between two AffinityBrains.
enum class AffinityDistanceMode : std::uint8_t {
    Expressed,   ///< L1 over expressed genes (AffinityBrainDistance).
    Behavioral,  ///< L1 over the canonical-probe behavioral signature.
};

struct ReproConfig {
    double mutate_rate_struct{0.05};
    double mutate_rate_param{0.2};
    double weight_sigma{0.2};
    double mutation_rate_scale{1.0};
    double mutation_sigma_scale{1.0};
    double neat_excess_weight{1.0};
    double neat_disjoint_weight{1.0};
    double neat_weight_diff_weight{0.4};
    double neat_body_weight{0.3};
    double immune_receptor_bit_mutation_probability{0.0001};
    double immune_investment_mutation_probability{0.2};
    double immune_investment_mutation_sigma{0.02};
    /// Additive mutation of the reserve horizon gene (seconds), reflected at 0. Zero keeps it fixed.
    double reserve_horizon_mutation_sd_s{0.0};
    /// EVOL_BRAIN_CURL: false holds the AffinityBrain curl genes at 0 (same RNG draws).
    bool affinity_curl{true};
    /// EVOL_BRAIN_DISTANCE_MODE.
    AffinityDistanceMode affinity_distance_mode{AffinityDistanceMode::Expressed};
};

/// Legacy genomes express id-derived receptors without rewriting their stored bytes.
[[nodiscard]] HostImmunityGenes ReadImmunityGenes(const evolution::genome::Genome& genome) noexcept;
[[nodiscard]] HostImmunityGenes ReadImmunityGenes(const evolution::genome::GenomeT& genome) noexcept;

/// Materialize legacy genes before disease-enabled reproduction so receptors are inherited.
void EnsureImmunityGenes(evolution::genome::GenomeT& genome);

/**
 * @brief Apply deterministic mutation to a genome.
 * @param genome Source genome object (consumed by value).
 * @param config Mutation configuration parameters.
 * @param seed Deterministic seed for RNG.
 * @return Mutated genome object.
 * @throws None.
 * @complexity O(N) where N equals genome weight count.
 * @note The returned genome has id cleared to 0; callers must re-hash via storage insertion.
 * @warning Placeholder implementation performs minimal jitter; future milestones extend behaviour.
 * @threadsafe @notthreadsafe.
 */
[[nodiscard]] evolution::genome::GenomeT mutate(evolution::genome::GenomeT genome,
                                                const ReproConfig& config,
                                                std::uint64_t seed) noexcept;

/**
 * @brief Combine two parent genomes using deterministic crossover.
 * @param a First parent genome.
 * @param b Second parent genome.
 * @param config Reproduction configuration.
 * @param seed Deterministic RNG seed.
 * @return Offspring genome with id cleared.
 * @throws None.
 * @complexity O(N) with N = max(a.metric, b.metric).
 * @note A seeded coin picks the primary parent (body plan base, brain kind, NEAT
 *       topology). No fitness score is consulted: selection acts only through
 *       who survives and breeds.
 * @threadsafe @notthreadsafe.
 */
[[nodiscard]] evolution::genome::GenomeT crossover(const evolution::genome::GenomeT& a,
                                                   const evolution::genome::GenomeT& b,
                                                   const ReproConfig& config,
                                                   std::uint64_t seed) noexcept;

/**
 * @brief Compute compatibility distance between two genomes for speciation.
 * @param a First genome (immutable table view).
 * @param b Second genome.
 * @param config Configuration weights.
 * @param affinity_brain_distance Replaces the AffinityBrain gene distance when both top-level
 *        brains are AffinityBrains (the behavioral distance, which the caller caches).
 * @return Symmetric non-negative distance metric.
 * @throws None.
 * @complexity O(N + M) where N/M correspond to edge counts of each genome.
 * @note Placeholder returns zero for identical brain kinds and unity otherwise.
 * @warning Will be replaced with full NEAT distance metric in Task 4.
 * @threadsafe @notthreadsafe.
 */
[[nodiscard]] double compatibility_distance(const evolution::genome::Genome& a,
                                            const evolution::genome::Genome& b,
                                            const ReproConfig& config,
                                            std::optional<double> affinity_brain_distance = std::nullopt) noexcept;

}  // namespace evolution::genetics

