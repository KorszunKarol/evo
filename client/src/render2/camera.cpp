#include "camera.h"
#include <algorithm>
#include <cmath>

namespace evo::render {

glm::mat4 Camera::view() const {
    glm::vec3 eye = position();
    glm::vec3 center = (mode == CameraMode::Follow) ? followTarget : target;
    return glm::lookAt(eye, center, glm::vec3(0, 1, 0));
}

glm::mat4 Camera::projection(float aspect) const {
    return glm::perspective(glm::radians(fov), aspect, nearPlane, farPlane);
}

glm::vec3 Camera::position() const {
    if (mode == CameraMode::Orbit) {
        float cy = std::cos(orbitYaw);
        float sy = std::sin(orbitYaw);
        float cp = std::cos(orbitPitch);
        float sp = std::sin(orbitPitch);
        return target + glm::vec3(
            cy * cp * orbitDistance,
            sp * orbitDistance,
            sy * cp * orbitDistance
        );
    } else if (mode == CameraMode::Follow) {
        float cy = std::cos(orbitYaw);
        float sy = std::sin(orbitYaw);
        float cp = std::cos(orbitPitch);
        float sp = std::sin(orbitPitch);
        return followTarget + glm::vec3(
            cy * cp * orbitDistance,
            sp * orbitDistance,
            sy * cp * orbitDistance
        );
    }
    return freePos;
}

void Camera::update(GLFWwindow* window, float dt) {
    if (glfwGetKey(window, GLFW_KEY_LEFT_ALT) == GLFW_PRESS ||
        glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS) {
        if (!mouseCaptured) {
            mouseCaptured = true;
            glfwGetCursorPos(window, &lastMouseX, &lastMouseY);
        }
        double mx, my;
        glfwGetCursorPos(window, &mx, &my);
        double dx = mx - lastMouseX;
        double dy = my - lastMouseY;
        lastMouseX = mx;
        lastMouseY = my;
        
        if (mode == CameraMode::Free) {
            freeYaw += static_cast<float>(dx) * sensitivity;
            freePitch += static_cast<float>(dy) * sensitivity;
            freePitch = std::clamp(freePitch, -1.5f, 1.5f);
        } else {
            orbitYaw += static_cast<float>(dx) * sensitivity;
            orbitPitch += static_cast<float>(dy) * sensitivity;
            orbitPitch = std::clamp(orbitPitch, -1.4f, 1.4f);
        }
    } else {
        mouseCaptured = false;
    }
    
    // Scroll zoom
    // (handled externally via glfw scroll callback or simple key input)
    if (mode == CameraMode::Free) {
        glm::vec3 fwd(std::cos(freeYaw) * std::cos(freePitch),
                      std::sin(freePitch),
                      std::sin(freeYaw) * std::cos(freePitch));
        glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0, 1, 0)));
        glm::vec3 up = glm::vec3(0, 1, 0);
        
        if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) freePos += fwd * moveSpeed * dt;
        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) freePos -= fwd * moveSpeed * dt;
        if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) freePos -= right * moveSpeed * dt;
        if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) freePos += right * moveSpeed * dt;
        if (glfwGetKey(window, GLFW_KEY_Q) == GLFW_PRESS) freePos += up * moveSpeed * dt;
        if (glfwGetKey(window, GLFW_KEY_E) == GLFW_PRESS) freePos -= up * moveSpeed * dt;
    } else {
        if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) orbitDistance -= zoomSpeed * dt * 20.0f;
        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) orbitDistance += zoomSpeed * dt * 20.0f;
        orbitDistance = std::clamp(orbitDistance, 5.0f, 200.0f);
    }
}

void Camera::focusOn(const glm::vec3& point) {
    target = point;
    if (mode == CameraMode::Free) {
        freePos = point + glm::vec3(0, 30, 50);
        freeYaw = -1.57f;
        freePitch = -0.4f;
    }
}

} // namespace evo::render
