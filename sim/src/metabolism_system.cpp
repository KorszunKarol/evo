#include "evolution/sim/metabolism_system.h"

#include <algorithm>
#include <cmath>
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"

#include "evolution/sim/creature_death_settlement.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

MetabolismSystem::MetabolismSystem(bool destroy_on_zero) noexcept
    : destroy_on_zero_(destroy_on_zero) {}

void MetabolismSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    const double dt = context.fixed_dt();

    recycle_deaths_.clear();
    const auto* tuning = world.evolution_tuning();
    const bool repair_enabled = tuning != nullptr && tuning->repair_rate_per_min > 0.0;
    double metabolic_energy_delta = 0.0;

    auto view = registry.view<MetabolismComponent>();
    view.each([&](const entt::entity entity, MetabolismComponent& metabolism) {
        const double stored_before = metabolism.energy;
        if (auto* body = registry.try_get<BiomechanicsV2>(entity)) {
            namespace bio = biomechanics_v2;
            const auto available = std::clamp(bio::microjoules(metabolism.energy), bio::Count{0},
                bio::capacity(body->budget.grams, body->budget.allocation));
            body->heat_uJ += body->budget.charge_uJ - available;
            const auto basal = static_cast<bio::Count>(std::ceil(metabolism.basal_rate * dt * bio::uJ_per_energy_unit));
            const auto debit = std::min(available, basal);
            body->budget.charge_uJ = available - debit;
            body->heat_uJ += debit;
            if (auto* health = repair_enabled ? registry.try_get<HealthComponent>(entity) : nullptr;
                health != nullptr && health->health > 0.0 && body->wound_uJ > 0) {
                const auto repair = std::min({body->wound_uJ, body->budget.charge_uJ / 4,
                    bio::uj(health->regen_rate * health->max_health * dt)});
                apply_wound(*body, *health, -repair);
                body->budget.charge_uJ -= 4 * repair;
                body->heat_uJ += 4 * repair;
            }
            project_charge(*body, metabolism);
        } else if (dt > 0.0 && metabolism.basal_rate != 0.0) {
            metabolism.energy -= metabolism.basal_rate * dt;
        }
        // Repair: regain health at regen_rate, paid at the cost of building the body
        // (max energy per max health), from whatever energy the animal has.
        if (auto* health = repair_enabled ? registry.try_get<HealthComponent>(entity) : nullptr;
            !registry.all_of<BiomechanicsV2>(entity) && dt > 0.0 && health != nullptr && health->regen_rate > 0.0 &&
            health->health > 0.0 && health->health < health->max_health && metabolism.energy > 0.0) {
            const double cost_per_health =
                std::max(1e-6, metabolism.max_energy) / std::max(1e-6, health->max_health);
            const double repair = std::min({health->regen_rate * dt,
                                            health->max_health - health->health,
                                            metabolism.energy / cost_per_health});
            health->health += repair;
            metabolism.energy -= repair * cost_per_health;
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
