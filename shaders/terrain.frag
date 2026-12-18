#version 450
// Fragment shader: simple Lambert + hemisphere ambient + distance fog.
// All colors are treated as linear; gamma 2.2 is applied at the end because
// we present to a UNORM (sRGB-nonlinear) swapchain format.

layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 sunDir;
    vec4 sunColor;
    vec4 hemiSky;
    vec4 hemiGround;
    vec4 fog;
} scene;

layout(location = 0) in vec3 outNormal;
layout(location = 1) in vec3 outColor;
layout(location = 2) in vec3 outWorldPos;

layout(location = 0) out vec4 fragColor;

void main() {
    vec3 n      = normalize(outNormal);
    vec3 sunDir = normalize(scene.sunDir.xyz);

    // Lambert diffuse
    float ndl = max(dot(n, sunDir), 0.0);

    // Hemisphere ambient: sky above, dirt bounce below (normal.y drives the mix)
    vec3 hemi = mix(scene.hemiGround.rgb, scene.hemiSky.rgb, 0.5 * n.y + 0.5);

    vec3 col = outColor * (scene.sunColor.rgb * ndl + hemi);

    // Exponential distance fog, matching the sky color so the horizon melts away
    float dist      = length(outWorldPos - scene.cameraPos.xyz);
    float fogAmount = 1.0 - exp(-scene.fog.a * dist);
    col = mix(col, scene.fog.rgb, clamp(fogAmount, 0.0, 1.0));

    // Linear -> sRGB-ish gamma (swapchain format is UNORM, no auto conversion)
    fragColor = vec4(pow(clamp(col, 0.0, 1.0), vec3(1.0 / 2.2)), 1.0);
}
