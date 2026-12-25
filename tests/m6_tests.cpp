// M6 unit tests (worldgen part): trees and caves are pure functions of
// (seed, position) — deterministic across chunk generation order, correct
// at chunk borders, and cave carving never touches the surface crust or
// underwater columns. Pure logic, headless:
//   ctest --test-dir build

#include <doctest/doctest.h>

#include <vector>

#include "block.hpp"
#include "chunk.hpp"
#include "worldgen.hpp"

using namespace cubestead::game;

namespace {

// Generates the square of chunks around (0,0) with the given radius and
// answers world-space block queries across them.
struct GeneratedRegion {
    WorldGenerator generator;
    std::vector<Chunk> chunks;

    GeneratedRegion(const WorldGenParams& params, int radius)
        : generator(params) {
        for (int cz = -radius; cz <= radius; ++cz) {
            for (int cx = -radius; cx <= radius; ++cx) {
                chunks.push_back(generator.generate(ChunkCoord{cx, cz}));
            }
        }
    }

    [[nodiscard]] BlockType block_at(int world_x, int world_y, int world_z) const {
        const ChunkCoord want{world_to_chunk_coord(world_x),
                              world_to_chunk_coord(world_z)};
        for (const Chunk& chunk : chunks) {
            if (chunk.coord() == want) {
                return chunk.block_at_world(world_x, world_y, world_z);
            }
        }
        return BlockType::Air;
    }
};

}  // namespace

TEST_CASE("Worldgen is deterministic with trees and caves (M6)") {
    const WorldGenerator generator(WorldGenParams{});
    const Chunk first = generator.generate(ChunkCoord{2, -3});
    const Chunk second = generator.generate(ChunkCoord{2, -3});
    CHECK(first == second);

    // A different seed produces a different chunk.
    WorldGenParams other_params;
    other_params.seed = 42;
    const Chunk other = WorldGenerator(other_params).generate(ChunkCoord{2, -3});
    CHECK_FALSE(first == other);
}

TEST_CASE("Trees grow on grass land with logs and leaf canopies") {
    WorldGenParams params;
    params.seed = 1337;
    const GeneratedRegion region(params, /*radius=*/2);

    std::size_t logs = 0;
    std::size_t leaves = 0;
    for (const Chunk& chunk : region.chunks) {
        for (const BlockType block : chunk.blocks()) {
            if (block == BlockType::Log) {
                ++logs;
            } else if (block == BlockType::Leaves) {
                ++leaves;
            }
        }
    }
    CHECK(logs > 0u);
    CHECK(leaves > logs);  // canopies are bigger than trunks

    // The public trunk query agrees exactly with stamped logs: the block
    // just above the terrain surface is a Log iff the column is a trunk.
    const int sea = region.generator.sea_level();
    int trunk_columns = 0;
    for (int wz = -32; wz < 32; ++wz) {
        for (int wx = -32; wx < 32; ++wx) {
            const int ground = region.generator.terrain_height(wx, wz);
            const bool is_log =
                region.block_at(wx, ground + 1, wz) == BlockType::Log;
            CHECK(is_log == region.generator.is_tree_trunk(wx, wz));
            if (is_log) {
                ++trunk_columns;
                // Trees only on grass land, never in lakes/beaches.
                CHECK(ground > sea + 1);
            }
        }
    }
    CHECK(trunk_columns > 0);
}

TEST_CASE("Tree canopies cross chunk borders consistently") {
    WorldGenParams params;
    params.seed = 1337;
    const WorldGenerator generator(params);

    // Find a trunk on the east edge column of its chunk (local x = 15).
    int trunk_x = 0;
    int trunk_z = 0;
    bool found = false;
    for (int z = -80; z < 80 && !found; ++z) {
        for (int x = -80; x < 80 && !found; ++x) {
            if (chunk_local_coord(x) == kChunkWidth - 1 &&
                generator.is_tree_trunk(x, z)) {
                trunk_x = x;
                trunk_z = z;
                found = true;
            }
        }
    }
    REQUIRE(found);

    const ChunkCoord chunk_coord{world_to_chunk_coord(trunk_x),
                                 world_to_chunk_coord(trunk_z)};
    const Chunk home = generator.generate(chunk_coord);
    const Chunk east = generator.generate(ChunkCoord{chunk_coord.x + 1, chunk_coord.z});
    const int ground = generator.terrain_height(trunk_x, trunk_z);

    // The trunk itself is in the home chunk...
    CHECK(home.block_at_world(trunk_x, ground + 1, trunk_z) == BlockType::Log);
    // ...and its canopy spills Leaves into the eastern neighbour.
    int spilled = 0;
    for (int y = ground + 2; y <= ground + 9 && y < kChunkHeight; ++y) {
        if (east.block_at_world(trunk_x + 1, y, trunk_z) == BlockType::Leaves) {
            ++spilled;
        }
    }
    CHECK(spilled > 0);
}

TEST_CASE("Caves carve dry underground only, crust and lakebeds intact") {
    WorldGenParams params;
    params.seed = 1337;
    const GeneratedRegion region(params, /*radius=*/1);
    const int sea = region.generator.sea_level();

    std::size_t cave_cells = 0;
    for (int wz = -16; wz < 16; ++wz) {
        for (int wx = -16; wx < 16; ++wx) {
            const int height = region.generator.terrain_height(wx, wz);
            const bool dry = height > sea + 1;
            if (dry) {
                // Surface and crust survive everywhere.
                CHECK(region.block_at(wx, height, wz) == BlockType::Grass);
                CHECK(region.block_at(wx, height - 1, wz) == BlockType::Dirt);
                CHECK(region.block_at(wx, height - 3, wz) == BlockType::Dirt);
            }
            for (int y = 2; y <= height - 4; ++y) {
                const BlockType block = region.block_at(wx, y, wz);
                // The public predicate agrees exactly with generated cells.
                CHECK((block == BlockType::Air) ==
                      region.generator.is_cave_cell(wx, y, wz));
                if (dry && block == BlockType::Air) {
                    ++cave_cells;
                }
                if (!dry) {
                    CHECK(block != BlockType::Air);  // lakebeds never carved
                }
            }
        }
    }
    CHECK(cave_cells > 20u);  // the 3x3 sample really contains caves
}
