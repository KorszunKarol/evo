#include "evolution/sim/environment/feeding_system.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <spdlog/spdlog.h>

#include "evolution/sim/components.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/ecology.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/hot/feeding_claims.h"
#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

constexpr double kSuccessfulFeedMinNetGain = 0.05;

void record_successful_feed(EcologicalFitnessLedgerComponent& ledger,
                            std::uint64_t tick) noexcept {
    ledger.record_successful_feed(tick);
}

[[nodiscard]] bool is_valid_prey(entt::registry& registry,
                                 entt::entity predator,
                                 entt::entity prey) {
    if (prey == predator || !registry.valid(prey)) {
        return false;
    }
    if (!registry.all_of<TransformComponent, MetabolismComponent, HealthComponent>(prey)) {
        return false;
    }
    const auto& prey_health = registry.get<HealthComponent>(prey);
    if (prey_health.health <= 0.0) {
        return false;
    }
    if (const auto* lifecycle = registry.try_get<LifecycleComponent>(prey);
        lifecycle != nullptr && !lifecycle->reproduction_allowed) {
        return false;
    }
    if (registry.all_of<CarnivoreTag>(prey)) {
        return false;
    }
    if (const auto* prey_diet = registry.try_get<DietComponent>(prey);
        prey_diet != nullptr && prey_diet->type == DietType::Carnivore) {
        return false;
    }
    return true;
}

[[nodiscard]] double planar_distance_sq(const Vec3& a, const Vec3& b) noexcept {
    const double dx = a.x - b.x;
    const double dz = a.z - b.z;
    return dx * dx + dz * dz;
}

[[nodiscard]] Vec3 safe_direction(const Vec3& from, const Vec3& to) noexcept {
    Vec3 dir{to.x - from.x, 0.0, to.z - from.z};
    const double len_sq = dir.x * dir.x + dir.z * dir.z;
    if (len_sq <= 1e-9) {
        return Vec3{1.0, 0.0, 0.0};
    }
    const double inv_len = 1.0 / std::sqrt(len_sq);
    dir.x *= inv_len;
    dir.z *= inv_len;
    return dir;
}

[[nodiscard]] double ComputeRelativeBearing(entt::registry& registry,
                                            entt::entity entity,
                                            const Vec3& target_pos) noexcept {
    const auto* heading = registry.try_get<HeadingComponent>(entity);
    const auto* transform = registry.try_get<TransformComponent>(entity);
    if (heading == nullptr || transform == nullptr) {
        return 0.0;
    }
    const Vec3 dir = safe_direction(transform->position, target_pos);
    const double dot = heading->forward.x * dir.x + heading->forward.z * dir.z;
    const double cross = heading->forward.x * dir.z - heading->forward.z * dir.x;
    const double angle = std::atan2(cross, dot);
    return std::clamp(angle / M_PI, -1.0, 1.0);
}

[[nodiscard]] double ComputeLocalNichePressure(entt::registry& registry,
                                               const CreatureSpatialIndex* creature_index,
                                               entt::entity subject,
                                               const Vec3& position,
                                               const EcologicalTraitComponent& traits) noexcept {
    if (creature_index == nullptr) {
        return 0.0;
    }
    constexpr double sigma_trait = 0.75;
    constexpr double sigma_space = 8.0;
    constexpr double inv_two_trait_sq = 1.0 / (2.0 * sigma_trait * sigma_trait);
    constexpr double inv_two_space_sq = 1.0 / (2.0 * sigma_space * sigma_space);
    double pressure = 0.0;
    creature_index->for_each_in_radius(
        registry,
        position,
        sigma_space * 2.5,
        [&](entt::entity other, double distance_sq) {
            if (other == subject) {
                return;
            }
            const auto* other_traits = registry.try_get<EcologicalTraitComponent>(other);
            if (other_traits == nullptr) {
                return;
            }
            const double trait_distance_sq = ecological_trait_distance_sq(traits, *other_traits);
            const double similarity = std::exp(-trait_distance_sq * inv_two_trait_sq);
            const double spatial = std::exp(-distance_sq * inv_two_space_sq);
            pressure += similarity * spatial;
        });
    return std::clamp(pressure, 0.0, 1000.0);
}

void AccumulateEcologySignature(EcologySignatureComponent& signature,
                                const PlantSpecies& species,
                                double net_gain,
                                double access,
                                double toxin_damage,
                                double thorn_damage,
                                double pressure) noexcept {
    if (species.id == 0 || species.id == 4) {
        signature.grass_energy += net_gain;
    }
    if (species.traits.toxicity >= 0.5) {
        signature.toxic_energy += net_gain;
    }
    if (species.traits.hardness >= 0.9) {
        signature.hard_plant_energy += net_gain;
    }
    if (species.traits.water_affinity >= 0.35 && species.traits.water_affinity < 0.8) {
        signature.shoreline_energy += net_gain;
    }
    if (species.traits.water_affinity >= 0.8) {
        signature.aquatic_energy += net_gain;
    }
    signature.toxin_damage_taken += toxin_damage;
    signature.thorn_damage_taken += thorn_damage;
    signature.local_competition_accum += pressure;
    signature.feeding_access_accum += access;
    ++signature.feeding_events;
}

struct PatchMemoryUpdate {
    bool updated{false};
    std::uint8_t event_type{0};
    std::uint8_t slot_index{0};
    std::uint32_t patch_id{PlantComponent::kNoPatch};
    double old_expected_food{0.0};
    double new_expected_food{0.0};
    double old_expected_risk{0.0};
    double new_expected_risk{0.0};
    std::uint32_t visit_count{0};
    std::uint64_t time_since_last_visit{0};
    double food_gain_since_entry{0.0};
    double hazard_since_entry{0.0};
    double grazing_at_entry{0.0};
    double grazing_at_exit{0.0};
    double plant_density_at_entry{0.0};
    double plant_density_at_exit{0.0};
};

struct PlantFeedCandidate {
    entt::entity plant{entt::null};
    EntityStableId stable_id{0};
    double distance_sq{0.0};
    double energy{0.0};
};

struct HerbivoreFeedingClaim {
    FeedingClaim claim{};
    Vec3 actor_position{};
    double requested_transfer{0.0};
    double intent_rate{0.0};
    double local_pressure{0.0};
    double local_competition_multiplier{1.0};
};

void sort_candidates_deterministic(std::vector<PlantFeedCandidate>& candidates) {
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        if (std::abs(a.distance_sq - b.distance_sq) > 1e-9) {
            return a.distance_sq < b.distance_sq;
        }
        if (std::abs(a.energy - b.energy) > 1e-9) {
            return a.energy > b.energy;
        }
        return a.stable_id < b.stable_id;
    });
}

