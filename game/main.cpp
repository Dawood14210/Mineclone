// Cubestead - M6 entry point.
//
// Opens a window titled "Cubestead". The game starts on a title menu over
// a live view of a seeded voxel world (chunks generate/mesh on worker
// threads around the player and upload on the main thread, out-of-radius
// chunks unload, and only frustum-visible chunks draw). The player
// (0.6 x 1.8 x 0.6 box) walks, sprints, and jumps with gravity and AABB
// collision against the voxel grid — including across chunk borders —
// integrated at a fixed 60 Hz step independent of render framerate; the
// rendered camera pose is interpolated between steps (see Player::render_pose).
// Terrain is a FastNoiseLite heightmap textured with the runtime
// placeholder atlas (real art in P1).
//
// Blocks can be broken and placed (M4): edits mutate the World on the
// main thread and invalidate the affected chunk meshes (centre chunk
// plus border neighbours) for worker remeshing.
//
// Persistence & menus (M5): Esc pauses (Resume / Save / Save & Title,
// plus render-distance, mouse-sensitivity, and FOV settings). Saving
// stores the seed, world name, player transform, hotbar selection,
// settings, and every edited chunk, so quitting and reloading restores
// edits and position exactly (see save.hpp). The title menu starts a new
// world from an entered name+seed, or continues the saved world.
//
// Polish (M6): trees and caves in the world generator, transparent
// water/glass/leaves drawn in a blended second pass, per-face shading
// plus ambient occlusion baked into vertex colours by the mesher, and
// procedural break/place/footstep sounds (see sfx.hpp).
//
// Controls: mouse look, WASD walk, Space jump, Left Shift sprint,
// Left Click break / Right Click place (within 6 blocks; the targeted
// block is wireframe-highlighted and the crosshair marks screen centre),
// 1-9 or mouse wheel picks the block to place from the 9-slot hotbar,
// E opens the inventory to assign any block to the selected slot,
// F toggles creative flight (Space up / Left Ctrl down while flying,
// Shift boosts). In water you sink slowly; hold Space to swim up.
// A day/night cycle (8 minutes) turns the sky and light tint; the
// phase is saved with the world and shown as a clock on the HUD.
// Esc pauses, Esc on the title menu (or the window
// close button) quits.
// (The M0-M2 free-fly camera is retired for now; creative flight is a
// P2 feature.)

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

#include <raylib.h>
#include <rlgl.h>

#include "block.hpp"
#include "chunk.hpp"
#include "clouds.hpp"
#include "ambient.hpp"
#include "atlas.hpp"
#include "mining.hpp"
#include "weather.hpp"
#include "mobs.hpp"
#include "particles.hpp"
#include "viewmodel.hpp"
#include "day_cycle.hpp"
#include "chunk_streamer.hpp"
#include "editing.hpp"
#include "fps_counter.hpp"
#include "frustum.hpp"
#include "hotbar.hpp"
#include "player.hpp"
#include "save.hpp"
#include "sfx.hpp"
#include "vec3.hpp"
#include "window.hpp"
#include "world_renderer.hpp"
#include "worldgen.hpp"

namespace {

using cubestead::engine::FpsCounter;
using cubestead::engine::Frustum;
using cubestead::engine::DayCycle;
using cubestead::engine::SkyColor;
using cubestead::engine::RaycastHit;
using cubestead::engine::Vec3;
using cubestead::engine::Window;
using cubestead::engine::WindowConfig;
using cubestead::game::BlockEditResult;
using cubestead::game::ChunkCoord;
using cubestead::game::ChunkStreamer;
using cubestead::game::GameSettings;
using cubestead::game::Hotbar;
using cubestead::game::BlockType;
using cubestead::game::default_hotbar_slots;
using cubestead::game::Player;
using cubestead::game::PlayerInput;
using cubestead::game::SaveData;
using cubestead::game::SoundBank;
using cubestead::game::WorldGenParams;
using cubestead::game::WorldGenerator;
using cubestead::game::WorldRenderer;
using cubestead::game::affected_chunks;
using cubestead::game::block_name;
using cubestead::game::break_block;
using cubestead::game::kHotbarSlotCount;
using cubestead::game::load_game;
using cubestead::game::place_block;
using cubestead::game::raycast_from_eye;
using cubestead::game::save_game;

constexpr float kMaxDeltaSeconds = 0.1f;  // ignore huge hitches (e.g. dragging)
constexpr int kMaxPhysicsStepsPerFrame = 5;  // drop backlog instead of spiralling
// Off-white HUD text, as literal RGBA. (The sky colour itself comes
// from the day/night cycle each frame.)
constexpr Color kTextColor{245, 245, 245, 255};
constexpr Color kDimTextColor{170, 175, 185, 255};
// Single save slot in the working directory.
const std::filesystem::path kSavePath = "cubestead_save.bin";

enum class AppState { Title, Playing, Paused };
enum class TextField { None, WorldName, Seed };
enum class TitleAction { None, Play, Continue, Quit };
enum class PauseAction { None, Resume, Save, SaveAndTitle };

// Converts an interpolated render pose to raylib's Camera3D.
// target = eye + forward (raylib cameras look at their target).
[[nodiscard]] Camera3D to_raylib_camera(const Player::RenderPose& pose,
                                       float fov_degrees) {
    Camera3D result{};
    result.position = Vector3{pose.eye.x, pose.eye.y, pose.eye.z};
    result.target = Vector3{pose.eye.x + pose.forward.x,
                            pose.eye.y + pose.forward.y,
                            pose.eye.z + pose.forward.z};
    result.up = Vector3{0.0f, 1.0f, 0.0f};
    result.fovy = fov_degrees;
    result.projection = CAMERA_PERSPECTIVE;
    return result;
}

[[nodiscard]] Color to_raylib_color(const SkyColor& color) noexcept {
    return Color{static_cast<unsigned char>(std::lround(color.r * 255.0f)),
                 static_cast<unsigned char>(std::lround(color.g * 255.0f)),
                 static_cast<unsigned char>(std::lround(color.b * 255.0f)), 255};
}

// Clear colour when the camera is underwater: the day sky blended 80%
// toward deep lake blue. (raylib 6.0 exposes no fog API; the murk comes
// from this clear colour + the short underwater far plane + an overlay.)
[[nodiscard]] SkyColor underwater_sky(const SkyColor& sky) noexcept {
    const SkyColor deep{0.05f, 0.19f, 0.38f};
    const float mix = 0.8f;
    return SkyColor{sky.r + (deep.r - sky.r) * mix,
                    sky.g + (deep.g - sky.g) * mix,
                    sky.b + (deep.b - sky.b) * mix};
}

[[nodiscard]] PlayerInput read_input() {
    PlayerInput input{};
    input.forward = IsKeyDown(KEY_W);
    input.back = IsKeyDown(KEY_S);
    input.left = IsKeyDown(KEY_A);
    input.right = IsKeyDown(KEY_D);
    input.jump = IsKeyDown(KEY_SPACE);
    input.sprint = IsKeyDown(KEY_LEFT_SHIFT);
    input.up = IsKeyDown(KEY_SPACE);  // flight ascent (P2)
    input.down = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    return input;
}

[[nodiscard]] ChunkCoord focus_chunk(const Player& player) {
    const Vec3 pos = player.position();
    return ChunkCoord{cubestead::game::world_to_chunk_coord(static_cast<int>(pos.x)),
                      cubestead::game::world_to_chunk_coord(static_cast<int>(pos.z))};
}

[[nodiscard]] WorldGenParams make_params(int seed) {
    WorldGenParams params{};
    params.seed = seed;
    return params;
}

[[nodiscard]] Vec3 spawn_position(int seed) {
    const WorldGenerator preview(make_params(seed));
    // Prefer a spawn column with no tree trunk within 2 blocks, so the
    // player never starts inside a trunk or canopy.
    constexpr int kOffsets[][2] = {{0, 0},  {2, 0},  {-2, 0}, {0, 2},  {0, -2},
                                   {2, 2},  {-2, -2}, {4, 0},  {0, 4},  {-4, 0},
                                   {0, -4}, {4, 4},   {-4, -4}};
    for (const auto& offset : kOffsets) {
        const int cx = 8 + offset[0];
        const int cz = 8 + offset[1];
        bool clear = true;
        for (int dz = -2; dz <= 2 && clear; ++dz) {
            for (int dx = -2; dx <= 2; ++dx) {
                if (preview.is_tree_trunk(cx + dx, cz + dz)) {
                    clear = false;
                    break;
                }
            }
        }
        if (clear) {
            const float feet_y =
                static_cast<float>(preview.terrain_height(cx, cz) + 1) + 0.5f;
            return Vec3{static_cast<float>(cx) + 0.5f, feet_y,
                        static_cast<float>(cz) + 0.5f};
        }
    }
    const float feet_y = static_cast<float>(preview.terrain_height(8, 8) + 1) + 0.5f;
    return Vec3{8.5f, feet_y, 8.5f};
}

[[nodiscard]] Player make_player(int seed, const std::optional<SaveData>& load_data) {
    if (load_data) {
        return Player(load_data->player_position, load_data->yaw_degrees,
                      load_data->pitch_degrees);
    }
    return Player(spawn_position(seed), /*yaw=*/0.0f, /*pitch=*/-15.0f);
}

// Parses the seed text field. Anything that is not exactly one int32
// (empty, junk, overflow) falls back to the default seed 1337.
[[nodiscard]] int parse_seed(const std::string& text) noexcept {
    int value = 1337;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const std::from_chars_result result = std::from_chars(begin, end, value);
    return (result.ec == std::errc() && result.ptr == end) ? value : 1337;
}

// One live world session: GPU renderer, streamer (workers + World),
// player, and hotbar. Declaration order is reverse destruction order:
// the streamer (worker threads) dies first, then the renderer unloads
// its GPU meshes while the window is still open.
struct Session {
    Session(int seed_value, const std::optional<SaveData>& load_data,
            const GameSettings& settings);

