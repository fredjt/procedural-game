#include "terrain/chunked_terrain.h"

#include "terrain/heightfield.h"
#include "terrain/splatmap.h"
#include "terrain/terrain_config.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace demo {

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------
namespace {

// Horizontal distance from the camera to a chunk centre (height ignored:
// LOD should not depend on how high the eye is above the ground).
float horizDist(const glm::vec3& cam, const glm::vec3& c) {
    const float dx = cam.x - c.x, dz = cam.z - c.z;
    return std::sqrt(dx * dx + dz * dz);
}

} // namespace

// ---------------------------------------------------------------------------
// ChunkedTerrain::update
// ---------------------------------------------------------------------------
void ChunkedTerrain::update(const HeightField& hf, const SplatMap& splat,
                            const TerrainConfig& cfg, const glm::vec3& cameraPos,
                            const glm::mat4& viewProj,
                            float projXScale, float projYScale) {
    // ---- chunk grid (built once) ----
    if (!gridReady_) {
        countX_ = std::max(1, static_cast<int>(std::ceil(cfg.padLengthM / cfg.chunkSizeM)));
        countZ_ = std::max(1, static_cast<int>(std::ceil(cfg.padWidthM  / cfg.chunkSizeM)));
        chunks_.assign(static_cast<size_t>(countX_) * countZ_, Chunk{});
        for (int cz = 0; cz < countZ_; ++cz) {
            for (int cx = 0; cx < countX_; ++cx) {
                Chunk& c = chunks_[static_cast<size_t>(cz) * countX_ + cx];
                c.cx = cx; c.cz = cz;
                const float x0 = -cfg.padLengthM * 0.5f + cx * cfg.chunkSizeM;
                const float z0 = -cfg.padWidthM  * 0.5f + cz * cfg.chunkSizeM;
                const float x1 = std::min(x0 + cfg.chunkSizeM,  cfg.padLengthM * 0.5f);
                const float z1 = std::min(z0 + cfg.chunkSizeM,  cfg.padWidthM  * 0.5f);
                c.center = {(x0 + x1) * 0.5f, 0.0f, (z0 + z1) * 0.5f};
                const float hw = (x1 - x0) * 0.5f, hd = (z1 - z0) * 0.5f;
                // Half diagonal + margin for terrain relief and skirt depth.
                c.radius = std::sqrt(hw * hw + hd * hd) + 8.0f;
            }
        }
        gridReady_ = true;
    }

    drawList_.clear();
    released_.clear();
    stats_ = ChunkStats{};
    stats_.chunks = static_cast<int>(chunks_.size());

    const int lastLod = static_cast<int>(cfg.lodDistanceM.size());  // max lod index

    for (Chunk& c : chunks_) {
        const float dist = horizDist(cameraPos, c.center);

        // ---- evict: beyond the stream radius the CPU mesh and its GPU
        // buffers are dropped; the chunk rebuilds lazily on return.
        if (c.built && dist > cfg.streamUnloadDistM) {
            c.built = false;
            c.lod = -1;
            c.verts.clear();
            c.idx.clear();
            released_.push_back(static_cast<uint32_t>(&c - chunks_.data()));
            continue;
        }

        // ---- LOD pick with hysteresis: refine immediately, coarsen only
        // 10% past the ring boundary so walking along a border is stable.
        const int desired = desiredLod(cfg, dist);
        int newLod = c.lod;
        if (!c.built) {
            newLod = desired;
        } else if (desired < c.lod) {
            newLod = desired;
        } else if (desired > c.lod &&
                   dist > cfg.lodDistanceM[static_cast<size_t>(c.lod)] * 1.1f) {
            newLod = desired;
        }

        // ---- build when relevant: inside the frustum (with a margin so
        // turning the camera doesn't pop) or inside the pre-build ring.
        const bool relevant =
            inFrustum(c, viewProj, projXScale, projYScale, 1.25f) ||
            dist < cfg.lodDistanceM[static_cast<size_t>(lastLod - 1)] * 1.5f;
        if (relevant && (!c.built || newLod != c.lod)) {
            buildChunk(c, hf, splat, cfg, newLod);
            c.built = true;
            c.lod = newLod;
            c.revision++;
        }

        if (!c.built) continue;
        stats_.built++;
        stats_.lodCount[std::min(c.lod, 3)]++;

        if (!inFrustum(c, viewProj, projXScale, projYScale, 0.0f)) {
            stats_.culled++;
            continue;
        }

        stats_.visible++;
        stats_.drawnVertices += c.verts.size();
        stats_.drawnIndices  += c.idx.size();
        drawList_.push_back(ChunkGpuRef{
            static_cast<uint32_t>(&c - chunks_.data()), c.revision,
            &c.verts, &c.idx});
    }
}

