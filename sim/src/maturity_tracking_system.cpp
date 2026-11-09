#include "evolution/sim/maturity_tracking_system.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"

#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

void credit_parent(entt::registry& registry, entt::entity parent, LineageId expected_lineage,
                   LineageRegistry* lineage_registry) {
    if (parent == entt::null || !registry.valid(parent)) {
        return;
    }
    const auto* lineage = registry.try_get<LineageComponent>(parent);
    auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(parent);
    if (lineage == nullptr || ledger == nullptr || lineage->lineage_id != expected_lineage) {
        return;
    }
    ++ledger->matured_offspring;
    if (lineage_registry != nullptr) {
        lineage_registry->record_offspring_survival(expected_lineage);
    }
}

}  // namespace

void MaturityTrackingSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    world.ensure_lineage_registry();
    auto* lineage_registry = world.lineage_registry();

    auto lineage_view = registry.view<GenomeHandleComponent, MetabolismComponent>();
    for (auto entity : lineage_view) {
        (void)registry.get_or_emplace<EcologicalFitnessLedgerComponent>(entity);
        if (registry.all_of<LineageComponent>(entity)) {
            continue;
        }
        const auto& genome = lineage_view.get<GenomeHandleComponent>(entity);
        const auto& metabolism = lineage_view.get<MetabolismComponent>(entity);
        const LineageId lineage_id =
            lineage_registry != nullptr ? lineage_registry->create_founder(genome.id) : genome.id;
        registry.emplace<LineageComponent>(
            entity,
            LineageComponent{.lineage_id = lineage_id,
                             .founder_lineage = lineage_id,
                             .genome_id = genome.id,
                             .founder_genome = genome.id,
                             .birth_time = context.simulation_time() - metabolism.age});
        if (lineage_registry != nullptr) {
            lineage_registry->record_birth(lineage_id);
        }
    }

    auto parentage_view = registry.view<ParentageComponent, MetabolismComponent>();
    TelemetrySystem* telemetry = world.telemetry_system();
    for (auto entity : parentage_view) {
        auto& parentage = parentage_view.get<ParentageComponent>(entity);
        const auto& metabolism = parentage_view.get<MetabolismComponent>(entity);
        if (parentage.survival_credit_applied || metabolism.age < kMaturityAgeSeconds) {
            continue;
        }
        credit_parent(registry, parentage.parent_a, parentage.parent_lineage_a, lineage_registry);
        credit_parent(registry, parentage.parent_b, parentage.parent_lineage_b, lineage_registry);
        const auto* lineage = registry.try_get<LineageComponent>(entity);
        if (lineage != nullptr && lineage_registry != nullptr) {
            lineage_registry->record_maturity(lineage->lineage_id);
        }
        if (auto* life_history = registry.try_get<PatchLifeHistoryComponent>(entity);
            life_history != nullptr && !life_history->survived_to_maturity) {
            life_history->survived_to_maturity = true;
            life_history->age_at_maturity = metabolism.age;
            life_history->energy_at_maturity = metabolism.energy;
            if (telemetry != nullptr) {
                const auto* genome = registry.try_get<GenomeHandleComponent>(entity);
                telemetry->emit_offspring_matured(
                    context.simulation_time(),
                    OffspringMaturedEventData{
                        .entity_id = static_cast<std::uint32_t>(entt::to_integral(entity)),
                        .genome_id = genome != nullptr ? genome->id : genetics::GenomeId{0},
                        .lineage_id = lineage != nullptr ? lineage->lineage_id : 0,
                        .founder_lineage = lineage != nullptr ? lineage->founder_lineage : 0,
                        .generation = lineage != nullptr ? lineage->generation : 0,
                        .birth_patch_id = life_history->birth_patch_id,
                        .birth_patch_stage = life_history->birth_patch_stage,
                        .birth_patch_food_density = life_history->birth_patch_food_density,
                        .birth_patch_grazing = life_history->birth_patch_grazing,
                        .birth_patch_danger = life_history->birth_patch_danger,
                        .offspring_investment_energy = life_history->offspring_investment_energy,
                        .age_at_maturity = life_history->age_at_maturity,
                        .energy_at_maturity = life_history->energy_at_maturity,
                    });
            }
        }
        parentage.survival_credit_applied = true;
    }
}

}  // namespace evolution::sim
