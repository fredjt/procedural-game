#pragma once
//
// HeightField — the smooth terrain composition.
//
// h(x, z) = macro relief (ranges + plateaus) + generated fBm(x, z) + ...
//
// Every component is analytically C1-continuous, and normals are derived
// analytically (central differences of the same function), so the surface is
// smooth at *any* mesh density. This is "Approach A" from the design doc:
// an analytic heightfield rather than a sampled+interpolated voxel grid.
//

#include <glm/glm.hpp>

namespace demo {

struct TerrainConfig;

class HeightField {
public:
    explicit HeightField(const TerrainConfig& cfg) : cfg_(cfg) {}

    // Surface height at any (x, z), in meters. Smooth everywhere.
    float height(float x, float z) const;

    // Upward unit normal via central differences (2 cm epsilon).
    void normal(float x, float z, glm::vec3& outNormal) const;

    // Deterministic smooth value noise in [-1, 1].
    // Quintic-interpolated lattice => C2 continuous (no grid artifacts).
    // Same result on every platform (integer hash, no FP nondeterminism).
    static float valueNoise(float x, float z, int seed);

    // Multi-octave fBm built on valueNoise, normalized to [-1, 1].
    static float fbm(float x, float z, int octaves, float lacunarity,
                     float gain, int seed);

    // Ridged fBm (crest-heavy): 1 - |noise| per octave, mapped to [-1, 1].
    static float ridgedFbm(float x, float z, int octaves, float lacunarity,
                           float gain, int seed);

private:
    // Macro relief (pipeline M1): ridged crests under a slow orogeny mask,
    // plus soft-cliff plateau terraces. Non-negative: ranges and mesas rise
    // out of the plains, they never dig into them.
    float macroComponent(float x, float z) const;
    // Seed-driven ground: domain-warped fbm (optionally ridged) per config.
    float generatedComponent(float x, float z) const;

    const TerrainConfig& cfg_;
};

} // namespace demo
