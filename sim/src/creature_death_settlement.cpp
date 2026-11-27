#include "evolution/sim/creature_death_settlement.h"
#include "evolution/sim/flora_v2_system.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/optics.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"

#include <algorithm>
#include <numeric>

#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

/// Empties a dead carrier's gut seed packets. Native V2/V3 packets are deposited at the body; the
/// owner ignores a stale or replayed handle.
struct GutSeedRemains {
    double energy{0.0};
    double nitrogen{0.0};
};
[[nodiscard]] GutSeedRemains release_gut_seeds(entt::registry& registry, entt::entity entity,
                                               const SimulationWorld& world) noexcept {
    GutSeedRemains remains{};
    const auto* tuning = world.evolution_tuning();
    auto* gut = registry.try_get<GutSeedComponent>(entity);
    if (tuning == nullptr || !(tuning->flora_v2 || tuning->flora_v3) || gut == nullptr) return remains;
    for (std::uint8_t i = 0; i < gut->count; ++i) {
        if (const auto id = gut->packets[i].flora_packet_id; id != 0) {
            const auto& pos = registry.get<TransformComponent>(entity).position;
            if (const auto* v3 = registry.ctx().find<FloraV3View>(); v3 != nullptr && v3->world != nullptr) {
                (void)v3->world->drop_packet(id, v3->world->cell_at(pos.x, pos.z));
            } else if (const auto* v2 = registry.ctx().find<FloraV2View>(); v2 != nullptr && v2->world != nullptr) {
                v2->world->drop_packet(id, v2->world->cell_at(pos.x, pos.z));
            }
            continue;
        }
        remains.energy += gut->packets[i].energy;
        remains.nitrogen += gut->packets[i].nitrogen;
    }
    gut->count = 0;
    return remains;
}

[[nodiscard]] double residual_stored_energy(const entt::registry& registry,
                                            entt::entity entity) noexcept {
    const auto* metabolism = registry.try_get<MetabolismComponent>(entity);
    const auto* digestion = registry.try_get<DigestionComponent>(entity);
    const auto* body = registry.try_get<BodyBiomassComponent>(entity);
    const auto* optics = registry.try_get<RawOpticsComponent>(entity);
    return std::max(0.0, metabolism != nullptr ? metabolism->energy : 0.0) +
           std::max(0.0,
                    digestion != nullptr ? digestion->total_substrate() : 0.0) +
           (body != nullptr ? kTissueEnergyPerKg * body->tissue_kg : 0.0) +
           (optics != nullptr ? kOralEnergyQuantum * optics->gland_charge : 0.0);
}

void emit_death_telemetry(entt::registry& registry,
                          entt::entity entity,
                          DeathCause cause,
                          double sim_time,
                          TelemetrySystem& telemetry,
                          const SpeciesIndexSystem* species_index) {
    DeathEventData death;
    death.entity_id = static_cast<std::uint32_t>(entt::to_integral(entity));
    death.cause = cause;
    if (const auto* metabolism = registry.try_get<MetabolismComponent>(entity)) {
        death.energy = metabolism->energy;
        death.max_energy = metabolism->max_energy;
        death.age = metabolism->age;
    }
    if (const auto* genome = registry.try_get<GenomeHandleComponent>(entity)) {
        death.genome_id = genome->id;
        if (species_index != nullptr) {
            death.species_id = species_index->get_species(genome->id);
        }
    }
    if (const auto* transform = registry.try_get<TransformComponent>(entity)) {
        death.x = static_cast<float>(transform->position.x);
        death.z = static_cast<float>(transform->position.z);
    }
    if (const auto* fitness = registry.try_get<FitnessComponent>(entity)) {
        death.offspring_count = fitness->offspring_count;
    }
    if (const auto* lineage = registry.try_get<LineageComponent>(entity)) {
        death.lineage_id = lineage->lineage_id;
        death.founder_lineage = lineage->founder_lineage;
        death.generation = lineage->generation;
    }
    if (const auto* diet = registry.try_get<DietComponent>(entity)) {
        death.diet = static_cast<std::uint8_t>(diet->type);
    }
    if (const auto* lifecycle = registry.try_get<LifecycleComponent>(entity)) {
        death.life_stage = lifecycle->stage_index;
        death.reproduction_allowed = lifecycle->reproduction_allowed;
    }
    if (const auto* experience =
            registry.try_get<FeedingExperienceComponent>(entity)) {
        death.successful_feeds = experience->successful_feeds;
        death.brain_attributed_successful_feeds =
            experience->brain_attributed_successful_feeds;
    }
    if (const auto* ledger =
            registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
        death.net_resource_energy = std::accumulate(
            ledger->net_resource_energy.begin(),
            ledger->net_resource_energy.end(),
            ledger->prey_energy_gained);
        death.movement_cost = ledger->movement_cost;
    }
    telemetry.emit_death(sim_time, death);

    auto* life_history = registry.try_get<PatchLifeHistoryComponent>(entity);
    const auto* lineage = registry.try_get<LineageComponent>(entity);
    if (life_history == nullptr || lineage == nullptr || lineage->generation == 0 ||
        life_history->first_feed_recorded ||
        life_history->death_before_feed_recorded) {
        return;
    }

    life_history->death_before_feed_recorded = true;
    OffspringFirstFeedEventData first_feed;
    first_feed.entity_id = death.entity_id;
    first_feed.genome_id = death.genome_id;
    first_feed.species_id = death.species_id;
    first_feed.lineage_id = lineage->lineage_id;
    first_feed.founder_lineage = lineage->founder_lineage;
    first_feed.generation = lineage->generation;
    first_feed.ticks_to_first_feed =
        sim_time >= lineage->birth_time
            ? (sim_time - lineage->birth_time) / (1.0 / 60.0)
            : 0.0;
    first_feed.birth_patch_id = life_history->birth_patch_id;
    first_feed.eat_source = static_cast<std::uint8_t>(ActionSource::None);
    first_feed.death_before_feed = true;
    first_feed.death_cause = cause;
    telemetry.emit_offspring_first_feed(sim_time, first_feed);
}

