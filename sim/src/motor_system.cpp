#include "evolution/sim/motor_system.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "evolution/sim/environment/environment.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

[[nodiscard]] double EstimateOnGround(const TransformComponent& transform) noexcept {
    return (transform.position.y < 0.1) ? 1.0 : 0.0;
}

[[nodiscard]] double ClampEnergy(double value, double max_value) noexcept {
    return std::clamp(value, 0.0, max_value);
}

[[nodiscard]] double planar_length_sq(const Vec3& v) noexcept {
    return v.x * v.x + v.z * v.z;
}

}  // namespace

MotorSystem::MotorSystem(double impulse_scale, double jump_impulse, double brain_blend) noexcept
    : impulse_scale_(impulse_scale), jump_impulse_(jump_impulse), brain_blend_(std::clamp(brain_blend, 0.0, 1.0)) {}

void MotorSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    auto& decisions = context.decisions();
    auto view = registry.view<KinematicsComponent,
                               MetabolismComponent,
                               TransformComponent>();

    for (auto entity : view) {
        auto& kinematics = view.get<KinematicsComponent>(entity);
        auto& metabolism = view.get<MetabolismComponent>(entity);
        const auto& transform = view.get<TransformComponent>(entity);

        const auto* decision = decisions.try_get(entity);
        double impulse_x = decision ? decision->impulse_x : 0.0;
        double impulse_z = decision ? decision->impulse_z : 0.0;
        bool want_jump = decision ? decision->jump : false;
        bool want_eat = decision ? decision->eat : false;
        bool want_attack = decision ? decision->attack : false;

        if (const auto* diet = registry.try_get<DietComponent>(entity);
            diet != nullptr && diet->type == DietType::Herbivore) {
            // In honest mode (brain_blend == 1.0) the brain fully controls steering and eat.
            // Skip the hardcoded foraging query — it would be blended away anyway.
            auto* feeding = registry.try_get<FeedingIntent>(entity);
            if (brain_blend_ < 1.0 - 1e-9 &&
                feeding != nullptr && metabolism.energy + 1e-6 < metabolism.max_energy) {
                if (const auto* plant_index = world.plant_spatial_index();
                    plant_index != nullptr) {
                    entt::entity nearest_plant = entt::null;
                    double nearest_dist_sq = std::numeric_limits<double>::max();
                    constexpr double kForageRadius = 96.0;
                    plant_index->for_each_in_radius(
                        registry,
                        transform.position,
                        kForageRadius,
                        [&](entt::entity plant_entity, double dist_sq) {
                            auto* plant = registry.try_get<PlantComponent>(plant_entity);
                            if (plant == nullptr || !plant->alive) {
                                return;
                            }
                            if (dist_sq < nearest_dist_sq) {
                                nearest_dist_sq = dist_sq;
                                nearest_plant = plant_entity;
                            }
                        });

                    if (nearest_plant != entt::null) {
                        const auto* plant_transform = registry.try_get<TransformComponent>(nearest_plant);
                        const auto* plant = registry.try_get<PlantComponent>(nearest_plant);
                        if (plant_transform != nullptr && plant != nullptr) {
                            const Vec3 delta = plant_transform->position - transform.position;
                            const double len_sq = planar_length_sq(delta);
                            const double len = std::sqrt(std::max(0.0, len_sq));
                            const double contact_distance = feeding->reach + plant->radius + 0.2;
                            if (len <= contact_distance) {
                                impulse_x = 0.0;
                                impulse_z = 0.0;
                                kinematics.linear_velocity.x *= 0.55;
                                kinematics.linear_velocity.z *= 0.55;
                            } else if (len_sq > 1e-9) {
                                const double inv_len = 1.0 / std::sqrt(len_sq);
                                const double forage_x = delta.x * inv_len;
                                const double forage_z = delta.z * inv_len;
                                const double blend = brain_blend_;
                                impulse_x = impulse_x * blend + forage_x * (1.0 - blend);
                                impulse_z = impulse_z * blend + forage_z * (1.0 - blend);
                            }
                            want_eat = true;
                        }
                    }
                }
            }
        } else if (diet != nullptr && diet->type == DietType::Carnivore) {
            if (metabolism.energy + 1e-6 < metabolism.max_energy) {
                if (const auto* pursuit = registry.try_get<PursuitComponent>(entity);
                    pursuit != nullptr && pursuit->target_entity != entt::null &&
                    registry.valid(pursuit->target_entity)) {
                    if (const auto* combat = registry.try_get<CombatComponent>(entity)) {
                        if (const auto* target_transform = registry.try_get<TransformComponent>(pursuit->target_entity)) {
                            const Vec3 delta = target_transform->position - transform.position;
                            const double len_sq = planar_length_sq(delta);
                            const double len = std::sqrt(std::max(0.0, len_sq));
                            const double attack_dist = std::max(0.1, combat->attack_reach);
                            if (len <= attack_dist) {
                                impulse_x = 0.0;
                                impulse_z = 0.0;
                                kinematics.linear_velocity.x *= 0.55;
                                kinematics.linear_velocity.z *= 0.55;
                            } else if (len_sq > 1e-9) {
                                const double inv_len = 1.0 / std::sqrt(len_sq);
                                const double prey_x = delta.x * inv_len;
                                const double prey_z = delta.z * inv_len;
                                const double blend = brain_blend_;
                                impulse_x = impulse_x * blend + prey_x * (1.0 - blend);
                                impulse_z = impulse_z * blend + prey_z * (1.0 - blend);
                            }
                            want_attack = true;
                        }
                    }
                }
            }
        }

        const double inverse_mass = kinematics.inverse_mass;
        const double mass = (inverse_mass > 1e-8) ? 1.0 / inverse_mass : 0.0;

        sim::Vec3 planar_force{impulse_x * impulse_scale_ * mass, 0.0,
                               impulse_z * impulse_scale_ * mass};
        kinematics.accumulated_force += planar_force;

        bool jump_applied = false;
        if (want_jump && EstimateOnGround(transform) > 0.5) {
            const double jump_force = jump_impulse_ * mass;
            kinematics.accumulated_force += sim::Vec3{0.0, jump_force, 0.0};
            jump_applied = true;
        }

        const double planar_magnitude = std::sqrt(planar_force.x * planar_force.x +
                                                  planar_force.z * planar_force.z);
        const double move_cost = planar_magnitude * 0.01;
        const double jump_cost = jump_applied ? 5.0 : 0.0;
        const double total_cost = (move_cost + jump_cost) * context.fixed_dt();

        metabolism.energy = ClampEnergy(metabolism.energy - total_cost, metabolism.max_energy);

        if (auto* telemetry = world.telemetry_system(); telemetry != nullptr) {
            ActuationData ad;
            ad.entity_id = static_cast<std::uint32_t>(entity);
            ad.force_x = static_cast<float>(planar_force.x);
            ad.force_z = static_cast<float>(planar_force.z);
            ad.movement_cost = static_cast<float>(total_cost);
            ad.jumped = jump_applied;
            if (const auto* g = registry.try_get<GenomeHandleComponent>(entity)) {
                ad.genome_id = g->id;
            }
            telemetry->emit_actuation(context.simulation_time(), ad);
        }

        if (auto* feeding = registry.try_get<FeedingIntent>(entity)) {
            feeding->request_eat = feeding->request_eat || want_eat;
        }

        if (auto* debug_actuation = registry.try_get<ActuationComponent>(entity)) {
            debug_actuation->impulse_x = 0.0;
            debug_actuation->impulse_z = 0.0;
            debug_actuation->jump = false;
            debug_actuation->eat = false;
            debug_actuation->attack = false;
            debug_actuation->update_skip = 0;
        }
    }
}

}  // namespace evolution::sim
