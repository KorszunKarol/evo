#pragma once

#include <string_view>

#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class EnergyAccountingSystem final : public ISystem {
public:
    enum class Pass : std::uint8_t {
        BeginTick,
        FinalizeTick,
    };

    explicit EnergyAccountingSystem(Pass pass) noexcept : pass_(pass) {}

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;
    [[nodiscard]] std::string_view name() const noexcept override;

private:
    double max_closure_error_{0.0};  ///< log only: worst per-tick energy audit gap so far
    Pass pass_{Pass::BeginTick};
};

}  // namespace evolution::sim
