#pragma once

// RAII wrapper around the raylib window.
//
// Constructing a Window calls InitWindow; destroying it calls CloseWindow, so
// the window/context can never leak even if main() returns early. Copying is
// disabled (two owners would double-close); moving transfers ownership.
//
// Only the main thread may use this class - raylib requires that for all of
// its graphics calls. This header is only compiled when the graphical app is
// built (CUBESTEAD_BUILD_APP=ON).

#include <raylib.h>

namespace cubestead::engine {

struct WindowConfig {
    int width = 1280;
    int height = 720;
    const char* title = "Cubestead";
    int target_fps = 60;             // 0 = uncapped (raylib default)
    bool capture_cursor = true;      // hide + lock the cursor (mouse look)
};

class Window {
public:
    explicit Window(const WindowConfig& config);
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    Window(Window&& other) noexcept;
    Window& operator=(Window&& other) noexcept;

    // True when the user asked to close (window X button, or Esc pressed -
    // that is raylib's documented WindowShouldClose behaviour in 6.0).
    [[nodiscard]] bool should_close() const;
    [[nodiscard]] bool is_open() const noexcept { return initialized_; }
    [[nodiscard]] int width() const noexcept { return config_.width; }
    [[nodiscard]] int height() const noexcept { return config_.height; }

    // Begin a frame and clear with `clear_color`.
    void begin_frame(Color clear_color);
    // End the frame (swap buffers, poll input - done by raylib's EndDrawing).
    void end_frame();

private:
    WindowConfig config_{};
    bool initialized_ = false;
};

}  // namespace cubestead::engine
