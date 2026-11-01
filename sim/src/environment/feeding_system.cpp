#include "evolution/sim/environment/feeding_system.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <cstdint>
#include <unordered_map>
#include <vector>
#include <thread>

#include <spdlog/spdlog.h>

#include "evolution/sim/action_observation.h"
#include "evolution/sim/components.h"
#include "evolution/sim/creature_death_settlement.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/ecology.h"
#include "evolution/sim/environment/feeding_interaction.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/hot/feeding_claims.h"
#include "evolution/sim/hot/creature_frame_query.h"
#include "evolution/sim/hot/plant_frame_query.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

constexpr double kSuccessfulFeedEnergyQuantum = 0.05;

// Account for early exits from pursuit without including nested telemetry work.
struct FeedingScopedTime {
    double& elapsed_ms;
    const double& excluded_ms;
    double excluded_begin{excluded_ms};
    std::chrono::steady_clock::time_point begin{std::chrono::steady_clock::now()};

    ~FeedingScopedTime() {
        elapsed_ms += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - begin).count()
            - (excluded_ms - excluded_begin);
    }
};

[[nodiscard]] double deterministic_attempt_roll(EntityStableId consumer,
                                                EntityStableId resource,
                                                std::uint64_t tick,
                                                std::uint32_t sequence) noexcept {
    std::uint64_t x = consumer ^ (resource + 0x9e3779b97f4a7c15ULL + (consumer << 6U) + (consumer >> 2U));
    x ^= tick + 0x517cc1b727220a95ULL + (x << 7U) + (x >> 3U);
    x ^= static_cast<std::uint64_t>(sequence) * 0x94d049bb133111ebULL;
    x ^= x >> 30U; x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27U; x *= 0x94d049bb133111ebULL;
    x ^= x >> 31U;
    return static_cast<double>(x >> 11U) * (1.0 / 9007199254740992.0);
}

void record_successful_feed(FeedingExperienceComponent& experience,
                            std::uint64_t tick,
                            ActionSource eat_source = ActionSource::None) noexcept {
    experience.record_successful_feed(tick, eat_source);
}

[[nodiscard]] EntityStableId StableIdOf(const entt::registry& registry, entt::entity entity) noexcept {
    const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
    return stable != nullptr ? stable->id : 0;
}

// Observation components are emplaced at phenotype build, so recording only writes the
// actor's own row and never changes storage layout.
void ObserveFeed(entt::registry& registry, entt::entity actor, entt::entity target, std::uint64_t tick) {
    if (auto* observation = registry.try_get<ActionObservationComponent>(actor)) {
        observation->last_feed_tick = tick;
        observation->last_feed_target = StableIdOf(registry, target);
    }
}

[[nodiscard]] ActionSource EatSourceFor(entt::registry& registry,
                                        const DecisionBuffer& decisions,
                                        entt::entity entity) noexcept {
    if (const auto* decision = decisions.try_get(entity);
        decision != nullptr) {
        return decision->eat_source;
    }
    if (const auto* actuation = registry.try_get<ActuationComponent>(entity);
        actuation != nullptr) {
        return actuation->eat_source;
    }
    return ActionSource::None;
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
    return std::clamp(angle / std::numbers::pi_v<double>, -1.0, 1.0);
}