    WorldRenderer renderer;
    ChunkStreamer streamer;
    Player player;
    cubestead::game::MobManager mobs;  // passive critters (P2 extra)
    Hotbar hotbar;
    DayCycle day_cycle;  // sun phase (P2), restored from the save
    float cloud_drift_cells = 0.0f;  // cloud pattern offset (P2 extra)
    cubestead::game::ParticleSystem particles;  // debris bursts (P2 extra)
    cubestead::game::AmbientDirector ambient;   // soundscape (P2 extra)
    std::vector<cubestead::engine::Vec3> stars;  // night sky (P2 extra)
    cubestead::game::ViewmodelAnimator viewmodel;  // held block (P2 extra)
    cubestead::game::MiningTracker mining;         // hold-to-mine (P2 extra)
    cubestead::game::WeatherDirector weather;      // rain cycle (P2 extra)
    int seed = 1337;
    std::string world_name = "My World";
    bool unsaved_edits = false;
};

Session::Session(int seed_value, const std::optional<SaveData>& load_data,
                 const GameSettings& settings)
    : streamer(make_params(seed_value), settings.render_radius),
      player(make_player(seed_value, load_data)),
      mobs(static_cast<std::uint64_t>(seed_value)),
      seed(seed_value) {
    stars = cubestead::engine::star_directions(
        700, static_cast<std::uint32_t>(seed_value));
    if (load_data) {
        world_name = load_data->world_name;
        streamer.set_edited_chunks(load_data->edited_chunks);
        hotbar.set_slots(load_data->hotbar_slots);
        day_cycle.phase = load_data->day_phase;
        hotbar.select(load_data->hotbar_index);
    }
    player.set_fov_degrees(settings.fov_degrees);

    // Prime the spawn neighbourhood synchronously so the first physics
    // steps have ground underfoot instead of falling through unloaded
    // chunks (edited overlays applied). Streamer jobs for these coords
    // later supply/refresh the meshes.
    const ChunkCoord focus = focus_chunk(player);
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            streamer.ensure_chunk_loaded(ChunkCoord{focus.x + dx, focus.z + dz});
        }
    }
}

// ---- immediate-mode menu widgets (draw + hit-test in one call) ----

bool draw_button(const char* label, const Rectangle& rect, int font_size = 20) {
    const bool hover = CheckCollisionPointRec(GetMousePosition(), rect);
    DrawRectangleRec(rect, hover ? Color{92, 132, 205, 255}
                                 : Color{48, 68, 110, 240});
    DrawRectangleLinesEx(rect, 2.0f, Color{220, 232, 255, 255});
    const int text_width = MeasureText(label, font_size);
    DrawText(label, static_cast<int>(rect.x + (rect.width - text_width) / 2.0f),
             static_cast<int>(rect.y + (rect.height - font_size) / 2.0f), font_size,
             kTextColor);
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

void draw_panel(const Rectangle& rect) {
    DrawRectangleRec(rect, Color{12, 14, 20, 210});
    DrawRectangleLinesEx(rect, 2.0f, Color{140, 160, 200, 255});
}

void draw_text_field(const Rectangle& rect, const std::string& text, bool focused,
                     const char* placeholder) {
    DrawRectangleRec(rect, Color{22, 24, 31, 235});
    DrawRectangleLinesEx(rect, focused ? 3.0f : 2.0f,
                         focused ? Color{255, 255, 255, 255}
                                 : Color{130, 140, 160, 255});
    const bool empty = text.empty();
    const char* shown = empty ? placeholder : text.c_str();
    DrawText(shown, static_cast<int>(rect.x) + 10,
             static_cast<int>(rect.y + (rect.height - 20.0f) / 2.0f), 20,
             empty ? kDimTextColor : kTextColor);
    if (focused) {
        const int text_width = MeasureText(text.c_str(), 20);
        DrawRectangle(static_cast<int>(rect.x) + 12 + text_width,
                      static_cast<int>(rect.y) + 7, 2,
                      static_cast<int>(rect.height) - 14, kTextColor);
    }
}

// Handles keyboard entry for the focused field (called once per frame
// while the title menu is up).
void handle_field_input(TextField focused, std::string& name_text,
                        std::string& seed_text) {
    if (focused == TextField::None) {
        return;
    }
    std::string& text = focused == TextField::WorldName ? name_text : seed_text;
    if (IsKeyPressed(KEY_BACKSPACE) && !text.empty()) {
        text.pop_back();
    }
    int ch = 0;
    while ((ch = GetCharPressed()) > 0) {
        if (focused == TextField::WorldName) {
            if (ch >= 32 && ch < 127 && text.size() < 24u) {
                text.push_back(static_cast<char>(ch));
            }
        } else {  // Seed: optional leading '-', then digits
            const bool digit = ch >= '0' && ch <= '9';
            const bool minus = ch == '-' && text.empty();
            if ((digit && text.size() < 11u) || minus) {
                text.push_back(static_cast<char>(ch));
            }
        }
    }
}

[[nodiscard]] TitleAction draw_title_ui(int width, int height,
                                        const std::optional<SaveData>& existing_save,
                                        std::string& name_text, std::string& seed_text,
                                        TextField& focused_field,
                                        const std::string& feedback) {
    DrawRectangle(0, 0, width, height, Color{0, 0, 0, 95});

    const char* title = "Cubestead";
    const int title_width = MeasureText(title, 64);
    DrawText(title, (width - title_width) / 2, height / 6, 64, kTextColor);
    const char* subtitle = "A tiny voxel sandbox";
    const int subtitle_width = MeasureText(subtitle, 20);
    DrawText(subtitle, (width - subtitle_width) / 2, height / 6 + 76, 20,
             kDimTextColor);

    constexpr int kPanelWidth = 440;
    constexpr int kFieldHeight = 38;
    constexpr int kButtonHeight = 44;
    const int panel_x = (width - kPanelWidth) / 2;
    const int panel_y = height / 6 + 130;
    const int fields_x = panel_x + 24;
    const int fields_width = kPanelWidth - 48;

    const bool has_save = existing_save.has_value();
    const int panel_height = 24 + 22 + kFieldHeight + 14 + 22 + kFieldHeight + 20 +
                             kButtonHeight + 12 + (has_save ? kButtonHeight + 12 : 0) +
                             kButtonHeight + 24;
    draw_panel(Rectangle{static_cast<float>(panel_x), static_cast<float>(panel_y),
                         static_cast<float>(kPanelWidth),
                         static_cast<float>(panel_height)});

    int cursor_y = panel_y + 24;
    DrawText("World name", fields_x, cursor_y, 18, kTextColor);
    cursor_y += 22;
    const Rectangle name_rect{static_cast<float>(fields_x), static_cast<float>(cursor_y),
                              static_cast<float>(fields_width),
                              static_cast<float>(kFieldHeight)};
    draw_text_field(name_rect, name_text, focused_field == TextField::WorldName,
                    "My World");
    cursor_y += kFieldHeight + 14;

    DrawText("Seed", fields_x, cursor_y, 18, kTextColor);
    cursor_y += 22;
    const Rectangle seed_rect{static_cast<float>(fields_x), static_cast<float>(cursor_y),
                              static_cast<float>(fields_width),
                              static_cast<float>(kFieldHeight)};
    draw_text_field(seed_rect, seed_text, focused_field == TextField::Seed, "1337");
    cursor_y += kFieldHeight + 20;

    const Rectangle play_rect{static_cast<float>(fields_x), static_cast<float>(cursor_y),
                              static_cast<float>(fields_width),
                              static_cast<float>(kButtonHeight)};
    const bool play_clicked = draw_button("Play", play_rect, 24);
    cursor_y += kButtonHeight + 12;

    bool continue_clicked = false;
    if (has_save) {
        char continue_label[96];
        std::snprintf(continue_label, sizeof(continue_label), "Continue: %s (seed %d)",
                      existing_save->world_name.c_str(),
                      static_cast<int>(existing_save->seed));
        const Rectangle continue_rect{
            static_cast<float>(fields_x), static_cast<float>(cursor_y),
            static_cast<float>(fields_width), static_cast<float>(kButtonHeight)};
        continue_clicked = draw_button(continue_label, continue_rect, 20);
        cursor_y += kButtonHeight + 12;
    }

    const Rectangle quit_rect{static_cast<float>(fields_x), static_cast<float>(cursor_y),
                              static_cast<float>(fields_width),
                              static_cast<float>(kButtonHeight)};
    const bool quit_clicked = draw_button("Quit", quit_rect, 20);

    // Click-to-focus for the text fields (after buttons so a button click
    // does not also move focus).
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        const Vector2 mouse = GetMousePosition();
        if (CheckCollisionPointRec(mouse, name_rect)) {
            focused_field = TextField::WorldName;
        } else if (CheckCollisionPointRec(mouse, seed_rect)) {
            focused_field = TextField::Seed;
        } else {
            focused_field = TextField::None;
        }
    }

    if (!feedback.empty()) {
        const int feedback_width = MeasureText(feedback.c_str(), 18);
        DrawText(feedback.c_str(), (width - feedback_width) / 2,
                 panel_y + panel_height + 14, 18, kTextColor);
    }
    const char* hint = "Esc quit  -  WASD walk  -  Space jump  -  LMB break / RMB place";
    const int hint_width = MeasureText(hint, 16);
    DrawText(hint, (width - hint_width) / 2, height - 32, 16, kDimTextColor);

    if (play_clicked ||
        (focused_field != TextField::None && IsKeyPressed(KEY_ENTER))) {
        return TitleAction::Play;
    }
    if (continue_clicked) {
        return TitleAction::Continue;
    }
    if (quit_clicked) {
        return TitleAction::Quit;
    }
    return TitleAction::None;
}

