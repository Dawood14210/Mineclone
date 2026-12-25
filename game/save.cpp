#include "save.hpp"

#include <array>
#include <cstring>
#include <fstream>
#include <system_error>
#include <utility>

namespace cubestead::game {
namespace {

constexpr std::array<char, 4> kSaveMagic{'C', 'U', 'B', 'E'};
constexpr std::uint32_t kSaveVersion = 3u;        // written today
constexpr std::uint32_t kOldestSaveVersion = 1u;  // still readable
constexpr std::uint32_t kMaxNameLength = 256u;
constexpr std::uint32_t kMaxEditedChunks = 100000u;

template <typename T>
bool write_pod(std::ofstream& out, const T& value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(T));
    return static_cast<bool>(out);
}

template <typename T>
bool read_pod(std::ifstream& in, T& value) {
    in.read(reinterpret_cast<char*>(&value), sizeof(T));
    return static_cast<bool>(in);
}

[[nodiscard]] float clamp_float(float value, float lo, float hi) noexcept {
    return value < lo ? lo : (value > hi ? hi : value);
}

}  // namespace

bool save_game(const std::filesystem::path& path, const SaveData& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write(kSaveMagic.data(), static_cast<std::streamsize>(kSaveMagic.size()));

    const std::uint32_t name_length =
        static_cast<std::uint32_t>(data.world_name.size());
    const float position_values[5] = {data.player_position.x,
                                      data.player_position.y,
                                      data.player_position.z,
                                      data.yaw_degrees, data.pitch_degrees};
    bool ok = write_pod(out, kSaveVersion) && write_pod(out, name_length);
    if (ok && name_length > 0u) {
        out.write(data.world_name.data(),
                  static_cast<std::streamsize>(name_length));
        ok = static_cast<bool>(out);
    }
    ok = ok && write_pod(out, data.seed);
    for (const float value : position_values) {
        ok = ok && write_pod(out, value);
    }
    ok = ok && write_pod(out, data.hotbar_index);
    for (const BlockType slot : data.hotbar_slots) {
        ok = ok && write_pod(out, static_cast<std::uint32_t>(slot));
    }
    ok = ok && write_pod(out, data.settings.render_radius);
    ok = ok && write_pod(out, data.settings.mouse_sensitivity);
    ok = ok && write_pod(out, data.settings.fov_degrees);
    ok = ok && write_pod(out, data.day_phase);
    const std::uint32_t edited_count =
        static_cast<std::uint32_t>(data.edited_chunks.size());
    ok = ok && write_pod(out, edited_count);

    for (const auto& [coord, chunk] : data.edited_chunks) {
        ok = ok && write_pod(out, coord.x) && write_pod(out, coord.z);
        if (ok) {
            const auto& blocks = chunk.blocks();
            out.write(reinterpret_cast<const char*>(blocks.data()),
                      static_cast<std::streamsize>(blocks.size()));
            ok = static_cast<bool>(out);
        }
        if (!ok) {
            break;
        }
    }
    out.flush();
    return ok && static_cast<bool>(out);
}

std::optional<SaveData> load_game(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }

    std::array<char, 4> magic{};
    in.read(magic.data(), static_cast<std::streamsize>(magic.size()));
    if (!in || magic != kSaveMagic) {
        return std::nullopt;
    }

    std::uint32_t version = 0;
    std::uint32_t name_length = 0;
    if (!read_pod(in, version) || version < kOldestSaveVersion ||
        version > kSaveVersion || !read_pod(in, name_length) ||
        name_length > kMaxNameLength) {
        return std::nullopt;
    }

    SaveData data;
    if (name_length > 0u) {
        std::string name(name_length, '\0');
        in.read(name.data(), static_cast<std::streamsize>(name_length));
        if (!in) {
            return std::nullopt;
        }
        data.world_name = std::move(name);
    }

    float position_values[5] = {};
    if (!read_pod(in, data.seed)) {
        return std::nullopt;
    }
    for (float& value : position_values) {
        if (!read_pod(in, value)) {
            return std::nullopt;
        }
    }
    data.player_position = engine::Vec3{position_values[0], position_values[1],
                                        position_values[2]};
    data.yaw_degrees = position_values[3];
    data.pitch_degrees = position_values[4];

    if (!read_pod(in, data.hotbar_index)) {
        return std::nullopt;
    }
    if (version >= 2u) {
        // Hotbar contents (v2+). Invalid entries keep the factory default
        // already in `data` (SaveData's member initializer).
        for (std::size_t i = 0; i < kHotbarSlotCount; ++i) {
            std::uint32_t raw = 0;
            if (!read_pod(in, raw)) {
                return std::nullopt;
            }
            if (raw >= 1u &&
                raw < static_cast<std::uint32_t>(BlockType::Count)) {
                data.hotbar_slots[i] = static_cast<BlockType>(raw);
            }
        }
    }
    if (!read_pod(in, data.settings.render_radius) ||
        !read_pod(in, data.settings.mouse_sensitivity) ||
        !read_pod(in, data.settings.fov_degrees)) {
        return std::nullopt;
    }
    if (version >= 3u) {
        float phase = 0.0f;
        if (!read_pod(in, phase)) {
            return std::nullopt;
        }
        // Keep only sane phases; anything else restarts at dawn default.
        if (phase >= 0.0f && phase < 1.0f) {
            data.day_phase = phase;
        }
    }
    if (data.hotbar_index >= 9u) {  // 9 hotbar slots; clamp junk values
        data.hotbar_index = 8u;
    }
    data.settings.render_radius =
        data.settings.render_radius < 1   ? 1
        : data.settings.render_radius > 8 ? 8
                                          : data.settings.render_radius;
    data.settings.mouse_sensitivity =
        clamp_float(data.settings.mouse_sensitivity, 0.01f, 2.0f);
    data.settings.fov_degrees = clamp_float(data.settings.fov_degrees, 30.0f, 170.0f);

    std::uint32_t edited_count = 0;
    if (!read_pod(in, edited_count) || edited_count > kMaxEditedChunks) {
        return std::nullopt;
    }
    data.edited_chunks.reserve(edited_count);
    std::array<char, kChunkVolume> raw_blocks{};
    for (std::uint32_t i = 0; i < edited_count; ++i) {
        ChunkCoord coord{};
        if (!read_pod(in, coord.x) || !read_pod(in, coord.z)) {
            return std::nullopt;
        }
        in.read(raw_blocks.data(), static_cast<std::streamsize>(raw_blocks.size()));
        if (!in) {
            return std::nullopt;
        }
        Chunk chunk(coord);
        for (std::size_t b = 0; b < kChunkVolume; ++b) {
            const auto byte = static_cast<unsigned char>(raw_blocks[b]);
            const BlockType block =
                byte < static_cast<unsigned char>(BlockType::Count)
                    ? static_cast<BlockType>(byte)
                    : BlockType::Air;
            // Inverse of Chunk::index(x, y, z) = (y * 16 + z) * 16 + x.
            const int local_x = static_cast<int>(b % kChunkWidth);
            const int local_z = static_cast<int>((b / kChunkWidth) % kChunkDepth);
            const int local_y = static_cast<int>(b / (kChunkWidth * kChunkDepth));
            chunk.set(local_x, local_y, local_z, block);
        }
        data.edited_chunks[coord] = chunk;
    }
    return data;
}

bool save_exists(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_regular_file(path, error);
}

}  // namespace cubestead::game
