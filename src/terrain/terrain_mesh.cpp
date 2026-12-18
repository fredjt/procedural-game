#include "terrain/terrain_mesh.h"

#include "terrain/heightfield.h"
#include "terrain/terrain_config.h"

#include <cmath>
#include <cstddef>

namespace demo {
namespace {

// The dirt color composition: base albedo * smooth noise variation, darkened
// by slope (cheap fake AO in dips and crevices). Skirt faces get extra dark.
glm::vec3 dirtColor(const HeightField& hf, const TerrainConfig& cfg,
                    float x, float z, float normalY, bool isSkirt) {
    (void)hf; // reserved: future components may sample the height itself
    glm::vec3 col = cfg.dirt.baseColor;

    const float n = 0.65f * HeightField::valueNoise(x * cfg.dirt.variationScaleA,
                                                    z * cfg.dirt.variationScaleA,
                                                    cfg.dirt.colorSeed)
                  + 0.35f * HeightField::valueNoise(x * cfg.dirt.variationScaleB,
                                                    z * cfg.dirt.variationScaleB,
                                                    cfg.dirt.colorSeed + 7);
    col *= 1.0f + cfg.dirt.variation * n;

    const float slope = glm::clamp(1.0f - normalY, 0.0f, 1.0f);
    col *= 1.0f - cfg.dirt.slopeDarkening * slope;

    if (isSkirt) col *= cfg.skirtDarkening;
    return col;
}

} // namespace

void TerrainMesh::build(const HeightField& hf, const TerrainConfig& cfg) {
    vertices_.clear();
    indices_.clear();

    const int nx = static_cast<int>(std::lround(cfg.padLengthM / cfg.gridSpacingM)) + 1;
    const int nz = static_cast<int>(std::lround(cfg.padWidthM  / cfg.gridSpacingM)) + 1;
    const float x0 = -cfg.padLengthM * 0.5f;
    const float z0 = -cfg.padWidthM  * 0.5f;

    auto vid = [nx](int i, int j) { return static_cast<uint32_t>(j * nx + i); };

    // ---- top surface grid ----
    vertices_.reserve(static_cast<size_t>(nx) * nz);
    for (int j = 0; j < nz; ++j) {
        for (int i = 0; i < nx; ++i) {
            const float x = x0 + i * cfg.gridSpacingM;
            const float z = z0 + j * cfg.gridSpacingM;
            const float y = hf.height(x, z);

            glm::vec3 n;
            hf.normal(x, z, n);

            MeshVertex v;
            v.position = {x, y, z};
            v.normal   = n;
            v.color    = dirtColor(hf, cfg, x, z, n.y, false);
            vertices_.push_back(v);
        }
    }

    // Two CCW (viewed from +Y) triangles per quad.
    indices_.reserve(static_cast<size_t>(nx - 1) * (nz - 1) * 6);
    for (int j = 0; j < nz - 1; ++j) {
        for (int i = 0; i < nx - 1; ++i) {
            const uint32_t a = vid(i,     j);
            const uint32_t b = vid(i + 1, j);
            const uint32_t c = vid(i + 1, j + 1);
            const uint32_t d = vid(i,     j + 1);
            indices_.insert(indices_.end(), {a, d, c,  a, c, b});
        }
    }

    // ---- skirt: border vertices extruded downward ----
    // Walk the border once (counter-clockwise from above) so each boundary
    // edge becomes one outward-facing quad.
    std::vector<uint32_t> loop;
    loop.reserve(2 * (nx + nz));
    for (int i = 0; i < nx;      ++i) loop.push_back(vid(i, 0));          // south edge, +X
    for (int j = 1; j < nz;      ++j) loop.push_back(vid(nx - 1, j));     // east edge,  +Z
    for (int i = nx - 2; i >= 0; --i) loop.push_back(vid(i, nz - 1));     // north edge, -X
    for (int j = nz - 2; j >= 1; --j) loop.push_back(vid(0, j));          // west edge,  -Z

    const uint32_t base = static_cast<uint32_t>(vertices_.size());
    for (size_t k = 0; k < loop.size(); ++k) {
        const uint32_t p0 = loop[k];
        const uint32_t p1 = loop[(k + 1) % loop.size()];

        const glm::vec3& pos0 = vertices_[p0].position;
        const glm::vec3& pos1 = vertices_[p1].position;

        // Outward horizontal normal for this wall segment.
        glm::vec3 edgeDir = pos1 - pos0;
        edgeDir.y = 0.0f;
        edgeDir = glm::normalize(edgeDir);
        const glm::vec3 wallNormal = glm::normalize(glm::vec3(edgeDir.z, 0.0f, -edgeDir.x));

        MeshVertex s0, s1;
        s0.position = pos0 + glm::vec3(0.0f, -cfg.skirtDepthM, 0.0f);
        s1.position = pos1 + glm::vec3(0.0f, -cfg.skirtDepthM, 0.0f);
        s0.normal = wallNormal;
        s1.normal = wallNormal;
        s0.color = dirtColor(hf, cfg, pos0.x, pos0.z, 0.0f, true);
        s1.color = dirtColor(hf, cfg, pos1.x, pos1.z, 0.0f, true);

        vertices_.push_back(s0);
        vertices_.push_back(s1);

        const uint32_t i0 = base + static_cast<uint32_t>(2 * k);
        const uint32_t i1 = i0 + 1;
        indices_.insert(indices_.end(), {p0, i0, i1,  p0, i1, p1});
    }
}

} // namespace demo
