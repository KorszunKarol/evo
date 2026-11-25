#include "evolution/sim/environment/compaction_grid.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

#include "evolution/sim/state_digest.h"

namespace evolution::sim {

void CompactionGrid::reset(int width, int depth, const CompactionConfig& config, double fixed_dt) {
    config_ = config;
    if (!(config_.cell_m > 0.0)) config_.cell_m = 1.0;
    width_ = std::max(1, width);
    depth_ = std::max(1, depth);
    recovery_per_tick_ =
        config_.recovery_half_life_s > 0.0 ? std::numbers::ln2 / config_.recovery_half_life_s * fixed_dt : 0.0;
    completed_tick_ = 0;
    const auto cells = static_cast<std::size_t>(width_) * static_cast<std::size_t>(depth_);
    s_.assign(cells, 0.0);
    last_tick_.assign(cells, 0);
    open_.assign(cells, 0);
    dose_.assign(cells, 0.0);
    touched_.clear();
    touched_.reserve(cells);
}

void CompactionGrid::add_dose(int ix, int iz, double dose) {
    const auto i = static_cast<std::size_t>(iz) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(ix);
    if (dose_[i] == 0.0) touched_.push_back(static_cast<std::uint32_t>(i));
    dose_[i] += dose;
}

void CompactionGrid::deposit_segment(const Vec3& from, const Vec3& to, double mass_ratio) {
    if (s_.empty() || !(mass_ratio > 0.0)) return;
    if (!std::isfinite(from.x) || !std::isfinite(from.z) || !std::isfinite(to.x) || !std::isfinite(to.z)) return;
    const double cell = config_.cell_m;
    const double x0 = from.x / cell, z0 = from.z / cell;
    const double ex = to.x / cell - x0, ez = to.z / cell - z0;
    if (!(std::hypot(ex, ez) >= 1e-9)) return;  // no displacement, no load
    // Clip to the map in cell space (Liang-Barsky); only the in-map share loads.
    double t0 = 0.0, t1 = 1.0;
    const double xmax = std::nextafter(static_cast<double>(width_), 0.0);
    const double zmax = std::nextafter(static_cast<double>(depth_), 0.0);
    const double p[4] = {-ex, ex, -ez, ez};
    const double q[4] = {x0, xmax - x0, z0, zmax - z0};
    for (int k = 0; k < 4; ++k) {
        if (p[k] == 0.0) {
            if (q[k] < 0.0) return;
        } else {
            const double r = q[k] / p[k];
            if (p[k] < 0.0) t0 = std::max(t0, r); else t1 = std::min(t1, r);
        }
    }
    if (t0 >= t1) return;
    const double sx = x0 + t0 * ex, sz = z0 + t0 * ez;
    const double dx = (t1 - t0) * ex, dz = (t1 - t0) * ez;
    const double load = mass_ratio * std::hypot(dx, dz) * cell;  // reference-body metres
    // Walk the crossed cells (Amanatides-Woo); each gets its share of the length.
    constexpr double kInf = std::numeric_limits<double>::infinity();
    int ix = static_cast<int>(std::floor(sx)), iz = static_cast<int>(std::floor(sz));
    const int step_x = dx > 0.0 ? 1 : -1, step_z = dz > 0.0 ? 1 : -1;
    const double t_delta_x = dx != 0.0 ? std::abs(1.0 / dx) : kInf;
    const double t_delta_z = dz != 0.0 ? std::abs(1.0 / dz) : kInf;
    double t_max_x = dx != 0.0 ? ((dx > 0.0 ? (ix + 1) - sx : sx - ix) * t_delta_x) : kInf;
    double t_max_z = dz != 0.0 ? ((dz > 0.0 ? (iz + 1) - sz : sz - iz) * t_delta_z) : kInf;
    double t = 0.0;
    while (t < 1.0) {
        const double t_next = std::min({t_max_x, t_max_z, 1.0});
        const double share = (t_next - t) * load;
        if (share > 0.0) add_dose(std::clamp(ix, 0, width_ - 1), std::clamp(iz, 0, depth_ - 1), share);
        t = t_next;
        if (t_max_x < t_max_z) {
            ix += step_x;
            t_max_x += t_delta_x;
        } else {
            iz += step_z;
            t_max_z += t_delta_z;
        }
    }
}

void CompactionGrid::commit_tick(std::uint64_t tick) {
    const double on = config_.open_threshold, off = config_.close_threshold;
    for (const std::uint32_t i : touched_) {
        double s = s_[i];
        bool open = open_[i] != 0;
        // Zero-load ticks since the last update: exact recovery; s only falls, so the endpoint
        // decides whether the relay closed.
        if (tick > last_tick_[i] + 1) {
            s *= std::exp(-recovery_per_tick_ * static_cast<double>(tick - 1 - last_tick_[i]));
            open = open && s > off;
        }
        // This tick's load held over the tick: s' = s + [a/(a+b) - s][1 - exp(-(a+b)h)], a convex
        // combination, so s stays in [0, 1] and moves monotonically.
        const double loading = config_.load_per_metre * dose_[i];  // a h
        const double rate = loading + recovery_per_tick_;           // (a + b) h
        s += (loading / rate - s) * -std::expm1(-rate);
        s_[i] = s;
        open_[i] = static_cast<std::uint8_t>(s >= on || (open && s > off));
        last_tick_[i] = tick;
        dose_[i] = 0.0;
    }
    touched_.clear();
    completed_tick_ = tick;
}

CompactionGrid::CellRead CompactionGrid::read(std::size_t i) const noexcept {
    const double s = s_[i];
    if (s == 0.0) return {0.0, false};
    if (completed_tick_ <= last_tick_[i]) return {s, open_[i] != 0};
    const double decayed = s * std::exp(-recovery_per_tick_ * static_cast<double>(completed_tick_ - last_tick_[i]));
    return {decayed, open_[i] != 0 && decayed > config_.close_threshold};
}

double CompactionGrid::compaction(int ix, int iz) const noexcept {
    if (ix < 0 || iz < 0 || ix >= width_ || iz >= depth_) return 0.0;
    return read(static_cast<std::size_t>(iz) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(ix)).s;
}

bool CompactionGrid::open(int ix, int iz) const noexcept {
    if (ix < 0 || iz < 0 || ix >= width_ || iz >= depth_) return false;
    return read(static_cast<std::size_t>(iz) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(ix)).open;
}

double CompactionGrid::exposure_cell(int ix, int iz) const noexcept {
    if (ix < 0 || iz < 0 || ix >= width_ || iz >= depth_) return 0.0;
    const CellRead cell =
        read(static_cast<std::size_t>(iz) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(ix));
    return cell.open ? cell.s : 0.0;
}

double CompactionGrid::exposure(double x, double z) const noexcept {
    if (s_.empty() || !std::isfinite(x) || !std::isfinite(z)) return 0.0;
    const double fx = std::floor(x / config_.cell_m), fz = std::floor(z / config_.cell_m);
    if (fx < 0.0 || fz < 0.0 || fx >= width_ || fz >= depth_) return 0.0;
    return exposure_cell(static_cast<int>(fx), static_cast<int>(fz));
}

std::size_t CompactionGrid::open_cell_count() const noexcept {
    std::size_t count = 0;
    for (std::size_t i = 0; i < s_.size(); ++i) count += read(i).open ? 1 : 0;
    return count;
}

void CompactionGrid::set_cell(int ix, int iz, double s, bool open, std::uint64_t tick) {
    if (ix < 0 || iz < 0 || ix >= width_ || iz >= depth_) return;
    const auto i = static_cast<std::size_t>(iz) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(ix);
    s_[i] = std::clamp(s, 0.0, 1.0);
    open_[i] = static_cast<std::uint8_t>(open);
    last_tick_[i] = tick;
    completed_tick_ = std::max(completed_tick_, tick);
}

void CompactionGrid::append_state_digest(StateDigestBuilder& digest) const {
    digest.fields(config_.cell_m, config_.reference_mass_kg, config_.load_per_metre, config_.recovery_half_life_s,
                  config_.open_threshold, config_.close_threshold, config_.gait_discount);
    digest.fields(width_, depth_, recovery_per_tick_, completed_tick_);
    digest.add(s_);
    digest.add(last_tick_);
    digest.add(open_);
    // Doses are committed within the tick that lays them; a pending one would carry into the next.
    digest.add(touched_);
}

}  // namespace evolution::sim
