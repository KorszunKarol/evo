#pragma once

#include <string_view>

#include "evolution/sim/environment/environment.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

/// BiomechanicsV2 mouths: FloraV3 browse and fallen fruit, and strikes on other bodies. Carcass
/// eating is CarcassSystem's.
class FeedingSystem final : public ISystem {
public:
    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;

    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "feeding";
};

}  // namespace evolution::sim
