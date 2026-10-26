#include "evolution/sim/energy_accounting_system.h"

#include "evolution/sim/energy_economy.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/simulation_world.h"

namespace evolution::sim {

void EnergyAccountingSystem::tick(SimulationContext& context) {
    auto& economy = context.world().energy_economy();
    if (!economy.auditing_enabled()) {
        return;
    }
    const EnergyStockSnapshot stocks = capture_legacy_energy_stocks(context.registry());
    const NitrogenStockSnapshot nitrogen = capture_nitrogen_stocks(
        context.registry(), context.world().soil_volume());
    if (pass_ == Pass::BeginTick) {
        if (auto* patch_grid = context.world().eco_patch_grid();
            patch_grid != nullptr) {
            patch_grid->begin_consumer_demand_window();
        }
        economy.begin_tick(context.tick_count(), stocks, nitrogen);
    } else {
        if (const auto* patch_grid = context.world().eco_patch_grid();
            patch_grid != nullptr) {
            economy.set_edible_biomass_local_demand_ratio(
                patch_grid->edible_biomass_local_demand_ratio(
                    context.registry()));
        }
        economy.finalize_tick(stocks, nitrogen);
    }
}

std::string_view EnergyAccountingSystem::name() const noexcept {
    return pass_ == Pass::BeginTick ? "energy_accounting_begin"
                                    : "energy_accounting_finalize";
}

}  // namespace evolution::sim
