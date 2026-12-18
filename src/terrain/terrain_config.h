#pragma once
//
// terrain_config.h — the single knob panel for the demo.
//
// The terrain is *composed*: the final surface is a sum of smooth, named
// components (flat pad + hill + generated fBm + ...). Everything here is in
// meters unless noted. Tweak these numbers, rebuild, and the whole world
// updates — this file is the "physical makeup" of the terrain.
//
// All components are C1-continuous (see heightfield.cpp), so the rendered
// surface is smooth by construction: no blocks, no facets, no seams.
//

#include <glm/glm.hpp>

namespace demo {

struct TerrainConfig {
    // ---- The pad: about one American football field -----------------------
    // Field of play is 91.4m x 48.8m; we give a little margin around it.
    float padLengthM  = 100.0f;   // X extent (long axis)
    float padWidthM   = 55.0f;    // Z extent (short axis)

    // Mesh sampling density. 0.5m => 201x111 grid ~= 44k triangles.
    // The *surface* smoothness is analytic (the height function is smooth
    // everywhere); spacing only controls how well the mesh follows it.
    float gridSpacingM = 0.5f;

    // ---- The hill: compact-support smooth bump at the middle --------------
    // Profile: h(r) = height * smoothstep(1 - (r/radius)^2)
    //   -> peak at center, value AND slope exactly 0 at r = radius,
    //      so it joins the flat pad with a C1 (visually seamless) transition.
    struct Hill {
        glm::vec2 center = {0.0f, 0.0f};
        float radiusM = 15.0f;
        float heightM = 7.0f;
    };
    Hill hill;

    // ---- Procedural ground: seed-driven fBm + domain warp ------------------
    // Design doc Approach A (pseudocode A1), scaled to the pad: two low-
    // frequency fbm fields warp the sample point, then fbm (or ridged fbm,
    // ridgeMix) adds the hills. Quintic-lattice value noise => C2 smooth;
    // integer hash => the same seed builds the same world on every platform.
    // amplitudeM = 0 (or enabled = false) => perfectly flat pad.
    struct Generation {
        bool  enabled     = true;
        int   seed        = 1337;
        float wavelengthM = 26.0f;   // base feature size (m)
        float amplitudeM  = 2.0f;    // hill amplitude (m)
        int   octaves     = 5;       // fbm octaves
        float lacunarity  = 2.0f;    // frequency multiplier per octave
        float gain        = 0.5f;    // amplitude multiplier per octave
        float warpM       = 6.0f;    // domain-warp displacement (m)
        float ridgeMix    = 0.0f;    // 0 = smooth fbm hills, 1 = ridged crests
    };
    Generation generation;

    // ---- Dirt appearance ---------------------------------------------------
    // Base albedo is linear-space; the fragment shader applies gamma.
    struct Dirt {
        glm::vec3 baseColor     = {0.34f, 0.235f, 0.155f};
        float variation         = 0.14f;  // +/- color noise strength (fraction)
        float variationScaleA   = 0.30f;  // fine grain, cycles per meter
        float variationScaleB   = 0.07f;  // large patches, cycles per meter
        int   colorSeed         = 4242;
        float slopeDarkening    = 0.22f;  // steep slopes darken (fake AO in dips)
    };
    Dirt dirt;

    // The pad is a finite slab; a "skirt" hangs the border down so you never
    // see the cut edge from outside — it reads as a dirt pad in the void.
    float skirtDepthM    = 25.0f;
    float skirtDarkening = 0.55f;   // multiplier on skirt vertex color

    // ---- Sky / light / fog --------------------------------------------------
    glm::vec3 skyColor   = {0.42f, 0.58f, 0.85f};               // also the fog color
    glm::vec3 sunDir     = glm::normalize(glm::vec3(0.55f, 0.72f, 0.42f)); // toward the sun
    glm::vec3 sunColor   = {1.15f, 1.08f, 0.98f};
    glm::vec3 hemiSky    = {0.30f, 0.36f, 0.48f};
    glm::vec3 hemiGround = {0.22f, 0.17f, 0.12f};               // dirt bounce
    float fogDensity     = 0.0075f;                             // exp(-density*dist)

    // ---- Camera (the "player", in its most primitive form) ------------------
    struct Camera {
        float eyeHeightM      = 1.62f;  // Minecraft-ish eye height
        float walkSpeed       = 4.317f; // Minecraft walk speed, m/s
        float flySpeed        = 16.0f;  // debug fly mode (F toggles)
        float fovDeg          = 70.0f;
        float mouseSensitivity = 0.0022f; // radians per pixel
        float nearZ           = 0.1f;
        float farZ            = 500.0f;
    };
    Camera camera;

    // ---- Window / rendering --------------------------------------------------
    int  windowWidth  = 1600;
    int  windowHeight = 900;
    const char* windowTitle = "Dirt Pad - Smooth Terrain Demo (Vulkan)";
    // MSAA on when the device supports it: the frame renders into an
    // intermediate multisampled color image and is resolved onto the
    // (always single-sampled) swapchain image via vkCmdResolveImage.
    bool enableMSAA = true;
};

} // namespace demo
