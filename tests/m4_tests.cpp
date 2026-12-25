// M4 unit tests: engine DDA voxel raycast, block break/place rules
// (including "no placing inside the player"), affected-chunk computation,
// the hotbar, and streamer remeshing after edits (including at chunk
// borders). Pure logic, headless:
//   ctest --test-dir build

#include <doctest/doctest.h>

#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <thread>
#include <vector>

#include "block.hpp"
#include "chunk.hpp"
#include "chunk_streamer.hpp"
#include "editing.hpp"
#include "hotbar.hpp"
#include "player.hpp"
#include "vec3.hpp"
#include "voxel_raycast.hpp"
#include "world.hpp"
#include "worldgen.hpp"

using namespace cubestead::engine;
using namespace cubestead::game;

namespace {

bool is_near(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

RaycastHit make_hit(int bx, int by, int bz, int nx, int ny, int nz,
                    float distance = 1.0f) {
    RaycastHit hit;
    hit.hit = true;
    hit.block_x = bx;
    hit.block_y = by;
    hit.block_z = bz;
    hit.normal_x = nx;
    hit.normal_y = ny;
    hit.normal_z = nz;
    hit.place_x = bx + nx;
    hit.place_y = by + ny;
    hit.place_z = bz + nz;
    hit.distance = distance;
    return hit;
}

// Solid-cell predicate that is true only for the listed cells.
std::function<bool(int, int, int)> only_cells(
    std::vector<std::array<int, 3>> cells) {
    return [cells](int x, int y, int z) {
        for (const auto& cell : cells) {
            if (cell[0] == x && cell[1] == y && cell[2] == z) {
                return true;
            }
        }
        return false;
    };
}

void check_affected(int block_x, int block_z,
                    std::vector<ChunkCoord> expected) {
    const std::vector<ChunkCoord> actual = affected_chunks(block_x, block_z);
    REQUIRE(actual.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CHECK(actual[i] == expected[i]);
    }
}

// World with a single hand-built chunk (0,0) inserted.
World make_single_chunk_world(const Chunk& chunk) {
    World world{WorldGenerator{WorldGenParams{}}};
    world.insert_chunk(chunk);
    return world;
}

bool ready_contains(const std::vector<ChunkCoord>& ready, ChunkCoord coord) {
    for (const ChunkCoord candidate : ready) {
        if (candidate == coord) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("Voxel raycast: straight shots in each direction") {
    const Vec3 origin{0.5f, 0.5f, 0.5f};

    const RaycastHit north = raycast_voxel(
        origin, Vec3{0.0f, 0.0f, -1.0f}, 10.0f, only_cells({{0, 0, -2}}));
    REQUIRE(north.hit);
    CHECK(north.block_x == 0);
    CHECK(north.block_y == 0);
    CHECK(north.block_z == -2);
    CHECK(north.normal_x == 0);
    CHECK(north.normal_y == 0);
    CHECK(north.normal_z == 1);
    CHECK(north.place_x == 0);
    CHECK(north.place_y == 0);
    CHECK(north.place_z == -1);
    CHECK(is_near(north.distance, 1.5f));

    const RaycastHit east = raycast_voxel(
        origin, Vec3{1.0f, 0.0f, 0.0f}, 10.0f, only_cells({{2, 0, 0}}));
    REQUIRE(east.hit);
    CHECK(east.block_x == 2);
    CHECK(east.normal_x == -1);
    CHECK(east.place_x == 1);
    CHECK(is_near(east.distance, 1.5f));

    const RaycastHit west = raycast_voxel(
        origin, Vec3{-1.0f, 0.0f, 0.0f}, 10.0f, only_cells({{-1, 0, 0}}));
    REQUIRE(west.hit);
    CHECK(west.block_x == -1);
    CHECK(west.normal_x == 1);
    CHECK(west.place_x == 0);
    CHECK(is_near(west.distance, 0.5f));

    const RaycastHit down = raycast_voxel(
        origin, Vec3{0.0f, -1.0f, 0.0f}, 10.0f, only_cells({{0, -3, 0}}));
    REQUIRE(down.hit);
    CHECK(down.block_y == -3);
    CHECK(down.normal_y == 1);
    CHECK(down.place_y == -2);
    CHECK(is_near(down.distance, 2.5f));
}

TEST_CASE("Voxel raycast: diagonal traversal and tie-breaking") {
    const Vec3 origin{0.5f, 0.5f, 0.5f};
    // Direction is normalized internally. With X-before-Z ties the path is
    // (0,0,0) -> (1,0,0) -> (1,0,-1) -> (2,0,-1).
    const RaycastHit hit = raycast_voxel(origin, Vec3{1.0f, 0.0f, -1.0f}, 10.0f,
                                         only_cells({{2, 0, -1}, {3, 0, -3}}));
    REQUIRE(hit.hit);
    CHECK(hit.block_x == 2);
    CHECK(hit.block_y == 0);
    CHECK(hit.block_z == -1);
    CHECK(hit.normal_x == -1);
    CHECK(hit.normal_y == 0);
    CHECK(hit.normal_z == 0);
    CHECK(hit.place_x == 1);
    CHECK(hit.place_z == -1);
    CHECK(is_near(hit.distance, 2.1213f));  // 1.5 / cos(45 deg)
}

TEST_CASE("Voxel raycast: misses, reach limit, and degenerate rays") {
    const Vec3 origin{0.5f, 0.5f, 0.5f};
    const auto never = [](int, int, int) { return false; };

    CHECK_FALSE(raycast_voxel(origin, Vec3{0.0f, 0.0f, -1.0f}, 10.0f, never).hit);

    // Solid beyond max distance: miss, with distance reported as the reach.
    const RaycastHit short_reach = raycast_voxel(
        origin, Vec3{0.0f, 0.0f, -1.0f}, 1.0f, only_cells({{0, 0, -2}}));
    CHECK_FALSE(short_reach.hit);
    CHECK(is_near(short_reach.distance, 1.0f));

    // Zero direction never hits.
    CHECK_FALSE(raycast_voxel(origin, Vec3{0.0f, 0.0f, 0.0f}, 10.0f,
                              only_cells({{0, 0, -2}}))
                    .hit);

    // Starting inside a solid cell: zero-distance hit with zero normal.
    const RaycastHit inside = raycast_voxel(
        origin, Vec3{0.0f, 0.0f, -1.0f}, 10.0f, only_cells({{0, 0, 0}}));
    REQUIRE(inside.hit);
    CHECK(is_near(inside.distance, 0.0f));
    CHECK(inside.normal_x == 0);
    CHECK(inside.normal_y == 0);
    CHECK(inside.normal_z == 0);
    CHECK(inside.place_x == inside.block_x);
}

TEST_CASE("raycast_from_eye targets solid blocks through the world") {
    Chunk chunk(ChunkCoord{0, 0});
    for (int y = 0; y <= 10; ++y) {
        for (int z = 0; z < kChunkDepth; ++z) {
            for (int x = 0; x < kChunkWidth; ++x) {
                chunk.set(x, y, z, BlockType::Stone);
            }
        }
    }
    World world = make_single_chunk_world(chunk);

    // From just above the floor surface, aiming down-north at 45 degrees:
    // enters cell (8,10,7) through its top face.
    const RaycastHit hit = raycast_from_eye(world, Vec3{8.5f, 11.62f, 8.5f},
                                            Vec3{0.0f, -1.0f, -1.0f});
    REQUIRE(hit.hit);
    CHECK(hit.block_x == 8);
    CHECK(hit.block_y == 10);
    CHECK(hit.block_z == 7);
    CHECK(hit.normal_y == 1);
    CHECK(hit.place_x == 8);
    CHECK(hit.place_y == 11);
    CHECK(hit.place_z == 7);
    CHECK(is_near(hit.distance, 0.877f, 0.01f));

    // The same floor is out of reach from high above.
    const RaycastHit far_hit = raycast_from_eye(world, Vec3{8.5f, 30.0f, 8.5f},
                                                Vec3{0.0f, -1.0f, 0.0f});
    CHECK_FALSE(far_hit.hit);
}

TEST_CASE("Breaking blocks") {
    Chunk chunk(ChunkCoord{0, 0});
    chunk.set(5, 10, 5, BlockType::Stone);
    chunk.set(6, 10, 5, BlockType::Water);
    World world = make_single_chunk_world(chunk);

    const BlockEditResult broken =
        break_block(world, make_hit(5, 10, 5, 0, 1, 0));
    REQUIRE(broken.changed);
    CHECK(broken.previous == BlockType::Stone);
    CHECK(broken.current == BlockType::Air);
    CHECK(broken.chunk == ChunkCoord{0, 0});
    CHECK(world.block_at_world(5, 10, 5) == BlockType::Air);

    // Breaking air or water (non-solid) does nothing.
    CHECK_FALSE(break_block(world, make_hit(5, 10, 5, 0, 1, 0)).changed);
    CHECK_FALSE(break_block(world, make_hit(6, 10, 5, 0, 1, 0)).changed);
    CHECK(world.block_at_world(6, 10, 5) == BlockType::Water);

    // A miss changes nothing.
    CHECK_FALSE(break_block(world, RaycastHit{}).changed);
}

TEST_CASE("Placing blocks, including the no-inside-the-player rule") {
    Chunk chunk(ChunkCoord{0, 0});
    chunk.set(5, 10, 5, BlockType::Stone);
    chunk.set(5, 11, 5, BlockType::Water);
    World world = make_single_chunk_world(chunk);

    const Player far_away(Vec3{20.5f, 20.0f, 20.5f});
    const Player standing_here(Vec3{5.5f, 10.0f, 5.5f});  // feet at y=10

    // Place planks on top of the stone (into the water cell: replaced).
    const BlockEditResult placed = place_block(
        world, make_hit(5, 10, 5, 0, 1, 0), BlockType::Planks, far_away);
    REQUIRE(placed.changed);
    CHECK(placed.previous == BlockType::Water);
    CHECK(placed.current == BlockType::Planks);
    CHECK(world.block_at_world(5, 11, 5) == BlockType::Planks);

    // Placing inside the player's box is rejected.
    const BlockEditResult inside = place_block(
        world, make_hit(5, 9, 5, 0, 1, 0), BlockType::Stone, standing_here);
    CHECK_FALSE(inside.changed);
    CHECK(world.block_at_world(5, 10, 5) == BlockType::Stone);

    // Placing just above the player's head (top at y=12 > 10+1.8) is fine.
    const BlockEditResult above_head = place_block(
        world, make_hit(5, 11, 5, 0, 1, 0), BlockType::Glass, standing_here);
    CHECK(above_head.changed);
    CHECK(world.block_at_world(5, 12, 5) == BlockType::Glass);

    // Placing air, or against a miss, is rejected.
    CHECK_FALSE(place_block(world, make_hit(5, 10, 5, 0, 1, 0), BlockType::Air,
                            far_away)
                    .changed);
    CHECK_FALSE(place_block(world, RaycastHit{}, BlockType::Stone, far_away)
                    .changed);

    // Placing into an unloaded chunk is rejected.
    const Player player(Vec3{0.5f, 10.0f, 0.5f});
    CHECK_FALSE(can_place_block(world, 100, 10, 5, player));
    CHECK_FALSE(place_block(world, make_hit(99, 10, 5, 1, 0, 0), BlockType::Stone,
                            player)
                    .changed);
}

TEST_CASE("affected_chunks: borders include the neighbour chunk") {
    check_affected(5, 5, {ChunkCoord{0, 0}});
    check_affected(0, 5, {ChunkCoord{0, 0}, ChunkCoord{-1, 0}});
    check_affected(15, 5, {ChunkCoord{0, 0}, ChunkCoord{1, 0}});
    check_affected(5, 0, {ChunkCoord{0, 0}, ChunkCoord{0, -1}});
    check_affected(5, 15, {ChunkCoord{0, 0}, ChunkCoord{0, 1}});
    check_affected(15, 15, {ChunkCoord{0, 0}, ChunkCoord{1, 0}, ChunkCoord{0, 1}});
    check_affected(0, 0, {ChunkCoord{0, 0}, ChunkCoord{-1, 0}, ChunkCoord{0, -1}});
    // Negative world coords: (-1,-1) is corner (15,15) of chunk (-1,-1).
    check_affected(-1, -1, {ChunkCoord{-1, -1}, ChunkCoord{0, -1}, ChunkCoord{-1, 0}});
}

TEST_CASE("Hotbar selection wraps and clamps") {
    Hotbar hotbar;
    CHECK(hotbar.selected_index() == 0u);
    CHECK(hotbar.selected_block() == BlockType::Grass);

    // All nine slots hold distinct non-air blocks.
    for (std::size_t i = 0; i < kHotbarSlotCount; ++i) {
        CHECK(hotbar.block_at(i) != BlockType::Air);
        for (std::size_t j = i + 1; j < kHotbarSlotCount; ++j) {
            CHECK(hotbar.block_at(i) != hotbar.block_at(j));
        }
    }

    hotbar.select(8);
    CHECK(hotbar.selected_block() == BlockType::Glowstone);
    hotbar.select(9);  // out of range: ignored
    CHECK(hotbar.selected_index() == 8u);

    hotbar.select_relative(1);  // wrap past the end
    CHECK(hotbar.selected_index() == 0u);
    hotbar.select_relative(-1);  // wrap before the start
    CHECK(hotbar.selected_index() == 8u);
    hotbar.select_relative(10);  // large deltas wrap modulo 9
    CHECK(hotbar.selected_index() == (8u + 10u) % 9u);
    hotbar.select(0);
    hotbar.select_relative(-10);
    CHECK(hotbar.selected_index() == 8u);
}

TEST_CASE("Hotbar slots can be reassigned by the inventory (P2)") {
    Hotbar hotbar;
    CHECK(hotbar.block_at(0) == BlockType::Grass);

    hotbar.set_slot(0, BlockType::Stone);
    CHECK(hotbar.block_at(0) == BlockType::Stone);
    CHECK(hotbar.selected_block() == BlockType::Stone);  // slot 0 selected

    // Duplicates are allowed (creative-style picking).
    hotbar.set_slot(1, BlockType::Stone);
    CHECK(hotbar.block_at(1) == BlockType::Stone);

    // Air and out-of-range assignments are ignored.
    hotbar.set_slot(0, BlockType::Air);
    CHECK(hotbar.block_at(0) == BlockType::Stone);
    hotbar.set_slot(9, BlockType::Glass);
    hotbar.set_slot(100, BlockType::Glass);
    CHECK(hotbar.block_at(8) == BlockType::Glowstone);

    // Bulk restore validates per slot: the Air entry keeps the old block.
    std::array<BlockType, kHotbarSlotCount> restored = default_hotbar_slots();
    restored[2] = BlockType::Air;
    restored[3] = BlockType::Glass;
    hotbar.set_slots(restored);
    CHECK(hotbar.block_at(2) == BlockType::Stone);  // unchanged (was Stone)
    CHECK(hotbar.block_at(3) == BlockType::Glass);
    CHECK(hotbar.slots() == hotbar.slots());  // accessor sanity
}

TEST_CASE("Streamer remeshes edited chunks without losing the edit") {
    WorldGenParams params;
    params.seed = 42;
    ChunkStreamer streamer(params, /*render_radius_chunks=*/1, /*worker_threads=*/2);

    std::vector<ChunkCoord> ready_log;
    const auto settle = [&streamer, &ready_log](ChunkCoord focus,
                                                std::size_t expected) {
        for (int attempt = 0; attempt < 20000; ++attempt) {
            const StreamerUpdate update = streamer.update(focus);
            for (const HarvestedChunk& ready : update.ready) {
                ready_log.push_back(ready.coord);
            }
            if (streamer.meshed_count() == expected) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return streamer.meshed_count() == expected;
    };

    REQUIRE(settle(ChunkCoord{0, 0}, 9u));

    // Edit a deep block in the centre chunk, then invalidate it.
    REQUIRE(streamer.world().set_block_world(8, 10, 8, BlockType::Glass));
    streamer.invalidate_chunk(ChunkCoord{0, 0});
    CHECK(streamer.meshed_count() == 8u);

    ready_log.clear();
    REQUIRE(settle(ChunkCoord{0, 0}, 9u));
    CHECK(ready_contains(ready_log, ChunkCoord{0, 0}));
    // The edit survives: harvest must not overwrite edited data with a
    // regenerated chunk.
    CHECK(streamer.world().block_at_world(8, 10, 8) == BlockType::Glass);
}

TEST_CASE("Streamer remeshes both chunks after a border edit") {
    WorldGenParams params;
    params.seed = 42;
    ChunkStreamer streamer(params, /*render_radius_chunks=*/1, /*worker_threads=*/2);

    std::vector<ChunkCoord> ready_log;
    const auto settle = [&streamer, &ready_log](ChunkCoord focus,
                                                std::size_t expected) {
        for (int attempt = 0; attempt < 20000; ++attempt) {
            const StreamerUpdate update = streamer.update(focus);
            for (const HarvestedChunk& ready : update.ready) {
                ready_log.push_back(ready.coord);
            }
            if (streamer.meshed_count() == expected) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return streamer.meshed_count() == expected;
    };

    REQUIRE(settle(ChunkCoord{0, 0}, 9u));

    // Find a solid block on the west border column of chunk (0,0).
    int border_y = -1;
    for (int y = kChunkHeight - 1; y >= 0; --y) {
        if (is_solid(streamer.world().block_at_world(0, y, 8))) {
            border_y = y;
            break;
        }
    }
    REQUIRE(border_y >= 0);

    const BlockEditResult edited =
        break_block(streamer.world(), make_hit(0, border_y, 8, 1, 0, 0));
    REQUIRE(edited.changed);

    const std::vector<ChunkCoord> affected = affected_chunks(0, 8);
    REQUIRE(affected.size() == 2u);  // centre (0,0) + west (-1,0)
    for (const ChunkCoord coord : affected) {
        streamer.invalidate_chunk(coord);
    }

    ready_log.clear();
    REQUIRE(settle(ChunkCoord{0, 0}, 9u));
    CHECK(ready_contains(ready_log, ChunkCoord{0, 0}));
    CHECK(ready_contains(ready_log, ChunkCoord{-1, 0}));
    CHECK(streamer.world().block_at_world(0, border_y, 8) == BlockType::Air);
}
