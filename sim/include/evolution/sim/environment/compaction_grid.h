#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "evolution/sim/math_types.h"

namespace evolution::sim {

class StateDigestBuilder;

/// Game trails (analysis/ecology_trails/findings.md, section A). Off by default; EVOL_GAME_TRAILS=1.
struct CompactionConfig {
    double cell_m{1.0};
    /// Body-plan reference mass: load is counted in reference-body metres.
    double reference_mass_kg{1.573};
    /// Compaction per reference-body metre walked inside a cell: the motor's traffic deposit per metre.
    double load_per_metre{0.025};
    /// Mechanical recovery half-life, the patch traffic half-life.
    double recovery_half_life_s{120.0};
    /// A cell opens at loading = recovery (s = 1/2) and an old trail survives at half that traffic.
    double open_threshold{0.5};
    double close_threshold{1.0 / 3.0};
    /// Full compaction saves one signal channel's full price per second at reference cruise:
    /// 0.00921824 / (0.0921824 / 1.13).
    double gait_discount{0.113};
};

/// Ground compaction s in [0, 1] per 1 m cell with a hysteretic open/closed relay. Under a held
/// load a (per second) a cell follows ds/dt = a(1 - s) - b s, integrated exactly over each tick;
/// without load it halves every recovery half-life. Untouched cells are never visited: a cell
/// stores s and its relay as of `last_tick`, and reads decay that state to the last committed
/// tick without writing. Only commit_tick() and set_cell() write.
class CompactionGrid {
public:
    void reset(int width, int depth, const CompactionConfig& config, double fixed_dt);

    [[nodiscard]] bool empty() const noexcept { return s_.empty(); }
    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int depth() const noexcept { return depth_; }
    [[nodiscard]] const CompactionConfig& config() const noexcept { return config_; }
    [[nodiscard]] double gait_discount() const noexcept { return config_.gait_discount; }
    /// The last tick integrated by commit_tick(); every read is evaluated at this tick.
    [[nodiscard]] std::uint64_t completed_tick() const noexcept { return completed_tick_; }

    /// Adds this tick's load from a grounded walker of `mass_ratio` reference bodies: each cell
    /// the planar segment crosses gets mass_ratio x the length inside it (clipped to the map).
    /// A zero-length segment loads nothing.
    void deposit_segment(const Vec3& from, const Vec3& to, double mass_ratio);
    /// Integrates this tick for every cell loaded since the last commit (its zero-load gap, then
    /// the tick's dose) and clears the doses. Call once per tick, also when nothing was loaded.
    void commit_tick(std::uint64_t tick);

    /// Compaction and relay of a cell at the completed tick; pure. Off-map cells read 0/closed.
    [[nodiscard]] double compaction(int ix, int iz) const noexcept;
    [[nodiscard]] bool open(int ix, int iz) const noexcept;
    /// Exposed fraction x = s x open of the cell holding world point (x, z); pure.
    [[nodiscard]] double exposure(double x, double z) const noexcept;
    [[nodiscard]] double exposure_cell(int ix, int iz) const noexcept;
    /// Open cells at the completed tick (visits every cell: diagnostics and tests only).
    [[nodiscard]] std::size_t open_cell_count() const noexcept;

    /// Overwrites one cell as of `tick` and marks `tick` completed (fixtures and restores).
    void set_cell(int ix, int iz, double s, bool open, std::uint64_t tick);

    void append_state_digest(StateDigestBuilder& digest) const;

private:
    struct CellRead {
        double s;
        bool open;
    };
    [[nodiscard]] CellRead read(std::size_t i) const noexcept;
    void add_dose(int ix, int iz, double dose);

    CompactionConfig config_{};
    int width_{0};
    int depth_{0};
    double recovery_per_tick_{0.0};  ///< b x fixed_dt
    std::uint64_t completed_tick_{0};
    // Persistent state, structure of arrays: compaction, tick it is valid at, relay.
    std::vector<double> s_{};
    std::vector<std::uint64_t> last_tick_{};
    std::vector<std::uint8_t> open_{};
    // Per-tick scratch: dose in reference-body metres and the cells holding one, in deposit order.
    std::vector<double> dose_{};
    std::vector<std::uint32_t> touched_{};
};

/// Read-only handle to the compaction grid, in registry.ctx() while game trails are on.
struct CompactionGridView {
    const CompactionGrid* grid{nullptr};
};

}  // namespace evolution::sim
