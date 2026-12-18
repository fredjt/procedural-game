#include "engine/camera.h"

#include "engine/input.h"
#include "terrain/heightfield.h"
#include "terrain/terrain_config.h"

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace demo {

Camera::Camera(const TerrainConfig& cfg, const HeightField& hf)
    : cfg_(cfg), hf_(hf) {
    // Drop the start position onto the terrain surface.
    position_.y = hf_.height(position_.x, position_.z) + cfg_.camera.eyeHeightM;
}

void Camera::update(float dt, const InputState& in) {
    const float sens = cfg_.camera.mouseSensitivity;

    // ---- look ----
    yaw_ += in.mouseDX * sens;
    pitch_ -= in.mouseDY * sens;
    const float limit = glm::pi<float>() * 0.5f - 0.03f;  // avoid gimbal flip at poles
    pitch_ = std::clamp(pitch_, -limit, limit);
    // Keep yaw in [-pi, pi] so floats stay healthy over long sessions.
    if (yaw_ >  glm::pi<float>()) yaw_ -= 2.0f * glm::pi<float>();
    if (yaw_ < -glm::pi<float>()) yaw_ += 2.0f * glm::pi<float>();

    if (in.toggleFly) fly_ = !fly_;

    // ---- move ----
    // yaw=0 faces -Z; +yaw turns toward +X.
    const glm::vec3 forwardH = glm::vec3(std::sin(yaw_), 0.0f, -std::cos(yaw_));
    const glm::vec3 rightH   = glm::vec3(std::cos(yaw_), 0.0f,  std::sin(yaw_));

    const float moveF = (in.moveForward ? 1.0f : 0.0f) - (in.moveBackward ? 1.0f : 0.0f);
    const float moveR = (in.moveRight   ? 1.0f : 0.0f) - (in.moveLeft     ? 1.0f : 0.0f);

    glm::vec3 move = forwardH * moveF + rightH * moveR;
    const float len = glm::length(move);
    if (len > 1e-4f) move = glm::normalize(move);

    const float speed = fly_ ? cfg_.camera.flySpeed : cfg_.camera.walkSpeed;
    position_ += move * speed * dt;

    if (fly_) {
        const float rise = (in.up ? 1.0f : 0.0f) - (in.down ? 1.0f : 0.0f);
        position_.y += rise * speed * dt;
        // Never sink below the terrain, even in fly mode.
        const float minY = hf_.height(position_.x, position_.z) + 0.5f;
        if (position_.y < minY) position_.y = minY;
    } else {
        // Walk mode: stay on the pad (small margin so the skirt stays visible)
        // and stick to the surface at eye height.
        const float mx = cfg_.padLengthM * 0.5f + 3.0f;
        const float mz = cfg_.padWidthM  * 0.5f + 3.0f;
        position_.x = std::clamp(position_.x, -mx, mx);
        position_.z = std::clamp(position_.z, -mz, mz);
        position_.y = hf_.height(position_.x, position_.z) + cfg_.camera.eyeHeightM;
    }
}

void Camera::debugSetPose(glm::vec3 pos, float yawRad, float pitchRad) {
    position_ = pos;
    yaw_   = yawRad;
    pitch_ = glm::clamp(pitchRad, -1.55f, 1.55f);
    fly_   = true;
}

glm::mat4 Camera::viewMatrix() const {
    const float cp = std::cos(pitch_);
    const glm::vec3 dir = glm::vec3(std::sin(yaw_) * cp,
                                    std::sin(pitch_),
                                   -std::cos(yaw_) * cp);
    return glm::lookAt(position_, position_ + dir, glm::vec3(0.0f, 1.0f, 0.0f));
}

glm::mat4 Camera::projectionMatrix(float aspect) const {
    return glm::perspective(glm::radians(cfg_.camera.fovDeg),
                            aspect,
                            cfg_.camera.nearZ,
                            cfg_.camera.farZ);
}

glm::mat4 Camera::viewProjection(float aspect) const {
    return projectionMatrix(aspect) * viewMatrix();
}

} // namespace demo
