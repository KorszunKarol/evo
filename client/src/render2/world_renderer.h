#pragma once

#include <vector>
#include <memory>
#include "gfx_core.h"
#include "camera.h"
#include "render_contract.h"

namespace evo::render {

// ─── Terrain Renderer ───────────────────────────────────────────────────────

class TerrainRenderer {
public:
    bool init(const std::string& assetDir);
    void upload(const TerrainMeshData& data);
    void render(const Camera& cam, float time, float aspect);

private:
    ShaderProgram shader_;
    Mesh mesh_;
    Texture2D grassTex_, dirtTex_, rockTex_, sandTex_, snowTex_;
    int cachedGridW_ = 0;
    int cachedGridH_ = 0;
};

// ─── Entity Renderer ────────────────────────────────────────────────────────

class EntityRenderer {
public:
    bool init(const std::string& assetDir);
    void upload(const std::vector<EntityRenderData>& entities,
                const Camera& cam, const LodPolicy& lod);
    void render(const Camera& cam, float time, float aspect);

private:
    ShaderProgram shader_;
    InstancedMesh meshes_[4];
    Texture2D skins_[4];
};

// ─── Plant Renderer ─────────────────────────────────────────────────────────

class PlantRenderer {
public:
    bool init(const std::string& assetDir);
    void upload(const std::vector<PlantRenderData>& plants,
                const Camera& cam, const LodPolicy& lod);
    void render(const Camera& cam, float time, float aspect);

private:
    ShaderProgram shader_;
    InstancedMesh meshes_[6];
    Texture2D leafAtlas_;
    Texture2D barkTex_;
};

// ─── Water Renderer ─────────────────────────────────────────────────────────

class WaterRenderer {
public:
    bool init(const std::string& assetDir);
    void upload(const WaterRenderData& data);
    void render(const Camera& cam, float time, float aspect);

private:
    ShaderProgram shader_;
    Mesh mesh_;
    Texture2D normalTex_;
    bool haveData_ = false;
    float cachedWaterLevel_ = 0.0f;
    float cachedTerrainW_ = 0.0f;
    float cachedTerrainH_ = 0.0f;
};

// ─── Sky Renderer ───────────────────────────────────────────────────────────

class SkyRenderer {
public:
    bool init(const std::string& assetDir);
    void render(const Camera& cam);

private:
    ShaderProgram shader_;
    Mesh quad_;
    Texture2D gradientTex_;
};

} // namespace evo::render
