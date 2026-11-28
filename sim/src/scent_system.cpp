#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/scent_system.h"

#include <algorithm>
#include <cmath>

#include <entt/entt.hpp>
#include <spdlog/spdlog.h>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/energy_economy.h"
#include "evolution/sim/scent_sensing.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/flora_v3_system.h"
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

ScentSystem::ScentSystem(const ScentConfig& config, double world_width_m, double world_depth_m, double fixed_dt,
                         std::uint64_t weather_seed)
    : config_(config), fixed_dt_(fixed_dt) {
    const auto cells = [](double extent, double cell) { return static_cast<int>(std::ceil(extent / cell)); };
    const double trail_cell = std::max(0.25, config_.trail_cell_m);
    trail_.reset(cells(world_width_m, trail_cell), cells(world_depth_m, trail_cell), trail_cell,
                 config_.trail_half_life_s, fixed_dt_);
    if (config_.air_enabled) {
        const double air_cell = std::max(1.0, config_.air_cell_m);
        air_.reset(cells(world_width_m, air_cell), cells(world_depth_m, air_cell), air_cell,
                   config_.air_mixing_depth_m, config_.air_diffusivity_m2_s, config_.air_loss_half_life_s);
        if (config_.two_scale_signals) {
            air_.set_channel_transport(AirChannel::Signal1, config_.signal1_transport);
            air_.set_channel_transport(AirChannel::Signal2, config_.signal2_transport);
        }
        if (config_.intermittent_wind) air_.enable_two_mode_wind(config_.two_mode_wind);
        wind_.reset(weather_seed, config_.wind_sigma_m_s, config_.wind_tau_s, config_.wind_update_s);
        air_step_ticks_ = std::max<std::uint64_t>(1, static_cast<std::uint64_t>(std::llround(config_.air_step_s / fixed_dt_)));
    }
}

void ScentSystem::publish(entt::registry& registry) const {
    registry.ctx().insert_or_assign(ScentFieldsView{&trail_, config_.air_enabled ? &air_ : nullptr,
                                                    config_.air_enabled ? &wind_ : nullptr, &config_});
}

void ScentSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    const std::uint64_t tick = context.tick_count();
    const double dt = context.fixed_dt();
    const auto* water = context.world().water_map();
    const auto* terrain = context.world().terrain();
    const bool step_air = config_.air_enabled && tick % air_step_ticks_ == 0;
    const double air_dt = static_cast<double>(air_step_ticks_) * dt;
    // Air: move what is already airborne, then add this tick's emissions.
    if (step_air) {
        wind_.advance_to(context.simulation_time());
        if (config_.intermittent_wind) {
            air_.step_two_mode(air_dt, context.simulation_time());
        } else {
            air_.step(air_dt, wind_.ux(), wind_.uz());
        }
    }
    // Emitters in ascending stable id, so overlapping deposits sum in one fixed order.
    emitters_.clear();
    auto view = registry.view<EntityStableIdComponent, TransformComponent, KinematicsComponent, MetabolismComponent>();
    for (auto [entity, stable, transform, kinematics, metabolism] : view.each()) {
        (void)transform, (void)kinematics, (void)metabolism;
        emitters_.push_back({stable.id, entity});
    }
    std::sort(emitters_.begin(), emitters_.end(), [](const Emitter& a, const Emitter& b) { return a.id < b.id; });
    const auto deep = [&](const Vec3& p) {
        return water != nullptr && water->depth(p.x, p.z) > config_.max_trail_water_depth_m;
    };
    current_positions_.clear();
    current_positions_.reserve(emitters_.size());
    std::size_t prev = 0;
    for (const Emitter& e : emitters_) {
        const auto& transform = registry.get<TransformComponent>(e.entity);
        const auto& kinematics = registry.get<KinematicsComponent>(e.entity);
        current_positions_.emplace_back(e.id, transform.position);
        while (prev < previous_positions_.size() && previous_positions_[prev].first < e.id) ++prev;
        const bool has_previous = prev < previous_positions_.size() && previous_positions_[prev].first == e.id;
        const auto* gut = registry.try_get<DigestionComponent>(e.entity);
        const auto* meat = registry.try_get<MeatIntakeComponent>(e.entity);
        double plant_eu = gut != nullptr ? gut->total_substrate() : 0.0;
        if (const auto* body = registry.try_get<BiomechanicsV2>(e.entity);
            body != nullptr && body->recent_plant_eu > 0.0) {
            const double decay = (config_.meat_memory_s > 0.0 && tick > body->plant_intake_tick)
                ? std::exp(-static_cast<double>(tick - body->plant_intake_tick) * dt / config_.meat_memory_s)
                : 1.0;
            plant_eu += body->recent_plant_eu * decay;
        }
        const double share = meat_share(plant_eu,
                                        meat != nullptr ? recent_meat_eu(*meat, tick, dt, config_.meat_memory_s) : 0.0);
        const double mass = kinematics.inverse_mass > 0.0 ? 1.0 / kinematics.inverse_mass : 0.0;
        if (config_.air_enabled) {
            const double air_amount = config_.air_emission_per_kg_s * mass * dt;
            air_.deposit(AirChannel::Plant, transform.position.x, transform.position.z, air_amount * (1.0 - share));
            air_.deposit(AirChannel::Meat, transform.position.x, transform.position.z, air_amount * share);
            // Brain-chosen signals: emitted to the air and paid for from the animal's energy.
            if (const auto* signals = registry.try_get<SignalEmissionComponent>(e.entity)) {
                auto& metabolism = registry.get<MetabolismComponent>(e.entity);
                const double level = static_cast<double>(signals->signal1) + static_cast<double>(signals->signal2);
                const double requested = config_.signal_cost_eu_s * level * dt;
                double cost = std::min(std::max(0.0, metabolism.energy), requested);
                double paid = level > 0.0 ? cost / requested : 0.0;
                if (auto* body = registry.try_get<BiomechanicsV2>(e.entity)) {
                    const auto debit = std::min(body->budget.charge_uJ,
                        static_cast<biomechanics_v2::Count>(std::ceil(requested * biomechanics_v2::uJ_per_energy_unit)));
                    body->budget.charge_uJ -= debit;
                    body->heat_uJ += debit;
                    project_charge(*body, metabolism);
                    cost = biomechanics_v2::energy_units(debit);
                    paid = requested > 0.0 ? std::min(1.0, cost / requested) : 0.0;
                } else {
                    metabolism.energy -= cost;
                }
                signal_energy_paid_ += cost;
                air_.deposit(AirChannel::Signal1, transform.position.x, transform.position.z,
                             config_.signal_emission_units_s * signals->signal1 * paid * dt);
                air_.deposit(AirChannel::Signal2, transform.position.x, transform.position.z,
                             config_.signal_emission_units_s * signals->signal2 * paid * dt);
            }
        }
        // A trail needs the actual step taken this tick, on the ground, with both ends dry.
        // A newborn's first tick lays nothing.
        if (!has_previous) continue;
        const Vec3& from = previous_positions_[prev].second;
        // Gap between the collider's lowest point and the ground; over 0.2 m is off the ground.
        double bottom_offset = 0.0;
        if (const auto* collider = registry.try_get<ColliderComponent>(e.entity)) {
            const double half = collider->type == ShapeType::Aabb       ? collider->aabb.half_extents.y
                                : collider->type == ShapeType::CapsuleY ? collider->capsule.half_height + collider->capsule.radius
                                                                        : collider->sphere.radius;
            bottom_offset = collider->offset.y - half;
        }
        const double height_above =
            terrain == nullptr ? 0.0
                               : transform.position.y + bottom_offset -
                                     terrain->height(transform.position.x, transform.position.z);
        if (height_above >= 0.2) {
            ++skipped_airborne_;
            continue;
        }
        if (deep(from) || deep(transform.position)) {
            ++skipped_water_;
            continue;
        }
        ++trail_steps_;
        grounded_height_sum_ += height_above;
        const double amount = config_.emission_per_kg_s * mass * dt;
        trail_.deposit_segment(TrailChannel::Plant, from, transform.position, amount * (1.0 - share), tick);
        trail_.deposit_segment(TrailChannel::Meat, from, transform.position, amount * share, tick);
    }
    previous_positions_.swap(current_positions_);
    // Carcasses smell of meat, in proportion to the meat left on them.
    if (config_.air_enabled) {
        if (const auto* carcasses = registry.ctx().find<CarcassField*>()) {
            for (const Carcass& c : (*carcasses)->carcasses) {
                air_.deposit(AirChannel::Meat, c.position.x, c.position.z,
                             config_.air_emission_per_kg_s * c.energy / (*carcasses)->config.energy_per_kg * dt);
            }
        }
    }
    if (step_air) {
        if (const auto* flora_view = registry.ctx().find<FloraV3View>();
            flora_view != nullptr && flora_view->world != nullptr) {
            const auto& flora = *flora_view->world;
            // Scent is a tracer. Foliage and attached ripe fruit remain in the FloraV3 ledger.
            const double emission_per_g = 0.05 * config_.air_emission_per_kg_s * 0.001 * air_dt;
            for (std::size_t seat = 0; seat < flora.plants.size(); ++seat) {
                const auto& plant = flora.plants[seat];
                if (plant.id == 0) continue;
                const int ripe_flesh = plant.embryo > 0 ? plant.flesh : 0;
                const double scent_g = flora_v3::leaf_lots(plant) + 2.0 * ripe_flesh;
                if (scent_g <= 0.0) continue;
                const auto anchor = static_cast<int>(seat);
                air_.deposit(AirChannel::Plant, flora.anchor_x(anchor), flora.anchor_z(anchor),
                             emission_per_g * scent_g);
            }
        }
    }
    context.world().energy_economy().record_storage_effect(EnergyFlowKind::MetabolicDissipation,
                                                           -(signal_energy_paid_ - signal_energy_booked_));
    signal_energy_booked_ = signal_energy_paid_;
    if (tick > 0 && tick % 1800 == 0) {
        spdlog::info("[scent t={:.1f}s] trail_steps={} skipped_airborne={} skipped_water={} mean_height_above={:.3f} "
                     "trail_plant={:.2f}/{:.2f} trail_meat={:.2f}/{:.2f} air_plant={:.2f}+{:.2f}+{:.2f}/{:.2f} "
                     "wind={:.2f},{:.2f} signal_eu={:.3f} air_s1={:.3f} air_s2={:.3f}",
                     context.simulation_time(), trail_steps_, skipped_airborne_, skipped_water_,
                     trail_steps_ > 0 ? grounded_height_sum_ / static_cast<double>(trail_steps_) : 0.0,
                     trail_.stock(TrailChannel::Plant, tick), trail_.deposited(TrailChannel::Plant),
                     trail_.stock(TrailChannel::Meat, tick), trail_.deposited(TrailChannel::Meat),
                     air_.stock(AirChannel::Plant), air_.lost(AirChannel::Plant), air_.outflow(AirChannel::Plant),
                     air_.emitted(AirChannel::Plant), wind_.ux(), wind_.uz(), signal_energy_paid_,
                     air_.emitted(AirChannel::Signal1), air_.emitted(AirChannel::Signal2));
    }
}

