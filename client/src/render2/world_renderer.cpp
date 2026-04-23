#include "world_renderer.h"
#include <cstdio>
#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>

namespace evo::render {

// ─── Terrain Shader ─────────────────────────────────────────────────────────

static const char* kTerrainVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUV;
layout(location=3) in vec3 aBiome;
layout(location=4) in float aSlope;

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;
out vec3 vBiome;
out float vSlope;

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = mat3(transpose(inverse(uModel))) * aNormal;
    vUV = aUV;
    vBiome = aBiome;
    vSlope = aSlope;
    gl_Position = uProj * uView * wp;
}
)";

static const char* kTerrainFS = R"(#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;
in vec3 vBiome;
in float vSlope;

out vec4 FragColor;

uniform sampler2D uGrassTex;
uniform sampler2D uDirtTex;
uniform sampler2D uRockTex;
uniform sampler2D uSandTex;
uniform sampler2D uSnowTex;

uniform vec3 uLightDir;
uniform vec3 uViewPos;
uniform float uTime;

vec3 sampleTriplanar(sampler2D tex, vec3 worldPos, vec3 normal, float scale) {
    vec3 blending = abs(normal);
    blending = normalize(max(blending, 0.00001));
    float b = blending.x + blending.y + blending.z;
    blending /= b;
    
    vec3 x = texture(tex, worldPos.yz * scale).rgb;
    vec3 y = texture(tex, worldPos.xz * scale).rgb;
    vec3 z = texture(tex, worldPos.xy * scale).rgb;
    return x * blending.x + y * blending.y + z * blending.z;
}

void main() {
    float scale = 0.08;
    vec3 grass = sampleTriplanar(uGrassTex, vWorldPos, vNormal, scale);
    vec3 dirt  = sampleTriplanar(uDirtTex,  vWorldPos, vNormal, scale);
    vec3 rock  = sampleTriplanar(uRockTex,  vWorldPos, vNormal, scale);
    vec3 sand  = sampleTriplanar(uSandTex,  vWorldPos, vNormal, scale);
    vec3 snow  = sampleTriplanar(uSnowTex,  vWorldPos, vNormal, scale);
    
    // Base biome blend
    vec3 color = grass * vBiome.x + dirt * vBiome.y + sand * vBiome.z;
    
    // Slope adds rock
    float rockBlend = smoothstep(0.25, 0.65, vSlope);
    color = mix(color, rock, rockBlend);
    
    // Height adds snow
    float snowBlend = smoothstep(18.0, 30.0, vWorldPos.y);
    color = mix(color, snow, snowBlend);
    
    // Simple lighting
    vec3 N = normalize(vNormal);
    vec3 L = normalize(-uLightDir);
    float diff = max(dot(N, L), 0.0);
    vec3 ambient = color * 0.35;
    vec3 diffuse = color * diff * 0.65;
    
    // Specular on wet areas (low land)
    float wetness = smoothstep(2.0, -2.0, vWorldPos.y) * 0.3;
    vec3 V = normalize(uViewPos - vWorldPos);
    vec3 H = normalize(L + V);
    float spec = pow(max(dot(N, H), 0.0), 32.0) * wetness;
    
    vec3 lit = ambient + diffuse + vec3(spec);
    
    // Distance fog
    float dist = length(vWorldPos - uViewPos);
    float fog = smoothstep(60.0, 180.0, dist);
    vec3 fogColor = vec3(0.55, 0.68, 0.82);
    lit = mix(lit, fogColor, fog);
    
    FragColor = vec4(lit, 1.0);
}
)";

bool TerrainRenderer::init(const std::string& dir) {
    try {
        shader_ = ShaderProgram(kTerrainVS, kTerrainFS);
    } catch (...) {
        std::fprintf(stderr, "Terrain shader failed to compile\n");
        return false;
    }
    
    auto load = [&](Texture2D& tex, const char* name, bool srgb=false) {
        tex = Texture2D(dir + "/terrain/" + name, srgb);
        if (!tex.id()) {
            std::fprintf(stderr, "Failed to load texture: %s\n", name);
        }
    };
    
    load(grassTex_, "grass_albedo.png", true);
    load(dirtTex_,  "dirt_albedo.png", true);
    load(rockTex_,  "rock_albedo.png", true);
    load(sandTex_,  "sand_albedo.png", true);
    load(snowTex_,  "snow_albedo.png", true);
    
    return true;
}

