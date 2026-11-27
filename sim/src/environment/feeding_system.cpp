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
#include "evolution/sim/environment/ecology.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/hot/creature_frame_query.h"
#include "evolution/sim/hot/plant_frame_query.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

// FloraV3 mouth contact. Crown owners near the mouth come from the published shadow CSR of the
// 3x3 cells around it plus their home seats (trunks, fruit-only plants); fallen fruit lies in its
// landing cell. Horizontal reach meets the funded crown or the fallen fruit;
// vertical reach meets the lowest nonempty band, and ripe fruit independently.
// One lot is one nutrient-equivalent gram (4 C, 1 N, 1 W, 4 x 20 J).
bool browse_flora(SimulationContext& context, entt::entity entity, BiomechanicsV2* body) {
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
    if (auto* observation = registry.try_get<ActionObservationComponent>(entity); observation != nullptr && grams > 0) {
        observation->last_feed_tick = context.tick_count();
        observation->last_feed_target = request.plant_id;
    }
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

void feed_biomechanics(SimulationContext& context) {
    namespace bio = biomechanics_v2;
    auto& registry = context.registry();
    auto& world = context.world();
    auto* plants = world.plant_spatial_index();
    const bool flora_enabled = registry.ctx().contains<FloraV3View>();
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
                    if (auto* observation = registry.try_get<ActionObservationComponent>(entity)) {
                        observation->last_attack_tick = context.tick_count();
                        observation->last_attack_target = target_id;
                    }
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

void FeedingSystem::tick(SimulationContext& context) { feed_biomechanics(context); }

}  // namespace evolution::sim
