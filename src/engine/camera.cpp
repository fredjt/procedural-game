#include "engine/camera.h"

#include "terrain/terrain_config.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <cmath>

namespace demo {

Camera::Camera(const TerrainConfig& cfg)
    : cfg_(cfg) {}

void Camera::setPose(glm::vec3 eyePos, float yawRad, float pitchRad) {
    eye_   = eyePos;
    yaw_   = yawRad;
    pitch_ = pitchRad;
}

glm::mat4 Camera::viewMatrix() const {
    const float cp = std::cos(pitch_);
    const glm::vec3 dir = glm::vec3(std::sin(yaw_) * cp,
                                    std::sin(pitch_),
                                   -std::cos(yaw_) * cp);
    return glm::lookAt(eye_, eye_ + dir, glm::vec3(0.0f, 1.0f, 0.0f));
}

glm::mat4 Camera::projectionMatrix(float aspect) const {
    return glm::perspective(glm::radians(cfg_.camera.fovDeg), aspect,
                            cfg_.camera.nearZ, cfg_.camera.farZ);
}

glm::mat4 Camera::viewProjection(float aspect) const {
    return projectionMatrix(aspect) * viewMatrix();
}

} // namespace demo
