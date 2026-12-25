#include "window.hpp"

#include <utility>

namespace cubestead::engine {

Window::Window(const WindowConfig& config) : config_(config) {
    InitWindow(config_.width, config_.height, config_.title);
    initialized_ = true;
    if (config_.target_fps > 0) {
        SetTargetFPS(config_.target_fps);
    }
    if (config_.capture_cursor) {
        DisableCursor();
    }
}

Window::~Window() {
    if (initialized_) {
        CloseWindow();
    }
}

Window::Window(Window&& other) noexcept
    : config_(other.config_), initialized_(other.initialized_) {
    other.initialized_ = false;
}

Window& Window::operator=(Window&& other) noexcept {
    if (this != &other) {
        if (initialized_) {
            CloseWindow();
        }
        config_ = other.config_;
        initialized_ = other.initialized_;
        other.initialized_ = false;
    }
    return *this;
}

bool Window::should_close() const {
    return WindowShouldClose();
}

void Window::begin_frame(Color clear_color) {
    BeginDrawing();
    ClearBackground(clear_color);
}

void Window::end_frame() {
    EndDrawing();
}

}  // namespace cubestead::engine
