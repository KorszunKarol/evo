#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"

#include "evolution/sim/creature_death_settlement.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

MetabolismSystem::MetabolismSystem(bool destroy_on_zero) noexcept
    : destroy_on_zero_(destroy_on_zero) {}

void MetabolismSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    const double dt = context.fixed_dt();

    recycle_deaths_.clear();
    double metabolic_energy_delta = 0.0;

    auto view = registry.view<MetabolismComponent>();
    view.each([&](const entt::entity entity, MetabolismComponent& metabolism) {
        const double stored_before = metabolism.energy;
        if (dt > 0.0 && metabolism.basal_rate != 0.0) {
            metabolism.energy -= metabolism.basal_rate * dt;
        }

        if (const auto* lifecycle = registry.try_get<LifecycleComponent>(entity)) {
            metabolism.age = lifecycle->age;
        } else {
            metabolism.age += dt;
        }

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
            recycle_deaths_.push_back({entity, DeathCause::STARVATION});
        } else if (destroy_on_zero_ && metabolism.max_age > 0.0 && metabolism.age >= metabolism.max_age) {
            recycle_deaths_.push_back({entity, DeathCause::OLD_AGE});
        }
        metabolic_energy_delta += metabolism.energy - stored_before;
    });

    world.energy_economy().record_storage_effect(
        EnergyFlowKind::MetabolicDissipation, metabolic_energy_delta);

    if (!destroy_on_zero_) {
        return;
    }

    for (const PendingDeath& death : recycle_deaths_) {
        defer_creature_death_settlement(context, death.entity, death.cause);
    }
}

}  // namespace evolution::sim
