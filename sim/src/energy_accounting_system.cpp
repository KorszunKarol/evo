#include "evolution/sim/energy_accounting_system.h"

#include <algorithm>
#include <cmath>

#include <spdlog/spdlog.h>

#include "evolution/sim/energy_economy.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

void EnergyAccountingSystem::tick(SimulationContext& context) {
    auto& economy = context.world().energy_economy();
    const EnergyStockSnapshot stocks = capture_legacy_energy_stocks(context.registry(), false);
    const NitrogenStockSnapshot nitrogen = capture_nitrogen_stocks(
        context.registry(), context.world().soil_volume(), false);
    if (pass_ == Pass::BeginTick) {
        economy.begin_tick(context.tick_count(), stocks, nitrogen);
    } else {
        economy.finalize_tick(stocks, nitrogen);
        if (const auto* frame = economy.frame()) {
            max_closure_error_ = std::max(max_closure_error_, std::abs(frame->closure_error));
        }
        if (context.tick_count() > 0 && context.tick_count() % 1800 == 0) {
            spdlog::info("[energy-audit t={:.1f}s] max_closure_error={:.3e}", context.simulation_time(),
                         max_closure_error_);
        }
    }
}

std::string_view EnergyAccountingSystem::name() const noexcept {
    return pass_ == Pass::BeginTick ? "energy_accounting_begin"
                                    : "energy_accounting_finalize";
}

}  // namespace evolution::sim
