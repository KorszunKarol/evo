#pragma once

#include <string_view>

#include "evolution/sim/scenario.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class SoilWaterSystem final : public ISystem {
public:
    explicit SoilWaterSystem(PlantWaterEcologyConfig config) noexcept : config_(config) {}

    void tick(SimulationContext& context) override;
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "soil_water";
    PlantWaterEcologyConfig config_{};
    std::uint64_t tick_index_{0};
};

class HydrationSystem final : public ISystem {
public:
    explicit HydrationSystem(CreatureHydrationConfig config) noexcept : config_(config) {}

    void tick(SimulationContext& context) override;
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "hydration";
    CreatureHydrationConfig config_{};
};

}  // namespace evolution::sim
