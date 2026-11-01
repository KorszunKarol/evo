#pragma once

#include <string_view>

#include "evolution/sim/components.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {



class EvolutionPressureSystem final : public ISystem {
public:
    explicit EvolutionPressureSystem(EcologicalSelectionConfig config = {});

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        const auto& [config] = *this;
        digest.add(config);
        return StateDigestCoverage::Covered;
    }
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }
    [[nodiscard]] const EcologicalSelectionConfig& config() const noexcept { return config_; }

private:
    static constexpr std::string_view name_ = "evolution_pressure";
    EcologicalSelectionConfig config_{};
};

}  // namespace evolution::sim
