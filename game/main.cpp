// Cubestead - M4 entry point.
//
// Opens a window titled "Cubestead" with a walkable player in a seeded,
// streamed voxel world (M2): chunks generate/mesh on worker threads around
// the player and upload on the main thread, out-of-radius chunks unload,
// and only frustum-visible chunks draw. The player (0.6 x 1.8 x 0.6 box)
// walks, sprints, and jumps with gravity and AABB collision against the
// voxel grid — including across chunk borders — integrated at a fixed
// 60 Hz step independent of render framerate. Terrain is a FastNoiseLite
// heightmap textured with the runtime placeholder atlas (real art in P1).
// Blocks can be broken and placed (M4): edits mutate the World on the
// main thread and invalidate the affected chunk meshes (centre chunk
// plus border neighbours) for worker remeshing.
//
// Controls: mouse look, WASD walk, Space jump, Left Shift sprint,
// Left Click break / Right Click place (within 6 blocks; the targeted
// block is wireframe-highlighted and the crosshair marks screen centre),
// 1-9 or mouse wheel picks the block to place from the 9-slot hotbar,
// Esc (or the window close button) quits. (The M0-M2 free-fly camera is
// retired for now; creative flight is a P2 feature.)

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include <raylib.h>

#include "block.hpp"
#include "chunk.hpp"
#include "chunk_streamer.hpp"
#include "editing.hpp"
#include "hotbar.hpp"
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
using cubestead::game::Hotbar;
using cubestead::game::BlockEditResult;
using cubestead::game::affected_chunks;
using cubestead::game::block_name;
using cubestead::game::break_block;
using cubestead::game::kHotbarSlotCount;
using cubestead::game::place_block;
using cubestead::game::raycast_from_eye;
using cubestead::engine::RaycastHit;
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
    Hotbar hotbar;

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

        // Block targeting + editing (M4): DDA raycast from the eye, up to
        // kEditReach blocks. Wheel/number keys pick the block to place;
        // left click breaks the targeted block, right click places the
        // selected one against its face. Successful edits invalidate the
        // edited chunk (plus border neighbours) so the streamer remeshes
        // them on workers; the old mesh stays visible until replaced.
        const RaycastHit target =
            raycast_from_eye(streamer.world(), player.eye_position(),
                             player.forward());
        const float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) {
            hotbar.select_relative(static_cast<int>(wheel));
        }
        for (int slot = 0; slot < static_cast<int>(kHotbarSlotCount); ++slot) {
            if (IsKeyPressed(KEY_ONE + slot)) {
                hotbar.select(static_cast<std::size_t>(slot));
            }
        }
        if (target.hit) {
            BlockEditResult edit;
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                edit = break_block(streamer.world(), target);
            } else if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
                edit = place_block(streamer.world(), target,
                                   hotbar.selected_block(), player);
            }
            if (edit.changed) {
                for (const ChunkCoord coord :
                     affected_chunks(edit.block_x, edit.block_z)) {
                    streamer.invalidate_chunk(coord);
                }
            }
        }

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
        if (target.hit) {
            DrawCubeWires(Vector3{static_cast<float>(target.block_x) + 0.5f,
                                  static_cast<float>(target.block_y) + 0.5f,
                                  static_cast<float>(target.block_z) + 0.5f},
                          1.002f, 1.002f, 1.002f, Color{25, 25, 25, 255});
        }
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
        // Crosshair: two bars at screen centre, shadowed for contrast.
        {
            const int cx = window.width() / 2;
            const int cy = window.height() / 2;
            const Color shadow{0, 0, 0, 120};
            DrawRectangle(cx - 7, cy - 1, 16, 3, shadow);
            DrawRectangle(cx - 1, cy - 7, 3, 16, shadow);
            DrawRectangle(cx - 8, cy - 2, 16, 3, kTextColor);
            DrawRectangle(cx - 2, cy - 8, 3, 16, kTextColor);
        }

        // Hotbar: 9 slots along the bottom centre; the selected slot is
        // outlined white and its block name shown just above.
        {
            constexpr int kSlotSize = 48;
            constexpr int kSlotGap = 4;
            const int total_width =
                static_cast<int>(kHotbarSlotCount) * (kSlotSize + kSlotGap) -
                kSlotGap;
            const int hotbar_x = (window.width() - total_width) / 2;
            const int hotbar_y = window.height() - 36 - kSlotSize;
            const char* selected_name = block_name(hotbar.selected_block());
            const int name_width = MeasureText(selected_name, 16);
            DrawText(selected_name, (window.width() - name_width) / 2,
                     hotbar_y - 22, 16, kTextColor);
            for (std::size_t i = 0; i < kHotbarSlotCount; ++i) {
                const int slot_x =
                    hotbar_x + static_cast<int>(i) * (kSlotSize + kSlotGap);
                const bool selected = i == hotbar.selected_index();
                DrawRectangle(slot_x, hotbar_y, kSlotSize, kSlotSize,
                              Color{0, 0, 0, 90});
                DrawRectangleLinesEx(
                    Rectangle{static_cast<float>(slot_x),
                              static_cast<float>(hotbar_y),
                              static_cast<float>(kSlotSize),
                              static_cast<float>(kSlotSize)},
                    selected ? 3.0f : 1.0f,
                    selected ? Color{255, 255, 255, 255}
                             : Color{170, 170, 170, 255});
                char slot_label[24];
                std::snprintf(slot_label, sizeof(slot_label), "%zu %s", i + 1,
                              block_name(hotbar.block_at(i)));
                const int label_width = MeasureText(slot_label, 10);
                DrawText(slot_label, slot_x + (kSlotSize - label_width) / 2,
                         hotbar_y + kSlotSize / 2 - 5, 10, kTextColor);
            }
        }

        DrawText("Cubestead (M4) - WASD walk, Space jump, Shift sprint, "
                 "LMB break, RMB place, 1-9/wheel block, Esc quit",
                 12, window.height() - 28, 16, kTextColor);
        window.end_frame();
    }
    return 0;
}  // ~ChunkStreamer, ~WorldRenderer, ~Window unload in that order (RAII).
