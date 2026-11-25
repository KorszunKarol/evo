#pragma once

#include <cstdint>
#include <string_view>

#include <entt/entt.hpp>

#include "evolution/sim/environment/flora_v2.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class SimulationContext;
class SimulationWorld;

/// FloraBiomesV2 (EVOL_FLORA_V2=1). Owns the flora grid aligned with the terrain (one cell per
/// terrain cell), runs one coarse update per cadence (scheduler FixedIntervalTicks), samples the
/// trail compaction grid at its completed tick, and publishes a read-only view in registry.ctx()
/// for the snapshot builder. The ledger is closed and audited after every update.
class FloraV2System final : public ISystem {
public:
    FloraV2System(const flora_v2::Config& config, const SimulationWorld& world, std::uint64_t seed,
                  double solar_day_length_s, double minimum_light_fraction);

    void tick(SimulationContext& context) override;
    void publish(entt::registry& registry) const;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;
    [[nodiscard]] std::string_view name() const noexcept override { return "flora_v2"; }

    [[nodiscard]] const flora_v2::World& world() const noexcept { return world_; }
    /// Updates whose audit failed (always 0 unless the ledger is broken).
    [[nodiscard]] std::uint64_t ledger_failures() const noexcept { return ledger_failures_; }

private:
    flora_v2::World world_;
    double solar_day_length_s_;
    double minimum_light_fraction_;
    std::uint64_t ledger_failures_{0};
};

/// Read-only handle to the flora V2 world, in registry.ctx() while EVOL_FLORA_V2 is on.
struct FloraV2View {
    const flora_v2::World* world{nullptr};
};

}  // namespace evolution::sim
