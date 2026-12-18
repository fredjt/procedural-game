#pragma once
//
// TerrainMesh — turns the analytic HeightField into GPU-ready triangles.
//
// Layout: a regular grid over the pad (positions sampled from the smooth
// height function, normals from its analytic gradient, per-vertex dirt color
// from the composition's color function) plus a downward "skirt" around the
// border so the finite pad reads as a slab of dirt instead of a cut edge.
//

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

namespace demo {

class HeightField;
struct TerrainConfig;

struct MeshVertex {
    glm::vec3 position; // 12 bytes
    glm::vec3 normal;   // 12 bytes (unit, analytic)
    glm::vec3 color;    // 12 bytes (linear albedo)
    // 36 bytes total, interleaved — matches the vertex shader's inputs.
};

class TerrainMesh {
public:
    void build(const HeightField& hf, const TerrainConfig& cfg);

    const std::vector<MeshVertex>& vertices() const { return vertices_; }
    const std::vector<uint32_t>&   indices()  const { return indices_;  }

private:
    std::vector<MeshVertex> vertices_;
    std::vector<uint32_t>   indices_;
};

} // namespace demo
