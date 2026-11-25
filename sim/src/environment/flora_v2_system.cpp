#include "evolution/sim/flora_v2_system.h"

#include <algorithm>
#include <cmath>

#include <spdlog/spdlog.h>

#include "evolution/sim/environment/compaction_grid.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/state_digest.h"

namespace evolution::sim {

namespace {

/// Rain boundary forcing per biome: the only map-dependent input to the water ledger.
[[nodiscard]] double biome_wetness(BiomeId biome) noexcept {
    switch (biome) {
        case BiomeId::Wetland: return 1.0;
        case BiomeId::Forest: return 0.75;
        case BiomeId::Alpine: return 0.25;
        case BiomeId::Plains: break;
    }
    return 0.4;
}

}  // namespace

FloraV2System::FloraV2System(const flora_v2::Config& config, const SimulationWorld& world, std::uint64_t seed,
                             double solar_day_length_s, double minimum_light_fraction)
    : solar_day_length_s_(solar_day_length_s), minimum_light_fraction_(minimum_light_fraction) {
    const Terrain* terrain = world.terrain();
    const int width = terrain != nullptr ? terrain->width() : 1;
    const int depth = terrain != nullptr ? terrain->height_cells() : 1;
    const double cell = terrain != nullptr ? terrain->cell_size() : 1.0;
    world_.reset(width, depth, cell, seed, config);
    const WaterMap* water = world.water_map();
    const BiomeMap* biomes = world.biome_map();
    for (int iz = 0; iz < depth; ++iz) {
        for (int ix = 0; ix < width; ++ix) {
            const double x = (ix + 0.5) * cell;
            const double z = (iz + 0.5) * cell;
            flora_v2::Cell& c = world_.cells[static_cast<std::size_t>(iz) * width + ix];
            c.z = terrain != nullptr ? config.head_per_metre * terrain->height(x, z) : 0.0;
            c.open_water = water != nullptr && water->depth(x, z) > 0.0;
            c.wetness = biomes != nullptr ? biome_wetness(biomes->sample(x, z)) : 0.4;
        }
    }
    world_.seed_founders();
}

void FloraV2System::publish(entt::registry& registry) const {
    registry.ctx().insert_or_assign(FloraV2View{&world_});
}

void FloraV2System::tick(SimulationContext& context) {
    // Trails seal the ground at the compaction grid's completed tick (1 m cells, same origin).
    if (const auto* view = context.registry().ctx().find<CompactionGridView>(); view != nullptr && view->grid != nullptr) {
        const CompactionGrid& grid = *view->grid;
        const double ratio = world_.cell_m / std::max(1e-9, grid.config().cell_m);
        for (int iz = 0; iz < world_.depth; ++iz) {
            for (int ix = 0; ix < world_.width; ++ix) {
                world_.cells[static_cast<std::size_t>(iz) * world_.width + ix].compaction =
                    grid.compaction(static_cast<int>(ix * ratio), static_cast<int>(iz * ratio));
            }
        }
    }
    PrimaryProductionConfig production{};
    production.solar_day_length_s = solar_day_length_s_;
    production.minimum_light_fraction = minimum_light_fraction_;
    const double light = solar_daylight(production, context.simulation_time());
    // Normalised so the transpiration draw vanishes at night (hydraulic lift).
    const double floor = std::clamp(minimum_light_fraction_, 0.0, 0.999);
    const double day = solar_day_length_s_ > 0.0 ? std::clamp((light - floor) / (1.0 - floor), 0.0, 1.0) : 1.0;
    world_.update(day, context.jobs());
    if (!world_.balanced(context.jobs())) {
        if (ledger_failures_++ == 0) {
            spdlog::error("[flora_v2] ledger audit failed at round {}", world_.round);
        }
    }
}

StateDigestCoverage FloraV2System::append_state_digest(StateDigestBuilder& digest) const {
    digest.fields(solar_day_length_s_, minimum_light_fraction_, ledger_failures_);
    world_.append_state_digest(digest);
    return StateDigestCoverage::Covered;
}

}  // namespace evolution::sim
