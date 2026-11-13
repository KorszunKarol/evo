#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "evolution/sim/components/core.h"

namespace evolution::sim {

class StateDigestBuilder;

/// Scent v1 (goals/advisors/2026-11-13_scent_v1_spec.md). Off by default; EVOL_SCENT=1.
struct ScentConfig {
    bool enabled{false};
    double trail_cell_m{1.0};
    /// 20 s: trails detectable ~30 m (23-39 m by acuity) behind a 1 m/s prey (analysis/scent_v1).
    double trail_half_life_s{20.0};
    /// Body odour per kg of body mass per second, split between plant and meat by recent diet:
    /// founder prey dissipation 0.107 EU/s over mean mass 2.0 kg (analysis/scent_v1/RESULTS.md).
    double emission_per_kg_s{0.0538};
    /// No trail is laid in water deeper than this.
    double max_trail_water_depth_m{0.3};
    /// Time constant of the meat-intake record that sets the meat share of body odour.
    double meat_memory_s{60.0};
};

/// Body-odour channels laid on the ground. Signals (air only) come with the air field.
enum class TrailChannel : std::uint8_t { Plant = 0, Meat = 1 };
inline constexpr std::size_t kTrailChannelCount = 2;

/// Ground trails: odour per cell, deposited along the path an animal walked, decaying
/// exponentially and never spreading. Each cell stores its value at `last_tick`; reads decay it
/// analytically to the query tick without writing, so sensing order, snapshots and audits
/// cannot change the state. Only deposit() writes.
class ScentTrailGrid {
public:
    void reset(int width, int depth, double cell_size, double half_life_s, double fixed_dt);

    [[nodiscard]] bool empty() const noexcept { return cells_.empty(); }
    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int depth() const noexcept { return depth_; }
    [[nodiscard]] double cell_size() const noexcept { return cell_size_; }

    /// Odour at a world position (x, z) at `tick`, bilinear over cell centres; pure.
    [[nodiscard]] double sample(TrailChannel channel, double x, double z, std::uint64_t tick) const noexcept;
    /// One cell's odour at `tick`; pure.
    [[nodiscard]] double cell_value(TrailChannel channel, int ix, int iz, std::uint64_t tick) const noexcept;

    /// Spreads `amount` over the cells the segment from `from` to `to` crosses, in proportion to
    /// the length inside each cell (a point deposit when the segment is shorter than 1e-6 m).
    void deposit_segment(TrailChannel channel, const Vec3& from, const Vec3& to, double amount,
                         std::uint64_t tick);

    /// Odour on the grid at `tick` (pure) and everything ever deposited. Decayed = deposited - stock.
    [[nodiscard]] double stock(TrailChannel channel, std::uint64_t tick) const noexcept;
    [[nodiscard]] double deposited(TrailChannel channel) const noexcept {
        return deposited_[static_cast<std::size_t>(channel)];
    }

    void append_state_digest(StateDigestBuilder& digest) const;

private:
    struct Cell {
        std::array<double, kTrailChannelCount> value{};
        std::uint64_t last_tick{0};
    };
    [[nodiscard]] double decay_factor(std::uint64_t from_tick, std::uint64_t to_tick) const noexcept;
    void add_to_cell(int ix, int iz, std::size_t channel, double amount, std::uint64_t tick);

    int width_{0};
    int depth_{0};
    double cell_size_{1.0};
    double decay_per_tick_{0.0};  ///< lambda * fixed_dt
    std::vector<Cell> cells_{};
    std::array<double, kTrailChannelCount> deposited_{};
};

}  // namespace evolution::sim
