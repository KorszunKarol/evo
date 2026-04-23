#include "evolution/sim/metabolism_system.h"

#include "evolution/sim/components.h"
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

    for (std::size_t i = 0; i < recycle_bin_.size(); ++i) {
        const auto entity = recycle_bin_[i];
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
