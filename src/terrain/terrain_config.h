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
#include <vector>

namespace demo {

struct TerrainConfig {
    // ---- The world: extent and sampling ------------------------------------
    // World extent. Grown from the original ~100x55 pad (user-approved) so
    // biome bands and moisture patches read at world scale, not tile scale.
    // 1024x640 so the chunk streamer actually streams: the pre-build ring
    // (~270 m) and the unload radius (512 m) both fit *inside* the world,
    // so chunks build lazily as you travel and evict behind you. On the old
    // 240x160 pad every chunk was always built and never evicted, which made
    // chunking invisible by construction.
    float padLengthM  = 1024.0f;  // X extent
    float padWidthM   = 640.0f;   // Z extent

    // Mesh sampling density. 0.5m => 481x321 grid ~= 309k triangles.
    // The *surface* smoothness is analytic (the height function is smooth
    // everywhere); spacing only controls how well the mesh follows it.
    float gridSpacingM = 0.5f;

    // Streaming budget: max chunk (re)builds per frame, nearest first. Keeps
    // LOD flips and area-in loads off the frame-time spike path; the rest
    // wait a frame behind unconditional skirts, so no hole shows.
    int maxChunkBuildsPerFrame = 8;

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

    // ---- Macro relief (pipeline M1): ranges, plateaus, plains --------------
    // Design doc §13. The static analytic hill is retired; features come from
    // seeded fields with a real amplitude hierarchy so contrast reads as
    // landscape: ridged multifractal crests confined by a slow orogeny mask,
    // soft-cliff terraces for mesas, plains left at low amplitude.
    struct Macro {
        bool  enabled          = true;
        // Mountain ranges: orogeny mask * ridged crests.
        float heightM          = 85.0f;   // peak amplitude above the plains
        float maskWavelengthM  = 340.0f;  // size of a range patch
        float ridgeWavelengthM = 150.0f;   // crest spacing inside a range
        int   octaves          = 5;
        float sharpness        = 1.4f;    // >1 suppresses weak crests
        float maskPower        = 2.0f;    // >1 confines ranges to patches
        float warpM            = 25.0f;   // crest meander displacement
        // Plateaus / mesas: soft-cliff terrace of a slow field.
        float plateauHeightM   = 38.0f;
        float plateauWavelengthM = 220.0f;
        float plateauTop       = 0.66f;   // field fraction that becomes top
        float plateauEdge      = 0.16f;   // cliff band width (field units)
        int   seedOffset       = 101;     // distinct seeds from the plains
    };
    Macro macro;

    // ---- Surface materials: separate items, not paint -----------------------
    // Each material has its own albedo knobs and (later) its own item identity.
    // Placement is discrete per texel in SplatMap::dominant(); rockSlope/rockBlend
    // drive where rock takes over from dirt (slope = 1 - normalY) and how wide
    // the visual blend band at that boundary is.
    struct SurfaceMaterial {
        glm::vec3 baseColor     = {0.34f, 0.235f, 0.155f};
        float variation         = 0.14f;  // +/- color noise strength (fraction)
        float variationScaleA   = 0.30f;  // fine grain, cycles per meter
        float variationScaleB   = 0.07f;  // large patches, cycles per meter
        int   colorSeed         = 4242;
        float slopeDarkening    = 0.22f;  // steep slopes darken (fake AO in dips)
    };
    SurfaceMaterial dirt;  // defaults above
    SurfaceMaterial rock = {
        {0.300f, 0.285f, 0.265f},  // cool gray, reads as stone against dirt
        0.12f, 0.55f, 0.11f, 909, 0.10f,
    };
    SurfaceMaterial sand = {
        {0.400f, 0.330f, 0.210f},  // dry tan, reads against dirt and grass
        0.10f, 0.40f, 0.09f, 666, 0.08f,
    };
    SurfaceMaterial grass = {
        // Green-heavy and blue-poor: the hemi sky light is blue-dominant, so
        // any blue in the albedo turns the patches teal instead of green.
        {0.085f, 0.230f, 0.045f},
        0.18f, 0.25f, 0.05f, 555, 0.18f,
    };
    float rockSlope = 0.12f;  // slope (1 - normalY) where rock takes over
    float rockBlend = 0.05f;  // half-width of the visual blend band

