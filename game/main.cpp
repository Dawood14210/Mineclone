// Cubestead - M0 entry point.
//
// Opens a window titled "Cubestead", flies a free camera around a debug
// grid + cube, and shows an FPS counter. Chunk/world rendering arrives in M1;
// this file's job for now is to prove the engine layer and the two-command
// build (cmake -B build && cmake --build build) work end to end.
//
// Controls: mouse look, W/A/S/D move, Space/E up, Q down, Left Shift boost,
// Esc (or the window close button) quits.

#include <algorithm>

#include <raylib.h>

#include "fps_counter.hpp"
#include "free_camera.hpp"
#include "vec3.hpp"
#include "window.hpp"

namespace {

using cubestead::engine::FreeCamera;
using cubestead::engine::FreeCameraInput;
using cubestead::engine::FpsCounter;
using cubestead::engine::Vec3;
using cubestead::engine::Window;
using cubestead::engine::WindowConfig;

constexpr float kMouseSensitivity = 0.15f;  // degrees per pixel of mouse movement
constexpr float kMaxDeltaSeconds = 0.1f;    // ignore huge hitches (e.g. dragging)
// A sky-blue clear colour and a warm orange debug cube, as literal RGBA.
constexpr Color kSkyColor{102, 191, 255, 255};
constexpr Color kCubeColor{235, 120, 40, 255};
constexpr Color kTextColor{245, 245, 245, 255};

// Converts our platform-independent camera to raylib's Camera3D.
// target = position + forward (raylib cameras look at their target).
[[nodiscard]] Camera3D to_raylib_camera(const FreeCamera& camera) {
    Camera3D result{};
    const Vec3 pos = camera.position();
    const Vec3 fwd = camera.forward();
    result.position = Vector3{pos.x, pos.y, pos.z};
    result.target = Vector3{pos.x + fwd.x, pos.y + fwd.y, pos.z + fwd.z};
    result.up = Vector3{0.0f, 1.0f, 0.0f};
    result.fovy = camera.fov_degrees();
    result.projection = CAMERA_PERSPECTIVE;
    return result;
}

[[nodiscard]] FreeCameraInput read_input() {
    FreeCameraInput input{};
    input.forward = IsKeyDown(KEY_W);
    input.back = IsKeyDown(KEY_S);
    input.left = IsKeyDown(KEY_A);
    input.right = IsKeyDown(KEY_D);
    input.up = IsKeyDown(KEY_SPACE) || IsKeyDown(KEY_E);
    input.down = IsKeyDown(KEY_Q);
    input.sprint = IsKeyDown(KEY_LEFT_SHIFT);
    return input;
}

}  // namespace

int main() {
    WindowConfig config{};
    config.width = 1280;
    config.height = 720;
    config.title = "Cubestead";
    config.target_fps = 60;
    config.capture_cursor = true;
    Window window(config);

    FreeCamera camera(Vec3{0.0f, 2.0f, 6.0f}, /*yaw=*/0.0f, /*pitch=*/-10.0f);
    FpsCounter fps;

    while (!window.should_close()) {
        const float delta = std::min(GetFrameTime(), kMaxDeltaSeconds);

        const Vector2 mouse = GetMouseDelta();
        camera.add_rotation(mouse.x * kMouseSensitivity,
                            -mouse.y * kMouseSensitivity);
        camera.update(read_input(), delta);
        fps.add_frame(delta);

        window.begin_frame(kSkyColor);
        BeginMode3D(to_raylib_camera(camera));
        DrawGrid(20, 1.0f);
        DrawCube(Vector3{0.0f, 0.5f, 0.0f}, 1.0f, 1.0f, 1.0f, kCubeColor);
        EndMode3D();

        DrawText(fps.format().c_str(), 12, 12, 20, kTextColor);
        DrawText("Cubestead (M0) - WASD move, Space/E up, Q down, Shift boost, "
                 "Esc quit",
                 12, window.height() - 28, 16, kTextColor);
        window.end_frame();
    }
    return 0;
}  // ~Window() closes the raylib window here (RAII).
