#include "gfx_core.h"
#include "render_contract.h"

#include <cstdio>
#include <cstring>
#include <algorithm>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

namespace evo::render {

// ─── Shader Program ─────────────────────────────────────────────────────────

static GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::fprintf(stderr, "Shader compile error:\n%s\n", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

ShaderProgram::ShaderProgram(const char* vs_src, const char* fs_src) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        throw std::runtime_error("shader compilation failed");
    }
    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(program_, sizeof(log), nullptr, log);
        std::fprintf(stderr, "Shader link error:\n%s\n", log);
        glDeleteProgram(program_);
        program_ = 0;
        throw std::runtime_error("shader linking failed");
    }
}

ShaderProgram::~ShaderProgram() {
    if (program_) glDeleteProgram(program_);
}

ShaderProgram::ShaderProgram(ShaderProgram&& other) noexcept : program_(other.program_) {
    other.program_ = 0;
}

ShaderProgram& ShaderProgram::operator=(ShaderProgram&& other) noexcept {
    if (this != &other) {
        if (program_) glDeleteProgram(program_);
        program_ = other.program_;
        other.program_ = 0;
    }
    return *this;
}

void ShaderProgram::bind() const { glUseProgram(program_); }
void ShaderProgram::unbind() const { glUseProgram(0); }

void ShaderProgram::setUniform(const char* name, int v) const {
    glUniform1i(glGetUniformLocation(program_, name), v);
}
void ShaderProgram::setUniform(const char* name, float v) const {
    glUniform1f(glGetUniformLocation(program_, name), v);
}
void ShaderProgram::setUniform(const char* name, const glm::vec2& v) const {
    glUniform2f(glGetUniformLocation(program_, name), v.x, v.y);
}
void ShaderProgram::setUniform(const char* name, const glm::vec3& v) const {
    glUniform3f(glGetUniformLocation(program_, name), v.x, v.y, v.z);
}
void ShaderProgram::setUniform(const char* name, const glm::mat4& m) const {
    glUniformMatrix4fv(glGetUniformLocation(program_, name), 1, GL_FALSE, glm::value_ptr(m));
}
void ShaderProgram::setUniform(const char* name, float v0, float v1, float v2, float v3) const {
    glUniform4f(glGetUniformLocation(program_, name), v0, v1, v2, v3);
}

// ─── Texture2D ──────────────────────────────────────────────────────────────

Texture2D::Texture2D(const std::string& path, bool srgb) {
    int channels = 0;
    stbi_set_flip_vertically_on_load(0);
    unsigned char* data = stbi_load(path.c_str(), &width_, &height_, &channels, 0);
    if (!data) {
        std::fprintf(stderr, "Failed to load texture: %s\n", path.c_str());
        return;
    }

    glGenTextures(1, &id_);
    glBindTexture(GL_TEXTURE_2D, id_);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    GLenum format = GL_RGB;
    GLenum internal = srgb ? GL_SRGB8 : GL_RGB;
    if (channels == 1) { format = GL_RED; internal = GL_RED; }
    else if (channels == 4) { format = GL_RGBA; internal = srgb ? GL_SRGB8_ALPHA8 : GL_RGBA; }

    glTexImage2D(GL_TEXTURE_2D, 0, internal, width_, height_, 0, format, GL_UNSIGNED_BYTE, data);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);

    stbi_image_free(data);
}

Texture2D::~Texture2D() {
    if (id_) glDeleteTextures(1, &id_);
}

Texture2D::Texture2D(Texture2D&& other) noexcept
    : id_(other.id_), width_(other.width_), height_(other.height_) {
    other.id_ = 0;
}

Texture2D& Texture2D::operator=(Texture2D&& other) noexcept {
    if (this != &other) {
        if (id_) glDeleteTextures(1, &id_);
        id_ = other.id_;
        width_ = other.width_;
        height_ = other.height_;
        other.id_ = 0;
    }
    return *this;
}

void Texture2D::bind(int slot) const {
    glActiveTexture(GL_TEXTURE0 + slot);
    glBindTexture(GL_TEXTURE_2D, id_);
}

// ─── Mesh Utilities ─────────────────────────────────────────────────────────