StateDigestCoverage ScentSystem::append_state_digest(StateDigestBuilder& digest) const {
    digest.fields(config_.enabled, config_.trail_cell_m, config_.trail_half_life_s, config_.emission_per_kg_s,
                  config_.max_trail_water_depth_m, config_.meat_memory_s, config_.air_enabled, air_step_ticks_);
    // Everything else that changes future outcomes (Astra review 2, P5).
    digest.fields(config_.air_cell_m, config_.air_mixing_depth_m, config_.air_emission_per_kg_s,
                  config_.air_diffusivity_m2_s, config_.air_loss_half_life_s, config_.air_step_s,
                  config_.wind_sigma_m_s, config_.wind_tau_s, config_.wind_update_s,
                  config_.founder_seeded, config_.mask_inputs, config_.signal_emission_units_s,
                  config_.signal_cost_eu_s);
    // Hashed only when switched on, so digests with all three off stay byte-identical.
    if (config_.two_scale_signals || config_.intermittent_wind || config_.fold_change_scent) {
        const auto& s1 = config_.signal1_transport;
        const auto& s2 = config_.signal2_transport;
        const auto& w = config_.two_mode_wind;
        digest.fields(config_.two_scale_signals, s1.diffusivity_m2_s, s1.loss_half_life_s, s1.wind_weight,
                      s2.diffusivity_m2_s, s2.loss_half_life_s, s2.wind_weight, config_.intermittent_wind,
                      w.speed_m_s, w.period_s, w.wavelength_m, w.cross_amplitude, w.phase_rad,
                      config_.fold_change_scent, config_.fold_change_tau_s);
    }
    trail_.append_state_digest(digest);
    for (const auto& [id, p] : previous_positions_) digest.fields(id, p.x, p.y, p.z);
    digest.fields(signal_energy_paid_);
    if (config_.air_enabled) {
        air_.append_state_digest(digest);
        wind_.append_state_digest(digest);
    }
    return StateDigestCoverage::Covered;
}

}  // namespace evolution::sim
