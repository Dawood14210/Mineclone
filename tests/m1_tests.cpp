// M1 unit tests: chunk coordinates/storage, block properties, the
// procedural atlas, face culling + sub-mesh splitting in the mesher, and
// the handcrafted demo chunk. Pure logic (no raylib), so it runs headlessly:
//   ctest --test-dir build

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "atlas.hpp"
#include "block.hpp"
#include "chunk.hpp"
#include "chunk_mesher.hpp"
#include "sample_chunk.hpp"

using namespace cubestead::game;

namespace {

bool is_near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

struct Pt {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

Pt pt_sub(const Pt& a, const Pt& b) {
    return Pt{a.x - b.x, a.y - b.y, a.z - b.z};
}

Pt pt_cross(const Pt& a, const Pt& b) {
    return Pt{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

bool pt_is_near(const Pt& a, const Pt& b, float eps = 1e-4f) {
    return is_near(a.x, b.x, eps) && is_near(a.y, b.y, eps) && is_near(a.z, b.z, eps);
}

[[nodiscard]] Pt face_corner(const SubMeshData& submesh, std::size_t face,
                             std::size_t corner) {
    const std::size_t offset = (face * 4u + corner) * 3u;
    return Pt{submesh.positions[offset], submesh.positions[offset + 1u],
              submesh.positions[offset + 2u]};
}

[[nodiscard]] Pt face_stored_normal(const SubMeshData& submesh, std::size_t face) {
    const std::size_t offset = face * 4u * 3u;
    return Pt{submesh.normals[offset], submesh.normals[offset + 1u],
              submesh.normals[offset + 2u]};
}

// Geometric normal implied by the winding of triangle (0, 1, 2).
[[nodiscard]] Pt face_geometric_normal(const SubMeshData& submesh, std::size_t face) {
    const Pt a = face_corner(submesh, face, 0u);
    const Pt b = face_corner(submesh, face, 1u);
    const Pt c = face_corner(submesh, face, 2u);
    return pt_cross(pt_sub(b, a), pt_sub(c, a));
}

struct UvBounds {
    float u_min = 0.0f;
    float v_min = 0.0f;
    float u_max = 0.0f;
    float v_max = 0.0f;
};

[[nodiscard]] UvBounds face_uv_bounds(const SubMeshData& submesh, std::size_t face) {
    UvBounds bounds;
    for (std::size_t corner = 0; corner < 4u; ++corner) {
        const std::size_t offset = (face * 4u + corner) * 2u;
        const float u = submesh.texcoords[offset];
        const float v = submesh.texcoords[offset + 1u];
        if (corner == 0u) {
            bounds = UvBounds{u, v, u, v};
        } else {
            bounds.u_min = u < bounds.u_min ? u : bounds.u_min;
            bounds.v_min = v < bounds.v_min ? v : bounds.v_min;
            bounds.u_max = u > bounds.u_max ? u : bounds.u_max;
            bounds.v_max = v > bounds.v_max ? v : bounds.v_max;
        }
    }
    return bounds;
}

void check_uv_matches_tile(const UvBounds& bounds, Tile tile) {
    const UvRect rect = tile_uv_rect(tile);
    CHECK(is_near(bounds.u_min, rect.u0));
    CHECK(is_near(bounds.v_min, rect.v0));
    CHECK(is_near(bounds.u_max, rect.u1));
    CHECK(is_near(bounds.v_max, rect.v1));
}

[[nodiscard]] std::array<std::uint8_t, 4> atlas_pixel(const AtlasPixels& atlas, int x,
                                                      int y) {
    const std::size_t offset =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(atlas.width) +
         static_cast<std::size_t>(x)) *
        4u;
    return std::array<std::uint8_t, 4>{atlas.rgba[offset], atlas.rgba[offset + 1u],
                                       atlas.rgba[offset + 2u], atlas.rgba[offset + 3u]};
}

[[nodiscard]] std::array<std::uint8_t, 3> atlas_tile_center_rgb(Tile tile) {
    const int index = static_cast<int>(tile);
    const int col = index % kAtlasColumns;
    const int row = index / kAtlasColumns;
    const auto px = atlas_pixel(generate_placeholder_atlas(),
                                col * kTileCellPx + kTileCellPx / 2,
                                row * kTileCellPx + kTileCellPx / 2);
    return std::array<std::uint8_t, 3>{px[0], px[1], px[2]};
}

Chunk chunk_with_single(BlockType block, int x, int y, int z,
                        ChunkCoord coord = {}) {
    Chunk chunk(coord);
    chunk.set(x, y, z, block);
    return chunk;
}

}  // namespace

TEST_CASE("world to chunk conversion uses floor division (negative coords)") {
    CHECK(world_to_chunk_coord(0) == 0);
    CHECK(world_to_chunk_coord(15) == 0);
    CHECK(world_to_chunk_coord(16) == 1);
    CHECK(world_to_chunk_coord(31) == 1);
    CHECK(world_to_chunk_coord(32) == 2);

    CHECK(world_to_chunk_coord(-1) == -1);
    CHECK(world_to_chunk_coord(-15) == -1);
    CHECK(world_to_chunk_coord(-16) == -1);
    CHECK(world_to_chunk_coord(-17) == -2);
    CHECK(world_to_chunk_coord(-32) == -2);
    CHECK(world_to_chunk_coord(-33) == -3);

    CHECK(chunk_local_coord(0) == 0);
    CHECK(chunk_local_coord(15) == 15);
    CHECK(chunk_local_coord(16) == 0);
    CHECK(chunk_local_coord(-1) == 15);
    CHECK(chunk_local_coord(-16) == 0);
    CHECK(chunk_local_coord(-17) == 15);

    for (int world = -128; world <= 128; ++world) {
        const int local = chunk_local_coord(world);
        CHECK(local >= 0);
        CHECK(local < kChunkWidth);
        CHECK(chunk_origin_coord(world_to_chunk_coord(world)) + local == world);
    }
}

TEST_CASE("Chunk storage: set/get, bounds, and world-space access") {
    Chunk chunk(ChunkCoord{-1, 2});
    CHECK(chunk.coord() == ChunkCoord{-1, 2});
    CHECK(chunk.get(0, 0, 0) == BlockType::Air);  // fresh chunk is air

    CHECK(chunk.set(0, 0, 0, BlockType::Grass));
    CHECK(chunk.set(15, 127, 15, BlockType::Stone));
    CHECK(chunk.get(0, 0, 0) == BlockType::Grass);
    CHECK(chunk.get(15, 127, 15) == BlockType::Stone);
    CHECK(chunk.get(1, 0, 0) == BlockType::Air);  // neighbours unaffected

    // Out-of-bounds writes are rejected; out-of-bounds reads are Air.
    CHECK_FALSE(chunk.set(-1, 0, 0, BlockType::Dirt));
    CHECK_FALSE(chunk.set(16, 0, 0, BlockType::Dirt));
    CHECK_FALSE(chunk.set(0, -1, 0, BlockType::Dirt));
    CHECK_FALSE(chunk.set(0, 128, 0, BlockType::Dirt));
    CHECK_FALSE(chunk.set(0, 0, 16, BlockType::Dirt));
    CHECK(chunk.get(-1, 0, 0) == BlockType::Air);
    CHECK(chunk.get(16, 0, 0) == BlockType::Air);
    CHECK(chunk.get(0, 128, 0) == BlockType::Air);
    CHECK(chunk.get(0, 0, -1) == BlockType::Air);

    chunk.fill(BlockType::Dirt);
    CHECK(chunk.get(3, 40, 9) == BlockType::Dirt);

    // World-space access in a negative chunk: chunk (-1, -2) covers world
    // x in [-16, -1] and z in [-32, -17].
    Chunk negative(ChunkCoord{-1, -2});
    REQUIRE(negative.set(15, 10, 15, BlockType::Grass));
    CHECK(negative.contains_world(-1, -17));
    CHECK(negative.contains_world(-16, -32));
    CHECK_FALSE(negative.contains_world(0, -17));
    CHECK_FALSE(negative.contains_world(-1, -16));
    CHECK(negative.block_at_world(-1, 10, -17) == BlockType::Grass);
    CHECK(negative.block_at_world(-17, 10, -17) == BlockType::Air);  // other chunk
    CHECK(negative.block_at_world(-1, 128, -17) == BlockType::Air);  // above height

    CHECK(Chunk(ChunkCoord{1, 1}) == Chunk(ChunkCoord{1, 1}));
    CHECK_FALSE(Chunk(ChunkCoord{1, 1}) == Chunk(ChunkCoord{1, 2}));
}

TEST_CASE("Block properties") {
    CHECK(is_opaque(BlockType::Grass));
    CHECK(is_opaque(BlockType::Stone));
    CHECK_FALSE(is_opaque(BlockType::Leaves));  // M6 fancy leaves
    CHECK_FALSE(is_opaque(BlockType::Water));
    CHECK_FALSE(is_opaque(BlockType::Glass));
    CHECK_FALSE(is_opaque(BlockType::Air));

    CHECK(is_solid(BlockType::Glass));
    CHECK(is_solid(BlockType::Grass));
    CHECK_FALSE(is_solid(BlockType::Water));
    CHECK_FALSE(is_solid(BlockType::Air));

    CHECK(std::strcmp(block_name(BlockType::Grass), "grass") == 0);
    CHECK(std::strcmp(block_name(BlockType::Air), "air") == 0);
}

TEST_CASE("face_visible culling rules") {
    using B = BlockType;
    CHECK(face_visible(B::Stone, B::Air));
    CHECK_FALSE(face_visible(B::Stone, B::Stone));     // hidden by opaque neighbour
    CHECK(face_visible(B::Stone, B::Water));           // drawn against transparent
    CHECK(face_visible(B::Stone, B::Glass));
    CHECK_FALSE(face_visible(B::Water, B::Stone));     // culled by opaque neighbour
    CHECK_FALSE(face_visible(B::Water, B::Water));     // same transparent type
    CHECK_FALSE(face_visible(B::Glass, B::Glass));     // same transparent type
    CHECK(face_visible(B::Water, B::Glass));           // different transparent types
    CHECK_FALSE(face_visible(B::Air, B::Air));         // air has no faces
    CHECK_FALSE(face_visible(B::Air, B::Stone));
    CHECK(face_visible(B::Leaves, B::Air));
    CHECK(face_visible(B::Grass, B::Leaves));          // vs transparent leaves (M6)
    CHECK_FALSE(face_visible(B::Leaves, B::Leaves));   // same transparent type
}

TEST_CASE("Mesher: empty chunk produces no geometry") {
    const ChunkMeshData mesh = build_chunk_mesh(Chunk{});
    CHECK(mesh.submeshes.empty());
    CHECK(mesh.total_face_count() == 0u);
    CHECK(mesh.total_vertex_count() == 0u);
}

TEST_CASE("Mesher: a single block has 6 correctly wound faces") {
    const Chunk chunk = chunk_with_single(BlockType::Grass, 5, 10, 5);
    const ChunkMeshData mesh = build_chunk_mesh(chunk);

    REQUIRE(mesh.submeshes.size() == 1u);
    const SubMeshData& sub = mesh.submeshes[0];
    CHECK(sub.face_count() == 6u);
    CHECK(sub.vertex_count() == 24u);
    CHECK(sub.indices.size() == 36u);

    // Index pattern per face: (0,1,2, 0,2,3) offset by 4 per face.
    for (std::size_t face = 0; face < 6u; ++face) {
        const auto base = static_cast<std::uint16_t>(face * 4u);
        const std::uint16_t expected[6] = {base,
                                           static_cast<std::uint16_t>(base + 1u),
                                           static_cast<std::uint16_t>(base + 2u),
                                           base,
                                           static_cast<std::uint16_t>(base + 2u),
                                           static_cast<std::uint16_t>(base + 3u)};
        for (std::size_t i = 0; i < 6u; ++i) {
            CHECK(sub.indices[face * 6u + i] == expected[i]);
        }
    }

    // Stored normals match the winding, and each axis direction occurs once.
    const Pt expected_dirs[6] = {{0.0f, 1.0f, 0.0f},  {0.0f, -1.0f, 0.0f},
                                 {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f, 1.0f},
                                 {1.0f, 0.0f, 0.0f},  {-1.0f, 0.0f, 0.0f}};
    for (const Pt& dir : expected_dirs) {
        int seen = 0;
        for (std::size_t face = 0; face < 6u; ++face) {
            if (pt_is_near(face_geometric_normal(sub, face), dir)) {
                ++seen;
                CHECK(pt_is_near(face_stored_normal(sub, face), dir));
            }
        }
        CHECK(seen == 1);
    }

    // All vertices belong to the block's unit cube [5,6] x [10,11] x [5,6].
    for (std::size_t v = 0; v < sub.vertex_count(); ++v) {
        const Pt p{sub.positions[v * 3u], sub.positions[v * 3u + 1u],
                   sub.positions[v * 3u + 2u]};
        CHECK(p.x >= 5.0f);
        CHECK(p.x <= 6.0f);
        CHECK(p.y >= 10.0f);
        CHECK(p.y <= 11.0f);
        CHECK(p.z >= 5.0f);
        CHECK(p.z <= 6.0f);
    }

    // Grass uses grass-top on top, dirt underneath, grass-side elsewhere.
    for (std::size_t face = 0; face < 6u; ++face) {
        const Pt normal = face_stored_normal(sub, face);
        const UvBounds bounds = face_uv_bounds(sub, face);
        if (pt_is_near(normal, Pt{0.0f, 1.0f, 0.0f})) {
            check_uv_matches_tile(bounds, Tile::GrassTop);
        } else if (pt_is_near(normal, Pt{0.0f, -1.0f, 0.0f})) {
            check_uv_matches_tile(bounds, Tile::Dirt);
        } else {
            check_uv_matches_tile(bounds, Tile::GrassSide);
        }
    }
}

TEST_CASE("Mesher: shared faces between opaque neighbours are culled") {
    // Two blocks side by side: 12 faces minus the 2 touching faces.
    Chunk pair;
    pair.set(5, 10, 5, BlockType::Stone);
    pair.set(6, 10, 5, BlockType::Stone);
    CHECK(build_chunk_mesh(pair).total_face_count() == 10u);

    // A solid 3x3x3 cube exposes only its outer surface: 6 * 9 faces.
    Chunk cube;
    for (int y = 5; y <= 7; ++y) {
        for (int z = 5; z <= 7; ++z) {
            for (int x = 5; x <= 7; ++x) {
                cube.set(x, y, z, BlockType::Stone);
            }
        }
    }
    CHECK(build_chunk_mesh(cube).total_face_count() == 54u);
}

TEST_CASE("Mesher: full-width slab still draws its border faces") {
    // 16x16x1 stone slab: top 256 + bottom 256 + perimeter 4*16 = 576.
    // The side faces exist because outside the chunk reads as Air (M1 has a
    // lone chunk; M2 will mesh against real neighbours).
    Chunk slab;
    for (int z = 0; z < kChunkDepth; ++z) {
        for (int x = 0; x < kChunkWidth; ++x) {
            slab.set(x, 10, z, BlockType::Stone);
        }
    }
    CHECK(build_chunk_mesh(slab).total_face_count() == 576u);
}

TEST_CASE("Mesher: transparent neighbours") {
    // Stone next to water: stone keeps its face (6), water loses the face
    // against stone (5) -> 11.
    Chunk stone_water;
    stone_water.set(5, 10, 5, BlockType::Stone);
    stone_water.set(6, 10, 5, BlockType::Water);
    CHECK(build_chunk_mesh(stone_water).total_face_count() == 11u);

    // Water next to water: the touching faces are culled on both sides.
    Chunk water_water;
    water_water.set(5, 10, 5, BlockType::Water);
    water_water.set(6, 10, 5, BlockType::Water);
    CHECK(build_chunk_mesh(water_water).total_face_count() == 10u);

    // Glass next to glass: same rule.
    Chunk glass_glass;
    glass_glass.set(5, 10, 5, BlockType::Glass);
    glass_glass.set(6, 10, 5, BlockType::Glass);
    CHECK(build_chunk_mesh(glass_glass).total_face_count() == 10u);
}

TEST_CASE("Mesher: a completely full chunk stays within one sub-mesh") {
    Chunk full;
    full.fill(BlockType::Stone);
    const ChunkMeshData mesh = build_chunk_mesh(full);
    // Surface only: top+bottom 2*256, sides 4*(16*128) = 8704 faces.
    CHECK(mesh.total_face_count() == 8704u);
    CHECK(mesh.total_vertex_count() == 34816u);
    CHECK(mesh.submeshes.size() == 1u);
}

TEST_CASE("Mesher: splitting respects the 16-bit index limit") {
    // Checkerboard of stone/air: every stone is isolated, so every block
    // draws all 6 faces (16384 blocks -> 98304 faces -> 393216 vertices).
    // That cannot fit one 16-bit-indexed mesh and must split.
    Chunk checker;
    for (int y = 0; y < kChunkHeight; ++y) {
        for (int z = 0; z < kChunkDepth; ++z) {
            for (int x = 0; x < kChunkWidth; ++x) {
                if ((x + y + z) % 2 == 0) {
                    checker.set(x, y, z, BlockType::Stone);
                }
            }
        }
    }
    const ChunkMeshData mesh = build_chunk_mesh(checker);
    CHECK(mesh.total_face_count() == 98304u);
    CHECK(mesh.total_vertex_count() == 393216u);
    CHECK(mesh.submeshes.size() == 6u);  // ceil(393216 / 65536)
    for (const SubMeshData& sub : mesh.submeshes) {
        CHECK(sub.vertex_count() <= kMaxSubmeshVertices);
        CHECK(sub.vertex_count() % 4u == 0u);
        for (const std::uint16_t index : sub.indices) {
            CHECK(static_cast<std::size_t>(index) < sub.vertex_count());
        }
    }
}

TEST_CASE("Mesher: configurable split limit (and clamping)") {
    const Chunk chunk = chunk_with_single(BlockType::Stone, 5, 10, 5);

    MesherOptions small;
    small.max_vertices_per_submesh = 8u;  // 2 faces per sub-mesh
    const ChunkMeshData split = build_chunk_mesh(chunk, small);
    CHECK(split.submeshes.size() == 3u);
    CHECK(split.total_face_count() == 6u);
    for (const SubMeshData& sub : split.submeshes) {
        CHECK(sub.vertex_count() == 8u);
        CHECK(sub.face_count() == 2u);
    }

    MesherOptions zero;
    zero.max_vertices_per_submesh = 0u;  // clamped to a single face
    const ChunkMeshData clamped = build_chunk_mesh(chunk, zero);
    CHECK(clamped.submeshes.size() == 6u);
    for (const SubMeshData& sub : clamped.submeshes) {
        CHECK(sub.vertex_count() == 4u);
    }

    MesherOptions huge;
    huge.max_vertices_per_submesh = 1000000u;  // clamped to 65536
    CHECK(build_chunk_mesh(chunk, huge).submeshes.size() == 1u);
}

TEST_CASE("Mesher: vertices are in world space for negative chunks") {
    const Chunk chunk = chunk_with_single(BlockType::Stone, 15, 10, 15, ChunkCoord{-1, -2});
    const ChunkMeshData mesh = build_chunk_mesh(chunk);
    REQUIRE(mesh.submeshes.size() == 1u);

    Pt lo{1e30f, 1e30f, 1e30f};
    Pt hi{-1e30f, -1e30f, -1e30f};
    const SubMeshData& sub = mesh.submeshes[0];
    for (std::size_t v = 0; v < sub.vertex_count(); ++v) {
        const Pt p{sub.positions[v * 3u], sub.positions[v * 3u + 1u],
                   sub.positions[v * 3u + 2u]};
        lo.x = p.x < lo.x ? p.x : lo.x;
        lo.y = p.y < lo.y ? p.y : lo.y;
        lo.z = p.z < lo.z ? p.z : lo.z;
        hi.x = p.x > hi.x ? p.x : hi.x;
        hi.y = p.y > hi.y ? p.y : hi.y;
        hi.z = p.z > hi.z ? p.z : hi.z;
    }
    // Local (15,10,15) in chunk (-1,-2) is world x in [-1,0], z in [-17,-16].
    CHECK(is_near(lo.x, -1.0f));
    CHECK(is_near(hi.x, 0.0f));
    CHECK(is_near(lo.z, -17.0f));
    CHECK(is_near(hi.z, -16.0f));
    CHECK(is_near(lo.y, 10.0f));
    CHECK(is_near(hi.y, 11.0f));
}

TEST_CASE("Atlas: placeholder generation is deterministic, alpha per tile (M6)") {
    const AtlasPixels atlas = generate_placeholder_atlas();
    CHECK(atlas.width == kAtlasWidthPx);
    CHECK(atlas.height == kAtlasHeightPx);
    CHECK(atlas.rgba.size() ==
          static_cast<std::size_t>(kAtlasWidthPx) * static_cast<std::size_t>(kAtlasHeightPx) * 4u);
    CHECK(atlas.rgba == generate_placeholder_atlas().rgba);

    // Opaque tiles stay fully opaque (grass top centre sampled here).
    CHECK(atlas_pixel(atlas, 16, 16)[3] == 255u);
    // Water (tile 5: column 1, row 1) is uniformly translucent.
    CHECK(atlas_pixel(atlas, kTileCellPx + 16, kTileCellPx + 16)[3] == 185u);
    // Glass (tile 10: column 2, row 2): opaque frame, near-clear interior.
    CHECK(atlas_pixel(atlas, 2 * kTileCellPx + kTilePaddingPx,
                      2 * kTileCellPx + kTilePaddingPx)[3] == 255u);
    CHECK(atlas_pixel(atlas, 2 * kTileCellPx + 16, 2 * kTileCellPx + 16)[3] == 35u);
    // Leaves (tile 8: column 0, row 2) mix transparent holes with solid pixels.
    bool saw_hole = false;
    bool saw_solid = false;
    for (int py = 0; py < kTileSizePx; ++py) {
        for (int px = 0; px < kTileSizePx; ++px) {
            const auto alpha = atlas_pixel(atlas, px + kTilePaddingPx,
                                           2 * kTileCellPx + py + kTilePaddingPx)[3];
            saw_hole = saw_hole || alpha == 0u;
            saw_solid = saw_solid || alpha == 255u;
        }
    }
    CHECK(saw_hole);
    CHECK(saw_solid);
}

TEST_CASE("Atlas: tile art reads correctly (grass strip, padding, distinct tiles)") {
    const AtlasPixels atlas = generate_placeholder_atlas();

    // Grass top centre: greenest channel wins.
    const auto grass_top = atlas_pixel(atlas, 16, 16);
    CHECK(grass_top[1] > grass_top[0]);
    CHECK(grass_top[1] > grass_top[2]);

    // Dirt centre (tile index 2 -> cell column 2, row 0): red wins.
    const auto dirt = atlas_pixel(atlas, 2 * kTileCellPx + 16, 16);
    CHECK(dirt[0] > dirt[1]);

    // Grass side (tile index 1): top rows are grass-green, lower rows dirt.
    const auto side_top = atlas_pixel(atlas, kTileCellPx + 16, kTilePaddingPx + 1);
    CHECK(side_top[1] > side_top[0]);
    const auto side_bottom =
        atlas_pixel(atlas, kTileCellPx + 16, kTilePaddingPx + kTileSizePx - 2);
    CHECK(side_bottom[0] > side_bottom[1]);

    // Padding texel at the atlas corner stretches the tile edge pixel.
    CHECK(atlas_pixel(atlas, 0, 0) == atlas_pixel(atlas, kTilePaddingPx, kTilePaddingPx));

    // Centres of different tiles have different colours.
    CHECK(atlas_tile_center_rgb(Tile::GrassTop) != atlas_tile_center_rgb(Tile::Stone));
    CHECK(atlas_tile_center_rgb(Tile::Water) != atlas_tile_center_rgb(Tile::Sand));
    CHECK(atlas_tile_center_rgb(Tile::LogSide) != atlas_tile_center_rgb(Tile::LogTop));
    CHECK(atlas_tile_center_rgb(Tile::Dirt) != atlas_tile_center_rgb(Tile::Planks));
}

TEST_CASE("Atlas: tile UV rects lie inside the atlas and do not overlap") {
    const UvRect grass_top = tile_uv_rect(Tile::GrassTop);
    const float px = 1.0f / static_cast<float>(kAtlasWidthPx);
    CHECK(is_near(grass_top.u0, static_cast<float>(kTilePaddingPx) * px));
    CHECK(is_near(grass_top.v0, static_cast<float>(kTilePaddingPx) * px));
    CHECK(is_near(grass_top.u1 - grass_top.u0,
                  static_cast<float>(kTileSizePx) * px));

    constexpr int tile_count = static_cast<int>(Tile::Count);
    for (int i = 0; i < tile_count; ++i) {
        const UvRect a = tile_uv_rect(static_cast<Tile>(i));
        CHECK(a.u0 >= 0.0f);
        CHECK(a.v0 >= 0.0f);
        CHECK(a.u1 <= 1.0f);
        CHECK(a.v1 <= 1.0f);
        CHECK(a.u1 > a.u0);
        CHECK(a.v1 > a.v0);
        for (int j = i + 1; j < tile_count; ++j) {
            const UvRect b = tile_uv_rect(static_cast<Tile>(j));
            const bool same = is_near(a.u0, b.u0) && is_near(a.v0, b.v0) &&
                              is_near(a.u1, b.u1) && is_near(a.v1, b.v1);
            CHECK_FALSE(same);
        }
    }
}

TEST_CASE("Atlas: tile_for_face mapping") {
    CHECK(tile_for_face(BlockType::Grass, Face::Top) == Tile::GrassTop);
    CHECK(tile_for_face(BlockType::Grass, Face::Bottom) == Tile::Dirt);
    CHECK(tile_for_face(BlockType::Grass, Face::North) == Tile::GrassSide);
    CHECK(tile_for_face(BlockType::Grass, Face::East) == Tile::GrassSide);

    CHECK(tile_for_face(BlockType::Log, Face::Top) == Tile::LogTop);
    CHECK(tile_for_face(BlockType::Log, Face::Bottom) == Tile::LogTop);
    CHECK(tile_for_face(BlockType::Log, Face::South) == Tile::LogSide);

    for (Face face : {Face::Top, Face::Bottom, Face::North, Face::South, Face::East,
                      Face::West}) {
        CHECK(tile_for_face(BlockType::Stone, face) == Tile::Stone);
        CHECK(tile_for_face(BlockType::Water, face) == Tile::Water);
        CHECK(tile_for_face(BlockType::Glass, face) == Tile::Glass);
        CHECK(tile_for_face(BlockType::Planks, face) == Tile::Planks);
    }
}

TEST_CASE("Demo chunk: deterministic, every block type present, known layout") {
    const Chunk demo = make_demo_chunk();
    CHECK(demo == make_demo_chunk());
    CHECK(demo.coord() == ChunkCoord{0, 0});

    std::array<std::size_t, static_cast<std::size_t>(BlockType::Count)> counts{};
    counts.fill(0u);
    for (const BlockType block : demo.blocks()) {
        counts[static_cast<std::size_t>(block)] += 1u;
    }
    std::size_t total = 0;
    for (const std::size_t count : counts) {
        total += count;
    }
    CHECK(total == kChunkVolume);
    CHECK(counts[static_cast<std::size_t>(BlockType::Air)] > 0u);
    // Every non-air type except Glowstone (a player-placed light source,
    // added in P2) appears in the demo chunk.
    for (int i = 1; i < static_cast<int>(BlockType::Glowstone); ++i) {
        CHECK(counts[static_cast<std::size_t>(i)] > 0u);
    }

    // Terrain and pond.
    CHECK(demo.get(0, 62, 15) == BlockType::Grass);   // plain surface
    CHECK(demo.get(0, 61, 15) == BlockType::Dirt);    // subsurface
    CHECK(demo.get(0, 0, 0) == BlockType::Stone);     // deep fill
    CHECK(demo.get(3, 62, 11) == BlockType::Water);   // pond surface block
    CHECK(demo.get(3, 61, 11) == BlockType::Water);
    CHECK(demo.get(3, 60, 11) == BlockType::Sand);    // pond floor

    // Dock, tree, hut.
    CHECK(demo.get(7, 63, 11) == BlockType::Planks);  // dock
    CHECK(demo.get(11, 65, 5) == BlockType::Log);     // trunk
    CHECK(demo.get(11, 68, 5) == BlockType::Leaves);  // canopy
    CHECK(demo.get(15, 66, 2) == BlockType::Glass);   // hut window
    CHECK(demo.get(13, 66, 1) == BlockType::Log);     // hut corner post
    CHECK(demo.get(14, 66, 3) == BlockType::Air);     // hut doorway
    CHECK(demo.get(14, 67, 3) == BlockType::Planks);  // hut lintel
    CHECK(demo.get(14, 66, 2) == BlockType::Air);     // hut interior
    CHECK(demo.get(15, 68, 2) == BlockType::Planks);  // hut roof

    // Topmost block of a plain column is grass at y=62; of a pond column,
    // water at y=62.
    const auto topmost = [&demo](int x, int z) {
        for (int y = kChunkHeight - 1; y >= 0; --y) {
            if (demo.get(x, y, z) != BlockType::Air) {
                return y;
            }
        }
        return -1;
    };
    CHECK(topmost(8, 8) == 62);
    CHECK(demo.get(8, topmost(8, 8), 8) == BlockType::Grass);
    CHECK(topmost(3, 11) == 62);
    CHECK(demo.get(3, topmost(3, 11), 11) == BlockType::Water);
}

TEST_CASE("Demo chunk meshes within the vertex limit") {
    const ChunkMeshData mesh = build_chunk_mesh(make_demo_chunk());
    CHECK(mesh.total_face_count() > 0u);
    CHECK_FALSE(mesh.submeshes.empty());
    for (const SubMeshData& sub : mesh.submeshes) {
        CHECK(sub.vertex_count() <= kMaxSubmeshVertices);
        CHECK(sub.vertex_count() == sub.face_count() * 4u);
        CHECK(sub.indices.size() == sub.face_count() * 6u);
    }
}
