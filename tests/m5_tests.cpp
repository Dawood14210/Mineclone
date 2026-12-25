// M5 unit tests: save-file round-trip and corruption handling, plus the
// streamer's edited-chunk persistence overlay (edits survive chunk
// unload/regeneration and a loaded overlay replaces generated blocks).
// Pure logic, headless:
//   ctest --test-dir build

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

#include "block.hpp"
#include "chunk.hpp"
#include "chunk_streamer.hpp"
#include "save.hpp"
#include "vec3.hpp"
#include "worldgen.hpp"

using namespace cubestead::engine;
using namespace cubestead::game;

namespace {

bool is_near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

std::filesystem::path temp_save_path() {
    return std::filesystem::temp_directory_path() / "cubestead_m5_test.bin";
}

SaveData make_sample_save() {
    SaveData data;
    data.world_name = "Test World";
    data.seed = -42;
    data.player_position = Vec3{-3.5f, 64.25f, 12.75f};
    data.yaw_degrees = 33.5f;
    data.pitch_degrees = -12.25f;
    data.hotbar_index = 5u;
    data.hotbar_slots[0] = BlockType::Glass;   // inventory rearrangement
    data.hotbar_slots[4] = BlockType::Stone;
    data.settings.render_radius = 6;
    data.settings.mouse_sensitivity = 0.25f;
    data.settings.fov_degrees = 90.0f;
    data.day_phase = 0.62f;

    Chunk first(ChunkCoord{-2, 3});
    first.set(15, 127, 15, BlockType::Glass);
    first.set(0, 64, 0, BlockType::Water);
    first.set(8, 10, 8, BlockType::Planks);
    data.edited_chunks[first.coord()] = first;

    Chunk second(ChunkCoord{7, -9});
    second.fill(BlockType::Stone);
    second.set(3, 40, 3, BlockType::Air);
    second.set(4, 40, 3, BlockType::Leaves);
    data.edited_chunks[second.coord()] = second;
    return data;
}

bool settle_streamer(ChunkStreamer& streamer, ChunkCoord focus,
                     std::size_t expected_meshed) {
    for (int attempt = 0; attempt < 20000; ++attempt) {
        (void)streamer.update(focus);
        if (streamer.meshed_count() == expected_meshed) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return streamer.meshed_count() == expected_meshed;
}

}  // namespace

TEST_CASE("Save file round-trips seed, player, settings and edited chunks") {
    const std::filesystem::path path = temp_save_path();
    std::error_code ec;
    std::filesystem::remove(path, ec);

    CHECK_FALSE(save_exists(path));
    CHECK_FALSE(load_game(path).has_value());

    const SaveData written = make_sample_save();
    REQUIRE(save_game(path, written));
    REQUIRE(save_exists(path));

    const std::optional<SaveData> loaded = load_game(path);
    REQUIRE(loaded.has_value());
    CHECK(loaded->world_name == "Test World");
    CHECK(loaded->seed == -42);
    CHECK(is_near(loaded->player_position.x, -3.5f));
    CHECK(is_near(loaded->player_position.y, 64.25f));
    CHECK(is_near(loaded->player_position.z, 12.75f));
    CHECK(is_near(loaded->yaw_degrees, 33.5f));
    CHECK(is_near(loaded->pitch_degrees, -12.25f));
    CHECK(loaded->hotbar_index == 5u);
    CHECK(loaded->hotbar_slots == written.hotbar_slots);
    CHECK(loaded->hotbar_slots[0] == BlockType::Glass);
    CHECK(loaded->hotbar_slots[4] == BlockType::Stone);
    CHECK(loaded->settings.render_radius == 6);
    CHECK(is_near(loaded->settings.mouse_sensitivity, 0.25f));
    CHECK(is_near(loaded->settings.fov_degrees, 90.0f));
    CHECK(is_near(loaded->day_phase, 0.62f));

    REQUIRE(loaded->edited_chunks.size() == 2u);
    const auto first = loaded->edited_chunks.find(ChunkCoord{-2, 3});
    REQUIRE(first != loaded->edited_chunks.end());
    CHECK(first->second == written.edited_chunks.at(ChunkCoord{-2, 3}));
    CHECK(first->second.get(15, 127, 15) == BlockType::Glass);
    CHECK(first->second.get(0, 64, 0) == BlockType::Water);
    const auto second = loaded->edited_chunks.find(ChunkCoord{7, -9});
    REQUIRE(second != loaded->edited_chunks.end());
    CHECK(second->second == written.edited_chunks.at(ChunkCoord{7, -9}));
    CHECK(second->second.get(3, 40, 3) == BlockType::Air);
    CHECK(second->second.get(4, 40, 3) == BlockType::Leaves);

    std::filesystem::remove(path, ec);
}

TEST_CASE("Corrupt or truncated save files are rejected") {
    const std::filesystem::path path = temp_save_path();
    std::error_code ec;
    std::filesystem::remove(path, ec);

    // Garbage bytes (wrong magic).
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << "this is not a cubestead save file at all......";
    }
    CHECK_FALSE(load_game(path).has_value());