void settle_creature_death(entt::registry& registry,
                           entt::entity entity,
                           DeathCause cause,
                           CreatureDeathDisposition disposition,
                           std::uint64_t tick,
                           double sim_time,
                           SimulationWorld& world) {
    const GutSeedRemains seeds = release_gut_seeds(registry, entity, world);
    const double residual_energy = residual_stored_energy(registry, entity) + seeds.energy;
    auto* digestion = registry.try_get<DigestionComponent>(entity);
    const double gut_nitrogen = std::max(0.0, digestion != nullptr ? digestion->total_nitrogen() : 0.0) +
                                seeds.nitrogen;
    // With carcasses, the stored energy stays in the world where the body fell (it moves from
    // the creature stock to the carcass stock, so nothing is booked); otherwise it leaves.
    auto* const* carcasses = registry.ctx().find<CarcassField*>();
    const auto* body_position = registry.try_get<TransformComponent>(entity);
    auto* body_v2 = registry.try_get<BiomechanicsV2>(entity);
    const bool v2_corpse = body_v2 != nullptr && carcasses != nullptr &&
        disposition == CreatureDeathDisposition::BiologicalCorpse && body_position != nullptr;
    if (body_v2 != nullptr && carcasses != nullptr) {
        (*carcasses)->add_v2(body_position != nullptr ? body_position->position : Vec3{}, *body_v2, tick,
                           gut_nitrogen, !v2_corpse);
        if (!v2_corpse) {
            const auto tissue = (body_v2->budget.grams + body_v2->budget.brood_g) * biomechanics_v2::tissue_energy;
            world.energy_economy().record_storage_effect(EnergyFlowKind::DeathExport,
                -residual_energy - biomechanics_v2::energy_units(tissue));
        } else if (seeds.energy > 0.0) {
            // The V2 tissue pool only stores body energy. Settle gut seed energy separately.
            world.energy_economy().record_storage_effect(EnergyFlowKind::DeathExport, -seeds.energy);
        }
    } else if (carcasses != nullptr && disposition == CreatureDeathDisposition::BiologicalCorpse &&
        body_position != nullptr) {
        (*carcasses)->add(body_position->position, residual_energy, tick);
    } else {
        world.energy_economy().record_storage_effect(EnergyFlowKind::DeathExport, -residual_energy);
    }

    const bool biological =
        disposition == CreatureDeathDisposition::BiologicalCorpse;
    const auto* transform = registry.try_get<TransformComponent>(entity);
    {
        DeathObservation death{.tick = tick, .cause = cause};
        if (const auto* stable = registry.try_get<EntityStableIdComponent>(entity)) death.id = stable->id;
        if (const auto* diet = registry.try_get<DietComponent>(entity)) death.diet = diet->type;
        if (transform != nullptr) death.position = transform->position;
        if (const auto* body = registry.try_get<MorphologyComponent>(entity)) {
            death.body_length = static_cast<float>(body->length);
        }
        world.death_observations().record(death);
    }
    double returned_nitrogen = 0.0;
    double exported_nitrogen = 0.0;
    double flora_nitrogen = 0.0;
    if (!v2_corpse && (digestion != nullptr || seeds.nitrogen > 0.0)) {
        if (biological && transform != nullptr &&
            return_nitrogen_to_flora_v3(registry, transform->position.x, transform->position.z, gut_nitrogen)) {
            flora_nitrogen = gut_nitrogen;
        } else if (biological && transform != nullptr && world.soil_volume() != nullptr) {
            returned_nitrogen = world.soil_volume()->add_nitrogen_at(
                transform->position, gut_nitrogen);
        }
        exported_nitrogen = std::max(0.0, gut_nitrogen - returned_nitrogen);
    }
    if (digestion != nullptr) {
        for (double& amount : digestion->nitrogen_by_plant_species) {
            amount = 0.0;
        }
    }
    world.energy_economy().record_nutrient_return(returned_nitrogen);
    world.energy_economy().record_nitrogen_export(exported_nitrogen);
    if (biological && transform != nullptr) {
        if (auto* patch_grid = world.eco_patch_grid();
            patch_grid != nullptr && patch_grid->enabled()) {
            const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
            const auto* lineage = registry.try_get<LineageComponent>(entity);
            patch_grid->queue_impact(PatchImpact{
                .tick = tick,
                .patch_id = patch_grid->patch_at(transform->position),
                .kind = PatchImpactKind::CorpseNutrientPulse,
                .source_entity_id =
                    static_cast<std::uint64_t>(entt::to_integral(entity)),
                .source_stable_id =
                    stable != nullptr
                        ? stable->id
                        : static_cast<std::uint64_t>(entt::to_integral(entity)),
                .lineage_id = lineage != nullptr ? lineage->lineage_id : 0,
                .founder_lineage =
                    lineage != nullptr ? lineage->founder_lineage : 0,
                .generation = lineage != nullptr ? lineage->generation : 0,
                .amount_milli =
                    static_cast<std::int32_t>((returned_nitrogen + flora_nitrogen) * 1000.0),
                .energy_milli =
                    static_cast<std::int32_t>(residual_energy * 1000.0),
                .damage_milli = cause == DeathCause::PREDATION ? 1000 : 0,
            });
        }
        if (auto* ecological_memory = world.ecological_memory();
            ecological_memory != nullptr && ecological_memory->enabled()) {
            ecological_memory->deposit(EcologicalMemoryTrace::CorpseNutrients,
                                       transform->position,
                                       std::max(0.2, residual_energy * 0.15));
        }
        if (auto* soil = world.soil_volume()) {
            soil->mark_soil_water_active_region(transform->position, 2);
        }
    }
    if (biological && cause == DeathCause::PREDATION && transform != nullptr) {
        if (auto* ecological_memory = world.ecological_memory();
            ecological_memory != nullptr && ecological_memory->enabled()) {
            ecological_memory->deposit(EcologicalMemoryTrace::Danger,
                                       transform->position,
                                       1.5);
        }
    }

    if (auto* lineage_registry = world.lineage_registry()) {
        const auto* lineage = registry.try_get<LineageComponent>(entity);
        const auto* ledger =
            registry.try_get<EcologicalFitnessLedgerComponent>(entity);
        if (lineage != nullptr && ledger != nullptr) {
            lineage_registry->record_death(lineage->lineage_id, *ledger);
        }
    }

    if (auto* telemetry = world.telemetry_system()) {
        emit_death_telemetry(registry,
                             entity,
                             cause,
                             sim_time,
                             *telemetry,
                             world.species_index_system());
    }
    if (auto* counters = world.population_event_counters()) {
        ++counters->deaths_total;
    }
}

}  // namespace

void defer_creature_death_settlement(SimulationContext& context,
                                     entt::entity entity,
                                     DeathCause cause,
                                     CreatureDeathDisposition disposition) {
    if (entity == entt::null) {
        return;
    }

    context.commands().queue_destroy(
        entity,
        [cause,
         disposition,
         tick = context.tick_count(),
         sim_time = context.simulation_time(),
         world = &context.world()](entt::registry& registry, entt::entity doomed) {
            settle_creature_death(registry,
                                  doomed,
                                  cause,
                                  disposition,
                                  tick,
                                  sim_time,
                                  *world);
        });
}

}  // namespace evolution::sim
