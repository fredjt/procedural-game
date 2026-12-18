#version 450
// Vertex shader for the smooth-terrain demo.
// Inputs come interleaved from TerrainMesh (position / normal / vertex color).
// Lighting itself happens per-fragment; the vertex stage just passes data through.

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;

// Mirrors SceneUBO in src/engine/scene.h (std140, 160 bytes).
layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 viewProj;
    vec4 cameraPos;    // xyz = camera position
    vec4 sunDir;       // xyz = direction TOWARD the sun (normalized)
    vec4 sunColor;     // rgb = sun radiance
    vec4 hemiSky;      // rgb = ambient from sky hemisphere
    vec4 hemiGround;   // rgb = ambient bounce from ground hemisphere
    vec4 fog;          // rgb = fog color (= sky), a = fog density
} scene;

layout(location = 0) out vec3 outNormal;
layout(location = 1) out vec3 outColor;
layout(location = 2) out vec3 outWorldPos;

void main() {
    outNormal   = inNormal;
    outColor    = inColor;
    outWorldPos = inPosition;   // world space == object space (no model transform)
    gl_Position = scene.viewProj * vec4(inPosition, 1.0);
}