void TerrainRenderer::upload(const TerrainMeshData& data) {
    if (mesh_.vao && data.gridW == cachedGridW_ && data.gridH == cachedGridH_) return;
    if (mesh_.vao) mesh_.destroy();
    mesh_ = createTerrainMesh(data);
    cachedGridW_ = data.gridW;
    cachedGridH_ = data.gridH;
}

void TerrainRenderer::render(const Camera& cam, float time, float aspect) {
    if (!mesh_.vao) return;
    
    shader_.bind();
    shader_.setUniform("uModel", glm::mat4(1.0f));
    shader_.setUniform("uView", cam.view());
    shader_.setUniform("uProj", cam.projection(aspect));
    shader_.setUniform("uLightDir", glm::vec3(0.4f, -0.8f, 0.3f));
    shader_.setUniform("uViewPos", cam.position());
    shader_.setUniform("uTime", time);
    
    grassTex_.bind(0);
    shader_.setUniform("uGrassTex", 0);
    dirtTex_.bind(1);
    shader_.setUniform("uDirtTex", 1);
    rockTex_.bind(2);
    shader_.setUniform("uRockTex", 2);
    sandTex_.bind(3);
    shader_.setUniform("uSandTex", 3);
    snowTex_.bind(4);
    shader_.setUniform("uSnowTex", 4);
    
    mesh_.draw();
    shader_.unbind();
}

// ─── Entity Shader ──────────────────────────────────────────────────────────

static const char* kEntityVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec4 iPosScale;
layout(location=3) in vec4 iColor;
layout(location=4) in vec4 iParams;

out vec3 vNormal;
out vec3 vColor;
out vec2 vUV;
out float vEnergy;

uniform mat4 uView;
uniform mat4 uProj;
uniform float uTime;

void main() {
    float heading = iParams.x;
    float phase = iParams.y;
    float cs = cos(heading);
    float sn = sin(heading);
    
    vec3 pos = aPos;
    // Bobbing animation
    pos.y += sin(uTime * 3.0 + phase) * 0.03 * iPosScale.w;
    // Leg gait (simple)
    float leg = step(abs(pos.x), 0.25) * step(0.05, pos.y) * step(pos.y, 0.35);
    float diag = sign(pos.x);
    pos.y += sin(uTime * 6.0 + phase + diag * 3.14) * 0.04 * leg * iPosScale.w;
    
    // Rotate around Y
    vec3 rotPos = vec3(pos.x * cs - pos.z * sn, pos.y, pos.x * sn + pos.z * cs);
    vec3 worldPos = rotPos * iPosScale.w + iPosScale.xyz;
    
    vec3 normal = aNormal;
    normal = vec3(normal.x * cs - normal.z * sn, normal.y, normal.x * sn + normal.z * cs);
    
    vNormal = normalize(normal);
    vColor = iColor.rgb;
    vUV = vec2(0.5);
    vEnergy = iParams.z;
    
    gl_Position = uProj * uView * vec4(worldPos, 1.0);
}
)";

static const char* kEntityFS = R"(#version 330 core
in vec3 vNormal;
in vec3 vColor;
in vec2 vUV;
in float vEnergy;

out vec4 FragColor;

uniform sampler2D uSkinTex;
uniform vec3 uLightDir;
uniform vec3 uViewPos;

void main() {
    vec3 N = normalize(vNormal);
    vec3 L = normalize(-uLightDir);
    float diff = max(dot(N, L), 0.0);
    
    vec3 base = vColor;
    // Energy glow
    vec3 glow = vec3(0.4, 0.7, 0.3) * vEnergy * 0.3;
    
    vec3 ambient = base * 0.3;
    vec3 diffuse = base * diff * 0.6;
    
    // Rim light for silhouette
    vec3 V = normalize(uViewPos - (gl_FragCoord.xyz * 0.001)); // approx
    float rim = 1.0 - max(dot(N, vec3(0,0,1)), 0.0);
    rim = pow(rim, 2.0) * 0.3;
    
    vec3 lit = ambient + diffuse + glow + rim;
    FragColor = vec4(lit, 1.0);
}
)";