void Mesh::draw() const {
    glBindVertexArray(vao);
    glDrawElements(GL_TRIANGLES, index_count, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
}

void Mesh::drawInstanced(int instance_count) const {
    glBindVertexArray(vao);
    glDrawElementsInstanced(GL_TRIANGLES, index_count, GL_UNSIGNED_INT, nullptr, instance_count);
    glBindVertexArray(0);
}

void Mesh::destroy() {
    if (ebo) { glDeleteBuffers(1, &ebo); ebo = 0; }
    if (vbo) { glDeleteBuffers(1, &vbo); vbo = 0; }
    if (vao) { glDeleteVertexArrays(1, &vao); vao = 0; }
    index_count = 0;
}

Mesh createTerrainMesh(const TerrainMeshData& data) {
    std::vector<float> verts;
    verts.reserve(data.vertices.size() * 12);
    for (const auto& v : data.vertices) {
        verts.push_back(v.x);  verts.push_back(v.y);  verts.push_back(v.z);
        verts.push_back(v.nx); verts.push_back(v.ny); verts.push_back(v.nz);
        verts.push_back(v.u);  verts.push_back(v.v);
        verts.push_back(v.w0); verts.push_back(v.w1); verts.push_back(v.w2);
        verts.push_back(v.slope);
    }

    Mesh m;
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glGenBuffers(1, &m.ebo);

    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, data.indices.size() * sizeof(uint32_t), data.indices.data(), GL_STATIC_DRAW);

    GLsizei stride = 12 * sizeof(float);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, stride, (void*)(8 * sizeof(float)));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, stride, (void*)(11 * sizeof(float)));

    glBindVertexArray(0);
    m.index_count = static_cast<GLsizei>(data.indices.size());
    return m;
}

Mesh createWaterMesh(float width, float height, float level) {
    float verts[] = {
        0,     level, 0,       0, 1, 0,   0, 0,
        width, level, 0,       0, 1, 0,   1, 0,
        width, level, height,  0, 1, 0,   1, 1,
        0,     level, height,  0, 1, 0,   0, 1,
    };
    unsigned int indices[] = { 0, 2, 1, 0, 3, 2 };

    Mesh m;
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glGenBuffers(1, &m.ebo);

    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(6 * sizeof(float)));

    glBindVertexArray(0);
    m.index_count = 6;
    return m;
}

static void pushBox(std::vector<float>& v, std::vector<unsigned int>& idx,
                    const glm::vec3& c, const glm::vec3& h) {
    unsigned int base = static_cast<unsigned int>(v.size() / 6);
    float verts[8][3] = {
        {c.x-h.x, c.y-h.y, c.z-h.z}, {c.x+h.x, c.y-h.y, c.z-h.z},
        {c.x+h.x, c.y+h.y, c.z-h.z}, {c.x-h.x, c.y+h.y, c.z-h.z},
        {c.x-h.x, c.y-h.y, c.z+h.z}, {c.x+h.x, c.y-h.y, c.z+h.z},
        {c.x+h.x, c.y+h.y, c.z+h.z}, {c.x-h.x, c.y+h.y, c.z+h.z},
    };
    int faces[6][4] = {
        {0,1,2,3}, {5,4,7,6}, {3,2,6,7}, {1,0,4,5}, {4,0,3,7}, {1,5,6,2}
    };
    for (int f = 0; f < 6; ++f) {
        glm::vec3 a(verts[faces[f][0]][0], verts[faces[f][0]][1], verts[faces[f][0]][2]);
        glm::vec3 b(verts[faces[f][1]][0], verts[faces[f][1]][1], verts[faces[f][1]][2]);
        glm::vec3 c_(verts[faces[f][2]][0], verts[faces[f][2]][1], verts[faces[f][2]][2]);
        glm::vec3 n = glm::normalize(glm::cross(b - a, c_ - a));
        for (int i = 0; i < 4; ++i) {
            v.push_back(verts[faces[f][i]][0]);
            v.push_back(verts[faces[f][i]][1]);
            v.push_back(verts[faces[f][i]][2]);
            v.push_back(n.x); v.push_back(n.y); v.push_back(n.z);
        }
        idx.push_back(base + f*4 + 0);
        idx.push_back(base + f*4 + 1);
        idx.push_back(base + f*4 + 2);
        idx.push_back(base + f*4 + 0);
        idx.push_back(base + f*4 + 2);
        idx.push_back(base + f*4 + 3);
    }
}

