# DIRT PAD DEMO — STATE NOTE (update as you go)

## Project
- Root: /home/fredt/Documents/Unsloth Studio/Projects/Procedural-Game-e9beaad2/sandbox
- Goal: Minecraft-alpha-style demo: 100x55m DIRT PAD, hill in middle, smooth interpolated
  terrain (Catmull-Rom bicubic + smooth-min composition), Vulkan C++ cross-platform-ready.
- System: Linux From Scratch r12.3, NVIDIA RTX 4070 (driver 620.85.02), X11 DISPLAY=:0.0,
  XAUTHORITY=/home/fredt/.Xauthority (MUST pass this env when running the binary!).
- Vulkan headers 1.4.363, libvulkan.so.1.4.365. Vulkan-Hpp is the NEW modular version
  (vulkan.hpp + vulkan_handles/structs/funcs/enums/raii.hpp). GLFW 3.5.1, GLM present, glslc present.

## BUILD STATUS: ✅ COMPILES CLEAN
- `cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo && cmake --build build -j$(nproc)`
- Binary: build/dirt_pad_demo. Shaders compile to SPIR-V, EMBEDDED via cmake/spv_to_header.cmake.

## RUN STATUS: ❌ BLOCKED at glfwCreateWindowSurface
- App starts, prints pad/mesh stats (100x55m pad, 23551 verts, 45240 tris), GLFW window
  creation SUCCEEDS, then vkCreateXcbSurfaceKHR fails (GLFW returns FALSE, no error string).
- Instance created OK with VK_KHR_surface + VK_KHR_xcb_surface (printed via debug).
- libX11-xcb.so.1 EXISTS at /usr/lib (LFS: libs in /usr/lib, NOT /usr/lib/x86_64-linux-gnu).
- Hypotheses remaining: (a) loader WSI xcb surface issue, (b) GLFW connection/handle problem,
  (c) missing symbol in loader. NEXT: python ctypes probe calling vkCreateXcbSurfaceKHR directly
  (XOpenDisplay+XGetXCBConnection+XCreateSimpleWindow) to get the raw VkResult, and/or check
  `grep xcb /usr/lib/libvulkan.so.1` strings / symbol presence.
- Workaround if xcb WSI is broken on this box: try VK_KHR_xlib_surface path? GLFW forces xcb
  on X11... OR raw-Xlib window test. OR check if user session is Wayland (WAYLAND_DISPLAY empty
  in tool env; no Xorg/gnome-shell processes visible from tool env — may be containerized view).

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
- demo::HeightField (capital F), ctor (const TerrainConfig&).
- demo::TerrainMesh: default-ctor + `void build(const HeightField&, const TerrainConfig&)`;
  vertices()/indices() accessors. MeshVertex = {glm::vec3 position; normal; color;} (36 bytes).
- demo::TerrainConfig: padLengthM (X=100), padWidthM (Z=55), gridSpacingM=0.5, hillCenterX/Z,
  hillRadiusM, hillHeightM, hillNoiseAmpM, hillSharpness, terraceStrength, terraceSpacingM,
  microNoiseAmpM, microNoiseScale, padFlatnessRadiusM, edgeFadeM, skirtDepthM, skirtDarkening,
  skyColor/sunDir/sunColor/hemiSky/hemiGround/fogDensity, windowWidth/Height/Title, enableMSAA,
  walkSpeedMPS, flySpeedMPS, lookSensitivity, move keys, nested Camera{eyeHeightM,...}.
- demo::Camera(cfg, hf): `update(float dt, const InputState&)` — DT FIRST. viewProjection(aspect), position().
- demo::PlatformWindow(cfg): input(), shouldClose(), pollEvents(), getFramebufferSize(w,h), handle().
  Starts with GLFW_CURSOR_DISABLED; click re-locks; Esc releases (handled internally).
- demo::InputState: moveForward/Back/Left/Right, up/down, toggleFly, mouseDX/DY, clearAccumulated().
- demo::VulkanContext: init(PlatformWindow&, const TerrainConfig&, const TerrainMesh&),
  drawFrame(const SceneUBO&). SceneUBO in scene.h: viewProj, cameraPos, sunDir, sunColor,
  hemiSky, hemiGround, fog(=sky color rgb + density).
- main.cpp: builds heightfield→mesh→camera→vulkan; loop: pollEvents, dt=glfwGetTime clamp 0.05,
  camera.update(dt, window.input()), fill SceneUBO, drawFrame, swapBuffers... (check current code).
- Shaders: shaders/terrain.vert/.frag — GLSL, embedded as terrain_vert_spv.h/terrain_frag_spv.h
  (symbols terrain_vert_spv, terrain_frag_spv, _LEN). MSAA 4x default (cfg.enableMSAA).
- RenderPass: color B8G8R8A8Unorm (or surface format) + D32Sfloat depth, clear color = gamma(skyColor)
  (pow 1/2.2 applied in drawFrame since swapchain is UNORM).

## CONTROLS (implemented): WASD move, mouse look (click to grab), Space/Ctrl or Shift down?,
  F toggle walk/fly, Esc release mouse. Walk mode sticks to heightfield at eye height 1.62m.

## DEBUG LEFT IN CODE (remove later):
- vulkan_context.cpp createInstanceAndSurface: printf of instance extensions.
- vulkan_context.cpp glfwCreateWindowSurface: glfwGetError message (keep — good error handling).

## NEXT STEPS
1. Fix glfwCreateWindowSurface failure (ctypes probe for VkResult; check loader symbols;
   consider Xlib-surface route or Wayland if session is actually Wayland).
2. Run, screenshot via computer tool, iterate on look (hill smoothness, dirt colors).
3. Remove debug printfs. Consider git init + commit.
4. Later: README already written; terrain generation is NEXT MILESTONE per user trajectory.
