# DIRT PAD DEMO — STATE NOTE (update as you go)

## Project
- Root: /home/fredt/Documents/Unsloth Studio/Projects/Procedural-Game-e9beaad2/sandbox
- Git: https://github.com/fredjt/procedural-game (PUBLIC, branch main).
  Identity fredjt <trent@tanchin.org>. Creds: `gh auth login` keyring on DESKTOP-R15
  (the old gho_ tokens in /home/fredt/.git-credentials are DEAD — do not use them).
- Goal: Minecraft-alpha-style demo grown into a smooth-interpolated procedural game.
  Composition + procedural generation (design doc Approach A: fBm + domain warp,
  seed-driven) + biome/material placement + chunking/LOD streaming are done;
  next up is the sculpt/delta layer (player-made terrain edits).
- System: Linux From Scratch r12.3, NVIDIA RTX 4070 (driver 620.85.02), X11 DISPLAY=:0.0,
  XAUTHORITY=/home/fredt/.Xauthority. Vulkan headers 1.4.363, libvulkan.so.1.4.365,
  Vulkan-Hpp modular (vulkan.hpp + handles/structs/funcs/enums/raii), GLFW 3.5.1, GLM, glslc.

## BUILD STATUS: ✅ COMPILES CLEAN
- `cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo && cmake --build build -j$(nproc)`
- Binary: build/dirt_pad_demo. Shaders compile to SPIR-V, EMBEDDED via cmake/spv_to_header.cmake.

## RUN STATUS: ✅ RUNS (real display :0.0 AND headless Xvfb)
- The old "BLOCKED at glfwCreateWindowSurface" is GONE: it was a tool-shell env problem;
  the app creates its xcb surface fine in a normal session. If it ever returns: check
  DISPLAY / XAUTHORITY / libX11-xcb presence first.
