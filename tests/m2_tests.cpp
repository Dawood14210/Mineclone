// M2 unit tests: frustum culling, the job system, seeded world
// generation, the chunk World store, neighbour-aware snapshots/meshing,
// and the chunk streamer (generation on workers -> harvest on the main
// thread, bounded memory). Pure logic (no raylib), headless:
//   ctest --test-dir build

#include <doctest/doctest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <thread>

#include "chunk.hpp"
#include "chunk_mesher.hpp"
#include "chunk_snapshot.hpp"
#include "chunk_streamer.hpp"
#include "free_camera.hpp"
#include "frustum.hpp"
#include "job_system.hpp"
#include "vec3.hpp"
#include "world.hpp"
#include "worldgen.hpp"

using namespace cubestead::engine;
using namespace cubestead::game;

namespace {

bool is_near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

bool vec_is_near(const Vec3& a, const Vec3& b, float eps = 1e-4f) {
    return is_near(a.x, b.x, eps) && is_near(a.y, b.y, eps) && is_near(a.z, b.z, eps);
}

bool box_intersects(const Frustum& frustum, float cx, float cy, float cz, float half) {
    return frustum.intersects_aabb(Vec3{cx - half, cy - half, cz - half},
                                   Vec3{cx + half, cy + half, cz + half});
}

std::array<Chunk, 9> empty_neighbourhood(ChunkCoord center) {
    std::array<Chunk, 9> chunks;
    chunks.fill(Chunk{});
    int index = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            chunks[static_cast<std::size_t>(index)] =
                Chunk(ChunkCoord{center.x + dx, center.z + dz});
            ++index;
        }
    }
    return chunks;
}

}  // namespace

TEST_CASE("FreeCamera up vector") {
    const FreeCamera level;
    CHECK(vec_is_near(level.up(), Vec3{0.0f, 1.0f, 0.0f}));

    const FreeCamera turned(Vec3{0.0f, 0.0f, 0.0f}, 90.0f, 0.0f, 75.0f);
    CHECK(vec_is_near(turned.up(), Vec3{0.0f, 1.0f, 0.0f}));

    // Orthonormal basis at an arbitrary orientation.
    const FreeCamera tilted(Vec3{0.0f, 0.0f, 0.0f}, 30.0f, -40.0f);
    CHECK(is_near(dot(tilted.up(), tilted.forward()), 0.0f, 1e-3f));
    CHECK(is_near(dot(tilted.up(), tilted.right()), 0.0f, 1e-3f));
    CHECK(is_near(length(tilted.up()), 1.0f, 1e-3f));

    // Looking almost straight up, camera up has tipped over to face +Z.
    const FreeCamera steep(Vec3{0.0f, 0.0f, 0.0f}, 0.0f, 89.0f);
    CHECK(steep.up().z > 0.9f);
    CHECK(steep.up().y > 0.0f);
    CHECK(steep.up().y < 0.1f);
}

TEST_CASE("Frustum culling of axis-aligned boxes") {
    // Camera at the origin looking down -Z, 90 degree vertical FOV.
    const Frustum frustum = Frustum::from_camera(
        Vec3{0.0f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, -1.0f}, Vec3{1.0f, 0.0f, 0.0f},
        Vec3{0.0f, 1.0f, 0.0f}, 90.0f, 1.0f, 0.1f, 100.0f);

    CHECK(box_intersects(frustum, 0.0f, 0.0f, -10.0f, 1.0f));       // ahead
    CHECK_FALSE(box_intersects(frustum, 0.0f, 0.0f, 10.0f, 1.0f));   // behind
    CHECK_FALSE(box_intersects(frustum, -20.0f, 0.0f, -10.0f, 1.0f));  // left (45 deg edge at depth 10)
    CHECK_FALSE(box_intersects(frustum, 0.0f, 20.0f, -10.0f, 1.0f));   // above
    CHECK_FALSE(box_intersects(frustum, 0.0f, -20.0f, -10.0f, 1.0f));  // below
    CHECK(box_intersects(frustum, 0.0f, 0.0f, 0.0f, 50.0f));         // surrounds camera
    CHECK_FALSE(box_intersects(frustum, 0.0f, 0.0f, -210.0f, 1.0f));  // beyond far plane
    CHECK_FALSE(box_intersects(frustum, 0.0f, 0.0f, -0.05f, 0.01f));  // inside near plane

    // A wide aspect widens the horizontal FOV: at depth 10 a box at x=16 is
    // inside for aspect 2 (half-width 20) but outside for aspect 1 (10).
    const Frustum wide = Frustum::from_camera(
        Vec3{0.0f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, -1.0f}, Vec3{1.0f, 0.0f, 0.0f},
        Vec3{0.0f, 1.0f, 0.0f}, 90.0f, 2.0f, 0.1f, 100.0f);
    CHECK(box_intersects(wide, 16.0f, 0.0f, -10.0f, 1.0f));
    CHECK_FALSE(box_intersects(frustum, 16.0f, 0.0f, -10.0f, 1.0f));
}

