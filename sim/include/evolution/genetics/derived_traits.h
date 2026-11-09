/**
 * @file derived_traits.h
 * @brief Helper functions computing phenotype traits from genomes.
 */

#pragma once

#include "evolution/genetics/genome_types.h"
#include "genome_generated.h"

namespace evolution::genetics {

/// Linear cost anchored to the fixed 0.1 energy/s body floor: founder investment
/// 0.2 pays 0.01/s (10% of that reference), independent of surviving populations.
[[nodiscard]] double ComputeImmuneMaintenance(double investment) noexcept;

/**
 * @brief Derive physical and metabolic traits from an immutable genome table.
 * @param genome FlatBuffers table view of the genome.
 * @return Deterministic trait bundle used by phenotype builder.
 * @throws None.
 * @complexity O(N) where N equals number of brain weights/edges.
 * @note Does not mutate the provided genome; safe for shared usage.
 * @warning Expects validated genome contents; undefined behaviour otherwise.
 * @threadsafe @notthreadsafe Input pointer is read-only yet not synchronized.
 */
[[nodiscard]] DerivedTraits ComputeDerivedTraits(const evolution::genome::Genome& genome) noexcept;

/**
 * @brief Derive traits from a mutable native genome object.
 * @param genome Native C++ object produced by FlatBuffers object API.
 * @return Deterministic trait bundle.
 * @throws None.
 * @complexity O(N) with N mirroring the serialized form.
 * @note Convenience overload for callers constructing genomes via object API.
 * @warning The object must respect schema invariants; no validation performed.
 * @threadsafe @notthreadsafe.
 */
[[nodiscard]] DerivedTraits ComputeDerivedTraits(const evolution::genome::GenomeT& genome) noexcept;

/**
 * @brief Replace the body-plan-dependent traits (mass, basal rate, size latents)
 *        with those of the reference body at the same tissue density.
 * @note Used by the neutral-morphology control so a plan has no physical effect.
 */
[[nodiscard]] DerivedTraits WithReferenceBody(DerivedTraits traits, double mass_density) noexcept;

}  // namespace evolution::genetics


