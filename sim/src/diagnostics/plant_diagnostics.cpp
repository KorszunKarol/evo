#include "plant_diagnostics.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <entt/entt.hpp>
#include <spdlog/spdlog.h>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/simulation_world.h"

namespace evolution::sim::diagnostics {

namespace {

/// Log only: where standing plant energy sits, by how much a mean herbivore is harmed per EU
/// bitten (toxin + thorns, as feeding computes it) and by distance to the nearest herbivore.
void LogPlantStockAccess(const entt::registry& registry, const SimulationWorld& world) {
    std::vector<Vec3> herbivores;
    double detox = 0.0, armor = 0.0;
    for (auto [e, diet, t, eco] : registry.view<DietComponent, TransformComponent, EcologicalTraitComponent>().each()) {
        if (diet.type != DietType::Herbivore) continue;
        herbivores.push_back(t.position);
        detox += eco.detox_capacity;
        armor += eco.armor;
    }
    if (herbivores.empty()) return;
    detox /= static_cast<double>(herbivores.size());
    armor /= static_cast<double>(herbivores.size());
    const auto* species = world.plant_species_registry();
    static const PlantSpeciesTraits fallback{};
    // harm classes: <0.02, <0.1, <0.3, >=0.3 HP/EU; distance classes: <10 m, <30 m, >=30 m
    double stock[4][3] = {};
    double total = 0.0;
    for (auto [e, plant, t] : registry.view<PlantComponent, TransformComponent>().each()) {
        if (!plant.alive || plant.energy <= 0.0) continue;
        const auto* own = registry.try_get<PlantTraitsComponent>(e);
        const PlantSpeciesTraits& tr = own != nullptr ? own->ecology
                                       : (species != nullptr ? species->get(plant.species_id).traits : fallback);
        const double harm = std::max(0.0, tr.toxicity) * std::max(0.0, tr.toxicity - detox) +
                            std::max(0.0, tr.thorn_damage) * std::max(0.0, 1.0 - armor);
        double nearest_sq = std::numeric_limits<double>::max();
        for (const Vec3& h : herbivores) {
            const double dx = h.x - t.position.x, dz = h.z - t.position.z;
            nearest_sq = std::min(nearest_sq, dx * dx + dz * dz);
        }
        const double d = std::sqrt(nearest_sq);
        const int hc = harm < 0.02 ? 0 : harm < 0.1 ? 1 : harm < 0.3 ? 2 : 3;
        const int dc = d < 10.0 ? 0 : d < 30.0 ? 1 : 2;
        stock[hc][dc] += plant.energy;
        total += plant.energy;
    }
    spdlog::info("[plant-stock] total={:.0f} herb={} detox={:.2f} armor={:.2f} | safe(<0.02) near/mid/far={:.0f}/{:.0f}/{:.0f}"
                 " | mild(<0.1) {:.0f}/{:.0f}/{:.0f} | harmful(<0.3) {:.0f}/{:.0f}/{:.0f} | toxic(>=0.3) {:.0f}/{:.0f}/{:.0f}",
                 total, herbivores.size(), detox, armor, stock[0][0], stock[0][1], stock[0][2], stock[1][0], stock[1][1],
                 stock[1][2], stock[2][0], stock[2][1], stock[2][2], stock[3][0], stock[3][1], stock[3][2]);
}

}  // namespace

void LogPlantProductionIfDue(const entt::registry& registry, const SimulationWorld& world,
                             const PlantProductionSample& sample) {
    const double now = sample.now;
    const double dt = sample.dt;
    if (!(dt > 0.0 && std::floor(now / 30.0) != std::floor((now - dt) / 30.0))) return;
    const double per_min = 60.0 / dt;  // this step's rates, in EU/min
    const double npp_base = sample.npp_base;
    spdlog::info("[npp t={:.0f}s] plants={} full={} base={:.0f} water_x={:.2f} light_x={:.2f} "
                 "mineral_x={:.2f} potential={:.0f} after_headroom={:.0f} realised={:.0f}",
                 now, sample.live_plants, sample.full_plants, npp_base * per_min,
                 npp_base > 0 ? sample.npp_water / npp_base : 0.0, npp_base > 0 ? sample.npp_light / npp_base : 0.0,
                 npp_base > 0 ? sample.npp_mineral / npp_base : 0.0, sample.npp_potential * per_min,
                 sample.npp_headroom * per_min, sample.realised * per_min);
    LogPlantStockAccess(registry, world);
}

}  // namespace evolution::sim::diagnostics
