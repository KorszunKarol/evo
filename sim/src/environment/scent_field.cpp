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
    if (!std::isfinite(x) || !std::isfinite(z) || std::abs(x) > 1e7 || std::abs(z) > 1e7) return 0.0;
    // Cell centres sit at (i + 0.5) * cell_size; bilinear between the four nearest.
    const double fx = x / cell_size_ - 0.5;
    const double fz = z / cell_size_ - 0.5;
    const int ix = static_cast<int>(std::floor(fx));
    const int iz = static_cast<int>(std::floor(fz));
    const double sx = fx - ix;
    const double sz = fz - iz;
    const double amount = (1.0 - sx) * (1.0 - sz) * cell_value(channel, ix, iz, tick) +
                          sx * (1.0 - sz) * cell_value(channel, ix + 1, iz, tick) +
                          (1.0 - sx) * sz * cell_value(channel, ix, iz + 1, tick) +
                          sx * sz * cell_value(channel, ix + 1, iz + 1, tick);
    return amount / (cell_size_ * cell_size_);  // units per m^2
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
    if (!std::isfinite(from.x) || !std::isfinite(from.z) || !std::isfinite(to.x) || !std::isfinite(to.z)) return;
    const auto clamp_cell = [](double v, int n) { return std::clamp(static_cast<int>(std::floor(v)), 0, n - 1); };
    // Cell-space segment, clipped to the map (Liang-Barsky); only the in-map share is laid.
    double x0 = from.x / cell_size_, z0 = from.z / cell_size_;
    double x1 = to.x / cell_size_, z1 = to.z / cell_size_;
    {
        const double ex = x1 - x0, ez = z1 - z0;
        if (std::hypot(ex, ez) >= 1e-6) {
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
            amount *= t1 - t0;
            const double nx0 = x0 + t0 * ex, nz0 = z0 + t0 * ez;
            x1 = x0 + t1 * ex;
            z1 = z0 + t1 * ez;
            x0 = nx0;
            z0 = nz0;
        } else if (x1 < 0.0 || z1 < 0.0 || x1 >= width_ || z1 >= depth_) {
            return;
        }
    }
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

