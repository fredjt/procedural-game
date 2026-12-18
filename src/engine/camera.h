#pragma once
//
// Camera — the most primitive "player": an eye that walks the terrain.
//
// Walk mode: position sticks to the heightfield at eye height (1.62 m —
// the Minecraft eye height), WASD moves relative to yaw, mouse turns.
// Fly mode (F): free movement for inspecting the terrain while tweaking it.
//

#include <glm/glm.hpp>

namespace demo {

struct TerrainConfig;
class HeightField;
struct InputState;

class Camera {
public:
    Camera(const TerrainConfig& cfg, const HeightField& hf);

    void update(float dt, const InputState& input);

    glm::mat4 viewMatrix() const;
    glm::mat4 projectionMatrix(float aspect) const;
    glm::mat4 viewProjection(float aspect) const;

    const glm::vec3& position() const { return position_; }

    // Debug/verification hook: place the eye directly (headless screenshots,
    // see STATE_NOTE). yaw/pitch in radians; pitch clamped like mouse look.
    void debugSetPose(glm::vec3 pos, float yawRad, float pitchRad);

private:
    const TerrainConfig& cfg_;
    const HeightField&   hf_;

    glm::vec3 position_ = {0.0f, 1.62f, 24.0f};  // start near the south edge, facing the hill
    float yaw_   = 0.0f;   // 0 = facing -Z; +yaw turns right (+X)
    float pitch_ = 0.0f;   // clamped to just under +/-90 deg
    bool  fly_   = false;
};

} // namespace demo
