#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace evolution::sim {

using OpticalRgb = std::array<double, 3>;
using OpticalPorts = std::array<std::uint8_t, 6>;
using BilateralOpticalPorts = std::array<OpticalPorts, 2>;

inline constexpr std::size_t kMaxOpticalRays = 64;
inline constexpr double kOralEnergyQuantum = 1.0;

struct OpticalGenomeV1 {
    double red_pigment{0.5};
    double middle_albedo{0.5};
    double stripe_contrast{0.0};
    double red_receptor{0.5};
    std::uint8_t tolerance{1};
    std::uint8_t gland_capacity{0};

    // Coordinates -1 and +1 are the two complementary stripes, 0 is their mean.
    [[nodiscard]] OpticalRgb coat(double stripe = 0.0) const noexcept;
};

struct OpticalFootprintV1 {
    OpticalRgb first{}, second{}, surround{}, previous{};
    double coverage{1.0};
    double bin_width{1.0};

    [[nodiscard]] OpticalRgb first_radiance() const noexcept;
};

struct OpticalTickets {
    double spectral;
    double green;
};

[[nodiscard]] OpticalTickets optical_tickets(std::uint64_t seed, std::uint64_t frame,
                                              std::size_t orbit) noexcept;
[[nodiscard]] OpticalPorts expose(const OpticalFootprintV1& footprint, double red_receptor,
                                  OpticalTickets tickets) noexcept;
void pool_optical_ray(BilateralOpticalPorts& pools, const OpticalPorts& ports,
                      std::size_t ray, std::size_t ray_count) noexcept;
[[nodiscard]] std::uint8_t oral_features(const OpticalPorts& ports) noexcept;

struct MateChoiceOpticsV1 {
    static constexpr std::uint8_t exposure_frames = 4;
    std::uint8_t tolerance{1};
    std::uint8_t frames{0};
    std::uint8_t green_hits{0};

    void sample(const OpticalPorts& ports) noexcept;
    void reset() noexcept { frames = green_hits = 0; }
    [[nodiscard]] bool complete() const noexcept { return frames == exposure_frames; }
    [[nodiscard]] bool accepts() const noexcept { return complete() && green_hits <= tolerance; }
};

struct ContactOutcomeMemoryV1 {
    std::array<std::int8_t, 2> net{};
    std::array<std::uint64_t, 2> expiry{};

    [[nodiscard]] int drive(std::uint8_t features, std::uint64_t frame) const noexcept;
    void record(std::uint8_t features, int oral_net, std::uint64_t frame) noexcept;
};

}  // namespace evolution::sim
