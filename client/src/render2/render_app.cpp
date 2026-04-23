#include "render_app.h"
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

namespace evo::render {

static void glfwErrorCallback(int code, const char* desc) {
    std::fprintf(stderr, "GLFW error (%d): %s\n", code, desc);
}

static std::string resolveAssetDir() {
    const char* candidates[] = {
        "assets/textures",
        "../assets/textures",
        "../../assets/textures",
    };
    for (const char* c : candidates) {
        // Simple existence check via fopen
        std::string test = std::string(c) + "/terrain/grass_albedo.png";
        FILE* f = std::fopen(test.c_str(), "rb");
        if (f) { std::fclose(f); return c; }
    }
    std::fprintf(stderr, "Warning: could not resolve asset directory, falling back to assets/textures\n");
    return "assets/textures";
}

RenderApp::RenderApp() = default;
RenderApp::~RenderApp() { shutdown(); }

bool RenderApp::init() {
    glfwSetErrorCallback(glfwErrorCallback);
    if (!glfwInit()) {
        std::fprintf(stderr, "Failed to init GLFW\n");
        return false;
    }
    
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    
    window_ = glfwCreateWindow(1600, 900, "Evolution Simulation - Procedural World", nullptr, nullptr);
    if (!window_) {
        std::fprintf(stderr, "Failed to create window\n");
        glfwTerminate();
        return false;
    }
    
    glfwMakeContextCurrent(window_);
    glfwSwapInterval(1);
    
    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)) {
        std::fprintf(stderr, "Failed to load GLAD\n");
        return false;
    }
    
    std::fprintf(stderr, "OpenGL %s on %s\n",
        glGetString(GL_VERSION), glGetString(GL_RENDERER));
    
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window_, true);
    ImGui_ImplOpenGL3_Init("#version 330");
    
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    
    camera_.mode = CameraMode::Orbit;
    camera_.orbitYaw = 0.8f;
    camera_.orbitPitch = 0.7f;
    camera_.orbitDistance = 80.0f;
    
    initialized_ = true;
    return true;
}

bool RenderApp::initRenderers() {
    std::string assetDir = resolveAssetDir();
    std::fprintf(stderr, "Using asset directory: %s\n", assetDir.c_str());
    if (!terrainRenderer_.init(assetDir)) return false;
    if (!entityRenderer_.init(assetDir)) return false;
    if (!plantRenderer_.init(assetDir)) return false;
    if (!waterRenderer_.init(assetDir)) return false;
    if (!skyRenderer_.init(assetDir)) return false;
    return true;
}

void RenderApp::shutdown() {
    if (!initialized_) return;
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    if (window_) glfwDestroyWindow(window_);
    glfwTerminate();
    initialized_ = false;
}

bool RenderApp::beginFrame(float& outDt) {
    if (glfwWindowShouldClose(window_)) return false;
    
    static auto lastTime = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    outDt = std::chrono::duration<float>(now - lastTime).count();
    lastTime = now;
    
    fpsTimer_ += outDt;
    frameCount_++;
    if (fpsTimer_ >= 1.0f) {
        fps_ = frameCount_;
        frameTime_ = outDt * 1000.0f;
        frameCount_ = 0;
        fpsTimer_ -= 1.0f;
    }
    
    glfwPollEvents();
    processInput(window_, outDt);
    updateCamera(window_, outDt);
    return true;
}

void RenderApp::endFrame() {
    glfwSwapBuffers(window_);
}

void RenderApp::renderSnapshot(const RenderSnapshot& snapshot) {
    time_ += frameTime_ * 0.001f; // approximate delta for animation
    renderFrame(snapshot);
}

