#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/scent_system.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/environment/plant_genetics.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/plant_spatial_query.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/disease_system.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/optics.h"
#include "../perception/raw_optics_geometry.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/flora_v2_system.h"
#include "evolution/sim/flora_v3_system.h"
#include <atomic>
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include <spdlog/spdlog.h>

#include "evolution/sim/action_observation.h"
#include "evolution/sim/creature_death_settlement.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/ecology.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/hot/feeding_claims.h"
#include "evolution/sim/hot/creature_frame_query.h"
#include "../diagnostics/feeding_diagnostics.h"
#include "evolution/sim/hot/plant_frame_query.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"
#include "evolution/sim/simulation_context.h"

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
                                 entt::entity prey,
                                 bool carnivores_are_prey,
                                 bool juveniles_are_prey = false) {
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
        !juveniles_are_prey && lifecycle != nullptr && !lifecycle->reproduction_allowed) {
        return false;
    }
    if (carnivores_are_prey) {
        return true;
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
                                std::uint8_t species_id,
                                const PlantSpeciesTraits& traits,
                                double net_gain,
                                double access,
                                double toxin_damage,
                                double thorn_damage,
                                double pressure) noexcept {
    if (species_id == 0 || species_id == 4) {
        signature.grass_energy += net_gain;
    }
    if (traits.toxicity >= 0.5) {
        signature.toxic_energy += net_gain;
    }
    if (traits.hardness >= 0.9) {
        signature.hard_plant_energy += net_gain;
    }
    if (traits.water_affinity >= 0.35 && traits.water_affinity < 0.8) {
        signature.shoreline_energy += net_gain;
    }
    if (traits.water_affinity >= 0.8) {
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
};

struct HerbivoreFeedingClaim {
    FeedingClaim claim{};
    Vec3 actor_position{};
    double requested_transfer{0.0};
    double intent_rate{0.0};
    double local_pressure{0.0};
    double local_competition_multiplier{1.0};
};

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
    std::vector<PlantFeedCandidate> plant_candidates;

};

FeedingSystem::FeedingSystem() noexcept : FeedingSystem(Tuning{}) {}
FeedingSystem::FeedingSystem(const Tuning& tuning) noexcept
    : tuning_(tuning), debug_enabled_(tuning.enable_debug),
      debug_interval_s_(tuning.debug_interval_s) {}
FeedingSystem::~FeedingSystem() = default;

