#pragma once

// An immutable copy of one chunk plus a one-block halo of its neighbours:
// the exact input the mesher needs. Border faces between two chunks are
// culled correctly when both chunks' border blocks are in the snapshot.
//
// A snapshot owns plain block data (18 x 128 x 18 bytes), so it can be built
// on a worker thread and handed to the mesher without sharing any mutable
// chunk state between threads (PRD rule: workers never read chunk data
// that another thread can change).

#include <array>
#include <cstddef>
#include <functional>

#include "block.hpp"
#include "chunk.hpp"

namespace cubestead::game {

class World;  // full definition only needed by chunk_snapshot.cpp

inline constexpr int kSnapshotWidth = kChunkWidth + 2;    // halo on both sides
inline constexpr int kSnapshotDepth = kChunkDepth + 2;
inline constexpr std::size_t kSnapshotVolume =
    static_cast<std::size_t>(kSnapshotWidth) * kChunkHeight * kSnapshotDepth;

struct ChunkSnapshot {
    ChunkCoord center{};
    // Padded layout: index(px, py, pz) with px/pz in [0, 18). Padded
    // position (1, 1) is the centre chunk's local (0, 0); (0, *) and (17, *)
    // are the halo columns copied from neighbouring chunks.
    std::array<BlockType, kSnapshotVolume> blocks{};

    [[nodiscard]] static constexpr std::size_t index(int px, int py, int pz) noexcept {
        return (static_cast<std::size_t>(py) * kSnapshotDepth +
                static_cast<std::size_t>(pz)) *
                   kSnapshotWidth +
               static_cast<std::size_t>(px);
    }

    [[nodiscard]] static constexpr bool in_padded(int px, int py, int pz) noexcept {
        return px >= 0 && px < kSnapshotWidth && py >= 0 && py < kChunkHeight &&
               pz >= 0 && pz < kSnapshotDepth;
    }

    [[nodiscard]] BlockType get_padded(int px, int py, int pz) const noexcept {
        return in_padded(px, py, pz) ? blocks[index(px, py, pz)] : BlockType::Air;
    }

    // Block at a world position; Air outside the snapshot (or outside the
    // chunk height range).
    [[nodiscard]] BlockType block_at_world(int world_x, int world_y,
                                           int world_z) const noexcept {
        const int px = world_x - (chunk_origin_coord(center.x) - 1);
        const int pz = world_z - (chunk_origin_coord(center.z) - 1);
        return get_padded(px, world_y, pz);
    }
};

// Snapshot of a lone chunk: the halo reads as Air, so border faces are
// drawn (the M1 behaviour, kept for the demo chunk and tests).
[[nodiscard]] ChunkSnapshot make_snapshot_from_chunk(const Chunk& chunk);

// Snapshot filled by sampling `world_block(world_x, world_y, world_z)` over
// the padded area. Sampling happens once, at snapshot creation.
[[nodiscard]] ChunkSnapshot make_snapshot(
    ChunkCoord center,
    const std::function<BlockType(int, int, int)>& world_block);

// Snapshot from the 3x3 neighbourhood of chunks (any of them may be the
// wrong-empty chunk with just Air). `chunks` index is
// (dz + 1) * 3 + (dx + 1) for dx, dz in [-1, 1]; entries are matched to
// positions by their own coordinate, so order does not actually matter.
// The centre entry (index 4) must be the chunk at `center`.
[[nodiscard]] ChunkSnapshot make_snapshot_from_chunks(
    ChunkCoord center, const std::array<Chunk, 9>& chunks);

// Snapshot from the chunks loaded in `world` (Air where chunks are not
// loaded). Callers on the streaming path generate the 3x3 neighbourhood
// first; see chunk_streamer.cpp for the worker-side equivalent.
[[nodiscard]] ChunkSnapshot make_snapshot_from_world(const World& world,
                                                    ChunkCoord center);

}  // namespace cubestead::game
