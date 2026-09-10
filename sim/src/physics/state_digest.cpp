#include "evolution/sim/physics_system.h"
#include "evolution/sim/physics/simple_backend.h"

namespace evolution::sim {

StateDigestCoverage PhysicsSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [backend, stats] = *this;
    (void)stats;
    return backend->append_state_digest(digest)
        ? StateDigestCoverage::Covered : StateDigestCoverage::Uncovered;
}

bool SimplePhysicsBackend::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [config, gravity, terrain, spatial, bodies, pairs, manifolds,
                 events, previous, keys, stats, jobs] = *this;
    const auto& [initial_gravity, ground, core, heightfield] = config;
    const auto& [cell, iterations, baumgarte, slop] = core;
    // sync/step rebuild these caches before use. Terrain is separately covered
    // by the world; events have already been consumed into ECS contact sense.
    (void)terrain;
    (void)spatial;
    (void)bodies;
    (void)pairs;
    (void)manifolds;
    (void)events;
    (void)stats;
    (void)jobs;
    digest.fields(initial_gravity, ground, cell, iterations, baumgarte, slop,
                  heightfield, gravity.x, gravity.y, gravity.z, keys);
    digest.add(static_cast<std::uint64_t>(previous.size()));
    for (const auto& event : previous) {
        const auto& [a, b, begin, stay, end, normal, point, penetration, impulse] = event;
        digest.fields(a, b, begin, stay, end, normal.x, normal.y, normal.z,
                      point.x, point.y, point.z, penetration, impulse);
    }
    return true;
}

}  // namespace evolution::sim