TEST_CASE("JobSystem runs jobs on workers and returns results") {
    JobSystem jobs(2);
    CHECK(jobs.thread_count() == 2u);

    std::vector<std::future<int>> futures;
    for (int i = 0; i < 16; ++i) {
        futures.push_back(jobs.submit([i]() { return i * i; }));
    }
    int sum = 0;
    for (int i = 0; i < 16; ++i) {
        const int value = futures[static_cast<std::size_t>(i)].get();
        CHECK(value == i * i);
        sum += value;
    }
    CHECK(sum == 1240);  // 0^2 + ... + 15^2
    jobs.wait_idle();
    CHECK(jobs.pending_count() == 0u);
}

TEST_CASE("JobSystem captures exceptions into the future") {
    JobSystem jobs(1);
    auto future = jobs.submit([]() -> int { throw std::runtime_error("boom"); });
    bool caught = false;
    try {
        (void)future.get();
    } catch (const std::runtime_error&) {
        caught = true;
    }
    CHECK(caught);
}

TEST_CASE("JobSystem wait_idle drains many small jobs") {
    JobSystem jobs(3);
    std::atomic<int> counter{0};
    for (int i = 0; i < 100; ++i) {
        auto discarded = jobs.submit([&counter]() { counter.fetch_add(1); });
        (void)discarded;  // completion is awaited via wait_idle() below
    }
    jobs.wait_idle();
    CHECK(counter.load() == 100);
    CHECK(jobs.pending_count() == 0u);
}

TEST_CASE("Worldgen is deterministic per seed") {
    const WorldGenParams params{42, 48, 0.01f, 4, 52.0f, 16.0f};
    const WorldGenerator a(params);
    const WorldGenerator b(params);

    CHECK(a.generate(ChunkCoord{0, 0}) == b.generate(ChunkCoord{0, 0}));
    CHECK(a.generate(ChunkCoord{-3, 2}) == b.generate(ChunkCoord{-3, 2}));
    CHECK(a.terrain_height(-100, 55) == b.terrain_height(-100, 55));

    WorldGenParams other = params;
    other.seed = 43;
    const WorldGenerator c(other);
    CHECK_FALSE(a.generate(ChunkCoord{0, 0}) == c.generate(ChunkCoord{0, 0}));

    CHECK(a.generate(ChunkCoord{-3, 2}).coord() == ChunkCoord{-3, 2});
}

TEST_CASE("Worldgen heights are bounded") {
    const WorldGenerator gen;
    for (int z = -320; z <= 320; z += 17) {
        for (int x = -320; x <= 320; x += 17) {
            const int h = gen.terrain_height(x, z);
            CHECK(h >= 2);
            CHECK(h <= 120);
        }
    }

    // Above the maximum terrain height, generated chunks are always air.
    const Chunk chunk = gen.generate(ChunkCoord{-2, 3});
    for (int y = 121; y < kChunkHeight; ++y) {
        CHECK(chunk.get(5, y, 5) == BlockType::Air);
    }
}