// ---------------------------------------------------------------------------
int ChunkedTerrain::desiredLod(const TerrainConfig& cfg, float dist) const {
    for (size_t i = 0; i < cfg.lodDistanceM.size(); ++i) {
        if (dist < cfg.lodDistanceM[i]) return static_cast<int>(i);
    }
    return static_cast<int>(cfg.lodDistanceM.size());
}

// ---------------------------------------------------------------------------
// Conservative NDC cull: project the bounding-sphere centre, expand the NDC
// point by the sphere's NDC radius, reject when the expanded box misses.
// projYScale = projectionMatrix(aspect)[1][1], the vertical NDC scale.
// ---------------------------------------------------------------------------
bool ChunkedTerrain::inFrustum(const Chunk& c, const glm::mat4& viewProj,
                               float projXScale, float projYScale,
                               float margin) const {
    const glm::vec4 clip = viewProj * glm::vec4(c.center, 1.0f);
    if (clip.w <= 1e-4f) return false;  // behind the eye
    const float r  = c.radius * margin;
    const float w  = clip.w;
    const float sx = clip.x / w, sy = clip.y / w;
    // NDC radius of the sphere along each axis: radius * (NDC units per
    // world unit at depth w) = r * P[axis][axis] / w.
    const float rx = r * projXScale / w;
    const float ry = r * projYScale / w;
    return !(sx + rx < -1.0f || sx - rx > 1.0f ||
             sy + ry < -1.0f || sy - ry > 1.0f);
}

