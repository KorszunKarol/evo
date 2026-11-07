#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/genetics/genome_types.h"
#include "evolution/sim/math_types.h"

namespace evolution::sim {

using LineageId = std::uint64_t;

using EntityStableId = std::uint64_t;

///
/// @brief Stable product/runtime identity for entities exposed outside the ECS registry.
///
/// @details EnTT entity handles are implementation details that can be recycled. Product
///          frontends, inspectors, command logs, and replay tooling should use this ID
///          when referring to simulation entities across ticks.
///
struct EntityStableIdComponent {
    EntityStableId id{0};
};

constexpr std::size_t kMaxPlantSpecies = 8;
constexpr std::size_t kMaxEcologyResourceBuckets = kMaxPlantSpecies;
constexpr double kDefaultPlantNitrogenPerEnergy = 0.02;

enum class EcologyResourceBucket : std::uint8_t {
    Grass = 0,
    MossFungus = 1,
    Shoreline = 2,
    Aquatic = 3,
    TallFruit = 4,
    HardShrub = 5,
    ToxicFern = 6,
    ThornBush = 7,
};

enum class ActionSource : std::uint8_t {
    // Codes are persisted in telemetry and digests; never renumber.
    Brain = 0,
    MotorBlend = 4,
    None = 6,
};

enum class FeedingMode : std::uint8_t {
    Legacy,
    SnapshotParity,
    ProbabilisticInteraction,
};

enum class EcologicalSelectionMode : std::uint8_t {
    Off,
    Shadow,
};

struct EcologicalSelectionConfig {
    // Shadow is the scientific default: observe the proposed score without
    // directly engineering mate choice or founder/niche diversity.
    EcologicalSelectionMode mode{EcologicalSelectionMode::Shadow};

    double alpha{0.30};
    double offspring_credit_gamma{0.08};
    double founder_diversity_gamma{1.0};
    double founder_dominance_target{0.28};
    double rarity_beta{0.40};
    double common_niche_penalty{0.35};
    double alignment_gamma{0.25};
    double damage_to_energy_weight{0.25};

    double min_selection_age_s{20.0};
    std::uint32_t min_feeding_events_for_score{5};

    double min_net_return_for_rarity{1.0};
    double max_rarity_score{0.5};

    double min_multiplier{0.65};
    double max_multiplier{1.35};

