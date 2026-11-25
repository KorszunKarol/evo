#pragma once

#include <entt/entity/fwd.hpp>

#include "evolution/sim/perception/raw_optics.h"


namespace evolution::sim {

class BiomeMap;
class SimulationContext;
class Terrain;
struct Vec3;

double optical_body_radius(const entt::registry& registry, entt::entity entity);
bool optical_contact_visible(const Terrain* terrain, const Vec3& from, const Vec3& to);
OpticalPorts expose_contact(const OpticalGenomeV1& observer, const OpticalGenomeV1& target,
                            OpticalTickets tickets);
OpticalPorts expose_oral_contact(const OpticalGenomeV1& observer, const OpticalGenomeV1& target,
                                 OpticalTickets tickets, const BiomeMap* biomes,
                                 const Vec3& position, const Vec3& contact, double target_radius);
void sample_raw_optics(SimulationContext& context, std::uint32_t interval_ticks,
                       std::uint32_t bucket_salt, std::size_t parallel_min_entities,
                       std::size_t parallel_grain_size);

}  // namespace evolution::sim
