#pragma once

#include <random>
#include <string_view>
#include <vector>

#include "evolution/sim/environment/environment.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

/// Position in the solar day as a fraction in [0, 1); 0 is solar noon. Returns 0
/// when the day cycle is disabled (non-positive day length).
[[nodiscard]] double solar_day_fraction(const PrimaryProductionConfig& config, double sim_time) noexcept;

/// External light fraction driving plant capture, in [minimum_light_fraction, 1].
/// This is the single definition shared by PlantGrowthSystem and the viewer
/// snapshot, so rendered daylight is the light plants actually receive.
[[nodiscard]] double solar_daylight(const PrimaryProductionConfig& config, double sim_time) noexcept;

/**
 * @brief Captures external light energy subject to mineral, water, and space limits.
 */
class PlantGrowthSystem final : public ISystem {
public:
    explicit PlantGrowthSystem(double nutrient_to_energy = 1.0) noexcept;
    PlantGrowthSystem(double solar_capture_scale,
                      PlantWaterEcologyConfig water_config,
                      PrimaryProductionConfig primary_production = {}) noexcept;

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        const auto& [solar, water, production] = *this;
        digest.fields(solar, water, production);
        return StateDigestCoverage::Covered;
    }

    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

    void set_conversion(double scale) noexcept { solar_capture_scale_ = scale; }

private:
    static constexpr std::string_view name_ = "plant_growth";
    double solar_capture_scale_{1.0};
    PlantWaterEcologyConfig water_config_{};
    PrimaryProductionConfig primary_production_{};
};

/**
 * @brief Handles stochastic plant seeding and offspring creation.
 */
class PlantSeedingSystem final : public ISystem {
public:
    struct Tuning {
        unsigned int seed{0xC0FFEEU};
        double update_interval_s{1.0};
        PlantWaterEcologyConfig establishment_water{};
    };

    PlantSeedingSystem() noexcept;
    explicit PlantSeedingSystem(Tuning tuning) noexcept;
    explicit PlantSeedingSystem(unsigned int seed) noexcept;

    void tick(SimulationContext& context) override;

    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;

    void reseed(unsigned int seed) noexcept { rng_.seed(seed); }

private:

    static constexpr std::string_view name_ = "plant_seeding";
    Tuning tuning_{};
    std::vector<double> pending_patch_seed_energy_{};
    std::mt19937 rng_;
};

/**
 * @brief Removes plants that have remained depleted past their cleanup delay.
 */
/// Germinates seeds carried in guts (fruit eaten in FeedingSystem). After its transit time a
/// packet is dropped at the carrier's position and establishes under the same site rules as
/// wind-dispersed seeds; its energy and nitrogen re-enter the ledger only if it takes root.
class SeedDispersalSystem final : public ISystem {
public:
    explicit SeedDispersalSystem(PlantWaterEcologyConfig establishment_water) noexcept
        : establishment_water_(establishment_water) {}

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        (void)digest;  // Stateless: packets live in GutSeedComponent.
        return StateDigestCoverage::Covered;
    }
    [[nodiscard]] std::string_view name() const noexcept override { return "seed_dispersal"; }

private:
    PlantWaterEcologyConfig establishment_water_{};
};

class PlantCleanupSystem final : public ISystem {
public:
    PlantCleanupSystem() = default;

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        // No private state; plant ages and cleanup timers live in ECS components.
        (void)digest;
        return StateDigestCoverage::Covered;
    }

    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "plant_cleanup";
};

}  // namespace evolution::sim