    double offspring_survival_credit_value{1.0};
    double max_offspring_survival_credit{10.0};
    double offspring_credit_decay_per_second{0.001};
    double offspring_credit_age_s{20.0};
};

///
/// @brief Stores spatial information for an entity within the simulation world.
///
/// @note Currently encapsulates only position; rotation and scaling are deferred until morphology demands it.
/// @notthreadsafe Mutations require external synchronization in multithreaded contexts.
struct TransformComponent {
    /// @brief World-space position in meters.
    Vec3 position{0.0, 0.0, 0.0};
};

///
/// @brief Contains velocity and force accumulation for simple integration.
///
/// @note Applied forces are reset each tick after integration.
/// @warning Ensure inverse_mass is positive; zero implies immovable body.
/// @notthreadsafe Not inherently synchronized; protect when accessed from multiple threads.
struct KinematicsComponent {
    /// @brief Current linear velocity in meters per second.
    Vec3 linear_velocity{0.0, 0.0, 0.0};
    /// @brief Forces accumulated during a tick; cleared post-integration.
    Vec3 accumulated_force{0.0, 0.0, 0.0};
    /// @brief Reciprocal of mass; simplifies integration math.
    double inverse_mass{1.0};
    /// @brief Exponential damping factor applied each tick to linear velocity.
    /// @note Effective multiplier per tick is (1 - linear_damping * dt); values should remain in [0, 1].
    double linear_damping{0.05};
    /// @brief Coefficient of restitution used for collision response (0 = inelastic, 1 = perfectly elastic).
    double restitution{0.0};
    /// @brief Coulomb-style friction coefficient acting against tangential motion on contact.
    /// @warning Simplified implementation assumes isotropic friction; advanced models should replace it.
    double friction{0.6};
};

///
/// @brief Surface interaction coefficients used during collision resolution.
///
/// @note These values override the defaults stored on KinematicsComponent when a collider is present.
/// @notthreadsafe Treated as immutable after assignment; external synchronization required for changes at runtime.
///
struct PhysicsMaterial {
    /// @brief Dimensionless coefficient controlling tangential impulse limits.
    double friction{0.6};
    /// @brief Coefficient of restitution determining post-impact normal velocity ratio.
    double restitution{0.0};
};

///
/// @brief Collision filtering mask that controls which entities interact.
///
/// @note `category` identifies the collider's group; `mask` enumerates categories it will collide with.
///
struct CollisionFilter {
    /// @brief Category bits associated with this collider.
    std::uint32_t category{0x1};
    /// @brief Bitmask of categories this collider should overlap with.
    std::uint32_t mask{0xFFFFFFFF};
    /// @brief When true, contacts fire events but do not generate impulses.
    bool is_trigger{false};
};

///
/// @brief Enumerates supported analytic collider shape types.
///
enum class ShapeType {
    Sphere,   ///< Spherical collider defined by radius.
    Aabb,     ///< Axis-aligned bounding box.
    CapsuleY  ///< Upright capsule aligned with the world Y axis.
};

///
/// @brief Parameters for a spherical collider.
///
struct SphereCollider {
    /// @brief Radius measured in meters.
    double radius{0.5};
};

///
/// @brief Parameters for an axis-aligned box collider.
///
struct AabbCollider {
    /// @brief Half extents for each axis in meters.
    Vec3 half_extents{0.5, 0.5, 0.5};
};

///
/// @brief Parameters for an upright capsule aligned with the Y axis.
///
struct CapsuleYCollider {
    /// @brief Radius of the spherical caps in meters.
    double radius{0.3};
    /// @brief Half of the cylindrical section height in meters.
    double half_height{0.7};
};

///
/// @brief Collider definition combining shape data, materials, and filters.
///
/// @note The collider's world-space pose is derived by offsetting the owning entity's transform.
///
struct ColliderComponent {
    /// @brief Shape type enumerator selecting which payload is active.
    ShapeType type{ShapeType::Sphere};
    /// @brief Local-space offset applied relative to the entity's transform position.
    Vec3 offset{0.0, 0.0, 0.0};
    /// @brief Surface material parameters used for contact response.
    PhysicsMaterial material{};
    /// @brief Collision filtering and trigger settings.
    CollisionFilter filter{};
    /// @brief Sphere shape payload; valid when type == ShapeType::Sphere.
    SphereCollider sphere{};
    /// @brief AABB shape payload; valid when type == ShapeType::Aabb.
    AabbCollider aabb{};
    /// @brief Capsule shape payload; valid when type == ShapeType::CapsuleY.
    CapsuleYCollider capsule{};
};

///
/// @brief Optional rigid body flags controlling simulation behavior.
///
struct RigidbodyComponent {
    /// @brief Marks entities that should never move regardless of forces.
    bool is_static{false};
    /// @brief Marks bodies driven externally; collisions fire events but no impulses are applied.
    bool is_kinematic{false};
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
    double food_drive{0.0};
    double risk_tolerance{0.5};
    double exploration{0.5};
    double bite_effort{0.5};
    EntityStableId target_hint{0};
    double interaction_rate{1.0};
};

/// Persistent target and learning state for the next-generation foraging path.
/// Legacy feeding ignores this component until the scenario opts in.
struct ForagingState {
    EntityStableId target{0};
    std::uint32_t target_age_ticks{0};
    std::uint32_t failed_attempts{0};
    float expected_gain{0.0F};
    float expected_risk{0.0F};
    float time_since_success{0.0F};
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
 * @brief Derived ecological capabilities used by trait-mediated resource access.
 *
 * @note These values are phenotype outputs, not rewarded behavior labels.
 */
struct EcologicalTraitComponent {
    double reach{1.0};
    double bite_force{1.0};
    double gut_efficiency{1.0};
    double detox_capacity{0.0};
    double armor{0.0};
    double water_mobility{0.0};
    double movement_efficiency{1.0};
    double sensory_acuity{1.0};
    double niche_width{1.0};
    double resource_specialization{0.0}; ///< -1 soft/grazer bias, +1 defended-resource bias.
    double danger_memory_sensitivity{1.0};
    double grazing_memory_avoidance{1.0};
    double corpse_nutrient_attraction{1.0};
    double traffic_following_bias{1.0};
    double memory_gradient_following{1.0};
    double exploration_when_memory_flat{1.0};
};

/**
 * @brief Heritable coefficients for interpreting patch ecology signals.
 *
 * @note These coefficients bias sensory weighting and strategy tendencies only;
 *       they do not directly grant fitness.
 */
struct PatchStrategyTraitsComponent {
    double patch_memory_sensitivity{1.0};
    double grazing_avoidance_bias{1.0};
    double corpse_bloom_attraction{1.0};
    double danger_avoidance_bias{1.0};
    double traffic_following_bias{1.0};
    double recovery_gradient_sensitivity{1.0};
    double resource_selectivity{1.0};
    double juvenile_resource_need{1.0};
    double offspring_investment_bias{1.0};
};

/**
 * @brief Passive ecological signature accumulated for observation and telemetry.
 *
 * @note Feeding and environment systems update this; fitness systems must not read it as a direct reward.
 */
struct EcologySignatureComponent {
    double grass_energy{0.0};
    double toxic_energy{0.0};
    double hard_plant_energy{0.0};
    double shoreline_energy{0.0};
    double aquatic_energy{0.0};
    double toxin_damage_taken{0.0};
    double thorn_damage_taken{0.0};
    double time_near_water{0.0};
    double time_drinking{0.0};
    double time_dehydrated{0.0};
    double time_in_drinkable_water{0.0};
    double time_by_biome[4]{};
    double local_competition_accum{0.0};
    double feeding_access_accum{0.0};
    std::uint32_t feeding_events{0};
};

struct FeedingExperienceComponent {
    static constexpr std::size_t kRecentSuccessfulFeedCapacity = 16;
    std::uint32_t successful_feeds{0};
    std::uint32_t brain_attributed_successful_feeds{0};
    std::array<std::uint64_t, kRecentSuccessfulFeedCapacity> recent_successful_feed_ticks{};
    std::array<std::uint64_t, kRecentSuccessfulFeedCapacity> recent_brain_successful_feed_ticks{};
    std::uint8_t recent_successful_feed_count{0};
    std::uint8_t recent_successful_feed_cursor{0};
    std::uint8_t recent_brain_successful_feed_count{0};
    std::uint8_t recent_brain_successful_feed_cursor{0};
    double successful_feed_energy_progress{0.0};
    double brain_successful_feed_energy_progress{0.0};

