// Cubestead - M1 entry point.
//
// Opens a window titled "Cubestead" and flies a free camera around the M1
// demo chunk: one 16 x 128 x 16 chunk of blocks drawn as a textured,
// face-culled mesh (stepped grass terrain, pond, dock, tree, hut). The
// texture is the procedural placeholder atlas generated at runtime; real
// art arrives in P1. Seeded terrain streaming replaces the demo chunk in M2.
//
// Controls: mouse look, W/A/S/D move, Space/E up, Q down, Left Shift boost,
// Esc (or the window close button) quits.

#include <algorithm>
#include <cstdio>

#include <raylib.h>

#include "chunk.hpp"
#include "chunk_renderer.hpp"
#include "fps_counter.hpp"
#include "free_camera.hpp"
#include "sample_chunk.hpp"
#include "vec3.hpp"
#include "window.hpp"

namespace {

using cubestead::engine::FreeCamera;
using cubestead::engine::FreeCameraInput;
using cubestead::engine::FpsCounter;
using cubestead::engine::Vec3;
using cubestead::engine::Window;
using cubestead::engine::WindowConfig;
using cubestead::game::Chunk;
using cubestead::game::ChunkRenderer;

constexpr float kMouseSensitivity = 0.15f;  // degrees per pixel of mouse movement
constexpr float kMaxDeltaSeconds = 0.1f;    // ignore huge hitches (e.g. dragging)
// A sky-blue clear colour and off-white HUD text, as literal RGBA.
constexpr Color kSkyColor{102, 191, 255, 255};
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

    // The world: one demo chunk at the origin, meshed and uploaded to the
    // GPU here on the main thread (RAII: unloaded when it goes out of scope).
    const Chunk demo_chunk = cubestead::game::make_demo_chunk();
    const ChunkRenderer chunk_renderer(demo_chunk);

    // Start south-east of and above the chunk, looking north-west at its
    // centre (yaw -45, pitched down ~23 degrees).
    FreeCamera camera(Vec3{27.0f, 77.0f, 27.0f}, /*yaw=*/-45.0f, /*pitch=*/-23.0f);
    FpsCounter fps;

    char stats_text[128];
    std::snprintf(stats_text, sizeof(stats_text),
                  "Chunk (0,0): %zu faces, %zu vertices, %zu sub-meshes",
                  chunk_renderer.face_count(), chunk_renderer.vertex_count(),
                  chunk_renderer.submesh_count());

    while (!window.should_close()) {
        const float delta = std::min(GetFrameTime(), kMaxDeltaSeconds);

        const Vector2 mouse = GetMouseDelta();
        camera.add_rotation(mouse.x * kMouseSensitivity,
                            -mouse.y * kMouseSensitivity);
        camera.update(read_input(), delta);
        fps.add_frame(delta);

        window.begin_frame(kSkyColor);
        BeginMode3D(to_raylib_camera(camera));
        chunk_renderer.draw();
        EndMode3D();

        DrawText(fps.format().c_str(), 12, 12, 20, kTextColor);
        DrawText(stats_text, 12, 36, 16, kTextColor);
        DrawText("Cubestead (M1) - WASD move, Space/E up, Q down, Shift boost, "
                 "Esc quit",
                 12, window.height() - 28, 16, kTextColor);
        window.end_frame();
    }
    return 0;
}  // ~ChunkRenderer() and ~Window() unload GPU resources here (RAII).