Mesh createCreatureMesh(int archetype) {
    std::vector<float> v;
    std::vector<unsigned int> idx;

    if (archetype == 0) { // Herbivore: rounded, sturdy
        pushBox(v, idx, {0, 0.55f, 0}, {0.38f, 0.28f, 0.50f});   // body
        pushBox(v, idx, {0, 0.28f, 0.55f}, {0.18f, 0.18f, 0.22f}); // head
        pushBox(v, idx, {0, 0.28f, -0.55f}, {0.10f, 0.10f, 0.25f}); // tail
        pushBox(v, idx, {-0.25f, 0.14f, 0.25f}, {0.06f, 0.14f, 0.06f}); // FL leg
        pushBox(v, idx, { 0.25f, 0.14f, 0.25f}, {0.06f, 0.14f, 0.06f}); // FR leg
        pushBox(v, idx, {-0.25f, 0.14f, -0.25f}, {0.06f, 0.14f, 0.06f}); // BL leg
        pushBox(v, idx, { 0.25f, 0.14f, -0.25f}, {0.06f, 0.14f, 0.06f}); // BR leg
    } else if (archetype == 1) { // Grazer: longer neck
        pushBox(v, idx, {0, 0.50f, 0}, {0.42f, 0.25f, 0.55f});
        pushBox(v, idx, {0, 0.75f, 0.45f}, {0.15f, 0.25f, 0.18f}); // long neck
        pushBox(v, idx, {0, 0.85f, 0.62f}, {0.16f, 0.14f, 0.20f}); // head
        pushBox(v, idx, {0, 0.22f, -0.60f}, {0.08f, 0.08f, 0.28f}); // tail
        pushBox(v, idx, {-0.28f, 0.12f, 0.28f}, {0.06f, 0.12f, 0.06f});
        pushBox(v, idx, { 0.28f, 0.12f, 0.28f}, {0.06f, 0.12f, 0.06f});
        pushBox(v, idx, {-0.28f, 0.12f, -0.28f}, {0.06f, 0.12f, 0.06f});
        pushBox(v, idx, { 0.28f, 0.12f, -0.28f}, {0.06f, 0.12f, 0.06f});
    } else if (archetype == 2) { // Carnivore: compact, muscular
        pushBox(v, idx, {0, 0.48f, 0}, {0.32f, 0.30f, 0.48f});
        pushBox(v, idx, {0, 0.45f, 0.52f}, {0.22f, 0.20f, 0.26f}); // big head
        pushBox(v, idx, {0, 0.25f, -0.55f}, {0.08f, 0.08f, 0.35f}); // long tail
        pushBox(v, idx, {-0.22f, 0.15f, 0.22f}, {0.07f, 0.15f, 0.07f});
        pushBox(v, idx, { 0.22f, 0.15f, 0.22f}, {0.07f, 0.15f, 0.07f});
        pushBox(v, idx, {-0.22f, 0.15f, -0.22f}, {0.07f, 0.15f, 0.07f});
        pushBox(v, idx, { 0.22f, 0.15f, -0.22f}, {0.07f, 0.15f, 0.07f});
    } else { // Stalker: tall, slender
        pushBox(v, idx, {0, 0.65f, 0}, {0.28f, 0.22f, 0.45f});
        pushBox(v, idx, {0, 0.82f, 0.42f}, {0.14f, 0.18f, 0.18f});
        pushBox(v, idx, {0, 0.22f, -0.55f}, {0.06f, 0.06f, 0.38f});
        pushBox(v, idx, {-0.20f, 0.28f, 0.20f}, {0.05f, 0.28f, 0.05f});
        pushBox(v, idx, { 0.20f, 0.28f, 0.20f}, {0.05f, 0.28f, 0.05f});
        pushBox(v, idx, {-0.20f, 0.28f, -0.20f}, {0.05f, 0.28f, 0.05f});
        pushBox(v, idx, { 0.20f, 0.28f, -0.20f}, {0.05f, 0.28f, 0.05f});
    }

    Mesh m;
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glGenBuffers(1, &m.ebo);

    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(float), v.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * sizeof(unsigned int), idx.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)(3 * sizeof(float)));

    glBindVertexArray(0);
    m.index_count = static_cast<GLsizei>(idx.size());
    return m;
}

