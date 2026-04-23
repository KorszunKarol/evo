#pragma once

#include <string>
#include <vector>
#include <stdexcept>
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace evo::render {

// ─── Shader Program ─────────────────────────────────────────────────────────

class ShaderProgram {
public:
    ShaderProgram() = default;
    explicit ShaderProgram(const char* vs_src, const char* fs_src);
    ~ShaderProgram();

    ShaderProgram(const ShaderProgram&) = delete;
    ShaderProgram& operator=(const ShaderProgram&) = delete;
    ShaderProgram(ShaderProgram&& other) noexcept;
    ShaderProgram& operator=(ShaderProgram&& other) noexcept;

    void bind() const;
    void unbind() const;
    GLuint id() const { return program_; }

    void setUniform(const char* name, int v) const;
    void setUniform(const char* name, float v) const;
    void setUniform(const char* name, const glm::vec2& v) const;
    void setUniform(const char* name, const glm::vec3& v) const;
    void setUniform(const char* name, const glm::mat4& m) const;
    void setUniform(const char* name, float v0, float v1, float v2, float v3) const;

private:
    GLuint program_{0};
};

// ─── Texture2D ──────────────────────────────────────────────────────────────

class Texture2D {
public:
    Texture2D() = default;
    explicit Texture2D(const std::string& path, bool srgb = false);
    ~Texture2D();

    Texture2D(const Texture2D&) = delete;
    Texture2D& operator=(const Texture2D&) = delete;
    Texture2D(Texture2D&& other) noexcept;
    Texture2D& operator=(Texture2D&& other) noexcept;

    void bind(int slot) const;
    GLuint id() const { return id_; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    GLuint id_{0};
    int width_{0};
    int height_{0};
};

// ─── Mesh Builders ──────────────────────────────────────────────────────────

struct Mesh {
    GLuint vao{0};
    GLuint vbo{0};
    GLuint ebo{0};
    GLsizei index_count{0};

    void draw() const;
    void drawInstanced(int instance_count) const;
    void destroy();
};

struct InstanceData {
    glm::vec4 position_scale;  // xyz = pos, w = scale
    glm::vec4 color;           // rgba
    glm::vec4 params;          // x=heading, y=anim_phase, z=energy, w=type
};

Mesh createTerrainMesh(const struct TerrainMeshData& data);

Mesh createWaterMesh(float width, float height, float level);

Mesh createCreatureMesh(int archetype);
Mesh createPlantMesh(int archetype);

Mesh createQuadMesh();

// Instanced mesh wrapper
struct InstancedMesh {
    Mesh mesh;
    GLuint instance_vbo{0};
    int instance_count{0};

    void upload(const std::vector<InstanceData>& instances);
    void draw() const;
    void destroy();
};

InstancedMesh createInstancedMesh(const Mesh& mesh);

} // namespace evo::render
