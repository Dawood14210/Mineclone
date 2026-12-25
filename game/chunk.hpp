#pragma once

// A single voxel chunk: 16 x 128 x 16 blocks, one byte per block (PRD P0).
//
// Storage layout is y-major, then z, then x:
//   index(x, y, z) = (y * kChunkDepth + z) * kChunkWidth + x
// Total: 32,768 blocks.
//
// Chunk coordinates can be negative (the world extends in all directions
// from the origin). Converting world -> chunk must use floor division, not
// C++ truncating division: world x = -1 lives in chunk -1 at local x = 15,
// not in chunk 0 at local x = -1.

#include <array>
#include <cstddef>

#include "block.hpp"

namespace cubestead::game {

inline constexpr int kChunkWidth = 16;
inline constexpr int kChunkDepth = 16;
inline constexpr int kChunkHeight = 128;
inline constexpr std::size_t kChunkVolume =
    static_cast<std::size_t>(kChunkWidth) * kChunkHeight * kChunkDepth;

// Floor division by the chunk size: -1 -> -1, -16 -> -1, -17 -> -2.
[[nodiscard]] constexpr int world_to_chunk_coord(int world_coord) noexcept {
    int chunk = world_coord / kChunkWidth;
    if (world_coord % kChunkWidth < 0) {
        --chunk;
    }
    return chunk;
}

// Local coordinate inside a chunk, always in [0, kChunkWidth).
[[nodiscard]] constexpr int chunk_local_coord(int world_coord) noexcept {
    return world_coord - world_to_chunk_coord(world_coord) * kChunkWidth;
}

// World coordinate of a chunk's minimum corner on one axis.
[[nodiscard]] constexpr int chunk_origin_coord(int chunk_coord) noexcept {
    return chunk_coord * kChunkWidth;
}

struct ChunkCoord {
    int x = 0;
    int z = 0;

    friend constexpr bool operator==(const ChunkCoord&, const ChunkCoord&) = default;
};

class Chunk {
public:
    explicit Chunk(ChunkCoord coord = {}) : coord_(coord) {
        blocks_.fill(BlockType::Air);
    }

    [[nodiscard]] ChunkCoord coord() const noexcept { return coord_; }

    [[nodiscard]] const std::array<BlockType, kChunkVolume>& blocks() const noexcept {
        return blocks_;
    }

    friend bool operator==(const Chunk&, const Chunk&) = default;

    [[nodiscard]] static constexpr std::size_t index(int x, int y, int z) noexcept {
        return (static_cast<std::size_t>(y) * kChunkDepth + static_cast<std::size_t>(z)) *
                   kChunkWidth +
               static_cast<std::size_t>(x);
    }

    [[nodiscard]] static constexpr bool in_bounds(int x, int y, int z) noexcept {
        return x >= 0 && x < kChunkWidth && y >= 0 && y < kChunkHeight && z >= 0 &&
               z < kChunkDepth;
    }

    // Block at a *local* position. Out-of-bounds reads return Air: the M1
    // mesher relies on this so border faces of a lone chunk are drawn (in a
    // streamed world, M2+, neighbours come from adjacent chunks instead).
    [[nodiscard]] BlockType get(int x, int y, int z) const noexcept {
        return in_bounds(x, y, z) ? blocks_[index(x, y, z)] : BlockType::Air;
    }

    // Writes a block at a local position. Returns false (and writes nothing)
    // when the position is outside this chunk.
    bool set(int x, int y, int z, BlockType block) noexcept {
        if (!in_bounds(x, y, z)) {
            return false;
        }
        blocks_[index(x, y, z)] = block;
        return true;
    }

    void fill(BlockType block) noexcept { blocks_.fill(block); }

    // True when a world-space (x, z) column falls inside this chunk.
    [[nodiscard]] bool contains_world(int world_x, int world_z) const noexcept {
        return world_to_chunk_coord(world_x) == coord_.x &&
               world_to_chunk_coord(world_z) == coord_.z;
    }

    // Block at a world-space position, or Air when the position is not in
    // this chunk (including y outside [0, kChunkHeight)).
    [[nodiscard]] BlockType block_at_world(int world_x, int world_y,
                                           int world_z) const noexcept {
        if (!contains_world(world_x, world_z)) {
            return BlockType::Air;
        }
        return get(chunk_local_coord(world_x), world_y, chunk_local_coord(world_z));
    }

private:
    ChunkCoord coord_{};
    std::array<BlockType, kChunkVolume> blocks_{};
};

}  // namespace cubestead::game
