#include "terrain/heightfield.h"

#include "terrain/terrain_config.h"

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

float HeightField::hillComponent(float x, float z) const {
    const auto& hill = cfg_.hill;
    const float dx = x - hill.center.x;
    const float dz = z - hill.center.y;
    const float r2 = (dx * dx + dz * dz) / (hill.radiusM * hill.radiusM);
    if (r2 >= 1.0f) return 0.0f;               // compact support: pad stays flat outside
    const float t = 1.0f - r2;                 // 1 at center, 0 at rim
    const float s = t * t * (3.0f - 2.0f * t); // smoothstep: value & slope 0 at rim => C1 seam
    return hill.heightM * s;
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
    // (rivers, terraces, dunes, ...); each stays smooth and analytic.
    return hillComponent(x, z) + generatedComponent(x, z);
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
