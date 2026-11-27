#include "evolution/sim/environment/canopy_gi.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "evolution/sim/environment/flora_v3.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim_api/sim_snapshot.h"

namespace evolution::sim::canopy_gi {
namespace {

constexpr double kSqrt3 = std::numbers::sqrt3;
constexpr Rgb kReflectance{0.095, 0.23, 0.065};
constexpr Rgb kReflectanceLmaLoss{0.035, 0.10, 0.020};
constexpr Rgb kTransmittance{0.15, 0.24, 0.10};
constexpr Rgb kTransmittanceLmaLoss{0.085, 0.135, 0.065};
constexpr int kMidInterface = 4;
static_assert(Bands{}.size() == flora_v3::kBands);

double sky_visibility(double h) {
    // Four equal cosine-weighted sectors in mu². A plane-parallel column is azimuth invariant.
    return 0.25 * (std::exp(-h / std::sqrt(0.125)) + std::exp(-h / std::sqrt(0.375)) +
                   std::exp(-h / std::sqrt(0.625)) + std::exp(-h / std::sqrt(0.875)));
}

struct Layer {
    double h, lma, beam_gap, beam_top;
    bool above_mid;
};

struct Slab {
    double reflectance, transmittance, source_up, source_down;
};

Slab slab(const Layer& layer, double rho, double tau, double k) {
    const double a = kSqrt3 * (1 - tau);
    const double b = kSqrt3 * rho;
    const double lambda = std::sqrt((a - b) * (a + b));

    // Scale H, J and both source integrals by exp(-lambda*h) to keep them bounded.
    // FloraV3 leaf coefficients guarantee lambda > 0 in every channel.
    const double q = std::exp(-lambda * layer.h);
    const double sinh_scaled = (1 - q * q) / (2 * lambda);
    const double den = (1 + q * q) * 0.5 + a * sinh_scaled;
    const double t = 1 / den;
    Slab out{b * sinh_scaled * t, q * t, 0, 0};
    if (layer.beam_top == 0) return out;

    const double delta = (k - lambda) * layer.h;
    const double pos = std::abs(delta) < 1e-4
        ? k * q * layer.h * (delta == 0 ? 1 : -std::expm1(-delta) / delta)
        : k * (q - layer.beam_gap) / (k - lambda);
    const double neg = k * (1 - q * layer.beam_gap) / (k + lambda);
    const double forward = 1 + a / lambda;
    const double backward = 1 - a / lambda;
    const double scatter = b / lambda;
    const double beam_scale = layer.beam_top * 0.5 * t;
    out.source_up = beam_scale * ((rho * forward + tau * scatter) * neg +
                                  (rho * backward - tau * scatter) * (q * pos));
    out.source_down = beam_scale * ((tau * forward + rho * scatter) * pos +
                                    (tau * backward - rho * scatter) * (q * neg));
    return out;
}

}  // namespace

Column solve_column(const Bands& lai, const Bands& lma_moment, const Rgb& soil_albedo, double mu) {
    const double k = mu > 0 ? 1 / mu : 0;
    const int n = static_cast<int>(lai.size());
    std::array<Layer, Bands{}.size()> layers;
    int count = 0;
    double beam = std::max(0.0, mu);
    double gap = mu > 0 ? 1 : 0;
    double ground_h = 0, mid_h = 0;
    for (int b = n - 1; b >= 0; --b) {
        if (lai[b] <= 0) continue;
        const double h = std::log1p(static_cast<double>(lai[b]));
        const double band_gap = std::exp(-k * h);
        const double lma = static_cast<double>(lma_moment[b]) / lai[b];
        const bool above_mid = b >= kMidInterface;
        layers[count++] = {h, lma, band_gap, beam, above_mid};
        beam *= band_gap;
        gap *= band_gap;
        ground_h += h;
        if (above_mid) mid_h += h;
    }

    Column result{};
    result.ground_sky = ground_h > 0 ? sky_visibility(ground_h) : 1;
    result.mid_sky = mid_h == ground_h ? result.ground_sky : (mid_h > 0 ? sky_visibility(mid_h) : 1);
    result.direct_gap = gap;
    result.ground_down_uncollided = ground_h > 0 ? std::exp(-kSqrt3 * ground_h) : 1;
    result.mid_down_uncollided = mid_h == ground_h ? result.ground_down_uncollided : std::exp(-kSqrt3 * mid_h);
    for (int c = 0; c < 3; ++c) {
        // Eliminate U = albedo * D + source bottom-up. Compose D below each interface
        // as an affine function of the prescribed unit sky irradiance at the top.
        double albedo = soil_albedo[c], source = albedo * beam;
        double ground_gain = 1, ground_offset = 0, mid_gain = 1, mid_offset = 0;
        for (int j = count - 1; j >= 0; --j) {
            const auto& layer = layers[j];
            const double rho = kReflectance[c] - kReflectanceLmaLoss[c] * layer.lma;
            const double tau = kTransmittance[c] - kTransmittanceLmaLoss[c] * layer.lma;
            const Slab op = slab(layer, rho, tau, k);
            const double inv = 1 / (1 - op.reflectance * albedo);
            const double gain = op.transmittance * inv;
            const double offset = (op.source_down + op.reflectance * source) * inv;
            ground_offset += ground_gain * offset;
            ground_gain *= gain;
            if (layer.above_mid) {
                mid_offset += mid_gain * offset;
                mid_gain *= gain;
            }
            source = op.source_up + op.transmittance * (albedo * offset + source);
            albedo = op.reflectance + op.transmittance * albedo * gain;
        }
        result.ground_down[c] = ground_gain + ground_offset;
        result.mid_down[c] = mid_gain + mid_offset;
        result.ground_up[c] = soil_albedo[c] * (result.ground_down[c] + beam);
        result.top_up[c] = albedo + source;
    }
    return result;
}

void solve_grid(const sim_api::CanopyOpticalSnapshot& optics, std::span<const float> soil_linear_rgb,
                double mu, std::span<Texel> ground_down, std::span<Texel> ground_up,
                std::span<Texel> mid_down, JobSystem* jobs) {
    const int width = (optics.width + 1) / 2;
    const auto depth = static_cast<std::size_t>((optics.depth + 1) / 2);
    const auto solve_row = [&](std::size_t row) {
        const int z = static_cast<int>(row * 2);
        const int rows = std::min(2, optics.depth - z);
        std::size_t dst = row * width;
        for (int x = 0; x < optics.width; x += 2, ++dst) {
            const int cols = std::min(2, optics.width - x);
            const float weight = 1.0F / (rows * cols);
            Bands lai{}, moment{};
            Rgb soil{};
            for (int dz = 0; dz < rows; ++dz) {
                for (int dx = 0; dx < cols; ++dx) {
                    const auto src = static_cast<std::size_t>(z + dz) * optics.width + x + dx;
                    for (std::size_t b = 0; b < lai.size(); ++b) {
                        lai[b] += optics.band_lai[src * lai.size() + b];
                        moment[b] += optics.band_lma_moment[src * lai.size() + b];
                    }
                    for (int c = 0; c < 3; ++c) soil[c] += soil_linear_rgb[src * 3 + c];
                }
            }
            for (auto& l : lai) l *= weight;
            for (auto& m : moment) m *= weight;
            for (auto& c : soil) c *= weight;

            const Column column = solve_column(lai, moment, soil, mu);
            for (int c = 0; c < 3; ++c) {
                ground_down[dst][c] = static_cast<float>(std::max(0.0, column.ground_down[c] - column.ground_down_uncollided));
                ground_up[dst][c] = static_cast<float>(column.ground_up[c]);
                mid_down[dst][c] = static_cast<float>(std::max(0.0, column.mid_down[c] - column.mid_down_uncollided));
            }
            ground_down[dst][3] = static_cast<float>(column.ground_sky);
            ground_up[dst][3] = static_cast<float>(column.direct_gap);
            mid_down[dst][3] = static_cast<float>(column.mid_sky);
        }
    };
    if (jobs) jobs->parallel_for(depth, 4, solve_row);
    else for (std::size_t row = 0; row < depth; ++row) solve_row(row);
}

}  // namespace evolution::sim::canopy_gi
