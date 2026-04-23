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
                                       PopulationConfig population_config = {}) noexcept;

    void tick(SimulationContext& context) override;

    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "derived_state_refresh";

    Mode mode_{Mode::SpatialOnly};
    PopulationConfig population_config_{};
};

}  // namespace evolution::sim
