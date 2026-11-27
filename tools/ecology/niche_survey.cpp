// Read-only survey of the physical niches a body plan could exploit in the
// default product_viewer world: water depth, terrain slope, plant placement,
// and where creatures actually spend time, feed and die.
#include <algorithm>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/ecology.h"
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/scenario_resolution.h"

using namespace evolution::sim;
using Json = nlohmann::json;

namespace {

constexpr std::array<double, 7> kDepthEdges{0.0, 0.05, 0.2, 0.4, 0.8, 1.6, 1e9};
constexpr std::array<double, 7> kSlopeEdgesDeg{0.0, 5.0, 10.0, 15.0, 20.0, 30.0, 90.0};

template <std::size_t N>
std::size_t Bin(const std::array<double, N>& edges, double value) {
    for (std::size_t i = 0; i + 1 < N; ++i) {
        if (value < edges[i + 1]) return i;
    }
    return N - 2;
}

template <std::size_t N>
Json Labels(const std::array<double, N>& edges) {
    Json out = Json::array();
    for (std::size_t i = 0; i + 1 < N; ++i) {
        out.push_back(std::to_string(edges[i]).substr(0, 4) + "-" +
                      (edges[i + 1] > 1e8 ? std::string("inf") : std::to_string(edges[i + 1]).substr(0, 4)));
    }
    return out;
}

double SlopeDeg(const Terrain& terrain, double x, double z) {
    const Vec3 n = terrain.normal(x, z);
    return std::acos(std::clamp(n.y, -1.0, 1.0)) * 180.0 / 3.14159265358979323846;
}

double Depth(const WaterMap* water, double x, double z) {
    return water != nullptr ? std::max(0.0, water->depth(x, z)) : 0.0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 3 || std::string(argv[1]) != "--output") {
            throw std::runtime_error("Usage: niche_survey --output FILE");
        }
        spdlog::set_level(spdlog::level::err);
        const auto resolved = resolve_scenario(ScenarioRequest{.scenario_name = "product_viewer"});
        SimulationConfig runtime{};
        runtime.jobs.serial_mode = true;
        SimulationApp app(runtime);
        evolution::genetics::GenomeStorage genomes;
        setup_scenario(app, genomes, resolved.scenario);
        const Terrain* terrain = app.world().terrain();
        const WaterMap* water = app.world().water_map();
        if (terrain == nullptr) throw std::runtime_error("scenario has no terrain");

        // World cells by depth and slope.
        constexpr std::size_t kD = kDepthEdges.size() - 1;
        constexpr std::size_t kS = kSlopeEdgesDeg.size() - 1;
        std::array<std::array<long, kS>, kD> world_cells{};
        const double cell = terrain->cell_size();
        for (int iz = 0; iz < terrain->height_cells(); ++iz) {
            for (int ix = 0; ix < terrain->width(); ++ix) {
                const double x = (ix + 0.5) * cell;
                const double z = (iz + 0.5) * cell;
                world_cells[Bin(kDepthEdges, Depth(water, x, z))][Bin(kSlopeEdgesDeg, SlopeDeg(*terrain, x, z))]++;
            }
        }

        // Creature occupancy, feeding and death locations over 10 sim-minutes.
        std::array<std::array<double, kS>, kD> occupancy{};
        std::array<std::array<double, kS>, kD> feeding{};
        std::array<std::array<double, kS>, kD> deaths{};
        std::map<std::uint64_t, std::pair<std::uint32_t, Vec3>> last_seen;  // feed events, position
        const double dt = app.fixed_dt();
        const auto sample_every = static_cast<std::uint64_t>(std::llround(0.5 / dt));
        const auto end_tick = static_cast<std::uint64_t>(std::llround(600.0 / dt));
        Json population = Json::array();
        while (app.tick_count() < end_tick) {
            app.tick();
            if (app.tick_count() % sample_every != 0) continue;
            auto& registry = app.registry();
            std::map<std::uint64_t, std::pair<std::uint32_t, Vec3>> seen;
            for (auto entity : registry.view<EntityStableIdComponent, TransformComponent, EcologicalFitnessLedgerComponent>()) {
                const auto id = registry.get<EntityStableIdComponent>(entity).id;
                const Vec3 p = registry.get<TransformComponent>(entity).position;
                const auto events = registry.get<EcologicalFitnessLedgerComponent>(entity).feeding_events;
                const auto d = Bin(kDepthEdges, Depth(water, p.x, p.z));
                const auto s = Bin(kSlopeEdgesDeg, SlopeDeg(*terrain, p.x, p.z));
                occupancy[d][s] += 0.5;
                if (auto it = last_seen.find(id); it != last_seen.end() && events > it->second.first) {
                    feeding[d][s] += events - it->second.first;
                }
                seen.emplace(id, std::make_pair(events, p));
            }
            for (const auto& [id, state] : last_seen) {
                if (!seen.contains(id)) {
                    const Vec3 p = state.second;
                    deaths[Bin(kDepthEdges, Depth(water, p.x, p.z))][Bin(kSlopeEdgesDeg, SlopeDeg(*terrain, p.x, p.z))] += 1.0;
                }
            }
            last_seen = std::move(seen);
            if (app.tick_count() % (sample_every * 60) == 0) {
                population.push_back({{"t", app.tick_count() * dt}, {"creatures", last_seen.size()}});
            }
        }

        // Plants by depth and slope (final FloraV3 state).
        std::map<int, std::array<long, kD>> plants_by_species;
        std::map<int, std::array<long, kS>> plants_by_species_slope;
        if (const auto* flora = app.registry().ctx().find<FloraV3View>(); flora != nullptr && flora->world != nullptr) {
            const auto& fw = *flora->world;
            for (std::size_t seat = 0; seat < fw.plants.size(); ++seat) {
                if (fw.plants[seat].id == 0) continue;
                const double x = fw.anchor_x(static_cast<int>(seat));
                const double z = fw.anchor_z(static_cast<int>(seat));
                plants_by_species[0][Bin(kDepthEdges, Depth(water, x, z))]++;
                plants_by_species_slope[0][Bin(kSlopeEdgesDeg, SlopeDeg(*terrain, x, z))]++;
            }
        }

        const auto grid = [](const auto& g) {
            Json rows = Json::array();
            for (const auto& row : g) rows.push_back(row);
            return rows;
        };
        Json plants = Json::object();
        for (const auto& [species, by_depth] : plants_by_species) {
            plants[std::to_string(species)] = {{"by_depth", by_depth}, {"by_slope", plants_by_species_slope[species]}};
        }
        Json report{{"schema", "niche-survey-v1"},
                    {"scenario_name", "product_viewer"},
                    {"world_cells", {{"cell_size", cell}, {"width", terrain->width()}, {"height", terrain->height_cells()}}},
                    {"depth_bins_m", Labels(kDepthEdges)},
                    {"slope_bins_deg", Labels(kSlopeEdgesDeg)},
                    {"world_cells_depth_by_slope", grid(world_cells)},
                    {"creature_seconds_depth_by_slope", grid(occupancy)},
                    {"feeding_events_depth_by_slope", grid(feeding)},
                    {"deaths_depth_by_slope", grid(deaths)},
                    {"plants_final_by_species", plants},
                    {"population", population}};
        std::ofstream(argv[2]) << report.dump(1) << '\n';
        std::cout << report.dump(1) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
