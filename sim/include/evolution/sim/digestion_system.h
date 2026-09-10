#pragma once

#include <string_view>

#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class DigestionSystem final : public ISystem {
public:
    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;
    [[nodiscard]] std::string_view name() const noexcept override {
        return "digestion";
    }
};

}  // namespace evolution::sim
