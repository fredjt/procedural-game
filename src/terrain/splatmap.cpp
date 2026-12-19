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

SplatMap::Weights SplatMap::weights(const HeightField& hf,
                                    const TerrainConfig& cfg,
                                    float x, float z) const {
    glm::vec3 n;
    hf.normal(x, z, n);
    const float slope = 1.0f - glm::clamp(n.y, 0.0f, 1.0f);

    // Slope rule: rock on steep ground. Moisture rule: dry pockets sand, wet
    // pockets grass, the middle stays dirt. Weights are smooth so the visual
    // boundary has no seams; dominant() still picks one material per point
    // (argmax) for gameplay queries.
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
    return {wRock, wSand, wGrass, wDirt};
}

uint8_t SplatMap::dominant(const HeightField& hf, const TerrainConfig& cfg,
                           float x, float z) const {
    const Weights w = weights(hf, cfg, x, z);
    uint8_t dom = MAT_DIRT;
    float best = w.dirt;
    if (w.grass > best) { best = w.grass; dom = MAT_GRASS; }
    if (w.sand  > best) { best = w.sand;  dom = MAT_SAND;  }
    if (w.rock  > best) { dom = MAT_ROCK; }
    return dom;
}

glm::vec3 SplatMap::albedo(const HeightField& hf, const TerrainConfig& cfg,
                           float x, float z) const {
    glm::vec3 n;
    hf.normal(x, z, n);
    const float slope = 1.0f - glm::clamp(n.y, 0.0f, 1.0f);
    const Weights w = weights(hf, cfg, x, z);
    return    w.rock  * materialAlbedo(cfg.rock,  x, z, slope)
           + w.sand   * materialAlbedo(cfg.sand,  x, z, slope)
           + w.grass  * materialAlbedo(cfg.grass, x, z, slope)
           + w.dirt   * materialAlbedo(cfg.dirt,  x, z, slope);
}

} // namespace demo