TEST_CASE("Worldgen column layout follows the sea-level rules") {
    const WorldGenerator gen;  // defaults: sea level 48
    const int sea = gen.sea_level();
    CHECK(sea == 48);

    // Column layout including biomes (P2): beaches and hot lowlands are
    // sand over sandstone; cold lands and peaks wear snow over dirt.
    const auto expected_at = [&gen, sea](int wx, int wz, int height, int y) {
        const float climate = gen.climate_at(wx, wz);
        const bool desert = climate > 0.4f && height <= sea + 8;
        const bool sandy = height <= sea + 1 || desert;
        const bool snowy =
            !sandy && (climate < -0.35f || height >= sea + 14);
        if (y == height) {
            return sandy ? BlockType::Sand
                         : (snowy ? BlockType::Snow : BlockType::Grass);
        }
        if (sandy && y >= height - 5) {
            return y >= height - 2 ? BlockType::Sand : BlockType::Sandstone;
        }
        if (!sandy && y >= height - 3) {
            return BlockType::Dirt;
        }
        return BlockType::Stone;
    };

    for (const ChunkCoord coord : {ChunkCoord{0, 0}, ChunkCoord{-1, -1}}) {
        const Chunk chunk = gen.generate(coord);
        const int origin_x = chunk_origin_coord(coord.x);
        const int origin_z = chunk_origin_coord(coord.z);
        for (int lz = 0; lz < kChunkDepth; ++lz) {
            for (int lx = 0; lx < kChunkWidth; ++lx) {
                const int h = gen.terrain_height(origin_x + lx, origin_z + lz);
                CHECK(chunk.get(lx, h, lz) ==
                      expected_at(origin_x + lx, origin_z + lz, h, h));
                CHECK(chunk.get(lx, h - 1, lz) ==
                      expected_at(origin_x + lx, origin_z + lz, h, h - 1));
                if (h > 4) {
                    CHECK(chunk.get(lx, 0, lz) == BlockType::Stone);
                }
                if (h < sea) {
                    CHECK(chunk.get(lx, h + 1, lz) == BlockType::Water);
                    CHECK(chunk.get(lx, sea, lz) == BlockType::Water);
                    CHECK(chunk.get(lx, sea + 1, lz) == BlockType::Air);
                } else {
                    CHECK(chunk.get(lx, h + 1, lz) == BlockType::Air);
                }
            }
        }
    }
}

TEST_CASE("Worldgen default seed produces terrain, beaches, and water near origin") {
    const WorldGenerator gen;  // seed 1337 (pinned FastNoiseLite: deterministic)
    std::array<std::size_t, static_cast<std::size_t>(BlockType::Count)> counts{};
    counts.fill(0u);
    int min_h = 1000;
    int max_h = -1;
    for (int cz = -1; cz <= 1; ++cz) {
        for (int cx = -1; cx <= 1; ++cx) {
            const Chunk chunk = gen.generate(ChunkCoord{cx, cz});
            for (const BlockType block : chunk.blocks()) {
                counts[static_cast<std::size_t>(block)] += 1u;
            }
            for (int lz = 0; lz < kChunkDepth; ++lz) {
                for (int lx = 0; lx < kChunkWidth; ++lx) {
                    const int h =
                        gen.terrain_height(chunk_origin_coord(cx) + lx,
                                           chunk_origin_coord(cz) + lz);
                    min_h = h < min_h ? h : min_h;
                    max_h = h > max_h ? h : max_h;
                }
            }
        }
    }
    CHECK(counts[static_cast<std::size_t>(BlockType::Grass)] > 0u);
    CHECK(counts[static_cast<std::size_t>(BlockType::Dirt)] > 0u);
    CHECK(counts[static_cast<std::size_t>(BlockType::Stone)] > 0u);
    CHECK(counts[static_cast<std::size_t>(BlockType::Sand)] > 0u);
    CHECK(counts[static_cast<std::size_t>(BlockType::Water)] > 0u);
    CHECK(min_h < 48);   // some columns dip below sea level...
    CHECK(max_h > 52);   // ...and some rise well above it
}

