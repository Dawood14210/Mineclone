#pragma once

// World persistence (PRD P1): seed, world name, player transform, hotbar
// selection, settings, and the full block data of every chunk the player
// has edited ("modified chunks"). Terrain itself is never stored: it is a
// pure function of the seed, so on load the streamer regenerates it and
// the edited chunks (see ChunkStreamer::set_edited_chunks) replace the
// generated blocks for their coords.
//
// Binary format v1 (all little-endian-host native PODs, written plainly):
//   char[4] magic "CUBE", uint32 version (= 1)
//   uint32 name_length, name bytes (no NUL)
//   int32  seed
//   float[5] player x, y, z, yaw_degrees, pitch_degrees
//   uint32 hotbar_index
//   int32  render_radius, float mouse_sensitivity, float fov_degrees
//   uint32 edited_chunk_count
//   per edited chunk: int32 chunk_x, int32 chunk_z, kChunkVolume block
//   bytes (BlockType values; unknown values load as Air)
//
// Loads are defensive: wrong magic/version, implausible counts, or a
// truncated stream all yield std::nullopt instead of partial data.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>

#include "chunk.hpp"
#include "vec3.hpp"
#include "world.hpp"  // ChunkCoordHash

namespace cubestead::game {

struct GameSettings {
    int render_radius = 4;              // chunks (streamer clamps to [1, 8])
    float mouse_sensitivity = 0.15f;    // degrees per pixel
    float fov_degrees = 75.0f;
};

struct SaveData {
    std::string world_name = "My World";
    std::int32_t seed = 1337;
    engine::Vec3 player_position{};
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;
    unsigned int hotbar_index = 0;
    GameSettings settings{};
    // Full block data per edited chunk, keyed by chunk coord.
    std::unordered_map<ChunkCoord, Chunk, ChunkCoordHash> edited_chunks;
};

// Writes `data` to `path` (creating/truncating). Returns false on any I/O
// failure.
[[nodiscard]] bool save_game(const std::filesystem::path& path,
                             const SaveData& data);

// Reads a save written by save_game. Returns std::nullopt when the file is
// missing, has the wrong magic/version, is truncated, or carries
// implausible counts. Out-of-range settings/hotbar values are clamped.
[[nodiscard]] std::optional<SaveData> load_game(
    const std::filesystem::path& path);

[[nodiscard]] bool save_exists(const std::filesystem::path& path);

}  // namespace cubestead::game
