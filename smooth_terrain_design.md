# Smooth Interpolated Procedural Terrain — Research & Design
### A Minecraft / Lay of the Land-style game without blocks
_Date: 2026-12-17_

---

## 0. The problem, stated precisely

You want the sandbox loop of Minecraft / Lay of the Land (explore, gather, build,
terraform, survive) but the world surface should be **smooth and continuously
interpolated**, not staircased cubes.

"Smooth" is more than a shading choice. Blocks give a voxel game four things
*for free*; a smooth-terrain design has to deliberately re-create each of them:

| What blocks give you for free | What smooth terrain must design |
|---|---|
| Trivial deterministic storage (1 byte/cell) | Chunked sample grids + sparse "edit deltas"; regeneration from seed |
| Trivial collision (axis-aligned boxes) | Analytic surface queries: heightfield interpolation or SDF ray/sphere casts |
| Trivial editing (flip one cell) | Deformation layers + local re-meshing (or local SDF surgery) |
| No seams, no LOD problems (every cell identical) | Crack-free LOD stitching (skirts / vertex snapping) or continuous LOD |

There is also a third meaning of "interpolated" worth nailing down, because it
drives the whole architecture:

1. **Smooth normals only** — mesh is still piecewise-linear; shading fakes smoothness.
2. **Spline-resampled mesh** — simulation grid is coarse, render mesh is upsampled
   with bicubic / Catmull-Rom interpolation between samples (this is exactly what the
   Skyrim *Smooth Terrain* mod does to landscape quads: Catmull-Rom curves fitted
   through the existing vertices).
3. **Continuous function** — the terrain *is* a function `h(x, z)` (or an implicit
   field), and the mesh is just a view-dependent sampling of it. Normals come from
   analytic derivatives. This is the strongest sense and the basis of Approach A.

A good design combines (3) for generation with (2)/(1) for rendering.

---

## 1. Research summary — what exists and what it proves

- **Lay of the Land itself** (solo dev, Unity, 2026 early access): its Steam page
  describes world generation as *"layered simulations"* — water carves channels
  through valleys, roads wind organically through terrain connecting POIs. Gameplay
  is voxel *building* (procedural shapes: cylinder/cone/slope tools, detail-mode
  voxels, structural-integrity physics) on top of **smooth sculptable terrain**
  (raise / lower / smooth-brush tools, path drawing). So the reference game already
  proves the target: smooth terrain for the ground, discrete pieces for construction.
- **Tantenfisch/Voxels** (open-source Unity): GPU **dual contouring** of a voxel
  density field → infinite procedural world, seamless chunked LOD (skirts generated
  at highest LOD, Sebastian Lague-style), unlimited materials with smooth blending
  (per-vertex material indices + barycentric weights in a geometry shader +
  `Texture2DArray` + triplanar mapping), node-graph terrain generation on the GPU
  (fBm, domain warping, CSG primitives). Confirms approach B is fully buildable in
  Unity; its author notes the weak point: **mesh readback from GPU to CPU**.
- **CDLOD** (Strugar, J. Graphics GPU & Game Tools 2009, reference code on GitHub):
  quadtree-of-grids continuous LOD for heightmaps — roughly constant screen-space
  triangle density at any distance, draws directly from the source heightmap, skirts
  hide cracks. The canonical "infinite smooth ground" rendering architecture.
- **Nanite / UE5 landscapes**: virtualized geometry gives pixel-level detail and is
  beautiful for *static* terrain, but **Nanite does not support runtime mesh
  deformation** — community threads show sculpting workarounds (tessellation
  displacement for footprints) produce shadow/artifact problems. Conclusion: a
  terraforming game should not bet on Nanite landscapes.
- **Teardown** (commercial, 2020): 4 cm voxels, but rendering is **ray-marching
  through a 3D density texture**, not polygonizing — so destruction looks perfectly
  smooth without any mesh at all. Proof that "smooth from voxels" has a
  non-meshing route too (needs RT-capable GPUs and a custom pipeline).
- **Deep Rock Galactic / Enshrouded**: shipped survival games with fully
  deformable worlds; DRG deforms voxel/SDF terrain and re-meshes locally,
  Enshrouded is a voxel-destruction ARPG. Both converge on: smooth streamed world +
  localized 3D editing volumes.
- **Erosion is what separates "noise terrain" from "landscape terrain"**: raw
  Perlin/fBm gives uniform bumps. Thermal (talus) erosion, particle/shallow-water
  hydraulic erosion, and river tracing create ridgelines, valleys, deltas, beaches.
  There are interactive **GPU** hydraulic erosion simulators (Huw Blundell's
  shallow-water model runs in real time), and multiple open implementations.
- **Meshing smooth surfaces from volumes**: marching cubes (soft, round) vs dual
  contouring (preserves sharp features via per-cell vertex solving — QEF or the
  simpler Schmitz particle method). Manifold Dual Contouring (Ju/Schaefer) extends DC
  to adaptive octrees → crack-free LOD for free. Normals are free either way:
  central differences of the SDF/density field.
- **Godot Terrain3D** (C++ plugin) ships heightmap terrain with sculpting,
  splatmap texturing and collision out of the box — a fast path for approach A.
  Unity's built-in Terrain (`TerrainData.SetHeights`) also supports runtime editing.

---

## 2. Design space

Every approach below is a choice along five axes:

1. **Representation** — 2.5D heightfield | 3D volume (density/SDF) | mesh-native
2. **Generation** — analytic noise | simulation (erosion, rivers, roads) | hybrid
3. **Meshing / rendering** — chunked grids + skirts | continuous LOD (CDLOD/clipmap) |
   GPU tessellation + displacement | volume polygonization | ray-marched volumes
4. **Surface look** — splatmap blending, triplanar, per-vertex material weights,
   virtual texturing
5. **Gameplay substrate** — how editing, collision, building and persistence work

---