void RenderApp::renderFrame(const RenderSnapshot& snapshot) {
    int w, h;
    glfwGetFramebufferSize(window_, &w, &h);
    glViewport(0, 0, w, h);
    float aspect = (w > 0 && h > 0) ? static_cast<float>(w) / h : 1.0f;
    
    // Sky
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    skyRenderer_.render(camera_);
    
    entityCount_ = static_cast<int>(snapshot.creatures.size());
    plantCount_ = static_cast<int>(snapshot.plants.size());
    
    // Upload dynamic data (with LOD culling)
    entityRenderer_.upload(snapshot.creatures, camera_, snapshot.lod);
    plantRenderer_.upload(snapshot.plants, camera_, snapshot.lod);
    waterRenderer_.upload(snapshot.water);
    
    // Terrain (static, uploaded once externally or via snapshot)
    if (!snapshot.terrain.vertices.empty()) {
        terrainRenderer_.upload(snapshot.terrain);
    }
    terrainRenderer_.render(camera_, time_, aspect);
    
    // Water
    waterRenderer_.render(camera_, time_, aspect);
    
    // Plants
    plantRenderer_.render(camera_, time_, aspect);
    
    // Creatures
    entityRenderer_.render(camera_, time_, aspect);
    
    // UI
    drawUI(snapshot.simTime, entityCount_, plantCount_);
}

void RenderApp::renderUI(float simTime, int entityCount, int plantCount) {
    drawUI(simTime, entityCount, plantCount);
}

void RenderApp::drawUI(float simTime, int entityCount, int plantCount) {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    
    ImGui::Begin("Evolution Viewer");
    ImGui::Text("FPS: %d  Frame: %.2f ms", fps_, frameTime_);
    ImGui::Text("Time: %.1f s", simTime);
    ImGui::Separator();
    ImGui::Text("Entities: %d", entityCount);
    ImGui::Text("Plants: %d", plantCount);
    ImGui::Separator();
    
    if (ImGui::Button(paused_ ? "Resume" : "Pause")) paused_ = !paused_;
    ImGui::SameLine();
    if (ImGui::Button("Step")) stepOnce_ = true;
    ImGui::SliderFloat("Speed", &simSpeed_, 0.1f, 5.0f);
    
    ImGui::Separator();
    const char* modes[] = {"Orbit", "Free"};
    int modeIdx = camera_.mode == CameraMode::Free ? 1 : 0;
    if (ImGui::Combo("Camera", &modeIdx, modes, 2)) {
        camera_.mode = modeIdx == 1 ? CameraMode::Free : CameraMode::Orbit;
    }
    
    if (ImGui::Button("Reset Camera")) {
        if (camera_.mode == CameraMode::Orbit) {
            camera_.orbitYaw = 0.8f;
            camera_.orbitPitch = 0.7f;
            camera_.orbitDistance = 80.0f;
        }
    }
    
    ImGui::End();
    
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void RenderApp::processInput(GLFWwindow* window, float dt) {
    (void)dt;
    if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
        glfwSetWindowShouldClose(window, GLFW_TRUE);
    }
    
    static bool spaceLatch = false;
    if (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS) {
        if (!spaceLatch) {
            paused_ = !paused_;
            spaceLatch = true;
        }
    } else {
        spaceLatch = false;
    }
    
    static bool nLatch = false;
    if (glfwGetKey(window, GLFW_KEY_N) == GLFW_PRESS) {
        if (!nLatch) {
            stepOnce_ = true;
            nLatch = true;
        }
    } else {
        nLatch = false;
    }
    
    if (glfwGetKey(window, GLFW_KEY_1) == GLFW_PRESS) camera_.mode = CameraMode::Orbit;
    if (glfwGetKey(window, GLFW_KEY_2) == GLFW_PRESS) camera_.mode = CameraMode::Free;
    
    static bool rLatch = false;
    if (glfwGetKey(window, GLFW_KEY_R) == GLFW_PRESS) {
        if (!rLatch) {
            if (camera_.mode == CameraMode::Orbit) {
                camera_.orbitYaw = 0.8f;
                camera_.orbitPitch = 0.7f;
                camera_.orbitDistance = 80.0f;
            }
            rLatch = true;
        }
    } else {
        rLatch = false;
    }
}

void RenderApp::updateCamera(GLFWwindow* window, float dt) {
    camera_.update(window, dt);
}

} // namespace evo::render