    // Valid magic, unsupported version.
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        const char magic[4] = {'C', 'U', 'B', 'E'};
        const std::uint32_t version = 999u;
        out.write(magic, sizeof(magic));
        out.write(reinterpret_cast<const char*>(&version), sizeof(version));
    }
    CHECK_FALSE(load_game(path).has_value());

    // A valid save cut in half.
    REQUIRE(save_game(path, make_sample_save()));
    const auto full_size = std::filesystem::file_size(path, ec);
    REQUIRE(!ec);
    std::filesystem::resize_file(path, full_size / 2, ec);
    REQUIRE(!ec);
    CHECK_FALSE(load_game(path).has_value());

    std::filesystem::remove(path, ec);
}

TEST_CASE("Version 1 saves load with default hotbar slots") {
    const std::filesystem::path path = temp_save_path();
    std::error_code ec;
    std::filesystem::remove(path, ec);

    // Hand-written v1 payload: magic, version 1, and NO slot array.
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        const auto put = [&out](const auto& value) {
            out.write(reinterpret_cast<const char*>(&value), sizeof(value));
        };
        const char magic[4] = {'C', 'U', 'B', 'E'};
        out.write(magic, sizeof(magic));
        put(std::uint32_t{1u});            // version 1
        put(std::uint32_t{6u});            // name length
        out.write("Legacy", 6);
        put(std::int32_t{7});              // seed
        put(-1.5f); put(70.0f); put(2.5f); put(45.0f); put(-10.0f);  // x y z yaw pitch
        put(std::uint32_t{3u});            // hotbar index
        put(std::int32_t{4});              // render radius
        put(0.15f);                        // sensitivity
        put(75.0f);                        // fov
        put(std::uint32_t{0u});            // edited chunk count
    }

    const std::optional<SaveData> loaded = load_game(path);
    REQUIRE(loaded.has_value());
    CHECK(loaded->world_name == "Legacy");
    CHECK(loaded->seed == 7);
    CHECK(loaded->hotbar_index == 3u);
    CHECK(is_near(loaded->player_position.x, -1.5f));
    CHECK(is_near(loaded->yaw_degrees, 45.0f));
    CHECK(loaded->hotbar_slots == default_hotbar_slots());
    CHECK(is_near(loaded->day_phase, DayCycle::kStartPhase));  // v1 default

    std::filesystem::remove(path, ec);
}

TEST_CASE("Streamer applies a loaded edited-chunk overlay over generated terrain") {
    WorldGenParams params;
    params.seed = 42;
    ChunkStreamer streamer(params, /*render_radius_chunks=*/1,
                           /*worker_threads=*/2);

    Chunk edited(ChunkCoord{0, 0});
    edited.set(8, 10, 8, BlockType::Glass);  // everything else stays Air
    streamer.set_edited_chunks({{ChunkCoord{0, 0}, edited}});
    CHECK(streamer.edited_chunk_count() == 1u);

    REQUIRE(settle_streamer(streamer, ChunkCoord{0, 0}, 9u));
    CHECK(streamer.world().block_at_world(8, 10, 8) == BlockType::Glass);
    // Generated terrain at this cell would be stone/dirt, not Air: proof
    // the overlay replaced (not merged with) the generated chunk.
    CHECK(streamer.world().block_at_world(8, 5, 8) == BlockType::Air);
}

TEST_CASE("Recorded edits survive chunk unload and regeneration") {
    WorldGenParams params;
    params.seed = 42;
    ChunkStreamer streamer(params, /*render_radius_chunks=*/1,
                           /*worker_threads=*/2);
    REQUIRE(settle_streamer(streamer, ChunkCoord{0, 0}, 9u));

    REQUIRE(streamer.world().set_block_world(8, 10, 8, BlockType::Glass));
    streamer.record_edit(ChunkCoord{0, 0});
    REQUIRE(streamer.edited_chunk_count() == 1u);

    // Walk far away: the chunk unloads (block data leaves the World)...
    (void)streamer.update(ChunkCoord{30, 30});
    CHECK_FALSE(streamer.world().has_chunk(ChunkCoord{0, 0}));

    // ...and back: regeneration must restore the edited block.
    REQUIRE(settle_streamer(streamer, ChunkCoord{0, 0}, 9u));
    CHECK(streamer.world().block_at_world(8, 10, 8) == BlockType::Glass);
}

TEST_CASE("Render radius setter clamps to [1, 8]") {
    ChunkStreamer streamer(WorldGenParams{}, /*render_radius_chunks=*/2,
                           /*worker_threads=*/1);
    CHECK(streamer.render_radius() == 2);
    streamer.set_render_radius(0);
    CHECK(streamer.render_radius() == 1);
    streamer.set_render_radius(99);
    CHECK(streamer.render_radius() == 8);
    streamer.set_render_radius(5);
    CHECK(streamer.render_radius() == 5);
}
