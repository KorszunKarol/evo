#pragma once

#include <string_view>

#include "evolution/sim/components.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

[[nodiscard]] EcologicalSelectionConfig resolve_ecological_selection_config_from_env(
    EcologicalSelectionConfig config = {});

[[nodiscard]] double apply_selection_bias(double probability, double bias) noexcept;
[[nodiscard]] double clamp_selection_ratio(double base_probability,
                                           double biased_probability,
                                           double min_multiplier,
                                           double max_multiplier) noexcept;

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
