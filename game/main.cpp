// Cubestead - M3 entry point.
//
// Opens a window titled "Cubestead" with a walkable player in a seeded,
// streamed voxel world (M2): chunks generate/mesh on worker threads around
// the player and upload on the main thread, out-of-radius chunks unload,
// and only frustum-visible chunks draw. The player (0.6 x 1.8 x 0.6 box)
// walks, sprints, and jumps with gravity and AABB collision against the
// voxel grid — including across chunk borders — integrated at a fixed
// 60 Hz step independent of render framerate. Terrain is a FastNoiseLite
// heightmap textured with the runtime placeholder atlas (real art in P1).
//
// Controls: mouse look, WASD walk, Space jump, Left Shift sprint,
// Esc (or the window close button) quits. (The M0-M2 free-fly camera is
// retired for now; creative flight is a P2 feature.)

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include <raylib.h>

#include "chunk.hpp"
#include "chunk_streamer.hpp"
#include "fps_counter.hpp"
#include "frustum.hpp"
#include "player.hpp"
#include "vec3.hpp"
#include "window.hpp"
#include "world_renderer.hpp"
#include "worldgen.hpp"

namespace {

using cubestead::engine::FpsCounter;
using cubestead::engine::Frustum;
using cubestead::engine::Vec3;
using cubestead::engine::Window;
using cubestead::engine::WindowConfig;
using cubestead::game::ChunkCoord;
using cubestead::game::ChunkStreamer;
using cubestead::game::Player;
using cubestead::game::PlayerInput;
using cubestead::game::WorldGenParams;
using cubestead::game::WorldGenerator;
using cubestead::game::WorldRenderer;

constexpr float kMouseSensitivity = 0.15f;  // degrees per pixel of mouse movement
constexpr float kMaxDeltaSeconds = 0.1f;    // ignore huge hitches (e.g. dragging)
constexpr int kMaxPhysicsStepsPerFrame = 5;  // drop backlog instead of spiralling
// A sky-blue clear colour and off-white HUD text, as literal RGBA.
constexpr Color kSkyColor{102, 191, 255, 255};
constexpr Color kTextColor{245, 245, 245, 255};

// Converts our platform-independent player look to raylib's Camera3D.
// target = eye + forward (raylib cameras look at their target).
[[nodiscard]] Camera3D to_raylib_camera(const Player& player) {
    Camera3D result{};
    const Vec3 eye = player.eye_position();
    const Vec3 fwd = player.forward();
    result.position = Vector3{eye.x, eye.y, eye.z};
    result.target = Vector3{eye.x + fwd.x, eye.y + fwd.y, eye.z + fwd.z};
    result.up = Vector3{0.0f, 1.0f, 0.0f};
    result.fovy = player.fov_degrees();
    result.projection = CAMERA_PERSPECTIVE;
    return result;
}

[[nodiscard]] PlayerInput read_input() {
    PlayerInput input{};
    input.forward = IsKeyDown(KEY_W);
    input.back = IsKeyDown(KEY_S);
    input.left = IsKeyDown(KEY_A);
    input.right = IsKeyDown(KEY_D);
    input.jump = IsKeyDown(KEY_SPACE);
    input.sprint = IsKeyDown(KEY_LEFT_SHIFT);
    return input;
}

[[nodiscard]] ChunkCoord focus_chunk(const Player& player) {
    const Vec3 pos = player.position();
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

    // Spawn standing on the terrain near the origin, looking north.
    const WorldGenerator preview(params);
    const float spawn_feet_y =
        static_cast<float>(preview.terrain_height(8, 8) + 1) + 0.5f;
    Player player(Vec3{8.5f, spawn_feet_y, 8.5f}, /*yaw=*/0.0f, /*pitch=*/-15.0f);
    FpsCounter fps;

    // Prime the spawn neighbourhood synchronously so the first physics
    // steps have ground underfoot instead of falling through unloaded
    // chunks. Streamer jobs for these coords later regenerate identical
    // block data (same seed) and supply the meshes.
    {
        const ChunkCoord spawn_focus = focus_chunk(player);
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                streamer.world().ensure_chunk(
                    ChunkCoord{spawn_focus.x + dx, spawn_focus.z + dz});
            }
        }
    }

    const std::size_t wanted_chunks =
        static_cast<std::size_t>((2 * streamer.render_radius() + 1) *
                                 (2 * streamer.render_radius() + 1));

    float physics_accumulator = 0.0f;

    while (!window.should_close()) {
        const float delta = std::min(GetFrameTime(), kMaxDeltaSeconds);

        const Vector2 mouse = GetMouseDelta();
        player.add_rotation(mouse.x * kMouseSensitivity,
                            -mouse.y * kMouseSensitivity);

        // Fixed-step physics: advance the simulation in 1/60 s steps
        // regardless of render framerate (capped per frame; excess time is
        // dropped rather than spiralling after a hitch).
        const PlayerInput input = read_input();
        physics_accumulator += delta;
        int steps = 0;
        while (physics_accumulator >= Player::kFixedStep &&
               steps < kMaxPhysicsStepsPerFrame) {
            player.step(Player::kFixedStep, input, streamer.world());
            physics_accumulator -= Player::kFixedStep;
            ++steps;
        }
        if (steps == kMaxPhysicsStepsPerFrame) {
            physics_accumulator = 0.0f;
        }
        fps.add_frame(delta);

        // Stream chunks around the player: submit missing work, free the
        // GPU meshes of evicted chunks, upload whatever workers finished.
        cubestead::game::StreamerUpdate streamed = streamer.update(focus_chunk(player));
        for (const ChunkCoord coord : streamed.unloaded) {
            renderer.remove_chunk(coord);
        }
        for (auto& harvested : streamed.ready) {
            renderer.upload_chunk(harvested.coord, std::move(harvested.mesh));
        }

        const float aspect = static_cast<float>(window.width()) /
                             static_cast<float>(window.height());
        const Frustum frustum = Frustum::from_camera(
            player.eye_position(), player.forward(), player.right(), player.up(),
            player.fov_degrees(), aspect, /*near_plane=*/0.1f, /*far_plane=*/220.0f);

        window.begin_frame(kSkyColor);
        BeginMode3D(to_raylib_camera(player));
        renderer.draw(frustum);
        EndMode3D();

        const Vec3 pos = player.position();
        const Vec3 vel = player.velocity();
        const float speed =
            std::sqrt(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
        char stats_text[160];
        std::snprintf(stats_text, sizeof(stats_text),
                      "Chunks %zu/%zu drawn %zu, faces %zu, loading %zu",
                      renderer.chunk_count(), wanted_chunks,
                      renderer.last_drawn_count(), renderer.total_faces(),
                      streamer.inflight_count());
        char player_text[160];
        std::snprintf(player_text, sizeof(player_text),
                      "Pos %.1f %.1f %.1f  %s  speed %.1f", pos.x, pos.y, pos.z,
                      player.on_ground() ? "grounded" : "airborne", speed);
        DrawText(fps.format().c_str(), 12, 12, 20, kTextColor);
        DrawText(stats_text, 12, 36, 16, kTextColor);
        DrawText(player_text, 12, 60, 16, kTextColor);
        DrawText("Cubestead (M3) - WASD walk, Space jump, Shift sprint, Esc quit",
                 12, window.height() - 28, 16, kTextColor);
        window.end_frame();
    }
    return 0;
}  // ~ChunkStreamer, ~WorldRenderer, ~Window unload in that order (RAII).
