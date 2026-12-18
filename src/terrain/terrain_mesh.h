#pragma once
//
// TerrainMesh — turns the analytic HeightField into GPU-ready triangles.
//
// Layout: a regular grid over the pad (positions sampled from the smooth
// height function, normals from its analytic gradient) plus a downward
// "skirt" around the border so the finite pad reads as a slab of dirt instead
// of a cut edge. Vertex color is the baked material albedo from SplatMap
// (discrete material identity stays CPU-side), darkened on the skirt.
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

class TerrainMesh {
public:
    void build(const HeightField& hf, const TerrainConfig& cfg);

    const std::vector<MeshVertex>& vertices() const { return vertices_; }
    const std::vector<uint32_t>&   indices()  const { return indices_;  }

    // Fill vertex colors from a built SplatMap: top surface gets the baked
    // material albedo, the skirt gets the same darkened by skirtDarkening.
    // Texels align 1:1 with grid vertices, so this is the splat at mesh
    // resolution (a texture would add nothing at this grid density).
    void applyAlbedo(const SplatMap& splat);

    // Grid geometry (shared with SplatMap so texels align 1:1 with vertices).
    int   nx() const { return nx_; }
    int   nz() const { return nz_; }
    float x0() const { return x0_; }
    float z0() const { return z0_; }
    float spacing() const { return spacing_; }

private:
    std::vector<MeshVertex> vertices_;
    std::vector<uint32_t>   indices_;
    int   nx_ = 0, nz_ = 0;
    float x0_ = 0.0f, z0_ = 0.0f, spacing_ = 1.0f;
    float skirtDark_ = 1.0f;
};

} // namespace demo
