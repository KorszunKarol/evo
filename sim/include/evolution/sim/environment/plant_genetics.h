#pragma once

#include <cstdint>

#include <entt/entt.hpp>

#include "evolution/sim/components/plant.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/evolution_tuning.h"

namespace evolution::sim {

/// Founders copy their growth form's template, so phenotype == template exactly.
[[nodiscard]] PlantGenome founder_plant_genome(const PlantSpecies& form, std::uint32_t lineage) noexcept;

/// Phenotype and economics of one plant. Every multiplier is a ratio against the growth
/// form's template evaluated with the same expression, so a founder's are exactly 1.
[[nodiscard]] PlantTraitsComponent derive_plant_traits(const PlantSpecies& form,
                                                       const PlantGenome& genome,
                                                       const PlantEvolutionConfig& config) noexcept;

/// Child genome: each gene mutates with config.mutation_probability (Gaussian, clamped to
/// the gene's range; seed provision mutates in log space). Deterministic in `seed`.
[[nodiscard]] PlantGenome mutate_plant_genome(PlantGenome genome,
                                              const PlantEvolutionConfig& config,
                                              std::uint64_t seed) noexcept;

/// Seed strategy (Smith-Fretwell): provision m scales seed cost and interval by m (same seed
/// energy flux), establishment by m^0.4 and wind dispersal radius by m^-0.5.
[[nodiscard]] PlantSeedParams plant_seed_params(const PlantSpecies& form, const PlantGenome& genome) noexcept;
[[nodiscard]] double plant_seed_interval(const PlantSpecies& form, const PlantGenome& genome) noexcept;

/// Fruit is undefended, easily digested tissue.
[[nodiscard]] PlantSpeciesTraits fruit_traits(const PlantSpeciesTraits& plant) noexcept;

/// Water availability a plant grows best at. Affinity places it on the inland-to-aquatic
/// gradient: 0 = inland soil at field capacity (about 0.35, where rained soil settles), 1 =
/// standing water. Read as the optimum itself, affinity 0 put dryland plants' optimum below their
/// own drought threshold, and normal rain stressed them.
[[nodiscard]] inline double preferred_water_availability(double water_affinity) noexcept {
    return 0.35 + 0.65 * std::clamp(water_affinity, 0.0, 1.0);
}

/// Habitat match of a site for a plant preferring `water_affinity` (1 = ideal).
[[nodiscard]] inline double water_habitat_match(double availability, double water_affinity) noexcept {
    const double mismatch = (availability - preferred_water_availability(water_affinity)) / 0.42;
    return std::exp(-2.0 * mismatch * mismatch);
}

/// A plant's realised ecology: its own traits, or its growth form's template for plants
/// created without genetics (test fixtures, legacy states).
[[nodiscard]] inline const PlantSpeciesTraits& plant_ecology_traits(const entt::registry& registry,
                                                                    entt::entity plant,
                                                                    const PlantSpecies& form) noexcept {
    const auto* own = registry.try_get<PlantTraitsComponent>(plant);
    return own != nullptr ? own->ecology : form.traits;
}

/// Attach genome and derived traits (bootstrap, seeding, dispersal, god tool).
void emplace_plant_genetics(entt::registry& registry,
                            entt::entity plant,
                            const PlantSpecies& form,
                            const PlantGenome& genome,
                            const PlantEvolutionConfig& config);

/// SplitMix64 finaliser: deterministic per-event random streams without shared RNG state.
[[nodiscard]] constexpr std::uint64_t mix_seed(std::uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}
[[nodiscard]] constexpr double unit_from_seed(std::uint64_t x) noexcept {
    return static_cast<double>(mix_seed(x) >> 11U) * 0x1.0p-53;
}

}  // namespace evolution::sim
