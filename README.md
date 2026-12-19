# Dirt Pad Demo

A deliberately tiny, *Minecraft-alpha-era*-scoped demo with modern rendering:
an infinite procedural world - mountain ranges, mesas and plains from
seeded fields - rendered with **Vulkan** as a grid of chunked, per-chunk-LOD
heightfield meshes that stream in wherever you walk.

The focus is the terrain's **physical makeup / geometry** (generation,
composition, smoothing, shading) so it can be tweaked quickly. Ground is
seed-driven fBm; surface materials (rock / sand / grass / dirt) are placed by
slope and moisture rules. No player entity and no inventory yet — the terrain
*is* the demo for now.

## Build

Requires: CMake >= 3.18, a C++20 compiler, `glslc` (ShaderCompilers), Vulkan
SDK headers/loader, GLFW 3.4+, GLM.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j
./build/dirt_pad_demo
```

(`glslc` ships with Vulkan SDK / `glslang-tools`. SPIR-V is compiled at build
time and embedded into the binary via `cmake/spv_to_header.cmake`, so the
executable is self-contained — this matters for the Android/iOS port later.)

## Controls

| Input        | Action                                  |
|--------------|-----------------------------------------|
| Mouse        | Look (click window to grab the pointer) |
| W / A / S / D| Walk, relative to facing                |
| Shift        | Run on foot; descend in fly mode        |
| Space        | Jump on foot; rise in fly mode          |
| F            | Toggle walk (ground-constrained) / fly  |
| Esc          | Release pointer                          |

Walking is physical: gravity, jump, step-up/step-down snapping onto the
surface, and slope-gated movement that slides along ground too steep to
climb (`player.maxSlopeDeg`, `player.stepUpM`). The camera is a pure view
that rides the player's eye; the player owns body state and physics.

Default mode is **walk**: the camera sits at face height (~1.7 m above the
terrain) and slides along the surface — including up and over the slopes —
exactly like a Minecraft spectator. Fly mode is for inspecting the mesh.

## Where the terrain "composition" lives

| File | Role |
|------|------|
| `src/terrain/terrain_config.h`   | All knobs: sampling, grid resolution, macro relief, noise, colors, lighting, camera |
| `src/terrain/heightfield.*`      | `Heightfield` — the composited elevation function: macro relief (ridged ranges + plateau terraces) + domain-warped noise, all analytically differentiable |
| `src/terrain/chunked_terrain.*`  | Chunked mesh builder: the world cut into 32 m chunks streamed around the camera, each sampling the analytic heightfield at its own LOD (0.5-4 m spacing) with hysteresis, lazy builds, eviction, frustum culling and crack-free LOD skirts |
| `shaders/terrain.vert/.frag`     | Directional sun + hemisphere ambient + slope-based shading, linear-space lighting, gamma-encoded output, exponential-squared height fog into the sky color |

The world is unbounded: there is no pad extent, no world edge. Chunks are
get-or-created in a rectangle around the camera and swept away beyond it, so
the terrain loads wherever you walk and teleports leave nothing stale. Every
frame picks a LOD per
chunk by distance (with hysteresis so borders don't flip-flop), builds new
chunks lazily under a per-frame build budget, evicts far ones, frustum-culls,
and re-uploads only changed chunks to the GPU (a rebuild is a memcpy into a
three-slot mapped ring, never a new VkBuffer). A typical view draws ~60-80k
vertices instead of the ~2.6M of the single mega-mesh this replaces; see the
roadmap below.

### Tweaking

Edit `TerrainConfig` and rebuild, e.g.:

- `macro.heightM`, `macro.maskWavelengthM`, `macro.ridgeWavelengthM`,
  `macro.sharpness`, `macro.maskPower`, `macro.warpM` — the mountain ranges
  (ridged crests confined by an orogeny mask); `macro.plateauHeightM`,
  `macro.plateauWavelengthM`, `macro.plateauTop`, `macro.plateauEdge` — the
  mesa terraces; `macro.enabled = false` for the old flat pad
- `generation.seed`, `generation.amplitudeM`, `generation.wavelengthM`,
  `generation.octaves`, `generation.warpM`, `generation.ridgeMix` — the
  procedural ground: seed-driven domain-warped fBm (ridgeMix blends toward
  ridged crests). Same seed => same world, everywhere
- `rockSlope`, `rockBlend` — where rock takes over (slope = 1 - normalY) and
  how wide the visual blend band is
- `biomes.moistureWavelengthM`, `biomes.sandDry`, `biomes.grassWet`,
  `biomes.blend` — moisture-driven biomes: a slow seeded fBm makes dry pockets
  sandy, wet pockets grassy, in between dirt
- `dirt.*` / `rock.*` / `sand.*` / `grass.*` — per-material albedo knobs.
  Materials are separate entities: `SplatMap::dominant()` keeps the discrete
  placement truth for gameplay, `albedo()` the blended look — both evaluated
  analytically at any (x, z), there is no baked grid
- `gridSpacingM` — mesh density; the world itself has no extent
- `maxChunkBuildsPerFrame` — streaming build budget (nearest first)
- `sunDir`, `sunColor`, `hemiSky`, `hemiGround`, `fogDensity`, `skyColor`
- `player.eyeHeightM`, `player.walkSpeedMps`, `player.runSpeedMps`,
  `player.jumpSpeedMps`, `player.gravityMps2`, `player.stepUpM`,
  `player.stepDownM`, `player.maxSlopeDeg`, `player.flySpeedMps`,
  `player.mouseSensitivity` — the body: eye height, speeds, jump feel and
  the walk gates (step sizes, max climbable slope)

The mesh is regenerated on every run, so iteration is instant.

## Architecture notes

- **C++20, cross-platform by design.** Platform code is isolated in
  `PlatformWindow` (GLFW now; the same seam becomes an Android `Surface`/
  iOS `CAMetalLayer`-backed surface later — everything above it is pure C++).
  The CMake build is portable; Android/iOS toolchains are the remaining
  wiring work.
- **Vulkan** (Vulkan-Hpp, exceptions-enabled convenience overloads): one
  graphics queue, swapchain with optional 4x MSAA, one render pass
  (color+depth), a single descriptor set per frame in flight holding a 160-byte
  uniform buffer, one pipeline, fences+semaphores, in-flight frame parallelism
  of 2, and full swapchain recreation on resize.
- **Smoothness** is the point: the heightfield is analytic (no voxel steps),
  normals are computed analytically from the same function the mesh samples,
  and MSAA + gamma-correct shading hide the remaining discretization.

## Roadmap (agreed direction)

1. This demo: procedural macro relief (ranges, plateaus, plains), walk/fly
   camera. **done** — pipeline M1 of design doc §13
2. Terrain generation: value/simplex noise layers -> `Heightfield` sources.
3. Chunked meshing + LOD + streaming, replacing the single mega-mesh.
   **done** — per-chunk LOD rings (40/90/180 m), skirt-stitched seams,
   lazy GPU upload + deferred free, frustum culling.
4. Surface composition beyond dirt: **done for blending** — slope + moisture
   biome rules (rock/sand/grass/dirt) with smooth albedo transitions;
   splat *textures* are still future.
5. Player entity + controls: **done** — body state (feet/velocity/grounded),
   gravity, jump, step + slope-gated walking with slide, fly mode; the camera
   is a pure view riding the player's eye. Mobile ports (Android first —
   Vulkan is native there) remain.