    // ---- Biomes: moisture-driven placement on top of the slope rule --------
    // A slow moisture fbm (seeded from the world seed) splits the non-rock
    // ground: dry pockets go sandy, wet pockets go grassy, in between stays
    // dirt. Thresholds are on moisture in [0,1]; the fbm concentrates around
    // 0.5, so sand/grass need thresholds ~0.8 sigma out to stay patchy.
    struct Biomes {
        float moistureWavelengthM = 90.0f;  // patch size of the moisture field
        float sandDry   = 0.35f;  // moisture below this (minus blend) -> sand
        float grassWet  = 0.65f;  // moisture above this (plus blend) -> grass
        float blend     = 0.06f;  // half-width of the visual blend bands
    };
    Biomes biomes;

    // The pad is a finite slab; a "skirt" hangs the border down so you never
    // see the cut edge from outside — it reads as a dirt pad in the void.
    float skirtDepthM    = 25.0f;
    float skirtDarkening = 0.55f;   // multiplier on skirt vertex color

    // ---- Chunking & LOD (replaces the old single mega-mesh) -------------
    // The world is cut into chunkSizeM squares; each chunk meshes itself at
    // gridSpacingM << lod and is drawn only when inside the frustum.
    // lodDistanceM[k] = distance beyond which chunk rings no closer than k+1
    // are not needed (ring k uses spacing gridSpacingM << k).
    float chunkSizeM = 32.0f;
    std::vector<float> lodDistanceM = {40.0f, 90.0f, 180.0f};
    float chunkSkirtM      = 2.5f;   // LOD-seam skirt depth (m)
    float streamUnloadDistM = 512.0f; // evict chunks beyond this distance

    // ---- Sky / light / fog --------------------------------------------------
    glm::vec3 skyColor   = {0.42f, 0.58f, 0.85f};               // also the fog color
    glm::vec3 sunDir     = glm::normalize(glm::vec3(0.55f, 0.72f, 0.42f)); // toward the sun
    glm::vec3 sunColor   = {1.15f, 1.08f, 0.98f};
    glm::vec3 hemiSky    = {0.30f, 0.36f, 0.48f};
    glm::vec3 hemiGround = {0.22f, 0.17f, 0.12f};               // dirt bounce
    // exp(-density*dist). Was 0.0075 for the ~100m pad; rescaled for the
    // 240m world so biome patches stay readable past ~100m (0.0035 keeps
    // ~70% visibility at 100m, ~50% at 200m).
    float fogDensity     = 0.0012f;

    // ---- Player (the entity; the camera rides its eye) -----------------------
    struct Player {
        float eyeHeightM      = 1.62f;  // Minecraft-ish eye height above feet
        float walkSpeedMps    = 4.317f; // Minecraft walk speed, m/s
        float runSpeedMps     = 7.0f;   // Shift while walking
        float jumpSpeedMps    = 6.0f;   // Space impulse while grounded
        float gravityMps2     = 18.0f;  // gamey gravity
        float stepUpM         = 0.55f;  // max rise snapped onto while grounded
        float stepDownM       = 0.75f;  // max drop stayed grounded for
        float maxSlopeDeg     = 45.0f;  // steeper ground blocks walking (slide)
        float flySpeedMps     = 16.0f;  // fly mode (F toggles)
        float mouseSensitivity = 0.0022f; // radians per pixel
    };
    Player player;

    // ---- Camera (pure view: eye + orientation, matrices) ---------------------
    struct Camera {
        float fovDeg          = 70.0f;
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
