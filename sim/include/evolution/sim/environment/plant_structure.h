#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

#include "evolution/sim/environment/environment.h"

namespace evolution::sim {

struct PlantDimensions {
    double height{0.0};
    double crown_radius{0.0};
    double foliage{0.0};
    double leaf_area{0.0};
};

// Development records funded growth history, not an additional energy stock.
// Grazing removes foliage; it does not reverse established crown development.
[[nodiscard]] inline PlantDimensions plant_dimensions(const PlantComponent& plant,
                                                      const PlantSpecies& species) noexcept {
    const double size = std::sqrt(std::clamp(plant.development, 0.01, 1.0));
    const double foliage = plant.alive && plant.max_energy > 0.0
                               ? std::clamp(plant.energy / plant.max_energy, 0.0, 1.0)
                               : 0.0;
    const double crown = species.crown_radius * size;
    return {species.traits.height * size, crown, foliage,
            std::numbers::pi_v<double> * crown * crown * foliage};
}

// Used by bootstrap, recruitment, and god commands so every plant has the same
// reproductive contract. Forced placement remains an explicit god-tool option.
[[nodiscard]] inline PlantSeedParams plant_seed_params(const PlantSpecies& species) noexcept {
    return {.seed_min_energy = std::max(1.0, species.max_energy * 0.6),
            .seed_cost = std::max(0.5, species.max_energy * 0.25),
            .seed_radius = species.seed_radius,
            .establish_probability = species.establish_prob};
}

}  // namespace evolution::sim