bool EntityRenderer::init(const std::string& dir) {
    try {
        shader_ = ShaderProgram(kEntityVS, kEntityFS);
    } catch (...) {
        std::fprintf(stderr, "Entity shader failed to compile\n");
        return false;
    }
    
    for (int i = 0; i < 4; ++i) {
        Mesh m = createCreatureMesh(i);
        meshes_[i] = createInstancedMesh(m);
    }
    
    const char* skinNames[4] = {"skin_reptile.png", "skin_mammal.png", "skin_predator.png", "skin_alien.png"};
    for (int i = 0; i < 4; ++i) {
        skins_[i] = Texture2D(dir + "/creatures/" + skinNames[i], true);
    }
    
    return true;
}

void EntityRenderer::upload(const std::vector<EntityRenderData>& entities,
                             const Camera& cam, const LodPolicy& lod) {
    std::vector<InstanceData> buckets[4];
    glm::vec3 camPos = cam.position();
    for (const auto& e : entities) {
        float dist = glm::length(e.position - camPos);
        if (dist > lod.entityCullDist) continue;

        int archetype = e.archetype % 4;
        InstanceData inst;
        inst.position_scale = glm::vec4(e.position, e.scale * 0.6f);

        glm::vec3 baseColor = e.isCarnivore ? glm::vec3(0.85f, 0.35f, 0.25f) : glm::vec3(0.30f, 0.72f, 0.35f);
        // Species variation
        float hueShift = ((e.speciesId * 9301 + 49297) % 4096) / 4096.0f;
        baseColor.r = glm::clamp(baseColor.r + (hueShift - 0.5f) * 0.3f, 0.0f, 1.0f);
        baseColor.g = glm::clamp(baseColor.g + (hueShift - 0.5f) * 0.2f, 0.0f, 1.0f);

        inst.color = glm::vec4(baseColor * (0.6f + e.energy * 0.4f), 1.0f);

        // FIX: heading vector -> yaw angle (radians)
        float yaw = std::atan2(e.heading.z, e.heading.x);
        float phase = lod.enableAnimation ? e.animPhase : 0.0f;
        inst.params = glm::vec4(yaw, phase, e.energy, 0.0f);

        buckets[archetype].push_back(inst);
    }

    for (int i = 0; i < 4; ++i) {
        meshes_[i].upload(buckets[i]);
    }
}

void EntityRenderer::render(const Camera& cam, float time, float aspect) {
    shader_.bind();
    shader_.setUniform("uView", cam.view());
    shader_.setUniform("uProj", cam.projection(aspect));
    shader_.setUniform("uTime", time);
    shader_.setUniform("uLightDir", glm::vec3(0.4f, -0.8f, 0.3f));
    shader_.setUniform("uViewPos", cam.position());
    
    for (int i = 0; i < 4; ++i) {
        if (meshes_[i].instance_count > 0) {
            skins_[i].bind(0);
            shader_.setUniform("uSkinTex", 0);
            meshes_[i].draw();
        }
    }
    shader_.unbind();
}

// ─── Plant Shader ───────────────────────────────────────────────────────────

static const char* kPlantVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec4 iPosScale;
layout(location=3) in vec4 iColor;
layout(location=4) in vec4 iParams;

out vec3 vNormal;
out vec3 vColor;
out float vEnergy;

uniform mat4 uView;
uniform mat4 uProj;
uniform float uTime;

void main() {
    vec3 pos = aPos;
    // Wind sway
    float wind = sin(uTime * 1.5 + iPosScale.x * 0.5 + iPosScale.z * 0.3) * 0.08;
    pos.x += wind * pos.y * pos.y;
    pos.z += wind * 0.5 * pos.y * pos.y;
    
    vec3 worldPos = pos * iPosScale.w + iPosScale.xyz;
    vNormal = normalize(aNormal);
    vColor = iColor.rgb;
    vEnergy = iParams.z;
    gl_Position = uProj * uView * vec4(worldPos, 1.0);
}
)";

static const char* kPlantFS = R"(#version 330 core
in vec3 vNormal;
in vec3 vColor;
in float vEnergy;

