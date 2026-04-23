#pragma once

#include <array>
#include <string_view>
#include <vector>

#include "evolution/sim/scheduler.h"
#include "evolution/sim/math_types.h"

namespace evolution::sim {

class VisionSystem final : public ISystem {
public:
    VisionSystem() = default;

    void tick(SimulationContext& context) override;

    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "vision";
    // Reusable scratch buffer to avoid per-entity heap allocation.
    std::vector<Vec3> ray_dirs_scratch_{};
};

}  // namespace evolution::sim