[[nodiscard]] PauseAction draw_pause_ui(int width, int height, const Session& session,
                                        GameSettings& settings,
                                        const std::string& feedback) {
    DrawRectangle(0, 0, width, height, Color{0, 0, 0, 130});

    constexpr int kPanelWidth = 480;
    constexpr int kButtonHeight = 42;
    const int panel_x = (width - kPanelWidth) / 2;
    const int panel_y = (height - 430) / 2;
    draw_panel(Rectangle{static_cast<float>(panel_x), static_cast<float>(panel_y),
                         static_cast<float>(kPanelWidth), 430.0f});

    const int fields_x = panel_x + 28;
    const int fields_width = kPanelWidth - 56;
    int cursor_y = panel_y + 22;

    DrawText("Paused", fields_x, cursor_y, 36, kTextColor);
    cursor_y += 50;
    char info_text[128];
    std::snprintf(info_text, sizeof(info_text), "%s  (seed %d)%s",
                  session.world_name.c_str(), session.seed,
                  session.unsaved_edits ? "  -  unsaved changes" : "");
    DrawText(info_text, fields_x, cursor_y, 18, kDimTextColor);
    cursor_y += 34;

    PauseAction action = PauseAction::None;
    const auto action_button = [&](const char* label, int font_size) {
        const Rectangle rect{static_cast<float>(fields_x),
                             static_cast<float>(cursor_y),
                             static_cast<float>(fields_width),
                             static_cast<float>(kButtonHeight)};
        const bool clicked = draw_button(label, rect, font_size);
        cursor_y += kButtonHeight + 10;
        return clicked;
    };
    if (action_button("Resume", 22)) {
        action = PauseAction::Resume;
    }
    if (action_button("Save", 20)) {
        action = PauseAction::Save;
    }
    if (action_button("Save & Title", 20)) {
        action = PauseAction::SaveAndTitle;
    }
    cursor_y += 8;

    // Settings steppers: label left, [-] value [+] right-aligned.
    const auto stepper = [&](const char* label, const std::string& value) {
        DrawText(label, fields_x, cursor_y + 8, 20, kTextColor);
        const int value_width = MeasureText(value.c_str(), 20);
        const int right_edge = fields_x + fields_width;
        DrawText(value.c_str(), right_edge - 64 - value_width, cursor_y + 8, 20,
                 kTextColor);
        const Rectangle minus_rect{static_cast<float>(right_edge - 56),
                                   static_cast<float>(cursor_y), 26.0f, 36.0f};
        const Rectangle plus_rect{static_cast<float>(right_edge - 26),
                                  static_cast<float>(cursor_y), 26.0f, 36.0f};
        const bool minus = draw_button("-", minus_rect, 22);
        const bool plus = draw_button("+", plus_rect, 22);
        cursor_y += 48;
        return std::pair<bool, bool>{minus, plus};
    };

    char value_text[32];
    std::snprintf(value_text, sizeof(value_text), "%d", settings.render_radius);
    const auto radius_clicks =
        stepper("Render distance", value_text);
    if (radius_clicks.first && settings.render_radius > 1) {
        --settings.render_radius;
    }
    if (radius_clicks.second && settings.render_radius < 8) {
        ++settings.render_radius;
    }

    std::snprintf(value_text, sizeof(value_text), "%.2f", settings.mouse_sensitivity);
    const auto sensitivity_clicks =
        stepper("Mouse sensitivity", value_text);
    if (sensitivity_clicks.first && settings.mouse_sensitivity > 0.05f) {
        settings.mouse_sensitivity -= 0.05f;
    }
    if (sensitivity_clicks.second && settings.mouse_sensitivity < 0.60f) {
        settings.mouse_sensitivity += 0.05f;
    }

    std::snprintf(value_text, sizeof(value_text), "%d",
                  static_cast<int>(settings.fov_degrees));
    const auto fov_clicks = stepper("Field of view", value_text);
    if (fov_clicks.first && settings.fov_degrees > 50.0f) {
        settings.fov_degrees -= 5.0f;
    }
    if (fov_clicks.second && settings.fov_degrees < 120.0f) {
        settings.fov_degrees += 5.0f;
    }

    if (!feedback.empty()) {
        const int feedback_width = MeasureText(feedback.c_str(), 18);
        DrawText(feedback.c_str(), (width - feedback_width) / 2,
                 panel_y + 430 + 12, 18, kTextColor);
    }
    const char* hint = "Esc resume";
    const int hint_width = MeasureText(hint, 16);
    DrawText(hint, (width - hint_width) / 2, height - 32, 16, kDimTextColor);

    return action;
}

// Inventory overlay (P2): a 3-column grid of every placeable block. Returns the
// clicked block type, or std::nullopt when no tile was clicked this frame.
[[nodiscard]] std::optional<BlockType> draw_inventory_ui(
    int width, int height, std::size_t selected_slot) {
    DrawRectangle(0, 0, width, height, Color{0, 0, 0, 130});

    constexpr int kTileWidth = 132;
    constexpr int kTileHeight = 60;
    constexpr int kGap = 10;
    constexpr int kPanelPadding = 28;
    // Every placeable block: all non-air types in the enum (so new
    // blocks like glowstone appear here automatically).
    std::array<BlockType, static_cast<std::size_t>(BlockType::Count) - 1u>
        blocks{};
    std::size_t block_count = 0;
    for (int i = 1; i < static_cast<int>(BlockType::Count); ++i) {
        blocks[block_count++] = static_cast<BlockType>(i);
    }
    const int rows = (static_cast<int>(block_count) + 2) / 3;

    const int grid_width = 3 * kTileWidth + 2 * kGap;
    const int panel_width = grid_width + 2 * kPanelPadding;
    const int panel_height =
        24 + 30 + rows * kTileHeight + (rows - 1) * kGap + 16 + 22;
    const int panel_x = (width - panel_width) / 2;
    const int panel_y = (height - panel_height) / 2;
    draw_panel(Rectangle{static_cast<float>(panel_x), static_cast<float>(panel_y),
                         static_cast<float>(panel_width),
                         static_cast<float>(panel_height)});

    char heading[64];
    std::snprintf(heading, sizeof(heading), "Inventory - block for slot %zu",
                  selected_slot + 1);
    DrawText(heading, panel_x + kPanelPadding, panel_y + 22, 24, kTextColor);

    std::optional<BlockType> picked;
    const int grid_y = panel_y + 24 + 30;
    for (std::size_t i = 0; i < block_count; ++i) {
        const int col = static_cast<int>(i % 3u);
        const int row = static_cast<int>(i / 3u);
        const Rectangle rect{
            static_cast<float>(panel_x + kPanelPadding + col * (kTileWidth + kGap)),
            static_cast<float>(grid_y + row * (kTileHeight + kGap)),
            static_cast<float>(kTileWidth), static_cast<float>(kTileHeight)};
        if (draw_button(block_name(blocks[i]), rect, 20)) {
            picked = blocks[i];
        }
    }

    DrawText("E / Esc to close", panel_x + kPanelPadding,
             panel_y + panel_height - 24, 16, kDimTextColor);
    return picked;
}

}  // namespace

