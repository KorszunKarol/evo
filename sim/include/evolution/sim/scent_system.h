#pragma once

#include <string_view>

#include "evolution/sim/environment/scent_field.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class SimulationContext;
struct MeatIntakeComponent;

/// Read-only handle to the scent fields, in registry.ctx() while scent is on.
struct ScentFieldsView {
    const ScentTrailGrid* trail{nullptr};
    const ScentConfig* config{nullptr};
};

/// Lays body-odour trails after physics: each creature deposits along the segment it moved this
/// tick (from its velocity), split into plant and meat odour by its recent diet. Owns the trail
/// grid and publishes it in registry.ctx() for sensing and snapshots, which only read it.
class ScentSystem final : public ISystem {
public:
    ScentSystem(const ScentConfig& config, int trail_width, int trail_depth, double fixed_dt);

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;
    [[nodiscard]] std::string_view name() const noexcept override { return "scent"; }

    /// Meat share of body odour in [0, 1] from gut plant substrate and decayed meat intake.
    [[nodiscard]] static double meat_share(double plant_substrate_eu, double recent_meat_eu) noexcept;

private:
    ScentConfig config_;
    ScentTrailGrid trail_;
    bool published_{false};
    int trail_width_;
    int trail_depth_;
    double fixed_dt_;
};

/// Decayed meat-intake value at `tick`.
[[nodiscard]] double recent_meat_eu(const MeatIntakeComponent& intake, std::uint64_t tick,
                                    double fixed_dt, double memory_s) noexcept;

}  // namespace evolution::sim
