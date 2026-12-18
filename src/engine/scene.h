#pragma once
//
// SceneUBO — per-frame uniforms uploaded to the shader.
// Layout MUST mirror the GLSL `SceneUBO` block exactly (std140, 16-byte
// aligned). The static_assert guards the C++ side; the shader is kept in sync
// by construction (same field order).
//

#include <glm/glm.hpp>

namespace demo {

struct SceneUBO {
    glm::mat4 viewProj;   // 0   projection * view
    glm::vec4 cameraPos;  // 64  xyz = eye position (w unused)
    glm::vec4 sunDir;     // 80  xyz = direction TOWARD the sun (unused w)
    glm::vec4 sunColor;   // 96  rgb = sun radiance
    glm::vec4 hemiSky;    // 112 rgb = sky ambient
    glm::vec4 hemiGround; // 128 rgb = ground-bounce ambient
    glm::vec4 fog;        // 144 rgb = fog color (= sky), a = fog density
};

static_assert(sizeof(SceneUBO) == 160, "SceneUBO must match the std140 GLSL block");

} // namespace demo