// ---------------------------------------------------------------------------
void ChunkedTerrain::buildChunk(Chunk& c, const HeightField& hf,
                                const SplatMap& splat,
                                const TerrainConfig& cfg, int lod) {
    const float spacing = cfg.gridSpacingM * static_cast<float>(1u << lod);
    const float x0 = -cfg.padLengthM * 0.5f + c.cx * cfg.chunkSizeM;
    const float z0 = -cfg.padWidthM  * 0.5f + c.cz * cfg.chunkSizeM;
    const float x1 = std::min(x0 + cfg.chunkSizeM,  cfg.padLengthM * 0.5f);
    const float z1 = std::min(z0 + cfg.chunkSizeM,  cfg.padWidthM  * 0.5f);

    const int ni = std::max(2, static_cast<int>(std::lround((x1 - x0) / spacing)) + 1);
    const int nj = std::max(2, static_cast<int>(std::lround((z1 - z0) / spacing)) + 1);

    c.verts.clear();
    c.idx.clear();
    c.verts.reserve(static_cast<size_t>(ni) * nj);

    auto vid = [ni](int i, int j) {
        return static_cast<uint32_t>(j * ni + i);
    };

    // ---- top surface grid ----
    for (int j = 0; j < nj; ++j) {
        for (int i = 0; i < ni; ++i) {
            const float x = x0 + i * spacing;
            const float z = z0 + j * spacing;
            MeshVertex v;
            v.position = {x, hf.height(x, z), z};
            hf.normal(x, z, v.normal);
            v.color = splat.albedoAt(x, z);
            c.verts.push_back(v);
        }
    }

    c.idx.reserve(static_cast<size_t>(ni - 1) * (nj - 1) * 6);
    for (int j = 0; j < nj - 1; ++j) {
        for (int i = 0; i < ni - 1; ++i) {
            const uint32_t a = vid(i,     j);
            const uint32_t b = vid(i + 1, j);
            const uint32_t cc = vid(i + 1, j + 1);
            const uint32_t d = vid(i,     j + 1);
            c.idx.insert(c.idx.end(), {a, d, cc, a, cc, b});
        }
    }

    // ---- skirts ----
    // A border edge gets a skirt only when the neighbour across it is
    // missing or coarser (same-lod neighbours sample the border identically,
    // so there is no crack to hide). World-border edges get the deep pad
    // skirt so the finite world reads as a slab in the void.
    const float dark = cfg.skirtDarkening;

    auto emitSkirt = [&](uint32_t p0, uint32_t p1, float depth) {
        const glm::vec3& pos0 = c.verts[p0].position;
        const glm::vec3& pos1 = c.verts[p1].position;
        glm::vec3 edgeDir = pos1 - pos0;
        edgeDir.y = 0.0f;
        edgeDir = glm::normalize(edgeDir);
        const glm::vec3 wallNormal =
            glm::normalize(glm::vec3(edgeDir.z, 0.0f, -edgeDir.x));

        MeshVertex s0, s1;
        s0.position = pos0 + glm::vec3(0.0f, -depth, 0.0f);
        s1.position = pos1 + glm::vec3(0.0f, -depth, 0.0f);
        s0.normal = wallNormal;
        s1.normal = wallNormal;
        s0.color = c.verts[p0].color * dark;
        s1.color = c.verts[p1].color * dark;
        c.verts.push_back(s0);
        c.verts.push_back(s1);

        const uint32_t i0 = static_cast<uint32_t>(c.verts.size()) - 2;
        const uint32_t i1 = i0 + 1;
        c.idx.insert(c.idx.end(), {p0, i0, i1, p0, i1, p1});
    };

    // Neighbour lookup: built lod across this border, -1 when missing.
    auto neighbourLod = [&](int cx, int cz) -> int {
        if (cx < 0 || cz < 0 || cx >= countX_ || cz >= countZ_) return -1;
        const Chunk& n = chunks_[static_cast<size_t>(cz) * countX_ + cx];
        return n.built ? n.lod : -1;
    };

    // South edge (j = 0), neighbour cz-1, walk +X.
    for (int i = 0; i < ni - 1; ++i) {
        if (c.cz == 0 || neighbourLod(c.cx, c.cz - 1) > c.lod)
            emitSkirt(vid(i, 0), vid(i + 1, 0),
                      c.cz == 0 ? cfg.skirtDepthM : cfg.chunkSkirtM);
    }
    // East edge (i = ni-1), neighbour cx+1, walk +Z.
    for (int j = 0; j < nj - 1; ++j) {
        if (c.cx == countX_ - 1 || neighbourLod(c.cx + 1, c.cz) > c.lod)
            emitSkirt(vid(ni - 1, j), vid(ni - 1, j + 1),
                      c.cx == countX_ - 1 ? cfg.skirtDepthM : cfg.chunkSkirtM);
    }
    // North edge (j = nj-1), neighbour cz+1, walk -X.
    for (int i = ni - 1; i > 0; --i) {
        if (c.cz == countZ_ - 1 || neighbourLod(c.cx, c.cz + 1) > c.lod)
            emitSkirt(vid(i, nj - 1), vid(i - 1, nj - 1),
                      c.cz == countZ_ - 1 ? cfg.skirtDepthM : cfg.chunkSkirtM);
    }
    // West edge (i = 0), neighbour cx-1, walk -Z.
    for (int j = nj - 1; j > 0; --j) {
        if (c.cx == 0 || neighbourLod(c.cx - 1, c.cz) > c.lod)
            emitSkirt(vid(0, j), vid(0, j - 1),
                      c.cx == 0 ? cfg.skirtDepthM : cfg.chunkSkirtM);
    }

    // Centre y for stats/culling: sample the middle of the chunk.
    c.center.y = hf.height(c.center.x, c.center.z);
}

} // namespace demo
