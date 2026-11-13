#pragma once

#include <array>
#include <cstdint>
#include <entt/entity/entity.hpp>
#include "evolution/sim/components/core.h"

namespace evolution::sim {

///
/// @brief Declares that an entity attempts to feed from nearby plants each tick.
///
/// @note Brain-controlled herbivores require a fresh or recent decision.eat=true
///        command; non-brain fixtures can still use intent.request_eat directly.
///
struct FeedingIntent {
    /// @brief When true the feeding system will attempt to consume nearby plants.
    bool request_eat{true};
    /// @brief Maximum reach measured from the entity origin (meters).
    double reach{1.5};
    /// @brief Maximum energy transfer rate (units per second).
    double rate{6.0};
};

/**
 * @brief Hydration reserve for creature physiology.
 *
 * @note Absence of this component means the creature is not subject to thirst.
 */
struct HydrationComponent {
    double water{100.0};
    double max_water{100.0};
    double basal_thirst_rate{0.05};
    double movement_thirst_scale{0.02};
    double dry_time{0.0};
    double time_since_drink{0.0};
    double last_drink_amount{0.0};
    bool dehydrated{false};
    std::uint8_t last_water_zone{0};
};

/**
 * @brief Declares that an entity can drink from nearby water.
 */
struct DrinkIntent {
    bool request_drink{true};
    double reach{1.5};
    double rate{10.0};
    double drink_threshold{0.82};
    double critical_reflex_threshold{0.35};
};

/**
 * @brief Empty tag component marking herbivorous entities.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Used for view-based filtering in feeding systems.
 * @warning Tags must be paired with compatible feeding components.
 * @threadsafe @notthreadsafe Registry writes require synchronization.
 */
struct HerbivoreTag {};

/**
 * @brief Empty tag component marking carnivorous entities.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Enables predator-prey targeting rules in feeding systems.
 * @warning Ensure carnivores also carry CombatComponent for cooldown tracking.
 * @threadsafe @notthreadsafe Registry writes require synchronization.
 */
struct CarnivoreTag {};

/**
 * @brief Defines the feeding behaviour of an entity.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note FeedingSystem reads this to branch herbivore/carnivore logic.
 * @warning Keep type consistent with any tag components present.
 * @threadsafe @notthreadsafe Registry writes require synchronization.
 */
struct DietComponent {
    /// @brief The primary diet type.
    DietType type{DietType::Herbivore};
};

/**
 * @brief Combat state for predator entities.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Tracks per-entity cooldown and active target selection.
 * @warning Cooldown timers should be advanced by the feeding system only.
 * @threadsafe @notthreadsafe Registry writes require synchronization.
 */
struct CombatComponent {
    /// @brief Duration between attack attempts (seconds).
    double attack_cooldown{1.0};
    /// @brief Time remaining before next attack is permitted (seconds).
    double attack_timer{0.0};
    /// @brief Current attack target entity handle.
    entt::entity target{entt::null};
    /// @brief Total damage dealt during current pursuit.
    double damage_dealt{0.0};
    /// @brief Base attack power in damage-per-second units.
    double attack_power{12.0};
    /// @brief Maximum distance at which attacks can connect (meters).
    double attack_reach{1.5};
    /// @brief Fraction of prey energy converted to predator energy on kill.
    double conversion_efficiency{0.65};
};

///
/// @brief Tracks the energetic state of an entity.
///
/// @note Energy values are expressed in arbitrary simulation units.
/// @notthreadsafe Concurrent reads/writes require external synchronization.
struct MetabolismComponent {
    double energy{100.0};
    double max_energy{100.0};
    double basal_rate{1.0};
    double max_age{0.0};
    double age{0.0};
};

/// Raw plant chemical energy awaiting conversion into metabolic reserve.
/// Lane indices are authoritative plant species IDs and are digested in index order.
/// Paid bodies (EVOL_PAID_BODIES; analysis/scent_v1/astra_3_reply.md). Structural tissue is
/// built from the energy reserve at kTissueConstructionEfficiency and holds kTissueEnergyPerKg;
/// capacity follows paid tissue (adult capacity x tissue / adult tissue), and a carcass holds the
/// tissue energy. One kg of tissue per 140 EU of adult capacity, as capacity is defined.
inline constexpr double kTissueEnergyPerKg = 35.0;
inline constexpr double kTissueConstructionEfficiency = 0.8;
inline constexpr double kCapacityPerTissueKg = 140.0;
struct BodyBiomassComponent {
    double tissue_kg{0.0};
    double adult_kg{0.0};
    double birth_kg{0.0};
    double adult_age_s{0.0};  ///< age of the first breeding stage: growth aims to finish by then
};

/// Recent meat intake in EU, decaying with the scent config's meat memory; written at kills
/// only when scent is on. Read as `recent_eu * exp(-(tick - tick_written) * dt / tau)`.
struct MeatIntakeComponent {
    double recent_eu{0.0};
    std::uint64_t tick_written{0};
};

struct DigestionComponent {
    std::array<double, kMaxPlantSpecies> substrate_by_plant_species{};
    std::array<double, kMaxPlantSpecies> nitrogen_by_plant_species{};
    /// Energy-weighted assimilation efficiency of each lane's contents, set at ingestion
    /// (plants of one growth form differ); 0 = unknown, use the form's template.
    std::array<double, kMaxPlantSpecies> efficiency_by_plant_species{};
    double capacity{40.0};
    double digestion_rate{8.0};
    // Rotates service priority so one species lane cannot monopolize capacity.
    std::uint8_t digestion_cursor{0};

    [[nodiscard]] double total_substrate() const noexcept {
        double total = 0.0;
        for (const double amount : substrate_by_plant_species) {
            total += amount;
        }
        return total;
    }

    [[nodiscard]] double total_nitrogen() const noexcept {
        double total = 0.0;
        for (const double amount : nitrogen_by_plant_species) {
            total += amount;
        }
        return total;
    }
};

///
/// @brief Health pool used by combat/predation resolution.
///
struct HealthComponent {
    double health{100.0};
    double max_health{100.0};
    double regen_rate{0.0};
};

}  // namespace evolution::sim
