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
                // Half diagonal + relief margin + the deepest skirt any
                // border can grow (world edges), so the bounding sphere is
                // conservative against the cull.
                c.radius = std::sqrt(hw * hw + hd * hd) + cfg.skirtDepthM + 4.0f;
            }
        }
        gridReady_ = true;
    }

    drawList_.clear();
    released_.clear();
    stats_ = ChunkStats{};
    stats_.chunks = static_cast<int>(chunks_.size());

    const int lastLod = static_cast<int>(cfg.lodDistanceM.size());  // max lod index

    // Count a built chunk's stats and, if it passes the cull, emit a draw.
    // Margin 1.0: the true bounding-sphere test. A margin of 0 degenerated
    // to a point test on the chunk centre and culled chunks whose 32 m
    // surface still covered the screen (holes that flashed while moving).
    auto emitDraw = [&](Chunk& c, uint32_t id) {
        stats_.built++;
        stats_.lodCount[std::min(c.lod, 3)]++;
        if (!inFrustum(c, viewProj, projXScale, projYScale, 1.0f)) {
            stats_.culled++;
            return;
        }
        stats_.visible++;
        stats_.drawnVertices += c.verts.size();
        stats_.drawnIndices  += c.idx.size();
        drawList_.push_back(ChunkGpuRef{id, c.revision, &c.verts, &c.idx});
    };

    // Pass 1: evict, pick lod, decide relevance. Rebuilds are only *queued*
    // here; the build budget below spends them nearest-first so a frame never
    // pays for a burst of mesh builds at once.
    struct Cand { float dist; uint32_t id; };
    std::vector<Cand> cands;
    for (uint32_t i = 0; i < chunks_.size(); ++i) {
        Chunk& c = chunks_[i];
        const float dist = horizDist(cameraPos, c.center);

        // ---- relevance: inside the frustum (with a margin so turning the
        // camera doesn't pop) or inside the pre-build ring. Computed before
        // eviction so a chunk the camera can still see is never evicted: in a
        // 1 km world the frustum reaches past the stream radius, and evicting
        // visible chunks made them rebuild-evict-rebuild forever (8 rebuilds
        // per frame, sustained — a stutter machine).
        const bool relevant =
            inFrustum(c, viewProj, projXScale, projYScale, 1.25f) ||
            dist < cfg.lodDistanceM[static_cast<size_t>(lastLod - 1)] * 1.5f;

        // ---- evict: beyond the stream radius AND not relevant, the CPU mesh
        // and its GPU buffers are dropped; the chunk rebuilds lazily on return.
        if (c.built && dist > cfg.streamUnloadDistM && !relevant) {
            c.built = false;
            c.lod = -1;
            c.verts.clear();
            c.idx.clear();
            released_.push_back(i);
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

        // ---- queue a build when relevant.
        if (relevant && (!c.built || newLod != c.lod)) {
            c.pendingLod = newLod;
            cands.push_back({dist, i});
            continue;   // not drawn this frame: mesh is about to change
        }

        if (c.built) emitDraw(c, i);
    }
    stats_.evicted = static_cast<int>(released_.size());

    // Pass 2: spend the per-frame build budget, nearest chunk first.
    std::sort(cands.begin(), cands.end(),
              [](const Cand& a, const Cand& b) { return a.dist < b.dist; });
    const size_t budget = std::min(cands.size(),
                                   static_cast<size_t>(cfg.maxChunkBuildsPerFrame));
    for (size_t i = 0; i < budget; ++i) {
        Chunk& c = chunks_[cands[i].id];
        buildChunk(c, hf, splat, cfg, c.pendingLod);
        c.built = true;
        c.lod = c.pendingLod;
        c.revision++;
        stats_.rebuilt++;
        emitDraw(c, cands[i].id);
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
// Conservative sphere/plane frustum cull (Gribb-Hartmann): extract the six
// planes from viewProj and reject only when the whole bounding sphere lies
// outside one of them. A point test on the projected centre mis-culls chunks
// the eye sits inside or right next to (centre behind the near plane, or NDC
// centre outside while the 32 m surface still covers the screen) — that read
// as holes and as chunks flashing in/out while moving.
// projXScale/projYScale are unused now; kept in the signature for callers.
// ---------------------------------------------------------------------------
bool ChunkedTerrain::inFrustum(const Chunk& c, const glm::mat4& viewProj,
                               float, float, float margin) const {
    const glm::vec4 row0(viewProj[0][0], viewProj[1][0], viewProj[2][0], viewProj[3][0]);
    const glm::vec4 row1(viewProj[0][1], viewProj[1][1], viewProj[2][1], viewProj[3][1]);
    const glm::vec4 row2(viewProj[0][2], viewProj[1][2], viewProj[2][2], viewProj[3][2]);
    const glm::vec4 row3(viewProj[0][3], viewProj[1][3], viewProj[2][3], viewProj[3][3]);
    const float r = c.radius * margin;
    const glm::vec4 planes[6] = {
        row3 + row0, row3 - row0,
        row3 + row1, row3 - row1,
        row3 + row2, row3 - row2,
    };
    for (const glm::vec4& p : planes) {
        const glm::vec3 n = glm::vec3(p);
        const float len = glm::length(n);
        if (len <= 1e-8f) return true;  // degenerate plane: keep the chunk
        const float dist = (glm::dot(n, c.center) + p.w) / len;
        if (dist < -r) return false;  // whole sphere on the outside
    }
    return true;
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
    // Every interior border gets a shallow skirt, unconditionally: whether a
    // neighbour is coarser (or built at all) is decided per frame, and a
    // skirt whose presence depends on neighbour state read at build time goes
    // stale the moment a neighbour changes lod — cracks that flash while the
    // camera moves. The shallow wall is hidden under same-lod neighbours
    // (their surface passes exactly through the border line) and closes any
    // LOD seam from every viewpoint. World-border edges get the deep pad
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

    // South edge (j = 0), neighbour cz-1, walk +X.
    for (int i = 0; i < ni - 1; ++i) {
        emitSkirt(vid(i, 0), vid(i + 1, 0),
                  c.cz == 0 ? cfg.skirtDepthM : cfg.chunkSkirtM);
    }
    // East edge (i = ni-1), neighbour cx+1, walk +Z.
    for (int j = 0; j < nj - 1; ++j) {
        emitSkirt(vid(ni - 1, j), vid(ni - 1, j + 1),
                  c.cx == countX_ - 1 ? cfg.skirtDepthM : cfg.chunkSkirtM);
    }
    // North edge (j = nj-1), neighbour cz+1, walk -X.
    for (int i = ni - 1; i > 0; --i) {
        emitSkirt(vid(i, nj - 1), vid(i - 1, nj - 1),
                  c.cz == countZ_ - 1 ? cfg.skirtDepthM : cfg.chunkSkirtM);
    }
    // West edge (i = 0), neighbour cx-1, walk -Z.
    for (int j = nj - 1; j > 0; --j) {
        emitSkirt(vid(0, j), vid(0, j - 1),
                  c.cx == 0 ? cfg.skirtDepthM : cfg.chunkSkirtM);
    }

    // Centre y for stats/culling: sample the middle of the chunk.
    c.center.y = hf.height(c.center.x, c.center.z);
}

} // namespace demo
