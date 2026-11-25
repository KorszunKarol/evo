#pragma once

#include <entt/entity/fwd.hpp>

#include "evolution/sim/components/biomechanics_v2.h"

namespace evolution::sim {

struct HealthComponent;
struct MetabolismComponent;
class SimulationWorld;

void project_charge(const BiomechanicsV2& body, MetabolismComponent& metabolism);
void refresh_biomechanics(entt::registry& registry, entt::entity entity, BiomechanicsV2& body,
                          double basal_scale);
biomechanics_v2::Count accept_food(BiomechanicsV2& body, biomechanics_v2::TissuePortion food);
bool fund_biomechanics_birth(entt::registry& registry, SimulationWorld& world, entt::entity child,
                             entt::entity parent_a, entt::entity parent_b, double contribution_a,
                             double contribution_b);
void apply_wound(BiomechanicsV2& body, HealthComponent& health, biomechanics_v2::Count wound);
int mouth_service(std::uint64_t target, std::uint64_t& lock, double& carry, double grams);

}  // namespace evolution::sim