[[nodiscard]] PatchMemoryUpdate UpdatePatchMemory(PatchMemoryComponent& memory,
                                                  std::uint32_t patch_id,
                                                  const Vec3& position,
                                                  std::uint64_t tick,
                                                  double energy_gain,
                                                  double hazard_damage,
                                                  double grazing_level,
                                                  double plant_density) noexcept {
    PatchMemoryUpdate event;
    if (patch_id == PlantComponent::kNoPatch) {
        return event;
    }

    const bool switched_patch = memory.current_patch_id != patch_id;
    if (memory.current_patch_id != patch_id) {
        memory.previous_patch_id = memory.current_patch_id;
        memory.current_patch_id = patch_id;
        memory.current_patch_entry_tick = tick;
        memory.last_patch_switch_tick = tick;
    }

    PatchMemorySlot* target = nullptr;
    PatchMemorySlot* empty = nullptr;
    PatchMemorySlot* oldest = nullptr;
    std::size_t target_index = 0;
    std::size_t empty_index = 0;
    std::size_t oldest_index = 0;
    std::size_t index = 0;
    for (auto& slot : memory.slots) {
        if (slot.patch_id == patch_id) {
            target = &slot;
            target_index = index;
            break;
        }
        if (slot.patch_id == PlantComponent::kNoPatch && empty == nullptr) {
            empty = &slot;
            empty_index = index;
        }
        if (oldest == nullptr || slot.last_visit_tick < oldest->last_visit_tick) {
            oldest = &slot;
            oldest_index = index;
        }
        ++index;
    }

    if (target == nullptr) {
        if (empty != nullptr) {
            target = empty;
            target_index = empty_index;
        } else {
            target = oldest;
            target_index = oldest_index;
        }
    }
    if (target == nullptr) {
        return event;
    }

    constexpr double kBlend = 0.35;
    const bool fresh = target->patch_id != patch_id || target->visit_count == 0;
    const double old_food = fresh ? 0.0 : target->last_feed_rate;
    const double old_risk = fresh ? 0.0 : target->last_hazard_damage + target->last_grazing_level;
    const std::uint64_t previous_visit_tick = target->last_visit_tick;
    const double entry_grazing = (fresh || switched_patch) ? grazing_level : target->entry_grazing_level;
    const double entry_density = (fresh || switched_patch) ? plant_density : target->entry_plant_density;
    target->patch_id = patch_id;
    target->last_position = position;
    target->last_visit_tick = tick;
    target->last_energy_gain = std::max(0.0, energy_gain);
    target->entry_grazing_level = entry_grazing;
    target->entry_plant_density = entry_density;
    target->last_feed_rate =
        fresh ? std::max(0.0, energy_gain)
              : target->last_feed_rate * (1.0 - kBlend) + std::max(0.0, energy_gain) * kBlend;
    target->last_hazard_damage =
        fresh ? std::max(0.0, hazard_damage)
              : target->last_hazard_damage * (1.0 - kBlend) + std::max(0.0, hazard_damage) * kBlend;
    target->last_grazing_level =
        fresh ? std::max(0.0, grazing_level)
              : target->last_grazing_level * (1.0 - kBlend) + std::max(0.0, grazing_level) * kBlend;
    target->visit_count = std::min<std::uint32_t>(target->visit_count + 1U, std::numeric_limits<std::uint32_t>::max());

    event.updated = true;
    event.event_type = fresh ? 1U : (switched_patch ? 2U : 0U);
    event.slot_index = static_cast<std::uint8_t>(std::min<std::size_t>(target_index, 255ULL));
    event.patch_id = patch_id;
    event.old_expected_food = old_food;
    event.new_expected_food = target->last_feed_rate;
    event.old_expected_risk = old_risk;
    event.new_expected_risk = target->last_hazard_damage + target->last_grazing_level;
    event.visit_count = target->visit_count;
    event.time_since_last_visit = previous_visit_tick == 0 ? 0 : tick - previous_visit_tick;
    event.food_gain_since_entry = std::max(0.0, energy_gain);
    event.hazard_since_entry = std::max(0.0, hazard_damage);
    event.grazing_at_entry = entry_grazing;
    event.grazing_at_exit = grazing_level;
    event.plant_density_at_entry = entry_density;
    event.plant_density_at_exit = plant_density;
    return event;
}

}  // namespace

void FeedingSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    auto* plant_index = world.plant_spatial_index();
    auto* creature_index = world.creature_spatial_index();
    auto* stats = world.feeding_statistics();
    auto* telemetry = world.telemetry_system();
    const auto* species_index = world.species_index_system();
    auto* counters = world.population_event_counters();
    auto* lineage_registry = world.lineage_registry();
    auto* ecological_memory = world.ecological_memory();
    auto* patch_grid = world.eco_patch_grid();
    const auto* tuning = world.evolution_tuning();
    const double competition_alpha = tuning != nullptr ? tuning->niche_competition_alpha : 0.08;
    const bool enable_plant_defense_costs = tuning == nullptr || tuning->enable_plant_defense_costs;

    if (stats != nullptr) {
        stats->energy_transferred_last_tick = 0.0;
        stats->ecology_access_sum_last_tick = 0.0;
        stats->ecology_competition_sum_last_tick = 0.0;
        stats->toxin_damage_last_tick = 0.0;
        stats->thorn_damage_last_tick = 0.0;
        stats->ecology_feeding_events_last_tick = 0;
        stats->resource_energy_consumed_last_tick.fill(0.0);
        stats->resource_access_sum_last_tick.fill(0.0);
        stats->resource_toxin_damage_last_tick.fill(0.0);
        stats->resource_competition_pressure_sum_last_tick.fill(0.0);
        stats->resource_feeding_events_last_tick.fill(0);
    }

    const double dt = context.fixed_dt();

    // Clear stale threat markers.
    {
        auto threat_view = registry.view<ThreatComponent>();
        std::vector<entt::entity> stale_threats;
        for (auto prey : threat_view) {
            const auto& threat = threat_view.get<ThreatComponent>(prey);
            if (threat.attacker_entity == entt::null || !registry.valid(threat.attacker_entity)) {
                stale_threats.push_back(prey);
            }
        }
        for (const entt::entity prey : stale_threats) {
            context.commands().queue_registry_mutation([prey](entt::registry& apply_registry) {
                if (apply_registry.valid(prey)) {
                    apply_registry.remove<ThreatComponent>(prey);
                }
            });
        }
    }

    auto view = registry.view<TransformComponent, MetabolismComponent, FeedingIntent, DietComponent>();

    std::vector<entt::entity> to_destroy;
    std::vector<HerbivoreFeedingClaim> herbivore_claims;
    std::vector<PlantFeedCandidate> plant_candidates;
    int fed_count = 0;
    std::size_t actor_count = 0;
    std::size_t hungry_count = 0;
    std::size_t herbivore_actor_count = 0;
    std::size_t carnivore_actor_count = 0;
    std::size_t plant_candidates_seen = 0;
    std::size_t plant_candidates_in_reach = 0;
    std::size_t non_finite_position_count = 0;
    double herbivore_nearest_plant_sum = 0.0;
    std::size_t herbivore_nearest_plant_samples = 0;
    std::size_t herbivore_nearest_plant_miss = 0;
    double herbivore_min_x = std::numeric_limits<double>::infinity();
    double herbivore_max_x = -std::numeric_limits<double>::infinity();
    double herbivore_min_z = std::numeric_limits<double>::infinity();
    double herbivore_max_z = -std::numeric_limits<double>::infinity();

    for (auto entity : view) {
        ++actor_count;
        auto& transform = view.get<TransformComponent>(entity);
        auto& metabolism = view.get<MetabolismComponent>(entity);
        const auto& intent = view.get<FeedingIntent>(entity);
        const auto& diet = view.get<DietComponent>(entity);
        auto* decision_ptr = context.decisions().try_get(entity);
        if (diet.type == DietType::Herbivore) {
            ++herbivore_actor_count;
        } else if (diet.type == DietType::Carnivore) {
            ++carnivore_actor_count;
        }

        if (!std::isfinite(transform.position.x) || !std::isfinite(transform.position.z)) {
            ++non_finite_position_count;
            continue;
        }

        constexpr double kMaxStaleDecisionAgeS = 0.25;
        const bool legacy_decision =
            decision_ptr != nullptr && !decision_ptr->valid && !decision_ptr->meta.valid;
        const bool fresh_decision = decision_ptr != nullptr &&
                                    (decision_ptr->fresh_this_tick ||
                                     decision_ptr->meta.fresh_this_tick);
        const bool recent_cached_decision =
            decision_ptr != nullptr &&
            (decision_ptr->valid || decision_ptr->meta.valid) &&
            decision_ptr->age_s <= kMaxStaleDecisionAgeS;
        const bool usable_decision = fresh_decision || recent_cached_decision || legacy_decision;
        const bool wants_attack = usable_decision && decision_ptr->attack;
        // Herbivores must have brain eat=true to feed, UNLESS no brain decisions exist yet
        // (e.g., tests or pre-brain setup). In that case fall back to intent.request_eat.
        const bool has_brain_decision = fresh_decision || recent_cached_decision;
        const bool wants_feed = (diet.type == DietType::Herbivore)
            ? (intent.request_eat && (!has_brain_decision || (usable_decision && decision_ptr->eat)))
            : (intent.request_eat || wants_attack);
        if (!wants_feed || metabolism.energy >= metabolism.max_energy) {
            continue;
        }
        ++hungry_count;

        double remaining_capacity = std::max(0.0, metabolism.max_energy - metabolism.energy);
        double remaining_transfer = std::max(0.0, intent.rate * dt);
        if (remaining_capacity <= 0.0 || remaining_transfer <= 0.0) {
            continue;
        }

        if (diet.type == DietType::Herbivore) {
            // Only gather diagnostic stats when debug logging is enabled
            if (debug_enabled_) {
                herbivore_min_x = std::min(herbivore_min_x, transform.position.x);
                herbivore_max_x = std::max(herbivore_max_x, transform.position.x);
                herbivore_min_z = std::min(herbivore_min_z, transform.position.z);
                herbivore_max_z = std::max(herbivore_max_z, transform.position.z);
                if (plant_index != nullptr) {
                    constexpr double kDiagnosticRadius = 128.0;
                    double nearest_dist_sq = std::numeric_limits<double>::infinity();
                    plant_index->for_each_in_radius(
                        registry,
                        transform.position,
                        kDiagnosticRadius,
                        [&](entt::entity, double distance_sq) {
                            nearest_dist_sq = std::min(nearest_dist_sq, distance_sq);
                        });
                    if (std::isfinite(nearest_dist_sq)) {
                        herbivore_nearest_plant_sum += std::sqrt(std::max(nearest_dist_sq, 0.0));
                        ++herbivore_nearest_plant_samples;
                    } else {
                        ++herbivore_nearest_plant_miss;
                    }
                }
            }
            if (plant_index == nullptr) {
                continue;
            }
            const auto* species_registry = world.plant_species_registry();
            const EcologicalTraitComponent default_ecology{};
            const auto* ecology_traits = registry.try_get<EcologicalTraitComponent>(entity);
            if (ecology_traits == nullptr) {
                ecology_traits = &default_ecology;
            }
            const double local_pressure =
                ComputeLocalNichePressure(registry, creature_index, entity, transform.position, *ecology_traits);
            const double local_competition_multiplier = competition_multiplier(local_pressure, competition_alpha);
            const double search_radius = intent.reach + 2.0;

            plant_candidates.clear();
            plant_index->for_each_in_radius(
                registry,
                transform.position,
                search_radius,
                [&](entt::entity plant_entity, double distance_sq) {
                    ++plant_candidates_seen;
                    const auto* plant = registry.try_get<PlantComponent>(plant_entity);
                    const auto* plant_transform = registry.try_get<TransformComponent>(plant_entity);
                    const auto* stable = registry.try_get<EntityStableIdComponent>(plant_entity);
                    if (plant == nullptr || plant_transform == nullptr || !plant->alive) {
                        return;
                    }
                    const double distance = std::sqrt(std::max(distance_sq, 0.0));
                    if (distance > intent.reach + plant->radius) {
                        return;
                    }
                    ++plant_candidates_in_reach;
                    plant_candidates.push_back(PlantFeedCandidate{
                        .plant = plant_entity,
                        .stable_id = stable != nullptr ? stable->id : static_cast<EntityStableId>(entt::to_integral(plant_entity)),
                        .distance_sq = distance_sq,
                        .energy = plant->energy,
                    });
                });
            sort_candidates_deterministic(plant_candidates);

            const auto* source_stable = registry.try_get<EntityStableIdComponent>(entity);
            const EntityStableId source_id =
                source_stable != nullptr ? source_stable->id : static_cast<EntityStableId>(entt::to_integral(entity));
            double planned_remaining_capacity = remaining_capacity;
            double planned_remaining_transfer = remaining_transfer;
            for (const PlantFeedCandidate& candidate : plant_candidates) {
                if (planned_remaining_transfer <= 0.0 || planned_remaining_capacity <= 0.0) {
                    break;
                }
                const auto* plant = registry.try_get<PlantComponent>(candidate.plant);
                if (plant == nullptr || !plant->alive) {
                    continue;
                }
                const PlantSpecies fallback_species{};
                const PlantSpecies& species =
                    species_registry != nullptr ? species_registry->get(plant->species_id) : fallback_species;
                const double transferable =
                    std::min({planned_remaining_transfer, planned_remaining_capacity, plant->energy});
                if (transferable <= 0.0) {
                    continue;
                }
                PlantSpeciesTraits feeding_traits = species.traits;
                if (!enable_plant_defense_costs) {
                    feeding_traits.hardness = 0.0;
                    feeding_traits.toxicity = 0.0;
                    feeding_traits.thorn_damage = 0.0;
                    feeding_traits.handling_time = 0.0;
                }
                FeedingCompatibility feeding = compute_trait_mediated_feeding(
                    *ecology_traits, feeding_traits, plant->energy, intent.rate, dt);
                feeding.base_transfer = std::min(feeding.base_transfer, transferable);
                const double raw_net_gain = std::max(0.0, feeding.net_gain);
                const double planned_net_gain =
                    std::min(planned_remaining_capacity, raw_net_gain * local_competition_multiplier);
                const double requested_transfer = std::min(plant->energy, feeding.base_transfer);
                if (requested_transfer <= 0.0 && planned_net_gain <= 0.0) {
                    continue;
                }
                herbivore_claims.push_back(HerbivoreFeedingClaim{
                    .claim = FeedingClaim{
                        .source = entity,
                        .target = candidate.plant,
                        .source_id = source_id,
                        .target_id = candidate.stable_id,
                        .amount = requested_transfer,
                    },
                    .actor_position = transform.position,
                    .requested_transfer = requested_transfer,
                    .intent_rate = intent.rate,
                    .local_pressure = local_pressure,
                    .local_competition_multiplier = local_competition_multiplier,
                });
                planned_remaining_transfer -= requested_transfer;
                planned_remaining_capacity = std::max(0.0, planned_remaining_capacity - planned_net_gain);
            }
            continue;
        }

        if (diet.type != DietType::Carnivore || creature_index == nullptr) {
            continue;
        }

        auto* combat = registry.try_get<CombatComponent>(entity);
        auto* pursuit = registry.try_get<PursuitComponent>(entity);
        if (combat == nullptr || pursuit == nullptr) {
            continue;
        }

        if (combat->attack_timer > 0.0) {
            combat->attack_timer = std::max(0.0, combat->attack_timer - dt);
        }

        auto disengage = [&]() {
            if (registry.valid(pursuit->target_entity)) {
                const entt::entity target = pursuit->target_entity;
                context.commands().queue_registry_mutation([target](entt::registry& apply_registry) {
                    if (apply_registry.valid(target)) {
                        apply_registry.remove<ThreatComponent>(target);
                    }
                });
            }
            pursuit->target_entity = entt::null;
            pursuit->pursuit_time = 0.0;
            combat->target = entt::null;
        };

        const double engage_distance = std::max(0.1, pursuit->engage_distance);
        const double engage_distance_sq = engage_distance * engage_distance;

        bool has_target = is_valid_prey(registry, entity, pursuit->target_entity);
        if (has_target) {
            const auto& prey_transform = registry.get<TransformComponent>(pursuit->target_entity);
            if (planar_distance_sq(transform.position, prey_transform.position) > engage_distance_sq) {
                has_target = false;
            }
        }

        if (!has_target) {
            entt::entity nearest = entt::null;
            double nearest_dist_sq = std::numeric_limits<double>::max();
            creature_index->for_each_in_radius(
                registry,
                transform.position,
                engage_distance,
                [&](entt::entity prey_entity, double distance_sq) {
                    if (!is_valid_prey(registry, entity, prey_entity)) {
                        return;
                    }
                    if (distance_sq < nearest_dist_sq) {
                        nearest_dist_sq = distance_sq;
                        nearest = prey_entity;
                    }
                });

            if (nearest == entt::null) {
                disengage();
                continue;
            }

            pursuit->target_entity = nearest;
            pursuit->pursuit_time = 0.0;
            combat->target = nearest;
            has_target = true;
        }

        if (!has_target) {
            continue;
        }

        pursuit->pursuit_time += dt;
        const double pursuit_timeout_scale = std::clamp(tuning_.pursuit_timeout_scale, 0.2, 5.0);
        if (pursuit->pursuit_time > pursuit->max_pursuit_time * pursuit_timeout_scale) {
            disengage();
            continue;
        }

        const entt::entity prey = pursuit->target_entity;
        auto& prey_transform = registry.get<TransformComponent>(prey);
        auto& prey_metabolism = registry.get<MetabolismComponent>(prey);
        auto& prey_health = registry.get<HealthComponent>(prey);

        const Vec3 threat_dir = safe_direction(prey_transform.position, transform.position);
        context.commands().queue_registry_mutation(
            [prey, entity, threat_dir](entt::registry& apply_registry) {
                if (apply_registry.valid(prey)) {
                    apply_registry.emplace_or_replace<ThreatComponent>(
                        prey,
                        ThreatComponent{.attacker_entity = entity, .threat_direction = threat_dir});
                }
            });
        combat->target = prey;

        const double dist_sq = planar_distance_sq(transform.position, prey_transform.position);
        const double attack_reach = std::max(0.1, combat->attack_reach);
        const bool in_attack_range = dist_sq <= (attack_reach * attack_reach);
        if (ecological_memory != nullptr && ecological_memory->enabled()) {
            const double danger_rate = in_attack_range ? 0.35 : 0.08;
            ecological_memory->deposit(EcologicalMemoryTrace::Danger, prey_transform.position, danger_rate * dt);
        }
        if (patch_grid != nullptr && patch_grid->enabled()) {
            const EcoPatchId prey_patch = patch_grid->patch_at(prey_transform.position);
            patch_grid->queue_impact(PatchImpact{
                .tick = context.tick_count(),
                .patch_id = prey_patch,
                .kind = PatchImpactKind::PredationDanger,
                .source_entity_id = static_cast<std::uint64_t>(entt::to_integral(entity)),
                .source_stable_id = registry.all_of<EntityStableIdComponent>(entity)
                                        ? registry.get<EntityStableIdComponent>(entity).id
                                        : static_cast<std::uint64_t>(entt::to_integral(entity)),
                .target_entity_id = static_cast<std::uint64_t>(entt::to_integral(prey)),
                .target_stable_id = registry.all_of<EntityStableIdComponent>(prey)
                                        ? registry.get<EntityStableIdComponent>(prey).id
                                        : static_cast<std::uint64_t>(entt::to_integral(prey)),
                .damage_milli = static_cast<std::int32_t>((in_attack_range ? 1000.0 : 200.0)),
            });
        }

        if (!wants_attack || !in_attack_range || combat->attack_timer > 0.0) {
            continue;
        }

        const double cooldown_scale = std::clamp(tuning_.attack_cooldown_scale, 0.2, 5.0);
        const double attack_window_s =
            std::clamp(std::max(dt, combat->attack_cooldown * cooldown_scale), dt, 0.20);
        const double damage = std::max(
            0.0,
            combat->attack_power * std::clamp(tuning_.predation_damage_scale, 0.1, 5.0) * attack_window_s);
        if (damage <= 0.0) {
            continue;
        }

        prey_health.health -= damage;
        if (auto* prey_ledger = registry.try_get<EcologicalFitnessLedgerComponent>(prey)) {
            prey_ledger->predation_damage_taken += damage;
        }
        combat->damage_dealt += damage;
        combat->attack_timer =
            std::max(0.01, combat->attack_cooldown * cooldown_scale);

        if (prey_health.health > 0.0) {
            continue;
        }
        if (ecological_memory != nullptr && ecological_memory->enabled()) {
            ecological_memory->deposit(EcologicalMemoryTrace::Danger, prey_transform.position, 2.0);
            ecological_memory->deposit(EcologicalMemoryTrace::CorpseNutrients,
                                       prey_transform.position,
                                       std::max(0.5, prey_metabolism.energy * 0.20));
        }
        if (patch_grid != nullptr && patch_grid->enabled()) {
            const EcoPatchId prey_patch = patch_grid->patch_at(prey_transform.position);
            patch_grid->queue_impact(PatchImpact{
                .tick = context.tick_count(),
                .patch_id = prey_patch,
                .kind = PatchImpactKind::CorpseNutrientPulse,
                .source_entity_id = static_cast<std::uint64_t>(entt::to_integral(entity)),
                .source_stable_id = registry.all_of<EntityStableIdComponent>(entity)
                                        ? registry.get<EntityStableIdComponent>(entity).id
                                        : static_cast<std::uint64_t>(entt::to_integral(entity)),
                .target_entity_id = static_cast<std::uint64_t>(entt::to_integral(prey)),
                .target_stable_id = registry.all_of<EntityStableIdComponent>(prey)
                                        ? registry.get<EntityStableIdComponent>(prey).id
                                        : static_cast<std::uint64_t>(entt::to_integral(prey)),
                .energy_milli = static_cast<std::int32_t>(std::max(0.0, prey_metabolism.energy) * 1000.0),
            });
        }
        if (auto* soil = context.world().soil_volume()) {
            soil->mark_soil_water_active_region(prey_transform.position, 2);
        }

        // Kill and energy transfer.
        const double harvestable = std::max(
            0.0,
            prey_metabolism.energy * combat->conversion_efficiency *
                std::clamp(tuning_.predation_conversion_efficiency_scale, 0.1, 5.0));
        const double transferable = std::min({remaining_transfer, remaining_capacity, harvestable});
        if (transferable > 0.0) {
            metabolism.energy += transferable;
            remaining_transfer -= transferable;
            remaining_capacity -= transferable;
            prey_metabolism.energy = std::max(0.0, prey_metabolism.energy - transferable);
            ++fed_count;
            if (auto* predator_ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
                predator_ledger->prey_energy_gained += transferable;
                ++predator_ledger->feeding_events;
                record_successful_feed(*predator_ledger, context.tick_count());
            }

            if (auto* memory = registry.try_get<MemoryComponent>(entity)) {
                memory->last_feed_bearing =
                    ComputeRelativeBearing(registry, entity, prey_transform.position);
                memory->ticks_since_feed = 0;
            }

            if (stats != nullptr) {
                stats->energy_transferred_last_tick += transferable;
            }
            if (telemetry != nullptr) {
                FeedingEventData fd;
                fd.actor_id = static_cast<std::uint32_t>(entity);
                fd.target_id = static_cast<std::uint32_t>(prey);
                fd.energy_transferred = transferable;
                fd.actor_energy_before = static_cast<float>(metabolism.energy - transferable);
                fd.target_energy_before = static_cast<float>(prey_metabolism.energy + transferable);
                fd.is_carnivore = true;
                if (const auto* transform_ptr = registry.try_get<TransformComponent>(entity)) {
                    fd.x = static_cast<float>(transform_ptr->position.x);
                    fd.z = static_cast<float>(transform_ptr->position.z);
                }
                if (patch_grid != nullptr && patch_grid->enabled()) {
                    const auto sample = patch_grid->sample(prey_transform.position, 0);
                    fd.eco_patch_id = patch_grid->patch_at(prey_transform.position);
                    fd.patch_stage = static_cast<std::uint8_t>(sample.stage);
                    fd.patch_total_biomass = sample.total_biomass;
                    fd.patch_grazing_short = sample.grazing_short;
                    fd.patch_grazing_long = sample.grazing_long;
                    fd.patch_corpse_nutrients = sample.corpse_nutrients;
                    fd.patch_danger = sample.danger;
                    fd.patch_moisture = sample.moisture;
                }
                if (const auto* g = registry.try_get<GenomeHandleComponent>(entity)) {
                    fd.actor_genome = g->id;
                    if (species_index != nullptr) {
                        fd.actor_species = species_index->get_species(g->id);
                    }
                }
                telemetry->emit_feeding(context.simulation_time(), fd);
            }
        }

        to_destroy.push_back(prey);
        disengage();
    }

    std::stable_sort(herbivore_claims.begin(), herbivore_claims.end(), [](const auto& a, const auto& b) {
        if (a.claim.target_id != b.claim.target_id) {
            return a.claim.target_id < b.claim.target_id;
        }
        return a.claim.source_id < b.claim.source_id;
    });
    const auto* species_registry = world.plant_species_registry();
    for (const HerbivoreFeedingClaim& queued_claim : herbivore_claims) {
        if (!registry.valid(queued_claim.claim.source) || !registry.valid(queued_claim.claim.target)) {
            continue;
        }
        auto* metabolism = registry.try_get<MetabolismComponent>(queued_claim.claim.source);
        auto* plant = registry.try_get<PlantComponent>(queued_claim.claim.target);
        auto* plant_transform = registry.try_get<TransformComponent>(queued_claim.claim.target);
        if (metabolism == nullptr || plant == nullptr || plant_transform == nullptr || !plant->alive) {
            continue;
        }

        const double remaining_capacity = std::max(0.0, metabolism->max_energy - metabolism->energy);
        const double transferable = std::min({queued_claim.requested_transfer, remaining_capacity, plant->energy});
        if (transferable <= 0.0) {
            continue;
        }

        const EcologicalTraitComponent default_ecology{};
        const auto* ecology_traits = registry.try_get<EcologicalTraitComponent>(queued_claim.claim.source);
        if (ecology_traits == nullptr) {
            ecology_traits = &default_ecology;
        }
        const PlantSpecies fallback_species{};
        const PlantSpecies& species =
            species_registry != nullptr ? species_registry->get(plant->species_id) : fallback_species;
        PlantSpeciesTraits feeding_traits = species.traits;
        if (!enable_plant_defense_costs) {
            feeding_traits.hardness = 0.0;
            feeding_traits.toxicity = 0.0;
            feeding_traits.thorn_damage = 0.0;
            feeding_traits.handling_time = 0.0;
        }
        FeedingCompatibility feeding =
            compute_trait_mediated_feeding(*ecology_traits, feeding_traits, plant->energy, queued_claim.intent_rate, dt);
        feeding.base_transfer = std::min(feeding.base_transfer, transferable);
        if (feeding.base_transfer < transferable) {
            feeding = compute_trait_mediated_feeding(
                *ecology_traits,
                feeding_traits,
                feeding.base_transfer,
                feeding.base_transfer / std::max(dt, 1e-9),
                dt);
        }

        const double raw_net_gain = std::max(0.0, feeding.net_gain);
        const double net_gain = std::min(remaining_capacity, raw_net_gain * queued_claim.local_competition_multiplier);
        const double applied_transfer = std::min(plant->energy, feeding.base_transfer);
        if (applied_transfer <= 0.0 && net_gain <= 0.0) {
            continue;
        }

        const double actor_energy_before = metabolism->energy;
        const double target_energy_before = plant->energy;
        metabolism->energy = std::clamp(metabolism->energy + net_gain, 0.0, metabolism->max_energy);
        plant->energy -= applied_transfer;
        const double plant_hazard_damage = feeding.toxin_damage + feeding.thorn_damage;
        const EcoPatchId eco_patch_id =
            patch_grid != nullptr && patch_grid->enabled()
                ? patch_grid->patch_at(plant_transform->position)
                : kInvalidEcoPatchId;
        PatchGrowthFactors patch_sample{};
        if (patch_grid != nullptr && patch_grid->enabled()) {
            patch_sample = patch_grid->sample(eco_patch_id, plant->species_id);
            const auto* source_stable = registry.try_get<EntityStableIdComponent>(queued_claim.claim.source);
            const auto* target_stable = registry.try_get<EntityStableIdComponent>(queued_claim.claim.target);
            const auto* lineage = registry.try_get<LineageComponent>(queued_claim.claim.source);
            patch_grid->queue_impact(PatchImpact{
                .tick = context.tick_count(),
                .patch_id = eco_patch_id,
                .kind = PatchImpactKind::Graze,
                .source_entity_id = static_cast<std::uint64_t>(entt::to_integral(queued_claim.claim.source)),
                .source_stable_id = source_stable != nullptr ? source_stable->id
                                                             : static_cast<std::uint64_t>(entt::to_integral(queued_claim.claim.source)),
                .target_entity_id = static_cast<std::uint64_t>(entt::to_integral(queued_claim.claim.target)),
                .target_stable_id = target_stable != nullptr ? target_stable->id
                                                             : static_cast<std::uint64_t>(entt::to_integral(queued_claim.claim.target)),
                .lineage_id = lineage != nullptr ? lineage->lineage_id : 0,
                .founder_lineage = lineage != nullptr ? lineage->founder_lineage : 0,
                .generation = lineage != nullptr ? lineage->generation : 0,
                .plant_species_id = plant->species_id,
                .resource_guild = static_cast<std::uint8_t>(plant->species_id % kEcoPatchGuildCount),
                .amount_milli = static_cast<std::int32_t>(applied_transfer * 1000.0),
                .energy_milli = static_cast<std::int32_t>(net_gain * 1000.0),
                .damage_milli = static_cast<std::int32_t>(plant_hazard_damage * 1000.0),
            });
        }
        if (auto* soil = context.world().soil_volume()) {
            soil->mark_soil_water_active_region(plant_transform->position);
        }

        if (ecological_memory != nullptr && ecological_memory->enabled()) {
            ecological_memory->deposit(EcologicalMemoryTrace::Grazing,
                                       plant_transform->position,
                                       applied_transfer * 0.12);
            if (plant_hazard_damage > 0.0) {
                ecological_memory->deposit(EcologicalMemoryTrace::Danger,
                                           plant_transform->position,
                                           plant_hazard_damage * 0.20);
            }
        }
        if (auto* health = registry.try_get<HealthComponent>(queued_claim.claim.source)) {
            health->health = std::max(0.0, health->health - feeding.toxin_damage - feeding.thorn_damage);
        }
        ++fed_count;

        if (auto* ecology_signature = registry.try_get<EcologySignatureComponent>(queued_claim.claim.source)) {
            AccumulateEcologySignature(*ecology_signature,
                                       species,
                                       net_gain,
                                       feeding.access,
                                       feeding.toxin_damage,
                                       feeding.thorn_damage,
                                       queued_claim.local_pressure);
        }
        if (auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(queued_claim.claim.source)) {
            const std::uint8_t bucket = resource_bucket_for_species(plant->species_id);
            if (bucket < ledger->gross_resource_energy.size()) {
                ledger->gross_resource_energy[bucket] += feeding.gross_gain;
                ledger->net_resource_energy[bucket] += net_gain;
                ledger->resource_attempts[bucket] += 1.0;
            }
            ledger->toxin_damage += feeding.toxin_damage;
            ledger->thorn_damage += feeding.thorn_damage;
            ledger->competition_integral += queued_claim.local_pressure;
            ledger->access_integral += feeding.access;
            ++ledger->feeding_events;
            if (net_gain >= kSuccessfulFeedMinNetGain) {
                record_successful_feed(*ledger, context.tick_count());
            }
        }

        if (auto* patch_memory = registry.try_get<PatchMemoryComponent>(queued_claim.claim.source)) {
            const double grazing_level =
                ecological_memory != nullptr
                    ? ecological_memory->sample(EcologicalMemoryTrace::Grazing, plant_transform->position)
                    : 0.0;
            const double plant_density = std::clamp(plant->energy / std::max(1.0, plant->max_energy), 0.0, 1.0);
            const PatchMemoryUpdate patch_event = UpdatePatchMemory(*patch_memory,
                                                                     eco_patch_id != kInvalidEcoPatchId
                                                                         ? static_cast<std::uint32_t>(eco_patch_id)
                                                                         : plant->patch_id,
                                                                     plant_transform->position,
                                                                     context.tick_count(),
                                                                     net_gain,
                                                                     plant_hazard_damage,
                                                                     grazing_level,
                                                                     plant_density);
            if (patch_event.updated && telemetry != nullptr) {
                PatchMemoryEventData pd;
                pd.entity_id = static_cast<std::uint32_t>(queued_claim.claim.source);
                if (const auto* handle = registry.try_get<GenomeHandleComponent>(queued_claim.claim.source)) {
                    pd.genome_id = handle->id;
                    if (species_index != nullptr) {
                        pd.species_id = species_index->get_species(handle->id);
                    }
                }
                pd.event_type = patch_event.event_type;
                pd.slot_index = patch_event.slot_index;
                pd.patch_id = patch_event.patch_id;
                pd.old_expected_food = static_cast<float>(patch_event.old_expected_food);
                pd.new_expected_food = static_cast<float>(patch_event.new_expected_food);
                pd.old_expected_risk = static_cast<float>(patch_event.old_expected_risk);
                pd.new_expected_risk = static_cast<float>(patch_event.new_expected_risk);
                pd.visit_count = patch_event.visit_count;
                pd.time_since_last_visit = patch_event.time_since_last_visit;
                pd.food_gain_since_entry = static_cast<float>(patch_event.food_gain_since_entry);
                pd.hazard_since_entry = static_cast<float>(patch_event.hazard_since_entry);
                pd.grazing_at_entry = static_cast<float>(patch_event.grazing_at_entry);
                pd.grazing_at_exit = static_cast<float>(patch_event.grazing_at_exit);
                pd.plant_density_at_entry = static_cast<float>(patch_event.plant_density_at_entry);
                pd.plant_density_at_exit = static_cast<float>(patch_event.plant_density_at_exit);
                telemetry->emit_patch_memory_event(context.simulation_time(), pd);
            }
        }

        if (auto* memory = registry.try_get<MemoryComponent>(queued_claim.claim.source)) {
            memory->last_feed_bearing =
                ComputeRelativeBearing(registry, queued_claim.claim.source, plant_transform->position);
            memory->ticks_since_feed = 0;
        }

        if (telemetry != nullptr) {
            FeedingEventData fd;
            fd.actor_id = static_cast<std::uint32_t>(queued_claim.claim.source);
            fd.target_id = static_cast<std::uint32_t>(queued_claim.claim.target);
            fd.energy_transferred = net_gain;
            fd.actor_energy_before = static_cast<float>(actor_energy_before);
            fd.target_energy_before = static_cast<float>(target_energy_before);
            fd.plant_species_id = plant->species_id;
            fd.plant_patch_id = plant->patch_id;
            fd.eco_patch_id = eco_patch_id == kInvalidEcoPatchId ? 0 : eco_patch_id;
            fd.patch_stage = static_cast<std::uint8_t>(patch_sample.stage);
            fd.resource_guild = static_cast<std::uint8_t>(plant->species_id % kEcoPatchGuildCount);
            fd.pre_patch_total_biomass = patch_sample.total_biomass;
            fd.post_patch_total_biomass =
                std::max(0.0, patch_sample.total_biomass - applied_transfer * 0.015);
            fd.pre_patch_grazing_short = patch_sample.grazing_short;
            fd.pre_patch_grazing_long = patch_sample.grazing_long;
            fd.pre_patch_corpse = patch_sample.corpse_nutrients;
            fd.pre_patch_danger = patch_sample.danger;
            fd.patch_total_biomass = patch_sample.total_biomass;
            fd.patch_grazing_short = patch_sample.grazing_short;
            fd.patch_grazing_long = patch_sample.grazing_long;
            fd.patch_corpse_nutrients = patch_sample.corpse_nutrients;
            fd.patch_danger = patch_sample.danger;
            fd.patch_moisture = patch_sample.moisture;
            fd.patch_recovery_score =
                std::clamp(0.35 * patch_sample.moisture +
                               0.25 * patch_sample.corpse_nutrients +
                               0.20 * patch_sample.total_biomass / 80.0 -
                               0.15 * patch_sample.grazing_short -
                               0.10 * patch_sample.grazing_long,
                           0.0,
                           1.0);
            if (patch_grid != nullptr && patch_grid->enabled()) {
                if (const auto* life_history =
                        registry.try_get<PatchLifeHistoryComponent>(queued_claim.claim.source);
                    life_history != nullptr &&
                    life_history->birth_patch_id != PlantComponent::kNoPatch) {
                    const Vec3 birth_center = patch_grid->patch_center(life_history->birth_patch_id);
                    const Vec3 delta{queued_claim.actor_position.x - birth_center.x,
                                     0.0,
                                     queued_claim.actor_position.z - birth_center.z};
                    fd.distance_from_birth_patch = std::sqrt(delta.x * delta.x + delta.z * delta.z);
                }
                if (const auto* patch_memory =
                        registry.try_get<PatchMemoryComponent>(queued_claim.claim.source);
                    patch_memory != nullptr && patch_memory->previous_patch_id != PlantComponent::kNoPatch &&
                    eco_patch_id != kInvalidEcoPatchId) {
                    fd.distance_from_last_feed_patch =
                        patch_memory->previous_patch_id == static_cast<std::uint32_t>(eco_patch_id) ? 0.0
                                                                                                    : 1.0;
                }
            }
            fd.feeding_access = feeding.access;
            fd.local_competition_pressure = queued_claim.local_pressure;
            fd.toxin_damage = feeding.toxin_damage;
            fd.thorn_damage = feeding.thorn_damage;
            fd.x = static_cast<float>(queued_claim.actor_position.x);
            fd.z = static_cast<float>(queued_claim.actor_position.z);
            fd.is_carnivore = false;
            if (const auto* g = registry.try_get<GenomeHandleComponent>(queued_claim.claim.source)) {
                fd.actor_genome = g->id;
                if (species_index != nullptr) {
                    fd.actor_species = species_index->get_species(g->id);
                }
            }
            telemetry->emit_feeding(context.simulation_time(), fd);
        }

        if (stats != nullptr) {
            stats->energy_transferred_last_tick += net_gain;
            stats->ecology_access_sum_last_tick += feeding.access;
            stats->ecology_competition_sum_last_tick += queued_claim.local_pressure;
            stats->toxin_damage_last_tick += feeding.toxin_damage;
            stats->thorn_damage_last_tick += feeding.thorn_damage;
            stats->ecology_feeding_events_last_tick += 1;
            const std::size_t resource_idx = static_cast<std::size_t>(plant->species_id);
            if (resource_idx < stats->resource_feeding_events_last_tick.size()) {
                stats->resource_energy_consumed_last_tick[resource_idx] += net_gain;
                stats->resource_access_sum_last_tick[resource_idx] += feeding.access;
                stats->resource_toxin_damage_last_tick[resource_idx] += feeding.toxin_damage;
                stats->resource_competition_pressure_sum_last_tick[resource_idx] += queued_claim.local_pressure;
                stats->resource_feeding_events_last_tick[resource_idx] += 1;
            }
        }

        if (plant->energy <= 0.0) {
            plant->energy = 0.0;
            plant->alive = false;
            plant->time_since_depleted = 0.0;
            if (patch_grid != nullptr && patch_grid->enabled()) {
                const auto* source_stable = registry.try_get<EntityStableIdComponent>(queued_claim.claim.source);
                const auto* target_stable = registry.try_get<EntityStableIdComponent>(queued_claim.claim.target);
                patch_grid->queue_impact(PatchImpact{
                    .tick = context.tick_count(),
                    .patch_id = eco_patch_id,
                    .kind = PatchImpactKind::PlantDepleted,
                    .source_entity_id = static_cast<std::uint64_t>(entt::to_integral(queued_claim.claim.source)),
                    .source_stable_id = source_stable != nullptr ? source_stable->id
                                                                 : static_cast<std::uint64_t>(entt::to_integral(queued_claim.claim.source)),
                    .target_entity_id = static_cast<std::uint64_t>(entt::to_integral(queued_claim.claim.target)),
                    .target_stable_id = target_stable != nullptr ? target_stable->id
                                                                 : static_cast<std::uint64_t>(entt::to_integral(queued_claim.claim.target)),
                    .plant_species_id = plant->species_id,
                    .resource_guild = static_cast<std::uint8_t>(plant->species_id % kEcoPatchGuildCount),
                    .amount_milli = 1000,
                });
            }
        }
    }

    std::sort(to_destroy.begin(), to_destroy.end());
    to_destroy.erase(std::unique(to_destroy.begin(), to_destroy.end()), to_destroy.end());
    for (const entt::entity dead : to_destroy) {
        if (lineage_registry != nullptr) {
            if (const auto* lineage = registry.try_get<LineageComponent>(dead);
                lineage != nullptr) {
                if (const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(dead)) {
                    lineage_registry->record_death(lineage->lineage_id, *ledger);
                }
            }
        }
        context.commands().queue_destroy(dead,
                                         [counters,
                                          telemetry,
                                          species_index,
                                          sim_time = context.simulation_time()](
                                             entt::registry& apply_registry,
                                             entt::entity doomed) {
                                             if (telemetry != nullptr) {
                                                 DeathEventData d;
                                                 d.entity_id = static_cast<std::uint32_t>(doomed);
                                                 d.cause = DeathCause::PREDATION;
                                                 if (const auto* metabolism =
                                                         apply_registry.try_get<MetabolismComponent>(doomed)) {
                                                     d.energy = metabolism->energy;
                                                     d.max_energy = metabolism->max_energy;
                                                     d.age = metabolism->age;
                                                 }
                                                 if (const auto* genome =
                                                         apply_registry.try_get<GenomeHandleComponent>(doomed)) {
                                                     d.genome_id = genome->id;
                                                     if (species_index != nullptr) {
                                                         d.species_id = species_index->get_species(genome->id);
                                                     }
                                                 }
                                                 if (const auto* transform =
                                                         apply_registry.try_get<TransformComponent>(doomed)) {
                                                     d.x = static_cast<float>(transform->position.x);
                                                     d.z = static_cast<float>(transform->position.z);
                                                 }
                                                 if (const auto* fitness =
                                                         apply_registry.try_get<FitnessComponent>(doomed)) {
                                                     d.offspring_count = fitness->offspring_count;
                                                     d.fitness = fitness->last_fitness;
                                                 }
                                                 telemetry->emit_death(sim_time, d);
                                             }
                                             if (counters != nullptr) {
                                                 ++counters->deaths_total;
                                             }
                                         });
    }

    if (fed_count > 0) {
        spdlog::trace("FeedingSystem: Fed {} times this tick", fed_count);
    }

    if (!debug_enabled_) {
        return;
    }
    debug_accumulator_ += dt;
    if (debug_interval_s_ > 0.0 && debug_accumulator_ + 1e-9 < debug_interval_s_) {
        return;
    }
    if (debug_interval_s_ > 0.0) {
        debug_accumulator_ = std::fmod(debug_accumulator_, debug_interval_s_);
    } else {
        debug_accumulator_ = 0.0;
    }

    const double sim_time = context.simulation_time();
    {
        const double transferred = (stats != nullptr) ? stats->energy_transferred_last_tick : 0.0;
        const double avg_nearest_plant = herbivore_nearest_plant_samples > 0
                                             ? herbivore_nearest_plant_sum /
                                                   static_cast<double>(herbivore_nearest_plant_samples)
                                             : -1.0;
        spdlog::info("[feeding-debug t={:.2f}] actors={} herbivores={} carnivores={} non_finite_pos={} hungry={} fed_count={} transferred={:.6f} plant_seen={} plant_in_reach={} avg_nearest_plant={:.3f} nearest_miss={} herb_x=[{:.2f},{:.2f}] herb_z=[{:.2f},{:.2f}] plant_index={} creature_index={}",
                     sim_time,
                     actor_count,
                     herbivore_actor_count,
                     carnivore_actor_count,
                     non_finite_position_count,
                     hungry_count,
                     fed_count,
                     transferred,
                     plant_candidates_seen,
                     plant_candidates_in_reach,
                     avg_nearest_plant,
                     herbivore_nearest_plant_miss,
                     std::isfinite(herbivore_min_x) ? herbivore_min_x : -1.0,
                     std::isfinite(herbivore_max_x) ? herbivore_max_x : -1.0,
                     std::isfinite(herbivore_min_z) ? herbivore_min_z : -1.0,
                     std::isfinite(herbivore_max_z) ? herbivore_max_z : -1.0,
                     plant_index != nullptr ? "yes" : "no",
                       creature_index != nullptr ? "yes" : "no");
    }
}

}  // namespace evolution::sim
