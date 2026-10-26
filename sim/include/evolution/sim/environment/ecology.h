#pragma once

#include <algorithm>
#include <cmath>

#include "evolution/sim/components.h"
#include "evolution/sim/environment/environment.h"

namespace evolution::sim {

[[nodiscard]] inline std::uint8_t
resource_bucket_for_species(const PlantSpecies& species) noexcept {
    return static_cast<std::uint8_t>(species.resource_bucket);
}

struct FeedingCompatibility {
    double access{0.0};
    double base_transfer{0.0};
    double gross_gain{0.0};
    double handling_cost{0.0};
    double toxin_damage{0.0};
    double thorn_damage{0.0};
    double net_gain{0.0};
};

[[nodiscard]] inline double ecology_sigmoid(double x) noexcept {
    x = std::clamp(x, -20.0, 20.0);
    return 1.0 / (1.0 + std::exp(-x));
}

[[nodiscard]] inline double ecological_trait_distance_sq(const EcologicalTraitComponent& a,
                                                         const EcologicalTraitComponent& b) noexcept {
    const auto sq = [](double v) noexcept { return v * v; };
    return sq(a.reach - b.reach) +
           sq(a.bite_force - b.bite_force) +
           sq(a.gut_efficiency - b.gut_efficiency) +
           sq(a.detox_capacity - b.detox_capacity) +
           sq(a.armor - b.armor) +
           sq(a.water_mobility - b.water_mobility) +
           sq(a.movement_efficiency - b.movement_efficiency) +
           sq(a.sensory_acuity - b.sensory_acuity) +
           sq(a.niche_width - b.niche_width) +
           0.75 * sq(a.resource_specialization - b.resource_specialization) +
           0.5 * sq(a.danger_memory_sensitivity - b.danger_memory_sensitivity) +
           0.5 * sq(a.grazing_memory_avoidance - b.grazing_memory_avoidance) +
           0.5 * sq(a.corpse_nutrient_attraction - b.corpse_nutrient_attraction) +
           0.35 * sq(a.traffic_following_bias - b.traffic_following_bias) +
           0.5 * sq(a.memory_gradient_following - b.memory_gradient_following) +
           0.35 * sq(a.exploration_when_memory_flat - b.exploration_when_memory_flat);
}

[[nodiscard]] inline double compute_access_score(const EcologicalTraitComponent& creature,
                                                 const PlantSpeciesTraits& plant) noexcept {
    constexpr double w_reach = 1.25;
    constexpr double w_bite = 1.00;
    constexpr double w_detox = 1.20;
    constexpr double w_water = 0.90;
    constexpr double w_gut = 0.80;
    const double defense_pressure =
        std::clamp(0.50 * std::max(0.0, plant.hardness) +
                       0.55 * std::max(0.0, plant.toxicity) +
                       0.35 * std::max(0.0, plant.thorn_damage),
                   0.0,
                   2.5);
    const double soft_pressure =
        std::clamp(1.0 - defense_pressure + std::max(0.0, plant.digestibility - 1.0) * 0.35,
                   0.0,
                   1.5);
    const double specialization = std::clamp(creature.resource_specialization, -1.0, 1.0);
    const double specialist_match = specialization * (defense_pressure - soft_pressure);
    const double generalist_buffer =
        std::max(0.0, creature.niche_width - 1.0) * 0.22 * (1.0 - std::min(1.0, defense_pressure));
    const double x =
        w_reach * (creature.reach - plant.height) +
        w_bite * (creature.bite_force - plant.hardness) +
        w_detox * (creature.detox_capacity - plant.toxicity) +
        w_water * (creature.water_mobility - plant.water_affinity) +
        w_gut * (creature.gut_efficiency - (1.0 - plant.digestibility)) +
        0.85 * specialist_match + generalist_buffer;
    return ecology_sigmoid(x);
}

// Authoritative V2 policy shared by feeding prediction and actual digestion.
[[nodiscard]] inline double compute_v2_assimilation_efficiency(
    const EcologicalTraitComponent& creature,
    const PlantSpeciesTraits& plant) noexcept {
    const double defense_pressure =
        std::clamp(0.50 * std::max(0.0, plant.hardness) +
                       0.55 * std::max(0.0, plant.toxicity) +
                       0.35 * std::max(0.0, plant.thorn_damage),
                   0.0,
                   2.5);
    const double specialization =
        std::clamp(creature.resource_specialization, -1.0, 1.0);
    const double specialization_efficiency = std::clamp(
        1.0 + std::max(0.0, specialization) * std::min(1.0, defense_pressure) * 0.12 -
            std::max(0.0, -specialization) * std::min(1.0, defense_pressure) * 0.16,
        0.65,
        1.15);
    const double digestibility_efficiency =
        std::clamp(std::max(0.0, plant.digestibility) / 1.35, 0.05, 0.98);
    const double gut_efficiency =
        std::clamp(std::max(0.0, creature.gut_efficiency) / 1.25, 0.20, 1.0);
    return std::clamp(
        digestibility_efficiency * (0.55 + 0.45 * gut_efficiency) *
            specialization_efficiency,
        0.05,
        0.95);
}

[[nodiscard]] inline FeedingCompatibility compute_trait_mediated_feeding(
    const EcologicalTraitComponent& creature,
    const PlantSpeciesTraits& plant,
    double plant_energy,
    double feeding_rate,
    double dt) noexcept {
    FeedingCompatibility out{};
    out.access = compute_access_score(creature, plant);
    const double defense_pressure =
        std::clamp(0.50 * std::max(0.0, plant.hardness) +
                       0.55 * std::max(0.0, plant.toxicity) +
                       0.35 * std::max(0.0, plant.thorn_damage),
                   0.0,
                   2.5);
    const double soft_pressure =
        std::clamp(1.0 - defense_pressure + std::max(0.0, plant.digestibility - 1.0) * 0.35,
                   0.0,
                   1.5);
    const double specialization = std::clamp(creature.resource_specialization, -1.0, 1.0);
    const double soft_efficiency =
        std::clamp(1.0 - std::max(0.0, specialization) * soft_pressure * 0.36 +
                       std::max(0.0, -specialization) * soft_pressure * 0.16,
                   0.55,
                   1.20);
    const double defended_efficiency =
        std::clamp(1.0 + std::max(0.0, specialization) * std::min(1.0, defense_pressure) * 0.22 -
                       std::max(0.0, -specialization) * std::min(1.0, defense_pressure) * 0.34,
                   0.55,
                   1.22);
    const double specialization_efficiency =
        std::clamp(soft_efficiency * defended_efficiency, 0.45, 1.30);
    out.base_transfer = std::clamp(std::min(plant_energy, feeding_rate * dt), 0.0, plant_energy);
    out.gross_gain = out.base_transfer *
                     std::max(0.0, plant.energy_density) *
                     std::clamp(plant.digestibility, 0.0, 2.0) *
                     out.access *
                     std::max(0.0, creature.gut_efficiency) *
                     specialization_efficiency;
    out.handling_cost = std::max(0.0, plant.handling_time) *
                        std::max(0.0, plant.hardness - creature.bite_force) *
                        std::max(0.0, dt);
    out.toxin_damage = std::max(0.0, plant.toxicity) *
                       std::max(0.0, plant.toxicity - creature.detox_capacity) *
                       out.base_transfer;
    out.thorn_damage = std::max(0.0, plant.thorn_damage) *
                       std::max(0.0, 1.0 - creature.armor) *
                       out.base_transfer;
    out.net_gain = std::max(0.0, out.gross_gain - out.handling_cost);
    return out;
}

[[nodiscard]] inline FeedingCompatibility compute_v2_trait_mediated_feeding(
    const EcologicalTraitComponent& creature,
    const PlantSpeciesTraits& plant,
    double plant_energy,
    double feeding_rate,
    double dt) noexcept {
    FeedingCompatibility out{};
    out.access = compute_access_score(creature, plant);

    // In V2, PlantComponent::energy is already chemical energy. Density changes
    // harvest throughput; it never multiplies an energy debit into a larger credit.
    const double harvest_density =
        std::clamp(std::max(0.0, plant.energy_density), 0.35, 1.65);
    const double potential_harvest =
        std::max(0.0, feeding_rate) * std::max(0.0, dt) * harvest_density;
    const double harvest_access = std::sqrt(std::clamp(out.access, 0.0, 1.0));
    out.base_transfer = std::clamp(
        std::min(std::max(0.0, plant_energy), potential_harvest * harvest_access),
        0.0,
        std::max(0.0, plant_energy));

    const double assimilation_efficiency =
        compute_v2_assimilation_efficiency(creature, plant);

    out.gross_gain = out.base_transfer * assimilation_efficiency;
    out.handling_cost = std::max(0.0, plant.handling_time) *
                        std::max(0.0, plant.hardness - creature.bite_force) *
                        std::max(0.0, dt) * out.access;
    out.toxin_damage = std::max(0.0, plant.toxicity) *
                       std::max(0.0, plant.toxicity - creature.detox_capacity) *
                       out.base_transfer;
    out.thorn_damage = std::max(0.0, plant.thorn_damage) *
                       std::max(0.0, 1.0 - creature.armor) * out.base_transfer;
    out.net_gain = std::min(
        out.base_transfer,
        std::max(0.0, out.gross_gain - out.handling_cost));
    return out;
}

[[nodiscard]] inline double competition_multiplier(double pressure,
                                                   double alpha_competition = 0.08) noexcept {
    return 1.0 / (1.0 + std::max(0.0, alpha_competition) * std::max(0.0, pressure));
}

}  // namespace evolution::sim