namespace {

// Drifting cloud layer (P2 extra): rebuilds the pure-logic triangles
// around the camera and submits them as one translucent batch. Depth
// test stays on (terrain occludes clouds), depth write off; the
// day/night tint multiplies the baked face shading like the world
// passes. Call between BeginMode3D/EndMode3D.
// Block debris particles (P2 extra): camera-facing quads (billboards)
// on the render pose's right/up axes, day/night tint folded into the
// baked colours, alpha fading with each particle's remaining life.
// Sun, moon, and stars (P2 extra): billboard quads on the celestial
// sphere around the eye, faded by sun elevation/daylight. Depth test
// stays on (terrain occludes the horizon skyline), depth write off,
// drawn before clouds so they drift over the sun. The sun disc takes
// the day/night tint (warm at the horizon); the moon is self-lit pale;
// stars twinkle gently. Call between BeginMode3D/EndMode3D.
void draw_sky_bodies(const cubestead::engine::Vec3& eye,
                     const cubestead::engine::Vec3& right,
                     const cubestead::engine::Vec3& up,
                     const std::vector<cubestead::engine::Vec3>& stars,
                     const cubestead::engine::DayCycle& cycle,
                     const Color& tint, float time_seconds) {
    const float elevation = cycle.sun_elevation();
    const float sun_alpha =
        std::clamp((elevation + 0.08f) / 0.25f, 0.0f, 1.0f);
    const float moon_alpha =
        std::clamp((-elevation + 0.08f) / 0.25f, 0.0f, 1.0f) * 0.9f;
    const float star_alpha =
        std::clamp(1.0f - cycle.daylight() * 1.6f, 0.0f, 1.0f);
    if (sun_alpha <= 0.0f && moon_alpha <= 0.0f && star_alpha <= 0.0f) {
        return;
    }

    const auto mul = [](unsigned char a, unsigned char b) {
        return static_cast<unsigned char>(
            (static_cast<unsigned>(a) * static_cast<unsigned>(b)) / 255u);
    };
    const auto quad = [&](const cubestead::engine::Vec3& centre, float half,
                          unsigned char r, unsigned char g, unsigned char b,
                          unsigned char a) {
        const cubestead::engine::Vec3 bl = centre - right * half - up * half;
        const cubestead::engine::Vec3 br = centre + right * half - up * half;
        const cubestead::engine::Vec3 tr = centre + right * half + up * half;
        const cubestead::engine::Vec3 tl = centre - right * half + up * half;
        rlColor4ub(r, g, b, a);
        rlVertex3f(bl.x, bl.y, bl.z);
        rlVertex3f(br.x, br.y, br.z);
        rlVertex3f(tr.x, tr.y, tr.z);
        rlVertex3f(bl.x, bl.y, bl.z);
        rlVertex3f(tr.x, tr.y, tr.z);
        rlVertex3f(tl.x, tl.y, tl.z);
    };

    BeginBlendMode(BLEND_ALPHA);
    rlDisableDepthMask();
    rlSetTexture(0);
    rlBegin(RL_TRIANGLES);
    if (sun_alpha > 0.0f) {
        const cubestead::engine::Vec3 centre =
            eye + cycle.sun_direction() * 190.0f;
        const unsigned char disc_a =
            static_cast<unsigned char>(sun_alpha * 255.0f);
        // Wide faint halo under the bright disc.
        quad(centre, 21.0f, mul(255, tint.r), mul(214, tint.g),
             mul(140, tint.b),
             static_cast<unsigned char>(static_cast<float>(disc_a) * 0.16f));
        quad(centre, 11.0f, mul(255, tint.r), mul(244, tint.g),
             mul(214, tint.b), disc_a);
    }
    if (moon_alpha > 0.0f) {
        const cubestead::engine::Vec3 centre =
            eye + cycle.moon_direction() * 190.0f;
        quad(centre, 6.0f, 222, 230, 244,
             static_cast<unsigned char>(moon_alpha * 255.0f));
    }
    if (star_alpha > 0.0f) {
        for (std::size_t i = 0; i < stars.size(); ++i) {
            const cubestead::engine::Vec3& dir = stars[i];
            if (dir.y < 0.03f) {
                continue;  // below the horizon: terrain/void would show it
            }
            std::uint32_t h =
                static_cast<std::uint32_t>(i + 1u) * 2654435761u;
            h ^= h >> 13u;
            h *= 1274126177u;
            h ^= h >> 16u;
            const float twinkle =
                0.55f + 0.45f * std::sin(time_seconds *
                                             (1.2f + static_cast<float>(h % 1000u) / 500.0f) +
                                         static_cast<float>(h % 6283u) / 100.0f);
            const float half = 0.55f + static_cast<float>(h % 100u) / 130.0f;
            quad(eye + dir * 195.0f, half, 232, 238, 255,
                 static_cast<unsigned char>(255.0f * star_alpha * twinkle));
        }
    }
    rlEnd();
    rlEnableDepthMask();
    EndBlendMode();
}

// Held-block viewmodel (P2 extra): the selected hotbar block as a small
// textured cube riding the bottom-right of the camera (walk bob + chop
// swing from ViewmodelAnimator). Depth test/write off so it never clips
// into walls — the HUD is a separate 2D pass drawn afterwards. Face
// UVs/shading mirror the mesher (top brightest, side art upright);
// corners wind outward in the right-handed (right, up', -forward')
// basis with the swing rotated about camera-right.
// Mining crack overlay (P2 extra): a slightly inflated cube around the
// targeted block textured with the current crack stage (sub-rect of the
// strip). Depth test on (hugs the block faces), depth write off.
void draw_crack_overlay(unsigned int texture_id, int block_x, int block_y,
                        int block_z, int stage) {
    const float cx = static_cast<float>(block_x) + 0.5f;
    const float cy = static_cast<float>(block_y) + 0.5f;
    const float cz = static_cast<float>(block_z) + 0.5f;
    constexpr float kHalf = 0.505f;
    const auto corner = [&cx, &cy, &cz](float sx, float sy, float sz) {
        return Vec3{cx + sx * kHalf, cy + sy * kHalf, cz + sz * kHalf};
    };
    const float u0 = static_cast<float>(stage) / 10.0f;
    const float u1 = static_cast<float>(stage + 1) / 10.0f;
    const auto face = [&](const Vec3& c0, const Vec3& c1, const Vec3& c2,
                          const Vec3& c3) {
        const Vec3 corners[4] = {c0, c1, c2, c3};
        const float uvs[4][2] = {{u0, 0.0f}, {u1, 0.0f}, {u1, 1.0f}, {u0, 1.0f}};
        const int order[6] = {0, 1, 2, 0, 2, 3};
        for (const int idx : order) {
            rlTexCoord2f(uvs[idx][0], uvs[idx][1]);
            rlVertex3f(corners[idx].x, corners[idx].y, corners[idx].z);
        }
    };

    BeginBlendMode(BLEND_ALPHA);
    rlDisableDepthMask();
    rlSetTexture(texture_id);
    rlBegin(RL_TRIANGLES);
    rlColor4ub(255, 255, 255, 255);
    face(corner(-1, 1, -1), corner(-1, 1, 1), corner(1, 1, 1),
         corner(1, 1, -1));  // top
    face(corner(-1, -1, -1), corner(1, -1, -1), corner(1, -1, 1),
         corner(-1, -1, 1));  // bottom
    face(corner(-1, -1, 1), corner(1, -1, 1), corner(1, 1, 1),
         corner(-1, 1, 1));  // +Z
    face(corner(1, -1, -1), corner(-1, -1, -1), corner(-1, 1, -1),
         corner(1, 1, -1));  // -Z
    face(corner(1, -1, 1), corner(1, -1, -1), corner(1, 1, -1),
         corner(1, 1, 1));  // +X
    face(corner(-1, -1, -1), corner(-1, -1, 1), corner(-1, 1, 1),
         corner(-1, 1, -1));  // -X
    rlEnd();
    rlSetTexture(0);
    rlEnableDepthMask();
    EndBlendMode();
}

void draw_viewmodel(cubestead::game::BlockType block, unsigned int texture_id,
                    const cubestead::engine::Vec3& eye,
                    const cubestead::engine::Vec3& right,
                    const cubestead::engine::Vec3& up,
                    const cubestead::engine::Vec3& forward,
                    const cubestead::game::ViewmodelPose& vm,
                    const Color& tint) {
    const Vec3 centre = eye + right * (vm.right_offset + vm.bob_right) +
                        up * (vm.down_offset + vm.bob_up) +
                        forward * (vm.forward_offset + vm.swing_forward);
    const float angle = vm.swing_angle_degrees * (3.14159265f / 180.0f);
    const float cos_a = std::cos(angle);
    const float sin_a = std::sin(angle);
    const Vec3 up_rot = up * cos_a + forward * sin_a;
    const Vec3 neg_fwd = (forward * cos_a - up * sin_a) * -1.0f;
    constexpr float kHalf = 0.16f;
    const auto corner = [&centre, &right, &up_rot, &neg_fwd](float sx, float sy,
                                                             float sz) {
        return centre + right * (sx * kHalf) + up_rot * (sy * kHalf) +
               neg_fwd * (sz * kHalf);
    };
    const auto mul = [](unsigned char a, unsigned char b) {
        return static_cast<unsigned char>(
            (static_cast<unsigned>(a) * static_cast<unsigned>(b)) / 255u);
    };
    const cubestead::game::UvRect rect_top = cubestead::game::tile_uv_rect(
        cubestead::game::tile_for_face(block, cubestead::game::Face::Top));
    const cubestead::game::UvRect rect_bottom = cubestead::game::tile_uv_rect(
        cubestead::game::tile_for_face(block, cubestead::game::Face::Bottom));
    const cubestead::game::UvRect rect_side = cubestead::game::tile_uv_rect(
        cubestead::game::tile_for_face(block, cubestead::game::Face::North));
    const auto face = [&](const Vec3& c0, const Vec3& c1, const Vec3& c2,
                          const Vec3& c3, const cubestead::game::UvRect& rect,
                          const float uvs[4][2], float shade) {
        rlColor4ub(mul(static_cast<unsigned char>(255.0f * shade), tint.r),
                   mul(static_cast<unsigned char>(255.0f * shade), tint.g),
                   mul(static_cast<unsigned char>(255.0f * shade), tint.b),
                   255);
        const Vec3 corners[4] = {c0, c1, c2, c3};
        const int order[6] = {0, 1, 2, 0, 2, 3};
        for (const int idx : order) {
            rlTexCoord2f(rect.u0 + uvs[idx][0] * (rect.u1 - rect.u0),
                         rect.v0 + uvs[idx][1] * (rect.v1 - rect.v0));
            rlVertex3f(corners[idx].x, corners[idx].y, corners[idx].z);
        }
    };

    BeginBlendMode(BLEND_ALPHA);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlSetTexture(texture_id);
    rlBegin(RL_TRIANGLES);
    {  // Top (+Y local), bottom (-Y)
        const float uv[4][2] = {{0, 0}, {0, 1}, {1, 1}, {1, 0}};
        face(corner(-1, 1, -1), corner(-1, 1, 1), corner(1, 1, 1),
             corner(1, 1, -1), rect_top, uv, 1.0f);
        const float uvb[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        face(corner(-1, -1, -1), corner(1, -1, -1), corner(1, -1, 1),
             corner(-1, -1, 1), rect_bottom, uvb, 0.5f);
    }
    {  // Toward camera (+Z local) and away (-Z), side art upright
        const float uv[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
        face(corner(-1, -1, 1), corner(1, -1, 1), corner(1, 1, 1),
             corner(-1, 1, 1), rect_side, uv, 0.8f);
        const float uvb[4][2] = {{1, 1}, {0, 1}, {0, 0}, {1, 0}};
        face(corner(1, -1, -1), corner(-1, -1, -1), corner(-1, 1, -1),
             corner(1, 1, -1), rect_side, uvb, 0.8f);
    }
    {  // Right (+X) and left (-X)
        const float uv[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
        face(corner(1, -1, 1), corner(1, -1, -1), corner(1, 1, -1),
             corner(1, 1, 1), rect_side, uv, 0.62f);
        const float uvb[4][2] = {{1, 1}, {0, 1}, {0, 0}, {1, 0}};
        face(corner(-1, -1, -1), corner(-1, -1, 1), corner(-1, 1, 1),
             corner(-1, 1, -1), rect_side, uvb, 0.62f);
    }
    rlEnd();
    rlSetTexture(0);
    rlEnableDepthMask();
    rlEnableDepthTest();
    EndBlendMode();
}

// Rain streaks (P2 extra): short vertical quads billboarded around the
// view axis, alpha from each drop's intensity, day/night tinted.
void draw_rain(const std::vector<cubestead::game::RainDrop>& drops,
               const cubestead::engine::Vec3& right, const Color& tint) {
    if (drops.empty()) {
        return;
    }
    const auto mul = [](unsigned char a, unsigned char b) {
        return static_cast<unsigned char>(
            (static_cast<unsigned>(a) * static_cast<unsigned>(b)) / 255u);
    };
    BeginBlendMode(BLEND_ALPHA);
    rlDisableDepthMask();
    rlSetTexture(0);
    rlBegin(RL_TRIANGLES);
    for (const cubestead::game::RainDrop& drop : drops) {
        const unsigned char alpha = mul(
            static_cast<unsigned char>(drop.intensity * 255.0f * 0.55f),
            tint.a);
        rlColor4ub(mul(168, tint.r), mul(188, tint.g), mul(214, tint.b),
                   alpha);
        const Vec3 base{drop.x, drop.y, drop.z};
        const Vec3 top = base + Vec3{0.0f, 0.85f, 0.0f};
        const Vec3 side = right * 0.02f;
        const Vec3 bl = base - side;
        const Vec3 br = base + side;
        const Vec3 tr = top + side;
        const Vec3 tl = top - side;
        rlVertex3f(bl.x, bl.y, bl.z);
        rlVertex3f(br.x, br.y, br.z);
        rlVertex3f(tr.x, tr.y, tr.z);
        rlVertex3f(bl.x, bl.y, bl.z);
        rlVertex3f(tr.x, tr.y, tr.z);
        rlVertex3f(tl.x, tl.y, tl.z);
    }
    rlEnd();
    rlEnableDepthMask();
    EndBlendMode();
}

// One shaded, yaw-orientated box (mob bodies/heads/legs, P2 extra).
// half is (side, up, forward) extents; yaw follows the FreeCamera
// convention (0 = -Z, forward = (sin, 0, -cos)).
void draw_mob_box(const Vec3& centre, const Vec3& half, float yaw_rad,
                  const Color& base, const Color& tint) {
    const Vec3 right{std::cos(yaw_rad), 0.0f, std::sin(yaw_rad)};
    const Vec3 fwd{std::sin(yaw_rad), 0.0f, -std::cos(yaw_rad)};
    Vec3 corner[8];
    for (int i = 0; i < 8; ++i) {
        const float sx = (i & 1) ? 1.0f : -1.0f;
        const float sy = (i & 2) ? 1.0f : -1.0f;
        const float sz = (i & 4) ? 1.0f : -1.0f;
        corner[i] = centre + right * (sx * half.x) + Vec3{0.0f, 1.0f, 0.0f} *
                                          (sy * half.y) +
                    fwd * (sz * half.z);
    }
    static const int kFaces[6][4] = {{2, 3, 7, 6},   // top
                                     {0, 4, 5, 1},   // bottom
                                     {4, 6, 7, 5},   // front
                                     {0, 1, 3, 2},   // back
                                     {1, 5, 7, 3},   // right
                                     {0, 2, 6, 4}};  // left
    static const float kFaceShade[6] = {1.0f, 0.5f, 0.85f,
                                        0.68f, 0.62f, 0.62f};
    const auto mul = [](unsigned char a, unsigned char b, float shade) {
        return static_cast<unsigned char>(
            (static_cast<float>(a) * static_cast<float>(b) * shade) / 255.0f);
    };
    rlBegin(RL_TRIANGLES);
    for (int face = 0; face < 6; ++face) {
        const float shade = kFaceShade[face];
        rlColor4ub(mul(base.r, tint.r, shade), mul(base.g, tint.g, shade),
                   mul(base.b, tint.b, shade), 255);
        const int* quad = kFaces[face];
        rlVertex3f(corner[quad[0]].x, corner[quad[0]].y, corner[quad[0]].z);
        rlVertex3f(corner[quad[1]].x, corner[quad[1]].y, corner[quad[1]].z);
        rlVertex3f(corner[quad[2]].x, corner[quad[2]].y, corner[quad[2]].z);
        rlVertex3f(corner[quad[0]].x, corner[quad[0]].y, corner[quad[0]].z);
        rlVertex3f(corner[quad[2]].x, corner[quad[2]].y, corner[quad[2]].z);
        rlVertex3f(corner[quad[3]].x, corner[quad[3]].y, corner[quad[3]].z);
    }
    rlEnd();
}

// Pigs and sheep (P2 extra): body + head (+ pig snout) + four legs with
// a diagonal-pair walk swing, tinted by the day cycle like the world.
void draw_mobs(const std::vector<cubestead::game::Mob>& mobs,
               const Color& tint) {
    if (mobs.empty()) {
        return;
    }
    rlSetTexture(0);
    rlDisableBackfaceCulling();
    const auto blend = [](const Color& a, const Color& b, float t) {
        const auto mix = [t](unsigned char x, unsigned char y) {
            return static_cast<unsigned char>(
                static_cast<float>(x) + (static_cast<float>(y) - x) * t);
        };
        return Color{mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), 255};
    };
    for (const cubestead::game::Mob& mob : mobs) {
        const bool pig = mob.kind == cubestead::game::MobKind::Pig;
        const bool zombie = mob.kind == cubestead::game::MobKind::Zombie;
        Color body = pig ? Color{238, 165, 175, 255}
                    : zombie ? Color{96, 138, 74, 255}
                             : Color{238, 238, 235, 255};
        Color head = pig ? Color{243, 178, 188, 255}
                    : zombie ? Color{112, 154, 86, 255}
                             : Color{112, 100, 95, 255};
        const Color legs = pig ? Color{214, 140, 152, 255}
                        : zombie ? Color{72, 106, 58, 255}
                                 : Color{92, 82, 76, 255};
        if (mob.hurt_flash > 0.0f) {  // hit feedback: flash red
            const Color hurt{255, 70, 60, 255};
            body = blend(body, hurt, 0.55f);
            head = blend(head, hurt, 0.55f);
        }
        const float yaw = mob.yaw_degrees * (3.14159265f / 180.0f);
        const Vec3 right{std::cos(yaw), 0.0f, std::sin(yaw)};
        const Vec3 fwd{std::sin(yaw), 0.0f, -std::cos(yaw)};
        const Vec3& feet = mob.feet;
        const Vec3 body_half = pig ? Vec3{0.42f, 0.30f, 0.50f}
                                   : Vec3{0.46f, 0.34f, 0.52f};
        draw_mob_box(feet + Vec3{0.0f, 0.55f, 0.0f}, body_half, yaw, body,
                     tint);
        draw_mob_box(feet + fwd * 0.62f + Vec3{0.0f, 0.62f, 0.0f},
                     Vec3{0.30f, 0.26f, 0.26f}, yaw, head, tint);
        if (pig) {
            draw_mob_box(feet + fwd * 0.90f + Vec3{0.0f, 0.52f, 0.0f},
                         Vec3{0.17f, 0.13f, 0.07f}, yaw,
                         Color{205, 118, 132, 255}, tint);
        }
        if (zombie) {  // arms held out front, as is traditional
            for (float side_sign : {-1.0f, 1.0f}) {
                draw_mob_box(feet + right * (side_sign * 0.40f) +
                                 fwd * 0.58f + Vec3{0.0f, 0.66f, 0.0f},
                             Vec3{0.09f, 0.09f, 0.34f}, yaw, head, tint);
            }
        }
        // Legs: front-left/back-right swing opposite front-right/back-left.
        for (int leg = 0; leg < 4; ++leg) {
            const float side = (leg & 1) ? 1.0f : -1.0f;
            const float front = (leg & 2) ? 1.0f : -1.0f;
            const float phase = mob.walk_phase +
                                (((leg & 1) != 0) == ((leg & 2) != 0)
                                     ? 3.14159265f
                                     : 0.0f);
            const Vec3 leg_centre =
                feet + right * (side * 0.26f) +
                fwd * (front * 0.30f + std::sin(phase) * 0.10f) +
                Vec3{0.0f, 0.13f, 0.0f};
            draw_mob_box(leg_centre, Vec3{0.09f, 0.13f, 0.09f}, yaw, legs,
                         tint);
        }
    }
    rlEnableBackfaceCulling();
}

void draw_particles(const cubestead::game::ParticleSystem& system,
                    const cubestead::engine::Vec3& right,
                    const cubestead::engine::Vec3& up, const Color& tint) {
    const std::vector<cubestead::game::Particle>& particles =
        system.particles();
    if (particles.empty()) {
        return;
    }
    const auto mul = [](unsigned char a, unsigned char b) {
        return static_cast<unsigned char>(
            (static_cast<unsigned>(a) * static_cast<unsigned>(b)) / 255u);
    };
    BeginBlendMode(BLEND_ALPHA);
    rlDisableDepthMask();
    rlSetTexture(0);
    rlBegin(RL_TRIANGLES);
    for (const cubestead::game::Particle& particle : particles) {
        const unsigned char alpha = mul(particle.effective_alpha(), tint.a);
        if (alpha == 0) {
            continue;
        }
        const float h = particle.half_size;
        const cubestead::engine::Vec3& centre = particle.position;
        const cubestead::engine::Vec3 bl = centre - right * h - up * h;
        const cubestead::engine::Vec3 br = centre + right * h - up * h;
        const cubestead::engine::Vec3 tr = centre + right * h + up * h;
        const cubestead::engine::Vec3 tl = centre - right * h + up * h;
        rlColor4ub(mul(particle.r, tint.r), mul(particle.g, tint.g),
                   mul(particle.b, tint.b), alpha);
        rlVertex3f(bl.x, bl.y, bl.z);
        rlVertex3f(br.x, br.y, br.z);
        rlVertex3f(tr.x, tr.y, tr.z);
        rlVertex3f(bl.x, bl.y, bl.z);
        rlVertex3f(tr.x, tr.y, tr.z);
        rlVertex3f(tl.x, tl.y, tl.z);
    }
    rlEnd();
    rlEnableDepthMask();
    EndBlendMode();
}

void draw_cloud_layer(std::uint32_t seed, float drift_cells,
                      const cubestead::engine::Vec3& eye, const Color& tint) {
    const int centre_x = static_cast<int>(std::floor(eye.x));
    const int centre_z = static_cast<int>(std::floor(eye.z));
    const std::vector<cubestead::game::CloudVertex> triangles =
        cubestead::game::build_cloud_triangles(seed, centre_x, centre_z,
                                               drift_cells);
    if (triangles.empty()) {
        return;
    }
    const auto mul = [](unsigned char a, unsigned char b) {
        return static_cast<unsigned char>(
            (static_cast<unsigned>(a) * static_cast<unsigned>(b)) / 255u);
    };
    BeginBlendMode(BLEND_ALPHA);
    rlDisableDepthMask();
    rlSetTexture(0);  // flat vertex colours, no atlas
    rlBegin(RL_TRIANGLES);
    for (const cubestead::game::CloudVertex& vertex : triangles) {
        rlColor4ub(mul(vertex.r, tint.r), mul(vertex.g, tint.g),
                   mul(vertex.b, tint.b), mul(vertex.a, tint.a));
        rlVertex3f(vertex.x, vertex.y, vertex.z);
    }
    rlEnd();
    rlEnableDepthMask();
    EndBlendMode();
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
    SetExitKey(0);   // Esc is ours: pause in game, quit from the title menu
    EnableCursor();  // the game starts on the title menu
    SoundBank sfx;   // procedural break/place/footstep sounds (M6)

    // Crack-stage strip for the mining overlay (P2 extra), uploaded once.
    Texture2D crack_texture{};
    {
        const cubestead::game::AtlasPixels strip =
            cubestead::game::generate_crack_strip();
        Image crack_image{};
        crack_image.data = const_cast<std::uint8_t*>(strip.rgba.data());
        crack_image.width = strip.width;
        crack_image.height = strip.height;
        crack_image.mipmaps = 1;
        crack_image.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
        crack_texture = LoadTextureFromImage(crack_image);
        SetTextureFilter(crack_texture, TEXTURE_FILTER_POINT);
    }

    GameSettings settings{};
    std::optional<SaveData> existing_save = load_game(kSavePath);
    if (existing_save) {
        settings = existing_save->settings;
    }
    std::string name_text = existing_save ? existing_save->world_name : "My World";
    std::string seed_text =
        existing_save ? std::to_string(existing_save->seed) : "1337";

    // Backdrop world behind the title menu (seed follows the save, if any;
    // Continue replaces it with the loaded session).
    std::unique_ptr<Session> session = std::make_unique<Session>(
        existing_save ? static_cast<int>(existing_save->seed) : 1337, std::nullopt,
        settings);
    FpsCounter fps;

    AppState state = AppState::Title;
    TextField focused_field = TextField::None;
    float physics_accumulator = 0.0f;
    int last_crack_stage = -1;  // mining tick-sound edge (P2 extra)
    float mob_attack_cooldown = 0.0f;  // punch rate limit (P2 extra)
    float mob_hurt_cooldown = 0.0f;    // creature hits on us (P2 extra)
    Vec3 last_feet{};           // for footstep distance tracking
    float step_distance = 0.0f;
    bool inventory_open = false;  // E-key inventory overlay (P2)
    std::optional<RaycastHit> current_target;
    std::string feedback_text;
    bool quit = false;

    // Drowning respawn: back on the surface above the death spot, grounded.
    const auto respawn_player = [&session, &feedback_text]() {
        const Vec3 pos = session->player.position();
        const cubestead::game::World& world = session->streamer.world();
        const int bx = static_cast<int>(std::floor(pos.x));
        const int bz = static_cast<int>(std::floor(pos.z));
        float feet_y = static_cast<float>(cubestead::game::kChunkHeight - 1);
        for (int y = cubestead::game::kChunkHeight - 1; y >= 0; --y) {
            if (cubestead::game::block_props(
                    world.block_at_world(bx, y, bz))
                    .solid) {
                feet_y = static_cast<float>(y + 1);
                break;
            }
        }
        session->player.set_flying(false);
        session->player.respawn_at(Vec3{pos.x, feet_y, pos.z});
        feedback_text =
            session->player.death_cause() == Player::DeathCause::Fall
                ? "You took a nasty fall - back on your feet."
            : session->player.death_cause() == Player::DeathCause::Mob
                ? "The creature got you - back on your feet."
                : "You drowned - back on dry land.";
    };

    // Ambient soundscape (P2 extra): wind rises with altitude/speed,
    // water laps when in or beside water, birdsong by day; submersion
    // muffles it all via the director.
    const auto apply_ambient = [&session, &sfx](float dt) {
        const Vec3 pos = session->player.position();
        const Vec3 vel = session->player.velocity();
        const float speed =
            std::sqrt(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
        const float altitude =
            std::clamp((pos.y - 50.0f) / 70.0f, 0.0f, 1.0f);
        const float speed01 = std::clamp(speed / 10.0f, 0.0f, 1.0f);
        cubestead::game::AmbientState state{};
        state.daylight = session->day_cycle.daylight();
        state.wind_base = std::clamp(
            0.15f + altitude * 0.65f + speed01 * 0.2f +
                session->weather.rain_amount() * 0.25f,
            0.0f, 1.0f);
        state.near_water =
            session->player.in_water() || session->player.eye_submerged();
        state.submerged = session->player.eye_submerged();
        const cubestead::game::AmbientLevels levels =
            session->ambient.update(dt, state);
        sfx.set_wind_volume(levels.wind_volume);
        sfx.set_water_volume(levels.water_volume);
        if (levels.chirp_now) {
            sfx.play_chirp();
        }
        {
            // Rain is audible everywhere but muffled without open sky.
            const Vec3 eye = session->player.eye_position();
            const int bx = static_cast<int>(std::floor(eye.x));
            const int bz = static_cast<int>(std::floor(eye.z));
            bool exposed = true;
            for (int y = static_cast<int>(std::floor(eye.y)) + 1;
                 y < cubestead::game::kChunkHeight; ++y) {
                if (cubestead::game::block_props(
                        session->streamer.world().block_at_world(bx, y, bz))
                        .opaque) {
                    exposed = false;
                    break;
                }
            }
            sfx.set_rain_volume(session->weather.rain_amount() *
                                (exposed ? 1.0f : 0.12f));
        }
        sfx.update_ambient();
    };

    const auto service_streamer = [&session]() {
        cubestead::game::StreamerUpdate streamed =
            session->streamer.update(focus_chunk(session->player));
        for (const ChunkCoord coord : streamed.unloaded) {
            session->renderer.remove_chunk(coord);
        }
        for (auto& harvested : streamed.ready) {
            session->renderer.upload_chunk(harvested.coord, std::move(harvested.mesh));
        }
    };

    const auto save_session = [&]() -> bool {
        SaveData data;
        data.world_name = session->world_name;
        data.seed = session->seed;
        data.player_position = session->player.position();
        data.yaw_degrees = session->player.yaw_degrees();
        data.pitch_degrees = session->player.pitch_degrees();
        data.hotbar_index =
            static_cast<unsigned int>(session->hotbar.selected_index());
        data.hotbar_slots = session->hotbar.slots();
        data.day_phase = session->day_cycle.phase;
        data.settings = settings;
        data.edited_chunks = session->streamer.edited_chunks();
        if (!save_game(kSavePath, data)) {
            return false;
        }
        existing_save = std::move(data);
        session->unsaved_edits = false;
        return true;
    };

    const auto enter_playing = [&]() {
        state = AppState::Playing;
        physics_accumulator = 0.0f;
        session->player.snap_render_state();  // no swoop after menus
        inventory_open = false;
        last_feet = session->player.position();
        step_distance = 0.0f;
        feedback_text.clear();
        DisableCursor();
    };

    while (!quit && !window.should_close()) {
        const float delta = std::min(GetFrameTime(), kMaxDeltaSeconds);
        fps.add_frame(delta);
        current_target.reset();
        // Render-interpolation alpha (P2): 1.0 renders the latest physics
        // state; the Playing branch refines it to the fraction of a step
        // accumulated past the last executed step.
        float render_alpha = 1.0f;

        if (state == AppState::Title) {
            // Slow panorama behind the menu; chunks keep streaming.
            session->player.add_rotation(delta * 3.0f, 0.0f);
            session->cloud_drift_cells +=
                delta * cubestead::game::kCloudDriftCellsPerSecond;
            session->weather.update(delta);
            apply_ambient(delta);
            service_streamer();
            handle_field_input(focused_field, name_text, seed_text);
            if (IsKeyPressed(KEY_ESCAPE)) {
                quit = true;
            }
        } else if (state == AppState::Playing) {
            if (inventory_open) {
                // Frozen behind the overlay (streaming continues below);
                // E/Esc closes here, tile clicks in the HUD pass.
                if (IsKeyPressed(KEY_E) || IsKeyPressed(KEY_ESCAPE)) {
                    inventory_open = false;
                    DisableCursor();
                }
            } else if (IsKeyPressed(KEY_ESCAPE)) {
                state = AppState::Paused;
                EnableCursor();
            } else {
                const Vector2 mouse = GetMouseDelta();
                session->player.add_rotation(mouse.x * settings.mouse_sensitivity,
                                             -mouse.y * settings.mouse_sensitivity);

                // Fixed-step physics: advance the simulation in 1/60 s steps
                // regardless of render framerate (capped; excess dropped).
                const PlayerInput input = read_input();
                physics_accumulator += delta;
                int steps = 0;
                while (physics_accumulator >= Player::kFixedStep &&
                       steps < kMaxPhysicsStepsPerFrame) {
                    session->player.step(Player::kFixedStep, input,
                                         session->streamer.world());
                    physics_accumulator -= Player::kFixedStep;
                    ++steps;
                }
                if (steps == kMaxPhysicsStepsPerFrame) {
                    physics_accumulator = 0.0f;
                    render_alpha = 1.0f;  // backlog dropped: show latest
                } else {
                    render_alpha = physics_accumulator / Player::kFixedStep;
                }
                // Landing effects (before any respawn moves the player):
                // dust puff in the ground block's colours + a thud scaled
                // by impact speed.
                if (const float impact =
                        session->player.consume_landing_impact();
                    impact >= 5.0f) {
                    const float strength =
                        std::clamp((impact - 5.0f) / 25.0f, 0.0f, 1.0f);
                    const Vec3 feet = session->player.position();
                    const int gx = static_cast<int>(std::floor(feet.x));
                    const int gz = static_cast<int>(std::floor(feet.z));
                    const int gy =
                        static_cast<int>(std::floor(feet.y - 0.05f));
                    BlockType ground = session->streamer.world().block_at_world(
                        gx, gy, gz);
                    if (ground == BlockType::Air) {
                        ground = BlockType::Dirt;
                    }
                    session->particles.spawn_landing_dust(
                        Vec3{feet.x, feet.y + 0.12f, feet.z}, ground, strength);
                    sfx.play_land(strength);
                }
                if (session->player.dead()) {
                    respawn_player();
                }

                session->day_cycle.advance(delta);  // the sun marches on
                session->cloud_drift_cells +=
                    delta * cubestead::game::kCloudDriftCellsPerSecond;
                session->particles.update(delta);
                session->mobs.update(delta, session->streamer.world(),
                                     session->player.position(),
                                     session->day_cycle.daylight());
                {
                    // Hostile contact (P2 extra): a zombie touching the
                    // player bites, on a cooldown so it is not a bleed.
                    mob_hurt_cooldown =
                        std::max(0.0f, mob_hurt_cooldown - delta);
                    if (mob_hurt_cooldown <= 0.0f) {
                        const Vec3 pf = session->player.position();
                        for (const cubestead::game::Mob& mob :
                             session->mobs.mobs()) {
                            if (mob.kind != cubestead::game::MobKind::Zombie) {
                                continue;
                            }
                            const float dx = mob.feet.x - pf.x;
                            const float dz = mob.feet.z - pf.z;
                            const bool overlaps_y =
                                mob.feet.y < pf.y + Player::kHeight &&
                                mob.feet.y + cubestead::game::kMobHeight >
                                    pf.y;
                            if (overlaps_y && dx * dx + dz * dz < 1.21f) {
                                session->player.damage_from_mob(3.0f);
                                mob_hurt_cooldown = 0.9f;
                                sfx.play_land(0.55f);
                                break;
                            }
                        }
                    }
                }
                {
                    const Vec3 vm_vel = session->player.velocity();
                    session->viewmodel.update(
                        delta,
                        std::sqrt(vm_vel.x * vm_vel.x + vm_vel.z * vm_vel.z),
                        session->player.on_ground());
                }
                session->weather.update(delta);
                apply_ambient(delta);

                // Footsteps: every ~2.2 blocks travelled while grounded.
                const Vec3 feet_now = session->player.position();
                if (session->player.on_ground()) {
                    const float dx = feet_now.x - last_feet.x;
                    const float dz = feet_now.z - last_feet.z;
                    step_distance += std::sqrt(dx * dx + dz * dz);
                    if (step_distance > 2.2f) {
                        sfx.play_step();
                        step_distance = 0.0f;
                    }
                } else {
                    step_distance = 0.0f;
                }
                last_feet = feet_now;

                // Block targeting + editing (M4): DDA raycast from the eye,
                // up to kEditReach blocks. Wheel/number keys pick the block
                // to place; left click breaks, right click places. Edits
                // record into the persistence overlay and invalidate meshes.
                current_target = raycast_from_eye(
                    session->streamer.world(), session->player.eye_position(),
                    session->player.forward());
                const float wheel = GetMouseWheelMove();
                if (wheel != 0.0f) {
                    session->hotbar.select_relative(static_cast<int>(wheel));
                }
                for (int slot = 0; slot < static_cast<int>(kHotbarSlotCount);
                     ++slot) {
                    if (IsKeyPressed(KEY_ONE + slot)) {
                        session->hotbar.select(static_cast<std::size_t>(slot));
                    }
                }
                // Hold-to-mine (P2 extra): progress tracks the targeted
                // cell while LMB is held; broke_now fires on completion
                // (instant for soft blocks). Repeated viewmodel chops and
                // a tick per crack stage sell the effort.
                bool broke_now = false;
                mob_attack_cooldown =
                    std::max(0.0f, mob_attack_cooldown - delta);
                {
                    cubestead::game::MineTarget mine_target{};
                    // Combat (P2 extra): aiming at a mob turns LMB into
                    // a punch — mining pauses while a mob is targeted,
                    // hits knock it back, and repeat punches kill it.
                    const int mob_index = session->mobs.raycast_mob(
                        session->player.eye_position(),
                        session->player.forward(), 6.0f);
                    const bool attacking_mob = mob_index >= 0 &&
                        IsMouseButtonDown(MOUSE_BUTTON_LEFT);
                    if (attacking_mob && mob_attack_cooldown <= 0.0f) {
                        const std::size_t hit_index =
                            static_cast<std::size_t>(mob_index);
                        const cubestead::game::MobKind mob_kind =
                            session->mobs.mobs()[hit_index].kind;
                        const Vec3 mob_centre =
                            session->mobs.mobs()[hit_index].centre();
                        Vec3 knock = session->player.forward();
                        knock.y = 0.0f;
                        knock = normalized(knock) * 7.0f;
                        knock.y = 4.0f;
                        const bool killed = session->mobs.damage_mob(
                            hit_index, 6.0f, knock);
                        session->viewmodel.trigger_swing();
                        sfx.play_land(0.35f);
                        if (killed) {
                            sfx.play_break();
                            if (mob_kind == cubestead::game::MobKind::Pig) {
                                session->particles.spawn_coloured_burst(
                                    mob_centre, 238, 165, 175);
                            } else if (mob_kind ==
                                       cubestead::game::MobKind::Zombie) {
                                session->particles.spawn_coloured_burst(
                                    mob_centre, 96, 138, 74);
                            } else {
                                session->particles.spawn_coloured_burst(
                                    mob_centre, 238, 238, 235);
                            }
                        }
                        mob_attack_cooldown = 0.45f;
                    }
                    if (!attacking_mob && current_target &&
                        current_target->hit) {
                        mine_target.valid = true;
                        mine_target.x = current_target->block_x;
                        mine_target.y = current_target->block_y;
                        mine_target.z = current_target->block_z;
                        mine_target.type =
                            session->streamer.world().block_at_world(
                                mine_target.x, mine_target.y, mine_target.z);
                    }
                    broke_now = session->mining.update(
                        delta, IsMouseButtonDown(MOUSE_BUTTON_LEFT),
                        mine_target);
                    if (session->mining.progress() > 0.0f) {
                        if (session->viewmodel.swing_t() >= 1.0f) {
                            session->viewmodel.trigger_swing();
                        }
                        const int stage = session->mining.crack_stage();
                        if (stage > last_crack_stage) {
                            sfx.play_mine_tick();
                        }
                        last_crack_stage = stage;
                    } else {
                        last_crack_stage = -1;
                    }
                }
                if (current_target->hit) {
                    BlockEditResult edit;
                    bool edit_is_break = false;
                    if (broke_now) {
                        edit = break_block(session->streamer.world(), *current_target);
                        edit_is_break = true;
                    } else if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
                        edit = place_block(session->streamer.world(), *current_target,
                                           session->hotbar.selected_block(),
                                           session->player);
                    }
                    if (edit.changed) {
                        if (edit_is_break) {
                            sfx.play_break();
                        } else {
                            sfx.play_place();
                        }
                        const Vec3 edit_centre{
                            static_cast<float>(edit.block_x) + 0.5f,
                            static_cast<float>(edit.block_y) + 0.5f,
                            static_cast<float>(edit.block_z) + 0.5f};
                        if (edit_is_break) {
                            session->particles.spawn_block_break(edit_centre,
                                                                 edit.previous);
                        } else {
                            session->particles.spawn_block_place(edit_centre,
                                                                 edit.current);
                        }
                        session->viewmodel.trigger_swing();
                        session->streamer.record_edit(edit.chunk);
                        session->unsaved_edits = true;
                        for (const ChunkCoord coord : affected_chunks(
                                 edit.block_x, edit.block_z,
                                 block_change_affects_light(edit.previous,
                                                            edit.current))) {
                            session->streamer.invalidate_chunk(coord);
                        }
                    }
                }
                if (IsKeyPressed(KEY_F)) {
                    session->player.set_flying(!session->player.flying());
                }
                if (IsKeyPressed(KEY_E)) {
                    inventory_open = true;
                    EnableCursor();
                }
            }
            service_streamer();
        } else {  // Paused: world keeps streaming behind the menu
            session->streamer.set_render_radius(settings.render_radius);
            session->player.set_fov_degrees(settings.fov_degrees);
            service_streamer();
            if (IsKeyPressed(KEY_ESCAPE)) {
                enter_playing();
            }
        }

        const float aspect = static_cast<float>(window.width()) /
                             static_cast<float>(window.height());
        const Player::RenderPose pose =
            session->player.render_pose(render_alpha);
        // Underwater murk: a short far plane clips distant chunks into
        // the blue clear colour below (see underwater_sky).
        const bool submerged = session->player.eye_submerged();
        // Open sky above the rendered eye? Gates visible rain streaks.
        const bool sky_exposed = [&session, &pose]() {
            const int bx = static_cast<int>(std::floor(pose.eye.x));
            const int bz = static_cast<int>(std::floor(pose.eye.z));
            for (int y = static_cast<int>(std::floor(pose.eye.y)) + 1;
                 y < cubestead::game::kChunkHeight; ++y) {
                if (cubestead::game::block_props(
                        session->streamer.world().block_at_world(bx, y, bz))
                        .opaque) {
                    return false;
                }
            }
            return true;
        }();
        const Frustum frustum = Frustum::from_camera(
            pose.eye, pose.forward, pose.right, pose.up,
            session->player.render_fov_degrees(), aspect, /*near_plane=*/0.1f,
            /*far_plane=*/submerged ? 16.0f : 220.0f);

        {
            Color tint = to_raylib_color(session->day_cycle.sun_tint());
            if (!submerged) {  // rain dims the scene under grey skies
                const float dim =
                    1.0f - 0.22f * session->weather.rain_amount();
                tint.r = static_cast<unsigned char>(tint.r * dim);
                tint.g = static_cast<unsigned char>(tint.g * dim);
                tint.b = static_cast<unsigned char>(tint.b * dim);
            }
            session->renderer.set_tint(tint);
        }
        SkyColor sky = session->day_cycle.sky_color();
        if (!submerged && session->weather.rain_amount() > 0.0f) {
            const float rain_mix = session->weather.rain_amount() * 0.55f;
            const SkyColor grey{0.32f, 0.40f, 0.52f};
            sky = SkyColor{sky.r + (grey.r - sky.r) * rain_mix,
                           sky.g + (grey.g - sky.g) * rain_mix,
                           sky.b + (grey.b - sky.b) * rain_mix};
        }
        window.begin_frame(submerged ? to_raylib_color(underwater_sky(sky))
                                     : to_raylib_color(sky));
        BeginMode3D(
            to_raylib_camera(pose, session->player.render_fov_degrees()));
        session->renderer.draw(frustum, pose.eye, pose.forward);
        draw_mobs(session->mobs.mobs(),
                  to_raylib_color(session->day_cycle.sun_tint()));
        if (current_target && current_target->hit) {
            DrawCubeWires(Vector3{static_cast<float>(current_target->block_x) + 0.5f,
                                  static_cast<float>(current_target->block_y) + 0.5f,
                                  static_cast<float>(current_target->block_z) + 0.5f},
                          1.002f, 1.002f, 1.002f, Color{25, 25, 25, 255});
        }
        if (current_target && current_target->hit &&
            session->mining.crack_stage() >= 0) {
            draw_crack_overlay(crack_texture.id, current_target->block_x,
                               current_target->block_y,
                               current_target->block_z,
                               session->mining.crack_stage());
        }
        if (!submerged) {
            draw_sky_bodies(pose.eye, pose.right, pose.up, session->stars,
                            session->day_cycle,
                            to_raylib_color(session->day_cycle.sun_tint()),
                            static_cast<float>(GetTime()));
        }
        draw_cloud_layer(static_cast<std::uint32_t>(session->seed),
                         session->cloud_drift_cells, pose.eye,
                         to_raylib_color(session->day_cycle.sun_tint()));
        if (session->weather.rain_amount() > 0.01f) {
            draw_rain(cubestead::game::build_rain_drops(
                          static_cast<std::uint32_t>(session->seed),
                          static_cast<int>(std::floor(pose.eye.x)),
                          static_cast<int>(std::floor(pose.eye.y)),
                          static_cast<int>(std::floor(pose.eye.z)),
                          session->weather.rain_amount(),
                          static_cast<float>(GetTime()), sky_exposed),
                      pose.right,
                      to_raylib_color(session->day_cycle.sun_tint()));
        }
        draw_particles(session->particles, pose.right, pose.up,
                       to_raylib_color(session->day_cycle.sun_tint()));
        if (state == AppState::Playing && !inventory_open) {
            draw_viewmodel(session->hotbar.selected_block(),
                           session->renderer.texture_id(), pose.eye,
                           pose.right, pose.up, pose.forward,
                           session->viewmodel.pose(
                               static_cast<float>(GetTime())),
                           to_raylib_color(session->day_cycle.sun_tint()));
        }
        EndMode3D();
        if (submerged) {
            // Murk overlay dims the clipped-distance view into fog.
            DrawRectangle(0, 0, window.width(), window.height(),
                          Color{8, 36, 84, 92});
        }

        if (state == AppState::Playing && !inventory_open) {
            const Vec3 pos = session->player.position();
            const Vec3 vel = session->player.velocity();
            const float speed =
                std::sqrt(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
            const int radius = session->streamer.render_radius();
            const std::size_t wanted_chunks =
                static_cast<std::size_t>((2 * radius + 1) * (2 * radius + 1));
            char stats_text[192];
            std::snprintf(stats_text, sizeof(stats_text),
                          "Chunks %zu/%zu drawn %zu, faces %zu, loading %zu, "
                          "edits %zu",
                          session->renderer.chunk_count(), wanted_chunks,
                          session->renderer.last_drawn_count(),
                          session->renderer.total_faces(),
                          session->streamer.inflight_count(),
                          session->streamer.edited_chunk_count());
            const char* move_state =
                session->player.flying()
                    ? "flying"
                    : (session->player.in_water()
                           ? "swimming"
                           : (session->player.on_ground() ? "grounded"
                                                          : "airborne"));
            char player_text[192];
            const int clock_minutes = session->day_cycle.minute_of_day();
            std::snprintf(player_text, sizeof(player_text),
                          "Pos %.1f %.1f %.1f  %s  speed %.1f  %02d:%02d%s",
                          pos.x, pos.y, pos.z, move_state, speed,
                          clock_minutes / 60, clock_minutes % 60,
                          session->unsaved_edits ? "  *unsaved" : "");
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
                const char* selected_name =
                    block_name(session->hotbar.selected_block());
                const int name_width = MeasureText(selected_name, 16);
                DrawText(selected_name, (window.width() - name_width) / 2,
                         hotbar_y - 22, 16, kTextColor);
                for (std::size_t i = 0; i < kHotbarSlotCount; ++i) {
                    const int slot_x = hotbar_x +
                                       static_cast<int>(i) * (kSlotSize + kSlotGap);
                    const bool selected = i == session->hotbar.selected_index();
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
                                  block_name(session->hotbar.block_at(i)));
                    const int label_width = MeasureText(slot_label, 10);
                    DrawText(slot_label, slot_x + (kSlotSize - label_width) / 2,
                             hotbar_y + kSlotSize / 2 - 5, 10, kTextColor);
                }

                // Breath bubbles (10 pips) while air is below full; health
                // hearts appear once drowning damage has bitten.
                if (session->player.eye_submerged() ||
                    session->player.air_fraction() < 1.0f) {
                    const int bubbles = 10;
                    const float fraction = session->player.air_fraction();
                    const int bubble_y = hotbar_y - 46;
                    int bubble_x =
                        (window.width() - (bubbles * 22 - 6)) / 2;
                    for (int i = 0; i < bubbles; ++i) {
                        const bool filled =
                            fraction > (static_cast<float>(i) + 0.5f) /
                                           static_cast<float>(bubbles);
                        const Color fill =
                            filled ? Color{140, 210, 255, 255}
                                   : Color{20, 30, 45, 160};
                        DrawCircle(bubble_x + 8, bubble_y + 8, 7.0f, fill);
                        DrawCircleLines(bubble_x + 8, bubble_y + 8, 7.0f,
                                        Color{220, 240, 255, 255});
                        bubble_x += 22;
                    }
                }
                if (session->player.health() < Player::kMaxHealth) {
                    const int hearts = 10;  // 2 hp per heart
                    const float hp = session->player.health();
                    const int hearts_y = hotbar_y - 74;
                    int heart_x =
                        (window.width() - (hearts * 22 - 6)) / 2;
                    constexpr int kPx = 2;
                    const char* const rows[6] = {" XX XX ", "XXXXXXX",
                                                 "XXXXXXX", " XXXXX ",
                                                 "  XXX  ", "   X   "};
                    for (int i = 0; i < hearts; ++i) {
                        const float heart_hp = std::clamp(
                            hp - static_cast<float>(i) * 2.0f, 0.0f, 2.0f);
                        const Color fill =
                            heart_hp >= 2.0f ? Color{230, 60, 60, 255}
                            : heart_hp >= 1.0f ? Color{200, 90, 80, 255}
                                               : Color{60, 25, 25, 255};
                        for (int r = 0; r < 6; ++r) {
                            for (int c = 0; c < 7; ++c) {
                                if (rows[r][c] == 'X') {
                                    DrawRectangle(heart_x + c * kPx,
                                                  hearts_y + r * kPx, kPx, kPx,
                                                  fill);
                                }
                            }
                        }
                        heart_x += 22;
                    }
                }
            }

            DrawText("Cubestead (M6) - WASD walk, Space jump, Shift sprint, "
                     "LMB break, RMB place, 1-9/wheel block, E inventory, F fly, Esc pause",
                     12, window.height() - 28, 16, kTextColor);
        } else if (state == AppState::Playing) {
            // Inventory open (P2): pick a block for the selected slot.
            if (const std::optional<BlockType> picked = draw_inventory_ui(
                    window.width(), window.height(),
                    session->hotbar.selected_index())) {
                session->hotbar.set_slot(session->hotbar.selected_index(), *picked);
                session->unsaved_edits = true;
                inventory_open = false;
                DisableCursor();
            }
        } else if (state == AppState::Paused) {
            const PauseAction action = draw_pause_ui(
                window.width(), window.height(), *session, settings, feedback_text);
            if (action == PauseAction::Resume) {
                enter_playing();
            } else if (action == PauseAction::Save) {
                feedback_text = save_session() ? "Saved." : "Save failed!";
            } else if (action == PauseAction::SaveAndTitle) {
                if (save_session()) {
                    state = AppState::Title;
                    EnableCursor();
                    focused_field = TextField::None;
                    name_text = session->world_name;
                    seed_text = std::to_string(session->seed);
                    feedback_text = "Saved.";
                } else {
                    feedback_text = "Save failed!";
                }
            }
        } else {  // Title
            const TitleAction action =
                draw_title_ui(window.width(), window.height(), existing_save, name_text,
                              seed_text, focused_field, feedback_text);
            if (action == TitleAction::Quit) {
                quit = true;
            } else if (action == TitleAction::Play) {
                const int seed = parse_seed(seed_text);
                if (session->seed != seed) {
                    session = std::make_unique<Session>(seed, std::nullopt, settings);
                }
                session->world_name = name_text.empty() ? "My World" : name_text;
                session->streamer.set_render_radius(settings.render_radius);
                session->player.set_fov_degrees(settings.fov_degrees);
                enter_playing();
            } else if (action == TitleAction::Continue && existing_save) {
                settings = existing_save->settings;
                session = std::make_unique<Session>(
                    static_cast<int>(existing_save->seed), existing_save, settings);
                name_text = session->world_name;
                seed_text = std::to_string(session->seed);
                enter_playing();
            }
        }
        window.end_frame();
    }

    // Safety net: closing the window with unsaved edits still saves.
    if (session && session->unsaved_edits) {
        (void)save_session();
    }
    UnloadTexture(crack_texture);
    return 0;
}  // ~Session (streamer workers, then renderer GPU meshes), ~Window (RAII).