TEST_CASE("World store: ensure, insert, unload_far, world-space access") {
    WorldGenParams params;
    params.seed = 42;
    World world{WorldGenerator{params}};

    Chunk manual(ChunkCoord{0, 0});
    manual.set(1, 2, 3, BlockType::Glass);
    world.insert_chunk(manual);
    CHECK(world.chunk_count() == 1u);
    CHECK(world.has_chunk(ChunkCoord{0, 0}));
    CHECK(world.block_at_world(1, 2, 3) == BlockType::Glass);

    // ensure_chunk returns the already-loaded chunk unchanged.
    CHECK(world.ensure_chunk(ChunkCoord{0, 0}).get(1, 2, 3) == BlockType::Glass);
    CHECK(world.chunk_count() == 1u);

    // ensure_chunk generates deterministically from the seed.
    const Chunk& ensured = world.ensure_chunk(ChunkCoord{5, 5});
    CHECK(world.chunk_count() == 2u);
    const Chunk direct = WorldGenerator(params).generate(ChunkCoord{5, 5});
    CHECK(ensured == direct);
    CHECK(world.block_at_world(5 * 16 + 3, 10, 5 * 16 + 4) == direct.get(3, 10, 4));

    // Editing works in loaded chunks only.
    CHECK(world.set_block_world(1, 2, 3, BlockType::Stone));
    CHECK(world.block_at_world(1, 2, 3) == BlockType::Stone);
    CHECK_FALSE(world.set_block_world(500, 10, 500, BlockType::Stone));

    // unload_far evicts beyond the Chebyshev radius and reports the count.
    CHECK(world.unload_far(ChunkCoord{0, 0}, 1) == 1u);
    CHECK(world.chunk_count() == 1u);
    CHECK_FALSE(world.has_chunk(ChunkCoord{5, 5}));
    CHECK(world.block_at_world(5 * 16 + 3, 10, 5 * 16 + 4) == BlockType::Air);
    CHECK(world.unload_far(ChunkCoord{0, 0}, 1) == 0u);

    CHECK(world.unload_chunk(ChunkCoord{0, 0}));
    CHECK_FALSE(world.unload_chunk(ChunkCoord{0, 0}));
    CHECK(world.chunk_count() == 0u);
}

TEST_CASE("Snapshot meshing culls faces between neighbouring chunks") {
    // Centre chunk has one stone on its east edge; the east neighbour has
    // one stone touching it. With the halo, the shared faces disappear.
    std::array<Chunk, 9> chunks = empty_neighbourhood(ChunkCoord{0, 0});
    chunks[4].set(15, 10, 5, BlockType::Stone);  // centre, east edge
    chunks[5].set(0, 10, 5, BlockType::Stone);   // east neighbour, west edge

    const ChunkSnapshot snapshot = make_snapshot_from_chunks(ChunkCoord{0, 0}, chunks);
    CHECK(snapshot.block_at_world(16, 10, 5) == BlockType::Stone);  // halo copy
    CHECK(snapshot.block_at_world(15, 10, 5) == BlockType::Stone);  // centre block
    CHECK(snapshot.block_at_world(-1, 10, 5) == BlockType::Air);    // west halo empty
    CHECK(build_chunk_mesh(snapshot).total_face_count() == 5u);

    // The same block meshed alone (M1 path) keeps all 6 faces.
    CHECK(build_chunk_mesh(chunks[4]).total_face_count() == 6u);

    // From the east neighbour's perspective the shared faces also vanish.
    std::array<Chunk, 9> east_chunks = empty_neighbourhood(ChunkCoord{1, 0});
    east_chunks[4].set(0, 10, 5, BlockType::Stone);
    east_chunks[3].set(15, 10, 5, BlockType::Stone);  // west neighbour is (0,0)
    const ChunkSnapshot east_snapshot =
        make_snapshot_from_chunks(ChunkCoord{1, 0}, east_chunks);
    CHECK(build_chunk_mesh(east_snapshot).total_face_count() == 5u);
}

