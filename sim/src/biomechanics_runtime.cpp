#include "evolution/sim/biomechanics_runtime.h"

#include <algorithm>
#include <cmath>
#include <entt/entity/registry.hpp>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/simulation_world.h"

namespace evolution::sim {
namespace bio = biomechanics_v2;

void project_charge(const BiomechanicsV2& body, MetabolismComponent& metabolism) {
    metabolism.energy = bio::energy_units(body.budget.charge_uJ);
}

void refresh_biomechanics(entt::registry& registry, entt::entity entity, BiomechanicsV2& body,
                          double basal_scale) {
    const auto previous = body.shape;
    if (body.has_plan) {
        body.geometry = bio::develop(body.budget, body.plan, body.food_g);
        body.shape = bio::express(body.budget, body.geometry, body.food_g);
    } else {
        body.shape = bio::express(body.budget, body.food_g);
    }
    auto& kinematics = registry.get<KinematicsComponent>(entity);
    if (previous.kg > 0.0 && (body.shape.kg != previous.kg || body.shape.inertia != previous.inertia)) {
        // Incoming material starts at rest; outgoing material leaves at the body's speed. Each
        // factor is inelastic on its own, so the kinetic change is a nonnegative heat.
        const double mass_ratio = std::min(1.0, previous.kg / body.shape.kg);
        kinematics.linear_velocity.x *= mass_ratio;
        kinematics.linear_velocity.z *= mass_ratio;
        body.yaw_rate *= std::min(1.0, previous.inertia / body.shape.inertia);
        const auto kinetic = bio::kinetic(
            body.shape,
            {.vx = kinematics.linear_velocity.x, .vy = kinematics.linear_velocity.z, .omega = body.yaw_rate});
        body.heat_uJ += body.kinetic_uJ - kinetic;
        body.kinetic_uJ = kinetic;
    }
    kinematics.inverse_mass = 1.0 / body.shape.kg;
    if (auto* lifecycle = registry.try_get<LifecycleComponent>(entity)) {
        lifecycle->size_scale = 1.0;
    }
    auto& collider = registry.get<ColliderComponent>(entity);
    auto& morphology = registry.get<MorphologyComponent>(entity);
    auto& feeding = registry.get<FeedingIntent>(entity);
    collider.type = ShapeType::Sphere;
    collider.sphere.radius = body.shape.width * .5;
    if (body.has_plan) {
        const auto& geometry = body.geometry;
        // The trunk-sized support sphere sits on the ground while the origin stays on the trunk
        // centreline: support clearance (radius - offset.y) is the hip plus half the trunk.
        collider.offset = {0.0, -geometry.hip_m, 0.0};
        morphology.length = geometry.length_m;
        morphology.width = geometry.trunk_width_m;
        morphology.height = geometry.head_top_m;
        morphology.trunk_length = geometry.trunk_length_m;
        morphology.max_girth = geometry.trunk_width_m;
        morphology.hip_height = geometry.hip_m;
        morphology.neck_length = geometry.neck_m;
        morphology.tail_length = geometry.tail_m;
        feeding.reach = geometry.reach_forward_m;
    } else {
        const double length = .28 * std::cbrt(body.shape.kg);
        collider.offset = {};
        morphology.length = length;
        morphology.width = body.shape.width;
        morphology.height = body.shape.width;
        feeding.reach = length * .5;
    }
    auto& metabolism = registry.get<MetabolismComponent>(entity);
    metabolism.max_energy = bio::energy_units(bio::capacity(body.budget.grams, body.budget.allocation));
    metabolism.basal_rate = body.shape.basal * basal_scale / 1000.0;
    project_charge(body, metabolism);
    if (auto* locomotion = registry.try_get<LocomotionTraitsComponent>(entity)) {
        locomotion->max_speed = body.shape.terminal;
    }
    auto& health = registry.get<HealthComponent>(entity);
    const double damage = previous.kg > 0.0 ? health.max_health - health.health : 0.0;
    // Only tissue can be wounded and healed: retained food is carried mass, not structure.
    health.max_health = 19.0 * ((body.budget.grams + body.budget.brood_g) * 0.001);
    health.health = std::max(0.0, health.max_health - damage);
}

bool fund_biomechanics_birth(entt::registry& registry, SimulationWorld& world, entt::entity child,
                             entt::entity parent_a, entt::entity parent_b, double contribution_a,
                             double contribution_b) {
    auto& newborn = registry.get<BiomechanicsV2>(child);
    auto* a = registry.try_get<BiomechanicsV2>(parent_a);
    auto* b = parent_b == entt::null ? nullptr : registry.try_get<BiomechanicsV2>(parent_b);
    if (a == nullptr || (parent_b != entt::null && b == nullptr)) return false;
    int grams_a = newborn.birth_g;
    int grams_b = 0;
    if (b != nullptr) {
        if (a->budget.brood_g + b->budget.brood_g < newborn.birth_g) return false;
        // Each parent pays half the newborn; the parent with the lower stable id pays an odd
        // gram, and either covers what the other's brood lacks.
        const auto stable_id = [&](entt::entity parent) {
            const auto* stable = registry.try_get<EntityStableIdComponent>(parent);
            return stable != nullptr && stable->id != 0 ? stable->id
                                                        : static_cast<EntityStableId>(entt::to_integral(parent));
        };
        const int odd_gram_to_a = stable_id(parent_a) < stable_id(parent_b) ? 1 : 0;
        grams_a = std::min((newborn.birth_g + odd_gram_to_a) / 2, a->budget.brood_g);
        grams_b = std::min(newborn.birth_g - grams_a, b->budget.brood_g);
        grams_a = newborn.birth_g - grams_b;
    } else if (a->budget.brood_g < newborn.birth_g) {
        return false;
    }
    const auto request_a = std::max<bio::Count>(0, bio::microjoules(contribution_a));
    const auto request_b = std::max<bio::Count>(0, bio::microjoules(contribution_b));
    const auto charge_capacity = bio::capacity(newborn.birth_g, newborn.budget.allocation);
    const auto charge_a = std::min({request_a, a->budget.charge_uJ, charge_capacity});
    const auto charge_b =
        b != nullptr ? std::min({request_b, b->budget.charge_uJ, charge_capacity - charge_a}) : 0;
    if (charge_a + charge_b <= 0) return false;
    const auto* tuning = world.evolution_tuning();
    const double basal_scale = tuning != nullptr ? tuning->basal_rate_scale : EvolutionTuning{}.basal_rate_scale;
    auto& newborn_nitrogen = registry.get<DigestionComponent>(child).nitrogen_by_plant_species[0];
    const auto transfer = [&](entt::entity parent, BiomechanicsV2& body, int grams, bio::Count charge) {
        auto& nitrogen = registry.get<DigestionComponent>(parent).nitrogen_by_plant_species[0];
        const double part = nitrogen * grams / (body.budget.grams + body.budget.brood_g + body.food_g);
        nitrogen -= part;
        newborn_nitrogen += part;
        body.budget.brood_g -= grams;
        body.budget.charge_uJ -= charge;
        refresh_biomechanics(registry, parent, body, basal_scale);
    };
    transfer(parent_a, *a, grams_a, charge_a);
    if (b != nullptr) transfer(parent_b, *b, grams_b, charge_b);
    newborn.budget.charge_uJ = charge_a + charge_b;
    world.energy_economy().record_reproductive_investment(bio::energy_units(charge_a + charge_b));
    refresh_biomechanics(registry, child, newborn, basal_scale);
    return true;
}

double support_clearance(const ColliderComponent& collider) noexcept {
    double half_height = collider.sphere.radius;
    if (collider.type == ShapeType::Aabb) {
        half_height = collider.aabb.half_extents.y;
    } else if (collider.type == ShapeType::CapsuleY) {
        half_height = collider.capsule.half_height + collider.capsule.radius;
    }
    return half_height - collider.offset.y;
}

bio::Count accept_food(BiomechanicsV2& body, bio::TissuePortion food) {
    const auto room = bio::capacity(body.budget.grams, body.budget.allocation) - body.budget.charge_uJ;
    const auto absorbed = std::min(room, food.energy_uJ);
    body.budget.charge_uJ += absorbed;
    body.food_g += food.grams;
    body.heat_uJ += food.energy_uJ - absorbed;
    return absorbed;
}

void apply_wound(BiomechanicsV2& body, HealthComponent& health, bio::Count wound) {
    body.wound_uJ += wound;
    health.health =
        std::clamp(health.health - static_cast<double>(wound) / bio::per_joule, 0.0, health.max_health);
}

int mouth_service(std::uint64_t target, std::uint64_t& lock, double& carry, double grams) {
    if (target != lock) {
        lock = target;
        carry = 0.0;
    }
    carry += grams;
    const int bite = static_cast<int>(carry);
    carry -= bite;
    return bite;
}

}  // namespace evolution::sim
