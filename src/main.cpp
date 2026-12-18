//
// Dirt Pad Demo — Minecraft-alpha-era scope, modern rendering:
// a flat dirt pad the size of a football field with one smooth hill in the
// middle, rendered as a single interpolated heightfield mesh (Vulkan).
//
// Scope on purpose: no player entity, no inventory — the terrain itself:
// seed-driven generation, biome/material placement, mesh, shader, camera.
//
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#include <glm/glm.hpp>

#include "engine/camera.h"
#include "engine/platform_window.h"
#include "engine/scene.h"
#include "engine/vulkan_context.h"
#include "terrain/heightfield.h"
#include "terrain/material.h"
#include "terrain/splatmap.h"
#include "terrain/terrain_config.h"
#include "terrain/terrain_mesh.h"

int main() {
    try {
        demo::TerrainConfig cfg;

        demo::PlatformWindow window(cfg);
        demo::HeightField    heightfield(cfg);
        demo::TerrainMesh    mesh;
        mesh.build(heightfield, cfg);
        demo::SplatMap       splat;
        splat.build(heightfield, cfg, mesh.nx(), mesh.nz(), mesh.x0(), mesh.z0(),
                    mesh.spacing());
        mesh.applyAlbedo(splat);
        demo::Camera         camera(cfg, heightfield);
        if (const char* pose = std::getenv("DEMO_CAM")) {
            // "x z yawDeg pitchDeg [alt]": eye at terrain + alt (default 35)
            // in fly mode, for headless screenshot verification (STATE_NOTE).
            float x, z, yawDeg, pitchDeg, alt = 35.0f;
            if (std::sscanf(pose, "%f %f %f %f %f", &x, &z, &yawDeg, &pitchDeg, &alt) >= 4)
                camera.debugSetPose({x, heightfield.height(x, z) + alt, z},
                                    yawDeg * float(M_PI) / 180.0f,
                                    pitchDeg * float(M_PI) / 180.0f);
        }
        demo::VulkanContext  vulkan;

        std::printf("pad          : %.0f x %.0f m\n", cfg.padLengthM, cfg.padWidthM);
        std::printf("grid spacing : %.2f m\n", cfg.gridSpacingM);
        std::printf("mesh         : %zu vertices, %zu triangles (incl. skirt)\n",
                    mesh.vertices().size(), mesh.indices().size() / 3);
        {
            const auto& dom = splat.dominant();
            const double total = static_cast<double>(dom.size());
            auto pct = [&](uint8_t slot) {
                return 100.0 * static_cast<double>(std::count_if(
                           dom.begin(), dom.end(),
                           [slot](uint8_t m) { return m == slot; })) / total;
            };
            std::printf("materials    : %.1f%% rock, %.1f%% sand, %.1f%% grass, "
                        "%.1f%% dirt (rockSlope=%.2f)\n",
                        pct(demo::MAT_ROCK), pct(demo::MAT_SAND),
                        pct(demo::MAT_GRASS), pct(demo::MAT_DIRT), cfg.rockSlope);
        }
        std::printf("controls     : W A S D move | mouse look | Space/Ctrl up-down | "
                    "F walk/fly | click to grab mouse | Esc release\n");
        vulkan.init(window, cfg, mesh);

        double lastTime = glfwGetTime();
        while (!window.shouldClose()) {
            window.pollEvents();

            const double now = glfwGetTime();
            const double dt  = std::min(now - lastTime, 0.05); // clamp hitches
            lastTime = now;
            camera.update(dt, window.input());
            // Consume-then-clear: mouse deltas and key edges are per-frame.
            // Without this the callback accumulator grows forever and the
            // camera keeps spinning off the last delta (no resistance).
            window.clearAccumulatedInput();

            demo::SceneUBO scene{};
            int w = 0, h = 0;
            window.getFramebufferSize(w, h);
            const float aspect = (w > 0 && h > 0) ? static_cast<float>(w) / static_cast<float>(h) : 16.0f / 9.0f;

            scene.viewProj  = camera.viewProjection(aspect);
            scene.cameraPos = glm::vec4(camera.position(), 0.0f);
            scene.sunDir    = glm::vec4(cfg.sunDir, 0.0f);
            scene.sunColor  = glm::vec4(cfg.sunColor, 1.0f);
            scene.hemiSky   = glm::vec4(cfg.hemiSky, 1.0f);
            scene.hemiGround = glm::vec4(cfg.hemiGround, 1.0f);
            scene.fog       = glm::vec4(cfg.skyColor, cfg.fogDensity);

            vulkan.drawFrame(scene);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "fatal: %s\n", e.what());
        return 1;
    }
    return 0;
}
