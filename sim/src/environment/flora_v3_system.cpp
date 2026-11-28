#include "evolution/sim/flora_v3_system.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <spdlog/spdlog.h>

#include "evolution/sim/environment/compaction_grid.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/state_digest.h"

namespace evolution::sim {

namespace {

/// Rain boundary forcing per biome.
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

FloraV3System::FloraV3System(const flora_v3::Config& config, const SimulationWorld& world, std::uint64_t seed,
                             double solar_day_length_s, double minimum_light_fraction)
    : solar_day_length_s_(solar_day_length_s), minimum_light_fraction_(minimum_light_fraction) {
    const Terrain* terrain = world.terrain();
    const int width = terrain != nullptr ? terrain->width() : 1;
    const int depth = terrain != nullptr ? terrain->height_cells() : 1;
    const double cell = terrain != nullptr ? terrain->cell_size() : 1.0;
    world_.reset(width, depth, cell, seed, config);
    const WaterMap* water = world.water_map();
    const BiomeMap* biomes = world.biome_map();
    // Valley index: the share of land cells standing higher than this one (0 at the summit, 1 on
    // the lowest shore), so every island spans the whole moisture gradient whatever its relief.
    std::vector<double> land;
    land.reserve(world_.cells.size());
    const auto ground = [&](int ix, int iz) { return terrain != nullptr ? terrain->height((ix + 0.5) * cell, (iz + 0.5) * cell) : 0.0; };
    std::vector<double> standing(world_.cells.size(), 0.0);
    // Chamfer distance (metres) from each cell centre to the nearest dry cell centre. WaterMap's
    // shore distance is zero everywhere in water, so it cannot tell a sheltered cove from open sea.
    constexpr double kFar = std::numeric_limits<double>::max() / 4;
    std::vector<double> to_land(world_.cells.size(), kFar);
    for (int iz = 0; iz < depth; ++iz) {
        for (int ix = 0; ix < width; ++ix) {
            const std::size_t i = static_cast<std::size_t>(iz) * width + ix;
            standing[i] = water != nullptr ? std::max(0.0, water->depth((ix + 0.5) * cell, (iz + 0.5) * cell)) : 0.0;
            if (standing[i] > 0.0) continue;
            land.push_back(ground(ix, iz));
            to_land[i] = 0.0;
        }
    }
    const double diagonal = std::sqrt(2.0) * cell;
    const auto relax = [&](int ix, int iz, int dx, int dz) {
        const int nx = ix + dx, nz = iz + dz;
        if (nx < 0 || nx >= width || nz < 0 || nz >= depth) return;
        double& d = to_land[static_cast<std::size_t>(iz) * width + ix];
        d = std::min(d, to_land[static_cast<std::size_t>(nz) * width + nx] + (dx != 0 && dz != 0 ? diagonal : cell));
    };
    for (int iz = 0; iz < depth; ++iz) {
        for (int ix = 0; ix < width; ++ix) {
            relax(ix, iz, -1, 0);
            relax(ix, iz, -1, -1);
            relax(ix, iz, 0, -1);
            relax(ix, iz, 1, -1);
        }
    }
    for (int iz = depth - 1; iz >= 0; --iz) {
        for (int ix = width - 1; ix >= 0; --ix) {
            relax(ix, iz, 1, 0);
            relax(ix, iz, 1, 1);
            relax(ix, iz, 0, 1);
            relax(ix, iz, -1, 1);
        }
    }
    std::sort(land.begin(), land.end());
    const double ranks = static_cast<double>(std::max<std::size_t>(1, land.size() - 1));
    for (int iz = 0; iz < depth; ++iz) {
        for (int ix = 0; ix < width; ++ix) {
            const double x = (ix + 0.5) * cell;
            const double z = (iz + 0.5) * cell;
            const int i = iz * width + ix;
            flora_v3::Cell& c = world_.cells[static_cast<std::size_t>(i)];
            const double wd = standing[static_cast<std::size_t>(i)];
            c.water_depth = wd;
            // Littoral beds root emergent reeds; deeper water near shore is a sheltered cove of
            // floating mats; deeper or exposed water stays open.
            const bool cove = wd <= flora_v3::kMaxFloatingMatDepth &&
                              to_land[static_cast<std::size_t>(i)] <= flora_v3::kCoveShoreReach;
            c.open_water = wd > flora_v3::kMaxAquaticRootDepth && !cove;
            const double forcing = biomes != nullptr ? biome_wetness(biomes->sample(x, z)) : 0.4;
            const auto above = land.end() - std::upper_bound(land.begin(), land.end(), ground(ix, iz));
            const double valley = std::min(1.0, static_cast<double>(above) / ranks);
            // The upper ~40% of land falls in the dry-season-limited regime (v < 0.27, rain < 200)
            // and the lowest fifth of forest and wetland in the tall-woodland regime (v > 0.75,
            // rain > 1400); littoral beds and cove mats (water_depth > 0) stay saturated.
            c.wetness = wd > 0.0 ? 1.0 : std::clamp(1.25 * valley - 0.25 + 0.6 * (forcing - 0.75), 0.0, 1.0);
            std::uint64_t h = (seed ^ (0x5eedULL + static_cast<std::uint64_t>(i))) * 0xbf58476d1ce4e5b9ULL;
            h = (h ^ (h >> 31)) * 0x94d049bb133111ebULL;
            const double jitter = static_cast<double>((h ^ (h >> 29)) >> 11) * 0x1p-53;
            // Reference rain law 18 + 2450 v^2 + 15u (bench.cpp).
            c.rain = static_cast<int>(18 + 2450 * c.wetness * c.wetness + 15 * jitter);
        }
    }
    world_.seed_founders();
}

void FloraV3System::publish(entt::registry& registry) {
    registry.ctx().insert_or_assign(FloraV3View{&world_});
}

void FloraV3System::tick(SimulationContext& context) {
    // Trails seal the ground at the compaction grid's completed tick.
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
    world_.update(solar_daylight(production, context.simulation_time()), context.jobs());
    if (!world_.balanced() && ledger_failures_++ == 0) {
        const auto r = world_.residual();
        spdlog::error("[flora_v3] ledger audit failed at round {}: C={} N={} W={} E={}", world_.round, r[0], r[1],
                      r[2], r[3]);
    }
}

bool return_nitrogen_to_flora_v3(entt::registry& registry, double x, double z, double nitrogen) noexcept {
    const auto* view = registry.ctx().find<FloraV3View>();
    if (view == nullptr || view->world == nullptr) return false;
    view->world->deposit_nitrogen(x, z, nitrogen);
    return true;
}

StateDigestCoverage FloraV3System::append_state_digest(StateDigestBuilder& digest) const {
    digest.fields(solar_day_length_s_, minimum_light_fraction_, ledger_failures_);
    world_.append_state_digest(digest);
    return StateDigestCoverage::Covered;
}

void SeedDispersalSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    const auto* flora = registry.ctx().find<FloraV3View>();
    if (flora == nullptr || flora->world == nullptr) return;
    // A stale handle is acknowledged as nothing to settle and leaves both ledgers unchanged.
    const std::uint64_t tick = context.tick_count();
    for (auto [carrier, gut, transform] : registry.view<GutSeedComponent, TransformComponent>().each()) {
        std::uint8_t kept = 0;
        for (std::uint8_t i = 0; i < gut.count; ++i) {
            const GutSeedPacket packet = gut.packets[i];
            if (packet.release_tick > tick || packet.flora_packet_id == 0) {
                gut.packets[kept++] = packet;
                continue;
            }
            (void)flora->world->drop_packet(packet.flora_packet_id,
                                            flora->world->cell_at(transform.position.x, transform.position.z));
        }
        gut.count = kept;
    }
}

}  // namespace evolution::sim
