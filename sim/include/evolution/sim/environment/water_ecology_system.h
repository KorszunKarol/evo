#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "evolution/sim/scenario.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class WaterMap;

class SoilWaterSystem final : public ISystem {
public:
    explicit SoilWaterSystem(PlantWaterEcologyConfig config) noexcept : config_(config) {}

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        const auto& [config, tick, water_map, revision, width, depth, voxel_size, cache] = *this;
        // Replacements advance the world revision, so pointer addresses are unnecessary.
        digest.fields(config, tick, water_map != nullptr, revision, width, depth, voxel_size, cache);
        return StateDigestCoverage::Covered;
    }
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "soil_water";
    PlantWaterEcologyConfig config_{};
    std::uint64_t tick_index_{0};
    const WaterMap* cached_water_map_{nullptr};
    std::uint64_t cached_water_map_revision_{0};
    int cached_width_{0};
    int cached_depth_{0};
    double cached_voxel_size_{0.0};
    std::vector<double> water_access_cache_{};
};

class HydrationSystem final : public ISystem {
public:
    explicit HydrationSystem(CreatureHydrationConfig config) noexcept : config_(config) {}

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        const auto& [config] = *this;
        digest.add(config);
        return StateDigestCoverage::Covered;
    }
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "hydration";
    CreatureHydrationConfig config_{};
};

}  // namespace evolution::sim
