#include "evolution/sim/scent_sensing.h"
#include "evolution/sim/state_digest.h"
#include "evolution/sim/components/optics.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

#include "evolution/sim/frame_ai_state.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/components/biomechanics_v2.h"

namespace evolution::sim {

std::string StateDigest::hex() const {
    std::ostringstream stream;
    stream << std::hex << std::setfill('0') << std::setw(16) << first
           << std::setw(16) << second;
    return stream.str();
}

// Structured binding makes adding/removing a field a compile error until the
// schema is updated. All fields are serialized individually, never as raw bytes.
#define DIGEST_FIELDS(Type, ...) \
    void append_state_digest(StateDigestBuilder& writer, const Type& record) { \
        const auto& [__VA_ARGS__] = record; \
        writer.fields(__VA_ARGS__); \
    }

void append_state_digest(StateDigestBuilder& writer, const EnergyStockSnapshot& record) {
    writer.fields(record.creature_metabolic, record.creature_gut_substrate, record.plant_stored,
                  record.creature_count, record.plant_count);
    // Carcasses only exist with EVOL_CARCASSES; an empty stock keeps older digests byte-identical.
    if (record.carcass_stored != 0.0) writer.fields(record.carcass_stored);
    if (record.tissue_stored != 0.0) writer.fields(record.tissue_stored);
    if (record.gut_seed_stored != 0.0) writer.fields(record.gut_seed_stored);
}
void append_state_digest(StateDigestBuilder& writer, const NitrogenStockSnapshot& record) {
    writer.fields(record.soil_mineral, record.plant_stored, record.creature_gut);
    // Gut seed N is a stock only with EVOL_FLORA_V2; zero keeps older digests byte-identical.
    if (record.gut_seed != 0.0) writer.fields(record.gut_seed);
}
void append_state_digest(StateDigestBuilder& writer, const EnergyAccountingFrame& record) {
    const auto& [tick, opening, closing, tracked_storage_effects, opening_discontinuity,
    observed_storage_delta, tracked_storage_delta, closure_error, primary_production,
    consumer_demand, edible_biomass_local_demand_ratio, assimilated_energy,
    metabolic_movement_expenditure, reproductive_investment, nutrient_uptake, nutrient_return,
    opening_nitrogen, closing_nitrogen, nitrogen_opening_discontinuity, external_nitrogen_input,
    nitrogen_export, observed_nitrogen_delta, nitrogen_closure_error, cumulative_assimilated_energy,
    cumulative_reproductive_investment, resource_recovery_ticks, resource_recovery_active, started,
    finalized] = record;
    // Preserve the legacy fingerprint when the appended disease flow is zero.
    // Active disease/configuration is separately covered; nonzero heat is never omitted.
    const auto count = tracked_storage_effects.back() == 0.0
        ? tracked_storage_effects.size() - 1 : tracked_storage_effects.size();
    const auto legacy_effects = std::span(tracked_storage_effects.data(), count);
    writer.fields(tick, opening, closing, legacy_effects, opening_discontinuity,
    observed_storage_delta, tracked_storage_delta, closure_error, primary_production,
    consumer_demand, edible_biomass_local_demand_ratio, assimilated_energy,
    metabolic_movement_expenditure, reproductive_investment, nutrient_uptake, nutrient_return,
    opening_nitrogen, closing_nitrogen, nitrogen_opening_discontinuity, external_nitrogen_input,
    nitrogen_export, observed_nitrogen_delta, nitrogen_closure_error, cumulative_assimilated_energy,
    cumulative_reproductive_investment, resource_recovery_ticks, resource_recovery_active, started,
    finalized);
}

DIGEST_FIELDS(PopulationConfig,
    min_viable_population, max_carry_capacity, hard_cap, target_cap,
    monitor_ema_window, soil_depletion_threshold,
    min_seeding_multiplier, plant_soft_capacity, plant_high_pressure_capacity,
    plant_pressure_gain, min_plant_seeding_multiplier, max_plant_seeding_multiplier,
    density_feedback_gain, herbivore_pressure_gain, seeding_update_interval_s, world_area_override)
DIGEST_FIELDS(PopulationSnapshot,
    creature_count, herbivore_count, carnivore_count, plant_count, creature_density,
    herbivore_to_plant_ratio, carnivore_to_herbivore_ratio, ema_creature_count,
    population_stability_index, below_min_viable, above_soft_capacity, above_hard_cap)
DIGEST_FIELDS(PopulationMonitor,
    config, latest, below_min_streak_ticks,
    ema_count, ema_count_sq, ema_initialized, update_tick)
DIGEST_FIELDS(PopulationEventCounters,
    births_total, deaths_total, reproduction_energy_ok_total,
    reproduction_timer_ok_total, reproduction_ready_total, reproduction_attempts_total,
    reproduction_successes_total, reproduction_blocked_density_total,
    reproduction_blocked_mate_total, reproduction_blocked_energy_total,
    reproduction_blocked_feeding_total)
DIGEST_FIELDS(PlantEvolutionConfig,
    enabled, mutation_probability, mutation_scale, defence_growth_cost, toxin_nitrogen_cost,
    stature_growth_exponent, fruit_cap_fraction, fruit_seed_energy_share,
    gut_transit_s, gut_survival_base, coat_germination_penalty)
void append_state_digest(StateDigestBuilder& writer, const EvolutionTuning& record) {
    const auto& [basal_rate_scale, max_age_seconds, starting_energy_fraction, feeding_rate_scale,
                 reproduction_energy_threshold_scale, asexual_offspring_start_energy_fraction,
                 sexual_offspring_start_energy_fraction, heritable_diet, morphology_neutral,
                 forage_radius, niche_competition_alpha, enable_personal_patch_memory,
                 enable_patch_sensors,
                 enable_patch_food_gradient_sensors, enable_food_payoff_sensors,
                 enable_plant_defense_costs, plant_evolution, carnivores_allowed,
                 ray_prey_sense, juveniles_are_prey, ray_mate_cue, repair_rate_per_min,
                 brain_contract, ray_food_sense, scripted_drives, paid_bodies,
                 biomechanics_v2_enabled, canopy_stealth, flora_v2, flora_v3] = record;
    writer.fields(basal_rate_scale, max_age_seconds, starting_energy_fraction, feeding_rate_scale,
                  reproduction_energy_threshold_scale, asexual_offspring_start_energy_fraction,
                  sexual_offspring_start_energy_fraction, heritable_diet, morphology_neutral,
                  forage_radius, niche_competition_alpha, enable_personal_patch_memory,
                  enable_patch_sensors,
                  enable_patch_food_gradient_sensors, enable_food_payoff_sensors,
                  enable_plant_defense_costs, plant_evolution);
    // Appended experiment switch: the default keeps the fingerprint byte-compatible.
    if (!carnivores_allowed) {
        writer.fields(carnivores_allowed);
    }
    if (ray_prey_sense) {
        writer.fields(ray_prey_sense);
    }
    if (paid_bodies) {
        writer.fields(paid_bodies);
    }
    if (ray_mate_cue) {
        writer.fields(ray_mate_cue);
    }
    if (juveniles_are_prey) {
        writer.fields(juveniles_are_prey);
    }
    if (repair_rate_per_min != 0.0) {
        writer.fields(repair_rate_per_min);
    }
    if (brain_contract != BrainContractVersion::SemanticV0) writer.fields(brain_contract);
    if (ray_food_sense) {
        writer.fields(ray_food_sense);
    }
    if (!scripted_drives) {
        writer.fields(scripted_drives);
    }
    if (biomechanics_v2_enabled) writer.fields(biomechanics_v2_enabled);
    if (canopy_stealth) {
        writer.fields(canopy_stealth);
    }
    if (flora_v2) {
        writer.fields(flora_v2);
    }
    if (flora_v3) writer.fields(flora_v3);
}

void append_state_digest(StateDigestBuilder& writer, const BiomechanicsV2& body) {
    const auto& budget = body.budget;
    const auto& shape = body.shape;
    writer.fields(budget.grams, budget.charge_uJ, budget.brood_g, budget.allocation.adult_kg,
                  budget.allocation.f, budget.allocation.fibre, shape.kg, shape.x, shape.width,
                  shape.arm, shape.inertia, shape.drag, shape.force, shape.power, shape.basal,
                  shape.line_load, shape.shell_m, shape.gape_g_s, shape.gut_g_s, shape.aperture_m2,
                  shape.terminal, body.yaw_rate, body.mouth_carry_g, body.mouth_lock, body.wound_uJ,
                  body.birth_g, body.food_g, body.plant_lock, body.strike_lock, body.plant_carry_g,
                  body.strike_carry_g, body.heat_uJ, body.kinetic_uJ, body.optical_ops);
}

DIGEST_FIELDS(ImmunityComponent, receptors, investment)
DIGEST_FIELDS(PathogenStrain, antigen, virulence, transmissibility, lineage, generation)
DIGEST_FIELDS(InfectionComponent, strain, load, time_infected)
DIGEST_FIELDS(ImmuneMemoryComponent, antigens, count, next)
DIGEST_FIELDS(DiseaseState, introduction_done, total_infections, total_recoveries, total_deaths, last_update_tick)
DIGEST_FIELDS(DiseaseConfig, enabled, seed, cadence_ticks, introduction_tick, initial_infections,
    spillover_rate, recognition_midpoint, recognition_width, investment_resistance,
    growth_rate, clearance_base, clearance_investment, clearance_recognition,
    adaptive_delay, adaptive_clearance, initial_load, clear_load, lethal_load,
    max_energy_drain, contact_margin, transmission_max, virulence_half,
    predation_exposure, vertical_probability, antigen_bit_mutation,
    virulence_mutation_sd, transmissibility_mutation_sd, introduction_virulence,
    introduction_transmissibility)

DIGEST_FIELDS(Vec3, x, y, z)
DIGEST_FIELDS(EntityStableIdComponent,
    id)
DIGEST_FIELDS(TransformComponent,
    position)
DIGEST_FIELDS(KinematicsComponent,
    linear_velocity, accumulated_force, inverse_mass, linear_damping, restitution,
    friction)
DIGEST_FIELDS(PhysicsMaterial,
    friction, restitution)
DIGEST_FIELDS(CollisionFilter,
    category, mask, is_trigger)
DIGEST_FIELDS(SphereCollider,
    radius)
DIGEST_FIELDS(AabbCollider,
    half_extents)
DIGEST_FIELDS(CapsuleYCollider,
    radius, half_height)
DIGEST_FIELDS(ColliderComponent,
    type, offset, material, filter, sphere,
    aabb, capsule)
DIGEST_FIELDS(RigidbodyComponent,
    is_static, is_kinematic)
DIGEST_FIELDS(PlantComponent,
    species_id, patch_id, energy, max_energy, nitrogen,
    resprout_reserve_energy, max_resprout_reserve_energy, resprout_reserve_nitrogen, growth_rate, radius,
    seed_interval, seed_timer, time_since_depleted, cleanup_delay, alive, establishment_cluster, development, age_seconds, death_cause)
// Defined with the plant species registry digest (environment/state_digest.cpp).
void append_state_digest(StateDigestBuilder& digest, const PlantSpeciesTraits& traits);
DIGEST_FIELDS(PlantGenome,
    toxicity, thorn_damage, hardness, digestibility, energy_density, height, water_affinity,
    seed_provision, fruit_investment, seed_coat, lineage, generation)
DIGEST_FIELDS(PlantTraitsComponent,
    ecology, growth_multiplier, nitrogen_per_energy_multiplier, fruit_investment, fruit_energy, seed_coat,
    matches_form)
void append_state_digest(StateDigestBuilder& digest, const GutSeedPacket& packet) {
    digest.fields(packet.genome, packet.energy, packet.nitrogen, packet.release_tick, packet.species_id);
    if (packet.flora_packet_id != 0) digest.add(packet.flora_packet_id);
}
void append_state_digest(StateDigestBuilder& digest, const GutSeedComponent& gut) {
    digest.fields(gut.packets, gut.count);
    if (gut.browse_lock != 0 || gut.browse_carry != 0.0) digest.fields(gut.browse_lock, gut.browse_carry);
}
DIGEST_FIELDS(PlantWaterComponent,
    availability, stress, growth_multiplier, drought_time, water_zone)
DIGEST_FIELDS(PlantSeedParams,
    seed_min_energy, seed_cost, seed_radius, establish_probability, minimum_development)
DIGEST_FIELDS(FeedingIntent,
    request_eat, reach, rate)
DIGEST_FIELDS(HydrationComponent,
    water, max_water, basal_thirst_rate, movement_thirst_scale, dry_time,
    time_since_drink, last_drink_amount, dehydrated, last_water_zone)
DIGEST_FIELDS(DrinkIntent,
    request_drink, reach, rate, drink_threshold, critical_reflex_threshold)
DIGEST_FIELDS(EcologicalTraitComponent,
    reach, bite_force, gut_efficiency, detox_capacity, armor,
    water_mobility, movement_efficiency, sensory_acuity, niche_width, resource_specialization,
    danger_memory_sensitivity, grazing_memory_avoidance, corpse_nutrient_attraction, traffic_following_bias, memory_gradient_following,
    exploration_when_memory_flat)
DIGEST_FIELDS(PatchStrategyTraitsComponent,
    patch_memory_sensitivity, grazing_avoidance_bias, corpse_bloom_attraction, danger_avoidance_bias, traffic_following_bias,
    recovery_gradient_sensitivity, resource_selectivity, juvenile_resource_need, offspring_investment_bias)
DIGEST_FIELDS(EcologySignatureComponent,
    grass_energy, toxic_energy, hard_plant_energy, shoreline_energy, aquatic_energy,
    toxin_damage_taken, thorn_damage_taken, time_near_water, time_drinking, time_dehydrated,
    time_in_drinkable_water, time_by_biome, local_competition_accum, feeding_access_accum, feeding_events)
DIGEST_FIELDS(FeedingExperienceComponent,
    successful_feeds, brain_attributed_successful_feeds, recent_successful_feed_ticks, recent_brain_successful_feed_ticks, recent_successful_feed_count,
    recent_successful_feed_cursor, recent_brain_successful_feed_count, recent_brain_successful_feed_cursor, successful_feed_energy_progress, brain_successful_feed_energy_progress)
DIGEST_FIELDS(EcologicalFitnessLedgerComponent,
    gross_resource_energy, net_resource_energy, resource_attempts, prey_energy_gained, toxin_damage,
    thorn_damage, predation_damage_taken, movement_cost, starvation_time, dehydration_time,
    water_intake, competition_integral, access_integral, matured_offspring, feeding_events, drink_events,
    hunt_target_time, hunt_reach_time, hunt_intent_in_reach_time, hunt_hits, hunt_kills,
    kill_energy_offered, kill_energy_retained, hits_taken)
DIGEST_FIELDS(DietComponent,
    type)
DIGEST_FIELDS(CombatComponent,
    attack_cooldown, attack_timer, target, damage_dealt, attack_power,
    attack_reach, conversion_efficiency)
DIGEST_FIELDS(MetabolismComponent,
    energy, max_energy, basal_rate, max_age, age)
DIGEST_FIELDS(DigestionComponent,
    substrate_by_plant_species, nitrogen_by_plant_species, efficiency_by_plant_species, capacity,
    digestion_rate, digestion_cursor)
DIGEST_FIELDS(MeatIntakeComponent,
    recent_eu, tick_written)
DIGEST_FIELDS(BodyBiomassComponent,
    tissue_kg, adult_kg, birth_kg, adult_age_s)
DIGEST_FIELDS(ScentReceptorComponent,
    previous)
DIGEST_FIELDS(SignalEmissionComponent,
    signal1, signal2)
DIGEST_FIELDS(AirOlfactionBackgroundComponent,
    background, initialized)
DIGEST_FIELDS(HeadingComponent,
    forward)
DIGEST_FIELDS(LocomotionIntentComponent,
    turn, throttle, brake, strafe, desired_speed,
    jump)
DIGEST_FIELDS(LocomotionTraitsComponent,
    max_speed, acceleration, turn_rate, braking, traction,
    movement_efficiency, aquatic_mobility, slope_penalty, lateral_power,
    wading_depth, transport_cost_scale)
DIGEST_FIELDS(MorphologyComponent,
    length, height, width, trunk_length, max_girth, hip_height, neck_length,
    tail_length, armour, mouth, damage_taken_scale, segment_count, leg_pairs)
DIGEST_FIELDS(LocomotionStateComponent,
    mode, speed_fraction, movement_cost_last, stuck_time_s, path_efficiency_accum,
    water_alignment_accum, water_alignment_samples, last_position)
DIGEST_FIELDS(OpticalGenomeV1,
    red_pigment, middle_albedo, stripe_contrast, red_receptor, tolerance, gland_capacity)
DIGEST_FIELDS(MateChoiceOpticsV1, tolerance, frames, green_hits)
DIGEST_FIELDS(ContactOutcomeMemoryV1, net, expiry)
DIGEST_FIELDS(RawOpticsComponent, genome, ticket_seed, retina, previous_ray_count, pools,
    plant_touch, animal_touch, courtship, partner, last_presentation_frame, mouth, gland_charge)
DIGEST_FIELDS(VisionRaySample,
    distance_normalized, hit_type, hit_energy_fraction)
DIGEST_FIELDS(VisionComponent,
    fov_degrees, num_rays, max_range, eye_height_offset)
DIGEST_FIELDS(VisionResult,
    rays, buffer, active_rays)
DIGEST_FIELDS(ContactSenseComponent,
    contact_count, contact_normal_sum, contact_force_magnitude)
DIGEST_FIELDS(PursuitComponent,
    target_entity, pursuit_time, max_pursuit_time, engage_distance)
DIGEST_FIELDS(HealthComponent,
    health, max_health, regen_rate)
DIGEST_FIELDS(ThreatComponent,
    attacker_entity, threat_direction)
DIGEST_FIELDS(MemoryComponent,
    last_feed_bearing, ticks_since_feed, last_threat_bearing)
DIGEST_FIELDS(FitnessComponent,
    offspring_count)
DIGEST_FIELDS(GenomeHandleComponent,
    id)
DIGEST_FIELDS(LineageComponent,
    lineage_id, founder_lineage, parent_lineage_a, parent_lineage_b, genome_id,
    parent_genome_a, parent_genome_b, founder_genome, generation, birth_time,
    asexual)
DIGEST_FIELDS(ParentageComponent,
    parent_a, parent_b, parent_lineage_a, parent_lineage_b, birth_time,
    survival_credit_applied)
DIGEST_FIELDS(PatchLifeHistoryComponent,
    birth_patch_id, birth_patch_stage, birth_patch_food_density, birth_patch_grazing, birth_patch_danger,
    offspring_investment_energy, spawn_energy_fraction, spawn_hunger, child_max_energy, child_start_energy_fraction,
    parent_energy_before, parent_energy_after, parent_successful_feeds, effective_reproduction_threshold, birth_nearest_plant_distance,
    parent_lifetime_feed_count, parent_brain_attributed_feed_fraction, first_feed_recorded, ticks_to_first_feed, first_feed_eat_source,
    first_feed_energy_gain, death_before_feed_recorded, survived_to_maturity, age_at_maturity, energy_at_maturity)
DIGEST_FIELDS(NameComponent,
    value)
DIGEST_FIELDS(ActuationComponent,
    impulse_x, impulse_z, turn, throttle, brake,
    strafe, desired_speed, jump, eat, attack,
    eat_source, move_source, update_skip)
DIGEST_FIELDS(AffinityBrainStateComponent,
    x, mod, elig, v, last_energy_frac, last_health_frac, intake_trace, pain_trace)
DIGEST_FIELDS(PatchMemorySlot,
    patch_id, last_position, last_visit_tick, last_feed_rate, last_hazard_damage,
    last_grazing_level, last_energy_gain, entry_grazing_level, entry_plant_density, visit_count)
DIGEST_FIELDS(PatchMemoryComponent,
    slots, current_patch_id, previous_patch_id, current_patch_entry_tick, last_patch_switch_tick)
DIGEST_FIELDS(BrainComponent,
    input_count, output_count, update_interval, accumulator, modules, hidden_units, connections)
DIGEST_FIELDS(LifecycleComponent,
    age, base_max_energy, base_basal_rate, energy_scale, size_scale,
    max_stage_age, stage_index, reproduction_allowed)
void append_state_digest(StateDigestBuilder& writer, const ReproductionComponent& record) {
    const auto& [cooldown, timer, successful_birth_sequence, mate_radius, energy_threshold,
                 density_sensitivity, ideal_local_density, density_query_radius,
                 critical_density_pressure, min_successful_feeds, min_recent_successful_feeds,
                 successful_feed_window_ticks, reserve_horizon_s] = record;
    writer.fields(cooldown, timer, successful_birth_sequence, mate_radius, energy_threshold,
                  density_sensitivity, ideal_local_density, density_query_radius,
                  critical_density_pressure, min_successful_feeds, min_recent_successful_feeds,
                  successful_feed_window_ticks);
    // Appended gene: absent (legacy rule) keeps the fingerprint byte-compatible.
    if (reserve_horizon_s >= 0.0) writer.fields(reserve_horizon_s);
}
DIGEST_FIELDS(ReproductionReadinessComponent,
    evaluation_tick, required_energy, available_energy, lifecycle_allowed, density_allowed,
    timer_ready, energy_ready, feeding_ready, mate_signal_ready, ready)
DIGEST_FIELDS(ActionObservationComponent,
    last_feed_tick, last_feed_target, last_attack_tick, last_attack_target)

DIGEST_FIELDS(SnapshotMetadata,
    valid, fresh_this_tick, last_update_tick, age_s)
// The ray-sense and cover blocks are appended only when present, so the default fingerprint is unchanged.
#define DIGEST_FIELDS_THEN_SIGHT(Type, ...) \
    void append_state_digest(StateDigestBuilder& writer, const Type& record) { \
        const auto& [__VA_ARGS__, sight, cover] = record; \
        writer.fields(__VA_ARGS__); \
        if (!sight.empty()) writer.fields(sight.prey, sight.predator, sight.predator_direction); \
        if (!cover.empty()) writer.fields(cover.under, cover.left, cover.right); \
    }
DIGEST_FIELDS_THEN_SIGHT(PerceptionSnapshot,
    meta, heading_forward, vision_rays, vision_buffer,
    active_ray_count, contact_count_norm, contact_normal_sum, contact_force_norm,
    threat_present, threat_direction, pursuit_target, pursuit_proximity,
    pursuit_bearing, nearest_plant_bearing_rel, nearest_plant_dist_norm, plant_ray_fraction,
    nearest_prey_bearing_rel, nearest_prey_dist_norm, prey_ray_fraction, nearest_ready_mate_bearing_rel,
    nearest_ready_mate_dist_norm, distant_food_bearing_rel, distant_food_dist_norm, nearest_easy_food_dist_norm,
    nearest_easy_food_bearing_rel, nearest_high_energy_food_dist_norm, nearest_high_energy_food_bearing_rel, nearest_toxic_food_dist_norm,
    nearest_toxic_food_bearing_rel, local_food_toxicity_mean, local_food_hardness_mean, local_food_energy_mean,
    local_competition_pressure, food_payoff_bearing_rel, food_payoff_strength, nearest_positive_food_dist_norm,
    positive_food_confidence, reachable_food_bearing_rel, reachable_food_strength, reachable_food_dist_norm,
    reachable_food_confidence, memory_local_traffic, memory_local_grazing, memory_local_danger,
    memory_local_corpse_nutrients, memory_grazing_contrast, memory_danger_contrast, memory_corpse_nutrients_contrast,
    memory_danger_gradient_magnitude, memory_corpse_nutrients_gradient_magnitude, memory_nearest_grazing_bearing_rel, memory_nearest_grazing_dist_norm,
    memory_nearest_danger_bearing_rel, memory_nearest_danger_dist_norm, memory_nearest_corpse_bearing_rel, memory_nearest_corpse_dist_norm,
    local_water_zone_norm, local_water_depth_norm, shore_distance_norm, water_availability_norm,
    nearest_drinkable_water_bearing_rel, nearest_drinkable_water_dist_norm, nearest_drinkable_water_confidence, nearest_shoreline_bearing_rel,
    nearest_shoreline_dist_norm, water_gradient_bearing_rel, water_gradient_magnitude, terrain_slope_bearing_rel,
    terrain_slope_magnitude)
DIGEST_FIELDS(DecisionSnapshot,
    meta, impulse_x, impulse_z, turn,
    throttle, brake, strafe, desired_speed,
    jump, eat, attack, courtship, eat_source,
    move_source, fresh_this_tick, valid, last_update_tick,
    age_s)

#undef DIGEST_FIELDS

namespace {

template <typename T>
void digest_pool(const entt::registry& registry, const std::vector<entt::entity>& entities,
                 std::string_view name, std::vector<NamedStateDigest>& result,
                 std::unordered_set<entt::id_type>& covered) {
    covered.insert(entt::type_hash<T>::value());
    StateDigestBuilder writer;
    writer.add(name);
    writer.add(static_cast<std::uint64_t>(entities.size()));
    for (const auto entity : entities) {
        const bool present = registry.all_of<T>(entity);
        writer.add(present);
        if constexpr (!std::is_empty_v<T>) {
            if (present) writer.add(registry.get<T>(entity));
        }
    }
    // ECS pool order can affect tie breaks and floating-point reductions. It is
    // persistent simulation state, unlike the bucket order of a derived index.
    const auto* pool = registry.storage<T>();
    writer.add(static_cast<std::uint64_t>(pool != nullptr ? pool->size() : 0));
    if (pool != nullptr) {
        for (const auto entry : pool->each()) writer.add(std::get<0>(entry));
    }
    result.push_back({std::string(name), writer.finish()});
}

}  // namespace

std::vector<NamedStateDigest> digest_registry_state(const entt::registry& registry) {
    std::vector<entt::entity> entities;
    const auto* entity_storage = registry.storage<entt::entity>();
    if (entity_storage != nullptr) {
        for (const auto [entity] : entity_storage->each()) entities.push_back(entity);
    }
    std::sort(entities.begin(), entities.end(), [&](entt::entity a, entt::entity b) {
        const auto* left = registry.try_get<EntityStableIdComponent>(a);
        const auto* right = registry.try_get<EntityStableIdComponent>(b);
        const auto key_a = left ? left->id : static_cast<EntityStableId>(entt::to_integral(a));
        const auto key_b = right ? right->id : static_cast<EntityStableId>(entt::to_integral(b));
        return key_a != key_b ? key_a < key_b : entt::to_integral(a) < entt::to_integral(b);
    });
    std::vector<NamedStateDigest> result;
    StateDigestBuilder entity_digest;
    entity_digest.add(entities);
    // Recycled handles and their generations determine future entity creation.
    entity_digest.add(static_cast<std::uint64_t>(entity_storage ? entity_storage->in_use() : 0));
    if (entity_storage != nullptr) {
        entity_digest.add(std::span(entity_storage->data(), entity_storage->size()));
    } else {
        entity_digest.add(std::span<const entt::entity>{});
    }
    result.push_back({"entities", entity_digest.finish()});
    if (const auto* config = registry.ctx().find<DiseaseConfig>()) {
        StateDigestBuilder digest;
        digest.add(*config);
        result.push_back({"disease_configuration", digest.finish()});
    }
    if (const auto* state = registry.ctx().find<DiseaseState>()) {
        StateDigestBuilder digest;
        digest.add(*state);
        result.push_back({"disease_state", digest.finish()});
    }
    std::unordered_set<entt::id_type> covered;
#define DIGEST_POOL(Type) digest_pool<Type>(registry, entities, #Type, result, covered)
    DIGEST_POOL(EntityStableIdComponent);
    DIGEST_POOL(TransformComponent);
    DIGEST_POOL(KinematicsComponent);
    DIGEST_POOL(PhysicsMaterial);
    DIGEST_POOL(CollisionFilter);
    DIGEST_POOL(SphereCollider);
    DIGEST_POOL(AabbCollider);
    DIGEST_POOL(CapsuleYCollider);
    DIGEST_POOL(ColliderComponent);
    DIGEST_POOL(RigidbodyComponent);
    DIGEST_POOL(PlantComponent);
    DIGEST_POOL(PlantWaterComponent);
    DIGEST_POOL(PlantSeedParams);
    DIGEST_POOL(PlantGenome);
    DIGEST_POOL(PlantTraitsComponent);
    DIGEST_POOL(GutSeedComponent);
    DIGEST_POOL(FeedingIntent);
    DIGEST_POOL(HydrationComponent);
    DIGEST_POOL(DrinkIntent);
    DIGEST_POOL(EcologicalTraitComponent);
    DIGEST_POOL(PatchStrategyTraitsComponent);
    DIGEST_POOL(EcologySignatureComponent);
    DIGEST_POOL(FeedingExperienceComponent);
    DIGEST_POOL(EcologicalFitnessLedgerComponent);
    DIGEST_POOL(HerbivoreTag);
    DIGEST_POOL(CarnivoreTag);
    DIGEST_POOL(DietComponent);
    DIGEST_POOL(CombatComponent);
    DIGEST_POOL(MetabolismComponent);
    DIGEST_POOL(DigestionComponent);
    // Scent-only state: hashed only once populated, so scent-off digests stay byte-identical.
    if (registry.view<const MeatIntakeComponent>().size() != 0) DIGEST_POOL(MeatIntakeComponent);
    if (registry.view<const ScentReceptorComponent>().size() != 0) DIGEST_POOL(ScentReceptorComponent);
    if (registry.view<const BodyBiomassComponent>().size() != 0) DIGEST_POOL(BodyBiomassComponent);
    if (registry.view<const SignalEmissionComponent>().size() != 0) DIGEST_POOL(SignalEmissionComponent);
    if (registry.view<const AirOlfactionBackgroundComponent>().size() != 0) DIGEST_POOL(AirOlfactionBackgroundComponent);
    DIGEST_POOL(HeadingComponent);
    DIGEST_POOL(LocomotionIntentComponent);
    DIGEST_POOL(LocomotionTraitsComponent);
    DIGEST_POOL(MorphologyComponent);
    DIGEST_POOL(LocomotionStateComponent);
    DIGEST_POOL(VisionRaySample);
    DIGEST_POOL(VisionComponent);
    DIGEST_POOL(VisionResult);
    if (const auto* pool = registry.storage<RawOpticsComponent>(); pool != nullptr && !pool->empty()) {
        DIGEST_POOL(RawOpticsComponent);
    }
    if (const auto* pool = registry.storage<BiomechanicsV2>(); pool != nullptr && !pool->empty()) {
        DIGEST_POOL(BiomechanicsV2);
    }
    DIGEST_POOL(ContactSenseComponent);
    DIGEST_POOL(PursuitComponent);
    DIGEST_POOL(HealthComponent);
    DIGEST_POOL(ThreatComponent);
    DIGEST_POOL(MemoryComponent);
    DIGEST_POOL(FitnessComponent);
    DIGEST_POOL(GenomeHandleComponent);
    DIGEST_POOL(LineageComponent);
    DIGEST_POOL(ParentageComponent);
    DIGEST_POOL(PatchLifeHistoryComponent);
    DIGEST_POOL(NameComponent);
    DIGEST_POOL(ActuationComponent);
    DIGEST_POOL(AffinityBrainStateComponent);
    DIGEST_POOL(PatchMemorySlot);
    DIGEST_POOL(PatchMemoryComponent);
    DIGEST_POOL(BrainComponent);
    DIGEST_POOL(LifecycleComponent);
    DIGEST_POOL(ReproductionComponent);
    DIGEST_POOL(ReproductionReadinessComponent);
    DIGEST_POOL(ActionObservationComponent);
    DIGEST_POOL(ImmunityComponent);
    DIGEST_POOL(InfectionComponent);
    DIGEST_POOL(ImmuneMemoryComponent);
#undef DIGEST_POOL
    for (const auto [id, storage] : registry.storage()) {
        if (!storage.empty() && !covered.contains(id)) {
            throw std::runtime_error("State digest has no schema for populated pool: " +
                                     std::string(storage.type().name()));
        }
    }
    return result;
}


std::vector<NamedStateDigest> digest_live_ai_state(
    const entt::registry& registry, const RuntimeAiState& ai) {
    std::vector<entt::entity> entities;
    if (const auto* storage = registry.storage<entt::entity>()) {
        for (const auto [entity] : storage->each()) entities.push_back(entity);
    }
    std::sort(entities.begin(), entities.end());
    StateDigestBuilder perceptions, decisions;
    for (const auto entity : entities) {
        const auto* perception = ai.perception.try_get(entity);
        perceptions.fields(entity, perception != nullptr);
        if (perception != nullptr) perceptions.add(*perception);
        const auto* decision = ai.decisions.try_get(entity);
        decisions.fields(entity, decision != nullptr);
        if (decision != nullptr) decisions.add(*decision);
    }
    return {{"live_perceptions", perceptions.finish()}, {"live_decisions", decisions.finish()}};
}

void EnergyEconomyState::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [frame, previous_energy, has_energy, previous_nitrogen,
                 has_nitrogen, assimilation, reproduction, recovering, reference_biomass,
                 recovery_start, sustained, last_recovery] = *this;
    digest.fields(frame, previous_energy, has_energy, previous_nitrogen,
                  has_nitrogen, assimilation, reproduction, recovering, reference_biomass,
                  recovery_start, sustained, last_recovery);
}

std::vector<NamedStateDigest> digest_world_control_state(const SimulationWorld& world) {
    std::vector<NamedStateDigest> result;
    const auto append = [&result](const char* name, const auto* state) {
        StateDigestBuilder digest;
        digest.add(state != nullptr);
        if (state) digest.add(*state);
        result.push_back({name, digest.finish()});
    };
    append("population_monitor", world.population_monitor());
    append("population_events", world.population_event_counters());
    append("evolution_tuning", world.evolution_tuning());
    StateDigestBuilder energy;
    world.energy_economy().append_state_digest(energy);
    result.push_back({"energy_economy", energy.finish()});
    StateDigestBuilder control;
    world.append_control_state_digest(control);
    result.push_back({"world_control", control.finish()});
    return result;
}

}  // namespace evolution::sim
