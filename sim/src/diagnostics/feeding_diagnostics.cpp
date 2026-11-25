#include "feeding_diagnostics.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>

#include <entt/entt.hpp>
#include <spdlog/spdlog.h>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/plant_genetics.h"
#include "evolution/sim/environment/plant_spatial_query.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"

namespace evolution::sim::diagnostics {

void LogFeedingDebug(const FeedingDebugSample& sample) {
    const double avg_nearest_plant = sample.herbivore_nearest_plant_samples > 0
                                         ? sample.herbivore_nearest_plant_sum /
                                               static_cast<double>(sample.herbivore_nearest_plant_samples)
                                         : -1.0;
    spdlog::info("[feeding-debug t={:.2f}] actors={} herbivores={} carnivores={} non_finite_pos={} hungry={} fed_count={} transferred={:.6f} plant_seen={} plant_in_reach={} avg_nearest_plant={:.3f} nearest_miss={} herb_x=[{:.2f},{:.2f}] herb_z=[{:.2f},{:.2f}] plant_index={} creature_index={}",
                 sample.sim_time,
                 sample.actor_count,
                 sample.herbivore_actor_count,
                 sample.carnivore_actor_count,
                 sample.non_finite_position_count,
                 sample.hungry_count,
                 sample.fed_count,
                 sample.transferred,
                 sample.plant_candidates_seen,
                 sample.plant_candidates_in_reach,
                 avg_nearest_plant,
                 sample.herbivore_nearest_plant_miss,
                 std::isfinite(sample.herbivore_min_x) ? sample.herbivore_min_x : -1.0,
                 std::isfinite(sample.herbivore_max_x) ? sample.herbivore_max_x : -1.0,
                 std::isfinite(sample.herbivore_min_z) ? sample.herbivore_min_z : -1.0,
                 std::isfinite(sample.herbivore_max_z) ? sample.herbivore_max_z : -1.0,
                 sample.has_plant_index ? "yes" : "no",
                 sample.has_creature_index ? "yes" : "no");
}

/// EVOL_FEED_TRACE=<csv path>: every 30 ticks, one row per herbivore with what it could bite at
/// that instant (individual harm per EU, as feeding computes it). Log only; reads, never writes.
void TraceHerbivoreAccess(entt::registry& registry, SimulationContext& context, const PlantSpatialIndex& plants) {
    static std::ofstream* out = [] {
        const char* path = std::getenv("EVOL_FEED_TRACE");
        if (path == nullptr || *path == '\0') return static_cast<std::ofstream*>(nullptr);
        auto* f = new std::ofstream(path);
        *f << "t,id,energy,max_energy,gut_room,adult,eat,n_reach,nearest_harm,nearest_energy,safe_eu,harmful_eu,"
              "health,speed,safe_dist,safe_within10\n";
        return f;
    }();
    if (out == nullptr || context.tick_count() % 30 != 0) return;
    const auto& world = context.world();
    const auto* species = world.plant_species_registry();
    static const PlantSpeciesTraits fallback{};
    const double t = context.simulation_time();
    for (auto [e, diet, transform, intent, metabolism, eco] :
         registry.view<DietComponent, TransformComponent, FeedingIntent, MetabolismComponent, EcologicalTraitComponent>()
             .each()) {
        if (diet.type != DietType::Herbivore) continue;
        const auto* digestion = registry.try_get<DigestionComponent>(e);
        const auto* stable = registry.try_get<EntityStableIdComponent>(e);
        const auto* life = registry.try_get<LifecycleComponent>(e);
        const auto* health = registry.try_get<HealthComponent>(e);
        const auto* decision = context.decisions().try_get(e);
        double nearest_sq = std::numeric_limits<double>::max(), nearest_harm = -1.0, nearest_energy = 0.0;
        double safe = 0.0, harmful = 0.0, safe_dist = -1.0, safe_within10 = 0.0;
        int n = 0;
        plants.for_each_entity_in_radius(registry, transform.position, 10.0, [&](entt::entity pe, double dist_sq) {
            const auto* plant = registry.try_get<PlantComponent>(pe);
            if (plant == nullptr || !plant->alive || plant->energy < 0.5) return;
            const auto* own = registry.try_get<PlantTraitsComponent>(pe);
            const PlantSpeciesTraits& tr = own != nullptr ? own->ecology
                                           : (species != nullptr ? species->get(plant->species_id).traits : fallback);
            const double harm = std::max(0.0, tr.toxicity) * std::max(0.0, tr.toxicity - eco.detox_capacity) +
                                std::max(0.0, tr.thorn_damage) * std::max(0.0, 1.0 - eco.armor);
            if (harm >= 0.02) return;
            safe_within10 += plant->energy;
            const double d = std::sqrt(dist_sq);
            if (safe_dist < 0.0 || d < safe_dist) safe_dist = d;
        });
        plants.for_each_entity_in_radius(registry, transform.position, intent.reach + 2.0,
            [&](entt::entity pe, double dist_sq) {
                const auto* plant = registry.try_get<PlantComponent>(pe);
                if (plant == nullptr || !plant->alive || plant->energy <= 1e-9) return;
                const double limit = intent.reach + plant->radius;
                if (dist_sq > limit * limit) return;
                const auto* own = registry.try_get<PlantTraitsComponent>(pe);
                const PlantSpeciesTraits& tr = own != nullptr ? own->ecology
                                               : (species != nullptr ? species->get(plant->species_id).traits : fallback);
                const double harm = std::max(0.0, tr.toxicity) * std::max(0.0, tr.toxicity - eco.detox_capacity) +
                                    std::max(0.0, tr.thorn_damage) * std::max(0.0, 1.0 - eco.armor);
                ++n;
                (harm < 0.02 ? safe : harmful) += plant->energy;
                if (dist_sq < nearest_sq) {
                    nearest_sq = dist_sq;
                    nearest_harm = harm;
                    nearest_energy = plant->energy;
                }
            });
        *out << t << ',' << (stable != nullptr ? stable->id : 0) << ',' << metabolism.energy << ','
             << metabolism.max_energy << ','
             << (digestion != nullptr ? std::max(0.0, digestion->capacity - digestion->total_substrate()) : 0.0) << ','
             << (life != nullptr && life->reproduction_allowed) << ',' << (decision != nullptr && decision->eat) << ','
             << n << ',' << nearest_harm << ',' << nearest_energy << ',' << safe << ',' << harmful << ','
             << (health != nullptr ? health->health : 0.0) << ','
             << [&] { const auto* k = registry.try_get<KinematicsComponent>(e);
                      return k != nullptr ? std::hypot(k->linear_velocity.x, k->linear_velocity.z) : 0.0; }()
             << ',' << safe_dist << ',' << safe_within10 << '\n';
        if (context.tick_count() % 1800 == 0) out->flush();
    }
}

}  // namespace evolution::sim::diagnostics
