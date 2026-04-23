#pragma once

#include <memory>
#include <string>
#include "camera.h"
#include "world_renderer.h"
#include "render_contract.h"

struct GLFWwindow;

namespace evo::render {

class RenderApp {
public:
    RenderApp();
    ~RenderApp();

    bool init();
    bool initRenderers();
    
    // Returns false when window should close
    bool beginFrame(float& outDt);
    void endFrame();
    
    void renderSnapshot(const RenderSnapshot& snapshot);
    void renderUI(float simTime, int entityCount, int plantCount);
    
    void processInput(GLFWwindow* window, float dt);
    void updateCamera(GLFWwindow* window, float dt);
    
    void shutdown();

    Camera& camera() { return camera_; }
    GLFWwindow* window() { return window_; }
    
    bool paused() const { return paused_; }
    void setPaused(bool v) { paused_ = v; }
    bool stepOnce() const { return stepOnce_; }
    void clearStepOnce() { stepOnce_ = false; }
    float simSpeed() const { return simSpeed_; }
    void setSimSpeed(float v) { simSpeed_ = v; }
    
    float time() const { return time_; }
    int fps() const { return fps_; }
    float frameTime() const { return frameTime_; }

private:
    void renderFrame(const RenderSnapshot& snapshot);
    void drawUI(float simTime, int entityCount, int plantCount);

    GLFWwindow* window_ = nullptr;
    Camera camera_;
    
    TerrainRenderer terrainRenderer_;
    EntityRenderer entityRenderer_;
    PlantRenderer plantRenderer_;
    WaterRenderer waterRenderer_;
    SkyRenderer skyRenderer_;
    
    bool initialized_ = false;
    bool paused_ = false;
    bool stepOnce_ = false;
    float simSpeed_ = 1.0f;
    float time_ = 0.0f;
    
    int fps_ = 0;
    float frameTime_ = 0.0f;
    
    int entityCount_ = 0;
    int plantCount_ = 0;
    
    float fpsTimer_ = 0.0f;
    int frameCount_ = 0;
};

} // namespace evo::render