- For agent/verification work run it HEADLESS so it never steals focus:
    Xvfb :99 -screen 0 1600x900x24 &
    DISPLAY=:99 ./build/dirt_pad_demo &
    DISPLAY=:99 import -window "Dirt Pad - Smooth Terrain Demo (Vulkan)" out.png
  Kill with `pkill -x dirt_pad_demo` (NEVER `pkill -f dirt_pad_demo`: it matches the
  invoking shell's own command line and kills the shell).
- Determinism: same seed + same camera => byte-identical screenshots. That is what the
  MSAA and generation A/B tests rely on.

## MSAA: ✅ DONE AND VERIFIED
- Impl (src/engine/vulkan_context.cpp): createMsaaResources (4x color image+view),
  render pass color+depth at msaaSamples_, color finalLayout = TRANSFER_SRC_OPTIMAL when
  msaa>1 (else PRESENT_SRC), vkCmdResolveImage msaa->swapchain + PRESENT_SRC barrier,
  framebuffers pick msaaColorView_ vs swapchain view, cfg.enableMSAA = true.
- Verified on Xvfb :99, hill silhouette vs sky: MSAA on => 380/700 silhouette columns carry
  sky<->dirt blend pixels; off => 13/700 (hard stair-step jaggies). Captures
  /tmp/ab99_on.png, /tmp/ab99_off.png; 5x crops in unsloth-tmp/edge_{on,off}.png.
- Known oddity: one early capture on :0.0 (ab_on.png, 330 bytes) came out all-sky. Judged a
  stale-capture artifact (same build renders fine everywhere else). If a blank-sky frame
  shows up on :0.0, suspect capture timing first, not the resolve path.

## MILESTONE: procedural generation (design doc §3/§9 A, pseudocode §10 A1)
- [x] seed-driven fBm + domain-warp component (2026-12-17): heightfield.cpp
  fbm()/ridgedFbm()/generatedComponent(), cfg generation{enabled,seed,wavelengthM,
  amplitudeM,octaves,lacunarity,gain,warpM,ridgeMix} (replaces old undulation).
  Verified on Xvfb :99: same seed => byte-identical captures (md5 match),
  seed 777 => different world, enabled=false => flat-pad baseline.
  Captures: unsloth-tmp/gen_{a,b,off}.png (a=seed 1337 on, b=777, off=disabled).
- [ ] ridgeMix is plumbed but defaults to 0 (smooth hills); try 0.5-1.0 for crests
- [ ] after that: chunk manager/streaming when the world outgrows one pad
- Later, per design doc + user: erosion (E) as generation brain; the big
  land/biome/materials pass (user deferred materials: rock-in-sand must be separate
  materials/items, not just paint); delta/sculpt layer; approach C (SDF edits) endgame.

## MILESTONE: materials pass 1 (dirt + rock proof) — DONE 2026-12-18
- material.h: slots MAT_DIRT / MAT_ROCK / MAT_SAND / MAT_GRASS — discrete entities,
  item identity comes later (user rule: rock is its own item, not paint on sand).
- SplatMap (splatmap.h/.cpp), built on the mesh grid: dominant() = discrete
  placement truth (one slot per texel, what gameplay queries); albedo()/albedoAt()
  = baked linear albedo (per-material base * noise variation * slope darkening,
  blended across rockSlope +/- rockBlend).
- TerrainConfig: SurfaceMaterial dirt / rock + rockSlope (0.12) / rockBlend (0.05).
- TerrainMesh::applyAlbedo(): vertex color = baked albedo (x skirtDark on skirt).
- Verified headless on Xvfb: rock grey on steep slopes, dirt brown on the pad,
  smooth boundary band; 7.6% rock at defaults (unsloth-tmp/mat3.png, mat_zoom.png).
- DRIVER QUIRK (cost an hour, bisected): a descriptor set mixing a UBO write and a
  combined-image-sampler write makes this NVIDIA driver hand the pipeline a ZEROED
  UBO -> terrain vanishes, only the clear color shows. Hardcoded clip-space drew
  fine; a sunColor probe read 0; single-binding layout worked. DECISION: no splat
  texture — albedo baked into vertex color (splat texels were 1:1 with vertices
  anyway, so the 0.5 m grid loses nothing). Revisit texture splatting in the
  chunking pass (separate descriptor set or push descriptors; re-test here first).

## KEY Vulkan-Hpp 1.4.363 API FACTS (hard-won; keep!):
- Typesafe conversion ON by default; handle ctors from C type are EXPLICIT: use `vk::SurfaceKHR(raw)`,
  and `static_cast<VkInstance>(instance)` for GLFW. Null checks: `static_cast<VkT>(h) == VK_NULL_HANDLE`
  or isNull() overload exists for most (NOT Device — use static_cast).
- Handle `= {}` assignment is AMBIGUOUS → use `h = vk::Type(VK_NULL_HANDLE);`
- Exceptions ON by default; most create* return ResultValueType<T>::type == T directly assignable.
  BUT createGraphicsPipeline returns ResultValue<Pipeline> (no implicit conv) → use the
  Result overload: device_.createGraphicsPipelines(cache, 1, &gp, nullptr, &pipeline_).
- **API CHANGE in these headers**: dynamic state moved OUT of VkPipelineViewportStateCreateInfo into
  new VkPipelineDynamicStateCreateInfo chained via **VkGraphicsPipelineCreateInfo.pDynamicState** member!
  Use: vk::PipelineDynamicStateCreateInfo dynState{}; dynState.dynamicStateCount=2;
  dynState.pDynamicStates=states.data(); gp.pDynamicState=&dynState;
- DescriptorSetLayoutBinding member is **stageFlags** (not stageMask).
- Result enums: eSuboptimalKHR (NOT eErrorSuboptimal), eErrorOutOfDateKHR, eSuccess, eTimeout.
- vk::PresentInfoKHR (NOT PresentInfo). FenceCreateFlagBits::eSignaled (American z).
- CommandBuffer::bindDescriptorSets(bindPoint, layout, firstSet, setCount, setsPtr, dynOffsetCount, dynOffsetsPtr)
  — 7 args, trailing 2 REQUIRED (pass 0, nullptr).
- Flags fields are Flags<E> wrappers: single-enum assign OK, E|E OK, (flags & E) OK, == OK.
- ClearValue: vk::ClearColorValue(r,g,b,a) ctor + clears[i].setColor(...) / .setDepthStencil(dsv).
- mapMemory(mem, 0, size) 3-arg works (returns void*).
- getSwapchainImagesKHR returns std::vector<Image, ImageAllocator> — use `auto` + range-for, don't copy.
- allocateCommandBuffers/allocateDescriptorSets: use Result overloads with (infoPtr, rawPtr) to keep
  plain std::vector<vk::X> members.
- vk::createInstance(ici) works; vk::Instance ctor from VkInstance implicit; operator VkInstance explicit.
- Fences: create with eSignaled flag; waitForFences(1,&f,VK_TRUE,u64max) returns Result.
- Empty subpass dependencies used (semaphores+fences only) — deliberate, keep.

## KEY PROJECT API FACTS:
- demo::HeightField (capital F), ctor (const TerrainConfig&). height(x,z), normal(x,z,out).
  Static: valueNoise(x,z,seed) — quintic-interpolated lattice, C2, integer hash => platform-stable.
  height() = hillComponent + generatedComponent (fBm + domain warp, cfg_.generation).
- demo::TerrainMesh: default-ctor + `void build(const HeightField&, const TerrainConfig&)`;
  vertices()/indices() accessors + nx()/nz()/x0()/z0()/spacing() grid info and
  applyAlbedo(const SplatMap&). MeshVertex = {position, normal, color} (36 bytes);
  color = baked material albedo (x skirtDark on the skirt).
- demo::SplatMap: build(hf, cfg, nx, nz, x0, z0, spacing); dominant() (uint8 slots),
  albedo() (RGBA8), materialAt(x,z), albedoAt(x,z). Slots in material.h.
- demo::TerrainConfig: padLengthM (X=100), padWidthM (Z=55), gridSpacingM=0.5,
  hill{center,radiusM,heightM}, generation{enabled,seed,wavelengthM,amplitudeM,octaves,
  lacunarity,gain,warpM,ridgeMix}, dirt{baseColor,variation,...}, skirtDepthM/skirtDarkening,
  skyColor/sunDir/sunColor/hemiSky/hemiGround/fogDensity, windowWidth/Height/Title,
  enableMSAA, walkSpeed/flySpeed/lookSensitivity/move keys, nested Camera{eyeHeightM,...}.
- demo::Camera(cfg, hf): `update(float dt, const InputState&)` — DT FIRST. viewProjection(aspect), position().
- demo::PlatformWindow(cfg): input(), shouldClose(), pollEvents(), getFramebufferSize(w,h), handle().
  Starts with GLFW_CURSOR_DISABLED; click re-locks; Esc releases (handled internally).
- demo::InputState: moveForward/Back/Left/Right, up/down, toggleFly, mouseDX/DY, clearAccumulated().
- demo::VulkanContext: init(PlatformWindow&, const TerrainConfig&, const TerrainMesh&),
  drawFrame(const SceneUBO&). SceneUBO in scene.h: viewProj, cameraPos, sunDir, sunColor,
  hemiSky, hemiGround, fog(=sky color rgb + density).
- main.cpp: builds heightfield→mesh→camera→vulkan; loop: pollEvents, dt=glfwGetTime clamp 0.05,
  camera.update(dt, window.input()), fill SceneUBO, drawFrame, swapBuffers.
- Shaders: shaders/terrain.vert/.frag — GLSL, embedded as terrain_vert_spv.h/terrain_frag_spv.h
  (symbols terrain_vert_spv, terrain_frag_spv, _LEN).
- RenderPass: color B8G8R8A8Unorm (or surface format) + D32Sfloat depth, clear color = gamma(skyColor)
  (pow 1/2.2 applied in drawFrame since swapchain is UNORM).

## CONTROLS (implemented): WASD walk (Shift run), mouse look (click to grab),
  Space jump (walk) / rise (fly), Shift down (fly), F toggle walk/fly,
  Esc release mouse. Walk is physical: gravity, jump, step/slope gates (see
  PLAYER ENTITY below); camera is a pure view riding the player's eye.

## BIOMES & WORLD SCALE: ✅ DONE (2026-12-18)
- World grown 100x55 -> 240x160 m (user-approved expansion) so biome patches read at
  world scale. Grid 0.5 m => 157,601 verts / 310,400 tris incl. skirt, one draw call.
- SplatMap::build now blends FOUR materials per texel: rock from slope (rockSlope/rockBlend),
  sand where a slow moisture fBm (wavelength 90 m, seed = generation.seed + 21, 3 octaves)
  is dry (sandDry 0.35), grass where it is wet (grassWet 0.65), dirt in between (blend 0.06).
  Weights are smoothstep-blended for seam-free albedo; dominant() = argmax keeps discrete
  gameplay truth. Default-seed placement: 1.1% rock, 24.7% sand, 12.9% grass, 61.4% dirt.
- Color lessons: the hemi sky light is blue-dominant, so any blue in a green albedo renders
  TEAL under it — grass base is (0.085, 0.23, 0.045), deliberately blue-poor. Sand darkened
  to (0.40, 0.33, 0.21) or it washes out to white under sun + sky.
- fogDensity rescaled 0.0075 -> 0.0035 for the bigger world (old value ate ~half of everything
  past 100 m and hid the biomes in haze).
- Verification: aerial DEMO_CAM captures show distinct sand/grass/dirt/rock patches;
  determinism re-checked — two identical-pose runs give byte-identical PNGs (md5 match).
- No xdotool and no apt in this container, so headless camera moves go through the DEMO_CAM
  env hook, not XTest synthetic input.

## CHUNKING & LOD: ✅ DONE (2026-12-18)
- `terrain_mesh.*` renamed to `chunked_terrain.*`; the single mega-mesh is gone.
  The 240x160 pad is an 8x5 grid of 32 m chunks; each chunk samples the analytic
  HeightField at gridSpacingM << lod (0.5 / 1 / 2 / 4 m) with LOD rings at
  40 / 90 / 180 m and a hysteresis band so borders don't flip-flop.
- Stitching: same-LOD neighbours sample the border identically (no crack exists);
  every interior border carries an unconditional 2.5 m downward skirt. A skirt
  gated on neighbour state read at build time went stale the moment a neighbour
  changed lod, flashing seams while moving. World-border chunks keep the deep
  25 m pad skirt so the finite world still reads as a slab.
- Streaming: chunks build lazily when relevant (frustum with 1.25 margin, or
  inside the pre-build ring), evict beyond 512 m. Culling is a Gribb-Hartmann
  sphere/plane test with margin 1.0 on the draw list: a margin-0 point test on
  the chunk centre culled chunks whose 32 m surface still covered the screen —
  the holes and in/out flashing while moving. Vulkan side keeps one buffer pair
  per chunk, re-uploads on `revision` change, and frees retired buffers three
  frames later: drawFrame(F) waits frame F-2's fence at record time, i.e. after
  syncChunks, so a +2 retire could free a buffer an in-flight draw still reads.
- Measured (after the cull fix): ground-level view draws 27,790 verts /
  145,440 idx vs 157,601 / 310,400 for the old mega-mesh (-53%); a straight-down
  aerial sees most of the pad, so it saves less: 49,171 / 257,088 (-17%). The
  earlier -88% aerial figure was an artifact of under-culling (7 of 40 drawn).
- Verified: in-chunk low eye (the pose that flashed) renders continuous ground;
  8-10 m/s pan frames clean; rebuilt-per-frame stays 0-1 once warm (no LOD
  oscillation); two runs byte-identical screenshots. A/B against the pre-fix
  build shows the aerial haze and central ring are pre-existing terrain/fog
  character, and the stray mis-culled sliver floating in the void is gone.
  Env hook `DEMO_STATS=1` prints streaming stats every 120 frames (chunks /
  built / vis / culled / rebuilt, LOD histogram, drawn verts/idx).
- Splat albedo is still CPU vertex color baked per chunk build, exactly as before;
  splat *textures* remain future work and now have a natural home (per-chunk UVs).

## DEBUG LEFT IN CODE (remove later):
- vulkan_context.cpp createInstanceAndSurface: printf of instance extensions.
- vulkan_context.cpp glfwCreateWindowSurface: glfwGetError message (keep — good error handling).
- main.cpp env hooks, all verification-only and all now driving the PLAYER
  (single source of truth for pose), gated by their env var:
  - DEMO_CAM="x z yawDeg pitchDeg [alt]": place the eye; alt at ~eye height
    => walk mode (feet on ground), higher => fly. Headless screenshots.
  - DEMO_PAN="x0 z0 yawDeg pitchDeg alt speedMPerS": straight-line fly-through
    for headless streaming/flash verification.
  - DEMO_TURN="degPerSec": sweep heading to exercise stream eviction.
  - DEMO_HOLD="w,s,a,d,space,shift": keys held down, for headless walk/jump
    physics verification (comma-padded match so "s" never hits "space").
  - DEMO_STATS=1 (period DEMO_STATS_EVERY frames, default 120): chunk + player
    state printf. Remove or gate all of these before shipping input work.

## NEXT STEPS
1. Remove the debug printf of instance extensions.
2. M2 hydrology: depression filling + D8 flow accumulation on a coarse grid ->
   carved channels, lakes and water ribbons as a delta grid over the analytic
   macro (design doc §13). Then M3 erosion, M4 biomes 2.0, M5 splat+scatter.
3. Splat textures per chunk (re-test the DRIVER QUIRK above with chunk-sized
   uploads) is part of M5.
   Sculpt/delta layer (player-made terrain edits) PARKED until generation is
   done (user decision 2026-12-18); chunk `revision` + deferred GPU free make
   it a clean fit when it returns (bump revisions, no other plumbing changes).
4. Shell gotchas when verifying: keep the whole Xvfb session inside one command (it dies
   with the shell otherwise), and never end a `sed && cmake && ...` chain with `&` (the
   whole chain backgrounds and the demo races the rebuild) — use `;` to isolate. Same
   trap costs the app PID: `cd dir && ./app & log &` sets $! to the SUBSHELL, so
   `kill $!` orphans the real app and its window poisons later captures — put the
   launch on its own `;`-separated statement. Stale demo instances pin VRAM
   (ErrorOutOfDeviceMemory on the next run): start with `pkill -x dirt_pad_demo`.
   The demo's stdout is fully buffered when redirected, so startup printfs only
   appear after exit or via `stdbuf -oL`.

## PLAYER ENTITY & CONTROLS: ✅ DONE (2026-12-18)
- `src/engine/player.{h,cpp}`: body = feet pos + velocity + grounded + fly.
  Walk: gravity, Space jump (edge-triggered), per-axis grounded steps that
  snap onto rises <= stepUpM, slide along walls/too-steep ground
  (> maxSlopeDeg via heightfield normal), step off cliffs (> stepDownM);
  Shift runs; walk stays on the pad (+3 m margin). Fly (F): free move, min
  clearance 0.5 m over terrain. Pad clamp doubles as the world wall.
- `camera.{h,cpp}` slimmed to a pure view (eye + yaw/pitch + matrices,
  `setPose`); main feeds it from `player.eye()` each frame. Config: the old
  camera eye/walk/fly/sensitivity knobs moved into a `player` struct; camera
  keeps fov/near/far only.
- Verification: headless walk climbs the hill (y 0.58 -> 7.05 over z 24 -> -1,
  grounded throughout); jump arc observed (air y 1.40 -> land 0.58) with
  DEMO_STATS_EVERY=10; eye-level capture (DEMO_CAM alt 1.62) frames the
  horizon at face height; DEMO_PAN sweep still rebuilds/evicts cleanly,
  0 device errors. Gotcha hit and fixed: glm vec3 is [x,y,z], so the
  grounded-step axis loop must step {0, 2} — stepping {0, 1} moved nothing.

## WORLD SCALE & STREAM SMOOTHING: ✅ DONE (2026-12-18)
- User report: "map too small? I'm not seeing any chunking" + a ~0.5 s stutter
  while moving/panning. Both real, both fixed here.
- Why chunking was invisible: on the 240x160 pad every chunk sat inside the
  pre-build ring (~270 m) and well inside the 512 m unload radius, so all 40
  chunks were always built and never evicted — the streamer had nothing to do.
  Pad grown to 1024x640 (32x20 chunks): ring and unload radius now fit inside
  the world, so chunks build lazily ahead of travel and evict behind it.
- The stutter: every LOD flip re-uploaded the chunk by destroying and
  recreating a VkBuffer + VkDeviceMemory pair (createMappedBuffer always
  allocated). Replaced with a grow-only, three-slot mapped ring per chunk:
  a rebuild is one memcpy into slot `revision % 3`. Three slots outlive the
  in-flight window (drawFrame(F) waits F-2's fence at record, so at sync(F)
  the other readers of slot F%3 are draw F-3, complete, and draw F, unrecorded).
  Plus a per-frame build budget (maxChunkBuildsPerFrame = 8, nearest first) so
  area-in loads and LOD flips never burst inside one frame.
- Eviction thrash found while verifying: in a 1 km world the frustum reaches
  past the 512 m unload radius, and evicting was unconditional — visible far
  chunks rebuild-evict-rebuild forever (8 rebuilds/frame sustained). Eviction
  now requires !relevant; evicted chunks are only dropped out of view.
- New env hook DEMO_TURN="degPerSec" (yaw sweep) to exercise eviction
  headlessly; DEMO_STATS gained an `evicted` per-frame count.
- Measured: walk pan rebuilt 0-1/frame once warm, slow frames only at startup;
  turn sweep evicts <=5/frame and rebuilds on re-entry (built 224->321 across
  the sweep); across-world view builds 259 chunks, 227 at LOD3; ground/aerial
  captures and a mid-sweep capture continuous (no holes, no torn chunks);
  two identical-pose runs byte-identical PNGs.

## MACRO RELIEF (generation pipeline M1): ✅ DONE (2026-12-18)
- Design doc §13 now holds the agreed pipeline: M1 macro relief -> M2
  hydrology -> M3 erosion -> M4 biomes 2.0 -> M5 splat textures + scatter.
  Player interaction/sculpting parked until generation is done (user call).
- The static analytic hill is RETIRED (`Hill` struct + `hillComponent` gone).
  New `Macro` config block in `HeightField::macroComponent`: mountain ranges =
  orogeny mask (slow fbm -> smoothstep(0.25,0.8) floor -> pow(maskPower))
  times ridged multifractal crests (warpM meander, sharpness pow on [0,1]);
  plateaus = patch mask times a soft-cliff terrace (smoothstep band) of a slow
  field. Both non-negative: ranges and mesas rise out of the plains, never
  dig into them. Everything analytic and C1, so streaming, normals and the
  player needed no changes.
- Tuning log (standalone hstat grid stats over the whole world, 4 m grid):
  first try (maskPower 2.0, plateau 42 m @ top 0.55) gave mean 22.4 m with
  only 8% plains - mountain skirts and the plateau swell blanket everything.
  Fixed with the smoothstep mask floor, a plateau patch mask, ridgeWavelength
  150, heightM 85, sharpness 1.4, plateauEdge 0.16: max 99.8 m, >50 m 8.5%,
  >20 m 33.7%, <3 m 36.8%, slope >45 deg 6.4% (max 68 deg = mesa cliffs).
  Material split moved with it: rock 24.1% (was 0.1%), sand 17.7, grass 6.7,
  dirt 51.5 - steep slopes finally trigger the rock rule.
- Fog retuned 0.0035 -> 0.0012: the density was tuned for a +-2 m pad; at
  100 m mountains every range 300-500 m out turned to fog soup.
- DEMO_CAM semantics re-confirmed the hard way: alt is terrain-relative
  (eye = height(x,z) + alt) and NEGATIVE pitch looks DOWN (positive = up).
  Two captures went at sky/void before this was noticed; yaw 0 from the south
  range faces the off-world void.
- Verified: hstat numeric stats above; aerial `tmpdiag/m1_wide3.png` (ridge
  silhouette, rock/dirt/grass zoning); ground `tmpdiag/m1_ground.png` (sand
  plains -> grass foothill -> rock range: the M1 look); walk regression
  `tmpdiag/walk_a/b.png` (t=8 s grounded on the plain with the view advanced;
  the t=3 s frame is mid-stream warmup, ignore).
- Next: M2 hydrology - priority-flood depression filling + D8 flow
  accumulation on a coarse grid, carved channel/lake delta over the macro,
  water as ribbon quads + lake surfaces.

## INFINITE WORLD: ✅ DONE (2026-12-18)
- The world border is gone. The chunk grid is unbounded: `ChunkedTerrain::update`
  get-or-creates chunks in a rectangle around the camera (reach = 1.5x the
  unload radius, so the frustum never sees a hole) and sweeps built chunks
  beyond reach+2, so walking, turning and teleporting never leave stale meshes
  or GPU buffers behind. Chunk ids are stable (counter + (cx,cz) key map), so
  the Vulkan side's id-keyed buffer pairs keep working unchanged.
- The deep 25 m world-edge skirt is deleted with the border: every chunk
  border now carries the same 2.5 m LOD-seam skirt, unconditionally.
- `SplatMap` is no longer a baked pad-sized grid: `dominant()` / `albedo()`
  evaluate the slope+moisture placement rules analytically at any world point,
  same seeded integer-hash noise, so material placement is as unbounded (and
  as deterministic) as the heightfield. `padLengthM`/`padWidthM`/`skirtDepthM`
  config knobs deleted; the player's pad clamp deleted with them.
- Verified: (500, 0) — the old world edge — shows continuous terrain in every
  direction, no slab edge or void; (4000, -3000), 5 km outside the old pad,
  renders a full landscape and two identical-pose runs are byte-identical
  PNGs (md5 match); 20 s walk at spawn shows steady streaming (built ~590,
  rebuilt 0 in steady state, player crosses the old border line un-clamped).
- Next: M2 hydrology - priority-flood depression filling + D8 flow
  accumulation on a coarse grid, carved channel/lake delta over the macro,
  water as ribbon quads + lake surfaces.
