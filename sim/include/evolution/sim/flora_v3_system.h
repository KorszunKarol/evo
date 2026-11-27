#pragma once

#include <cstdint>
#include <string_view>

#include <entt/entt.hpp>

#include "evolution/sim/environment/flora_v3.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class SimulationContext;
class SimulationWorld;

/// FloraV3 (EVOL_FLORA_V3=1). Owns the flora grid aligned with the terrain (one cell per terrain
/// cell), runs one ecological round per coarse commit (scheduler FixedIntervalTicks), samples the
/// trail compaction grid at its completed tick, and publishes a read-only view in registry.ctx().
/// The C/N/W/E ledger is audited after every round.
class FloraV3System final : public ISystem {
public:
    FloraV3System(const flora_v3::Config& config, const SimulationWorld& world, std::uint64_t seed,
                  double solar_day_length_s, double minimum_light_fraction);

    void tick(SimulationContext& context) override;
    void publish(entt::registry& registry);
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;
    [[nodiscard]] std::string_view name() const noexcept override { return "flora_v3"; }

    [[nodiscard]] const flora_v3::World& world() const noexcept { return world_; }
    /// Rounds whose audit failed (always 0 unless the ledger is broken).
    [[nodiscard]] std::uint64_t ledger_failures() const noexcept { return ledger_failures_; }

private:
    flora_v3::World world_;
    double solar_day_length_s_;
    double minimum_light_fraction_;
    std::uint64_t ledger_failures_{0};
};

/// Releases FloraV3 seed packets from guts: at its release tick a packet is dropped into the
/// FloraV3 cell under its carrier, where the flora ledger decides whether it establishes.
class SeedDispersalSystem final : public ISystem {
public:
    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        (void)digest;  // Stateless: packets live in GutSeedComponent.
        return StateDigestCoverage::Covered;
    }
    [[nodiscard]] std::string_view name() const noexcept override { return "seed_dispersal"; }
};

/// Handle to the flora V3 world, in registry.ctx() while EVOL_FLORA_V3 is on.
struct FloraV3View {
    flora_v3::World* world{nullptr};
};

/// Returns mineralised animal nitrogen (animal-ledger units) to FloraV3's mineral store at (x, z).
/// It leaves the animal nitrogen ledger as an export and enters FloraV3's as an import. Returns
/// false, moving nothing, while FloraV3 is off.
bool return_nitrogen_to_flora_v3(entt::registry& registry, double x, double z, double nitrogen) noexcept;

}  // namespace evolution::sim
