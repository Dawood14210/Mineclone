// Cubestead - M2 entry point.
//
// Opens a window titled "Cubestead" over a seeded, streamed voxel world:
// chunks generate and mesh on worker threads around the camera and upload
// to the GPU on the main thread as they finish; out-of-radius chunks are
// unloaded so memory stays bounded however far you fly. Only chunks inside
// the view frustum are drawn. Terrain is a FastNoiseLite heightmap (grass,
// dirt, stone, sand beaches, water below sea level 48), textured with the
// runtime-generated placeholder atlas (real art arrives in P1).
//
// Controls: mouse look, W/A/S/D move, Space/E up, Q down, Left Shift boost,
// Esc (or the window close button) quits. Fly north/south/east/west for a
// while: new terrain streams in at the edges instead of freezing the view.

#include <algorithm>
#include <cstdio>
#include <utility>

#include <raylib.h>

#include "chunk.hpp"
#include "chunk_streamer.hpp"
#include "fps_counter.hpp"
#include "free_camera.hpp"
#include "frustum.hpp"
#include "vec3.hpp"
#include "window.hpp"
#include "world_renderer.hpp"
#include "worldgen.hpp"

namespace {

using cubestead::engine::FreeCamera;
using cubestead::engine::FreeCameraInput;
using cubestead::engine::FpsCounter;
using cubestead::engine::Frustum;
using cubestead::engine::Vec3;
using cubestead::engine::Window;
using cubestead::engine::WindowConfig;
using cubestead::game::ChunkCoord;
using cubestead::game::ChunkStreamer;
using cubestead::game::WorldGenParams;
using cubestead::game::WorldGenerator;
using cubestead::game::WorldRenderer;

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

[[nodiscard]] ChunkCoord focus_chunk(const FreeCamera& camera) {
    const Vec3 pos = camera.position();
    return ChunkCoord{cubestead::game::world_to_chunk_coord(static_cast<int>(pos.x)),
                      cubestead::game::world_to_chunk_coord(static_cast<int>(pos.z))};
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

    // Declaration order matters for teardown (reverse destruction order):
    // the streamer/workers die first (pure CPU data), then the renderer
    // unloads GPU meshes while the window is still open, then the window.
    WorldRenderer renderer;

    WorldGenParams params{};  // seed 1337, sea level 48 (PRD defaults)
    ChunkStreamer streamer(params, /*render_radius_chunks=*/4);

    // Spawn above the origin, looking north over the incoming terrain.
    const WorldGenerator preview(params);
    const float spawn_y =
        static_cast<float>(preview.terrain_height(8, 8)) + 18.0f;
    FreeCamera camera(Vec3{8.0f, spawn_y, 30.0f}, /*yaw=*/0.0f, /*pitch=*/-28.0f);
    FpsCounter fps;

    const std::size_t wanted_chunks =
        static_cast<std::size_t>((2 * streamer.render_radius() + 1) *
                                 (2 * streamer.render_radius() + 1));

    while (!window.should_close()) {
        const float delta = std::min(GetFrameTime(), kMaxDeltaSeconds);

        const Vector2 mouse = GetMouseDelta();
        camera.add_rotation(mouse.x * kMouseSensitivity,
                            -mouse.y * kMouseSensitivity);
        camera.update(read_input(), delta);
        fps.add_frame(delta);

        // Stream chunks around the camera: submit missing work, free the
        // GPU meshes of evicted chunks, upload whatever workers finished.
        cubestead::game::StreamerUpdate streamed = streamer.update(focus_chunk(camera));
        for (const ChunkCoord coord : streamed.unloaded) {
            renderer.remove_chunk(coord);
        }
        for (auto& harvested : streamed.ready) {
            renderer.upload_chunk(harvested.coord, std::move(harvested.mesh));
        }

        const float aspect = static_cast<float>(window.width()) /
                             static_cast<float>(window.height());
        const Frustum frustum = Frustum::from_camera(
            camera.position(), camera.forward(), camera.right(), camera.up(),
            camera.fov_degrees(), aspect, /*near_plane=*/0.5f, /*far_plane=*/220.0f);

        window.begin_frame(kSkyColor);
        BeginMode3D(to_raylib_camera(camera));
        renderer.draw(frustum);
        EndMode3D();

        char stats_text[160];
        std::snprintf(stats_text, sizeof(stats_text),
                      "Chunks %zu/%zu drawn %zu, faces %zu, loading %zu",
                      renderer.chunk_count(), wanted_chunks,
                      renderer.last_drawn_count(), renderer.total_faces(),
                      streamer.inflight_count());
        DrawText(fps.format().c_str(), 12, 12, 20, kTextColor);
        DrawText(stats_text, 12, 36, 16, kTextColor);
        DrawText("Cubestead (M2) seed 1337 - WASD move, Space/E up, Q down, "
                 "Shift boost, Esc quit",
                 12, window.height() - 28, 16, kTextColor);
        window.end_frame();
    }
    return 0;
}  // ~ChunkStreamer, ~WorldRenderer, ~Window unload in that order (RAII).
