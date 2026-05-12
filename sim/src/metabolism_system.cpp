#include "evolution/sim/metabolism_system.h"

#include "evolution/sim/components.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

MetabolismSystem::MetabolismSystem(bool destroy_on_zero) noexcept
    : destroy_on_zero_(destroy_on_zero) {}

void MetabolismSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    const double dt = context.fixed_dt();

    recycle_bin_.clear();
    recycle_deaths_.clear();

    auto view = registry.view<MetabolismComponent>();
    view.each([&](const entt::entity entity, MetabolismComponent& metabolism) {
        if (dt > 0.0 && metabolism.basal_rate != 0.0) {
            metabolism.energy -= metabolism.basal_rate * dt;
        }

        metabolism.age += dt;

        if (metabolism.energy > metabolism.max_energy) {
            metabolism.energy = metabolism.max_energy;
        } else if (metabolism.energy < 0.0) {
            metabolism.energy = 0.0;
        }
        if (metabolism.energy <= 1e-6) {
            if (auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
                ledger->starvation_time += dt;
            }
        }

        if (destroy_on_zero_ && metabolism.energy <= 0.0) {
            recycle_bin_.push_back(entity);
            recycle_deaths_.push_back({entity, DeathCause::STARVATION});
        } else if (destroy_on_zero_ && metabolism.max_age > 0.0 && metabolism.age >= metabolism.max_age) {
            recycle_bin_.push_back(entity);
            recycle_deaths_.push_back({entity, DeathCause::OLD_AGE});
        }
    });

    if (!destroy_on_zero_) {
        return;
    }

    TelemetrySystem* telemetry = world.telemetry_system();
    const SpeciesIndexSystem* species_cluster = world.species_index_system();
    PopulationEventCounters* counters = world.population_event_counters();
    LineageRegistry* lineage_registry = world.lineage_registry();
    EcologicalMemoryField* ecological_memory = world.ecological_memory();
    EcoPatchGrid* patch_grid = world.eco_patch_grid();

    for (std::size_t i = 0; i < recycle_bin_.size(); ++i) {
        const auto entity = recycle_bin_[i];
        if (patch_grid != nullptr && patch_grid->enabled()) {
            if (const auto* transform = registry.try_get<TransformComponent>(entity)) {
                const auto* metabolism = registry.try_get<MetabolismComponent>(entity);
                const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
                const auto* lineage = registry.try_get<LineageComponent>(entity);
                patch_grid->queue_impact(PatchImpact{
                    .tick = context.tick_count(),
                    .patch_id = patch_grid->patch_at(transform->position),
                    .kind = PatchImpactKind::CorpseNutrientPulse,
                    .source_entity_id = static_cast<std::uint64_t>(entt::to_integral(entity)),
                    .source_stable_id = stable != nullptr ? stable->id
                                                          : static_cast<std::uint64_t>(entt::to_integral(entity)),
                    .lineage_id = lineage != nullptr ? lineage->lineage_id : 0,
                    .founder_lineage = lineage != nullptr ? lineage->founder_lineage : 0,
                    .generation = lineage != nullptr ? lineage->generation : 0,
                    .energy_milli = static_cast<std::int32_t>((metabolism != nullptr ? metabolism->energy : 0.0) * 1000.0),
                    .damage_milli = recycle_deaths_[i].cause == DeathCause::PREDATION ? 1000 : 0,
                });
            }
        }
        if (ecological_memory != nullptr && ecological_memory->enabled()) {
            if (const auto* transform = registry.try_get<TransformComponent>(entity)) {
                const auto* metabolism = registry.try_get<MetabolismComponent>(entity);
                const double energy = metabolism != nullptr ? metabolism->energy : 0.0;
                ecological_memory->deposit(EcologicalMemoryTrace::CorpseNutrients,
                                           transform->position,
                                           std::max(0.2, energy * 0.15));
                if (recycle_deaths_[i].cause == DeathCause::PREDATION) {
                    ecological_memory->deposit(EcologicalMemoryTrace::Danger, transform->position, 1.5);
                }
                if (auto* soil = world.soil_volume()) {
                    soil->mark_soil_water_active_region(transform->position, 2);
                }
            }
        }
        if (lineage_registry != nullptr) {
            if (const auto* lineage = registry.try_get<LineageComponent>(entity);
                lineage != nullptr) {
                if (const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
                    lineage_registry->record_death(lineage->lineage_id, *ledger);
                }
            }
        }
        context.commands().queue_destroy(
            entity,
            [cause = recycle_deaths_[i].cause,
             sim_time = context.simulation_time(),
             telemetry,
             species_cluster,
             counters](entt::registry& apply_registry, entt::entity doomed) {
                if (telemetry != nullptr) {
                    DeathEventData d;
                    d.entity_id = static_cast<std::uint32_t>(doomed);
                    d.cause = cause;
                    d.energy = apply_registry.try_get<MetabolismComponent>(doomed)
                                   ? apply_registry.get<MetabolismComponent>(doomed).energy
                                   : 0.0;
                    d.max_energy = apply_registry.try_get<MetabolismComponent>(doomed)
                                       ? apply_registry.get<MetabolismComponent>(doomed).max_energy
                                       : 0.0;
                    d.age = apply_registry.try_get<MetabolismComponent>(doomed)
                                ? apply_registry.get<MetabolismComponent>(doomed).age
                                : 0.0;

                    if (const auto* genome = apply_registry.try_get<GenomeHandleComponent>(doomed)) {
                        d.genome_id = genome->id;
                        if (species_cluster != nullptr) {
                            d.species_id = species_cluster->get_species(genome->id);
                        }
                    }
                    if (const auto* transform = apply_registry.try_get<TransformComponent>(doomed)) {
                        d.x = static_cast<float>(transform->position.x);
                        d.z = static_cast<float>(transform->position.z);
                    }
                    if (const auto* fitness = apply_registry.try_get<FitnessComponent>(doomed)) {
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
}

}  // namespace evolution::sim