    void record_successful_feed(std::uint64_t tick, ActionSource eat_source = ActionSource::None) noexcept {
        if (successful_feeds < std::numeric_limits<std::uint32_t>::max()) {
            ++successful_feeds;
        }
        record_recent(recent_successful_feed_ticks,
                      recent_successful_feed_count,
                      recent_successful_feed_cursor,
                      tick,
                      1);
        if (eat_source == ActionSource::Brain) {
            if (brain_attributed_successful_feeds <
                std::numeric_limits<std::uint32_t>::max()) {
                ++brain_attributed_successful_feeds;
            }
            record_recent(recent_brain_successful_feed_ticks,
                          recent_brain_successful_feed_count,
                          recent_brain_successful_feed_cursor,
                          tick,
                          1);
        }
    }

    [[nodiscard]] std::uint32_t record_ingested_energy(
        double amount,
        double success_energy_quantum,
        std::uint64_t tick,
        ActionSource eat_source = ActionSource::None) noexcept {
        if (!std::isfinite(amount) || amount <= 0.0) {
            return 0;
        }
        const double quantum = std::max(1e-12, success_energy_quantum);
        successful_feed_energy_progress += amount;
        const auto total_successes = static_cast<std::uint32_t>(std::min(
            std::floor(successful_feed_energy_progress / quantum),
            static_cast<double>(std::numeric_limits<std::uint32_t>::max())));
        successful_feed_energy_progress -=
            static_cast<double>(total_successes) * quantum;
        successful_feeds = saturating_add(successful_feeds, total_successes);
        record_recent(recent_successful_feed_ticks,
                      recent_successful_feed_count,
                      recent_successful_feed_cursor,
                      tick,
                      total_successes);

        if (eat_source == ActionSource::Brain) {
            brain_successful_feed_energy_progress += amount;
            const auto brain_successes = static_cast<std::uint32_t>(std::min(
                std::floor(brain_successful_feed_energy_progress / quantum),
                static_cast<double>(std::numeric_limits<std::uint32_t>::max())));
            brain_successful_feed_energy_progress -=
                static_cast<double>(brain_successes) * quantum;
            brain_attributed_successful_feeds =
                saturating_add(brain_attributed_successful_feeds, brain_successes);
            record_recent(recent_brain_successful_feed_ticks,
                          recent_brain_successful_feed_count,
                          recent_brain_successful_feed_cursor,
                          tick,
                          brain_successes);
        }
        return total_successes;
    }

