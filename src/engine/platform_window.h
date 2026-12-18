#pragma once
//
// PlatformWindow — thin GLFW wrapper; the ONLY file that touches windowing.
//
// Cross-platform plan: on Android this class is replaced by a JNI/native
// activity backend creating a VkSurfaceKHR from ANativeWindow; on iOS by a
// CAMetalLayer + MoltenVK backend. The rest of the engine only ever sees
// pollEvents() / getFramebufferSize() / input().
//

#include <GLFW/glfw3.h>

#include "engine/input.h"

namespace demo {

struct TerrainConfig;

class PlatformWindow {
public:
    explicit PlatformWindow(const TerrainConfig& cfg);
    ~PlatformWindow();

    PlatformWindow(const PlatformWindow&) = delete;
    PlatformWindow& operator=(const PlatformWindow&) = delete;

    void pollEvents();
    bool shouldClose() const;
    void getFramebufferSize(int& width, int& height) const;

    GLFWwindow* handle() const { return window_; }

    const InputState& input() const { return input_; }
    void clearAccumulatedInput();  // call once the camera has consumed input_

    void requestPointerLock();
    void releasePointerLock();
    bool pointerLocked() const { return locked_; }

private:
    static void cursorPosCallback(GLFWwindow* window, double x, double y);
    static void keyCallback(GLFWwindow* window, int key, int scancode, int action, int mods);
    static void mouseButtonCallback(GLFWwindow* window, int button, int action, int mods);

    GLFWwindow* window_ = nullptr;
    InputState  input_;
    bool        locked_     = false;
    bool        hasCursor_  = false;   // first cursor event after lock seeds position
    double      lastCursorX_ = 0.0;
    double      lastCursorY_ = 0.0;
};

} // namespace demo
