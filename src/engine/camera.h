#pragma once
//
// Camera — a pure view: an eye position plus orientation and the view/proj
// matrices. The player owns the body (Player); each frame the eye and look
// are fed in with setPose(). Kept separate so the render path never needs
// to know about physics, and physics never needs to know about rendering.
//
#include <glm/glm.hpp>

namespace demo {

struct TerrainConfig;

class Camera {
public:
    explicit Camera(const TerrainConfig& cfg);

    // Feed the view from the player each frame (yaw/pitch in radians).
    void setPose(glm::vec3 eyePos, float yawRad, float pitchRad);

    glm::mat4 viewMatrix() const;
    glm::mat4 projectionMatrix(float aspect) const;
    glm::mat4 viewProjection(float aspect) const;

    const glm::vec3& position() const { return eye_; }

private:
    const TerrainConfig& cfg_;

    glm::vec3 eye_   = {0.0f, 1.62f, 24.0f};
    float yaw_   = 0.0f;   // 0 = facing -Z; +yaw turns right (+X)
    float pitch_ = 0.0f;
};

} // namespace demo