namespace {

// FloraV3 mouth contact. Crown owners near the mouth come from the published shadow CSR of the
// 3x3 cells around it plus their home seats (trunks, fruit-only plants); fallen fruit lies in its
// landing cell. Horizontal reach meets the funded crown or the fallen fruit;
// vertical reach meets the lowest nonempty band, and ripe fruit independently.
// One lot is one nutrient-equivalent gram (4 C, 1 N, 1 W, 4 x 20 J).
bool browse_flora_v3(SimulationContext& context, entt::entity entity, BiomechanicsV2* body) {
    namespace bio = biomechanics_v2;
    namespace flora = flora_v3;
    auto& registry = context.registry();
    const auto* view = registry.ctx().find<FloraV3View>();
    if (view == nullptr || view->world == nullptr) return false;
    auto& grid = *view->world;
    auto* gut = registry.try_get<GutSeedComponent>(entity);
    if (gut == nullptr) return false;
    auto& metabolism = registry.get<MetabolismComponent>(entity);
    const auto& intent = registry.get<FeedingIntent>(entity);
    const auto& pos = registry.get<TransformComponent>(entity).position;
    // Standing head lift: a body reaches about 1.6 body lengths up (0.30 m at 0.3 kg, 0.55 m at
    // 1.85 kg, 0.77 m at 5 kg), so shrub bands are browsed while tree crowns stay out of reach.
    const double reach = body != nullptr ? 1.6 * bio::visual(body->budget, body->shape).length_m
                                         : registry.get<MorphologyComponent>(entity).height;
    const bool gut_free = gut->count < GutSeedComponent::kCapacity;
    const int cell = grid.cell_at(pos.x, pos.z);
    const int ix = cell % grid.width;
    const int iz = cell / grid.width;
    int best = -1;
    bool best_fallen = false;
    double nearest = std::numeric_limits<double>::infinity();
    // A fallen fruit is locked by its tagged packet id, so it never aliases the plant it settles into.
    const auto pick = [&](int seat, bool fallen, flora::Id lock, double distance) {
        if (lock == gut->browse_lock || distance < nearest || (distance == nearest && seat < best)) {
            best = seat;
            best_fallen = fallen;
            nearest = lock == gut->browse_lock ? -1.0 : distance;
        }
    };
    // Idempotent per seat, so a crown listed by several cells needs no separate deduplication.
    const auto consider = [&](int seat) {
        const auto& plant = grid.plants[seat];
        if (plant.id == 0) return;
        const auto& shape = grid.morphology[seat];
        const bool leaves = shape.leaf_area > 0.0F && shape.browse_floor <= reach;
        const bool fruit = shape.ripe_count > 0.0F && shape.fruit_height <= reach && gut_free;
        if (!leaves && !fruit) return;
        const double distance = std::hypot(pos.x - grid.anchor_x(seat), pos.z - grid.anchor_z(seat));
        if (distance > intent.reach + shape.crown_radius) return;
        pick(seat, false, plant.id, distance);
    };
    for (int z = std::max(0, iz - 1); z <= std::min(grid.depth - 1, iz + 1); ++z) {
        for (int x = std::max(0, ix - 1); x <= std::min(grid.width - 1, ix + 1); ++x) {
            const int c = z * grid.width + x;
            for (int j = grid.offsets[c]; j < grid.offsets[c + 1]; ++j) consider(grid.edges[j].seat);
            for (int slot = 0; slot < flora::kSlots; ++slot) consider(flora::kSlots * c + slot);
        }
    }
    // Fruit lands at most one cell from its source seat.
    if (gut_free && reach >= flora::kLevels[0]) {
        const int span = static_cast<int>(std::ceil(intent.reach / grid.cell_m)) + 1;
        for (int z = std::max(0, iz - span); z <= std::min(grid.depth - 1, iz + span); ++z) {
            for (int x = std::max(0, ix - span); x <= std::min(grid.width - 1, ix + span); ++x) {
                for (int slot = 0; slot < flora::kSlots; ++slot) {
                    const int seat = flora::kSlots * (z * grid.width + x) + slot;
                    const auto& pack = grid.packets[seat];
                    if (pack.pulp == 0 || pack.due == flora::kInGut) continue;
                    // The grid does not resolve where in its landing cell the fruit lies: the mouth
                    // meets it within reach of the cell's square.
                    const int landing = pack.destination * flora::kSlots;
                    const double half = 0.5 * grid.cell_m;
                    const double distance = std::hypot(std::max(0.0, std::abs(pos.x - grid.anchor_x(landing)) - half),
                                                       std::max(0.0, std::abs(pos.z - grid.anchor_z(landing)) - half));
                    if (distance <= intent.reach) pick(seat, true, flora::kHandleTag | pack.id, distance);
                }
            }
        }
    }
    if (best < 0) {
        gut->browse_lock = 0;
        gut->browse_carry = 0.0;
        return false;
    }
    const auto& plant = grid.plants[best];
    const auto& shape = grid.morphology[best];
    const auto& fallen = grid.packets[best];
    // The same line resistance sets the oral rate and the cutting work. A reachable ripe fruit
    // engages the mouth (World::quote), so its service accrues at the pulp resistance.
    const double leaf_y = best_fallen ? flora::kPulpResistance : flora::leaf_resistance(plant);
    const bool fruit = best_fallen || (shape.ripe_count > 0.0F && shape.fruit_height <= reach && gut_free &&
                                       grid.packets[best].lots == 0);
    const double rate = body != nullptr
        ? bio::oral_rate(body->shape, body->budget.allocation, fruit ? flora::kPulpResistance : leaf_y, true)
        : intent.rate / bio::energy_units(bio::plant_energy);
    const flora::Id lock = best_fallen ? flora::kHandleTag | fallen.id : plant.id;
    if (lock != gut->browse_lock) {
        gut->browse_lock = lock;
        gut->browse_carry = 0.0;
    }
    if (body != nullptr) body->plant_lock = lock;
    const int whole = best_fallen ? fallen.pulp + fallen.lots : flora::living(plant);
    gut->browse_carry = std::min(gut->browse_carry + rate * context.fixed_dt(), static_cast<double>(whole + 1));
    const flora::BiteRequest request{.seat = best, .plant_id = best_fallen ? fallen.id : plant.id, .reach = reach,
                                     .service = static_cast<int>(gut->browse_carry), .gut_slot_free = gut_free,
                                     .fallen = best_fallen};
    const flora::BiteQuote quote = grid.quote(request);
    if (quote.service() == 0) return true;
    // A mixed bite pays each material portion at its own resistance.
    const auto debit = 4 * (bio::cutting_work(quote.leaf + quote.thorn, leaf_y) +
                            bio::cutting_work(quote.pulp, flora::kPulpResistance));
    if (body != nullptr && body->budget.charge_uJ < debit) return true;
    if (body == nullptr) {
        const auto& digestion = registry.get<DigestionComponent>(entity);
        if (bio::energy_units(quote.grams() * bio::plant_energy) > digestion.capacity - digestion.total_substrate())
            return true;
    }
    flora::Id handle = 0;
    const flora::BiteQuote moved = grid.commit(request, &handle);
    gut->browse_carry -= moved.service();
    if (handle != 0) {
        gut->packets[gut->count++] = GutSeedPacket{.release_tick = context.tick_count() + 600, .flora_packet_id = handle};
    }
    const int grams = moved.grams();
    const bio::Count energy = grams * bio::plant_energy;
    const double nitrogen = static_cast<double>(grams) * flora::kLotNitrogen;
    auto& digestion = registry.get<DigestionComponent>(entity);
    digestion.nitrogen_by_plant_species[0] += nitrogen;
    auto& economy = context.world().energy_economy();
    economy.record_external_nitrogen_input(nitrogen);
    double gain;
    if (body != nullptr) {
        body->budget.charge_uJ -= debit;
        body->heat_uJ += debit;
        auto& ledger = *registry.ctx().get<CarcassField*>();
        ledger.forage_g += grams;
        ledger.forage_uJ += energy;
        const auto absorbed = accept_food(*body, {grams, energy});
        project_charge(*body, metabolism);
        gain = bio::energy_units(absorbed);
        const double ingested_eu = bio::energy_units(energy);
        const double decay = body->plant_intake_tick < context.tick_count()
            ? std::exp(-static_cast<double>(context.tick_count() - body->plant_intake_tick) *
                       context.fixed_dt() / 120.0)
            : 1.0;
        body->recent_plant_eu = body->recent_plant_eu * decay + ingested_eu;
        body->plant_intake_tick = context.tick_count();
        economy.record_storage_effect(EnergyFlowKind::HerbivoryConversion, bio::energy_units(absorbed - debit));
    } else {
        digestion.substrate_by_plant_species[0] += bio::energy_units(energy);
        gain = bio::energy_units(energy);
        economy.record_storage_effect(EnergyFlowKind::HerbivoryConversion, gain);
    }
    (void)registry.get<FeedingExperienceComponent>(entity).record_ingested_energy(
        bio::energy_units(energy), bio::energy_units(bio::plant_energy), context.tick_count(), ActionSource::Brain);
    if (auto* fitness_ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
        const std::uint8_t bucket = (best_fallen || plant.wood > 0) ? std::uint8_t{1} : std::uint8_t{0};
        fitness_ledger->gross_resource_energy[bucket] += bio::energy_units(energy);
        fitness_ledger->net_resource_energy[bucket] += gain;
        fitness_ledger->resource_attempts[bucket] += 1.0;
        ++fitness_ledger->feeding_events;
    }
    if (auto* ecology_signature = registry.try_get<EcologySignatureComponent>(entity)) {
        if (!best_fallen && plant.wood == 0) ecology_signature->grass_energy += gain;
        if (!best_fallen && leaf_y >= 100.0) ecology_signature->hard_plant_energy += gain;
        ++ecology_signature->feeding_events;
    }
    return true;
}

// The animal ledger measures nutrient-equivalent wet grams, with 80 J per gram.
// A flora recipe lot is one such gram: its four chemical quanta are 20 J each.
bool browse_flora(SimulationContext& context, entt::entity entity, BiomechanicsV2* body) {
    namespace bio = biomechanics_v2;
    namespace flora = flora_v2;
    auto& registry = context.registry();
    if (registry.ctx().contains<FloraV3View>()) return browse_flora_v3(context, entity, body);
    const auto* view = registry.ctx().find<FloraV2View>();
    if (view == nullptr || view->world == nullptr) return false;
    auto& grid = *view->world;
    auto* gut = registry.try_get<GutSeedComponent>(entity);
    if (gut == nullptr) return false;
    auto& metabolism = registry.get<MetabolismComponent>(entity);
    const auto& intent = registry.get<FeedingIntent>(entity);
    const auto& pos = registry.get<TransformComponent>(entity).position;
    const auto& morph = registry.get<MorphologyComponent>(entity);
    const double reach = body != nullptr ? bio::visual(body->budget, body->shape).width_m : morph.height;
    const int cell = grid.cell_at(pos.x, pos.z);
    const int ix = cell % grid.width;
    const int iz = cell / grid.width;
    int best = -1;
    double nearest = std::numeric_limits<double>::infinity();
    for (int z = std::max(0, iz - 1); z <= std::min(grid.depth - 1, iz + 1); ++z) {
        for (int x = std::max(0, ix - 1); x <= std::min(grid.width - 1, ix + 1); ++x) {
            for (int slot = 0; slot < 2; ++slot) {
                const int seat = 2 * (z * grid.width + x) + slot;
                const auto& plant = grid.seats[seat];
                const auto& shape = grid.morphology[seat];
                if (plant.id == 0 || (plant.live[flora::low] == 0 && plant.live[flora::high] == 0) ||
                    shape.browse_floor > reach) continue;
                const double distance = std::hypot(pos.x - (x + 0.5) * grid.cell_m,
                                                   pos.z - (z + 0.5) * grid.cell_m);
                if (distance > intent.reach + shape.crown_radius) continue;
                if (plant.id == gut->browse_lock || distance < nearest) {
                    best = seat;
                    nearest = plant.id == gut->browse_lock ? -1.0 : distance;
                }
            }
        }
    }
    if (best < 0) {
        gut->browse_lock = 0;
        gut->browse_carry = 0.0;
        return false;
    }
    const auto& plant = grid.seats[best];
    const auto& shape = grid.morphology[best];
    const double resistance = 38.0 + 192.0 * std::clamp<double>(shape.thorn_density, 0.0, 1.0);
    const double rate = body != nullptr
        ? bio::oral_rate(body->shape, body->budget.allocation, resistance, true)
        : intent.rate / bio::energy_units(bio::plant_energy);
    if (plant.id != gut->browse_lock) {
        gut->browse_lock = plant.id;
        gut->browse_carry = 0.0;
    }
    gut->browse_carry += rate * context.fixed_dt();
    if (body != nullptr) body->plant_lock = plant.id;
    const auto max_request = static_cast<flora::Q>(std::ceil(
        (plant.live[flora::low] + plant.live[flora::high]) * (1.0 + shape.thorn_density)));
    gut->browse_carry = std::min(gut->browse_carry,
        static_cast<double>(max_request + plant.live[flora::spine] + plant.live[flora::toxin] + 1));
    auto demand = std::min(static_cast<flora::Q>(gut->browse_carry), max_request);
    if (demand <= 0) return true;

    // Preview the attached defence before committing. The oral service covers
    // every ingested lot, including fruit and defence. Select the largest
    // request fitting the accumulated service without consuming the donor.
    flora::Lots expected{};
    flora::Q service = 0;
    for (; demand > 0; --demand) {
        auto preview = plant;
        expected = {};
        const auto leaves = flora::bite(preview, expected, reach, demand, 9);
        if (leaves == 0) return true;
        if (preview.live[flora::fruit] > 0 && reach >= shape.fruit_height) ++expected[flora::fruit];
        service = std::max(demand, flora::total(expected));
        if (service <= gut->browse_carry) break;
    }
    if (demand <= 0) return true;
    const auto expected_grams = static_cast<int>(flora::total(expected));
    if (body != nullptr && body->budget.charge_uJ < 4 * bio::cutting_work(expected_grams, resistance))
        return true;
    if (body == nullptr) {
        const auto& digestion = registry.get<DigestionComponent>(entity);
        if (bio::energy_units(expected_grams * bio::plant_energy) > digestion.capacity - digestion.total_substrate())
            return true;
    }
    gut->browse_carry -= service;
    flora::Lots harvest{};
    flora::Id packet = 0;
    flora::BiteClaim claim{
        .seat = best, .plant_id = plant.id, .claimant = StableIdOf(registry, entity),
        .reach = reach,
        .demand = demand,
        .detox_n = 9, .harvest = &harvest,
        .gut_packet = gut->count < GutSeedComponent::kCapacity ? &packet : nullptr,
        .fruit_reach = reach,
    };
    grid.commit_bites(std::span{&claim, 1});
    const int ingested = static_cast<int>(flora::total(harvest));
    if (ingested == 0) return true;
    if (packet != 0) {
        gut->packets[gut->count++] = GutSeedPacket{
            .release_tick = context.tick_count() + 600, .flora_packet_id = packet};
    }
    const auto elements = flora::atoms(harvest);
    const auto energy = elements[flora::kEnergy] * (bio::plant_energy / flora::recipe(flora::low)[flora::kEnergy]);
    // Nitrogen units are the recipient ledger's nutrient-equivalent quanta.
    const double nitrogen = static_cast<double>(elements[flora::kN]) / 32.0;
    auto& digestion = registry.get<DigestionComponent>(entity);
    digestion.nitrogen_by_plant_species[0] += nitrogen;
    auto& economy = context.world().energy_economy();
    economy.record_external_nitrogen_input(nitrogen);
    double gain;
    if (body != nullptr) {
        const auto debit = 4 * bio::cutting_work(ingested, resistance);
        body->budget.charge_uJ -= debit;
        body->heat_uJ += debit;
        auto& ledger = *registry.ctx().get<CarcassField*>();
        ledger.forage_g += ingested;
        ledger.forage_uJ += energy;
        const auto absorbed = accept_food(*body, {ingested, energy});
        project_charge(*body, metabolism);
        gain = bio::energy_units(absorbed);
        economy.record_storage_effect(EnergyFlowKind::HerbivoryConversion, bio::energy_units(absorbed - debit));
    } else {
        // Legacy herbivores digest the same transferred chemical substrate.
        digestion.substrate_by_plant_species[0] += bio::energy_units(energy);
        gain = bio::energy_units(energy);
        economy.record_storage_effect(EnergyFlowKind::HerbivoryConversion, gain);
    }
    (void)registry.get<FeedingExperienceComponent>(entity).record_ingested_energy(
        gain, bio::energy_units(bio::plant_energy), context.tick_count(), ActionSource::Brain);
    return true;
}

void feed_biomechanics(SimulationContext& context) {
    namespace bio = biomechanics_v2;
    auto& registry = context.registry();
    auto& world = context.world();
    auto* plants = world.plant_spatial_index();
    const bool flora_enabled = registry.ctx().contains<FloraV2View>() || registry.ctx().contains<FloraV3View>();
    const auto* creatures = world.creature_spatial_index();
    const auto* species = world.plant_species_registry();
    const auto* table = world.creature_frame_table();
    if (table == nullptr) return;
    const double dt = context.fixed_dt();
    for (const auto entity : table->entity) {
        auto* body = registry.try_get<BiomechanicsV2>(entity);
        if (body == nullptr) continue;
        auto& health = registry.get<HealthComponent>(entity);
        if (health.health <= 0.0) continue;
        auto& metabolism = registry.get<MetabolismComponent>(entity);
        const auto& intent = registry.get<FeedingIntent>(entity);
        const auto& position = registry.get<TransformComponent>(entity).position;
        const auto* decision = context.decisions().try_get(entity);
        const bool strike = decision != nullptr && decision->valid && decision->attack;
        const auto& shape = body->shape;
        const auto& allocation = body->budget.allocation;

        if (strike && creatures != nullptr && body->budget.charge_uJ > 0) {
            entt::entity victim = entt::null;
            double nearest = std::numeric_limits<double>::infinity();
            std::uint64_t target_id = 0;
            creatures->for_each_in_radius(registry, position, intent.reach + 0.25,
                [&](entt::entity other, double distance_sq) {
                    if (other == entity) return;
                    const auto* target = registry.try_get<BiomechanicsV2>(other);
                    const auto* stable = registry.try_get<EntityStableIdComponent>(other);
                    if (target == nullptr || stable == nullptr ||
                        registry.get<HealthComponent>(other).health <= 0.0) return;
                    const double reach = intent.reach + target->shape.width * 0.5;
                    if (distance_sq > reach * reach ||
                        (distance_sq > nearest || (distance_sq == nearest && stable->id >= target_id))) return;
                    victim = other;
                    nearest = distance_sq;
                    target_id = stable->id;
                });
            if (victim != entt::null) {
                auto& target = registry.get<BiomechanicsV2>(victim);
                const double resistance = bio::surface_resistance(target.shape);
                const int grams = mouth_service(target_id, body->strike_lock, body->strike_carry_g,
                    bio::oral_rate(shape, allocation, resistance, false) * dt);
                const auto work = bio::cutting_work(grams, resistance);
                const auto debit = work * 4;
                if (debit > 0 && debit <= body->budget.charge_uJ) {
                    body->budget.charge_uJ -= debit;
                    body->heat_uJ += debit;
                    project_charge(*body, metabolism);
                    world.energy_economy().record_storage_effect(EnergyFlowKind::PredationConversion,
                                                                  -bio::energy_units(debit));
                    auto& victim_health = registry.get<HealthComponent>(victim);
                    apply_wound(target, victim_health, bio::contact_wound(work, shape.line_load, resistance));
                    if (victim_health.health <= 0.0) {
                        defer_creature_death_settlement(context, victim, DeathCause::PREDATION);
                    }
                }
                body->plant_lock = 0;
                body->plant_carry_g = 0.0;
                if (auto* gut = registry.try_get<GutSeedComponent>(entity)) {
                    gut->browse_lock = 0;
                    gut->browse_carry = 0.0;
                }
                continue;
            }
        }
        body->strike_lock = 0;
        body->strike_carry_g = 0.0;

        if (!intent.request_eat || (metabolism.energy >= metabolism.max_energy && !needs_material(*body)) ||
            body->mouth_lock != 0) {
            body->plant_lock = 0;
            body->plant_carry_g = 0.0;
            if (auto* gut = registry.try_get<GutSeedComponent>(entity)) {
                gut->browse_lock = 0;
                gut->browse_carry = 0.0;
            }
            continue;
        }
        if (flora_enabled) {
            if (browse_flora(context, entity, body)) continue;
            body->plant_lock = 0;
            body->plant_carry_g = 0.0;
            continue;
        }
        if (plants == nullptr) continue;
        entt::entity best = entt::null;
        std::uint64_t best_id = 0;
        double nearest = std::numeric_limits<double>::infinity();
        const auto consider = [&](entt::entity plant_entity, double distance_sq) {
            const auto& plant = registry.get<PlantComponent>(plant_entity);
            const double reach = intent.reach + plant.radius;
            const auto* stable = registry.try_get<EntityStableIdComponent>(plant_entity);
            if (stable == nullptr || !plant.alive || plant.energy < bio::energy_units(bio::plant_energy) ||
                distance_sq > reach * reach) return;
            if (stable->id != body->plant_lock &&
                (distance_sq > nearest || (distance_sq == nearest && stable->id >= best_id))) return;
            best = plant_entity;
            best_id = stable->id;
            nearest = stable->id == body->plant_lock ? -1.0 : distance_sq;
        };
        plants->for_each_entity_in_radius(registry, position, intent.reach + 2.0, consider);
        if (best == entt::null) {
            body->plant_lock = 0;
            body->plant_carry_g = 0.0;
            continue;
        }
        auto& plant = registry.get<PlantComponent>(best);
        const auto* own = registry.try_get<PlantTraitsComponent>(best);
        const double hardness = own != nullptr ? own->ecology.hardness :
            (species != nullptr ? species->get(plant.species_id).traits.hardness : 0.0);
        const double resistance = 38.0 + 192.0 * std::clamp(hardness, 0.0, 1.0);
        const int service = mouth_service(best_id, body->plant_lock, body->plant_carry_g,
            bio::oral_rate(shape, allocation, resistance, true) * dt);
        const int grams = std::min(service, static_cast<int>(plant.energy / bio::energy_units(bio::plant_energy)));
        const auto work = bio::cutting_work(grams, resistance);
        const auto debit = work * 4;
        if (grams <= 0 || debit > body->budget.charge_uJ) continue;

        const auto energy = grams * bio::plant_energy;
        auto& ledger = *registry.ctx().get<CarcassField*>();
        ledger.forage_g += grams;
        ledger.forage_uJ += energy;
        const double harvest = bio::energy_units(energy);
        const double nitrogen = plant.nitrogen * (harvest / plant.energy);
        plant.energy -= harvest;
        plant.nitrogen -= nitrogen;
        if (auto* digested = registry.try_get<DigestionComponent>(entity)) {
            digested->nitrogen_by_plant_species[0] += nitrogen;
        }
        body->budget.charge_uJ -= debit;
        body->heat_uJ += debit;
        const auto absorbed = accept_food(*body, {grams, energy});
        if (auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
            const auto bucket = species != nullptr ? resource_bucket_for_species(species->get(plant.species_id))
                                                   : std::uint8_t{0};
            ledger->gross_resource_energy[bucket] += harvest;
            ledger->net_resource_energy[bucket] += bio::energy_units(absorbed);
            ++ledger->feeding_events;
        }
        apply_wound(*body, health, bio::contact_wound(work, resistance, bio::surface_resistance(shape)));
        project_charge(*body, metabolism);
        world.energy_economy().record_storage_effect(EnergyFlowKind::HerbivoryConversion,
            bio::energy_units(absorbed - debit - energy));
        (void)registry.get<FeedingExperienceComponent>(entity).record_ingested_energy(
            bio::energy_units(absorbed), bio::energy_units(bio::plant_energy),
            context.tick_count(), ActionSource::Brain);
        if (health.health <= 0.0) defer_creature_death_settlement(context, entity, DeathCause::PLANT_THORNS);
    }
}

}  // namespace

void FeedingSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    if (const auto* tuning = world.evolution_tuning(); tuning != nullptr && tuning->biomechanics_v2_enabled) {
        feed_biomechanics(context);
        return;
    }
    auto* plant_index = world.plant_spatial_index();
    auto* creature_index = world.creature_spatial_index();
    auto* stats = world.feeding_statistics();
    auto* telemetry = world.telemetry_system();
    const auto* species_index = world.species_index_system();
    if (plant_index != nullptr) diagnostics::TraceHerbivoreAccess(registry, context, *plant_index);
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
    plant_candidates.clear();
    const auto estimated_entities = static_cast<std::size_t>(registry.storage<entt::entity>().in_use());
    to_destroy.reserve(estimated_entities / 16U + 8U);
    hazard_deaths.reserve(estimated_entities / 16U + 8U);
    herbivore_claims.reserve(estimated_entities / 2U + 8U);
    plant_candidates.reserve(32U);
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
    // Plant genetics: per-plant traits, fruit, and seeds leaving with fruit eaters.
    auto& plant_traits_storage = registry.storage<PlantTraitsComponent>();
    const auto& genome_storage = registry.storage<PlantGenome>();
    const PlantEvolutionConfig plant_evolution =
        context.world().evolution_tuning() != nullptr ? context.world().evolution_tuning()->plant_evolution
                                                      : PlantEvolutionConfig{};
    double seed_dispersal_energy = 0.0;
    double seed_dispersal_nitrogen = 0.0;
    double predation_storage_delta = 0.0;
    const bool raw_optics = world.evolution_tuning() != nullptr &&
        world.evolution_tuning()->brain_contract == BrainContractVersion::RawOpticsV1;
    auto* optical_stock = raw_optics ? &registry.storage<RawOpticsComponent>() : nullptr;

    const auto actor_scan_begin = std::chrono::steady_clock::now();
    // Feeding follows physics. Publish current values but retain the index's
    // earlier cell membership and iteration order. Health/energy commits stay
    // live and serial so later predators observe earlier kills.
    creature_queries_.refresh(registry, creature_index, world.creature_frame_table());
    for (auto entity : view) {
        ++actor_count;
        auto& transform = view.get<TransformComponent>(entity);
        auto& metabolism = view.get<MetabolismComponent>(entity);
        const auto& intent = view.get<FeedingIntent>(entity);
        const auto& diet = view.get<DietComponent>(entity);
        auto* digestion = registry.try_get<DigestionComponent>(entity);
        const bool v2_herbivore = diet.type == DietType::Herbivore;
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
            if (auto* gut = registry.try_get<GutSeedComponent>(entity)) {
                gut->browse_lock = 0;
                gut->browse_carry = 0.0;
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

        if (diet.type == DietType::Herbivore && browse_flora(context, entity, nullptr)) continue;

        if (diet.type == DietType::Herbivore) {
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
            const double local_pressure =
                ComputeLocalNichePressure(registry, creature_queries_, entity, transform.position, *ecology_traits);
            const double local_competition_multiplier = competition_multiplier(local_pressure, competition_alpha);
            const double search_radius = intent.reach + 2.0;
            const auto* source_stable = registry.try_get<EntityStableIdComponent>(entity);
            const EntityStableId source_id = source_stable != nullptr ? source_stable->id
                : static_cast<EntityStableId>(entt::to_integral(entity));
            plant_candidates.clear();
            plant_index->for_each_entity_in_radius(
                registry,
                transform.position,
                search_radius,
                [&](entt::entity plant_entity, double distance_sq) {
                    ++plant_candidates_seen;
                    const auto* plant = registry.try_get<PlantComponent>(plant_entity);
                    if (plant == nullptr || !plant->alive || plant->energy <= 1e-9 ||
                        !registry.all_of<TransformComponent>(plant_entity)) {
                        return;
                    }
                    const auto* stable = registry.try_get<EntityStableIdComponent>(plant_entity);
                    const double reach_limit = intent.reach + plant->radius;
                    if (distance_sq > reach_limit * reach_limit) {
                        return;
                    }
                    ++plant_candidates_in_reach;
                    plant_candidates.push_back(PlantFeedCandidate{
                        .plant = plant_entity,
                        .stable_id = stable != nullptr
                            ? stable->id : static_cast<EntityStableId>(entt::to_integral(plant_entity)),
                        .species_id = plant->species_id,
                        .distance_sq = distance_sq,
                        .energy = plant->energy,
                    });
                });
            sort_candidates_deterministic(plant_candidates);
            double planned_remaining_capacity = remaining_capacity;
            double planned_remaining_transfer = remaining_transfer;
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
                // Fruit is eaten first, as fruit; otherwise the plant's own tissue.
                const PlantTraitsComponent* own = plant_traits_storage.contains(candidate.plant)
                                                      ? &plant_traits_storage.get(candidate.plant)
                                                      : nullptr;
                const bool fruit_bite = own != nullptr && own->fruit_energy > 1e-9;
                const double available =
                    fruit_bite ? std::min(candidate.energy, own->fruit_energy) : candidate.energy;
                const double transferable =
                    std::min({planned_remaining_transfer, planned_remaining_capacity, available});
                if (transferable <= 0.0) {
                    continue;
                }
                PlantSpeciesTraits feeding_traits =
                    own == nullptr ? species.traits : (fruit_bite ? fruit_traits(own->ecology) : own->ecology);
                if (!enable_plant_defense_costs) {
                    feeding_traits = without_plant_defences(feeding_traits);
                }
                const double effective_feeding_rate = intent.rate * local_competition_multiplier;
                FeedingCompatibility feeding = compute_v2_trait_mediated_feeding(
                    *ecology_traits, feeding_traits, available, effective_feeding_rate, dt);
                limit_v2_feeding_transfer(feeding, transferable);
                const double requested_transfer = std::min(available, feeding.base_transfer);
                const double planned_capacity_use = requested_transfer;
                if (requested_transfer <= 0.0 && planned_capacity_use <= 0.0) {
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
                planned_remaining_capacity =
                    std::max(0.0, planned_remaining_capacity - planned_capacity_use);
            }
            continue;
        }

        if (diet.type != DietType::Carnivore || creature_index == nullptr) {
            continue;
        }

        const FeedingScopedTime pursuit_time{carnivore_pursuit_ms, telemetry_emit_ms};

        if (optical_stock != nullptr) {
            const auto* health = registry.try_get<HealthComponent>(entity);
            if (!wants_attack || combat == nullptr || combat->attack_timer > 0.0 ||
                !optical_stock->contains(entity) || metabolism.energy <= 0.0 ||
                (health != nullptr && health->health <= 0.0)) {
                continue;
            }
            auto& mouth = optical_stock->get(entity);
            const double reach = optical_body_radius(registry, entity);
            entt::entity contacted = entt::null;
            double nearest = std::numeric_limits<double>::infinity();
            creature_queries_.for_each(transform.position, entity, reach + 2.0,
                [&](std::size_t, entt::entity other, double distance_sq) {
                    const auto* health = registry.try_get<HealthComponent>(other);
                    if (!optical_stock->contains(other) || health == nullptr || health->health <= 0.0 ||
                        registry.get<MetabolismComponent>(other).energy <= 0.0) return;
                    const double touch = reach + optical_body_radius(registry, other);
                    if (distance_sq > touch * touch || distance_sq > nearest ||
                        (distance_sq == nearest && entt::to_integral(other) >= entt::to_integral(contacted))) return;
                    const auto& target = registry.get<TransformComponent>(other);
                    if (!optical_contact_visible(world.terrain(), transform.position, target.position)) return;
                    contacted = other;
                    nearest = distance_sq;
                });
            if (contacted == entt::null) continue;
            auto& target = optical_stock->get(contacted);
            const auto tick = context.tick_count();
            const auto features = oral_features(expose_oral_contact(mouth.genome, target.genome,
                optical_tickets(mouth.ticket_seed, tick, kMaxOpticalRays), world.biome_map(),
                transform.position, registry.get<TransformComponent>(contacted).position,
                optical_body_radius(registry, contacted)));
            if (mouth.mouth.drive(features, tick) < 0) continue;

            double intake = 0.0;
            double handling = 0.0;
            if (target.gland_charge > 0) {
                handling = 8.0 * kOralEnergyQuantum;
                if (metabolism.energy < handling) continue;
                --target.gland_charge;
                metabolism.energy -= handling;
                predation_storage_delta -= handling + kOralEnergyQuantum;
            } else {
                auto& prey_energy = registry.get<MetabolismComponent>(contacted);
                auto* tissue = registry.try_get<BodyBiomassComponent>(contacted);
                const double available = tissue != nullptr ? tissue->tissue_kg * kTissueEnergyPerKg
                                                          : prey_energy.energy;
                intake = std::min({6.0 * kOralEnergyQuantum, remaining_capacity, available});
                if (intake <= 0.0) continue;
                metabolism.energy += intake;
                if (tissue != nullptr) {
                    const double before = tissue->tissue_kg;
                    tissue->tissue_kg = std::max(0.0, before - intake / kTissueEnergyPerKg);
                    predation_storage_delta += intake + (tissue->tissue_kg - before) * kTissueEnergyPerKg;
                    if (tissue->tissue_kg <= 0.0) {
                        registry.get<HealthComponent>(contacted).health = 0.0;
                        to_destroy.push_back(contacted);
                    }
                } else {
                    prey_energy.energy -= intake;
                }
                ++fed_count;
                ObserveFeed(registry, entity, contacted, tick);
                (void)registry.get_or_emplace<FeedingExperienceComponent>(entity).record_ingested_energy(
                    intake, kSuccessfulFeedEnergyQuantum, tick, EatSourceFor(registry, context.decisions(), entity));
                if (stats != nullptr) stats->energy_transferred_last_tick += intake;
            }
            mouth.mouth.record(features, static_cast<int>(std::lround((intake - handling) / kOralEnergyQuantum)), tick);
            if (auto* observation = registry.try_get<ActionObservationComponent>(entity)) {
                observation->last_attack_tick = tick;
                observation->last_attack_target = StableIdOf(registry, contacted);
            }
            combat->attack_timer = dt;
            continue;
        }

        if (combat == nullptr || pursuit == nullptr) {
            continue;
        }

        const double engage_distance =
            std::max(0.1, pursuit->engage_distance * std::clamp(tuning_.engage_distance_scale, 0.05, 4.0));
        const double engage_distance_sq = engage_distance * engage_distance;

        bool has_target = false;
        if (tuning_.ray_prey_sense) {
            // The target is the herbivore this predator's own rays see; out of sight, the chase ends.
            const PerceptionSnapshot* sight_snap = context.perception().try_get(entity);
            const entt::entity seen = sight_snap != nullptr ? sight_snap->sight.prey : entt::null;
            if (seen == entt::null ||
                !is_valid_prey(registry, entity, seen, tuning_.carnivores_are_prey, tuning_.juveniles_are_prey) ||
                registry.get<MetabolismComponent>(seen).energy <= 0.0) {
                disengage_carnivore();
                continue;
            }
            if (pursuit->target_entity != seen) {
                pursuit->target_entity = seen;
                pursuit->pursuit_time = 0.0;
            }
            combat->target = seen;
            has_target = true;
        } else {
            has_target = is_valid_prey(registry, entity, pursuit->target_entity,
                                       tuning_.carnivores_are_prey, tuning_.juveniles_are_prey);
        }
        if (has_target && !tuning_.ray_prey_sense) {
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
                    if (!is_valid_prey(registry, entity, prey_entity, tuning_.carnivores_are_prey,
                                       tuning_.juveniles_are_prey)) {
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
        if (!tuning_.ray_prey_sense &&
            pursuit->pursuit_time > pursuit->max_pursuit_time * pursuit_timeout_scale) {
            disengage_carnivore();
            continue;
        }

        const entt::entity prey = pursuit->target_entity;
        auto& prey_transform = registry.get<TransformComponent>(prey);
        auto& prey_metabolism = registry.get<MetabolismComponent>(prey);
        auto& prey_health = registry.get<HealthComponent>(prey);

        const Vec3 threat_dir = safe_direction(prey_transform.position, transform.position);
        if (!tuning_.ray_prey_sense) context.commands().queue_registry_mutation(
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
        auto* hunter_ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity);
        if (hunter_ledger != nullptr) {
            hunter_ledger->hunt_target_time += dt;
            if (in_attack_range) {
                hunter_ledger->hunt_reach_time += dt;
                if (wants_attack) hunter_ledger->hunt_intent_in_reach_time += dt;
            }
        }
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
            ++prey_ledger->hits_taken;
        }
        if (hunter_ledger != nullptr) ++hunter_ledger->hunt_hits;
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
        // With carcasses the kill pays nothing now: the prey's energy becomes its carcass at
        // settlement, and the predator eats from it at its feeding rate (CarcassSystem).
        const bool carcasses = registry.ctx().contains<CarcassField*>();
        const double transferable = carcasses ? 0.0 : std::min(remaining_capacity, harvestable);
        if (hunter_ledger != nullptr) {
            ++hunter_ledger->hunt_kills;
            hunter_ledger->kill_energy_offered += harvestable;
            hunter_ledger->kill_energy_retained += std::max(0.0, transferable);
        }
        if (transferable > 0.0) {
            const double predator_energy_before = metabolism.energy;
            const double prey_stored_before = prey_metabolism.energy;
            metabolism.energy += transferable;
            if (const auto* disease = registry.ctx().find<DiseaseConfig>();
                disease != nullptr && disease->enabled) {
                if (const auto* infection = registry.try_get<InfectionComponent>(prey)) {
                    const auto event_seed = mix_seed(
                        mix_seed(disease->seed ^ context.tick_count() ^ 0x505245444154494FULL) ^
                        mix_seed(StableIdOf(registry, prey)) ^ StableIdOf(registry, entity));
                    (void)expose_to_pathogen(registry, entity, infection->strain,
                                       infection->load * disease->predation_exposure,
                                       event_seed);
                }
            }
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
            if (const auto* scent = registry.ctx().find<ScentFieldsView>()) {
                auto& intake = registry.get_or_emplace<MeatIntakeComponent>(entity);
                intake.recent_eu = recent_meat_eu(intake, context.tick_count(), context.fixed_dt(),
                                                  scent->config->meat_memory_s) +
                                   transferable;
                intake.tick_written = context.tick_count();
            }
            if (auto* predator_ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
                predator_ledger->prey_energy_gained += transferable;
                ++predator_ledger->feeding_events;
            }
            // Meals count by energy, as for plants, so a predator's rare large
            // meals satisfy the same feeding-experience gate as frequent grazing.
            auto& predator_experience =
                registry.get_or_emplace<FeedingExperienceComponent>(entity);
            (void)predator_experience.record_ingested_energy(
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
                 carnivore_pursuit_ms + telemetry_emit_ms);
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
            !plant->alive || plant->energy <= 1e-9 || digestion == nullptr) {
            continue;
        }

        PlantTraitsComponent* own = plant_traits_storage.contains(queued_claim.claim.target)
                                        ? &plant_traits_storage.get(queued_claim.claim.target)
                                        : nullptr;
        const bool fruit_bite = own != nullptr && own->fruit_energy > 1e-9;
        const double available = fruit_bite ? std::min(plant->energy, own->fruit_energy) : plant->energy;
        const double remaining_capacity =
            std::max(0.0, digestion->capacity - digestion->total_substrate());
        const double transferable = std::min({queued_claim.requested_transfer, remaining_capacity, available});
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
        const PlantSpeciesTraits bite_traits =
            own == nullptr ? species.traits : (fruit_bite ? fruit_traits(own->ecology) : own->ecology);
        PlantSpeciesTraits feeding_traits = bite_traits;
        if (!enable_plant_defense_costs) {
            feeding_traits = without_plant_defences(feeding_traits);
        }
        const double effective_feeding_rate =
            queued_claim.intent_rate * queued_claim.local_competition_multiplier;
        FeedingCompatibility feeding = compute_v2_trait_mediated_feeding(
            *ecology_traits, feeding_traits, available, effective_feeding_rate, dt);
        limit_v2_feeding_transfer(feeding, transferable);

        const double applied_transfer = std::min(available, feeding.base_transfer);
        if (applied_transfer <= 0.0) {
            continue;
        }

        const double actor_energy_before = metabolism->energy;
        const double target_energy_before = plant->energy;
        const double target_nitrogen_before = plant->nitrogen;
        const double gut_energy_before =
            digestion != nullptr ? digestion->total_substrate() : 0.0;
        double net_gain = 0.0;
        {
            const std::size_t species_lane =
                plant->species_id < digestion->substrate_by_plant_species.size()
                    ? static_cast<std::size_t>(plant->species_id)
                    : 0U;
            const double harvested_nitrogen = target_energy_before > 0.0
                                                  ? std::min(
                                                        target_nitrogen_before,
                                                        target_nitrogen_before *
                                                            applied_transfer /
                                                            target_energy_before)
                                                  : 0.0;
            // Seeds in eaten fruit: a share of the bite that may survive the gut and travel
            // with the eater (SeedDispersalSystem). Legacy: surviving seed energy and N leave
            // every ledger stock here and re-enter only if the seed germinates. EVOL_FLORA_V2:
            // the packet is a gut-seed stock from ingestion to germination or decay.
            double seed_energy = 0.0;
            double seed_nitrogen = 0.0;
            if (fruit_bite && plant_evolution.enabled && genome_storage.contains(queued_claim.claim.target)) {
                const PlantGenome& parent = genome_storage.get(queued_claim.claim.target);
                const std::uint64_t event = mix_seed(context.tick_count() ^
                    (static_cast<std::uint64_t>(entt::to_integral(queued_claim.claim.source)) << 20U) ^
                    (static_cast<std::uint64_t>(entt::to_integral(queued_claim.claim.target)) << 40U));
                const double survival = plant_evolution.gut_survival_base +
                                        (1.0 - plant_evolution.gut_survival_base) * parent.seed_coat;
                auto& gut_seeds = registry.get_or_emplace<GutSeedComponent>(queued_claim.claim.source);
                if (unit_from_seed(event) < survival && gut_seeds.count < GutSeedComponent::kCapacity) {
                    seed_energy = applied_transfer * plant_evolution.fruit_seed_energy_share;
                    seed_nitrogen = harvested_nitrogen * plant_evolution.fruit_seed_energy_share;
                    gut_seeds.packets[gut_seeds.count++] = GutSeedPacket{
                        .genome = mutate_plant_genome(parent, plant_evolution, event),
                        .energy = seed_energy,
                        .nitrogen = seed_nitrogen,
                        .release_tick = context.tick_count() + static_cast<std::uint64_t>(
                            plant_evolution.gut_transit_s * (1.0 + parent.seed_coat) / std::max(1e-6, dt)),
                        .species_id = plant->species_id,
                    };
                    seed_dispersal_energy += seed_energy;
                    seed_dispersal_nitrogen += seed_nitrogen;
                    if (auto* stats = context.world().environment_stats()) {
                        ++stats->demography.gut_seeds_carried;
                    }
                }
            }
            // Each gut lane keeps the energy-weighted assimilation efficiency of what it holds,
            // since plants of one growth form now differ (unchanged when it matches).
            const double ingested = applied_transfer - seed_energy;
            const double efficiency = compute_v2_assimilation_efficiency(*ecology_traits, feeding_traits);
            double& lane_efficiency = digestion->efficiency_by_plant_species[species_lane];
            const double lane_before = digestion->substrate_by_plant_species[species_lane];
            if (lane_before <= 0.0 || lane_efficiency <= 0.0) {
                lane_efficiency = efficiency;
            } else if (lane_efficiency != efficiency && ingested > 0.0) {
                lane_efficiency = (lane_efficiency * lane_before + efficiency * ingested) / (lane_before + ingested);
            }
            // applied_transfer was already bounded by remaining gut capacity.
            digestion->substrate_by_plant_species[species_lane] += ingested;
            digestion->nitrogen_by_plant_species[species_lane] +=
                harvested_nitrogen - seed_nitrogen;
            plant->nitrogen = std::max(
                0.0, plant->nitrogen - harvested_nitrogen);

            const double handling_debit =
                std::min(std::max(0.0, metabolism->energy),
                         std::max(0.0, feeding.handling_cost));
            metabolism->energy -= handling_debit;
            net_gain = std::max(0.0, feeding.gross_gain - handling_debit);
        }
        plant->energy -= applied_transfer;
        if (fruit_bite) {
            own->fruit_energy = std::max(0.0, own->fruit_energy - applied_transfer);
        }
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
                                       plant->species_id,
                                       bite_traits,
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
                ledger->gross_resource_energy[bucket] += applied_transfer;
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
        successful_feed = feeding_experience.record_ingested_energy(
                              applied_transfer,
                              kSuccessfulFeedEnergyQuantum,
                              context.tick_count(),
                              eat_source) > 0;
        if (successful_feed && optical_stock != nullptr && optical_stock->contains(queued_claim.claim.source)) {
            auto& optics = optical_stock->get(queued_claim.claim.source);
            if (optics.gland_charge < optics.genome.gland_capacity && metabolism->energy > kOralEnergyQuantum) {
                metabolism->energy -= kOralEnergyQuantum;
                ++optics.gland_charge;
            }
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
        EnergyFlowKind::HerbivoryConversion, herbivory_storage_delta + seed_dispersal_energy);
    const bool gut_seeds_on_ledger = world.evolution_tuning() != nullptr &&
        (world.evolution_tuning()->flora_v2 || world.evolution_tuning()->flora_v3);
    if (seed_dispersal_energy > 0.0 && !gut_seeds_on_ledger) {
        // Seeds carried off in guts are outside every stock until they germinate.
        world.energy_economy().record_storage_effect(EnergyFlowKind::PlantSeedingAdjustment,
                                                     -seed_dispersal_energy);
        world.energy_economy().record_nitrogen_export(seed_dispersal_nitrogen);
    }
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

    diagnostics::LogFeedingDebug(diagnostics::FeedingDebugSample{
        .sim_time = context.simulation_time(),
        .actor_count = actor_count,
        .herbivore_actor_count = herbivore_actor_count,
        .carnivore_actor_count = carnivore_actor_count,
        .non_finite_position_count = non_finite_position_count,
        .hungry_count = hungry_count,
        .fed_count = fed_count,
        .transferred = (stats != nullptr) ? stats->energy_transferred_last_tick : 0.0,
        .plant_candidates_seen = plant_candidates_seen,
        .plant_candidates_in_reach = plant_candidates_in_reach,
        .herbivore_nearest_plant_sum = herbivore_nearest_plant_sum,
        .herbivore_nearest_plant_samples = herbivore_nearest_plant_samples,
        .herbivore_nearest_plant_miss = herbivore_nearest_plant_miss,
        .herbivore_min_x = herbivore_min_x,
        .herbivore_max_x = herbivore_max_x,
        .herbivore_min_z = herbivore_min_z,
        .herbivore_max_z = herbivore_max_z,
        .has_plant_index = plant_index != nullptr,
        .has_creature_index = creature_index != nullptr,
    });
}

}  // namespace evolution::sim
