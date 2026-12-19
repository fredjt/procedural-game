#pragma once
//
// SplatMap — where each material is, and what it looks like there.
//
// The world is unbounded (chunks stream around the camera), so there is no
// baked grid: every query evaluates the placement rules analytically at the
// world point, from the same integer-hash quintic-lattice noise the old baked
// map used. Two outputs:
//   dominant(): the discrete placement truth — one material per point.
//               This is what gameplay queries later ("that block of rock is
//               rock, a separate item from the dirt").
//   albedo()  : blended linear albedo — per-material base color * noise
//               variation * slope darkening, weighted across a narrow slope
//               band so boundaries are not stair-stepped. Chunk meshes bake
//               it straight into vertex colours.
//
// Everything is CPU-side with the integer-hash quintic lattice noise, so the
// same seed/config builds the identical world at every coordinate, on every
// platform — including far outside any old pad extent.
//

#include <cstdint>

#include <glm/glm.hpp>

#include "terrain/material.h"

namespace demo {

class HeightField;
struct TerrainConfig;

class SplatMap {
public:
    // The four placement weights (rock/sand/grass/dirt), smooth and
    // seam-free; dominant() is their argmax, albedo() their blend.
    struct Weights {
        float rock, sand, grass, dirt;
    };
    Weights weights(const HeightField& hf, const TerrainConfig& cfg,
                    float x, float z) const;

    // Gameplay query: dominant material slot at a world point.
    uint8_t dominant(const HeightField& hf, const TerrainConfig& cfg,
                     float x, float z) const;

    // Blended linear albedo at a world point, floats 0..1.
    glm::vec3 albedo(const HeightField& hf, const TerrainConfig& cfg,
                     float x, float z) const;
};

} // namespace demo