TEST_CASE("Snapshot from World uses loaded neighbour chunks") {
    World world{WorldGenerator{WorldGenParams{}}};
    Chunk west(ChunkCoord{0, 0});
    west.set(15, 10, 5, BlockType::Stone);
    Chunk east(ChunkCoord{1, 0});
    east.set(0, 10, 5, BlockType::Stone);
    world.insert_chunk(west);
    world.insert_chunk(east);

    const ChunkSnapshot snapshot = make_snapshot_from_world(world, ChunkCoord{0, 0});
    CHECK(snapshot.block_at_world(16, 10, 5) == BlockType::Stone);
    CHECK(build_chunk_mesh(snapshot).total_face_count() == 5u);
}

TEST_CASE("Streamer radius math") {
    using CS = ChunkStreamer;
    CHECK(CS::in_radius(ChunkCoord{0, 0}, ChunkCoord{0, 0}, 0));
    CHECK(CS::in_radius(ChunkCoord{1, -1}, ChunkCoord{0, 0}, 1));
    CHECK_FALSE(CS::in_radius(ChunkCoord{2, 0}, ChunkCoord{0, 0}, 1));
    CHECK(CS::in_radius(ChunkCoord{-4, 3}, ChunkCoord{-1, 0}, 3));
    CHECK_FALSE(CS::in_radius(ChunkCoord{-5, 3}, ChunkCoord{-1, 0}, 3));

    const auto single = CS::chunks_in_radius(ChunkCoord{3, -2}, 0);
    REQUIRE(single.size() == 1u);
    CHECK(single[0] == ChunkCoord{3, -2});

    const auto ring = CS::chunks_in_radius(ChunkCoord{0, 0}, 1);
    REQUIRE(ring.size() == 9u);
    CHECK(ring[0] == ChunkCoord{0, 0});  // nearest first
    int prev_dist = -1;
    for (const ChunkCoord coord : ring) {
        const int dist = coord.x * coord.x + coord.z * coord.z;
        CHECK(dist >= prev_dist);
        prev_dist = dist;
    }
    CHECK(CS::chunks_in_radius(ChunkCoord{0, 0}, 2).size() == 25u);
}

TEST_CASE("Streamer generates, meshes, stores, and unloads chunks") {
    WorldGenParams params;
    params.seed = 42;
    ChunkStreamer streamer(params, /*render_radius_chunks=*/1, /*worker_threads=*/2);

    const auto settle = [&streamer](ChunkCoord focus, std::size_t expected) {
        for (int attempt = 0; attempt < 20000; ++attempt) {
            (void)streamer.update(focus);
            if (streamer.meshed_count() == expected) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return streamer.meshed_count() == expected;
    };

    // Radius 1 around the origin: 9 chunks generated+meshed on workers.
    REQUIRE(settle(ChunkCoord{0, 0}, 9u));
    CHECK(streamer.chunk_count() == 9u);
    CHECK(streamer.inflight_count() == 0u);
    const Chunk* centre = streamer.world().find_chunk(ChunkCoord{0, 0});
    REQUIRE(centre != nullptr);
    CHECK(*centre == WorldGenerator(params).generate(ChunkCoord{0, 0}));

    // Teleport far away: the next update evicts all 9 old chunks (bounded
    // memory) and reports them for GPU freeing.
    const StreamerUpdate jump = streamer.update(ChunkCoord{20, 0});
    CHECK(jump.unloaded.size() == 9u);
    CHECK(streamer.world().find_chunk(ChunkCoord{0, 0}) == nullptr);
    CHECK(streamer.world().chunk_count() <= 9u);

    // The new neighbourhood settles at exactly the radius again.
    REQUIRE(settle(ChunkCoord{20, 0}, 9u));
    CHECK(streamer.chunk_count() == 9u);
    CHECK(streamer.world().find_chunk(ChunkCoord{20, 0}) != nullptr);
    CHECK(streamer.world().find_chunk(ChunkCoord{0, 0}) == nullptr);
}