Mesh createPlantMesh(int archetype) {
    std::vector<float> v;
    std::vector<unsigned int> idx;

    if (archetype == 0) { // Tree: trunk + canopy
        pushBox(v, idx, {0, 0.6f, 0}, {0.08f, 0.6f, 0.08f}); // trunk
        pushBox(v, idx, {0, 1.4f, 0}, {0.45f, 0.35f, 0.45f}); // canopy
    } else if (archetype == 1) { // Reed: tall thin
        pushBox(v, idx, {0, 0.9f, 0}, {0.04f, 0.9f, 0.04f});
        pushBox(v, idx, {0, 1.65f, 0}, {0.06f, 0.15f, 0.06f}); // seed head
    } else if (archetype == 2) { // Lily pad
        pushBox(v, idx, {0, 0.04f, 0}, {0.35f, 0.02f, 0.35f});
        pushBox(v, idx, {0, 0.12f, 0}, {0.06f, 0.10f, 0.06f}); // flower
    } else if (archetype == 3) { // Shrub
        pushBox(v, idx, {0, 0.35f, 0}, {0.30f, 0.35f, 0.30f});
    } else if (archetype == 4) { // Moss: low, wide
        pushBox(v, idx, {0, 0.06f, 0}, {0.25f, 0.04f, 0.25f});
    } else { // Deadwood
        pushBox(v, idx, {0, 0.4f, 0}, {0.06f, 0.4f, 0.06f});
        pushBox(v, idx, {0.1f, 0.5f, 0}, {0.04f, 0.2f, 0.04f}); // branch
    }

    Mesh m;
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glGenBuffers(1, &m.ebo);

    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(float), v.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * sizeof(unsigned int), idx.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)(3 * sizeof(float)));

    glBindVertexArray(0);
    m.index_count = static_cast<GLsizei>(idx.size());
    return m;
}

Mesh createQuadMesh() {
    float verts[] = {
        -1, -1, 0,  0, 0,
         1, -1, 0,  1, 0,
         1,  1, 0,  1, 1,
        -1,  1, 0,  0, 1,
    };
    unsigned int idx[] = { 0, 1, 2, 0, 2, 3 };

    Mesh m;
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glGenBuffers(1, &m.ebo);

    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));

    glBindVertexArray(0);
    m.index_count = 6;
    return m;
}

// ─── Instanced Mesh ─────────────────────────────────────────────────────────

InstancedMesh createInstancedMesh(const Mesh& mesh) {
    InstancedMesh im;
    im.mesh = mesh;
    glGenBuffers(1, &im.instance_vbo);

    glBindVertexArray(mesh.vao);
    glBindBuffer(GL_ARRAY_BUFFER, im.instance_vbo);

    GLsizei stride = sizeof(InstanceData);
    // instance position_scale
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(InstanceData, position_scale));
    glVertexAttribDivisor(2, 1);
    // instance color
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(InstanceData, color));
    glVertexAttribDivisor(3, 1);
    // instance params
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(InstanceData, params));
    glVertexAttribDivisor(4, 1);

    glBindVertexArray(0);
    return im;
}

void InstancedMesh::upload(const std::vector<InstanceData>& instances) {
    glBindBuffer(GL_ARRAY_BUFFER, instance_vbo);
    glBufferData(GL_ARRAY_BUFFER, instances.size() * sizeof(InstanceData), instances.data(), GL_DYNAMIC_DRAW);
    instance_count = static_cast<int>(instances.size());
}

void InstancedMesh::draw() const {
    glBindVertexArray(mesh.vao);
    glDrawElementsInstanced(GL_TRIANGLES, mesh.index_count, GL_UNSIGNED_INT, nullptr, instance_count);
    glBindVertexArray(0);
}

void InstancedMesh::destroy() {
    if (instance_vbo) { glDeleteBuffers(1, &instance_vbo); instance_vbo = 0; }
    mesh.destroy();
    instance_count = 0;
}

} // namespace evo::render
