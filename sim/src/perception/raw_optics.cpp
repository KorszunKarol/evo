#include "evolution/sim/perception/raw_optics.h"

#include <algorithm>
#include <cmath>

namespace evolution::sim {
namespace {

constexpr OpticalRgb kContrastScale{0.64, 0.28, 0.64};

double clip(double x) noexcept { return std::clamp(x, 0.0, 1.0); }

OpticalRgb radiance(const OpticalRgb& tap, const OpticalRgb& surround, double coverage) noexcept {
    OpticalRgb result{};
    for (std::size_t i = 0; i < result.size(); ++i) {
        result[i] = surround[i] + coverage * (tap[i] - surround[i]);
    }
    return result;
}

std::uint64_t mix(std::uint64_t value) noexcept {
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

}  // namespace

OpticalRgb OpticalGenomeV1::coat(double stripe) const noexcept {
    const double pigment = red_pigment +
        stripe * stripe_contrast * std::min(red_pigment, 1.0 - red_pigment);
    return {0.12 + 0.64 * pigment, 0.10 + 0.68 * middle_albedo, 0.12 + 0.64 * (1.0 - pigment)};
}

OpticalRgb OpticalFootprintV1::first_radiance() const noexcept {
    return radiance(first, surround, coverage);
}

OpticalTickets optical_tickets(std::uint64_t seed, std::uint64_t frame, std::size_t orbit) noexcept {
    const auto key = mix(seed ^ mix(frame + 0x9e3779b97f4a7c15ULL) ^ mix(orbit + 1));
    constexpr double kUnit = 0x1p-53;
    return {static_cast<double>(mix(key + 1) >> 11) * kUnit,
            static_cast<double>(mix(key + 2) >> 11) * kUnit};
}

OpticalPorts expose(const OpticalFootprintV1& f, double q, OpticalTickets tickets) noexcept {
    OpticalRgb contrast{};
    for (std::size_t i = 0; i < contrast.size(); ++i) {
        const double a = clip(f.coverage * std::abs(f.first[i] - f.surround[i]) / kContrastScale[i]);
        const double b = clip(f.coverage * std::abs(f.second[i] - f.surround[i]) / kContrastScale[i]);
        contrast[i] = a + (1.0 - a) * b;
    }
    OpticalPorts ports{
        static_cast<std::uint8_t>(tickets.spectral < (q * q) * contrast[0]),
        static_cast<std::uint8_t>(tickets.green < 0.78 * contrast[1]),
        static_cast<std::uint8_t>(tickets.spectral >= 1.0 - ((1.0 - q) * (1.0 - q)) * contrast[2]),
    };
    if (ports[0] == 0 && ports[1] == 0 && ports[2] == 0) return ports;

    const auto distance = [&ports](const OpticalRgb& a, const OpticalRgb& b) {
        double largest = 0.0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (ports[i]) largest = std::max(largest, std::abs(a[i] - b[i]) / kContrastScale[i]);
        }
        return clip(largest);
    };
    const auto digitize = [](double value) {
        return static_cast<std::uint8_t>(255.0 * clip(value) + 0.5);
    };
    const auto a = f.first_radiance();
    const auto b = radiance(f.second, f.surround, f.coverage);
    ports[3] = digitize(distance(a, b));
    ports[4] = digitize(distance(a, f.previous));
    ports[5] = digitize(f.bin_width * (distance(a, f.surround) + distance(b, f.surround)) * 0.5);
    return ports;
}

void pool_optical_ray(BilateralOpticalPorts& pools, const OpticalPorts& ports,
                      std::size_t ray, std::size_t ray_count) noexcept {
    const auto u = 2 * static_cast<int>(ray) - (static_cast<int>(ray_count) - 1);
    for (std::size_t i = 0; i < ports.size(); ++i) {
        if (u >= 0) pools[0][i] = std::max(pools[0][i], ports[i]);
        if (u <= 0) pools[1][i] = std::max(pools[1][i], ports[i]);
    }
}

std::uint8_t oral_features(const OpticalPorts& ports) noexcept {
    return static_cast<std::uint8_t>(ports[0] + 2 * ports[1]);
}

void MateChoiceOpticsV1::sample(const OpticalPorts& ports) noexcept {
    if (complete()) return;
    ++frames;
    green_hits += ports[1];
}

int ContactOutcomeMemoryV1::drive(std::uint8_t features, std::uint64_t frame) const noexcept {
    int sum = 0;
    for (std::size_t i = 0; i < net.size(); ++i) {
        if ((features & (1U << i)) && frame < expiry[i]) sum += net[i];
    }
    return sum;
}

void ContactOutcomeMemoryV1::record(std::uint8_t features, int oral_net, std::uint64_t frame) noexcept {
    for (std::size_t i = 0; i < net.size(); ++i) {
        if (features & (1U << i)) {
            net[i] = static_cast<std::int8_t>(std::clamp(oral_net, -128, 127));
            expiry[i] = frame + 64;
        }
    }
}

}  // namespace evolution::sim
