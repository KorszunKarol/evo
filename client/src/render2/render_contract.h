#pragma once

#include <vector>
#include <cstdint>
#include <glm/glm.hpp>

namespace evo::render {

// ─── Pure POD render contract ───────────────────────────────────────────────
// No simulation headers, no ECS, no world state. Just data.

struct EntityRenderData {
    glm::vec3 position;
    glm::vec3 heading;   // normalized direction vector on XZ plane
    float scale = 1.0f;
    float energy = 0.5f;
    float animPhase = 0.0f;
    int archetype = 0;
    bool isCarnivore = false;
    uint32_t speciesId = 0;
};

struct PlantRenderData {
    glm::vec3 position;
    float scale = 1.0f;
    float energy = 0.5f;
    int archetype = 0;
    uint8_t biomeId = 0;
};

struct TerrainVertex {
    float x, y, z;
    float nx, ny, nz;
    float u, v;
    float w0, w1, w2; // biome weights (Plains, Forest, Wetland — Alpine is implicit 1-sum)
    float slope;
};

struct TerrainMeshData {
    std::vector<TerrainVertex> vertices;
    std::vector<uint32_t> indices;
    int gridW = 0;
    int gridH = 0;
};

struct WaterRenderData {
    float waterLevel = 0.0f;
    float terrainWidth = 0.0f;
    float terrainHeight = 0.0f;
};

struct LodPolicy {
    float entityCullDist = 120.0f;   // creatures beyond this are not drawn
    float plantCullDist  = 100.0f;   // plants beyond this are not drawn
    bool enableAnimation = true;     // if false, creatures don't bob/gait
};

struct RenderSnapshot {
    TerrainMeshData terrain;
    WaterRenderData water;
    std::vector<EntityRenderData> creatures;
    std::vector<PlantRenderData> plants;
    float simTime = 0.0f;
    LodPolicy lod;
};

} // namespace evo::render
