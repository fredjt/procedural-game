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

            // Slope rule: rock on steep ground. Moisture rule: dry pockets
            // sand, wet pockets grass, the middle stays dirt. Weights are
            // smooth so the visual boundary has no seams; dominant() still
            // picks one material per texel (argmax) for gameplay queries.
            const float m = 0.5f + 0.5f *
                HeightField::fbm(x / cfg.biomes.moistureWavelengthM,
                                 z / cfg.biomes.moistureWavelengthM,
                                 3, 2.0f, 0.5f, cfg.generation.seed + 21);
            const float b = cfg.biomes.blend;
            float wRock  = smoothstep(cfg.rockSlope - cfg.rockBlend,
                                      cfg.rockSlope + cfg.rockBlend, slope);
            float wSand  = smoothstep(cfg.biomes.sandDry + b,
                                      cfg.biomes.sandDry - b, m);
            float wGrass = smoothstep(cfg.biomes.grassWet - b,
                                      cfg.biomes.grassWet + b, m);
            float wDirt  = std::max(0.0f, 1.0f - wSand - wGrass);
            const float invRest = 1.0f / std::max(wSand + wGrass + wDirt, 1e-6f);
            const float rest = 1.0f - wRock;
            wSand  *= invRest * rest;
            wGrass *= invRest * rest;
            wDirt  *= invRest * rest;

            const size_t t = static_cast<size_t>(j) * nx + i;
            uint8_t dom = MAT_DIRT;
            float best = wDirt;
            if (wGrass > best) { best = wGrass; dom = MAT_GRASS; }
            if (wSand  > best) { best = wSand;  dom = MAT_SAND;  }
            if (wRock  > best) { dom = MAT_ROCK; }
            dominant_[t] = dom;

            const glm::vec3 col =
                  wRock  * materialAlbedo(cfg.rock,  x, z, slope)
                + wSand  * materialAlbedo(cfg.sand,  x, z, slope)
                + wGrass * materialAlbedo(cfg.grass, x, z, slope)
                + wDirt  * materialAlbedo(cfg.dirt,  x, z, slope);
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
