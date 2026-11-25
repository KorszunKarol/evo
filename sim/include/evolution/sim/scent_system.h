#pragma once

#include <string_view>
#include <utility>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/environment/scent_field.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class SimulationContext;
struct MeatIntakeComponent;

/// Read-only handle to the scent fields, in registry.ctx() while scent is on.
struct ScentFieldsView {
    const ScentTrailGrid* trail{nullptr};
    const ScentAirGrid* air{nullptr};      ///< null when air odour is off
    const RegionalWind* wind{nullptr};
    const ScentConfig* config{nullptr};
};

/// Lays body-odour trails after physics: each creature deposits along the segment it moved this
/// tick (from its velocity), split into plant and meat odour by its recent diet. Owns the trail
/// grid and publishes it in registry.ctx() for sensing and snapshots, which only read it.
class ScentSystem final : public ISystem {
public:
    ScentSystem(const ScentConfig& config, double world_width_m, double world_depth_m, double fixed_dt,
                std::uint64_t weather_seed);

    void tick(SimulationContext& context) override;
    /// Publishes the read-only view in registry.ctx(); call at setup, before any system runs.
    void publish(entt::registry& registry) const;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;
    [[nodiscard]] std::string_view name() const noexcept override { return "scent"; }

    // External airborne sources share the same transport grid as animal emissions.
    void deposit_air(AirChannel channel, const Vec3& position, double amount) {
        air_.deposit(channel, position.x, position.z, amount);
    }

    /// Meat share of body odour in [0, 1] from gut plant substrate and decayed meat intake.
    [[nodiscard]] static double meat_share(double plant_substrate_eu, double recent_meat_eu) noexcept;

private:
    ScentConfig config_;
    ScentTrailGrid trail_;
    ScentAirGrid air_;
    RegionalWind wind_;
    double fixed_dt_;
    /// Each emitter's position after the previous tick, ascending stable id. This tick's are
    /// written to current_positions_ and the two swap, so the tick allocates nothing.
    std::vector<std::pair<std::uint64_t, Vec3>> previous_positions_{};
    std::vector<std::pair<std::uint64_t, Vec3>> current_positions_{};
    struct Emitter {
        std::uint64_t id;
        entt::entity entity;
    };
    std::vector<Emitter> emitters_{};
    // Log-only counters for the periodic [scent] audit line.
    std::uint64_t trail_steps_{0}, skipped_airborne_{0}, skipped_water_{0};
    double grounded_height_sum_{0.0};
    double signal_energy_paid_{0.0};    ///< cumulative EU charged for signals (state: it changes energy)
    double signal_energy_booked_{0.0};
    std::uint64_t air_step_ticks_{6};
};

/// Decayed meat-intake value at `tick`.
[[nodiscard]] double recent_meat_eu(const MeatIntakeComponent& intake, std::uint64_t tick,
                                    double fixed_dt, double memory_s) noexcept;

}  // namespace evolution::sim