out vec4 FragColor;

uniform vec3 uLightDir;

void main() {
    vec3 N = normalize(vNormal);
    vec3 L = normalize(-uLightDir);
    float diff = max(dot(N, L), 0.0);
    
    vec3 base = vColor * (0.5 + vEnergy * 0.5);
    vec3 ambient = base * 0.4;
    vec3 diffuse = base * diff * 0.5;
    
    // Subsurface glow for healthy plants
    vec3 glow = vec3(0.2, 0.5, 0.1) * vEnergy * 0.15;
    
    FragColor = vec4(ambient + diffuse + glow, 1.0);
}
)";

bool PlantRenderer::init(const std::string& dir) {
    try {
        shader_ = ShaderProgram(kPlantVS, kPlantFS);
    } catch (...) {
        std::fprintf(stderr, "Plant shader failed to compile\n");
        return false;
    }
    
    for (int i = 0; i < 6; ++i) {
        Mesh m = createPlantMesh(i);
        meshes_[i] = createInstancedMesh(m);
    }
    
    leafAtlas_ = Texture2D(dir + "/plants/leaf_atlas.png", true);
    barkTex_ = Texture2D(dir + "/plants/bark_albedo.png", true);
    
    return true;
}

void PlantRenderer::upload(const std::vector<PlantRenderData>& plants,
                            const Camera& cam, const LodPolicy& lod) {
    std::vector<InstanceData> buckets[6];
    glm::vec3 camPos = cam.position();
    for (const auto& p : plants) {
        float dist = glm::length(p.position - camPos);
        if (dist > lod.plantCullDist) continue;

        int archetype = p.archetype % 6;
        InstanceData inst;
        inst.position_scale = glm::vec4(p.position, p.scale);

        // Biome-based color tint
        glm::vec3 baseColor(0.25f, 0.55f, 0.15f);
        if (p.biomeId == 1) baseColor = glm::vec3(0.15f, 0.45f, 0.18f); // forest: darker
        else if (p.biomeId == 2) baseColor = glm::vec3(0.35f, 0.60f, 0.25f); // wetland: lush
        else if (p.biomeId == 3) baseColor = glm::vec3(0.45f, 0.55f, 0.20f); // alpine: yellow-green

        // Archetype variation
        if (archetype == 2) baseColor = glm::vec3(0.30f, 0.65f, 0.45f); // lily: teal-green
        if (archetype == 5) baseColor = glm::vec3(0.40f, 0.30f, 0.20f); // deadwood: brown

        inst.color = glm::vec4(baseColor * (0.5f + p.energy * 0.5f), 1.0f);
        inst.params = glm::vec4(0, 0, p.energy, 0);
        buckets[archetype].push_back(inst);
    }

    for (int i = 0; i < 6; ++i) {
        meshes_[i].upload(buckets[i]);
    }
}

void PlantRenderer::render(const Camera& cam, float time, float aspect) {
    shader_.bind();
    shader_.setUniform("uView", cam.view());
    shader_.setUniform("uProj", cam.projection(aspect));
    shader_.setUniform("uTime", time);
    shader_.setUniform("uLightDir", glm::vec3(0.4f, -0.8f, 0.3f));
    
    for (int i = 0; i < 6; ++i) {
        if (meshes_[i].instance_count > 0) {
            meshes_[i].draw();
        }
    }
    shader_.unbind();
}

// ─── Water Shader ───────────────────────────────────────────────────────────

static const char* kWaterVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUV;

out vec3 vWorldPos;
out vec2 vUV;

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vUV = aUV;
    gl_Position = uProj * uView * wp;
}
)";

static const char* kWaterFS = R"(#version 330 core
in vec3 vWorldPos;
in vec2 vUV;

out vec4 FragColor;

uniform sampler2D uNormalTex;
uniform vec3 uViewPos;
uniform float uTime;
uniform float uLevel;

