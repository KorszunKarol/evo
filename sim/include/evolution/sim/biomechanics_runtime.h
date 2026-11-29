#pragma once

#include <entt/entity/fwd.hpp>

#include "evolution/sim/components/biomechanics_v2.h"

namespace evolution::sim {

struct ColliderComponent;
struct HealthComponent;
struct MetabolismComponent;
class SimulationWorld;

// Distance from the body origin down to its lowest support point.
double support_clearance(const ColliderComponent& collider) noexcept;
// Feet meet the bed only within this height above it: below it a body pushes on the ground
// (thrust, rearing, a jump); above it the body is afloat.
inline constexpr double kGroundContactTolerance = 0.25;

void project_charge(const BiomechanicsV2& body, MetabolismComponent& metabolism);
void refresh_biomechanics(entt::registry& registry, entt::entity entity, BiomechanicsV2& body,
                          double basal_scale);
// Swallowed grams join the body at rest. The caller refreshes the body before its next physics
// consumer, which conserves planar momentum and books the inelastic kinetic loss as heat.
biomechanics_v2::Count accept_food(BiomechanicsV2& body, biomechanics_v2::TissuePortion food);
bool fund_biomechanics_birth(entt::registry& registry, SimulationWorld& world, entt::entity child,
                             entt::entity parent_a, entt::entity parent_b, double contribution_a,
                             double contribution_b);
void apply_wound(BiomechanicsV2& body, HealthComponent& health, biomechanics_v2::Count wound);
int mouth_service(std::uint64_t target, std::uint64_t& lock, double& carry, double grams);

}  // namespace evolution::sim
