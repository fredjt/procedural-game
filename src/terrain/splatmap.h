#pragma once
//
// SplatMap — where each material is, and what it looks like there.
//
// Built on the same grid as the terrain mesh (one texel per grid vertex).
// Two outputs:
//   dominant(): the discrete placement truth — one material slot per texel.
//               This is what gameplay queries later ("that block of rock is
//               rock, a separate item from the dirt").
//   albedo() : baked linear RGBA8 albedo — per-material base color * noise
//              variation * slope darkening, blended across a narrow slope
//              band so boundaries are not stair-stepped. Uploaded to the GPU
//              as a sampled texture; the fragment shader just reads it.
//
// Everything is CPU-side with the integer-hash quintic lattice noise, so the
// same seed/config builds the identical map on every platform.
//

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "terrain/material.h"

namespace demo {

class HeightField;
struct TerrainConfig;

class SplatMap {
public:
    void build(const HeightField& hf, const TerrainConfig& cfg,
               int nx, int nz, float x0, float z0, float spacing);

    const std::vector<uint8_t>& dominant() const { return dominant_; }
    const std::vector<uint8_t>& albedo()   const { return albedo_;   }

    // Gameplay query: dominant material slot at a world point (nearest texel).
    uint8_t materialAt(float x, float z) const;

    // Baked linear albedo at a world point (nearest texel), as floats 0..1.
    glm::vec3 albedoAt(float x, float z) const;

    int nx() const { return nx_; }
    int nz() const { return nz_; }

private:
    int   nx_ = 0, nz_ = 0;
    float x0_ = 0.0f, z0_ = 0.0f, spacing_ = 1.0f;
    std::vector<uint8_t> dominant_;  // nx_*nz_ slots
    std::vector<uint8_t> albedo_;    // nx_*nz_*4 RGBA8, linear
};

} // namespace demo