[[nodiscard]] double ComputeLocalNichePressure(entt::registry& registry,
                                               const CreaturePhaseQueries& queries,
                                               entt::entity subject, const Vec3& position,
                                               const EcologicalTraitComponent& traits) noexcept {
    constexpr double sigma_trait = 0.75;
    constexpr double sigma_space = 8.0;
    constexpr double inv_two_trait_sq = 1.0 / (2.0 * sigma_trait * sigma_trait);
    constexpr double inv_two_space_sq = 1.0 / (2.0 * sigma_space * sigma_space);
    double pressure = 0.0;
    queries.for_each(position, subject, sigma_space * 2.5,
        [&](std::size_t row, entt::entity other, double distance_sq) {
            // Earlier actors can change energy during this scan.
            if (registry.get<MetabolismComponent>(other).energy <= 0.0) return;
            const auto& state = queries.states[row];
            if (!state.has_ecology) return;
            const double trait_distance_sq = ecological_trait_distance_sq(traits, state.ecology);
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
    std::uint8_t species_id{0};
    double distance_sq{0.0};
    double energy{0.0};
    std::int32_t food_record_index{-1};
    // Copied into the immutable proposal batch before worker execution.
    PlantSpeciesTraits traits{};
    float contact_alignment{1.0F};
};

struct FeedingGeometryInput {
    entt::entity entity{entt::null};
    EntityStableId stable_id{0};
    Vec3 position{}, velocity{};
    double reach{0.0};
    float relative_speed{0.0F};
};

struct FeedingGeometryOutput {
    std::vector<PlantFeedCandidate> candidates;
    std::vector<FeedingContact> contacts;
    std::size_t seen{0};
    // Cache all rows in the query cells, not just currently in-range resources.
    std::vector<std::uint32_t> search_rows;
    PlantFrameCellBounds search_bounds;
    entt::entity search_consumer{entt::null};
    std::uint64_t search_topology{0}, search_tick{0};
};

// All inputs are snapshots; each dispatched item exclusively owns its output.
void gather_feeding_geometry(const FeedingGeometryInput& input,
                             const PlantFrameTable& plants,
                             const std::vector<FoodRecord>& foods,
                             const std::vector<std::int32_t>& food_by_row,
                             double dt, std::uint64_t topology, std::uint64_t tick,
                             FeedingGeometryOutput& output) {
    const double search_radius = input.reach + 2.0;
    const auto bounds = plant_frame_cell_bounds(plants, input.position, search_radius);
    if (output.search_topology != topology || output.search_consumer != input.entity ||
        output.search_bounds != bounds || tick < output.search_tick ||
        tick - output.search_tick >= 30U) {
        output.search_rows.clear();
        for_each_frame_plant_cell_row(plants, bounds, [&](std::uint32_t row) {
            output.search_rows.push_back(row);
        });
        output.search_topology = topology;
        output.search_consumer = input.entity;
        output.search_bounds = bounds;
        output.search_tick = tick;
    }
    const double radius_sq = search_radius * search_radius;
    for (const auto row : output.search_rows) {
        const Vec3 delta = plants.query_position[row] - input.position;
        const double distance_sq = std::fma(delta.x, delta.x, delta.z * delta.z);
        if (!(distance_sq <= radius_sq)) continue;
        ++output.seen;
        const auto record_index = food_by_row[row];
        const auto& food = foods[static_cast<std::size_t>(record_index)];
        if (!food.alive || food.energy <= 1e-9F) continue;
        const double reach_limit = input.reach + food.radius;
        if (distance_sq > reach_limit * reach_limit) continue;
        float alignment = 1.0F;
        if (input.relative_speed > 1e-4F) {
            const double dx = food.position.x - input.position.x;
            const double dz = food.position.z - input.position.z;
            const double distance = std::sqrt(std::max(1e-12, dx * dx + dz * dz));
            alignment = static_cast<float>(0.5 * (1.0 + std::clamp(
                (input.velocity.x * dx + input.velocity.z * dz) /
                    (input.relative_speed * distance), -1.0, 1.0)));
        }
        output.contacts.push_back(FeedingContact{
            .consumer = input.stable_id, .resource = food.stable_id,
            .distance = static_cast<float>(std::sqrt(std::max(0.0, distance_sq))),
            .relative_speed = input.relative_speed,
            .contact_duration = static_cast<float>(dt), .alignment = alignment});
        output.candidates.push_back(PlantFeedCandidate{
            .plant = plants.entity[row], .stable_id = food.stable_id,
            .species_id = static_cast<std::uint8_t>(food.species_id),
            .distance_sq = distance_sq, .energy = food.energy,
            .food_record_index = record_index, .contact_alignment = alignment});
    }
}

struct HerbivoreFeedingClaim {
    FeedingClaim claim{};
    Vec3 actor_position{};
    double requested_transfer{0.0};
    double intent_rate{0.0};
    double local_pressure{0.0};
    double local_competition_multiplier{1.0};
};

struct ProbabilisticFeedingBatch {
    entt::entity entity{entt::null};
    EntityStableId source_id{0};
    Vec3 actor_position{};
    EcologicalTraitComponent ecology{};
    FeedingIntent intent{};
    double remaining_capacity{0.0};
    double remaining_transfer{0.0};
    double local_pressure{0.0};
    double local_competition_multiplier{1.0};
    float relative_speed{0.0F};
    std::size_t candidate_begin{0};
    std::size_t candidate_count{0};
    bool v2_active{false};
    FeedingGeometryInput geometry;
    EntityStableId preferred_target{0};
};

struct ForagingTargetUpdate {
    entt::entity entity{entt::null};
    EntityStableId target{0};
    float expected_gain{0.0F};
    float expected_risk{0.0F};
};

struct ProbabilisticWorkerBuffer {
    double chunk_ms{0.0};
    bool ran_on_caller{false};
    std::vector<FeedingProposal> proposals{};
    std::vector<HerbivoreFeedingClaim> claims{};
    std::vector<ForagingTargetUpdate> target_updates{};
};

void limit_v2_feeding_transfer(FeedingCompatibility& feeding,
                               double max_transfer) noexcept;

// This function is deliberately value-only. It may run on any worker because
// it reads a frozen consumer batch and candidate snapshot and emits into a
// private buffer; ECS state is committed after deterministic merging.
void generate_probabilistic_proposals(
    const ProbabilisticFeedingBatch& batch,
    const PlantFeedCandidate* candidates,
    std::size_t candidate_count,
    double dt,
    std::uint64_t tick,
    bool enable_plant_defense_costs,
    std::vector<FeedingProposal>& proposals,
    std::vector<HerbivoreFeedingClaim>& claims,
    std::vector<ForagingTargetUpdate>& target_updates) {
    double planned_remaining_capacity = batch.remaining_capacity;
    double planned_remaining_transfer = batch.remaining_transfer;
    std::uint32_t attempt_sequence = 0;
    for (std::size_t i = 0; i < candidate_count; ++i) {
        if (planned_remaining_transfer <= 0.0 || planned_remaining_capacity <= 0.0) {
            break;
        }
        const PlantFeedCandidate& candidate = candidates[i];
        if (candidate.energy <= 1e-9) {
            continue;
        }
        PlantSpeciesTraits feeding_traits = candidate.traits;
        if (!enable_plant_defense_costs) {
            feeding_traits.hardness = 0.0;
            feeding_traits.toxicity = 0.0;
            feeding_traits.thorn_damage = 0.0;
            feeding_traits.handling_time = 0.0;
        }
        const double strategy_scale =
            std::clamp(batch.intent.interaction_rate, 0.1, 1.5) *
            std::clamp(0.5 + 0.5 * batch.intent.bite_effort, 0.25, 1.0);
        const double effective_feeding_rate =
            batch.v2_active
                ? batch.intent.rate * batch.local_competition_multiplier * strategy_scale
                : batch.intent.rate * strategy_scale;
        FeedingCompatibility feeding =
            batch.v2_active
                ? compute_v2_trait_mediated_feeding(
                      batch.ecology, feeding_traits, candidate.energy,
                      effective_feeding_rate, dt)
                : compute_trait_mediated_feeding(
                      batch.ecology, feeding_traits, candidate.energy,
                      effective_feeding_rate, dt);
        const double transferable = std::min({
            planned_remaining_transfer, planned_remaining_capacity, candidate.energy});
        if (transferable <= 0.0) {
            continue;
        }
        if (batch.v2_active) {
            limit_v2_feeding_transfer(feeding, transferable);
        } else {
            feeding.base_transfer = std::min(feeding.base_transfer, transferable);
        }
        const double requested_transfer = std::min(candidate.energy, feeding.base_transfer);
        const double planned_capacity_use =
            batch.v2_active
                ? requested_transfer
                : std::min(planned_remaining_capacity,
                           std::max(0.0, feeding.net_gain) *
                               batch.local_competition_multiplier);
        if (requested_transfer <= 0.0 && planned_capacity_use <= 0.0) {
            continue;
        }
        const double defense = std::clamp(
            feeding_traits.toxicity * 0.35 + feeding_traits.hardness * 0.20 +
                feeding_traits.thorn_damage * 0.10,
            0.0, 1.0);
        const double movement_stability =
            1.0 / (1.0 + 0.15 * static_cast<double>(batch.relative_speed));
        const double probability = std::clamp(
            feeding.access * (1.0 - defense) * movement_stability *
                std::clamp(static_cast<double>(candidate.contact_alignment), 0.0, 1.0) *
                std::clamp(batch.local_competition_multiplier, 0.0, 1.0),
            0.02, 0.98);
        proposals.push_back(FeedingProposal{
            .consumer = batch.source_id,
            .resource = candidate.stable_id,
            .requested_amount = static_cast<float>(requested_transfer),
            .success_probability = static_cast<float>(probability),
            .distance_sq = static_cast<float>(candidate.distance_sq),
            .competition_pressure = static_cast<float>(batch.local_pressure),
            .access = static_cast<float>(feeding.access),
            .gross_gain = static_cast<float>(feeding.gross_gain),
            .handling_cost = static_cast<float>(feeding.handling_cost),
            .toxin_damage = static_cast<float>(feeding.toxin_damage),
            .thorn_damage = static_cast<float>(feeding.thorn_damage),
            .net_gain = static_cast<float>(feeding.net_gain),
            .species_id = candidate.species_id,
            .attempt_sequence = attempt_sequence,
            .food_record_index = candidate.food_record_index >= 0
                ? static_cast<std::uint32_t>(candidate.food_record_index)
                : UINT32_MAX,
        });
        const bool success = deterministic_attempt_roll(
                                 batch.source_id, candidate.stable_id, tick,
                                 attempt_sequence) < probability;
        if (!success) {
            // Preserve the existing interaction semantics: a failed attempt
            // advances its sequence but does not consume planned capacity.
            ++attempt_sequence;
            continue;
        }
        claims.push_back(HerbivoreFeedingClaim{
            .claim = FeedingClaim{
                .source = batch.entity,
                .target = candidate.plant,
                .source_id = batch.source_id,
                .target_id = candidate.stable_id,
                .amount = requested_transfer,
            },
            .actor_position = batch.actor_position,
            .requested_transfer = requested_transfer,
            .intent_rate = batch.intent.rate,
            .local_pressure = batch.local_pressure,
            .local_competition_multiplier = batch.local_competition_multiplier,
        });
        target_updates.push_back(ForagingTargetUpdate{
            .entity = batch.entity,
            .target = candidate.stable_id,
            .expected_gain = static_cast<float>(feeding.net_gain),
            .expected_risk = static_cast<float>(feeding.toxin_damage + feeding.thorn_damage),
        });
        ++attempt_sequence;
        planned_remaining_transfer -= requested_transfer;
        planned_remaining_capacity =
            std::max(0.0, planned_remaining_capacity - planned_capacity_use);
    }
}

void limit_v2_feeding_transfer(FeedingCompatibility& feeding,
                               double max_transfer) noexcept {
    const double bounded_max = std::max(0.0, max_transfer);
    if (feeding.base_transfer <= bounded_max) {
        return;
    }
    const double scale = bounded_max / std::max(1e-12, feeding.base_transfer);
    feeding.base_transfer = bounded_max;
    feeding.gross_gain *= scale;
    feeding.handling_cost *= scale;
    feeding.toxin_damage *= scale;
    feeding.net_gain = std::min(
        feeding.base_transfer,
        std::max(0.0, feeding.gross_gain - feeding.handling_cost));
}

void sort_candidates_deterministic(std::vector<PlantFeedCandidate>& candidates) {
    if (candidates.size() < 2U) {
        return;
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        if (std::abs(a.distance_sq - b.distance_sq) > 1e-9) {
            return a.distance_sq < b.distance_sq;
        }
        if (std::abs(a.energy - b.energy) > 1e-9) {
            return a.energy > b.energy;
        }
        return a.stable_id < b.stable_id;
    });
}

void select_probabilistic_candidates(std::vector<PlantFeedCandidate>& plant_candidates,
                                     const FeedingIntent& intent, EntityStableId source_id,
                                     std::uint64_t tick, EntityStableId target,
                                     const PlantFrameTable* geometry_plants,
                                     const std::vector<std::int32_t>* food_by_row) {
    sort_candidates_deterministic(plant_candidates);
    if (plant_candidates.size() > 64U) plant_candidates.resize(64U);
    if (plant_candidates.size() > 1U) {
        const double temperature = 0.25 + std::clamp(intent.exploration, 0.0, 1.0) * 2.0;
        double total_weight = 0.0;
        for (const auto& candidate : plant_candidates) {
            total_weight += std::exp(-candidate.distance_sq / std::max(1e-6, temperature));
        }
        double cursor = deterministic_attempt_roll(source_id, tick, tick, 0) * total_weight;
        std::size_t selected = 0;
        for (; selected + 1U < plant_candidates.size(); ++selected) {
            cursor -= std::exp(-plant_candidates[selected].distance_sq /
                               std::max(1e-6, temperature));
            if (cursor <= 0.0) break;
        }
        if (selected != 0U) {
            std::rotate(plant_candidates.begin(), plant_candidates.begin() + selected,
                        plant_candidates.begin() + selected + 1U);
        }
    }
    if (target != 0) {
        std::int32_t target_record = -1;
        bool unique_dense_target = false;
        if (geometry_plants != nullptr) {
            const auto& ids = geometry_plants->stable_id;
            const auto row = std::lower_bound(ids.begin(), ids.end(), target);
            if (row != ids.end() && *row == target &&
                (row + 1 == ids.end() || *(row + 1) != target)) {
                target_record = (*food_by_row)[static_cast<std::size_t>(row - ids.begin())];
                unique_dense_target = target_record >= 0;
            }
        }
        std::stable_partition(plant_candidates.begin(), plant_candidates.end(),
            [=](const PlantFeedCandidate& candidate) {
                return unique_dense_target ? candidate.food_record_index == target_record
                                           : candidate.stable_id == target;
            });
    }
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

// Capacity and validated spatial row lists persist. Decision inputs/outputs
// are reset each tick; workers never resize these outer arrays.
struct FeedingSystem::Scratch {
    std::vector<PlantFeedCandidate> plant_candidates, probabilistic_candidates;
    std::vector<ProbabilisticFeedingBatch> probabilistic_batches;
    std::vector<std::int32_t> food_lookup, food_by_row;
    std::vector<FeedingGeometryOutput> geometry_outputs;
    std::vector<ProbabilisticWorkerBuffer> worker_buffers;
    std::array<PlantSpeciesTraits, 256> plant_traits;
    std::vector<entt::entity> plant_entities;
    std::vector<std::uint32_t> plant_offsets, plant_rows;
    int plant_dim_x{0}, plant_dim_z{0};
    double plant_inverse_cell_size{0.0};
    std::uint64_t plant_topology{0};

    void refresh_plant_topology(const PlantFrameTable& plants) {
        // Exact comparisons avoid hash collisions and invalidate row indices on
        // births, deaths, generation reuse, cell moves or publication reordering.
        if (plant_topology != 0 && plant_dim_x == plants.spatial_dim_x &&
            plant_dim_z == plants.spatial_dim_z &&
            plant_inverse_cell_size == plants.spatial_inverse_cell_size &&
            plant_entities == plants.entity && plant_offsets == plants.spatial_offsets &&
            plant_rows == plants.spatial_rows) return;
        plant_entities = plants.entity;
        plant_offsets = plants.spatial_offsets;
        plant_rows = plants.spatial_rows;
        plant_dim_x = plants.spatial_dim_x;
        plant_dim_z = plants.spatial_dim_z;
        plant_inverse_cell_size = plants.spatial_inverse_cell_size;
        ++plant_topology;
    }
};

FeedingSystem::FeedingSystem() noexcept : FeedingSystem(Tuning{}) {}
FeedingSystem::FeedingSystem(const Tuning& tuning) noexcept
    : tuning_(tuning), debug_enabled_(tuning.enable_debug),
      debug_interval_s_(tuning.debug_interval_s) {}
FeedingSystem::~FeedingSystem() = default;

void FeedingSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    auto* plant_index = world.plant_spatial_index();
    auto* creature_index = world.creature_spatial_index();
    auto* stats = world.feeding_statistics();
    auto* telemetry = world.telemetry_system();
    const auto* species_index = world.species_index_system();
    auto* ecological_memory = world.ecological_memory();
    auto* patch_grid = world.eco_patch_grid();
    const auto* tuning = world.evolution_tuning();
    const double competition_alpha = tuning != nullptr ? tuning->niche_competition_alpha : 0.08;
    const bool enable_plant_defense_costs = tuning == nullptr || tuning->enable_plant_defense_costs;
    const bool v2_active =
        world.energy_economy().mode() == EnergyEconomyMode::V2Active;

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
        stats->proposals_last_tick = 0;
        stats->contacts_last_tick = 0;
        stats->outcomes_last_tick = 0;
        stats->proposal_energy_last_tick = 0.0;
        stats->outcome_energy_last_tick = 0.0;
    }

    const double dt = context.fixed_dt();
    double telemetry_emit_ms = 0.0;
    double carnivore_pursuit_ms = 0.0;
    const double no_excluded_time = 0.0;
    const auto should_emit_feeding = [&](std::uint32_t actor, double pressure, double damage) {
        const FeedingScopedTime telemetry_time{telemetry_emit_ms, no_excluded_time};
        return telemetry->should_emit_feeding(actor, pressure, damage);
    };
    const auto record_phase = [&](std::string_view name,
                                  std::chrono::steady_clock::time_point begin,
                                  double excluded_ms = 0.0) {
        if (context.ai_state() != nullptr) {
            const auto end = std::chrono::steady_clock::now();
            context.telemetry().record_subphase_timing(
                FramePhase::Physics, name,
                std::chrono::duration<double, std::milli>(end - begin).count() - excluded_ms);
        }
    };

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
    std::vector<std::pair<entt::entity, DeathCause>> hazard_deaths;
    std::vector<HerbivoreFeedingClaim> herbivore_claims;
    if (!scratch_) scratch_ = std::make_unique<Scratch>();
    auto& plant_candidates = scratch_->plant_candidates;
    auto& probabilistic_candidates = scratch_->probabilistic_candidates;
    auto& probabilistic_batches = scratch_->probabilistic_batches;
    plant_candidates.clear();
    probabilistic_candidates.clear();
    probabilistic_batches.clear();
    const auto estimated_entities = static_cast<std::size_t>(registry.storage<entt::entity>().in_use());
    to_destroy.reserve(estimated_entities / 16U + 8U);
    hazard_deaths.reserve(estimated_entities / 16U + 8U);
    herbivore_claims.reserve(estimated_entities / 2U + 8U);
    plant_candidates.reserve(32U);
    probabilistic_candidates.reserve(estimated_entities * 8U + 8U);
    probabilistic_batches.reserve(estimated_entities / 2U + 8U);
    const auto* feeding_state = tuning_.mode == FeedingMode::Legacy ? nullptr : context.ai_state();
    auto* feeding_frame = context.ai_state();
    auto& food_lookup = scratch_->food_lookup;
    food_lookup.clear();
    if (feeding_state != nullptr) {
        food_lookup.assign(registry.storage<entt::entity>().size(), -1);
        for (std::size_t i = 0; i < feeding_state->feeding_foods.size(); ++i) {
            const auto entity = feeding_state->feeding_foods[i].entity;
            const auto index = static_cast<std::size_t>(entt::to_entity(entity));
            if (index < food_lookup.size()) {
                food_lookup[index] = static_cast<std::int32_t>(i);
            }
        }
    }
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
    double herbivory_storage_delta = 0.0;
    double predation_storage_delta = 0.0;

    const auto actor_scan_begin = std::chrono::steady_clock::now();
    // Feeding follows physics. Publish current values but retain the index's
    // earlier cell membership and iteration order. Health/energy commits stay
    // live and serial so later predators observe earlier kills.
    creature_queries_.refresh(registry, creature_index, world.creature_frame_table());
    // Resolve resource rows and snapshot consumers before dispatch. Worlds
    // without a complete published food frame retain the legacy adapter below.
    const auto geometry_begin = std::chrono::steady_clock::now();
    const auto* geometry_plants = world.plant_frame_table();
    bool use_dense_geometry = tuning_.mode == FeedingMode::ProbabilisticInteraction &&
        feeding_frame != nullptr && plant_index != nullptr && geometry_plants != nullptr &&
        !geometry_plants->spatial_offsets.empty();
    auto& food_by_row = scratch_->food_by_row;
    if (use_dense_geometry) {
        food_by_row.assign(geometry_plants->size(), -1);
        for (const auto row : geometry_plants->spatial_rows) {
            const auto plant = geometry_plants->entity[row];
            const auto id = static_cast<std::size_t>(entt::to_entity(plant));
            const auto record = id < food_lookup.size() ? food_lookup[id] : -1;
            if (record < 0 || feeding_state->feeding_foods[record].entity != plant) {
                use_dense_geometry = false;
                break;
            }
            food_by_row[row] = record;
        }
    }
    auto& geometry_outputs = scratch_->geometry_outputs;
    if (use_dense_geometry) {
        scratch_->refresh_plant_topology(*geometry_plants);
        const auto* species = world.plant_species_registry();
        for (std::size_t i = 0; i < scratch_->plant_traits.size(); ++i) {
            scratch_->plant_traits[i] = species != nullptr
                ? species->get(static_cast<std::uint8_t>(i)).traits : PlantSpecies{}.traits;
        }
    }
    const double geometry_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - geometry_begin).count();
    record_phase("feeding.interaction_prepare", geometry_begin);
    for (auto entity : view) {
        ++actor_count;
        auto& transform = view.get<TransformComponent>(entity);
        auto& metabolism = view.get<MetabolismComponent>(entity);
        const auto& intent = view.get<FeedingIntent>(entity);
        const auto& diet = view.get<DietComponent>(entity);
        auto* digestion = registry.try_get<DigestionComponent>(entity);
        const bool v2_herbivore = v2_active && diet.type == DietType::Herbivore;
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
        const bool has_brain_controller = registry.all_of<BrainComponent>(entity);
        const bool has_brain_decision = fresh_decision || recent_cached_decision;
        auto* combat = diet.type == DietType::Carnivore
                           ? registry.try_get<CombatComponent>(entity)
                           : nullptr;
        auto* pursuit = diet.type == DietType::Carnivore
                            ? registry.try_get<PursuitComponent>(entity)
                            : nullptr;
        if (combat != nullptr && combat->attack_timer > 0.0) {
            combat->attack_timer = std::max(0.0, combat->attack_timer - dt);
        }
        const auto disengage_carnivore = [&]() {
            if (pursuit == nullptr || combat == nullptr) {
                return;
            }
            if (registry.valid(pursuit->target_entity)) {
                const entt::entity target = pursuit->target_entity;
                context.commands().queue_registry_mutation(
                    [target, attacker = entity](entt::registry& apply_registry) {
                        if (!apply_registry.valid(target)) {
                            return;
                        }
                        const auto* threat =
                            apply_registry.try_get<ThreatComponent>(target);
                        if (threat != nullptr &&
                            threat->attacker_entity == attacker) {
                            apply_registry.remove<ThreatComponent>(target);
                        }
                    });
            }
            pursuit->target_entity = entt::null;
            pursuit->pursuit_time = 0.0;
            combat->target = entt::null;
        };
        bool wants_feed = false;
        if (diet.type == DietType::Herbivore) {
            if (has_brain_controller) {
                wants_feed = intent.request_eat && has_brain_decision && decision_ptr->eat;
            } else {
                wants_feed = intent.request_eat && (!usable_decision || decision_ptr->eat);
            }
        } else if (has_brain_controller) {
            wants_feed = has_brain_decision &&
                         (decision_ptr->eat || decision_ptr->attack);
        } else {
            wants_feed = intent.request_eat || wants_attack;
        }
        if (!wants_feed ||
            (v2_herbivore
                 ? digestion == nullptr ||
                       digestion->total_substrate() >= digestion->capacity
                 : metabolism.energy >= metabolism.max_energy)) {
            if (diet.type == DietType::Carnivore) {
                disengage_carnivore();
            }
            continue;
        }
        ++hungry_count;

        double remaining_capacity =
            v2_herbivore
                ? std::max(0.0,
                           digestion->capacity - digestion->total_substrate())
                : std::max(0.0, metabolism.max_energy - metabolism.energy);
        double remaining_transfer = std::max(0.0, intent.rate * dt);
        if (remaining_capacity <= 0.0 || remaining_transfer <= 0.0) {
            continue;
        }

        if (diet.type == DietType::Herbivore && v2_active) {
            const double expressed_demand =
                std::min(remaining_capacity, remaining_transfer);
            world.energy_economy().record_consumer_demand(expressed_demand);
            if (patch_grid != nullptr && patch_grid->enabled()) {
                patch_grid->record_consumer_demand(transform.position,
                                                   expressed_demand);
            }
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
            const auto* perception = context.perception().try_get(entity);
            const double local_pressure =
                (tuning_.mode == FeedingMode::ProbabilisticInteraction && perception != nullptr)
                    ? std::clamp(perception->local_competition_pressure * 8.0, 0.0, 1000.0)
                    : ComputeLocalNichePressure(registry, creature_queries_, entity, transform.position, *ecology_traits);
            const double local_competition_multiplier = competition_multiplier(local_pressure, competition_alpha);
            const double search_radius = intent.reach + 2.0;
            const auto* kinematics = registry.try_get<KinematicsComponent>(entity);
            const float relative_speed = kinematics != nullptr
                ? static_cast<float>(std::sqrt(std::max(0.0,
                    kinematics->linear_velocity.x * kinematics->linear_velocity.x +
                    kinematics->linear_velocity.z * kinematics->linear_velocity.z)))
                : 0.0F;

            const auto* source_stable = registry.try_get<EntityStableIdComponent>(entity);
            const EntityStableId source_id = source_stable != nullptr ? source_stable->id
                : static_cast<EntityStableId>(entt::to_integral(entity));
            auto* foraging_state = tuning_.mode == FeedingMode::ProbabilisticInteraction
                ? registry.try_get<ForagingState>(entity) : nullptr;
            if (foraging_state != nullptr) {
                foraging_state->target_age_ticks = std::min<std::uint32_t>(
                    foraging_state->target_age_ticks + 1U, 30U);
                if (auto* mutable_intent = registry.try_get<FeedingIntent>(entity)) {
                    mutable_intent->target_hint = foraging_state->target;
                }
            }
            const EntityStableId preferred_target = foraging_state != nullptr &&
                foraging_state->target_age_ticks < 30U ? foraging_state->target : 0;
            if (use_dense_geometry) {
                probabilistic_batches.push_back(ProbabilisticFeedingBatch{
                    .entity = entity,
                    .source_id = source_id,
                    .actor_position = transform.position,
                    .ecology = *ecology_traits,
                    .intent = intent,
                    .remaining_capacity = remaining_capacity,
                    .remaining_transfer = remaining_transfer,
                    .local_pressure = local_pressure,
                    .local_competition_multiplier = local_competition_multiplier,
                    .relative_speed = relative_speed,
                    .candidate_begin = 0,
                    .candidate_count = 0,
                    .v2_active = v2_active,
                    .geometry = FeedingGeometryInput{
                        .entity = entity, .stable_id = source_id,
                        .position = transform.position,
                        .velocity = kinematics != nullptr ? kinematics->linear_velocity : Vec3{},
                        .reach = intent.reach, .relative_speed = relative_speed},
                    .preferred_target = preferred_target,
                });
                continue;
            }
            plant_candidates.clear();
            plant_index->for_each_entity_in_radius(
                registry,
                transform.position,
                search_radius,
                [&](entt::entity plant_entity, double distance_sq) {
                    ++plant_candidates_seen;
                    const auto entity_index = static_cast<std::size_t>(entt::to_entity(plant_entity));
                    const auto record_index = entity_index < food_lookup.size()
                                                  ? food_lookup[entity_index]
                                                  : -1;
                    double plant_radius = 0.0;
                    double plant_energy = 0.0;
                    EntityStableId plant_stable_id = static_cast<EntityStableId>(entt::to_integral(plant_entity));
                    std::uint8_t plant_species_id = 0;
                    if (feeding_state != nullptr && record_index >= 0) {
                        const auto& record = feeding_state->feeding_foods[static_cast<std::size_t>(record_index)];
                        if (!record.alive || record.energy <= 1e-9F) {
                            return;
                        }
                        plant_radius = record.radius;
                        plant_energy = record.energy;
                        plant_stable_id = record.stable_id;
                        plant_species_id = static_cast<std::uint8_t>(record.species_id);
                    } else {
                        const auto* plant = registry.try_get<PlantComponent>(plant_entity);
                        if (plant == nullptr || !plant->alive || plant->energy <= 1e-9) {
                            return;
                        }
                        const auto* plant_transform = registry.try_get<TransformComponent>(plant_entity);
                        if (plant_transform == nullptr) {
                            return;
                        }
                        const auto* stable = registry.try_get<EntityStableIdComponent>(plant_entity);
                        plant_radius = plant->radius;
                        plant_energy = plant->energy;
                        plant_species_id = plant->species_id;
                        plant_stable_id = stable != nullptr ? stable->id : plant_stable_id;
                    }
                    const double reach_limit = intent.reach + plant_radius;
                    if (distance_sq > reach_limit * reach_limit) {
                        return;
                    }
                    ++plant_candidates_in_reach;
                    float contact_alignment = 1.0F;
                    if (feeding_frame != nullptr && tuning_.mode == FeedingMode::ProbabilisticInteraction) {
                        // This path runs after physics. Keep geometry attached to
                        // its candidate: another resource's contact is not interchangeable.
                        const Vec3 plant_position = record_index >= 0 && feeding_state != nullptr
                            ? feeding_state->feeding_foods[static_cast<std::size_t>(record_index)].position
                            : registry.get<TransformComponent>(plant_entity).position;
                        if (kinematics != nullptr && relative_speed > 1e-4F) {
                            const double dx = plant_position.x - transform.position.x;
                            const double dz = plant_position.z - transform.position.z;
                            const double distance = std::sqrt(std::max(1e-12, dx * dx + dz * dz));
                            contact_alignment = static_cast<float>(0.5 * (1.0 + std::clamp(
                                (kinematics->linear_velocity.x * dx + kinematics->linear_velocity.z * dz) /
                                    (relative_speed * distance), -1.0, 1.0)));
                        }
                        const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
                        feeding_frame->feeding_contacts.push_back(FeedingContact{
                            .consumer = stable != nullptr ? stable->id : static_cast<EntityStableId>(entt::to_integral(entity)),
                            .resource = plant_stable_id,
                            .distance = static_cast<float>(std::sqrt(std::max(0.0, distance_sq))),
                            .relative_speed = relative_speed,
                            .contact_duration = static_cast<float>(dt),
                            .alignment = contact_alignment,
                        });
                    }
                    plant_candidates.push_back(PlantFeedCandidate{
                        .plant = plant_entity,
                        .stable_id = plant_stable_id,
                        .species_id = plant_species_id,
                        .distance_sq = distance_sq,
                        .energy = plant_energy,
                        .food_record_index = record_index,
                        .contact_alignment = contact_alignment,
                    });
                });
            if (tuning_.mode == FeedingMode::ProbabilisticInteraction) {
                select_probabilistic_candidates(plant_candidates, intent, source_id,
                    context.tick_count(), preferred_target, nullptr, nullptr);
            } else {
                sort_candidates_deterministic(plant_candidates);
            }
            if (tuning_.mode == FeedingMode::ProbabilisticInteraction && feeding_frame != nullptr) {
                // Freeze all inputs needed by the pure proposal generator. The
                // candidate search above remains the spatial broad phase; the
                // expensive compatibility/probability loop is data-parallel.
                const std::size_t candidate_begin = probabilistic_candidates.size();
                for (PlantFeedCandidate candidate : plant_candidates) {
                    const PlantSpecies fallback_species{};
                    const PlantSpecies& species =
                        species_registry != nullptr
                            ? species_registry->get(candidate.species_id)
                            : fallback_species;
                    candidate.traits = species.traits;
                    if (!enable_plant_defense_costs) {
                        candidate.traits.hardness = 0.0;
                        candidate.traits.toxicity = 0.0;
                        candidate.traits.thorn_damage = 0.0;
                        candidate.traits.handling_time = 0.0;
                    }
                    probabilistic_candidates.push_back(candidate);
                }
                if (!probabilistic_candidates.empty()) {
                    probabilistic_batches.push_back(ProbabilisticFeedingBatch{
                        .entity = entity,
                        .source_id = source_id,
                        .actor_position = transform.position,
                        .ecology = *ecology_traits,
                        .intent = intent,
                        .remaining_capacity = remaining_capacity,
                        .remaining_transfer = remaining_transfer,
                        .local_pressure = local_pressure,
                        .local_competition_multiplier = local_competition_multiplier,
                        .relative_speed = relative_speed,
                        .candidate_begin = candidate_begin,
                        .candidate_count = probabilistic_candidates.size() - candidate_begin,
                        .v2_active = v2_active,
                    });
                }
                continue;
            }
            double planned_remaining_capacity = remaining_capacity;
            double planned_remaining_transfer = remaining_transfer;
            std::uint32_t attempt_sequence = 0;
            for (const PlantFeedCandidate& candidate : plant_candidates) {
                if (planned_remaining_transfer <= 0.0 || planned_remaining_capacity <= 0.0) {
                    break;
                }
                if (candidate.energy <= 1e-9) {
                    continue;
                }
                const PlantSpecies fallback_species{};
                const PlantSpecies& species =
                    species_registry != nullptr ? species_registry->get(candidate.species_id) : fallback_species;
                const double transferable =
                    std::min({planned_remaining_transfer, planned_remaining_capacity, candidate.energy});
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
                const double strategy_scale = tuning_.mode == FeedingMode::ProbabilisticInteraction
                    ? std::clamp(intent.interaction_rate, 0.1, 1.5) *
                          std::clamp(0.5 + 0.5 * intent.bite_effort, 0.25, 1.0)
                    : 1.0;
                const double effective_feeding_rate =
                    v2_active ? intent.rate * local_competition_multiplier * strategy_scale
                              : intent.rate * strategy_scale;
                FeedingCompatibility feeding =
                    v2_active
                        ? compute_v2_trait_mediated_feeding(
                              *ecology_traits,
                              feeding_traits,
                              candidate.energy,
                              effective_feeding_rate,
                              dt)
                        : compute_trait_mediated_feeding(
                              *ecology_traits,
                              feeding_traits,
                              candidate.energy,
                              effective_feeding_rate,
                              dt);
                if (v2_active) {
                    limit_v2_feeding_transfer(feeding, transferable);
                } else {
                    feeding.base_transfer = std::min(feeding.base_transfer, transferable);
                }
                const double requested_transfer = std::min(candidate.energy, feeding.base_transfer);
                const double planned_capacity_use =
                    v2_active
                        ? requested_transfer
                        : std::min(planned_remaining_capacity,
                                   std::max(0.0, feeding.net_gain) *
                                       local_competition_multiplier);
                if (requested_transfer <= 0.0 && planned_capacity_use <= 0.0) {
                    continue;
                }
                if (feeding_frame != nullptr && tuning_.mode != FeedingMode::Legacy) {
                    const double defense = std::clamp(
                        feeding_traits.toxicity * 0.35 + feeding_traits.hardness * 0.20 +
                            feeding_traits.thorn_damage * 0.10, 0.0, 1.0);
                    const double movement_stability = 1.0 / (1.0 + 0.15 * relative_speed);
                    const double contact_alignment = candidate.contact_alignment;
                    const double probability = tuning_.mode == FeedingMode::ProbabilisticInteraction
                        ? std::clamp(feeding.access * (1.0 - defense) *
                                         movement_stability *
                                         contact_alignment *
                                         std::clamp(local_competition_multiplier, 0.0, 1.0), 0.02, 0.98)
                        : 1.0;
                    feeding_frame->feeding_proposals.push_back(FeedingProposal{
                        .consumer = source_id,
                        .resource = candidate.stable_id,
                        .requested_amount = static_cast<float>(requested_transfer),
                        .success_probability = static_cast<float>(probability),
                        .distance_sq = static_cast<float>(candidate.distance_sq),
                        .competition_pressure = static_cast<float>(local_pressure),
                        .access = static_cast<float>(feeding.access),
                        .gross_gain = static_cast<float>(feeding.gross_gain),
                        .handling_cost = static_cast<float>(feeding.handling_cost),
                        .toxin_damage = static_cast<float>(feeding.toxin_damage),
                        .thorn_damage = static_cast<float>(feeding.thorn_damage),
                        .net_gain = static_cast<float>(feeding.net_gain),
                        .species_id = candidate.species_id,
                        .attempt_sequence = attempt_sequence,
                        .food_record_index = candidate.food_record_index >= 0
                            ? static_cast<std::uint32_t>(candidate.food_record_index) : UINT32_MAX,
                    });
                    if (tuning_.mode == FeedingMode::ProbabilisticInteraction &&
                        deterministic_attempt_roll(source_id, candidate.stable_id,
                                                   context.tick_count(), attempt_sequence) >= probability) {
                        ++attempt_sequence;
                        continue;
                    }
                }
                ++attempt_sequence;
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
                if (foraging_state != nullptr) {
                    foraging_state->target = candidate.stable_id;
                    foraging_state->target_age_ticks = 0;
                    foraging_state->expected_gain = static_cast<float>(feeding.net_gain);
                    foraging_state->expected_risk = static_cast<float>(feeding.toxin_damage + feeding.thorn_damage);
                    if (auto* mutable_intent = registry.try_get<FeedingIntent>(entity)) {
                        mutable_intent->target_hint = candidate.stable_id;
                    }
                }
                planned_remaining_transfer -= requested_transfer;
                planned_remaining_capacity =
                    std::max(0.0, planned_remaining_capacity - planned_capacity_use);
            }
            continue;
        }

        if (diet.type != DietType::Carnivore || creature_index == nullptr) {
            continue;
        }

        const FeedingScopedTime pursuit_time{carnivore_pursuit_ms, telemetry_emit_ms};

        if (combat == nullptr || pursuit == nullptr) {
            continue;
        }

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
            creature_queries_.for_each(transform.position, entity, engage_distance,
                [&](std::size_t, entt::entity prey_entity, double distance_sq) {
                    if (registry.get<MetabolismComponent>(prey_entity).energy <= 0.0) return;
                    if (!is_valid_prey(registry, entity, prey_entity)) {
                        return;
                    }
                    if (distance_sq < nearest_dist_sq) {
                        nearest_dist_sq = distance_sq;
                        nearest = prey_entity;
                    }
                });

            if (nearest == entt::null) {
                disengage_carnivore();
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
            disengage_carnivore();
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
        const auto* prey_body = registry.try_get<MorphologyComponent>(prey);
        const double armour_scale = prey_body != nullptr ? prey_body->damage_taken_scale : 1.0;
        const double damage = std::max(
            0.0,
            combat->attack_power * std::clamp(tuning_.predation_damage_scale, 0.1, 5.0) * attack_window_s *
                armour_scale);
        if (damage <= 0.0) {
            continue;
        }

        prey_health.health -= damage;
        if (auto* prey_ledger = registry.try_get<EcologicalFitnessLedgerComponent>(prey)) {
            prey_ledger->predation_damage_taken += damage;
        }
        combat->damage_dealt += damage;
        if (auto* observation = registry.try_get<ActionObservationComponent>(entity)) {
            observation->last_attack_tick = context.tick_count();
            observation->last_attack_target = StableIdOf(registry, prey);
        }
        combat->attack_timer =
            std::max(0.01, combat->attack_cooldown * cooldown_scale);

        if (prey_health.health > 0.0) {
            continue;
        }
        const double prey_total_energy = std::max(0.0, prey_metabolism.energy);
        // Kill and energy transfer.
        const double conversion_efficiency = std::clamp(
            combat->conversion_efficiency *
                std::clamp(tuning_.predation_conversion_efficiency_scale, 0.1, 5.0),
            0.0,
            1.0);
        const double harvestable = prey_total_energy * conversion_efficiency;
        // A kill is a carcass meal, not a grazing bite: the predator eats what fits
        // in its remaining capacity. The per-tick grazing rate (remaining_transfer)
        // used to cap it at ~0.1 EU per kill, so predators starved while killing.
        const double transferable = std::min(remaining_capacity, harvestable);
        if (transferable > 0.0) {
            const double predator_energy_before = metabolism.energy;
            const double prey_stored_before = prey_metabolism.energy;
            metabolism.energy += transferable;
            remaining_transfer -= transferable;
            remaining_capacity -= transferable;
            const double metabolic_transfer = std::min(prey_metabolism.energy, transferable);
            prey_metabolism.energy = std::max(0.0, prey_metabolism.energy - metabolic_transfer);
            const double prey_stored_after = prey_metabolism.energy;
            predation_storage_delta +=
                (metabolism.energy - predator_energy_before) +
                (prey_stored_after - prey_stored_before);
            ++fed_count;
            ObserveFeed(registry, entity, prey, context.tick_count());
            if (auto* predator_ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
                predator_ledger->prey_energy_gained += transferable;
                ++predator_ledger->feeding_events;
            }
            // Meals count by energy, as for plants, so a predator's rare large
            // meals satisfy the same feeding-experience gate as frequent grazing.
            auto& predator_experience =
                registry.get_or_emplace<FeedingExperienceComponent>(entity);
            predator_experience.record_ingested_energy(
                transferable,
                kSuccessfulFeedEnergyQuantum,
                context.tick_count(),
                EatSourceFor(registry, context.decisions(), entity));

            if (auto* memory = registry.try_get<MemoryComponent>(entity)) {
                memory->last_feed_bearing =
                    ComputeRelativeBearing(registry, entity, prey_transform.position);
                memory->ticks_since_feed = 0;
            }

            if (stats != nullptr) {
                stats->energy_transferred_last_tick += transferable;
            }
            if (telemetry != nullptr && should_emit_feeding(static_cast<std::uint32_t>(entity), 0.0, 0.0)) {
                const FeedingScopedTime telemetry_time{telemetry_emit_ms, no_excluded_time};
                FeedingEventData fd;
                fd.actor_id = static_cast<std::uint32_t>(entity);
                fd.target_id = static_cast<std::uint32_t>(prey);
                fd.energy_transferred = transferable;
                fd.actor_energy_before = static_cast<float>(metabolism.energy - transferable);
                fd.target_energy_before = static_cast<float>(prey_total_energy);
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
                telemetry->emit_feeding(context.simulation_time(), fd, true);
            }
        }

        to_destroy.push_back(prey);
        disengage_carnivore();
    }

    record_phase("feeding.actor_scan", actor_scan_begin,
                 carnivore_pursuit_ms + telemetry_emit_ms + geometry_ms);
    if (feeding_frame != nullptr && tuning_.mode == FeedingMode::ProbabilisticInteraction &&
        !probabilistic_batches.empty()) {
        const auto proposal_begin = std::chrono::steady_clock::now();
        constexpr std::size_t kProposalBatchGrain = 8U;
        const std::size_t worker_buffer_count =
            (probabilistic_batches.size() + kProposalBatchGrain - 1U) /
            kProposalBatchGrain;
        auto& worker_buffers = scratch_->worker_buffers;
        if (worker_buffers.size() < worker_buffer_count) worker_buffers.resize(worker_buffer_count);
        if (use_dense_geometry && geometry_outputs.size() < probabilistic_batches.size())
            geometry_outputs.resize(probabilistic_batches.size());
        for (std::size_t i = 0; i < worker_buffer_count; ++i) {
            worker_buffers[i].proposals.clear();
            worker_buffers[i].claims.clear();
            worker_buffers[i].target_updates.clear();
        }
        const std::uint64_t simulation_tick = context.tick_count();
        const bool capture_kernel = context.ai_state() != nullptr;
        const auto caller_thread = std::this_thread::get_id();
        const auto generate_buffer = [&](std::size_t buffer_index) {
            const auto chunk_begin = capture_kernel ? std::chrono::steady_clock::now()
                                                    : std::chrono::steady_clock::time_point{};
            const std::size_t begin = buffer_index * kProposalBatchGrain;
            const std::size_t end = std::min(begin + kProposalBatchGrain,
                                             probabilistic_batches.size());
            auto& buffer = worker_buffers[buffer_index];
            std::size_t expected_output = 0;
            for (std::size_t batch_index = begin; batch_index < end; ++batch_index) {
                expected_output += probabilistic_batches[batch_index].candidate_count;
            }
            buffer.proposals.reserve(expected_output);
            buffer.claims.reserve(expected_output);
            buffer.target_updates.reserve(expected_output);
            for (std::size_t batch_index = begin; batch_index < end; ++batch_index) {
                const auto& batch = probabilistic_batches[batch_index];
                if (use_dense_geometry) {
                    auto& geometry = geometry_outputs[batch_index];
                    geometry.candidates.clear();
                    geometry.contacts.clear();
                    geometry.seen = 0;
                    gather_feeding_geometry(batch.geometry, *geometry_plants,
                        feeding_state->feeding_foods, food_by_row, dt,
                        scratch_->plant_topology, simulation_tick, geometry);
                    select_probabilistic_candidates(geometry.candidates, batch.intent,
                        batch.source_id, simulation_tick, batch.preferred_target,
                        geometry_plants, &food_by_row);
                    for (auto& candidate : geometry.candidates) {
                        candidate.traits = scratch_->plant_traits[candidate.species_id];
                    }
                    generate_probabilistic_proposals(batch, geometry.candidates.data(),
                        geometry.candidates.size(), dt, simulation_tick,
                        enable_plant_defense_costs, buffer.proposals, buffer.claims,
                        buffer.target_updates);
                } else {
                    generate_probabilistic_proposals(
                        batch, probabilistic_candidates.data() + batch.candidate_begin,
                        batch.candidate_count, dt, simulation_tick,
                        enable_plant_defense_costs, buffer.proposals, buffer.claims,
                        buffer.target_updates);
                }
            }
            if (capture_kernel) {
                buffer.chunk_ms = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - chunk_begin).count();
                buffer.ran_on_caller = std::this_thread::get_id() == caller_thread;
            }
        };
        record_phase("feeding.proposal_prepare", proposal_begin);
        const auto dispatch_begin = std::chrono::steady_clock::now();
        if (auto* jobs = context.jobs(); jobs != nullptr && worker_buffer_count > 1U) {
            jobs->parallel_for_chunks(worker_buffer_count, generate_buffer);
        } else {
            for (std::size_t buffer_index = 0; buffer_index < worker_buffer_count;
                 ++buffer_index) {
                generate_buffer(buffer_index);
            }
        }
        const auto dispatch_end = std::chrono::steady_clock::now();
        if (capture_kernel) {
            KernelTimingSample sample{
                .kernel_name = use_dense_geometry ? "feeding.interaction" : "feeding.proposals",
                .worker_count = context.jobs() != nullptr && worker_buffer_count > 1U
                                    ? context.jobs()->worker_count() : 0U,
                .chunks = worker_buffer_count,
                .items = probabilistic_batches.size(),
                .wall_ms = std::chrono::duration<double, std::milli>(dispatch_end - dispatch_begin).count(),
                .min_chunk_ms = std::numeric_limits<double>::max(),
            };
            for (std::size_t i = 0; i < worker_buffer_count; ++i) {
                const auto& buffer = worker_buffers[i];
                (buffer.ran_on_caller ? sample.caller_busy_ms : sample.worker_busy_ms) += buffer.chunk_ms;
                sample.min_chunk_ms = std::min(sample.min_chunk_ms, buffer.chunk_ms);
                sample.max_chunk_ms = std::max(sample.max_chunk_ms, buffer.chunk_ms);
                sample.total_chunk_ms += buffer.chunk_ms;
            }
            context.telemetry().record_subphase_timing(FramePhase::Physics,
                "feeding.interaction_dispatch", sample.wall_ms);
            context.telemetry().kernel_timings.push_back(std::move(sample));
        }
        // Merge in fixed chunk order. Worker scheduling cannot affect proposal
        // ordering, RNG sequence, resource grouping, or downstream commits.
        if (use_dense_geometry) {
            for (std::size_t i = 0; i < probabilistic_batches.size(); ++i) {
                const auto& geometry = geometry_outputs[i];
                plant_candidates_seen += geometry.seen;
                plant_candidates_in_reach += geometry.contacts.size();
                feeding_frame->feeding_contacts.insert(feeding_frame->feeding_contacts.end(),
                    geometry.contacts.begin(), geometry.contacts.end());
            }
        }
        for (std::size_t i = 0; i < worker_buffer_count; ++i) {
            auto& buffer = worker_buffers[i];
            feeding_frame->feeding_proposals.insert(
                feeding_frame->feeding_proposals.end(), buffer.proposals.begin(),
                buffer.proposals.end());
            herbivore_claims.insert(herbivore_claims.end(), buffer.claims.begin(),
                                    buffer.claims.end());
            for (const auto& update : buffer.target_updates) {
                if (auto* foraging = registry.try_get<ForagingState>(update.entity)) {
                    foraging->target = update.target;
                    foraging->target_age_ticks = 0;
                    foraging->expected_gain = update.expected_gain;
                    foraging->expected_risk = update.expected_risk;
                    if (auto* mutable_intent = registry.try_get<FeedingIntent>(update.entity)) {
                        mutable_intent->target_hint = update.target;
                    }
                }
            }
        }
        record_phase("feeding.interaction_merge", dispatch_end);
    }

    const auto resolution_begin = std::chrono::steady_clock::now();
    const double resolution_telemetry_begin = telemetry_emit_ms;
    if (feeding_frame != nullptr && tuning_.mode != FeedingMode::Legacy &&
        feeding_frame->feeding_proposals.size() > 1U) {
        std::stable_sort(
            feeding_frame->feeding_proposals.begin(),
            feeding_frame->feeding_proposals.end(),
            [](const FeedingProposal& lhs, const FeedingProposal& rhs) {
                if (lhs.resource != rhs.resource) {
                    return lhs.resource < rhs.resource;
                }
                if (lhs.consumer != rhs.consumer) {
                    return lhs.consumer < rhs.consumer;
                }
                return lhs.attempt_sequence < rhs.attempt_sequence;
            });
    }
    if (feeding_frame != nullptr && tuning_.mode != FeedingMode::Legacy) {
        // Deterministic dry-run ledger. This records the resource-resolution
        // result without mutating ECS state; the legacy resolver remains the
        // authority until parity is proven for all downstream side effects.
        feeding_frame->feeding_outcomes.clear();
        std::vector<float> remaining_energy(feeding_frame->feeding_foods.size(), 0.0F);
        std::vector<float> remaining_nitrogen(feeding_frame->feeding_foods.size(), 0.0F);
        // Proposal generation carries the dense food-record index. Avoid a per-tick
        // hash-table build on the hot path; retain a lazy fallback for compatibility
        // records that predate indexed proposals.
        std::unordered_map<EntityStableId, std::size_t> food_by_stable_id;
        bool needs_food_fallback = false;
        for (std::size_t i = 0; i < feeding_frame->feeding_foods.size(); ++i) {
            remaining_energy[i] = feeding_frame->feeding_foods[i].energy;
            remaining_nitrogen[i] = feeding_frame->feeding_foods[i].nitrogen;
        }
        for (const auto& proposal : feeding_frame->feeding_proposals) {
            if (tuning_.mode == FeedingMode::ProbabilisticInteraction &&
                deterministic_attempt_roll(proposal.consumer, proposal.resource,
                                           context.tick_count(), proposal.attempt_sequence) >=
                    proposal.success_probability) {
                feeding_frame->feeding_outcomes.push_back(FeedingOutcome{
                    .consumer = proposal.consumer,
                    .resource = proposal.resource,
                    .handling_cost = proposal.handling_cost,
                    .toxin_damage = proposal.toxin_damage,
                    .thorn_damage = proposal.thorn_damage,
                    .success = false});
                continue;
            }
            std::size_t food_index = feeding_frame->feeding_foods.size();
            if (proposal.food_record_index < feeding_frame->feeding_foods.size()) {
                food_index = static_cast<std::size_t>(proposal.food_record_index);
            } else {
                if (!needs_food_fallback) {
                    food_by_stable_id.reserve(feeding_frame->feeding_foods.size());
                    for (std::size_t i = 0; i < feeding_frame->feeding_foods.size(); ++i) {
                        food_by_stable_id.emplace(feeding_frame->feeding_foods[i].stable_id, i);
                    }
                    needs_food_fallback = true;
                }
                const auto food_it = food_by_stable_id.find(proposal.resource);
                if (food_it != food_by_stable_id.end()) food_index = food_it->second;
            }
            if (food_index >= feeding_frame->feeding_foods.size()) continue;
            const float amount = std::min(proposal.requested_amount,
                                          std::max(0.0F, remaining_energy[food_index]));
            if (amount <= 0.0F) {
                continue;
            }
            remaining_energy[food_index] -= amount;
            const float nitrogen = remaining_energy[food_index] + amount > 1e-6F
                ? std::min(remaining_nitrogen[food_index],
                           amount * (feeding_frame->feeding_foods[food_index].nitrogen /
                                     std::max(1e-6F, feeding_frame->feeding_foods[food_index].energy)))
                : 0.0F;
            remaining_nitrogen[food_index] -= nitrogen;
            feeding_frame->feeding_outcomes.push_back(FeedingOutcome{
                .consumer = proposal.consumer,
                .resource = proposal.resource,
                .amount_harvested = amount,
                .net_gain = std::max(0.0F, amount - proposal.handling_cost),
                .nitrogen_harvested = nitrogen,
                .handling_cost = proposal.handling_cost,
                .toxin_damage = proposal.toxin_damage,
                .thorn_damage = proposal.thorn_damage,
                .success = true,
                .food_record_index = proposal.food_record_index,
            });
        }
        if (stats != nullptr) {
            stats->proposals_last_tick = feeding_frame->feeding_proposals.size();
            stats->contacts_last_tick = feeding_frame->feeding_contacts.size();
            stats->outcomes_last_tick = feeding_frame->feeding_outcomes.size();
            for (const auto& proposal : feeding_frame->feeding_proposals) {
                stats->proposal_energy_last_tick += proposal.requested_amount;
            }
            for (const auto& outcome : feeding_frame->feeding_outcomes) {
                stats->outcome_energy_last_tick += outcome.amount_harvested;
            }
        }
        if (tuning_.mode == FeedingMode::ProbabilisticInteraction) {
            std::unordered_map<EntityStableId, entt::entity> consumers;
            consumers.reserve(feeding_frame->feeding_consumers.size());
            for (const auto& consumer : feeding_frame->feeding_consumers) {
                consumers.emplace(consumer.stable_id, consumer.entity);
            }
            for (const auto& outcome : feeding_frame->feeding_outcomes) {
                if (outcome.success) {
                    continue;
                }
                const auto it = consumers.find(outcome.consumer);
                if (it == consumers.end() || !registry.valid(it->second)) {
                    continue;
                }
                const auto entity = it->second;
                if (auto* metabolism = registry.try_get<MetabolismComponent>(entity)) {
                    metabolism->energy = std::max(0.0, metabolism->energy - outcome.handling_cost);
                }
                if (auto* health = registry.try_get<HealthComponent>(entity)) {
                    health->health = std::max(0.0, health->health - outcome.toxin_damage - outcome.thorn_damage);
                }
                auto& foraging = registry.get_or_emplace<ForagingState>(entity);
                ++foraging.failed_attempts;
                foraging.time_since_success += static_cast<float>(dt);
                if (foraging.failed_attempts >= 3U) {
                    foraging.target = 0;
                    foraging.target_age_ticks = 30U;
                    foraging.expected_gain = 0.0F;
                    foraging.expected_risk = 0.0F;
                    if (auto* intent = registry.try_get<FeedingIntent>(entity)) {
                        intent->target_hint = 0;
                    }
                }
            }
            // Legacy-energy probabilistic interactions can commit directly from
            // the resolved value records; V2 retains the compatibility resolver
            // until gut-capacity semantics are migrated.
            if (!v2_active) {
                for (const auto& outcome : feeding_frame->feeding_outcomes) {
                    if (!outcome.success || outcome.amount_harvested <= 0.0F) {
                        continue;
                    }
                    const auto consumer_it = consumers.find(outcome.consumer);
                    if (consumer_it == consumers.end() || !registry.valid(consumer_it->second)) {
                        continue;
                    }
                    auto* metabolism = registry.try_get<MetabolismComponent>(consumer_it->second);
                    if (metabolism != nullptr) {
                        metabolism->energy += outcome.net_gain;
                    }
                    if (auto* health = registry.try_get<HealthComponent>(consumer_it->second)) {
                        health->health = std::max(0.0,
                            health->health - outcome.toxin_damage - outcome.thorn_damage);
                        if (health->health <= 0.0) {
                            hazard_deaths.emplace_back(consumer_it->second,
                                outcome.toxin_damage >= outcome.thorn_damage
                                    ? DeathCause::PLANT_TOXIN : DeathCause::PLANT_THORNS);
                        }
                    }
                    const auto resource_index = outcome.food_record_index < feeding_frame->feeding_foods.size()
                        ? static_cast<std::size_t>(outcome.food_record_index) : feeding_frame->feeding_foods.size();
                    if (resource_index < feeding_frame->feeding_foods.size()) {
                        auto* plant = registry.try_get<PlantComponent>(
                            feeding_frame->feeding_foods[resource_index].entity);
                        if (plant != nullptr) {
                            plant->energy = std::max(0.0, plant->energy - outcome.amount_harvested);
                            ObserveFeed(registry, consumer_it->second,
                                        feeding_frame->feeding_foods[resource_index].entity, context.tick_count());
                            plant->nitrogen = std::max(0.0,
                                plant->nitrogen - static_cast<double>(outcome.nitrogen_harvested));
                            if (patch_grid != nullptr && patch_grid->enabled()) {
                                const auto resource_entity = feeding_frame->feeding_foods[resource_index].entity;
                                const auto* resource_transform = registry.try_get<TransformComponent>(resource_entity);
                                if (resource_transform != nullptr) {
                                    patch_grid->queue_impact(PatchImpact{
                                        .tick = context.tick_count(),
                                        .patch_id = patch_grid->patch_at(resource_transform->position),
                                        .kind = PatchImpactKind::Graze,
                                        .source_entity_id = static_cast<std::uint64_t>(entt::to_integral(consumer_it->second)),
                                        .target_entity_id = static_cast<std::uint64_t>(entt::to_integral(resource_entity)),
                                        .plant_species_id = plant->species_id,
                                        .resource_guild = static_cast<std::uint8_t>(plant->species_id % kEcoPatchGuildCount),
                                        .amount_milli = static_cast<std::int32_t>(outcome.amount_harvested * 1000.0F),
                                        .energy_milli = static_cast<std::int32_t>(outcome.net_gain * 1000.0F)});
                                }
                            }
                        }
                    }
                    auto& experience = registry.get_or_emplace<FeedingExperienceComponent>(consumer_it->second);
                    record_successful_feed(experience, context.tick_count());
                    if (auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(consumer_it->second)) {
                        ledger->feeding_events += 1;
                    }
                    if (auto* signature = registry.try_get<EcologySignatureComponent>(consumer_it->second)) {
                        signature->grass_energy += outcome.net_gain;
                        signature->toxin_damage_taken += outcome.toxin_damage;
                        signature->thorn_damage_taken += outcome.thorn_damage;
                        ++signature->feeding_events;
                    }
                    if (auto* memory = registry.try_get<MemoryComponent>(consumer_it->second)) {
                        memory->ticks_since_feed = 0;
                        const auto resource_index = outcome.food_record_index < feeding_frame->feeding_foods.size()
                            ? static_cast<std::size_t>(outcome.food_record_index) : feeding_frame->feeding_foods.size();
                        if (resource_index < feeding_frame->feeding_foods.size()) {
                            const auto resource_entity = feeding_frame->feeding_foods[resource_index].entity;
                            if (const auto* resource_transform = registry.try_get<TransformComponent>(resource_entity)) {
                                memory->last_feed_bearing = ComputeRelativeBearing(
                                    registry, consumer_it->second, resource_transform->position);
                            }
                        }
                    }
                    if (stats != nullptr) {
                        stats->energy_transferred_last_tick += outcome.net_gain;
                    }
                    if (telemetry != nullptr) {
                        const FeedingScopedTime telemetry_time{telemetry_emit_ms, no_excluded_time};
                        FeedingEventData event;
                        event.actor_id = static_cast<std::uint32_t>(outcome.consumer);
                        event.target_id = static_cast<std::uint32_t>(outcome.resource);
                        event.energy_transferred = outcome.net_gain;
                        event.toxin_damage = outcome.toxin_damage;
                        event.thorn_damage = outcome.thorn_damage;
                        event.is_carnivore = false;
                        telemetry->emit_feeding(context.simulation_time(), event);
                    }
                }
            }
        }
        record_phase("feeding.resolution_and_ledger", resolution_begin,
                     telemetry_emit_ms - resolution_telemetry_begin);
    }
    const auto claims_resolution_begin = std::chrono::steady_clock::now();
    const double claims_telemetry_begin = telemetry_emit_ms;
    if (herbivore_claims.size() > 1U) {
    std::stable_sort(herbivore_claims.begin(), herbivore_claims.end(), [](const auto& a, const auto& b) {
        if (a.claim.target_id != b.claim.target_id) {
            return a.claim.target_id < b.claim.target_id;
        }
        return a.claim.source_id < b.claim.source_id;
    });
    }
    const auto* species_registry = world.plant_species_registry();
    for (const HerbivoreFeedingClaim& queued_claim : herbivore_claims) {
        if (tuning_.mode == FeedingMode::ProbabilisticInteraction && !v2_active) {
            continue;
        }
        if (!registry.valid(queued_claim.claim.source) || !registry.valid(queued_claim.claim.target)) {
            continue;
        }
        if (const auto* health =
                registry.try_get<HealthComponent>(queued_claim.claim.source);
            health != nullptr && health->health <= 0.0) {
            continue;
        }
        auto* metabolism = registry.try_get<MetabolismComponent>(queued_claim.claim.source);
        auto* digestion = registry.try_get<DigestionComponent>(queued_claim.claim.source);
        auto* plant = registry.try_get<PlantComponent>(queued_claim.claim.target);
        auto* plant_transform = registry.try_get<TransformComponent>(queued_claim.claim.target);
        if (metabolism == nullptr || plant == nullptr || plant_transform == nullptr ||
            !plant->alive || plant->energy <= 1e-9 ||
            (v2_active && digestion == nullptr)) {
            continue;
        }

        const double remaining_capacity =
            v2_active
                ? std::max(0.0,
                           digestion->capacity - digestion->total_substrate())
                : std::max(0.0, metabolism->max_energy - metabolism->energy);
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
        const double effective_feeding_rate =
            v2_active
                ? queued_claim.intent_rate * queued_claim.local_competition_multiplier
                : queued_claim.intent_rate;
        FeedingCompatibility feeding =
            v2_active
                ? compute_v2_trait_mediated_feeding(
                      *ecology_traits,
                      feeding_traits,
                      plant->energy,
                      effective_feeding_rate,
                      dt)
                : compute_trait_mediated_feeding(
                      *ecology_traits,
                      feeding_traits,
                      plant->energy,
                      effective_feeding_rate,
                      dt);
        if (v2_active) {
            limit_v2_feeding_transfer(feeding, transferable);
        } else {
            feeding.base_transfer = std::min(feeding.base_transfer, transferable);
        }
        if (!v2_active && feeding.base_transfer < transferable) {
            feeding = compute_trait_mediated_feeding(
                *ecology_traits,
                feeding_traits,
                feeding.base_transfer,
                feeding.base_transfer / std::max(dt, 1e-9),
                dt);
        }

        const double applied_transfer = std::min(plant->energy, feeding.base_transfer);
        if (applied_transfer <= 0.0) {
            continue;
        }

        const double actor_energy_before = metabolism->energy;
        const double target_energy_before = plant->energy;
        const double target_nitrogen_before = plant->nitrogen;
        const double gut_energy_before =
            digestion != nullptr ? digestion->total_substrate() : 0.0;
        double net_gain = 0.0;
        if (v2_active) {
            const std::size_t species_lane =
                plant->species_id < digestion->substrate_by_plant_species.size()
                    ? static_cast<std::size_t>(plant->species_id)
                    : 0U;
            // applied_transfer was already bounded by remaining gut capacity.
            digestion->substrate_by_plant_species[species_lane] += applied_transfer;
            const double harvested_nitrogen = target_energy_before > 0.0
                                                  ? std::min(
                                                        target_nitrogen_before,
                                                        target_nitrogen_before *
                                                            applied_transfer /
                                                            target_energy_before)
                                                  : 0.0;
            digestion->nitrogen_by_plant_species[species_lane] +=
                harvested_nitrogen;
            plant->nitrogen = std::max(
                0.0, plant->nitrogen - harvested_nitrogen);

            const double handling_debit =
                std::min(std::max(0.0, metabolism->energy),
                         std::max(0.0, feeding.handling_cost));
            metabolism->energy -= handling_debit;
            net_gain = std::max(0.0, feeding.gross_gain - handling_debit);
        } else {
            const double raw_net_gain = std::max(0.0, feeding.net_gain);
            net_gain = std::min(
                remaining_capacity,
                raw_net_gain * queued_claim.local_competition_multiplier);
            metabolism->energy =
                std::clamp(metabolism->energy + net_gain, 0.0, metabolism->max_energy);
        }
        plant->energy -= applied_transfer;
        ObserveFeed(registry, queued_claim.claim.source, queued_claim.claim.target, context.tick_count());
        const double gut_energy_after =
            digestion != nullptr ? digestion->total_substrate() : 0.0;
        herbivory_storage_delta +=
            (metabolism->energy - actor_energy_before) +
            (gut_energy_after - gut_energy_before) +
            (plant->energy - target_energy_before);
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
            if (health->health <= 0.0) {
                const DeathCause cause = feeding.toxin_damage >= feeding.thorn_damage
                                             ? DeathCause::PLANT_TOXIN
                                             : DeathCause::PLANT_THORNS;
                hazard_deaths.emplace_back(queued_claim.claim.source, cause);
            }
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
        const ActionSource eat_source =
            EatSourceFor(registry, context.decisions(), queued_claim.claim.source);
        bool successful_feed = false;
        if (auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(queued_claim.claim.source)) {
            const std::uint8_t bucket = resource_bucket_for_species(species);
            if (bucket < ledger->gross_resource_energy.size()) {
                ledger->gross_resource_energy[bucket] +=
                    v2_active ? applied_transfer : feeding.gross_gain;
                if (!v2_active) {
                    ledger->net_resource_energy[bucket] += net_gain;
                }
                ledger->resource_attempts[bucket] += 1.0;
            }
            ledger->toxin_damage += feeding.toxin_damage;
            ledger->thorn_damage += feeding.thorn_damage;
            ledger->competition_integral += queued_claim.local_pressure;
            ledger->access_integral += feeding.access;
            ++ledger->feeding_events;
        }
        auto& feeding_experience = registry.get_or_emplace<FeedingExperienceComponent>(
            queued_claim.claim.source);
        if (v2_active) {
            successful_feed = feeding_experience.record_ingested_energy(
                                  applied_transfer,
                                  kSuccessfulFeedEnergyQuantum,
                                  context.tick_count(),
                                  eat_source) > 0;
        } else if (net_gain >= kSuccessfulFeedEnergyQuantum) {
            record_successful_feed(feeding_experience, context.tick_count(), eat_source);
            successful_feed = true;
        }
        if (successful_feed) {
            const auto* lineage = registry.try_get<LineageComponent>(queued_claim.claim.source);
            if (auto* life_history = registry.try_get<PatchLifeHistoryComponent>(queued_claim.claim.source);
                life_history != nullptr &&
                lineage != nullptr &&
                lineage->generation > 0 &&
                !life_history->first_feed_recorded) {
                life_history->first_feed_recorded = true;
                const auto* genome = registry.try_get<GenomeHandleComponent>(queued_claim.claim.source);
                life_history->ticks_to_first_feed =
                    lineage != nullptr && context.simulation_time() >= lineage->birth_time
                        ? (context.simulation_time() - lineage->birth_time) / std::max(1e-9, context.fixed_dt())
                        : 0.0;
                life_history->first_feed_eat_source = eat_source;
                life_history->first_feed_energy_gain = net_gain;
                if (telemetry != nullptr) {
                    const FeedingScopedTime telemetry_time{telemetry_emit_ms, no_excluded_time};
                    OffspringFirstFeedEventData first_feed;
                    first_feed.entity_id = static_cast<std::uint32_t>(queued_claim.claim.source);
                    first_feed.genome_id = genome != nullptr ? genome->id : 0;
                    if (species_index != nullptr && genome != nullptr) {
                        first_feed.species_id = species_index->get_species(genome->id);
                    }
                    if (lineage != nullptr) {
                        first_feed.lineage_id = lineage->lineage_id;
                        first_feed.founder_lineage = lineage->founder_lineage;
                        first_feed.generation = lineage->generation;
                    }
                    first_feed.birth_patch_id = life_history->birth_patch_id;
                    first_feed.ticks_to_first_feed = life_history->ticks_to_first_feed;
                    first_feed.eat_source = static_cast<std::uint8_t>(eat_source);
                    first_feed.energy_transferred = net_gain;
                    telemetry->emit_offspring_first_feed(context.simulation_time(), first_feed);
                }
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
                const FeedingScopedTime telemetry_time{telemetry_emit_ms, no_excluded_time};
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

        if (telemetry != nullptr && should_emit_feeding(static_cast<std::uint32_t>(queued_claim.claim.source), queued_claim.local_pressure, feeding.toxin_damage + feeding.thorn_damage)) {
            const FeedingScopedTime telemetry_time{telemetry_emit_ms, no_excluded_time};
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
            // Patch biomass is a previous-WorldUpdate cache of authoritative
            // plants. It is not guessed forward during feeding.
            fd.post_patch_total_biomass = patch_sample.total_biomass;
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
                               0.45 * patch_sample.total_biomass / 80.0 -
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
            fd.eat_source = static_cast<std::uint8_t>(eat_source);
            fd.x = static_cast<float>(queued_claim.actor_position.x);
            fd.z = static_cast<float>(queued_claim.actor_position.z);
            fd.is_carnivore = false;
            if (const auto* g = registry.try_get<GenomeHandleComponent>(queued_claim.claim.source)) {
                fd.actor_genome = g->id;
                if (species_index != nullptr) {
                    fd.actor_species = species_index->get_species(g->id);
                }
            }
            telemetry->emit_feeding(context.simulation_time(), fd, true);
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

    record_phase("feeding.claims_resolution_and_commit", claims_resolution_begin,
                 telemetry_emit_ms - claims_telemetry_begin);
    if (context.ai_state() != nullptr) {
        context.telemetry().record_subphase_timing(FramePhase::Physics,
                                                   "feeding.carnivore_pursuit",
                                                   carnivore_pursuit_ms);
        context.telemetry().record_subphase_timing(FramePhase::Physics,
                                                   "feeding.telemetry_emit",
                                                   telemetry_emit_ms);
    }
    std::sort(to_destroy.begin(), to_destroy.end());
    to_destroy.erase(std::unique(to_destroy.begin(), to_destroy.end()), to_destroy.end());
    for (const entt::entity dead : to_destroy) {
        defer_creature_death_settlement(context, dead, DeathCause::PREDATION);
    }
    std::sort(hazard_deaths.begin(), hazard_deaths.end());
    hazard_deaths.erase(
        std::unique(hazard_deaths.begin(),
                    hazard_deaths.end(),
                    [](const auto& lhs, const auto& rhs) {
                        return lhs.first == rhs.first;
                    }),
        hazard_deaths.end());
    for (const auto& [dead, cause] : hazard_deaths) {
        defer_creature_death_settlement(context, dead, cause);
    }

    world.energy_economy().record_storage_effect(
        EnergyFlowKind::HerbivoryConversion, herbivory_storage_delta);
    world.energy_economy().record_storage_effect(
        EnergyFlowKind::PredationConversion, predation_storage_delta);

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
