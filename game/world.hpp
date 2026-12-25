#pragma once

// The loaded portion of the world: block data for the chunks around the
// player. Chunks are generated from the world's seed on demand and unloaded
// again when the player moves away, which is what bounds memory (M2): the
// streamer keeps at most a (2*radius+1)^2 square of chunks.
//
// This class is main-thread state. Workers never touch a World: they
// generate chunks from WorldGenParams and the main thread inserts the
// results here (see chunk_streamer.cpp).

#include <cstddef>
#include <unordered_map>
#include <vector>

#include "block.hpp"
#include "chunk.hpp"
#include "worldgen.hpp"

namespace cubestead::game {

struct ChunkCoordHash {
    [[nodiscard]] std::size_t operator()(const ChunkCoord& coord) const noexcept {
        // Splitmix-style mix of the two coordinates.
        std::size_t h = static_cast<std::size_t>(coord.x) * 0x9E3779B97F4A7C15ull;
        h ^= static_cast<std::size_t>(coord.z) + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        h ^= h >> 29;
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 32;
        return h;
    }
};

class World {
public:
    explicit World(WorldGenerator generator);

    [[nodiscard]] const WorldGenerator& generator() const noexcept { return generator_; }

    [[nodiscard]] bool has_chunk(ChunkCoord coord) const;
    [[nodiscard]] const Chunk* find_chunk(ChunkCoord coord) const;
    [[nodiscard]] Chunk* find_chunk(ChunkCoord coord);

    // Returns the loaded chunk at `coord`, generating it from the seed if
    // it is not loaded yet.
    Chunk& ensure_chunk(ChunkCoord coord);

    // Inserts (or replaces) a chunk, keyed by the chunk's own coordinate.
    const Chunk& insert_chunk(Chunk chunk);

    // Removes a chunk. Returns false when it was not loaded.
    bool unload_chunk(ChunkCoord coord);

    // Removes every chunk more than `radius` (Chebyshev distance) from
    // `center`. Returns how many chunks were removed.
    std::size_t unload_far(ChunkCoord center, int radius);

    [[nodiscard]] std::size_t chunk_count() const noexcept { return chunks_.size(); }
    [[nodiscard]] std::vector<ChunkCoord> chunk_coords() const;

    // Block at a world position. Air when the position's chunk is not
    // loaded, or when y is outside [0, kChunkHeight).
    [[nodiscard]] BlockType block_at_world(int world_x, int world_y,
                                           int world_z) const;

    // Writes a block in a loaded chunk. Returns false without generating
    // anything when the chunk is not loaded (editing only happens near the
    // player, whose chunks are loaded by definition).
    bool set_block_world(int world_x, int world_y, int world_z, BlockType block);

private:
    WorldGenerator generator_;
    std::unordered_map<ChunkCoord, Chunk, ChunkCoordHash> chunks_;
};

}  // namespace cubestead::game
