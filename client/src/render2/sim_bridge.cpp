#include "sim_bridge.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/components.h"
#include "evolution/sim/environment/environment.h"
#include <cmath>

namespace evo::render {

static TerrainMeshData buildTerrainMesh(const evolution::sim::Terrain& terrain,
                                         const evolution::sim::BiomeMap* biomeMap) {
    TerrainMeshData data;
    int gridW = terrain.width();
    int gridH = terrain.height_cells();
    float cellSize = static_cast<float>(terrain.cell_size());
    data.gridW = gridW;
    data.gridH = gridH;
    data.vertices.reserve(gridW * gridH);
    data.indices.reserve((gridW - 1) * (gridH - 1) * 6);

    for (int z = 0; z < gridH; ++z) {
        for (int x = 0; x < gridW; ++x) {
            double wx = x * cellSize;
            double wz = z * cellSize;
            double wy = terrain.height(wx, wz);
            auto n = terrain.normal(wx, wz);

            float slope = 1.0f - static_cast<float>(n.y);

            float w0 = 0.25f, w1 = 0.25f, w2 = 0.25f;
            if (biomeMap) {
                auto biome = biomeMap->sample(wx, wz);
                switch (biome) {
                    case evolution::sim::BiomeId::Plains:  w0 = 1; w1 = w2 = 0; break;
                    case evolution::sim::BiomeId::Forest:  w1 = 1; w0 = w2 = 0; break;
                    case evolution::sim::BiomeId::Wetland: w2 = 1; w0 = w1 = 0; break;
                    case evolution::sim::BiomeId::Alpine:  w0 = w1 = w2 = 0; break;
                }
            }

            TerrainVertex v;
            v.x = static_cast<float>(wx);
            v.y = static_cast<float>(wy);
            v.z = static_cast<float>(wz);
            v.nx = static_cast<float>(n.x);
            v.ny = static_cast<float>(n.y);
            v.nz = static_cast<float>(n.z);
            v.u = x * 0.15f;
            v.v = z * 0.15f;
            v.w0 = w0;
            v.w1 = w1;
            v.w2 = w2;
            v.slope = slope;
            data.vertices.push_back(v);
        }
    }

    for (int z = 0; z < gridH - 1; ++z) {
        for (int x = 0; x < gridW - 1; ++x) {
            uint32_t i0 = z * gridW + x;
            uint32_t i1 = i0 + 1;
            uint32_t i2 = (z + 1) * gridW + x;
            uint32_t i3 = i2 + 1;
            data.indices.push_back(i0);
            data.indices.push_back(i2);
            data.indices.push_back(i1);
            data.indices.push_back(i1);
            data.indices.push_back(i2);
            data.indices.push_back(i3);
        }
    }

    return data;
}

RenderSnapshot extractScene(evolution::sim::SimulationApp& app) {
    RenderSnapshot snap;
    snap.simTime = static_cast<float>(app.simulation_time());

    auto& registry = app.registry();
    auto& world = app.world();

    const auto* terrain = world.terrain();
    const auto* biomeMap = world.biome_map();
    const auto* waterMap = world.water_map();

    if (terrain) {
        snap.terrain = buildTerrainMesh(*terrain, biomeMap);
    }

    if (waterMap) {
        snap.water.waterLevel = static_cast<float>(waterMap->water_level());
        if (terrain) {
            snap.water.terrainWidth = static_cast<float>(terrain->width() * terrain->cell_size());
            snap.water.terrainHeight = static_cast<float>(terrain->height_cells() * terrain->cell_size());
        }
    }

    // Creatures
    auto creatures = registry.view<evolution::sim::TransformComponent,
                                   evolution::sim::MetabolismComponent,
                                   evolution::sim::GenomeHandleComponent,
                                   evolution::sim::KinematicsComponent>();
    snap.creatures.reserve(creatures.size_hint());

    for (auto e : creatures) {
        const auto& tr = creatures.get<evolution::sim::TransformComponent>(e);
        const auto& meta = creatures.get<evolution::sim::MetabolismComponent>(e);
        const auto& genome = creatures.get<evolution::sim::GenomeHandleComponent>(e);
        const auto& kin = creatures.get<evolution::sim::KinematicsComponent>(e);

        bool isCarnivore = registry.all_of<evolution::sim::CarnivoreTag>(e);

        float energyNorm = meta.max_energy > 1e-6f
            ? static_cast<float>(meta.energy / meta.max_energy) : 0.0f;

        float groundY = terrain ? static_cast<float>(terrain->height(tr.position.x, tr.position.z)) : 0.0f;

        EntityRenderData rd;
        rd.position = glm::vec3(static_cast<float>(tr.position.x),
                                groundY + 0.3f,
                                static_cast<float>(tr.position.z));
        rd.heading = glm::normalize(glm::vec3(static_cast<float>(kin.linear_velocity.x),
                                               0.0f,
                                               static_cast<float>(kin.linear_velocity.z)));
        if (glm::length(rd.heading) < 0.01f) rd.heading = glm::vec3(1, 0, 0);

        rd.scale = 0.7f + energyNorm * 0.3f;
        rd.energy = energyNorm;
        rd.animPhase = static_cast<float>(genome.id % 1000) * 0.01f;
        rd.archetype = static_cast<int>(genome.id % 4);
        if (isCarnivore) rd.archetype = 2 + static_cast<int>(genome.id % 2);
        rd.isCarnivore = isCarnivore;
        rd.speciesId = static_cast<uint32_t>(genome.id);

        snap.creatures.push_back(rd);
    }

    // Plants
    auto plants = registry.view<evolution::sim::TransformComponent,
                                evolution::sim::PlantComponent>();
    snap.plants.reserve(plants.size_hint());

    for (auto e : plants) {
        const auto& tr = plants.get<evolution::sim::TransformComponent>(e);
        const auto& plant = plants.get<evolution::sim::PlantComponent>(e);
        if (!plant.alive) continue;

        float energyNorm = plant.max_energy > 1e-6f
            ? static_cast<float>(plant.energy / plant.max_energy) : 0.0f;

        evolution::sim::BiomeId biome = evolution::sim::BiomeId::Plains;
        if (biomeMap) {
            biome = biomeMap->sample(tr.position.x, tr.position.z);
        }

        PlantRenderData pd;
        pd.position = glm::vec3(static_cast<float>(tr.position.x),
                                static_cast<float>(tr.position.y),
                                static_cast<float>(tr.position.z));
        pd.scale = static_cast<float>(plant.radius) * 1.5f;
        pd.energy = energyNorm;
        pd.archetype = static_cast<int>(plant.species_id % 6);
        pd.biomeId = static_cast<uint8_t>(biome);

        snap.plants.push_back(pd);
    }

    return snap;
}

} // namespace evo::render