    [[nodiscard]] std::uint32_t recent_successful_feeds(std::uint64_t current_tick,
                                                        std::uint32_t window_ticks) const noexcept {
        if (window_ticks == 0) {
            return successful_feeds;
        }
        std::uint32_t count = 0;
        for (std::uint8_t i = 0; i < recent_successful_feed_count; ++i) {
            const std::uint64_t tick = recent_successful_feed_ticks[i];
            if (current_tick >= tick && current_tick - tick <= window_ticks) {
                ++count;
            }
        }
        return count;
    }

    [[nodiscard]] std::uint32_t recent_brain_attributed_successful_feeds(
        std::uint64_t current_tick,
        std::uint32_t window_ticks) const noexcept {
        if (window_ticks == 0) {
            return brain_attributed_successful_feeds;
        }
        std::uint32_t count = 0;
        for (std::uint8_t i = 0; i < recent_brain_successful_feed_count; ++i) {
            const std::uint64_t tick = recent_brain_successful_feed_ticks[i];
            if (current_tick >= tick && current_tick - tick <= window_ticks) {
                ++count;
            }
        }
        return count;
    }

private:
    [[nodiscard]] static std::uint32_t saturating_add(
        std::uint32_t value, std::uint32_t increment) noexcept {
        const auto remaining = std::numeric_limits<std::uint32_t>::max() - value;
        return value + std::min(remaining, increment);
    }

    static void record_recent(
        std::array<std::uint64_t, kRecentSuccessfulFeedCapacity>& ticks,
        std::uint8_t& count,
        std::uint8_t& cursor,
        std::uint64_t tick,
        std::uint32_t successes) noexcept {
        if (successes == 0) {
            return;
        }
        if (successes >= ticks.size()) {
            ticks.fill(tick);
            count = static_cast<std::uint8_t>(ticks.size());
            cursor = static_cast<std::uint8_t>(
                (cursor + successes % ticks.size()) % ticks.size());
            return;
        }
        for (std::uint32_t i = 0; i < successes; ++i) {
            ticks[cursor] = tick;
            cursor = static_cast<std::uint8_t>((cursor + 1U) % ticks.size());
        }
        count = static_cast<std::uint8_t>(
            std::min<std::size_t>(ticks.size(), count + successes));
    }
};

struct EcologicalFitnessLedgerComponent {
    std::array<double, kMaxEcologyResourceBuckets> gross_resource_energy{};
    std::array<double, kMaxEcologyResourceBuckets> net_resource_energy{};
    std::array<double, kMaxEcologyResourceBuckets> resource_attempts{};

    double prey_energy_gained{0.0};
    double toxin_damage{0.0};
    double thorn_damage{0.0};
    double predation_damage_taken{0.0};
    double movement_cost{0.0};
    double starvation_time{0.0};
    double dehydration_time{0.0};
    double water_intake{0.0};

    double competition_integral{0.0};
    double access_integral{0.0};

    double offspring_survival_credit{0.0};
    double ecological_score{0.0};
    double selection_multiplier{1.0};

