#pragma once

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace evo::render {

enum class CameraMode { Orbit, Free, Follow };

struct Camera {
    CameraMode mode = CameraMode::Orbit;
    glm::vec3 target{0, 0, 0};
    glm::vec3 followTarget{0, 0, 0};
    
    // Orbit params
    float orbitYaw = 0.5f;
    float orbitPitch = 0.6f;
    float orbitDistance = 60.0f;
    
    // Free params
    glm::vec3 freePos{0, 30, 50};
    float freeYaw = -1.57f;
    float freePitch = -0.4f;
    
    float fov = 60.0f;
    float nearPlane = 0.5f;
    float farPlane = 500.0f;
    
    float sensitivity = 0.005f;
    float moveSpeed = 20.0f;
    float zoomSpeed = 2.0f;
    
    bool mouseCaptured = false;
    double lastMouseX = 0, lastMouseY = 0;
    
    glm::mat4 view() const;
    glm::mat4 projection(float aspect) const;
    glm::vec3 position() const;
    
    void update(GLFWwindow* window, float dt);
    void focusOn(const glm::vec3& point);
};

} // namespace evo::render
