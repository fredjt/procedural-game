#include "engine/platform_window.h"

#include "terrain/terrain_config.h"

#include <cstdio>
#include <stdexcept>

namespace demo {

PlatformWindow::PlatformWindow(const TerrainConfig& cfg) {
    if (!glfwInit()) {
        throw std::runtime_error("glfwInit failed");
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);  // Vulkan owns the GPU context
    window_ = glfwCreateWindow(cfg.windowWidth, cfg.windowHeight, cfg.windowTitle, nullptr, nullptr);
    if (!window_) {
        glfwTerminate();
        throw std::runtime_error("glfwCreateWindow failed");
    }

    glfwSetWindowUserPointer(window_, this);
    glfwSetCursorPosCallback(window_, &PlatformWindow::cursorPosCallback);
    glfwSetKeyCallback(window_, &PlatformWindow::keyCallback);
    glfwSetMouseButtonCallback(window_, &PlatformWindow::mouseButtonCallback);

    // Start with the pointer grabbed — it's a player camera, immediately playable.
    requestPointerLock();
}

PlatformWindow::~PlatformWindow() {
    if (window_) {
        glfwDestroyWindow(window_);
        window_ = nullptr;
    }
    glfwTerminate();
}

void PlatformWindow::pollEvents() {
    glfwPollEvents();

    // Held-key state is polled every frame (robust against focus changes).
    input_.moveForward  = glfwGetKey(window_, GLFW_KEY_W) == GLFW_PRESS;
    input_.moveBackward = glfwGetKey(window_, GLFW_KEY_S) == GLFW_PRESS;
    input_.moveLeft     = glfwGetKey(window_, GLFW_KEY_A) == GLFW_PRESS;
    input_.moveRight    = glfwGetKey(window_, GLFW_KEY_D) == GLFW_PRESS;
    input_.up           = glfwGetKey(window_, GLFW_KEY_SPACE) == GLFW_PRESS;
    input_.down         = glfwGetKey(window_, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                          glfwGetKey(window_, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
}

bool PlatformWindow::shouldClose() const {
    return glfwWindowShouldClose(window_) != 0;
}

void PlatformWindow::getFramebufferSize(int& width, int& height) const {
    glfwGetFramebufferSize(window_, &width, &height);
}

void PlatformWindow::clearAccumulatedInput() {
    input_.mouseDX = 0.0f;
    input_.mouseDY = 0.0f;
    input_.toggleFly = false;
}

void PlatformWindow::requestPointerLock() {
    locked_ = true;
    hasCursor_ = false;  // next cursor event seeds last position instead of jumping
    glfwSetInputMode(window_, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
}

void PlatformWindow::releasePointerLock() {
    locked_ = false;
    glfwSetInputMode(window_, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
}

// ---- GLFW callbacks (static; recover `this` from the window user pointer) ----

void PlatformWindow::cursorPosCallback(GLFWwindow* window, double x, double y) {
    auto* self = static_cast<PlatformWindow*>(glfwGetWindowUserPointer(window));
    if (!self->locked_) return;

    if (!self->hasCursor_) {
        self->hasCursor_ = true;
        self->lastCursorX_ = x;
        self->lastCursorY_ = y;
        return;
    }
    self->input_.mouseDX += static_cast<float>(x - self->lastCursorX_);
    self->input_.mouseDY += static_cast<float>(y - self->lastCursorY_);
    self->lastCursorX_ = x;
    self->lastCursorY_ = y;
}

void PlatformWindow::keyCallback(GLFWwindow* window, int key, int /*scancode*/, int action, int /*mods*/) {
    auto* self = static_cast<PlatformWindow*>(glfwGetWindowUserPointer(window));
    const bool pressed = (action == GLFW_PRESS);
    if (!pressed) return;

    if (key == GLFW_KEY_F) {
        self->input_.toggleFly = true;
    } else if (key == GLFW_KEY_ESCAPE && self->locked_) {
        self->releasePointerLock();
    }
}

void PlatformWindow::mouseButtonCallback(GLFWwindow* window, int button, int action, int /*mods*/) {
    auto* self = static_cast<PlatformWindow*>(glfwGetWindowUserPointer(window));
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && !self->locked_) {
        self->requestPointerLock();
    }
}

} // namespace demo
