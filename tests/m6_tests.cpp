// M6 unit tests (worldgen part): trees and caves are pure functions of
// (seed, position) — deterministic across chunk generation order, correct
// at chunk borders, and cave carving never touches the surface crust or
// underwater columns. Pure logic, headless:
//   ctest --test-dir build

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "block.hpp"
#include "chunk.hpp"
#include "chunk_mesher.hpp"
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

namespace {

[[nodiscard]] std::size_t sum_faces(const std::vector<SubMeshData>& groups) {
    std::size_t total = 0;
    for (const SubMeshData& submesh : groups) {
        total += submesh.face_count();
    }
    return total;
}

// Vertex colours of every face whose stored normal equals (nx,ny,nz) and
// whose centre is at (cx,cy,cz) (within 0.01). Returns (gray, vertex_index
// offset within its submesh) pairs via the gray values only.
[[nodiscard]] std::vector<int> face_grays_at(const ChunkMeshData& mesh, float nx,
                                             float ny, float nz, float cx, float cy,
                                             float cz) {
    std::vector<int> grays;
    const auto scan = [&](const std::vector<SubMeshData>& groups) {
        for (const SubMeshData& sub : groups) {
            for (std::size_t f = 0; f < sub.face_count(); ++f) {
                const float n0 = sub.normals[(f * 4u) * 3u];
                const float n1 = sub.normals[(f * 4u) * 3u + 1u];
                const float n2 = sub.normals[(f * 4u) * 3u + 2u];
                if (n0 != nx || n1 != ny || n2 != nz) {
                    continue;
                }
                float px = 0.0f, py = 0.0f, pz = 0.0f;
                for (int c = 0; c < 4; ++c) {
                    px += sub.positions[(f * 4u + c) * 3u];
                    py += sub.positions[(f * 4u + c) * 3u + 1u];
                    pz += sub.positions[(f * 4u + c) * 3u + 2u];
                }
                px /= 4.0f; py /= 4.0f; pz /= 4.0f;
                if (std::fabs(px - cx) < 0.01f && std::fabs(py - cy) < 0.01f &&
                    std::fabs(pz - cz) < 0.01f) {
                    for (int c = 0; c < 4; ++c) {
                        grays.push_back(
                            sub.colors[(f * 4u + static_cast<std::size_t>(c)) * 4u]);
                    }
                }
            }
        }
    };
    scan(mesh.submeshes);
    scan(mesh.transparent_submeshes);
    return grays;
}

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
                // Surface and crust survive everywhere (biome-aware:
                // deserts wear sand, cold lands/peaks wear snow).
                const float climate = region.generator.climate_at(wx, wz);
                const bool desert =
                    climate > 0.4f && height <= sea + 8;
                if (desert) {
                    CHECK(region.block_at(wx, height, wz) == BlockType::Sand);
                    CHECK(region.block_at(wx, height - 1, wz) ==
                          BlockType::Sand);
                } else {
                    const bool snowy =
                        climate < -0.35f || height >= sea + 14;
                    CHECK(region.block_at(wx, height, wz) ==
                          (snowy ? BlockType::Snow : BlockType::Grass));
                    CHECK(region.block_at(wx, height - 1, wz) ==
                          BlockType::Dirt);
                    CHECK(region.block_at(wx, height - 3, wz) ==
                          BlockType::Dirt);
                }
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

TEST_CASE("Mesher splits transparent blocks into the second pass (M6)") {
    Chunk chunk(ChunkCoord{0, 0});
    chunk.set(5, 10, 5, BlockType::Stone);
    chunk.set(6, 10, 5, BlockType::Water);
    const ChunkMeshData mesh = build_chunk_mesh(chunk);
    // Stone keeps all 6 faces (water is transparent, hides nothing);
    // water loses its west face against the opaque stone.
    CHECK(sum_faces(mesh.submeshes) == 6u);
    CHECK(sum_faces(mesh.transparent_submeshes) == 5u);
    CHECK(mesh.total_face_count() == 11u);

    // Every submesh carries RGBA colours for all of its vertices.
    const auto check_colors = [](const std::vector<SubMeshData>& groups) {
        for (const SubMeshData& sub : groups) {
            CHECK(sub.colors.size() == sub.vertex_count() * 4u);
        }
    };
    check_colors(mesh.submeshes);
    check_colors(mesh.transparent_submeshes);

    // Water, glass, and leaves alone produce only transparent faces.
    for (const BlockType type :
         {BlockType::Water, BlockType::Glass, BlockType::Leaves}) {
        Chunk single(ChunkCoord{0, 0});
        single.set(5, 10, 5, type);
        const ChunkMeshData only = build_chunk_mesh(single);
        CHECK(only.submeshes.empty());
        CHECK(sum_faces(only.transparent_submeshes) == 6u);
    }
}

TEST_CASE("Mesher bakes per-face shading into vertex colours (M6)") {
    Chunk chunk(ChunkCoord{0, 0});
    chunk.set(5, 10, 5, BlockType::Stone);
    const ChunkMeshData mesh = build_chunk_mesh(chunk);

    const auto expect_gray = [&](float nx, float ny, float nz, float cx, float cy,
                                 float cz, int gray) {
        const std::vector<int> grays = face_grays_at(mesh, nx, ny, nz, cx, cy, cz);
        REQUIRE(grays.size() == 4u);
        for (const int value : grays) {
            CHECK(value == gray);
        }
    };
    expect_gray(0, 1, 0, 5.5f, 11.0f, 5.5f, 255);   // top: full bright
    // Bottom: 0.5 shade x 0.96 light curve = 122. The cell under the lone
    // stone is sky level 14 (15 leaks in sideways from the open column
    // next door because the stone itself blocks the vertical seed).
    expect_gray(0, -1, 0, 5.5f, 10.0f, 5.5f, 122);
    expect_gray(0, 0, -1, 5.5f, 10.5f, 5.0f, 204);  // north: 0.8
    expect_gray(1, 0, 0, 6.0f, 10.5f, 5.5f, 158);   // east: 0.62
}

TEST_CASE("Mesher ambient occlusion dims crowded corners (M6)") {
    Chunk chunk(ChunkCoord{0, 0});
    chunk.set(8, 10, 8, BlockType::Stone);  // A
    chunk.set(9, 11, 8, BlockType::Stone);  // B: crowds A's east top corners
    const ChunkMeshData mesh = build_chunk_mesh(chunk);

    std::vector<int> grays = face_grays_at(mesh, 0, 1, 0, 8.5f, 11.0f, 8.5f);
    REQUIRE(grays.size() == 4u);
    std::sort(grays.begin(), grays.end());
    // West corners open (255); east corners lose one AO level (0.84 -> 214).
    CHECK(grays == std::vector<int>{214, 214, 255, 255});
}

TEST_CASE("Mesher flips the quad diagonal for AO anisotropy (M6)") {
    Chunk chunk(ChunkCoord{0, 0});
    chunk.set(8, 10, 8, BlockType::Stone);  // A
    chunk.set(9, 11, 8, BlockType::Stone);  // B
    chunk.set(9, 11, 9, BlockType::Stone);  // C: makes the (0,2) diagonal darker
    const ChunkMeshData mesh = build_chunk_mesh(chunk);

    bool found = false;
    for (const SubMeshData& sub : mesh.submeshes) {
        for (std::size_t f = 0; f < sub.face_count() && !found; ++f) {
            if (sub.normals[(f * 4u) * 3u + 1u] != 1.0f) {
                continue;  // not a top face
            }
            float px = 0.0f, py = 0.0f, pz = 0.0f;
            for (int c = 0; c < 4; ++c) {
                px += sub.positions[(f * 4u + c) * 3u];
                py += sub.positions[(f * 4u + c) * 3u + 1u];
                pz += sub.positions[(f * 4u + c) * 3u + 2u];
            }
            if (std::fabs(px / 4.0f - 8.5f) > 0.01f || std::fabs(py / 4.0f - 11.0f) > 0.01f ||
                std::fabs(pz / 4.0f - 8.5f) > 0.01f) {
                continue;  // not A's top face
            }
            found = true;
            const auto b = static_cast<std::uint16_t>(f * 4u);
            // Flipped diagonal: (0,1,3) and (1,2,3) instead of (0,1,2),(0,2,3).
            const std::uint16_t expected[6] = {b,
                                               static_cast<std::uint16_t>(b + 1u),
                                               static_cast<std::uint16_t>(b + 3u),
                                               static_cast<std::uint16_t>(b + 1u),
                                               static_cast<std::uint16_t>(b + 2u),
                                               static_cast<std::uint16_t>(b + 3u)};
            for (std::size_t i = 0; i < 6u; ++i) {
                CHECK(sub.indices[f * 6u + i] == expected[i]);
            }
            // Winding still faces up: (corner1-corner0) x (corner3-corner0) = +Y.
            const float* p0 = &sub.positions[(f * 4u) * 3u];
            const float* p1 = &sub.positions[(f * 4u + 1u) * 3u];
            const float* p3 = &sub.positions[(f * 4u + 3u) * 3u];
            const float ux = p1[0] - p0[0], uy = p1[1] - p0[1], uz = p1[2] - p0[2];
            const float vx = p3[0] - p0[0], vy = p3[1] - p0[1], vz = p3[2] - p0[2];
            const float cnx = uy * vz - uz * vy;
            const float cny = uz * vx - ux * vz;
            const float cnz = ux * vy - uy * vx;
            CHECK(std::fabs(cnx) < 0.01f);
            CHECK(std::fabs(cny - 1.0f) < 0.01f);
            CHECK(std::fabs(cnz) < 0.01f);
        }
    }
    CHECK(found);
}
