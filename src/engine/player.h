#pragma once
//
// Player — the entity that rides the heightfield. The camera is a pure view
// that looks through the player's eye (Camera::setPose); all body state and
// physics live here.
//
// Walk: gravity, Space jump, per-axis step-up / step-down and slope gating
// with slide along blocked axes (a capsule-like body approximated by feet +
// ground normal — enough for a smooth heightfield, no capsule-vs-triangle
// work). Fly (F): free movement for inspecting the terrain.
//
#include <glm/glm.hpp>

namespace demo {

struct TerrainConfig;
class HeightField;
struct InputState;

class Player {
public:
    Player(const TerrainConfig& cfg, const HeightField& hf);

    void update(float dt, const InputState& in);

    glm::vec3 pos()  const { return pos_; }   // feet in walk mode, eye in fly
    glm::vec3 eye()  const;                   // pos + eye height when walking
    bool      grounded() const { return grounded_; }
    bool      fly()      const { return fly_; }
    float     yaw()      const { return yaw_; }
    float     pitch()    const { return pitch_; }

    // Debug/verification hook: place the eye directly (headless screenshots
    // and camera pans, see STATE_NOTE). fly selects the movement mode.
    void debugSetEye(glm::vec3 eyePos, float yawRad, float pitchRad, bool fly);

private:
    // One horizontal axis of a grounded step: snaps up onto gentle rises,
    // slides when the ground is a wall or too steep, steps off cliffs.
    void groundedStep(glm::vec3 delta, float dt);
    void airMove(glm::vec3 wish, float speed, float dt);

    const TerrainConfig& cfg_;
    const HeightField&   hf_;

    glm::vec3 pos_  = {0.0f, 0.0f, 24.0f};  // feet; spawn near the south edge
    glm::vec3 vel_  = {0.0f, 0.0f, 0.0f};
    float yaw_   = 0.0f;   // 0 = facing -Z; +yaw turns right (+X)
    float pitch_ = 0.0f;   // clamped to just under +/-90 deg
    bool  grounded_ = true;
    bool  fly_      = false;
    bool  prevUp_   = false;
};

} // namespace demo
