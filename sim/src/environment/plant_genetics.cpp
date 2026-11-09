#include "evolution/sim/environment/plant_genetics.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

#include "evolution/sim/environment/plant_structure.h"

namespace evolution::sim {

namespace {

constexpr double kThornRange = 0.6;
constexpr double kMinHeight = 0.05;

// Defence load in [0,1]: share of tissue investment that is defence rather than growth.
[[nodiscard]] double defence_load(double toxicity, double thorns, double hardness, double digestibility) noexcept {
    return 0.40 * toxicity + 0.25 * (thorns / kThornRange) + 0.20 * hardness +
           0.15 * (1.0 - digestibility);
}

[[nodiscard]] double growth_factor(double toxicity, double thorns, double hardness, double digestibility,
                                   double height, const PlantEvolutionConfig& config) noexcept {
    const double defence = 1.0 - std::clamp(config.defence_growth_cost, 0.0, 0.95) *
                                     defence_load(toxicity, thorns, hardness, digestibility);
    return defence * std::pow(std::max(kMinHeight, height), -config.stature_growth_exponent);
}

struct GeneRange {
    double PlantGenome::*gene;
    double lo;
    double hi;
};

constexpr GeneRange kLinearGenes[] = {
    {&PlantGenome::toxicity, 0.0, 1.0},
    {&PlantGenome::thorn_damage, 0.0, kThornRange},
    {&PlantGenome::hardness, 0.0, 1.0},
    {&PlantGenome::digestibility, 0.2, 1.0},
    {&PlantGenome::height, 0.1, 3.0},
    {&PlantGenome::water_affinity, 0.0, 1.0},
    {&PlantGenome::fruit_investment, 0.0, 0.6},
    {&PlantGenome::seed_coat, 0.0, 1.0},
};

// Standard normal from two independent uniforms of the event stream (Box-Muller).
[[nodiscard]] double normal_from(std::uint64_t seed) noexcept {
    const double u1 = std::max(1e-12, unit_from_seed(seed));
    const double u2 = unit_from_seed(seed ^ 0xD1B54A32D192ED03ULL);
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
}

}  // namespace

PlantGenome founder_plant_genome(const PlantSpecies& form, std::uint32_t lineage) noexcept {
    const auto& t = form.traits;
    return PlantGenome{
        .toxicity = t.toxicity,
        .thorn_damage = t.thorn_damage,
        .hardness = t.hardness,
        .digestibility = t.digestibility,
        .energy_density = t.energy_density,
        .height = t.height,
        .water_affinity = t.water_affinity,
        .seed_provision = 1.0,
        .fruit_investment = 0.0,
        .seed_coat = 0.5,
        .lineage = lineage,
        .generation = 0,
    };
}

PlantTraitsComponent derive_plant_traits(const PlantSpecies& form,
                                         const PlantGenome& genome,
                                         const PlantEvolutionConfig& config) noexcept {
    PlantTraitsComponent out{};
    out.ecology = form.traits;  // handling time, regrowth, minimum water stay the form's.
    out.ecology.toxicity = genome.toxicity;
    out.ecology.thorn_damage = genome.thorn_damage;
    out.ecology.hardness = genome.hardness;
    out.ecology.digestibility = genome.digestibility;
    out.ecology.energy_density = genome.energy_density;
    out.ecology.height = genome.height;
    out.ecology.water_affinity = genome.water_affinity;

    const auto& t = form.traits;
    out.growth_multiplier =
        growth_factor(genome.toxicity, genome.thorn_damage, genome.hardness, genome.digestibility,
                      genome.height, config) /
        growth_factor(t.toxicity, t.thorn_damage, t.hardness, t.digestibility, t.height, config);
    const double toxin_n = std::max(0.0, config.toxin_nitrogen_cost);
    out.nitrogen_per_energy_multiplier = (1.0 + toxin_n * genome.toxicity) / (1.0 + toxin_n * t.toxicity);
    out.fruit_investment = genome.fruit_investment;
    out.seed_coat = genome.seed_coat;
    out.matches_form = std::memcmp(&out.ecology, &form.traits, sizeof(PlantSpeciesTraits)) == 0;
    return out;
}

PlantGenome mutate_plant_genome(PlantGenome genome,
                                const PlantEvolutionConfig& config,
                                std::uint64_t seed) noexcept {
    const double p = std::clamp(config.mutation_probability, 0.0, 1.0);
    const double scale = std::max(0.0, config.mutation_scale);
    std::uint64_t stream = mix_seed(seed);
    for (const auto& gene : kLinearGenes) {
        stream = mix_seed(stream);
        if (unit_from_seed(stream) >= p) continue;
        stream = mix_seed(stream);
        double& value = genome.*gene.gene;
        value = std::clamp(value + normal_from(stream) * scale * (gene.hi - gene.lo), gene.lo, gene.hi);
    }
    stream = mix_seed(stream);
    if (unit_from_seed(stream) < p) {
        stream = mix_seed(stream);
        // Seed size is multiplicative: mutate log2(m) by scale * its range (4 doublings).
        const double log_m = std::log2(std::max(0.25, genome.seed_provision)) + normal_from(stream) * scale * 4.0;
        genome.seed_provision = std::clamp(std::exp2(log_m), 0.25, 4.0);
    }
    ++genome.generation;
    return genome;
}

PlantSeedParams plant_seed_params(const PlantSpecies& form, const PlantGenome& genome) noexcept {
    PlantSeedParams params = plant_seed_params(form);
    const double m = genome.seed_provision;
    if (m == 1.0) return params;
    params.seed_cost *= m;
    params.seed_min_energy = std::max(params.seed_min_energy, params.seed_cost);
    params.seed_radius *= 1.0 / std::sqrt(m);
    params.establish_probability = std::clamp(params.establish_probability * std::pow(m, 0.4), 0.02, 0.98);
    return params;
}

double plant_seed_interval(const PlantSpecies& form, const PlantGenome& genome) noexcept {
    return genome.seed_provision == 1.0 ? form.seed_interval : form.seed_interval * genome.seed_provision;
}

PlantSpeciesTraits fruit_traits(const PlantSpeciesTraits& plant) noexcept {
    PlantSpeciesTraits fruit = plant;
    fruit.toxicity = 0.0;
    fruit.thorn_damage = 0.0;
    fruit.hardness = 0.05;
    fruit.digestibility = 0.95;
    fruit.energy_density = 1.3;
    fruit.handling_time = 0.2;
    return fruit;
}

void emplace_plant_genetics(entt::registry& registry,
                            entt::entity plant,
                            const PlantSpecies& form,
                            const PlantGenome& genome,
                            const PlantEvolutionConfig& config) {
    registry.emplace_or_replace<PlantGenome>(plant, genome);
    registry.emplace_or_replace<PlantTraitsComponent>(plant, derive_plant_traits(form, genome, config));
}

}  // namespace evolution::sim
