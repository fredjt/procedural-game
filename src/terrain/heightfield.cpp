#include "terrain/heightfield.h"

#include "terrain/terrain_config.h"

#include <algorithm>
#include <cmath>

namespace demo {
namespace {

// Integer lattice hash -> [0, 1). Deterministic across platforms/compilers.
float hash2(int x, int z, int seed) {
    unsigned int h = static_cast<unsigned int>(x) * 73856093u
                   ^ static_cast<unsigned int>(z) * 19349663u
                   ^ static_cast<unsigned int>(seed) * 83492791u;
    // murmur3-style 32-bit finalizer
    h ^= h >> 16; h *= 0x7feb352du;
    h ^= h >> 15; h *= 0x846ca68bu;
    h ^= h >> 16;
    return static_cast<float>(h) * (1.0f / 4294967296.0f);
}

// Quintic fade: 6t^5 - 15t^4 + 10t^3  (C2 at lattice points)
float quintic(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

} // namespace

float HeightField::valueNoise(float x, float z, int seed) {
    const int ix = static_cast<int>(std::floor(x));
    const int iz = static_cast<int>(std::floor(z));
    const float fx = x - static_cast<float>(ix);
    const float fz = z - static_cast<float>(iz);

    const float u = quintic(fx);
    const float v = quintic(fz);

    const float a = hash2(ix,     iz,     seed);
    const float b = hash2(ix + 1, iz,     seed);
    const float c = hash2(ix,     iz + 1, seed);
    const float d = hash2(ix + 1, iz + 1, seed);

    const float ab = a + (b - a) * u;
    const float cd = c + (d - c) * u;
    return (ab + (cd - ab) * v) * 2.0f - 1.0f;   // -> [-1, 1]
}

float HeightField::fbm(float x, float z, int octaves, float lacunarity,
                       float gain, int seed) {
    float sum = 0.0f, amp = 1.0f, norm = 0.0f, freq = 1.0f;
    for (int i = 0; i < octaves; ++i) {
        sum  += amp * valueNoise(x * freq, z * freq, seed + i * 101);
        norm += amp;
        amp  *= gain;
        freq *= lacunarity;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

float HeightField::ridgedFbm(float x, float z, int octaves, float lacunarity,
                             float gain, int seed) {
    // Crests where |noise| = 0, trenches where |noise| = 1: r = 1 - |n| in
    // [0, 1], remapped to [-1, 1]. Sharper than fbm, still C2 per octave.
    float sum = 0.0f, amp = 1.0f, norm = 0.0f, freq = 1.0f;
    for (int i = 0; i < octaves; ++i) {
        const float n = valueNoise(x * freq, z * freq, seed + i * 101);
        const float r = 1.0f - std::abs(n);          // [0, 1]
        sum  += amp * (2.0f * r - 1.0f);
        norm += amp;
        amp  *= gain;
        freq *= lacunarity;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

namespace {
// smoothstep(a, b, v): value AND slope 0 at both ends => C1 everywhere.
float smoothstep(float a, float b, float v) {
    const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

// Macro relief (design doc §13 M1): everything here is a seeded analytic
// field, C1-continuous, non-negative, so ranges and mesas rise out of the
// plains without ever digging into them.
float HeightField::macroComponent(float x, float z) const {
    const auto& m = cfg_.macro;
    if (!m.enabled) return 0.0f;
    const int s = cfg_.generation.seed + m.seedOffset;

    // ---- Mountain ranges: orogeny mask * ridged crests ----
    // The mask is a slow fbm remapped to [0,1] and raised to maskPower: only
    // the high patches let ranges rise, so mountains form in patches.
    // smoothstep floor: low mask patches are true plains (zero mountains),
    // so the ranges sit in patches instead of skirting the whole world.
    float mask = fbm(x / m.maskWavelengthM, z / m.maskWavelengthM,
                     3, 2.0f, 0.5f, s + 1) * 0.5f + 0.5f;
    mask = std::pow(smoothstep(0.25f, 0.8f, mask), m.maskPower);

    // Crests meander: warp the ridge sample point by a very slow fbm.
    const float wq1 = fbm(x / 300.0f, z / 300.0f, 2, 2.0f, 0.5f, s + 3);
    const float wq2 = fbm(x / 300.0f + 9.1f, z / 300.0f + 4.7f,
                          2, 2.0f, 0.5f, s + 4);
    const float crest = ridgedFbm((x + m.warpM * wq1) / m.ridgeWavelengthM,
                                  (z + m.warpM * wq2) / m.ridgeWavelengthM,
                                  m.octaves, 2.0f, 0.5f, s + 2);
    // Sharpen: pow on [0,1] suppresses weak crests, leaving strong ridges.
    const float c01   = std::clamp((crest + 1.0f) * 0.5f, 0.0f, 1.0f);
    const float ridge = std::pow(c01, m.sharpness);
    const float mountains = m.heightM * mask * ridge;

    // ---- Plateaus / mesas: soft-cliff terrace of a slow field ----
    // base in [0,1]; above plateauTop the field flattens into a top, joined
    // by a smoothstep cliff band of plateauEdge field units (C1 by
    // construction: value and slope vanish at both ends of the band).
    const float base = fbm(x / m.plateauWavelengthM, z / m.plateauWavelengthM,
                           2, 2.0f, 0.5f, s + 5) * 0.5f + 0.5f;
    // Patch mask: mesas in patches, not a global swell.
    const float pmask = fbm(x / (m.plateauWavelengthM * 1.7f),
                            z / (m.plateauWavelengthM * 1.7f),
                            2, 2.0f, 0.5f, s + 6) * 0.5f + 0.5f;
    const float plateau = m.plateauHeightM *
        smoothstep(0.35f, 0.75f, pmask) *
        smoothstep(m.plateauTop - m.plateauEdge,
                   m.plateauTop + m.plateauEdge, base);

    return mountains + plateau;
}

float HeightField::generatedComponent(float x, float z) const {
    const auto& g = cfg_.generation;
    if (!g.enabled || g.amplitudeM <= 0.0f) return 0.0f;
    if (g.octaves < 1) return 0.0f;

    const float w = g.wavelengthM;
    // Domain warp (design doc A1): displace the sample point by two
    // low-frequency fbm fields so hills bend around each other instead of
    // forming concentric blobs. Warp offsets are in meters.
    const float q1 = fbm(x / w, z / w, 3, 2.0f, 0.5f, g.seed + 7);
    const float q2 = fbm(x / w + 5.2f, z / w + 1.3f, 3, 2.0f, 0.5f, g.seed + 13);
    const float wx = x + g.warpM * q1;
    const float wz = z + g.warpM * q2;

    const float hills  = fbm(wx / w, wz / w, g.octaves, g.lacunarity, g.gain, g.seed);
    const float n = g.ridgeMix > 0.0f
        ? hills * (1.0f - g.ridgeMix)
          + ridgedFbm(wx / w, wz / w, g.octaves, g.lacunarity, g.gain, g.seed + 31) * g.ridgeMix
        : hills;
    return g.amplitudeM * n;
}

float HeightField::height(float x, float z) const {
    // The composition. Add more named components here as the game grows
    // (rivers, canyons, dunes, ...); each stays smooth and analytic.
    return macroComponent(x, z) + generatedComponent(x, z);
}

void HeightField::normal(float x, float z, glm::vec3& outNormal) const {
    // Central differences of the *same* smooth function: normals are exactly
    // consistent with the surface the mesh samples (no facet normals).
    const float e = 0.02f; // 2 cm
    const float hx1 = height(x + e, z), hx0 = height(x - e, z);
    const float hz1 = height(x, z + e), hz0 = height(x, z - e);
    outNormal = glm::normalize(glm::vec3(hx0 - hx1, 2.0f * e, hz0 - hz1));
}

} // namespace demo
