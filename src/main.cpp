//
// Dirt Pad Demo — Minecraft-alpha-era scope, modern rendering:
// a procedural dirt world with one smooth hill in the middle, rendered as a
// chunked, per-chunk-LOD heightfield mesh grid (Vulkan).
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
#include "engine/player.h"
#include "engine/platform_window.h"
#include "engine/scene.h"
#include "engine/vulkan_context.h"
#include "terrain/heightfield.h"
#include "terrain/material.h"
#include "terrain/splatmap.h"
#include "terrain/terrain_config.h"
#include "terrain/chunked_terrain.h"

int main() {
    try {
        demo::TerrainConfig cfg;

        demo::PlatformWindow window(cfg);
        demo::HeightField    heightfield(cfg);
        demo::SplatMap       splat;
        splat.build(heightfield, cfg,
                    static_cast<int>(std::lround(cfg.padLengthM / cfg.gridSpacingM)) + 1,
                    static_cast<int>(std::lround(cfg.padWidthM  / cfg.gridSpacingM)) + 1,
                    -cfg.padLengthM * 0.5f, -cfg.padWidthM * 0.5f, cfg.gridSpacingM);
        demo::ChunkedTerrain chunks;
        demo::Player         player(cfg, heightfield);
        demo::Camera         camera(cfg);
        float camYawRad = 0.0f, camPitchRad = 0.0f;
        if (const char* pose = std::getenv("DEMO_CAM")) {
            // "x z yawDeg pitchDeg [alt]": eye at terrain + alt (default 35)
            // in fly mode, for headless screenshot verification (STATE_NOTE).
            float x, z, yawDeg, pitchDeg, alt = 35.0f;
            if (std::sscanf(pose, "%f %f %f %f %f", &x, &z, &yawDeg, &pitchDeg, &alt) >= 4) {
                camYawRad   = yawDeg * float(M_PI) / 180.0f;
                camPitchRad = pitchDeg * float(M_PI) / 180.0f;
                // alt at or near eye height => walk mode (feet on the ground);
                // anything higher => fly, for aerial verification shots.
                player.debugSetEye({x, heightfield.height(x, z) + alt, z},
                                   camYawRad, camPitchRad,
                                   alt > cfg.player.eyeHeightM + 0.5f);
            }
        }
        float turnRate = 0.0f;
        if (const char* tr = std::getenv("DEMO_TURN"))
            // "degPerSec": sweep the heading, for exercising stream eviction
            // (chunks leave the frustum beyond the unload radius) headlessly.
            turnRate = std::strtof(tr, nullptr) * float(M_PI) / 180.0f;
        bool holdF = false, holdB = false, holdL = false, holdR = false,
             holdU = false, holdD = false;
        if (const char* hold = std::getenv("DEMO_HOLD")) {
            // "w,space,shift": keys held down, for headless walk/jump
            // verification (STATE_NOTE). Comma-padded so "s" never matches
            // inside "space".
            const std::string padded = "," + std::string(hold) + ",";
            const auto has = [&](const char* tok) {
                return padded.find("," + std::string(tok) + ",") != std::string::npos;
            };
            holdF = has("w"); holdB = has("s"); holdL = has("a"); holdR = has("d");
            holdU = has("space"); holdD = has("shift");
        }
        demo::VulkanContext  vulkan;

        std::printf("pad          : %.0f x %.0f m\n", cfg.padLengthM, cfg.padWidthM);
        std::printf("grid spacing : %.2f m\n", cfg.gridSpacingM);
        std::printf("chunking     : %.0f m chunks (%d x %d), LOD spacing %.2f m x2^k at %.0f/%.0f/%.0f m, unload %.0f m\n",
                    cfg.chunkSizeM,
                    static_cast<int>(std::ceil(cfg.padLengthM / cfg.chunkSizeM)),
                    static_cast<int>(std::ceil(cfg.padWidthM  / cfg.chunkSizeM)),
                    cfg.gridSpacingM, cfg.lodDistanceM[0], cfg.lodDistanceM[1],
                    cfg.lodDistanceM[2], cfg.streamUnloadDistM);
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
        std::printf("controls     : W A S D move | Shift run | Space jump | mouse look | "
                    "F walk/fly | in fly: Space/Ctrl up-down | click to grab mouse | Esc release\n");
        vulkan.init(window, cfg);

        const bool demoStats = std::getenv("DEMO_STATS") != nullptr;
        // Stats print period in frames (default 120): shorten it to watch
        // fast events like the jump arc headlessly (STATE_NOTE).
        int statsEvery = 120;
        if (const char* se = std::getenv("DEMO_STATS_EVERY"))
            statsEvery = std::max(1, std::atoi(se));
        // "x0 z0 yawDeg pitchDeg alt speedMPerS": straight-line fly-through
        // for headless streaming verification (STATE_NOTE).
        bool panActive = false;
        float panX = 0, panZ = 0, panYaw = 0, panPitch = 0, panAlt = 0, panSpeed = 0;
        if (const char* pan = std::getenv("DEMO_PAN")) {
            float x, z, yawDeg, pitchDeg, alt, speed;
            if (std::sscanf(pan, "%f %f %f %f %f %f", &x, &z, &yawDeg, &pitchDeg, &alt, &speed) == 6) {
                panActive = true;
                panX = x; panZ = z; panAlt = alt;
                panYaw   = yawDeg * float(M_PI) / 180.0f;
                panPitch = pitchDeg * float(M_PI) / 180.0f;
                panSpeed = speed;
            }
        }
        double panT0 = -1.0;
        int    frameNo = 0;
        double lastTime = glfwGetTime();
        while (!window.shouldClose()) {
            window.pollEvents();

            const double now = glfwGetTime();
            const double dt  = std::min(now - lastTime, 0.05); // clamp hitches
            lastTime = now;
            ++frameNo;
            demo::InputState in = window.input();
            if (holdF) in.moveForward  = true;
            if (holdB) in.moveBackward = true;
            if (holdL) in.moveLeft     = true;
            if (holdR) in.moveRight    = true;
            if (holdU) in.up           = true;
            if (holdD) in.down         = true;
            player.update(dt, in);
            camera.setPose(player.eye(), player.yaw(), player.pitch());
            // Consume-then-clear: mouse deltas and key edges are per-frame.
            // Without this the callback accumulator grows forever and the
            // camera keeps spinning off the last delta (no resistance).
            window.clearAccumulatedInput();

            demo::SceneUBO scene{};
            int w = 0, h = 0;
            window.getFramebufferSize(w, h);
            const float aspect = (w > 0 && h > 0) ? static_cast<float>(w) / static_cast<float>(h) : 16.0f / 9.0f;

            if (panActive) {
                if (panT0 < 0) panT0 = now;
                const float t = float(now - panT0);
                player.debugSetEye(
                    {panX + std::sin(panYaw) * panSpeed * t,
                     heightfield.height(panX, panZ) + panAlt,
                     panZ - std::cos(panYaw) * panSpeed * t},
                    panYaw, panPitch, true);
            }
            if (turnRate != 0.0f) {
                camYawRad += turnRate * dt;
                player.debugSetEye(player.eye(), camYawRad,
                                   panActive ? panPitch : camPitchRad, true);
            }

            const glm::mat4 pj = camera.projectionMatrix(aspect);
            const glm::mat4 vp = camera.viewProjection(aspect);
            chunks.update(heightfield, splat, cfg, camera.position(), vp,
                          pj[0][0], pj[1][1]);
            vulkan.syncChunks(chunks.drawList(), chunks.released());

            if (demoStats && (frameNo % statsEvery) == 0) {
                const auto& st = chunks.stats();
                std::printf("stats[%5d]  : chunks %d built %d vis %d culled %d rebuilt %d evicted %d | "
                            "lod 0/1/2/3 = %d/%d/%d/%d | drawn %zu verts %zu idx | "
                            "pl (%.0f, %.0f) y %.2f %s\n",
                            frameNo, st.chunks, st.built, st.visible, st.culled, st.rebuilt,
                            st.evicted,
                            st.lodCount[0], st.lodCount[1], st.lodCount[2],
                            st.lodCount[3], st.drawnVertices, st.drawnIndices,
                            player.pos().x, player.pos().z, player.pos().y,
                            player.fly() ? "fly" : (player.grounded() ? "ground" : "air"));
            }

            scene.viewProj  = vp;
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
