#pragma once
//
// ChunkedTerrain — the world as a grid of independently-LODed mesh chunks.
//
// Replaces the old single mega-mesh: the pad is split into chunkSizeM squares;
// each chunk samples the analytic HeightField at gridSpacingM << lod and keeps
// its own vertex/index buffer, so far ground costs 1/4..1/16 of the triangles.
// Per frame we pick a LOD per chunk (distance from the camera, with hysteresis
// so borders don't flip-flop), build lazily when a chunk first becomes relevant,
// evict chunks beyond streamUnloadDistM, and frustum-cull against the viewProj.
//
// Crack-free stitching (design doc A5, "skirts"): every interior border grows
// a short downward skirt, unconditionally — same-lod neighbours sample the
// border identically so the wall hides under their surface, and where a
// neighbour is coarser the wall closes any LOD seam from every viewpoint.
// Making it conditional on neighbour state read at build time went stale as
// neighbours changed lod (flashing seams while moving). World-border chunks
// get the deep pad skirt so the finite world still reads as a slab in the void.
//

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

namespace demo {

class HeightField;
class SplatMap;
struct TerrainConfig;

struct MeshVertex {
    glm::vec3 position; // 12 bytes
    glm::vec3 normal;   // 12 bytes (unit, analytic)
    glm::vec3 color;    // 12 bytes (linear albedo from SplatMap * skirt mul)
    // 36 bytes total, interleaved — matches the vertex shader's inputs.
};

// What VulkanContext consumes each frame: one entry per visible chunk.
// `revision` bumps every time the CPU mesh is (re)built, so the GPU side
// re-uploads a chunk whose LOD changed instead of drawing stale triangles.
struct ChunkGpuRef {
    uint32_t id;
    uint32_t revision;
    const std::vector<MeshVertex>* vertices;
    const std::vector<uint32_t>*   indices;
};

struct ChunkStats {
    int    chunks  = 0;   // in the chunk grid
    int    built   = 0;   // currently cached (CPU meshes)
    int    visible = 0;   // passed frustum cull, in the draw list
    int    culled  = 0;   // built but outside the frustum
    size_t drawnVertices = 0;
    size_t drawnIndices  = 0;
    int    lodCount[4] = {0, 0, 0, 0};  // built chunks per lod
    int    rebuilt   = 0;   // chunks whose mesh was rebuilt this frame
    int    evicted   = 0;   // chunks dropped beyond the stream radius
};

class ChunkedTerrain {
public:
    // One call per frame, before the draw: LOD pick + lazy build + evict +
    // cull. Fills drawList()/released()/stats().
    void update(const HeightField& hf, const SplatMap& splat,
                const TerrainConfig& cfg, const glm::vec3& cameraPos,
                const glm::mat4& viewProj, float projXScale, float projYScale);

    const std::vector<ChunkGpuRef>& drawList() const { return drawList_; }
    const std::vector<uint32_t>&    released() const { return released_; }
    const ChunkStats&               stats()    const { return stats_;    }

private:
    struct Chunk {
        int  cx = 0, cz = 0;
        int  lod = -1;              // -1 = not built / evicted
        uint32_t revision = 0;      // bumped on every (re)build
        bool built = false;
        int  pendingLod = -1;     // lod picked this frame, awaiting build budget
        std::vector<MeshVertex> verts;
        std::vector<uint32_t>   idx;
        glm::vec3 center{0.0f};     // world-space chunk centre (y = terrain)
        float    radius = 0.0f;     // bounding sphere, conservative
    };

    void buildChunk(Chunk& c, const HeightField& hf, const SplatMap& splat,
                    const TerrainConfig& cfg, int lod);
    int  desiredLod(const TerrainConfig& cfg, float dist) const;
    // Sphere/plane frustum cull (Gribb-Hartmann); the two scale args are
    // vestigial (a projected-centre point test mis-culled chunks the eye is
    // inside) but kept so callers are unchanged.
    bool inFrustum(const Chunk& c, const glm::mat4& viewProj,
                   float projXScale, float projYScale, float margin) const;

    std::vector<Chunk>        chunks_;
    std::vector<ChunkGpuRef>  drawList_;
    std::vector<uint32_t>     released_;
    ChunkStats                stats_{};
    int                       countX_ = 0, countZ_ = 0;
    bool                      gridReady_ = false;
};

} // namespace demo