## 3. Approach A — fBm heightfield + chunked smooth mesh  *(the workhorse)*

**Representation.** Per chunk (e.g. 128×128 or 256×256 cells, 1–4 m spacing): a float
height grid + material/biome data + a sparse **delta (deformation) layer**. 2.5D:
height is a function of (x, z). No overhangs; caves are faked (carved texture +
darkness) or deferred to Approach C.

**Generation pipeline (all deterministic from the world seed):**

1. **Continents** — very-low-frequency noise → landmass mask / island shape.
2. **Base elevation** — ridged multifractal + **domain-warped fBm** (iq's warping:
   feed noise into noise coordinates) → mountains, valleys,怪 rock shapes.
3. **Biomes** — temperature (latitude + altitude) × humidity (noise + distance-to-
   water) → Whittaker-style biome map (Red Blob Games' method).
4. **Geomorphology post-passes** (this is what stops it looking like noise):
   - *Thermal erosion / talus*: slide material where slope > angle of repose.
   - *Hydraulic erosion*: particle droplets or shallow-water grid (GPU version runs
     interactively); carves valleys, deposits sediment fans.
   - *River tracing*: steepest-descent from high-flow-accumulation cells → carve
     channels, place water bodies, beaches at sea level.
5. **Roads (Lay-of-the-Land style)** — A* / flow-integration over a slope-cost
   surface connecting POIs → flatten a corridor into the heightfield + road splat.

**Meshing & the "interpolation" part.** Two complementary tricks:

- *Analytic normals*: `n = normalize(-∂h/∂x, 1, -∂h/∂z)` from central differences of
  the height function (or directly from noise derivatives) → shading is perfectly
  smooth even on a coarse mesh.
- *Render-res upsample*: keep the simulation grid coarse (cheap erosion, cheap
  storage) and emit the render mesh by **bicubic / Catmull-Rom interpolation**
  between samples (2–4× denser). Guaranteed C¹ continuity across chunk borders if
  samples are shared — this is the literal "smooth interpolated terrain".

**LOD.** Quadtree of chunks; fix cracks with **skirts** (extrude border verts down /
snap coarse boundary heights to the fine neighbor — Sebastian Lague's "fixing gaps"
method, always generate skirts at the highest LOD) or vertex-snapping. Upgrade path:
CDLOD (Approach D) for constant screen-space density.

**Texturing.** Splatmap (per-region RGBA weights) blending N materials by
slope/height/biome + large-scale noise dithering to break up repetition; triplanar
mapping to avoid UV seams. If you need *unlimited* materials per chunk, use the
Tantenfisch/Voxels trick: per-vertex material index → `Texture2DArray`, smooth
transitions via barycentric material weights passed through a geometry shader.

**Collision — the big win.** The surface is a function: raycast = march/bisect on
`h(x,z)`; character controller = bilinear (or bicubic) height sample + gradient.
No mesh colliders, no physics jitter on slopes, O(1) queries, works at any LOD.

**Editing / terraforming.** Per-chunk delta layer (floats, default 0):
`final_h = base_h(x,z) + delta(cell)`. Brushes (raise / lower / smooth / flatten /
clone) modify delta with a smoothstep falloff kernel; mark the chunk + neighbor ring
dirty; re-mesh locally. Save files stay tiny: **seed + deltas + built structures**,
because base terrain regenerates deterministically. Roads/plowing/foundations are
just delta operations + splat writes.

**Costs.** LOD0 chunk 256×256 = 131k tris (fine); data per chunk ≈ 262 KB heights +
262 KB delta + splat. Erosion is the expensive stage → run async on worker threads
(jobs) while streaming, or bake (Approach E).

**Prior art:** Sebastian Lague's Unity terrain series; Unity Terrain; Godot
Terrain3D; Skyrim *Smooth Terrain* mod (Catmull-Rom); virtually every heightfield
engine.

**Pros:** cheapest, fastest to playable, perfect collision, trivial streaming,
smoothness is intrinsic. **Cons:** no overhangs/tunnels/arches; big vertical edits
(bridges, cellars) need Approach C or fake geometry.

---

## 4. Approach B — chunked 3D density/SDF field + GPU dual contouring  *(true 3D)*

**Representation.** Per chunk, a voxel grid storing **signed distance** (or soft
material density) — e.g. 64³ cells at 0.5 m, or 32³ at 1 m. Supports overhangs,
caves, tunnels, arches, floating islands, arbitrary destruction.

**Generation.** Evaluate noise *as 3D fields*: 3D fBm + warping for mass, CSG-style
composition (union hills, subtract cave "worms" = thresholded 3D noise ridges or
capsule chains, subtract tunnels), material classes per region. Tantenfisch/Voxels
does exactly this with a node graph evaluated in compute shaders (Keijiro noise lib).

**Meshing.** **Dual contouring** per cell: place one vertex per cell (solve QEF from
edge crossings + gradients, or use the simpler/faster Schmitz particle method), emit
dual faces across sign-changing edges. DC keeps ridges/corners crisp while surfaces
stay smooth; **marching cubes** gives a rounder, softer look — pick per material or
blend. Run polygonization in compute shaders; normals = central differences of the
SDF (analytically smooth). Weak point (per the Voxels repo): **GPU→CPU mesh
readback** — mitigate with async readback, double buffering, or a mesh-shader /
meshlet pipeline that keeps everything on GPU.

**LOD.** (a) Chunked with highest-LOD skirts (proven, simple). (b) **Adaptive octree
dual contouring** (Manifold Dual Contouring, Ju et al.): detail where needed,
crack-free by construction, more complex. (c) CDLOD-style quadtree over voxel chunks.

**Materials.** No UVs → **triplanar**; per-vertex material index + `Texture2DArray`;
smooth boundaries two ways: barycentric material weights (geometry-shader trick) or
**soft density blending** — store fractional material densities and let DC's
isosurface pass through the blend zone naturally.

**Collision — the second big win.** Sphere/capsule casts against the SDF:
`while t < maxDist: d = sdf(p + dir*t); if d < radius: hit; t += d - radius`.
O(steps), no mesh needed, robust for characters, vehicles, projectiles, and it
updates *instantly* when the player digs (the SDF is the collision, always). This is
why destruction games (DRG-class) use voxel/SDF worlds.

**Editing.** Brush = local SDF surgery (subtract sphere, smooth-min union for
"add dirt", flatten via distance-field projection) → mark cells dirty → local
re-mesh. Caves/tunnels/overhangs are native. Persistence = edited-cell deltas.

**Variant (Teardown-style):** skip meshing entirely and **ray-march the density
texture** in the fragment stage — destruction is perfectly smooth with zero
polygonization, at the cost of needing RT hardware and a bespoke renderer. Niche;
not the default recommendation.

**Costs.** 64³ chunk: 262 KB (u8 density) – 524 KB (f16 SDF) + mesh buffers. GPU
compute is cheap; the engineering complexity is the highest of all approaches.

**Prior art:** Tantenfisch/Voxels (Unity, open source — best starting code),
draquel/VoxelWorlds (marching cubes + DC pipeline docs), Ju et al. dual contouring,
Manifold Dual Contouring, DRG, Enshrouded, Teardown.

**Pros:** true 3D smoothness, destruction & caves native, best-in-class collision,
one representation for everything. **Cons:** most complex; memory/compute heavier;
voxel resolution bounds finest detail (SDF smoothing + QEF help); readback pipeline.

---

## 5. Approach C — Hybrid: heightfield world + local implicit edit regions  *(recommended endgame)*

This is where shipped survival games converge, and it's the pragmatic target for a
Lay-of-the-Land-like game:

- **Global world = Approach A**: smooth fBm+erosion heightfields, streamed infinitely,
  analytic collision, delta-layer terraforming (raise/lower roads and hills).
- **Local regions = Approach B machinery**: when the player digs below the surface
  (cellars, tunnels, mineshafts), creates overhangs, or when the generator marks
  cave zones / karst / mining areas, spawn a **local SDF patch** (16–32 m) that
  replaces the heightfield there. Patch boundary blends into the heightfield
  (distance-fade the SDF to the surface, or cut a hole in the heightfield mesh under
  the patch skirt — same material system makes the seam invisible).
- **Collision** composites: query patch SDF if inside a patch AABB, else heightfield.
- **Cost is paid only where the game needs 3D.** A pure heightfield world stays cheap;
  mining feels like Enshrouded/DRG-style deformation.

**Complexity warning:** two systems + seam management. Build A first, add C patches
only when gameplay demands caves/overhangs.

[[img:bf1f64d1e581]]

---

## 6. Approach D — Continuous-LOD / streaming architecture  *(orthogonal layer)*

Not a representation — a rendering+streaming architecture that sits on top of A (or B).
"Smooth" also means *seamless at every distance*, and cracks are the enemy:

- **CDLOD** (Strugar): quadtree of grids, per-frame node selection keeps ~constant
  screen-space triangle density, skirts hide cracks, draws straight from the source
  heightmap. Reference implementation on GitHub; best fit for approach A.
  [[img:2dc2087ac1c5]]
- **Clipmaps / globe-scale** (Cesium-style nested rings): for planet-sized streaming.
- **UE5 Nanite landscapes**: gorgeous pixel-level detail for *static* terrain, but
  **no runtime deformation support** → wrong bet for a terraforming/destruction game
  (community displacement workarounds show shadow artifacts). Use only if the world
  is immutable.
- **Practical middle ground** for most projects: chunked LOD + skirts + async
  re-mesh + frustum/GPU culling + distance-based mesh quality. Usually enough;
  CDLOD is the upgrade when you want zero visible LOD transitions.

---

## 7. Approach E — Simulated geomorphology  *(quality pipeline, combinable with all)*

The difference between "noise terrain" and "landscape terrain" is simulation.
Lay of the Land's own pitch: *"layered simulations … water will carve channels
through valleys while roads wind their way through the terrain."*

- **Offline/async bake** (World Machine / Gaea class): heavy hydraulic + thermal +
  sediment simulation, drainage/flow accumulation → river networks, alluvial fans,
  dunes, beaches; bake to heightfield + splatmaps; stream as approach-A data.
- **Live GPU erosion**: Huw Blundell's interactive shallow-water erosion simulator
  runs real-time — you can erode chunks *as they stream in* (a few ms per chunk on
  modern GPUs), giving the same layered-simulation feel with zero bake step.
- Open references: `terrain-erosion-3-ways`, *Flexible Terrain Erosion* (2024).
- This is a **generation brain**, not a representation: it feeds A, C, or B unchanged.

---

## 8. Comparison matrix

| Axis | A: Heightfield | B: SDF + DualContouring | C: Hybrid | D: CDLOD (on A) | E: Erosion sim |
|---|---|---|---|---|---|
| Visual smoothness | ★★★ (analytic normals + spline upsample) | ★★★ (true 3D surfaces) | ★★★ | ★★★ | n/a (quality of *form*, not smoothness) |
| Caves / overhangs | ✗ (faked) | ✓ native | ✓ in patches | ✗ | n/a |
| Player editing | ✓ delta-layer brushes (2.5D) | ✓✓ full 3D surgery | ✓✓ best of both | ✓ | n/a |
| Destruction (explosions, digging under) | limited | ✓✓ | ✓✓ | limited | n/a |
| Collision | ✓✓ analytic, O(1) | ✓✓ SDF casts | ✓✓ composite | ✓✓ | n/a |
| Infinite streaming | ✓✓ trivial (seed+deltas) | ✓ chunked | ✓ | ✓✓ best | ✓ |
| CPU cost | low | med | med | low | high (async-able) |
| GPU cost | low | med (polygonize + readback) | med | med | med–high |
| Implementation complexity | **low** | **high** | med–high | med | med |
| Memory | ~0.5 MB/chunk | ~0.5–1 MB/chunk | depends | same as A | same as A |
| Prior art / code to steal | Lague, Unity Terrain, Terrain3D | Tantenfisch/Voxels, VoxelWorlds, MDC paper | DRG/Enshrouded (designs) | fstrugar/CDLOD | Huw Blundell, terrain-erosion-3-ways |

---

## 9. Recommendation & roadmap

**Start with A. Grow into C. Adopt D's stitching ideas early. Use E's erosion as the
generation brain. Only go full-B if destruction/caves become the core of the game.**

- **Weeks 1–2 — playable prototype (A):** noise heightfield (fBm + warping), chunk
  manager, analytic normals, basic splat shader, heightfield collision, walk/fly.
  Engine shortcuts: Godot **Terrain3D** (sculpt + collision + splatmaps built in) or
  Unity custom chunks (jobs + `Mesh` batching); Unity's `TerrainData.SetHeights`
  also allows runtime editing if you accept its chunking.
- **Weeks 3–4 — the game layer:** chunk streaming ring around player, skirt/stitch
  LOD, delta layer + sculpt brushes (raise/lower/smooth/flatten), save = seed +
  deltas + structures.
- **Weeks 5–8 — landscape quality (E):** thermal erosion → GPU hydraulic erosion
  (async per streamed chunk), biome fields, river tracing, road/path generation,
  slope-based material blending + macro-variation dithering.
- **Later — 3D gameplay (C):** local SDF edit patches for mining/caves/overhangs;
  or migrate fully to B (start from Tantenfisch/Voxels code) if destruction is central.
- **Engine notes:**
  - *Unity*: custom chunk system for A; Tantenfisch/Voxels as the starting point for B.
  - *Godot 4*: Terrain3D is the fastest A path; B would be a custom C++/compute plugin.
  - *Unreal 5*: Landscape + Nanite only for an immutable world; for deformable smooth
    terrain build a custom chunked heightfield (or voxel) system — Nanite blocks runtime
    deformation.
  - *Custom engine (Bevy/wgpu, raw GL/Vulkan)*: A is a weekend; B is a compute-shader
    project (polygonize → meshlet pipeline avoids readback entirely).

---

## 10. Pseudocode appendix

### A1 — Height function (deterministic, seed-driven)
```glsl
float terrainHeight(vec2 p) {
    float cont = smoothstep(0.42, 0.58, fbm(p * 0.0004, 5));       // continents
    vec2  q = vec2(fbm(p*0.002), fbm(p*0.002 + 5.2));              // domain warp
    vec2  r = vec2(fbm(p*0.002 + 4.0*q + 1.7),
                   fbm(p*0.002 + 4.0*q + 9.2));
    float mtn = ridgedFbm(p*0.002 + 4.0*r, 6);                     // mountains
    float hills = fbm(p*0.008, 4);
    float h = cont * mix(hills * 30.0, mtn * 180.0, mountainMask(p));
    h += bakedErosionDelta(p);        // thermal/hydraulic/river passes (async, per chunk)
    return h + deltaAt(p);            // player terraforming layer
}
```

### A2 — Analytic smooth normals
```glsl
vec3 terrainNormal(vec2 p, float e = 0.35) {
    float dx = terrainHeight(p + vec2(e, 0)) - terrainHeight(p - vec2(e, 0));
    float dz = terrainHeight(p + vec2(0, e)) - terrainHeight(p - vec2(0, e));
    return normalize(vec3(-dx, 2.0 * e, -dz));
}
```

### A3 — Sculpt brush on the delta layer
```csharp
void Brush(Vector3 worldPos, float radius, float strength, BrushOp op) {
    var (chunk, local) = ToChunkLocal(worldPos);
    foreach ((int x, int y) in SamplesWithin(chunk, local, radius)) {
        float w = Smoothstep(1.0 - Distance(local, (x, y)) / radius);  // C1 kernel
        float d = chunk.delta[y, x];
        switch (op) {
            case Raise:   d += w * strength; break;
            case Lower:   d -= w * strength; break;
            case Smooth:  d  = Mathf.Lerp(d, NeighborMean(chunk.delta, x, y), w); break;
            case Flatten: d  = Mathf.Lerp(d, chunk.baseH[y, x] + strength, w); break; // road target
        }
        chunk.delta[y, x] = Mathf.Clamp(d, -MaxDelta, MaxDelta);
    }
    MarkDirty(chunk); MarkDirty(chunk.NeighborRing());   // async re-mesh
}
```

### A4 — Heightfield collision (no mesh colliders)
```csharp
bool SphereCast(Vector3 from, Vector3 dir, float maxDist, float radius, out Vector3 hit) {
    float t = 0, prevT = 0;
    while (t < maxDist) {
        Vector3 p = from + dir * t;
        float gap = p.y - SurfaceHeight(p.x, p.z);       // analytic height query
        if (gap < radius) {                              // bisect back to surface
            return Bisect(prevT, t, radius, out hit);
        }
        prevT = t; t += Mathf.Max(gap * 0.9f, 0.25f);    // adaptive stepping
    }
    hit = default; return false;
}
```

### B1 — Dual contouring cell (outline)
```
for each voxel cell with sign changes on its 12 edges:
    crossings = edge intersections (lerp by density/SDF values)
    v = SolveQEF(crossings, sdfGradients)      // or Schmitz particle method (simpler)
    for each of the 6 faces of the cell:
        if the 4 edges around that face change sign in the dual pattern:
            emit dual face connecting v to the neighbor cell's vertex across that edge
            (standard 15-case lookup from Ju et al. 2002)
```

### B2 — SDF collision (instant updates after digging)
```glsl
float sdf(vec3 p) { return SampleSDFTrilinear(ChunkAt(p), p); }

bool SphereCast(vec3 from, vec3 dir, float maxDist, float radius, out vec3 hit) {
    float t = 0;
    while (t < maxDist) {
        float d = sdf(from + dir * t);
        if (d < radius) { hit = from + dir * t; return true; }
        t += max(d - radius, 0.05);
    }
    return false;
}
```

### A5 — Crack-free chunk stitching (skirts / vertex snap)
```
Coarse chunk border at LOD L samples every 2^L-th source sample; fine neighbor
samples every 2^(L-1)-th. Two standard fixes:
 1) Skirt: extrude the coarse chunk's border vertices downward by a fixed depth
    (or generate skirts at the highest LOD always — Lague's method).
 2) Snap: when emitting a coarse border vertex, evaluate the *fine* surface height
    at its (x, z) so both sides agree exactly.
Both keep the surface watertight at any LOD mix; CDLOD uses skirts + distance
selection so LOD transitions are never visible.
```

---

## 11. References

- Red Blob Games — *Terrain from noise*: https://www.redblobgames.com/maps/terrain-from-noise/
- Sebastian Lague — *Procedural Landmass Generation (fixing gaps / skirts LOD)*:
  https://www.youtube.com/watch?v=c2BUgXdjZkg
- Strugar — *CDLOD* (paper + reference code): https://github.com/fstrugar/CDLOD ,
  https://aggrobird.com/files/cdlod_latest.pdf
- Ju et al. — *Dual Contouring of Hermite Data* (2002):
  https://www.cs.rice.edu/~jwarren/papers/dualcontour.pdf
- Schaefer et al. — *Manifold Dual Contouring*:
  https://people.engr.tamu.edu/schaefer/research/dualsimp_tvcg.pdf
- Tantenfisch/Voxels — GPU dual contouring in Unity (materials, LOD, node-graph gen):
  https://github.com/Tantenfisch/Voxels
- draquel/VoxelWorlds — marching cubes + DC smooth-terrain pipeline docs:
  https://github.com/draquel/VoxelWorlds
- Huw Blundell — *Interactive Hydraulic Erosion Simulator on GPU*:
  https://huw-man.github.io/Interactive-Erosion-Simulator-on-GPU/
- dandrino — *terrain-erosion-3-ways*: https://github.com/dandrino/terrain-erosion-3-ways
- *Flexible Terrain Erosion* (2024):
  https://www.lirmm.fr/~nfaraj/publications/flexible_erosion/2024_Flexible_Terrain_Erosion.pdf
- Teardown render techniques (ray-marched voxels): https://zacxalot.github.io/rendering/9-teardown/
- Inigo Quilez — fBm: https://iquilezles.org/www/articles/fbm/fbm.htm ;
  domain warping: https://iquilezles.org/www/articles/warp/warp.htm
- Skyrim *Smooth Terrain* mod (Catmull-Rom terrain interpolation precedent):
  https://www.nexusmods.com/skyrimspecialedition/mods/186875
- UE5 — *Using Nanite with Landscapes*:
  https://dev.epicgames.com/documentation/unreal-engine/using-nanite-with-landscapes-in-unreal-engine
  (runtime-deformation limitation: Nanite notes, e.g. https://www.yanchenta.com/post/nanite-requirement-limitation-visualization-notes)
- Lay of the Land (Steam — "layered simulations" generation pitch):
  https://store.steampowered.com/app/2776090
- Godot Terrain3D: https://godotengine.org/asset-library/asset/3134
- Catlike Coding — *Triplanar mapping*:
  https://catlikecoding.com/unity/tutorials/advanced-rendering/triplanar-mapping/
- vterrain — terrain LOD implementations survey: http://vterrain.org/LOD/Implementations/

---

## 12. Frontier ideas from research — theoretically possible, not yet in production

There is a consistent lag curve: **research paper → offline tool (World Machine/Gaea)
→ runtime game**. The items below are still living mostly in the first stage (or, at
best, the second). For each: what the research enables, why it hasn't shipped, and
where it plugs into Approaches A–E. Tiers: 🟢 near-term (indie-shippable),
🟡 mid-term (needs a research prototype), 🔴 speculative/wild.

### Tier 1 — Near-term

**F1. Physical soil: elasto-plastic ground with real footprints, ruts and landslides** 🟢/🟡
- Papers/code: Chentanez, Müller & Macklin, *Real-time Simulation of Large
  Elasto-Plastic Deformation with Shape Matching* (SCA 2016,
  https://matthias-research.github.io/pages/publications/sca2016.pdf); *Soft Walks*
  (EG 2021 short paper) and Alvarado, Paliard, Rohmer & Cani, *Real-Time Locomotion
  on Soft Grounds With Dynamic Footprints* (Frontiers in VR 2022, arXiv:2209.10215)
  — with a Unity repro: https://github.com/edualvarado/unity-footprints; GPU
  elasto-plastic SPH (2022); LSTM surrogate for real-time elastoplasticity
  (arXiv:2411.05575, 2024).
- Enables: mud/sand/snow that deforms under feet and wheels; persistent ruts that
  change traction; snow layers that fracture; rain-triggered landslides on steep
  slopes; footprints that fill with water. Two-way character↔ground interaction.
- Why not in production: games fake ground with decals + temporary vertex
  displacement; true plasticity is expensive and hard to persist/network.
- Integration: Approach A's delta layer becomes a *physical material state*
  (per-cell plastic strain + moisture + granularity); brushes become soil mechanics.
  In B, SDF surgery already supports it natively.
- Verdict: the Unity repo proves real-time feasibility. Scope to "soft-ground
  zones" (beaches, dunes, snowfields, mudflat) first, not global.

**F2. Analytical stream-power erosion at runtime** 🟢
- Paper: *Physically-based analytical erosion for fast terrain generation*
  (Computer Graphics Forum 2024, doi:10.1111/cgf.15033) — analytical solutions of
  the stream power law; physically based, procedural, fast and consistent at
  large scale. https://onlinelibrary.wiley.com/doi/10.1111/cgf.15033
- Enables: real fluvial incision — valley shapes, knickpoints, long profiles —
  computed analytically per chunk instead of dropping millions of particles.
  Rivers that look like rivers, plus free drainage-area maps (river width,
  sediment load, moisture for vegetation).
- Why not in production: the paper is 2024; particle-based erosion is the default
  and "good enough" in shipped tools.
- Integration: Approach E's generation brain; replaces or augments hydraulic
  erosion in the async per-chunk pipeline. Feeds F5 (glacial) and biome moisture.
- Verdict: best cost/benefit of anything in this section.

**F3. CA-guided cave systems → SDF patches** 🟢
- Papers: *Cellular automata for real-time generation of infinite cave levels*
  (2010, doi:10.1145/1814256.1814266); *Generating layout for complex cave-like
  levels with schematic maps and Cellular Automata* (2023); *Generating 3D Terrain
  with 2D Cellular Automata* (arXiv:2406.00443, 2024).
- Enables: caves with *gameplay-shaped* topology — chambers, corridors, branching,
  loops — that pure-noise caves lack; designers steer with schematic sketch maps;
  2D CA grown into 3D is cheap and deterministic.
- Why not in production: smooth-terrain games use noise caves or hand-authored
  ones; CA integration is unglamorous plumbing.
- Integration: Approach B/C cave patches: CA layout → density field → dual
  contouring; schematic maps are the designer control surface. Cave "themes"
  (fungal, crystal, ruins) via material assignment on CA classes.
- Verdict: algorithms are simple; the work is integration. Perfect companion to C.

### Tier 2 — Mid-term

**F4. Tectonics as a generation brain** 🟡
- Papers: Lauri Viitanen, *Physically Based Terrain Generation: Procedural
  Heightmap Generation Using Plate Tectonics*; *Procedural Tectonic Planets* (2019)
  — planet-scale tectonics with realistic river networks and lakes in seconds;
  RPI plate-simulation project (cs.rpi.edu/~cutler); community compute-shader
  tectonics demos (r/gamedev) proving GPU feasibility.
- Enables: geologically coherent continents — orogens along collision zones, rift
  valleys, subduction volcanic arcs, isostatic adjustment; mountain ranges that
  *mean* something (rain shadows → biomes; drainage → rivers via F2).
- Why not in production: hard to tune, can look noisy, offline tools dominate;
  no shipped game appears to run tectonics at runtime.
- Integration: replaces Approach A's "continentality" noise stage; run async per
  seed on GPU. Output feeds every downstream pass.
- Verdict: high impact on world *meaning*; medium engineering risk.

**F5. Glacially-carved biomes** 🟡
- Paper: Cordonnier et al., *Forming Terrains by Glacial Erosion* (ACM TOG 2023,
  doi:10.1145/3592422) — subglacial quarrying + periglacial debris transport;
  produces U-shaped valleys, cirques, hanging valleys, fjords, roches moutonnées.
  https://www.cs.purdue.edu/homes/bbenes/papers/Cordonnier23ToG.pdf
- Enables: instantly recognizable alpine/fjord/coastal-cliff landscapes that no
  noise+water pipeline produces; combined with F2 rivers for full geomorphology.
- Why not in production: research-grade cost; even offline geomorphology tools
  lack true glacial simulation.
- Integration: Approach E bake pass for high-latitude/high-altitude regions
  (offline, or async while the player is far away). Runtime version speculative.
- Verdict: bake-only first; a "fjordlands" biome would be a signature feature.

**F6. Diffusion / sketch-controlled terrain + joint texture generation** 🟡
- Papers: *Terrain Diffusion Network (TDN)* (AAAI 2024, doi:10.1609/aaai.v38i11.29150)
  — user guidance for rivers, ridges, basins, peaks; *TerraFusion*
  (arXiv:2505.04050, 2025) — joint heightmap+texture latent diffusion with a
  hand-drawn-sketch adapter; earlier: GAN heightmaps (arXiv:1707.03383),
  style-transfer terrain (arXiv:2403.08782).
- Enables: a "dream generator" side-channel — player sketches a mountain range or
  describes a biome, a network proposes a chunk that is then eroded (F2) and
  blended into the world; or region-wide style transfer ("make this continent look
  like the Karoo"). TerraFusion's joint generation means splatmaps come out
  *correlated* with landforms, not painted on top.
- Why not in production: determinism/seed control, streaming latency, QA risk,
  studio conservatism.
- Integration: optional generation side-channel for A/E; never the sole source of
  truth (keep the analytic fallback). Sketch control also pairs with F8.
- Verdict: offline chunk proposals are feasible now; runtime per-chunk speculative.

**F7. Reaction-diffusion ecology for biome & vegetation patterns** 🟡
- Papers: PNAS, *The hidden order of Turing patterns in arid and semi-arid
  vegetation* (fairy circles, tiger bush,
  https://www.pnas.org/doi/10.1073/pnas.2101689119); vegetation–water–sand
  reaction-diffusion model (Chaos, Solitons & Fractals 2026).
- Enables: *ecologically real* self-organized patterns — spots, stripes, labyrinths,
  dune fields, fairy circles — instead of noise-cut biome blobs; patterns emerge
  from water+plant interaction parameters and can respond to player actions
  (deforestation → pattern collapse; irrigation → pattern invasion).
- Why not in production: noise masks are cheaper and more art-directable; RD is
  harder to control.
- Integration: Approach A's biome/splat layer — Gray-Scott-style RD on GPU per
  chunk (cheap, ~100 lines), steady-state patterns become scatter/splat masks;
  parameters = climate. Visually unmistakable in screenshots.
- Verdict: cheap on GPU, high novelty; art direction is the risk.

**F8. Example-based terrain synthesis ("style library")** 🟡
- Papers: *Terrain Synthesis from Digital Elevation Models* (IEEE TVCG 2007) —
  patch stitching guided by user-sketched feature maps, emphasizing curvilinear
  ridge/valley features; *Exemplar-based Terrain Synthesis*; *Evaluating Realism
  in Example-based Terrain Synthesis*.
- Enables: capture real DEM patches (Alps, Andes, badlands, fens — from CC0
  sources), synthesize new regions *in that style*, steered by sketches.
  "Alps mode" for a seed.
- Why not in production: seam artifacts, style mixing, DEM licensing; predates
  modern tooling so nobody revisited it for games.
- Integration: Approach E generator; patches → heightfield + splat library;
  feature-map guidance ties into F6's sketch control.
- Verdict: classic, well-understood algorithms; medium effort, high payoff.

### Tier 3 — Speculative / wild

**F9. Neural SDF chunks — "terrain that learns"** 🔴
- Papers/code: instant-ngp (NVIDIA, SIGGRAPH 2022,
  https://nvlabs.github.io/instant-ngp/) — real-time-trainable neural fields;
  *iSDF: Real-Time Neural Signed Distance Fields* (arXiv:2204.02296) —
  **continual learning** SDF from streaming data; survey of geometric implicit
  neural representations for SDFs (arXiv:2511.07206, 2025).
- Enables: each chunk is a small neural SDF — render by ray marching, collide by
  SDF query, edit by fine-tuning/patching the network: one representation for
  everything. iSDF's continual learning is the key unlock: dig once, the terrain
  *updates itself* everywhere it matters.
- Why not in production: ray-marched terrain still costs more than rasterized;
  save formats/tooling immature; determinism worries.
- Integration: radical alternative representation for B's edit regions.
- Verdict: watch this space; not a shipping bet yet.

**F10. Neural heightfield super-resolution — detail on demand** 🔴
- Papers: UnTDIP (2023, unsupervised deep-prior DEM super-resolution);
  DSRT (2023, Transformer DEM super-resolution); TTSR (IEEE 2024).
- Enables: coarse simulation grid (cheap erosion, cheap saves) + a small learned
  upscaler synthesizing style-consistent micro-detail at render/stream time — the
  literal "smooth interpolated terrain" done by a network; potentially
  *edit-aware* (detail re-synthesized around player scars).
- Why not in production: hallucinated detail can break collision/mesh consistency;
  games prefer deterministic fractals.
- Integration: Approach A's render-mesh stage; keep collision on the coarse grid,
  neural detail visual-only (or conservatively bounded).
- Verdict: fun research direction; risky as a load-bearing system.

**F11. Neural cellular automata as a growth engine** 🔴
- Papers: *Growing Neural Cellular Automata* (Distill 2020,
  https://distill.pub/2020/growing-ca); signal-responsive NCA multi-texture
  synthesis (Nature Communications, 2024); emerging NCA-for-terrain writing (2026).
- Enables: NCAs that *grow* rock formations, reefs, badlands, crystal geodes
  inside voxel/SDF space; self-heal after player edits; respond to seed, light,
  moisture. Growth-as-gameplay (farm the formations, prune them).
- Why not in production: training pipeline, interpretability, determinism, save
  size (though NCA states are tiny tensors).
- Integration: Approach B/C decoration layer.
- Verdict: wild, but thematically perfect for a terraform-em-up.

**F12. Photo → terrain (inverse procedural modeling)** 🔴
- Papers: *3D terrain estimation from a single landscape image* (2022 — first
  single-image terrain estimator); *Single-View 3D Reconstruction via
  Differentiable Rendering and Inverse Procedural Modeling* (Symmetry 2024);
  GA-based inverse procedural modeling (arXiv:2310.13373).
- Enables: player photographs a real hillside → generator fits procedural
  parameters → that terrain (or a fantasy twin) appears in-world; designers drop
  reference photos to steer region style. Great marketing hook.
- Why not in production: no demand yet; fitting is offline and slow.
- Integration: side-channel parameter fitting for A/E.
- Verdict: a feature, not a foundation.

**F13. Fully GPU-driven deformable meshlet terrain** 🟡 (infrastructure)
- Sources: Hoppe, *Terrain Rendering Using GPU-Based Geometry Clipmaps* (GPU Gems 2,
  https://hhoppe.com/gpugcm.pdf); *GPU-Aware Hybrid Terrain Rendering* (TUM);
  *Towards Practical Meshlet Compression* (GPU Open);
  *High-Performance GPU based Planetary-Scale Terrain Visualization* (ACM 2022).
- Enables: polygonize → cull → draw entirely on GPU (meshlets/mesh shaders),
  eliminating the CPU mesh-readback bottleneck that capped Tantenfisch/Voxels;
  infinite *deformable* terrain at Nanite-like density.
- Why not in production: Nanite covers the static case; deformable GPU-driven
  terrain at scale is unsolved in engines.
- Integration: Approach B's rendering backend; also upgrades A's chunk pipeline.
- Verdict: the infrastructure unlock that makes B competitive.

**F14. LLM "world director" over procedural terrain** 🟡
- Papers: *Procedural Content Generation in Games: A Survey with Insights on
  Emerging LLM Integration* (arXiv:2410.15644, 2024); 3D-GPT; neuroevolution +
  novelty-search PCG.
- Enables: a director layer that reads the generated world (biomes, POIs, rivers)
  and authors narrative arcs, quest beats, and biome "events" (blight spreading,
  invasive species, monster nest migration) — world *direction*, not world
  *generation*. Cheap to prototype with local models.
- Why not in production: cost, determinism, QA.
- Integration: meta layer over A–E; never touches geometry.
- Verdict: high novelty for a survival game; keep it optional/deterministic-offline.

### Why none of this has shipped (analysis)

1. **Pipeline lag.** Research → offline tools (World Machine/Gaea absorb erosion &
   tectonics research within ~2–3 years) → runtime games (another ~5+ years, if ever).
   F2/F5 are exactly at the "fresh in papers" stage.
2. **Determinism & save size.** Learned/stochastic generators fight "same seed =
   same world" and kilobyte-scale save files. Mitigation: learned components
   propose, deterministic components verify; or store seeds + deltas only.
3. **Collision consistency.** Anything hallucinatory (neural detail, F10) must be
   walled off from physics, or physics must run on the conservative coarse grid.
4. **Hardware risk.** Ray-marched/neural rendering (F9, Teardown-style) bets on
   GPUs the target audience may not own.
5. **Solo-dev reality.** Lay of the Land is one person. Most frontier items need
   scoping down to *zones* (soft-ground patches, glacial biomes, themed caves)
   rather than global systems — which is exactly what Approaches A/C support.

### Suggested unique additions to our mix

If picking three to differentiate a smooth-terrain sandbox:
- **F1 physical soil** — gameplay texture no voxel game has (mud that holds
  footprints, snow that fractures, landslides after rain).
- **F2 analytical rivers + F5 glaciers** — geomorphology that makes landscapes
  *readable*: valleys and fjords with a reason.
- **F7 reaction-diffusion biomes** — self-organized vegetation patterns;
  visually unmistakable, cheap on GPU, reacts to player actions.

…and keep **F3 CA caves → SDF patches** as the 3D-editing companion to Approach C,
with **F13 meshlet pipeline** as the performance backstop if we ever go full-B.

## 13. Generation pipeline v2 (agreed 2026-12-18) — from "noise pad" to landscape

The shipped world is procedural but reads as a flat pad with a bump: ±2 m
amplitude, uniform character, no hydrology, two-material moisture split, baked
vertex albedo. §7 named the gap ("the difference between noise terrain and
landscape terrain is simulation"); this section orders the work into five
milestones, each shippable and headless-verifiable. Player interaction and
sculpting stay parked until generation is done.

- **M1 — Macro relief.** Ranges, plateaus, plains with a real amplitude
  hierarchy: ridged multifractal crests (Musgrave fractal-terrain lineage)
  masked by a slow orogeny fBm (`maskPower` confines ranges to patches),
  smooth-abs/soft-cliff terraces for mesas, plains left at low amplitude so
  contrast does the storytelling. Plains ±2–4 m, foothills 10–30 m, ranges
  60–120 m. Stays analytic and C¹ so streaming halos, normals and the player
  are untouched. The static analytic hill is retired: procedural features
  replace it.
- **M2 — Hydrology.** Startup pass on a coarse grid (4 m over 1024×640 =
  256×160): priority-flood depression filling + D8 flow accumulation
  (O'Callaghan & Band 1984) → drainage tree ranked by accumulation. Carve
  smooth U/V cross-sections along stream paths (depth/width ∝ accumulation),
  sediment lobes at mouths; water as quads ribbons along channels plus lake
  surfaces in filled basins. Stored as a delta grid over the analytic macro
  (`height = macro + carveDelta`), deterministic, sub-second; chunks,
  streaming and the player never notice.
- **M3 — Erosion pass.** Thermal talus on the same grid for scree and softened
  crests; a light hydraulic particle pass (Nagashima-style machine erosion, or
  the three methods in dandrino/terrain-erosion-3-ways) only where M2's
  carving looks synthetic. Canyons fall out here: arid biome + high flow =
  deep incised meanders, sold by strata banding in rock albedo. GPU erosion
  (Jako & Balazs, CESCG 2011) is the escape hatch if a CPU bake gets slow.
- **M4 — Biomes 2.0.** Temperature + moisture from elevation lapse rate,
  distance-to-water and a slow continentality fBm; Whittaker-style zones:
  desert, grassland, temperate forest, taiga, alpine/snowcap; beach sand near
  water, rock on steep slopes (already there). The biome map becomes the mask
  that drives scatter and albedo.
- **M5 — Surface detail.** Splat textures per material (tiled detail albedo
  blended by the same weights — fixes "colored land" at close range), then
  scatter: Poisson-disk / blue-noise placement (Cook 1986; Bridson 2007 for
  speed) masked by biome + slope: instanced trees (low-poly or cross-billboards
  at distance), grass tufts, rocks, desert props, streamed per chunk near the
  camera with the same revision machinery.

Ordering rationale: M1→M2 change *where* everything else goes; M3 tunes;
M4 classifies; M5 dresses. M5's scatter reuses M4's masks, so nothing is
thrown away.

**Status:** M1 landed 2026-12-18 (commit after this section); M2 next.

## 14. Infinite world (agreed 2026-12-18) — the border is gone

The finite 1024 x 640 pad survived two milestones only because the chunk
streamer needed somewhere to stream *to*. With the heightfield, biomes and
splat rules all being analytic functions of absolute (x, z) under one seed,
the extent was the only thing making the world finite. Removing it:

- **Chunk grid unbounded.** `ChunkedTerrain` keeps a `(cx, cz) -> id` map and
  a stable-id chunk vector; each frame it get-or-creates chunks in a
  rectangle around the camera (1.5x the unload radius, so frustum-visible
  chunks always exist) and sweeps built chunks beyond it. Relevance, LOD
  hysteresis, lazy builds and frustum culling are unchanged — they were
  already position-based.
- **No world edge.** The deep pad skirt existed only so the finite slab read
  as a slab in the void; every border now carries the shallow LOD-seam skirt.
- **SplatMap analytic.** The baked grid was pad-sized; `dominant()`/`albedo()`
  now evaluate the placement weights per query from the same noise, keeping
  gameplay placement queries (`materialAt`-style) exact anywhere.
- **No clamp.** The player walk clamp tied to the pad is deleted; there is
  nowhere to be clamped *to*.

Determinism is the invariant that makes this safe: every field the world uses
is a seeded integer-hash function of absolute coordinates, so "where you go"
builds the same place on every run and every platform. The cost of unbounded
is only float precision at extreme coordinates (millimetre-scale at 10 km),
well outside any demo range.
