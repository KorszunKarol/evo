#pragma once

#include <cstdint>
#include <string_view>

#include "evolution/sim/population_monitor.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class DerivedStateRefreshSystem final : public ISystem {
public:
    enum class Mode : std::uint8_t {
        SpatialOnly,
        SpatialAndPopulation,
    };

    explicit DerivedStateRefreshSystem(Mode mode = Mode::SpatialOnly,
                                       PopulationConfig population_config = {},
                                       std::uint32_t vision_interval_ticks = 1,
                                       std::uint32_t brain_interval_ticks = 1) noexcept;

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        const auto& [mode, population, vision_interval, brain_interval] = *this;
        digest.fields(mode, population, vision_interval, brain_interval);
        return StateDigestCoverage::Covered;
    }

    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "derived_state_refresh";

    Mode mode_{Mode::SpatialOnly};
    PopulationConfig population_config_{};
    std::uint32_t vision_interval_ticks_{1};
    std::uint32_t brain_interval_ticks_{1};
};

}  // namespace evolution::sim