    std::uint32_t feeding_events{0};
    std::uint32_t drink_events{0};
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
 * @brief Enumerates supported diet types for entities.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Used by FeedingSystem to select plant vs prey sources.
 * @warning Ensure matching tags/components align with this setting.
 * @threadsafe @threadsafe Read-only enum.
 */
enum class DietType : std::uint8_t {
    Herbivore = 0, ///< Consumes plants.
    Carnivore = 1  ///< Consumes other entities.
};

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
struct DigestionComponent {
    std::array<double, kMaxPlantSpecies> substrate_by_plant_species{};
    std::array<double, kMaxPlantSpecies> nitrogen_by_plant_species{};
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
/// @brief Heading vector used by directional senses (vision, threat bearing).
///
/// @note Represents a normalized planar direction in XZ space.
struct HeadingComponent {
    /// @brief Unit forward direction in world-space XZ projection.
    Vec3 forward{1.0, 0.0, 0.0};
};

/**
 * @brief Final body-relative locomotion request for a creature this tick.
 *
 * @note This is the evolvable movement contract used by locomotion_v1. Legacy
 *       world-space impulse fields remain available for compatibility.
 */
struct LocomotionIntentComponent {
    double turn{0.0};
    double throttle{0.0};
    double brake{0.0};
    double strafe{0.0};
    double desired_speed{0.0};
    bool jump{false};
};

/// Authoritative planar speed ceiling shared by phenotype, control, and physics.
inline constexpr double kMaximumPlanarSpeed = 12.0;
/// EU charged per unit of realized locomotor effort per simulated second.
inline constexpr double kLocomotionEnergyPerEffortSecond = 0.012;

/**
 * @brief Phenotype-derived locomotion capacities and terrain/water tradeoffs.
 */
struct LocomotionTraitsComponent {
    double max_speed{10.0};
    double acceleration{28.0};
    double turn_rate{3.0};
    double braking{36.0};
    double traction{1.0};
    double movement_efficiency{1.0};
    double aquatic_mobility{0.0};
    double slope_penalty{0.35};
    double lateral_power{0.35};
    double wading_depth{0.20};          ///< water shallower than this is walked, not swum
    double transport_cost_scale{1.0};   ///< energy per metre relative to the reference body
};

/**
 * @brief Developed body plan of a creature (documentation/simulation/body_plan.md).
 *
 * Computed once at phenotype build. Lengths in world metres. In neutral
 * morphology mode the physical consequences use the reference body instead,
 * but these fields still describe the creature's own plan.
 */
struct MorphologyComponent {
    double length{0.0};
    double height{0.0};
    double width{0.0};
    double trunk_length{0.0};
    double max_girth{0.0};
    double hip_height{0.0};
    double neck_length{0.0};
    double tail_length{0.0};
    double armour{0.0};
    double mouth{0.5};
    double damage_taken_scale{1.0};  ///< predation damage multiplier from armour
    std::uint8_t segment_count{1};
    std::uint8_t leg_pairs{0};
};

enum class LocomotionMode : std::uint8_t {
    Ground = 0,
    Swimming = 1,
    Airborne = 2,
};

/**
 * @brief Runtime locomotion state used for telemetry and stuck/path diagnostics.
 */
struct LocomotionStateComponent {
    LocomotionMode mode{LocomotionMode::Ground};
    double speed_fraction{0.0};
    double movement_cost_last{0.0};
    double stuck_time_s{0.0};
    double path_efficiency_accum{0.0};
    double water_alignment_accum{0.0};
    std::uint32_t water_alignment_samples{0};
    Vec3 last_position{0.0, 0.0, 0.0};
};

///
/// @brief Coarse classification for vision ray hits.
///
enum class VisionHitType : std::uint8_t {
    Nothing = 0,
    Plant = 1,
    Herbivore = 2,
    Carnivore = 3,
    Terrain = 4,
};

///
/// @brief Single vision ray sample generated each tick.
///
struct VisionRaySample {
    double distance_normalized{1.0};
    VisionHitType hit_type{VisionHitType::Nothing};
    double hit_energy_fraction{0.0};
};

///
/// @brief Vision sensor configuration derived from phenotype/genome traits.
///
struct VisionComponent {
    double fov_degrees{120.0};
    std::uint32_t num_rays{8};
    double max_range{15.0};
    double eye_height_offset{0.3};
};

///
/// @brief Per-tick output of the vision system.
///
/// @note `buffer` stores packed triples [distance_norm, hit_type_norm, hit_energy] per ray.
struct VisionResult {
    std::array<VisionRaySample, 64> rays{};
    std::array<double, 64 * 3> buffer{};
    std::uint32_t active_rays{0};
};

///
/// @brief Aggregated collision sense updated from physics contact events.
///
struct ContactSenseComponent {
    std::uint32_t contact_count{0};
    Vec3 contact_normal_sum{0.0, 0.0, 0.0};
    double contact_force_magnitude{0.0};
};

///
/// @brief Predation pursuit state for carnivores.
///
struct PursuitComponent {
    entt::entity target_entity{entt::null};
    double pursuit_time{0.0};
    double max_pursuit_time{5.0};
    double engage_distance{64.0};
};

///
/// @brief Health pool used by combat/predation resolution.
///
struct HealthComponent {
    double health{100.0};
    double max_health{100.0};
    double regen_rate{0.0};
};

///
/// @brief Threat signal applied to prey when targeted by predators.
///
struct ThreatComponent {
    entt::entity attacker_entity{entt::null};
    Vec3 threat_direction{0.0, 0.0, 0.0};
};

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

/**
 * @brief Deterministic fitness metrics accumulated per entity.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1) storage and update per tick.
 * @note Age integrates simulation time while energy integral accumulates using the current tick's metabolic energy.
 * @warning Ensure systems update this component exactly once per tick to preserve determinism.
 * @threadsafe @notthreadsafe Updates occur on the simulation thread without external synchronization.
 */
struct FitnessComponent {
    /// @brief Simulation age expressed in seconds.
    double age_seconds{0.0};
    /// @brief Time integral of available energy (energy-seconds).
    double energy_int_accum{0.0};
    /// @brief Number of offspring spawned via reproduction systems.
    std::uint32_t offspring_count{0};
    /// @brief Latest scalar fitness value computed from accumulated metrics.
    double last_fitness{0.0};
};

///
/// @brief Associates an entity with a genome stored in external storage.
///
/// @note Genome lookup will retrieve data via this identifier in later milestones.
/// @notthreadsafe Treat as non-thread-safe due to expected mutations during reproduction.
struct GenomeHandleComponent {
    /// @brief Unique identifier referencing genome storage.
    std::uint64_t id{0};
};

struct LineageComponent {
    LineageId lineage_id{0};
    LineageId founder_lineage{0};
    LineageId parent_lineage_a{0};
    LineageId parent_lineage_b{0};

