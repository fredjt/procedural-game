#pragma once
//
// Platform-agnostic per-frame input snapshot.
// PlatformWindow (GLFW today, native-activity/Metal later) fills this;
// everything above it (Camera, game logic) never touches windowing APIs.
//

namespace demo {

struct InputState {
    bool moveForward  = false;  // W
    bool moveBackward = false;  // S
    bool moveLeft     = false;  // A
    bool moveRight    = false;  // D
    bool up           = false;  // Space (fly mode)
    bool down         = false;  // Left/Right Shift (fly mode)

    float mouseDX = 0.0f;       // accumulated pointer delta since last frame
    float mouseDY = 0.0f;

    bool toggleFly = false;     // F key press edge (debug fly mode)
};

} // namespace demo
