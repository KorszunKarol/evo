#include "evolution/sim/environment/scent_field.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

#include "evolution/sim/state_digest.h"

namespace evolution::sim {

void ScentTrailGrid::reset(int width, int depth, double cell_size, double half_life_s, double fixed_dt) {
    width_ = std::max(1, width);
    depth_ = std::max(1, depth);
    cell_size_ = cell_size > 0.0 ? cell_size : 1.0;
    decay_per_tick_ = half_life_s > 0.0 ? std::numbers::ln2 / half_life_s * fixed_dt : 0.0;
    cells_.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(depth_), Cell{});
    deposited_ = {};
}

double ScentTrailGrid::decay_factor(std::uint64_t from_tick, std::uint64_t to_tick) const noexcept {
    if (to_tick <= from_tick) return 1.0;
    return std::exp(-decay_per_tick_ * static_cast<double>(to_tick - from_tick));
}

double ScentTrailGrid::cell_value(TrailChannel channel, int ix, int iz, std::uint64_t tick) const noexcept {
    if (ix < 0 || iz < 0 || ix >= width_ || iz >= depth_) return 0.0;
    const Cell& cell = cells_[static_cast<std::size_t>(iz) * static_cast<std::size_t>(width_) +
                              static_cast<std::size_t>(ix)];
    return cell.value[static_cast<std::size_t>(channel)] * decay_factor(cell.last_tick, tick);
}

double ScentTrailGrid::sample(TrailChannel channel, double x, double z, std::uint64_t tick) const noexcept {
    // Cell centres sit at (i + 0.5) * cell_size; bilinear between the four nearest.
    const double fx = x / cell_size_ - 0.5;
    const double fz = z / cell_size_ - 0.5;
    const int ix = static_cast<int>(std::floor(fx));
    const int iz = static_cast<int>(std::floor(fz));
    const double sx = fx - ix;
    const double sz = fz - iz;
    return (1.0 - sx) * (1.0 - sz) * cell_value(channel, ix, iz, tick) +
           sx * (1.0 - sz) * cell_value(channel, ix + 1, iz, tick) +
           (1.0 - sx) * sz * cell_value(channel, ix, iz + 1, tick) +
           sx * sz * cell_value(channel, ix + 1, iz + 1, tick);
}

void ScentTrailGrid::add_to_cell(int ix, int iz, std::size_t channel, double amount, std::uint64_t tick) {
    Cell& cell = cells_[static_cast<std::size_t>(iz) * static_cast<std::size_t>(width_) +
                        static_cast<std::size_t>(ix)];
    if (cell.last_tick != tick) {
        const double factor = decay_factor(cell.last_tick, tick);
        for (double& v : cell.value) v *= factor;
        cell.last_tick = tick;
    }
    cell.value[channel] += amount;
}

void ScentTrailGrid::deposit_segment(TrailChannel channel, const Vec3& from, const Vec3& to, double amount,
                                     std::uint64_t tick) {
    if (cells_.empty() || !(amount > 0.0)) return;
    const auto c = static_cast<std::size_t>(channel);
    const auto clamp_cell = [](double v, int n) { return std::clamp(static_cast<int>(std::floor(v)), 0, n - 1); };
    // Cell-space coordinates; a position off the map deposits on the edge cell.
    const double x0 = from.x / cell_size_, z0 = from.z / cell_size_;
    const double x1 = to.x / cell_size_, z1 = to.z / cell_size_;
    const double dx = x1 - x0, dz = z1 - z0;
    const double length = std::sqrt(dx * dx + dz * dz);
    if (length < 1e-6) {
        add_to_cell(clamp_cell(x1, width_), clamp_cell(z1, depth_), c, amount, tick);
        deposited_[c] += amount;
        return;
    }
    // Walk the cells the segment crosses (Amanatides-Woo) and give each its share of length.
    constexpr double kInf = std::numeric_limits<double>::infinity();
    int ix = static_cast<int>(std::floor(x0)), iz = static_cast<int>(std::floor(z0));
    const int step_x = dx > 0.0 ? 1 : -1, step_z = dz > 0.0 ? 1 : -1;
    const double t_delta_x = dx != 0.0 ? std::abs(1.0 / dx) : kInf;
    const double t_delta_z = dz != 0.0 ? std::abs(1.0 / dz) : kInf;
    double t_max_x = dx != 0.0 ? ((dx > 0.0 ? (ix + 1) - x0 : x0 - ix) * t_delta_x) : kInf;
    double t_max_z = dz != 0.0 ? ((dz > 0.0 ? (iz + 1) - z0 : z0 - iz) * t_delta_z) : kInf;
    double t = 0.0;
    while (t < 1.0) {
        const double t_next = std::min({t_max_x, t_max_z, 1.0});
        const double share = (t_next - t) * amount;
        if (share > 0.0) {
            add_to_cell(std::clamp(ix, 0, width_ - 1), std::clamp(iz, 0, depth_ - 1), c, share, tick);
        }
        t = t_next;
        if (t_max_x < t_max_z) {
            ix += step_x;
            t_max_x += t_delta_x;
        } else {
            iz += step_z;
            t_max_z += t_delta_z;
        }
    }
    deposited_[c] += amount;
}

double ScentTrailGrid::stock(TrailChannel channel, std::uint64_t tick) const noexcept {
    double total = 0.0;
    const auto c = static_cast<std::size_t>(channel);
    for (const Cell& cell : cells_) {
        if (cell.value[c] != 0.0) total += cell.value[c] * decay_factor(cell.last_tick, tick);
    }
    return total;
}

void ScentTrailGrid::append_state_digest(StateDigestBuilder& digest) const {
    digest.fields(width_, depth_, cell_size_, decay_per_tick_, deposited_[0], deposited_[1]);
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const Cell& cell = cells_[i];
        if (cell.value[0] != 0.0 || cell.value[1] != 0.0) {
            digest.fields(i, cell.value[0], cell.value[1], cell.last_tick);
        }
    }
}

}  // namespace evolution::sim
