#pragma once

#include <array>
#include <cstdint>
#include <limits>
#include "evolution/sim/components/core.h"

namespace evolution::sim {

/**
 * @brief Ecological resource traits of plant tissue: a growth form's template, and each
 *        plant's own realised values (PlantTraitsComponent).
 */
struct PlantSpeciesTraits {
    double energy_density{1.0};
    double digestibility{1.0};
    double hardness{0.0};
    double toxicity{0.0};
    double height{0.5};
    double water_affinity{0.0};
    double handling_time{1.0};
    double thorn_damage{0.0};
    double regrowth_efficiency{1.0};
    double minimum_water{0.10}; ///< Physiological deficit threshold; affinity is a preference.
};

/**
 * @brief Heritable plant genes. Ecological genes are stored on the phenotype scale and
 *        founders copy their growth form's template exactly, so a world without mutation
 *        behaves like fixed species. The growth form (PlantComponent::species_id) is fixed
 *        per lineage; it sets biome/zone limits, crown shape and the viewer archetype.
 */
struct PlantGenome {
    double toxicity{0.0};        ///< Chemical defence [0,1.5]; costs growth and nitrogen.
    double thorn_damage{0.0};    ///< Mechanical defence (damage per energy bitten) [0,1.5].
    double hardness{0.0};        ///< Tissue toughness [0,1.6]; costs growth, raises handling.
    double digestibility{1.0};   ///< Tissue quality [0.2,1.5]; indigestible tissue is defence.
    double energy_density{1.0};  ///< Energy per bite volume; inherited, not mutated (no cost model yet).
    double height{0.5};          ///< Mature height (m) [0.05,3]; buys light, costs structure.
    double water_affinity{0.0};  ///< Preferred water availability [0,1].
    double seed_provision{1.0};  ///< Seed size multiplier [0.25,4]: x cost and interval.
    double fruit_investment{0.0};///< Share of production put into fruit [0,0.6].
    double seed_coat{0.5};       ///< [0,1]: survives a gut better, germinates worse.
    std::uint32_t lineage{0};    ///< Founder lineage (stable id of the founding plant).
    std::uint32_t generation{0};
};

/**
 * @brief A plant's realised traits and derived economics, set once at establishment from
 *        its genome and growth form. Feeding, vision, digestion and growth read these instead
 *        of the species template. fruit_energy is live state: the part of PlantComponent::energy
 *        that is fruit (eaten first, carries seeds), never an additional stock.
 */
struct PlantTraitsComponent {
    PlantSpeciesTraits ecology{};
    double growth_multiplier{1.0};             ///< Defence and stature cost on production.
    double nitrogen_per_energy_multiplier{1.0};///< Toxins are nitrogen-rich.
    double fruit_investment{0.0};
    double fruit_energy{0.0};
    double seed_coat{0.5};
    /// ecology equals the growth form's template (set at derivation): readers may use the
    /// shared per-species path (e.g. vision's access cache) instead of per-plant traits.
    bool matches_form{false};
};

/// @brief Seeds travelling in a creature's gut after it ate fruit (energy and nitrogen are
///        outside every ledger stock until the seed germinates; see SeedDispersalSystem).
struct GutSeedPacket {
    PlantGenome genome{};
    double energy{0.0};
    double nitrogen{0.0};
    std::uint64_t release_tick{0};
    std::uint8_t species_id{0};
    std::uint64_t flora_packet_id{0};  ///< Native integer packet, owned by the flora ledger.
};

struct GutSeedComponent {
    static constexpr std::size_t kCapacity = 4;
    std::array<GutSeedPacket, kCapacity> packets{};
    std::uint8_t count{0};
    std::uint64_t browse_lock{0};
    double browse_carry{0.0};
};

///
/// @brief Represents an established plant with edible shoot and protected
///        resprouting stocks.
///
/// @details Plants consume external light energy, mineral nutrients, and water to increase
///          edible above-ground biomass. A funded, full resprouting reserve can
///          rebuild a depleted shoot once. A plant with no full reserve is
///          terminally dead when its edible shoot reaches zero.
/// @notthreadsafe Component writes require single-threaded access within the simulation pipeline.
///
struct PlantComponent {
    static constexpr std::uint32_t kNoPatch = std::numeric_limits<std::uint32_t>::max();
    /// @brief Species identifier (0-4 for MVP).
    std::uint8_t species_id{0};
    /// @brief Ecological grid cell, or kNoPatch when no grid is active.
    std::uint32_t patch_id{kNoPatch};
    /// @brief Current stored energy available for herbivores.
    double energy{10.0};
    /// @brief Upper bound for plant energy.
    double max_energy{20.0};
    /// @brief Nitrogen held in living plant biomass, in mineral-N units (NU).
    double nitrogen{0.20};
    /// @brief Non-edible root/crown chemical energy available for one resprout (EU).
    double resprout_reserve_energy{0.0};
    /// @brief Finite capacity of the non-edible root/crown reserve (EU).
    double max_resprout_reserve_energy{0.0};
    /// @brief Nitrogen held with the non-edible root/crown reserve (NU).
    double resprout_reserve_nitrogen{0.0};
    /// @brief Potential light-driven chemical-energy production rate (EU/s), before limitations.
    double growth_rate{2.0};
    /// @brief Effective radius of the plant used for feeding reach tests (meters).
    double radius{0.6};
    /// @brief Seconds between seed attempts.
    double seed_interval{20.0};
    /// @brief Internal accumulator used to schedule seeding.
    double seed_timer{0.0};
    /// @brief Tracks how long an explicitly dead plant has awaited cleanup (seconds).
    double time_since_depleted{0.0};
    /// @brief Optional delay before the plant is culled after depletion.
    double cleanup_delay{10.0};
    /// @brief Whether the established plant individual can still grow or resprout.
    bool alive{true};
    /// @brief Bootstrap cluster provenance; never an ecological cell identifier.
    std::uint32_t establishment_cluster{kNoPatch};
    /// @brief Funded developmental progress, independent of edible foliage stock.
    double development{1.0};
    double age_seconds{0.0};
    /// @brief 0 living, 1 terminal depletion, 2 sustained habitat-water stress.
    std::uint8_t death_cause{0};
};

/**
 * @brief Per-plant water state used by optional water ecology.
 *
 * @note Absence of this component means legacy nutrient-only plant growth.
 */
struct PlantWaterComponent {
    double availability{1.0};
    double stress{0.0};
    double growth_multiplier{1.0};
    double drought_time{0.0};
    std::uint8_t water_zone{0};
};

///
/// @brief Parameters that control how plants spawn seeds.
///
struct PlantSeedParams {
    /// @brief Minimum energy required before the parent can attempt seeding.
    double seed_min_energy{12.0};
    /// @brief Energy cost deducted from the parent when a seed is spawned.
    double seed_cost{4.0};
    /// @brief Radius in meters around the parent used to place seeds.
    double seed_radius{6.0};
    /// @brief Probability that a sampled location establishes a new plant.
    double establish_probability{0.65};
    double minimum_development{0.0}; ///< 0 retains immediate legacy reproductive eligibility.
};

/**
 * @brief Patch context and mature-offspring outcome state for one creature.
 *
 * @note Written at birth and updated when the offspring survives to the
 *       maturity-credit age. This is telemetry/validation state, not a direct
 *       survival bonus.
 */
struct PatchLifeHistoryComponent {
    std::uint32_t birth_patch_id{PlantComponent::kNoPatch};
    std::uint8_t birth_patch_stage{0};
    double birth_patch_food_density{0.0};
    double birth_patch_grazing{0.0};
    double birth_patch_danger{0.0};
    double offspring_investment_energy{0.0};
    double spawn_energy_fraction{0.0};
    double spawn_hunger{0.0};
    double child_max_energy{0.0};
    double child_start_energy_fraction{0.0};
    double parent_energy_before{0.0};
    double parent_energy_after{0.0};
    std::uint32_t parent_successful_feeds{0};
    double effective_reproduction_threshold{0.0};
    double birth_nearest_plant_distance{0.0};
    std::uint32_t parent_lifetime_feed_count{0};
    double parent_brain_attributed_feed_fraction{0.0};
    bool first_feed_recorded{false};
    double ticks_to_first_feed{0.0};
    ActionSource first_feed_eat_source{ActionSource::None};
    double first_feed_energy_gain{0.0};
    bool death_before_feed_recorded{false};
    bool survived_to_maturity{false};
    double age_at_maturity{0.0};
    double energy_at_maturity{0.0};
};

struct PatchMemorySlot {
    std::uint32_t patch_id{PlantComponent::kNoPatch};
    Vec3 last_position{0.0, 0.0, 0.0};
    std::uint64_t last_visit_tick{0};
    double last_feed_rate{0.0};
    double last_hazard_damage{0.0};
    double last_grazing_level{0.0};
    double last_energy_gain{0.0};
    double entry_grazing_level{0.0};
    double entry_plant_density{0.0};
    std::uint32_t visit_count{0};
};

struct PatchMemoryComponent {
    static constexpr std::size_t kSlotCount = 8;
    std::array<PatchMemorySlot, kSlotCount> slots{};
    std::uint32_t current_patch_id{PlantComponent::kNoPatch};
    std::uint32_t previous_patch_id{PlantComponent::kNoPatch};
    std::uint64_t current_patch_entry_tick{0};
    std::uint64_t last_patch_switch_tick{0};
};

}  // namespace evolution::sim
