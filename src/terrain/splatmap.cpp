#include "terrain/splatmap.h"

#include "terrain/heightfield.h"
#include "terrain/terrain_config.h"

#include <cmath>

#include <glm/glm.hpp>

namespace demo {
namespace {

float smoothstep(float e0, float e1, float x) {
    const float t = glm::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

uint8_t toU8(float v) {
    return static_cast<uint8_t>(glm::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// One material's linear albedo at a world point: base * (1 + variation * noise)
// darkened by slope. Deterministic integer-hash quintic-lattice noise.
glm::vec3 materialAlbedo(const TerrainConfig::SurfaceMaterial& m,
                         float x, float z, float slope) {
    const float n = 0.65f * HeightField::valueNoise(x * m.variationScaleA,
                                                    z * m.variationScaleA,
                                                    m.colorSeed)
                  + 0.35f * HeightField::valueNoise(x * m.variationScaleB,
                                                    z * m.variationScaleB,
                                                    m.colorSeed + 7);
    return m.baseColor * (1.0f + m.variation * n)
         * (1.0f - m.slopeDarkening * glm::clamp(slope, 0.0f, 1.0f));
}

} // namespace

void SplatMap::build(const HeightField& hf, const TerrainConfig& cfg,
                     int nx, int nz, float x0, float z0, float spacing) {
    nx_ = nx; nz_ = nz; x0_ = x0; z0_ = z0; spacing_ = spacing;
    dominant_.assign(static_cast<size_t>(nx) * nz, MAT_DIRT);
    albedo_.assign(static_cast<size_t>(nx) * nz * 4, 0);

    for (int j = 0; j < nz; ++j) {
        for (int i = 0; i < nx; ++i) {
            const float x = x0 + i * spacing;
            const float z = z0 + j * spacing;

            glm::vec3 n;
            hf.normal(x, z, n);
            const float slope = 1.0f - glm::clamp(n.y, 0.0f, 1.0f);

            // Discrete assignment; the blend band only smooths the visual
            // boundary, dominant() stays one material per texel.
            const float rockW = smoothstep(cfg.rockSlope - cfg.rockBlend,
                                           cfg.rockSlope + cfg.rockBlend,
                                           slope);

            const size_t t = static_cast<size_t>(j) * nx + i;
            dominant_[t] = rockW >= 0.5f ? MAT_ROCK : MAT_DIRT;

            const glm::vec3 col =
                glm::mix(materialAlbedo(cfg.dirt, x, z, slope),
                         materialAlbedo(cfg.rock, x, z, slope),
                         rockW);
            albedo_[t * 4 + 0] = toU8(col.r);
            albedo_[t * 4 + 1] = toU8(col.g);
            albedo_[t * 4 + 2] = toU8(col.b);
            albedo_[t * 4 + 3] = 255;
        }
    }
}

glm::vec3 SplatMap::albedoAt(float x, float z) const {
    if (nx_ <= 0 || nz_ <= 0) return glm::vec3(0.5f);
    int i = glm::clamp(static_cast<int>(std::lround((x - x0_) / spacing_)), 0, nx_ - 1);
    int j = glm::clamp(static_cast<int>(std::lround((z - z0_) / spacing_)), 0, nz_ - 1);
    const size_t t = static_cast<size_t>(j) * nx_ + i;
    return glm::vec3(albedo_[t * 4 + 0] / 255.0f,
                     albedo_[t * 4 + 1] / 255.0f,
                     albedo_[t * 4 + 2] / 255.0f);
}

uint8_t SplatMap::materialAt(float x, float z) const {
    if (nx_ <= 0 || nz_ <= 0) return MAT_DIRT;
    int i = static_cast<int>(std::lround((x - x0_) / spacing_));
    int j = static_cast<int>(std::lround((z - z0_) / spacing_));
    i = glm::clamp(i, 0, nx_ - 1);
    j = glm::clamp(j, 0, nz_ - 1);
    return dominant_[static_cast<size_t>(j) * nx_ + i];
}

} // namespace demo