    genetics::GenomeId genome_id{0};
    genetics::GenomeId parent_genome_a{0};
    genetics::GenomeId parent_genome_b{0};
    genetics::GenomeId founder_genome{0};

    std::uint32_t generation{0};
    double birth_time{0.0};
    bool asexual{false};
};

struct ParentageComponent {
    entt::entity parent_a{entt::null};
    entt::entity parent_b{entt::null};
    LineageId parent_lineage_a{0};
    LineageId parent_lineage_b{0};
    double birth_time{0.0};
    bool survival_credit_applied{false};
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

///
/// @brief Optional human-readable name for debug visualization.
///
/// @notthreadsafe Typically manipulated on the main simulation thread.
struct NameComponent {
    /// @brief UTF-8 encoded entity label.
    std::string value;
};

/**
 * @brief Pending actuation commands produced by neural controllers.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Reset every tick by the motor system after applying impulses.
 * @warning Fields are unnormalized; downstream systems must clamp as needed.
 * @threadsafe @notthreadsafe All writes expected on main simulation thread.
 */
struct ActuationComponent {
    /// @brief Desired planar impulse along the X axis (Newton seconds).
    double impulse_x{0.0};
    /// @brief Desired planar impulse along the Z axis (Newton seconds).
    double impulse_z{0.0};
    /// @brief Body-relative turn request in [-1, 1] for locomotion_v1.
    double turn{0.0};
    /// @brief Forward drive request in [0, 1] for locomotion_v1.
    double throttle{0.0};
    /// @brief Braking request in [0, 1] for locomotion_v1.
    double brake{0.0};
    /// @brief Lateral drive request in [-1, 1] for locomotion_v1.
    double strafe{0.0};
    /// @brief Desired normalized movement intensity in [0, 1].
    double desired_speed{0.0};
    /// @brief Indicates whether a jump impulse should be applied.
    bool jump{false};
    /// @brief Request to perform feeding behaviour if available.
    bool eat{false};
    /// @brief Request to attack nearby prey (carnivores only).
    bool attack{false};
    /// @brief Source that last decided the final eat command.
    ActionSource eat_source{ActionSource::None};
    /// @brief Source that last decided or modified movement commands.
    ActionSource move_source{ActionSource::None};
    /// @brief Brain-controlled throttle for skipping updates (frames).
    int update_skip{0};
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
    /// (telemetry complexity: hidden units = MLP hidden layers + NEAT nodes +
    /// recurrent units; connections = weights / NEAT connections).
    std::uint32_t modules{0};
    std::uint32_t hidden_units{0};
    std::uint32_t connections{0};
};

/**
 * @brief Tracks lifecycle progression, stage state, and stage-driven gating data.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1) access; gate multipliers scale with module count.
 * @note Updated each tick to reflect age-based stage transitions.
 * @warning Gate multiplier vector resizes when module counts change.
 * @threadsafe @notthreadsafe Mutate only on the simulation thread.
 */
struct LifecycleComponent {
    /// @brief Accumulated age in simulation seconds.
    double age{0.0};
    /// @brief Baseline maximum energy prior to stage scaling.
    double base_max_energy{0.0};
    /// @brief Baseline metabolic drain prior to stage scaling.
    double base_basal_rate{0.0};
    /// @brief Current energy scaling factor applied to metabolism capacities.
    double energy_scale{1.0};
    /// @brief Current size scaling factor (hint for future rendering/physics scaling).
    double size_scale{1.0};
    /// @brief Maximum stage age used for normalising age fraction (seconds).
    double max_stage_age{60.0};
    /// @brief Active life stage index derived from genome life stage table.
    std::uint32_t stage_index{0};
    /// @brief Indicates whether reproduction is permitted in the current stage.
    bool reproduction_allowed{true};
    /// @brief Per-module gate multiplier applied post-gating network.
    std::vector<double> gate_multipliers{};
};

/**
 * @brief Reproduction policy and cooldown state for an entity.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Consumed by ReproductionSystem to gate mating opportunities.
 * @warning Timer must be advanced deterministically; keep updates within simulation thread.
 * @threadsafe @notthreadsafe.
 */
struct ReproductionComponent {
    /// @brief Minimum cooldown duration between reproduction attempts (seconds).
    double cooldown{5.0};
    /// @brief Time remaining before reproduction is allowed (seconds).
    double timer{0.0};
    /// @brief Number of offspring births successfully committed for this parent.
    std::uint64_t successful_birth_sequence{0};
    /// @brief Radius within which potential mates are considered (meters).
    double mate_radius{3.0};
    /// @brief Minimum energy required to initiate reproduction.
    double energy_threshold{120.0};
    /// @brief Multiplicative sensitivity to local density pressure.
    double density_sensitivity{0.8};
    /// @brief Ideal local creature count before reproduction is penalized.
    double ideal_local_density{6.0};
    /// @brief Radius in meters used for local density query.
    double density_query_radius{4.0};
    /// @brief Pressure threshold above which reproduction is fully blocked.
    double critical_density_pressure{3.0};
    /// @brief Minimum successful lifetime feeds required before reproduction can proceed.
    std::uint32_t min_successful_feeds{0};
    /// @brief Minimum recent successful feeds required before reproduction can proceed.
    std::uint32_t min_recent_successful_feeds{0};
    /// @brief Recency window for the recent feeding gate, in ticks. Zero disables recency.
    std::uint32_t successful_feed_window_ticks{0};
};

/// Latest reproduction gate evaluation published by ReproductionSystem.
struct ReproductionReadinessComponent {
    std::uint64_t evaluation_tick{0};
    double required_energy{0.0};
    double available_energy{0.0};
    bool lifecycle_allowed{false};
    bool density_allowed{false};
    bool timer_ready{false};
    bool energy_ready{false};
    bool feeding_ready{false};
    /// Eligible to advertise as a courtship target; funding may still be in progress.
    bool mate_signal_ready{false};
    bool ready{false};
};

}  // namespace evolution::sim
