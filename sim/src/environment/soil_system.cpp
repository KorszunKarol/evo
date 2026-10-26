#include "evolution/sim/environment/soil_system.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#ifdef TRACY_ENABLE
#include <tracy/Tracy.hpp>
#endif

#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/environment/environment_bootstrap.h"

namespace evolution::sim {

StateDigestCoverage SoilSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [diffusion, regeneration, day_length, interval, accumulated] = *this;
    digest.fields(diffusion, regeneration, day_length, interval, accumulated);
    return StateDigestCoverage::Covered;
}


SoilSystem::SoilSystem(double diffusion_scale, double regeneration_scale, double day_length) noexcept
    : diffusion_scale_(diffusion_scale),
      regeneration_scale_(regeneration_scale),
      day_length_(day_length) {}

double SoilSystem::compute_climate_multiplier(double sim_time) const noexcept {
    if (day_length_ <= 0.0) {
        return 1.0;
    }
    // Day/night multiplier: lerp(0.5, 1.2, 0.5*(1+cos(2π t / T_day)))
    const double phase = 2.0 * std::numbers::pi_v<double> * sim_time / day_length_;
    const double cosine = std::cos(phase);
    const double normalized = 0.5 * (1.0 + cosine);  // [0, 1]
    return 0.5 + normalized * 0.7;  // [0.5, 1.2]
}

void SoilSystem::tick(SimulationContext& context) {
#ifdef TRACY_ENABLE
    ZoneScopedN("SoilSystem");
#endif
    auto& world = context.world();
    const double dt = context.fixed_dt();

    accumulated_dt_ += dt;
    if (accumulated_dt_ < tick_interval_) {
        return;
    }
    const double soil_dt = accumulated_dt_;
    accumulated_dt_ = 0.0;

    const bool legacy_2d_enabled = world.soil_grid() != nullptr;

    if (legacy_2d_enabled) {
        if (auto* soil_ptr = world.soil_grid()) {
            auto& soil = *soil_ptr;
            auto* jobs = context.jobs();

            if (diffusion_scale_ > 0.0) {
#ifdef TRACY_ENABLE
                ZoneScopedN("SoilGrid::diffuse");
#endif
                if (jobs != nullptr) {
                    soil.diffuse(soil_dt * diffusion_scale_, *jobs);
                } else {
                    soil.diffuse(soil_dt * diffusion_scale_);
                }
            }

            if (regeneration_scale_ > 0.0) {
                const auto* biome_map = world.biome_map();
                if (biome_map != nullptr) {
#ifdef TRACY_ENABLE
                    ZoneScopedN("SoilGrid::regenerate_by_biome");
#endif
                    const double climate_mult = compute_climate_multiplier(context.simulation_time());
                    const double effective_mult = climate_mult * regeneration_scale_;

                    std::array<float, 4> scaled_regen_rates;
                    std::array<float, 4> biome_baselines;
                    for (std::size_t i = 0; i < 4; ++i) {
                        scaled_regen_rates[i] = soil.config().regeneration_rate *
                                                  kSoilBiomeRegenerationMultipliers[i] *
                                                  static_cast<float>(effective_mult);
                        biome_baselines[i] = std::min(
                            soil.config().max_nutrient,
                            soil.config().baseline_nutrient * kSoilBiomeBaselineMultipliers[i]);
                    }

                    if (jobs != nullptr) {
                        soil.regenerate_by_biome(
                            soil_dt, *biome_map, scaled_regen_rates, biome_baselines, 1.0, *jobs);
                    } else {
                        soil.regenerate_by_biome(
                            soil_dt, *biome_map, scaled_regen_rates, biome_baselines, 1.0);
                    }
                } else {
#ifdef TRACY_ENABLE
                    ZoneScopedN("SoilGrid::regenerate");
#endif
                    if (jobs != nullptr) {
                        soil.regenerate(soil_dt * regeneration_scale_, *jobs);
                    } else {
                        soil.regenerate(soil_dt * regeneration_scale_);
                    }
                }
            }
        }
    }

    if (auto* volume_ptr = world.soil_volume()) {
        auto& volume = *volume_ptr;
        auto* jobs = context.jobs();
        if (diffusion_scale_ > 0.0) {
            if (jobs != nullptr) {
                volume.diffuse(soil_dt * diffusion_scale_, *jobs);
            } else {
                volume.diffuse(soil_dt * diffusion_scale_);
            }
        }

        if (regeneration_scale_ > 0.0) {
            const auto* biome_map = world.biome_map();
            const double climate_mult = compute_climate_multiplier(context.simulation_time());
            const double effective_mult = climate_mult * regeneration_scale_;
            const double nitrogen_before = volume.total_nitrogen();
            if (jobs != nullptr) {
                volume.regenerate(soil_dt, biome_map, effective_mult, *jobs);
            } else {
                volume.regenerate(soil_dt, biome_map, effective_mult);
            }
            world.energy_economy().record_external_nitrogen_input(
                std::max(0.0, volume.total_nitrogen() - nitrogen_before));
        }
    }
}

}  // namespace evolution::sim
