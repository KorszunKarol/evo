#pragma once

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/environment/compaction_grid.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class SimulationContext;

/// Compacts the ground after physics: each walker whose step this tick began and ended on dry
/// ground loads the cells it crossed with its mass in reference bodies, in ascending stable id.
/// Owns the grid and publishes it in registry.ctx(); the motor (gait cost) and vision (low cover)
/// only read it, at the last committed tick.
class GameTrailSystem final : public ISystem {
public:
    GameTrailSystem(const CompactionConfig& config, double world_width_m, double world_depth_m, double fixed_dt);

    void tick(SimulationContext& context) override;
    /// Publishes the read-only view in registry.ctx(); call at setup, before any system runs.
    void publish(entt::registry& registry) const;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;
    [[nodiscard]] std::string_view name() const noexcept override { return "game_trails"; }

    [[nodiscard]] const CompactionGrid& grid() const noexcept { return grid_; }

private:
    /// A walker's position after a tick and whether it stood on dry ground there.
    struct Footing {
        std::uint64_t id{0};
        Vec3 position{};
        bool on_ground{false};
    };

    CompactionGrid grid_;
    double fixed_dt_;
    /// Footings after the previous tick, ascending stable id.
    std::vector<Footing> previous_{};
    // Scratch rebuilt every tick.
    std::vector<Footing> current_{};
    std::vector<std::pair<std::uint64_t, entt::entity>> walkers_{};
};

}  // namespace evolution::sim