namespace evolution::sim {

void RegionalWind::reset(std::uint64_t seed, double sigma, double tau_s, double update_s) {
    seed_ = seed;
    draws_ = 0;
    sigma_ = std::max(0.0, sigma);
    tau_s_ = std::max(1e-6, tau_s);
    update_s_ = std::max(1e-3, update_s);
    next_update_time_ = 0.0;
    // Start from the stationary distribution so the first minutes are not calm by construction.
    ux_ = sigma_ * standard_normal();
    uz_ = sigma_ * standard_normal();
}

double RegionalWind::standard_normal() noexcept {
    // Counter-based: draw n is a pure function of (seed, n), so the state is (seed, draws).
    const auto unit = [&](std::uint64_t n) {
        std::uint64_t z = seed_ + 0x9E3779B97F4A7C15ULL * (n + 1);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z ^= z >> 31;
        return (static_cast<double>(z >> 11) + 0.5) * 0x1.0p-53;
    };
    const double u1 = unit(draws_++);
    const double u2 = unit(draws_++);
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
}

void RegionalWind::advance_to(double sim_time) {
    const double decay = std::exp(-update_s_ / tau_s_);
    const double kick = sigma_ * std::sqrt(1.0 - decay * decay);
    while (next_update_time_ + 1e-9 <= sim_time) {
        ux_ = ux_ * decay + kick * standard_normal();
        uz_ = uz_ * decay + kick * standard_normal();
        next_update_time_ += update_s_;
    }
}

void RegionalWind::append_state_digest(StateDigestBuilder& digest) const {
    digest.fields(seed_, draws_, sigma_, tau_s_, update_s_, next_update_time_, ux_, uz_);
}

void ScentAirGrid::reset(int width, int depth, double cell_size, double mixing_depth_m, double diffusivity,
                         double loss_half_life_s) {
    width_ = std::max(1, width);
    depth_ = std::max(1, depth);
    cell_size_ = cell_size > 0.0 ? cell_size : 4.0;
    mixing_depth_ = mixing_depth_m > 0.0 ? mixing_depth_m : 1.0;
    diffusivity_ = std::max(0.0, diffusivity);
    loss_rate_ = loss_half_life_s > 0.0 ? std::numbers::ln2 / loss_half_life_s : 0.0;
    q_.assign(kAirChannelCount * static_cast<std::size_t>(width_) * static_cast<std::size_t>(depth_), 0.0);
    scratch_.assign(q_.size(), 0.0);
    emitted_ = {};
    lost_ = {};
    outflow_ = {};
}

void ScentAirGrid::deposit(AirChannel channel, double x, double z, double amount) {
    if (q_.empty() || !(amount > 0.0) || !std::isfinite(x) || !std::isfinite(z)) return;
    if (x < 0.0 || z < 0.0 || x >= width_ * cell_size_ || z >= depth_ * cell_size_) return;
    const int ix = std::clamp(static_cast<int>(std::floor(x / cell_size_)), 0, width_ - 1);
    const int iz = std::clamp(static_cast<int>(std::floor(z / cell_size_)), 0, depth_ - 1);
    const auto c = static_cast<std::size_t>(channel);
    q_[c * static_cast<std::size_t>(width_ * depth_) + index(ix, iz)] += amount;
    emitted_[c] += amount;
}

void ScentAirGrid::step(double dt, double ux, double uz) {
    if (q_.empty() || !(dt > 0.0)) return;
    const double courant = (std::abs(ux) + std::abs(uz)) * dt / cell_size_ +
                           4.0 * diffusivity_ * dt / (cell_size_ * cell_size_);
    const int substeps = std::max(1, static_cast<int>(std::ceil(courant / 0.9)));
    const double h = dt / substeps;
    for (int s = 0; s < substeps; ++s) substep(h, ux, uz);
}

void ScentAirGrid::substep(double dt, double ux, double uz) {
    const double ax = std::abs(ux) * dt / cell_size_;
    const double az = std::abs(uz) * dt / cell_size_;
    const double d = diffusivity_ * dt / (cell_size_ * cell_size_);
    const double keep_loss = std::exp(-loss_rate_ * dt);
    const int up_x = ux >= 0.0 ? -1 : 1;  // the upwind neighbour feeds this cell
    const int up_z = uz >= 0.0 ? -1 : 1;
    const std::size_t cells = static_cast<std::size_t>(width_ * depth_);
    for (std::size_t c = 0; c < kAirChannelCount; ++c) {
        const double* q = q_.data() + c * cells;
        double* out = scratch_.data() + c * cells;
        double outflow = 0.0;
        const auto at = [&](int ix, int iz) {
            return (ix < 0 || iz < 0 || ix >= width_ || iz >= depth_) ? 0.0 : q[index(ix, iz)];
        };
        for (int iz = 0; iz < depth_; ++iz) {
            for (int ix = 0; ix < width_; ++ix) {
                const double self = q[index(ix, iz)];
                double next = self * (1.0 - ax - az - 4.0 * d) + ax * at(ix + up_x, iz) + az * at(ix, iz + up_z) +
                              d * (at(ix - 1, iz) + at(ix + 1, iz) + at(ix, iz - 1) + at(ix, iz + 1));
                // What this cell sends across the map edge leaves the field.
                const bool down_x_edge = (ux >= 0.0 ? ix == width_ - 1 : ix == 0);
                const bool down_z_edge = (uz >= 0.0 ? iz == depth_ - 1 : iz == 0);
                const int edges = (ix == 0) + (ix == width_ - 1) + (iz == 0) + (iz == depth_ - 1);
                outflow += self * ((down_x_edge ? ax : 0.0) + (down_z_edge ? az : 0.0) + d * edges);
                out[index(ix, iz)] = next;
            }
        }
        double lost = 0.0;
        for (std::size_t i = 0; i < cells; ++i) {
            const double kept = out[i] * keep_loss;
            lost += out[i] - kept;
            out[i] = kept;
        }
        outflow_[c] += outflow;
        lost_[c] += lost;
    }
    q_.swap(scratch_);
}

double ScentAirGrid::cell_amount(AirChannel channel, int ix, int iz) const noexcept {
    if (ix < 0 || iz < 0 || ix >= width_ || iz >= depth_) return 0.0;
    return q_[static_cast<std::size_t>(channel) * static_cast<std::size_t>(width_ * depth_) + index(ix, iz)];
}

double ScentAirGrid::concentration(AirChannel channel, double x, double z) const noexcept {
    if (!std::isfinite(x) || !std::isfinite(z) || std::abs(x) > 1e7 || std::abs(z) > 1e7) return 0.0;
    const double fx = x / cell_size_ - 0.5;
    const double fz = z / cell_size_ - 0.5;
    const int ix = static_cast<int>(std::floor(fx));
    const int iz = static_cast<int>(std::floor(fz));
    const double sx = fx - ix;
    const double sz = fz - iz;
    const double amount = (1.0 - sx) * (1.0 - sz) * cell_amount(channel, ix, iz) +
                          sx * (1.0 - sz) * cell_amount(channel, ix + 1, iz) +
                          (1.0 - sx) * sz * cell_amount(channel, ix, iz + 1) +
                          sx * sz * cell_amount(channel, ix + 1, iz + 1);
    return amount / (cell_size_ * cell_size_ * mixing_depth_);
}

double ScentAirGrid::stock(AirChannel channel) const noexcept {
    const std::size_t cells = static_cast<std::size_t>(width_ * depth_);
    double total = 0.0;
    for (std::size_t i = 0; i < cells; ++i) total += q_[static_cast<std::size_t>(channel) * cells + i];
    return total;
}

void ScentAirGrid::append_state_digest(StateDigestBuilder& digest) const {
    digest.fields(width_, depth_, cell_size_, mixing_depth_, diffusivity_, loss_rate_);
    for (std::size_t i = 0; i < q_.size(); ++i) {
        if (q_[i] != 0.0) digest.fields(i, q_[i]);
    }
    for (std::size_t c = 0; c < kAirChannelCount; ++c) digest.fields(emitted_[c], lost_[c], outflow_[c]);
}

}  // namespace evolution::sim