void main() {
    vec2 uv1 = vUV * 4.0 + vec2(uTime * 0.02, uTime * 0.015);
    vec2 uv2 = vUV * 3.0 + vec2(-uTime * 0.015, uTime * 0.02);
    
    vec3 n1 = texture(uNormalTex, uv1).rgb * 2.0 - 1.0;
    vec3 n2 = texture(uNormalTex, uv2).rgb * 2.0 - 1.0;
    vec3 normal = normalize(n1 + n2 + vec3(0, 0, 2.0));
    
    vec3 viewDir = normalize(uViewPos - vWorldPos);
    float fresnel = pow(1.0 - max(dot(viewDir, normal), 0.0), 3.0);
    
    vec3 shallow = vec3(0.15, 0.45, 0.55);
    vec3 deep = vec3(0.05, 0.18, 0.28);
    float depth = clamp((vWorldPos.y - uLevel + 3.0) / 5.0, 0.0, 1.0);
    vec3 waterColor = mix(deep, shallow, depth);
    
    // Specular
    vec3 L = normalize(vec3(0.4, 0.8, 0.3));
    vec3 H = normalize(L + viewDir);
    float spec = pow(max(dot(normal, H), 0.0), 64.0);
    
    vec3 color = waterColor + vec3(spec * 0.5);
    color = mix(color, vec3(0.7, 0.85, 0.95), fresnel * 0.4);
    
    float alpha = 0.65 + fresnel * 0.25;
    
    FragColor = vec4(color, alpha);
}
)";

bool WaterRenderer::init(const std::string& dir) {
    try {
        shader_ = ShaderProgram(kWaterVS, kWaterFS);
    } catch (...) {
        std::fprintf(stderr, "Water shader failed to compile\n");
        return false;
    }
    normalTex_ = Texture2D(dir + "/water/water_normal.png");
    return true;
}

void WaterRenderer::upload(const WaterRenderData& data) {
    if (!mesh_.vao || data.waterLevel != cachedWaterLevel_
        || data.terrainWidth != cachedTerrainW_ || data.terrainHeight != cachedTerrainH_) {
        if (mesh_.vao) mesh_.destroy();
        mesh_ = createWaterMesh(data.terrainWidth, data.terrainHeight, data.waterLevel);
        cachedWaterLevel_ = data.waterLevel;
        cachedTerrainW_ = data.terrainWidth;
        cachedTerrainH_ = data.terrainHeight;
    }
    haveData_ = true;
}

void WaterRenderer::render(const Camera& cam, float time, float aspect) {
    if (!haveData_ || !mesh_.vao) return;
    
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    
    shader_.bind();
    shader_.setUniform("uModel", glm::mat4(1.0f));
    shader_.setUniform("uView", cam.view());
    shader_.setUniform("uProj", cam.projection(aspect));
    shader_.setUniform("uViewPos", cam.position());
    shader_.setUniform("uTime", time);
    shader_.setUniform("uLevel", cachedWaterLevel_);
    
    normalTex_.bind(0);
    shader_.setUniform("uNormalTex", 0);
    
    mesh_.draw();
    shader_.unbind();
    
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

// ─── Sky Shader ─────────────────────────────────────────────────────────────

static const char* kSkyVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec2 aUV;

out vec2 vUV;

void main() {
    vUV = aUV;
    gl_Position = vec4(aPos.xy, 1.0, 1.0);
}
)";

static const char* kSkyFS = R"(#version 330 core
in vec2 vUV;

out vec4 FragColor;

uniform sampler2D uGradient;

void main() {
    vec3 color = texture(uGradient, vec2(0.5, vUV.y)).rgb;
    FragColor = vec4(color, 1.0);
}
)";

bool SkyRenderer::init(const std::string& dir) {
    try {
        shader_ = ShaderProgram(kSkyVS, kSkyFS);
    } catch (...) {
        std::fprintf(stderr, "Sky shader failed to compile\n");
        return false;
    }
    quad_ = createQuadMesh();
    gradientTex_ = Texture2D(dir + "/environment/sky_gradient.png", true);
    return true;
}

void SkyRenderer::render(const Camera& cam) {
    (void)cam; // sky is full-screen, no view-dependent transforms
    glDisable(GL_DEPTH_TEST);
    shader_.bind();
    gradientTex_.bind(0);
    shader_.setUniform("uGradient", 0);
    quad_.draw();
    shader_.unbind();
    glEnable(GL_DEPTH_TEST);
}

} // namespace evo::render
