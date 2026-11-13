#include "evolution/sim/scent_system.h"

#include <algorithm>
#include <cmath>

#include <entt/entt.hpp>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/state_digest.h"

namespace evolution::sim {

double recent_meat_eu(const MeatIntakeComponent& intake, std::uint64_t tick, double fixed_dt,
                      double memory_s) noexcept {
    if (intake.recent_eu <= 0.0 || memory_s <= 0.0 || tick <= intake.tick_written) return intake.recent_eu;
    return intake.recent_eu * std::exp(-static_cast<double>(tick - intake.tick_written) * fixed_dt / memory_s);
}

double ScentSystem::meat_share(double plant_substrate_eu, double recent_meat_eu) noexcept {
    const double plant = std::max(0.0, plant_substrate_eu);
    const double meat = std::max(0.0, recent_meat_eu);
    return plant + meat > 1e-12 ? meat / (plant + meat) : 0.5;
}

ScentSystem::ScentSystem(const ScentConfig& config, int trail_width, int trail_depth, double fixed_dt)
    : config_(config), trail_width_(trail_width), trail_depth_(trail_depth), fixed_dt_(fixed_dt) {
    trail_.reset(trail_width_, trail_depth_, config_.trail_cell_m, config_.trail_half_life_s, fixed_dt_);
}

void ScentSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    if (!published_) {
        registry.ctx().insert_or_assign(ScentFieldsView{&trail_, &config_});
        published_ = true;
    }
    const std::uint64_t tick = context.tick_count();
    const double dt = context.fixed_dt();
    const auto* water = context.world().water_map();
    auto view = registry.view<TransformComponent, KinematicsComponent, MetabolismComponent>();
    for (auto [entity, transform, kinematics, metabolism] : view.each()) {
        (void)metabolism;
        if (water != nullptr && water->depth(transform.position.x, transform.position.z) >
                                    config_.max_trail_water_depth_m) {
            continue;
        }
        const double mass = kinematics.inverse_mass > 0.0 ? 1.0 / kinematics.inverse_mass : 0.0;
        const double amount = config_.emission_per_kg_s * mass * dt;
        if (!(amount > 0.0)) continue;
        const auto* gut = registry.try_get<DigestionComponent>(entity);
        const auto* meat = registry.try_get<MeatIntakeComponent>(entity);
        const double share = meat_share(gut != nullptr ? gut->total_substrate() : 0.0,
                                        meat != nullptr ? recent_meat_eu(*meat, tick, dt, config_.meat_memory_s) : 0.0);
        const Vec3 from = transform.position - kinematics.linear_velocity * dt;
        trail_.deposit_segment(TrailChannel::Plant, from, transform.position, amount * (1.0 - share), tick);
        trail_.deposit_segment(TrailChannel::Meat, from, transform.position, amount * share, tick);
    }
}

StateDigestCoverage ScentSystem::append_state_digest(StateDigestBuilder& digest) const {
    digest.fields(config_.enabled, config_.trail_cell_m, config_.trail_half_life_s, config_.emission_per_kg_s,
                  config_.max_trail_water_depth_m, config_.meat_memory_s, trail_width_, trail_depth_);
    trail_.append_state_digest(digest);
    return StateDigestCoverage::Covered;
}

}  // namespace evolution::sim
