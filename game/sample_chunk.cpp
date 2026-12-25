#include "sample_chunk.hpp"

namespace cubestead::game {
namespace {

[[nodiscard]] bool in_pond(int x, int z) noexcept {
    return x >= 2 && x <= 5 && z >= 10 && z <= 13;
}

void put(Chunk& chunk, int x, int y, int z, BlockType block) noexcept {
    chunk.set(x, y, z, block);  // demo coordinates are in bounds by construction
}

}  // namespace

Chunk make_demo_chunk() {
    Chunk chunk(ChunkCoord{0, 0});

    // Terrain columns. The surface steps up towards the east (+X) and north
    // (-Z); the pond is dug two blocks below the surrounding grass and
    // filled with water whose top sits flush with that grass (top block at
    // y=62, water surface at y=63). Columns run down to y=0 so the chunk
    // edges show a grass/dirt/stone cutaway.
    for (int z = 0; z < kChunkDepth; ++z) {
        for (int x = 0; x < kChunkWidth; ++x) {
            const bool pond = in_pond(x, z);
            int top = 62 + (x >= 12 ? 1 : 0) + (z <= 3 ? 1 : 0);
            if (pond) {
                top = 60;
            }
            for (int y = 0; y <= top; ++y) {
                BlockType block = BlockType::Stone;
                if (y == top) {
                    block = pond ? BlockType::Sand : BlockType::Grass;
                } else if (y >= top - 3) {
                    block = pond ? BlockType::Sand : BlockType::Dirt;
                }
                put(chunk, x, y, z, block);
            }
            if (pond) {
                put(chunk, x, 61, z, BlockType::Water);
                put(chunk, x, 62, z, BlockType::Water);
            }
        }
    }

    // Plank dock running east from the pond edge, one block above grass.
    for (int x = 6; x <= 9; ++x) {
        for (int z = 11; z <= 12; ++z) {
            put(chunk, x, 63, z, BlockType::Planks);
        }
    }

    // One small tree: 4-block log trunk and a leafy canopy (3x3x2 with a
    // plus-shaped top). Terrain top here is y=62.
    put(chunk, 11, 63, 5, BlockType::Log);
    put(chunk, 11, 64, 5, BlockType::Log);
    put(chunk, 11, 65, 5, BlockType::Log);
    put(chunk, 11, 66, 5, BlockType::Log);
    for (int dy = 67; dy <= 68; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dz = -1; dz <= 1; ++dz) {
                put(chunk, 11 + dx, dy, 5 + dz, BlockType::Leaves);
            }
        }
    }
    put(chunk, 11, 69, 5, BlockType::Leaves);
    put(chunk, 10, 69, 5, BlockType::Leaves);
    put(chunk, 12, 69, 5, BlockType::Leaves);
    put(chunk, 11, 69, 4, BlockType::Leaves);
    put(chunk, 11, 69, 6, BlockType::Leaves);

    // Tiny hut on the north-east high ground (terrain top y=64): plank
    // floor and roof, log corner posts, a doorway gap facing south, and a
    // glass window in the east wall. The interior is hollow.
    for (int x = 13; x <= 15; ++x) {
        for (int z = 1; z <= 3; ++z) {
            put(chunk, x, 65, z, BlockType::Planks);  // floor
            put(chunk, x, 68, z, BlockType::Planks);  // flat roof
        }
    }
    const int kCornerX[2] = {13, 15};
    const int kCornerZ[2] = {1, 3};
    for (int level = 66; level <= 67; ++level) {
        for (int cx : kCornerX) {
            for (int cz : kCornerZ) {
                put(chunk, cx, level, cz, BlockType::Log);
            }
        }
        // South wall (z=3): open doorway at x=14 on the lower level, plank lintel above.
        put(chunk, 14, 67, 3, BlockType::Planks);
        // North wall (z=1) and west wall (x=13): solid planks.
        put(chunk, 14, level, 1, BlockType::Planks);
        put(chunk, 13, level, 2, BlockType::Planks);
        // East wall (x=15): glass window.
        put(chunk, 15, level, 2, BlockType::Glass);
    }

    return chunk;
}

}  // namespace cubestead::game
