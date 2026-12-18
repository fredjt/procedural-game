#include "engine/player.h"

#include "engine/input.h"
#include "terrain/heightfield.h"
#include "terrain/terrain_config.h"

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace demo {

Player::Player(const TerrainConfig& cfg, const HeightField& hf)
    : cfg_(cfg), hf_(hf) {
    // Drop the spawn onto the terrain surface.
    pos_.y = hf_.height(pos_.x, pos_.z);
}

glm::vec3 Player::eye() const {
    return fly_ ? pos_ : pos_ + glm::vec3(0.0f, cfg_.player.eyeHeightM, 0.0f);
}

void Player::update(float dt, const InputState& in) {
    const float sens = cfg_.player.mouseSensitivity;

    // ---- look ----
    yaw_ += in.mouseDX * sens;
    pitch_ -= in.mouseDY * sens;
    const float limit = glm::pi<float>() * 0.5f - 0.03f;  // avoid gimbal flip
    pitch_ = std::clamp(pitch_, -limit, limit);
    if (yaw_ >  glm::pi<float>()) yaw_ -= 2.0f * glm::pi<float>();
    if (yaw_ < -glm::pi<float>()) yaw_ += 2.0f * glm::pi<float>();

    if (in.toggleFly) fly_ = !fly_;

    // ---- wish direction: yaw=0 faces -Z; +yaw turns toward +X ----
    const glm::vec3 forwardH = glm::vec3(std::sin(yaw_), 0.0f, -std::cos(yaw_));
    const glm::vec3 rightH   = glm::vec3(std::cos(yaw_), 0.0f,  std::sin(yaw_));
    const float moveF = (in.moveForward ? 1.0f : 0.0f) - (in.moveBackward ? 1.0f : 0.0f);
    const float moveR = (in.moveRight   ? 1.0f : 0.0f) - (in.moveLeft     ? 1.0f : 0.0f);
    glm::vec3 wish = forwardH * moveF + rightH * moveR;
    const float wlen = glm::length(wish);
    if (wlen > 1e-4f) wish /= wlen;

    if (fly_) {
        const float speed = cfg_.player.flySpeedMps;
        pos_ += wish * speed * dt;
        const float rise = (in.up ? 1.0f : 0.0f) - (in.down ? 1.0f : 0.0f);
        pos_.y += rise * speed * dt;
        // Never sink below the terrain, even in fly mode.
        const float minY = hf_.height(pos_.x, pos_.z) + 0.5f;
        if (pos_.y < minY) pos_.y = minY;
        grounded_ = false;
        prevUp_   = in.up;
        return;
    }

    const bool run = in.down;  // Shift runs on foot
    const float speed = run ? cfg_.player.runSpeedMps : cfg_.player.walkSpeedMps;

    // ---- jump: Space edge while grounded ----
    if (in.up && !prevUp_ && grounded_) {
        vel_.y = cfg_.player.jumpSpeedMps;
        grounded_ = false;
    }
    prevUp_ = in.up;

    if (grounded_) {
        groundedStep(wish * speed * dt, dt);
    } else {
        airMove(wish, speed, dt);
    }

    // Walk stays on the pad (small margin so the skirt stays visible).
    const float mx = cfg_.padLengthM * 0.5f + 3.0f;
    const float mz = cfg_.padWidthM  * 0.5f + 3.0f;
    const bool clamped =
        pos_.x < -mx || pos_.x > mx || pos_.z < -mz || pos_.z > mz;
    if (clamped) {
        pos_.x = std::clamp(pos_.x, -mx, mx);
        pos_.z = std::clamp(pos_.z, -mz, mz);
        pos_.y = hf_.height(pos_.x, pos_.z);
        if (vel_.y < 0.0f) vel_.y = 0.0f;
        grounded_ = true;
    }
}

// One grounded horizontal step. Snap up onto rises within stepUpM, slide
// when the candidate is a wall (rise too big) or too steep, step off cliffs
// (drop beyond stepDownM) into a fall.
void Player::groundedStep(glm::vec3 delta, float dt) {
    (void)dt;
    const auto& pc = cfg_.player;
    // Axes 0 and 2: x and z. (glm vec3 is [x, y, z] — axis 1 is up, and the
    // heightfield owns y; stepping axis 1 moved nothing, ever.)
    for (int axis : {0, 2}) {
        glm::vec3 cand = pos_;
        cand[axis] += delta[axis];

        const float gy = hf_.height(cand.x, cand.z);
        if (gy - pos_.y > pc.stepUpM) continue;              // wall: slide
        glm::vec3 n;
        hf_.normal(cand.x, cand.z, n);
        const float slopeDeg =
            std::acos(std::clamp(n.y, -1.0f, 1.0f)) * 180.0f / glm::pi<float>();
        if (slopeDeg > pc.maxSlopeDeg) continue;             // too steep: slide
        if (gy < pos_.y - pc.stepDownM) {                    // cliff: step off
            grounded_ = false;
            vel_ = {0.0f, 0.0f, 0.0f};
            return;
        }
        pos_ = cand;
        pos_.y = gy;  // snap up or down: stay glued while gentle
    }
}

// Airborne: full wish control horizontally, gravity vertically, land on the
// surface when descending through it.
void Player::airMove(glm::vec3 wish, float speed, float dt) {
    vel_.y -= cfg_.player.gravityMps2 * dt;
    pos_.x += wish.x * speed * dt;
    pos_.z += wish.z * speed * dt;
    pos_.y += vel_.y * dt;

    const float gy = hf_.height(pos_.x, pos_.z);
    if (pos_.y <= gy && vel_.y <= 0.0f) {
        pos_.y      = gy;
        vel_.y      = 0.0f;
        grounded_ = true;
    }
}

void Player::debugSetEye(glm::vec3 eyePos, float yawRad, float pitchRad, bool fly) {
    fly_      = fly;
    yaw_      = yawRad;
    pitch_    = std::clamp(pitchRad, -1.55f, 1.55f);
    pos_      = fly ? eyePos
                    : eyePos - glm::vec3(0.0f, cfg_.player.eyeHeightM, 0.0f);
    vel_      = {0.0f, 0.0f, 0.0f};
    grounded_ = !fly;
    prevUp_   = false;
}

} // namespace demo
