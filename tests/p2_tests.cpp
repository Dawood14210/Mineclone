// P2 unit tests: creative flight, swimming, day cycle, block light,
// (hover, vertical control, collision, sprint boost, glowstone flood
// fill). Pure logic against hand-built Worlds, headless:
//   ctest --test-dir build

#include <doctest/doctest.h>

#include <cmath>

#include "block.hpp"
#include "chunk.hpp"
#include "chunk_mesher.hpp"
#include "clouds.hpp"
#include "ambient.hpp"
#include "particles.hpp"
#include "atlas.hpp"
#include "mining.hpp"
#include "mobs.hpp"
#include "viewmodel.hpp"
#include "weather.hpp"
#include "chunk_snapshot.hpp"
#include "day_cycle.hpp"
#include "editing.hpp"
#include "lighting.hpp"
#include "transparent_sort.hpp"
#include "player.hpp"
#include "vec3.hpp"
#include "world.hpp"
#include "worldgen.hpp"

using namespace cubestead::engine;
using namespace cubestead::game;

namespace {

bool is_near(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

constexpr int kFloorTop = 10;  // stone fills y in [0, kFloorTop)

// Flat floor with top at kFloorTop (x in [-16, 64), z in [0, 16)), plus a
// wall plane at x = 20 rising from the floor to y = 30.
World make_flight_world() {
    World world{WorldGenerator{WorldGenParams{}}};
    for (int cx : {-1, 0, 1, 2}) {
        Chunk chunk(ChunkCoord{cx, 0});
        chunk.fill(BlockType::Stone);
        for (int y = kFloorTop; y < kChunkHeight; ++y) {
            for (int z = 0; z < kChunkDepth; ++z) {
                for (int x = 0; x < kChunkWidth; ++x) {
                    chunk.set(x, y, z, BlockType::Air);
                }
            }
        }
        world.insert_chunk(chunk);
    }
    // Wall at world x = 20 (local x = 4 of chunk cx=1), z in [0, 16).
    for (int y = kFloorTop; y < 30; ++y) {
        for (int z = 0; z < kChunkDepth; ++z) {
            REQUIRE(world.set_block_world(20, y, z, BlockType::Stone));
        }
    }
    return world;
}

void run_steps(Player& player, const World& world, const PlayerInput& input,
               int steps) {
    for (int i = 0; i < steps; ++i) {
        player.step(Player::kFixedStep, input, world);
    }
}

}  // namespace

TEST_CASE("Flight hovers in place without input") {
    World world = make_flight_world();
    Player player(Vec3{8.5f, 15.0f, 8.5f});
    CHECK_FALSE(player.flying());

    player.set_flying(true);
    CHECK(player.flying());
    run_steps(player, world, PlayerInput{}, 120);  // 2 seconds

    CHECK(is_near(player.position().y, 15.0f));
    CHECK(is_near(player.position().x, 8.5f));
    CHECK(is_near(player.velocity().y, 0.0f));
    CHECK_FALSE(player.on_ground());
}

TEST_CASE("Flight ascends and descends under up/down input") {
    World world = make_flight_world();
    Player player(Vec3{8.5f, 15.0f, 8.5f});
    player.set_flying(true);

    PlayerInput up;
    up.up = true;
    run_steps(player, world, up, 60);  // 1 s at kFlySpeed
    CHECK(is_near(player.position().y, 15.0f + Player::kFlySpeed, 0.05f));

    PlayerInput down;
    down.down = true;
    run_steps(player, world, down, 60);
    CHECK(is_near(player.position().y, 15.0f, 0.05f));
}

TEST_CASE("Flight still collides with floor and walls") {
    World world = make_flight_world();

    // Descend onto the floor and stay there (no tunnelling).
    Player descend(Vec3{8.5f, 15.0f, 8.5f});
    descend.set_flying(true);
    PlayerInput down;
    down.down = true;
    run_steps(descend, world, down, 300);
    CHECK(is_near(descend.position().y, static_cast<float>(kFloorTop)));
    CHECK(descend.on_ground());

    // Fly east (+X, yaw 90) into the wall plane at x = 20.
    Player east(Vec3{8.5f, 15.0f, 8.5f}, /*yaw=*/90.0f);
    east.set_flying(true);
    PlayerInput forward;
    forward.forward = true;
    run_steps(east, world, forward, 300);
    CHECK(east.position().x > 19.6f);
    CHECK(east.position().x < 19.8f);  // stopped by the wall (20 - halfWidth)
}

TEST_CASE("Sprint flight covers twice the distance") {
    World world = make_flight_world();

    PlayerInput walk;
    walk.forward = true;
    Player walker(Vec3{8.5f, 15.0f, 8.5f});
    walker.set_flying(true);
    run_steps(walker, world, walk, 60);
    const float walk_distance = 8.5f - walker.position().z;  // yaw 0 faces -Z

    PlayerInput sprint;
    sprint.forward = true;
    sprint.sprint = true;
    Player sprinter(Vec3{8.5f, 15.0f, 8.5f});
    sprinter.set_flying(true);
    run_steps(sprinter, world, sprint, 60);
    const float sprint_distance = 8.5f - sprinter.position().z;

    CHECK(is_near(walk_distance, Player::kFlySpeed, 0.05f));
    CHECK(is_near(sprint_distance,
                  Player::kFlySpeed * Player::kFlySprintMultiplier, 0.05f));
}

TEST_CASE("Toggling flight off mid-air resumes gravity") {
    World world = make_flight_world();
    Player player(Vec3{8.5f, 25.0f, 8.5f});
    player.set_flying(true);
    run_steps(player, world, PlayerInput{}, 30);
    REQUIRE(is_near(player.position().y, 25.0f, 0.05f));  // hovering

    player.set_flying(false);
    CHECK_FALSE(player.flying());
    CHECK(is_near(player.velocity().y, 0.0f));  // no leftover momentum
    run_steps(player, world, PlayerInput{}, 600);
    CHECK(player.on_ground());
    CHECK(is_near(player.position().y, static_cast<float>(kFloorTop)));
}

namespace {

// Pool world: lakebed top at y=10, water filling y in [10, 14) for
// x in [4, 20), and a shore plateau with top at y=14 for x in [20, 32)
// (the same height as the water surface, so a swimmer at the surface can
// step straight onto it).
World make_swim_world() {
    World world{WorldGenerator{WorldGenParams{}}};
    for (int cx : {-1, 0, 1}) {
        Chunk chunk(ChunkCoord{cx, 0});
        chunk.fill(BlockType::Stone);
        for (int y = kFloorTop; y < kChunkHeight; ++y) {
            for (int z = 0; z < kChunkDepth; ++z) {
                for (int x = 0; x < kChunkWidth; ++x) {
                    chunk.set(x, y, z, BlockType::Air);
                }
            }
        }
        world.insert_chunk(chunk);
    }
    for (int wz = 0; wz < kChunkDepth; ++wz) {
        for (int wx = 4; wx < 20; ++wx) {
            for (int wy = kFloorTop; wy < 14; ++wy) {
                REQUIRE(world.set_block_world(wx, wy, wz, BlockType::Water));
            }
        }
        for (int wx = 20; wx < 32; ++wx) {
            for (int wy = kFloorTop; wy < 14; ++wy) {
                REQUIRE(world.set_block_world(wx, wy, wz, BlockType::Stone));
            }
        }
    }
    return world;
}

}  // namespace

TEST_CASE("Swimming sinks slowly and reports in-water state") {
    World world = make_swim_world();
    Player player(Vec3{12.5f, 13.5f, 8.5f});  // feet near the water surface
    CHECK_FALSE(player.in_water());

    run_steps(player, world, PlayerInput{}, 1);
    CHECK(player.in_water());

    run_steps(player, world, PlayerInput{}, 59);  // 1 s total, no input
    CHECK(player.in_water());
    CHECK(is_near(player.velocity().y, -Player::kSwimSinkSpeed, 0.15f));
    CHECK(player.position().y < 12.5f);   // sank...
    CHECK(player.position().y > 10.5f);   // ...but slowly (not terminal fall)
}

TEST_CASE("Holding jump swims upward out of the water") {
    World world = make_swim_world();
    Player player(Vec3{12.5f, 10.0f, 8.5f});  // standing on the lakebed
    PlayerInput swim;
    swim.jump = true;

    float max_y = player.position().y;
    for (int i = 0; i < 90; ++i) {
        player.step(Player::kFixedStep, swim, world);
        max_y = player.position().y > max_y ? player.position().y : max_y;
    }
    // Rose from the lakebed (10) to at least the surface level (14).
    CHECK(max_y >= 14.0f);
}

TEST_CASE("Horizontal movement is slower while swimming") {
    World world = make_swim_world();
    Player player(Vec3{12.5f, 12.0f, 8.5f});  // yaw 0: forward is -Z
    PlayerInput forward;
    forward.forward = true;
    run_steps(player, world, forward, 60);  // 1 s

    const float distance = 8.5f - player.position().z;
    CHECK(is_near(distance, Player::kWalkSpeed * Player::kSwimSpeedFactor, 0.15f));
}

TEST_CASE("A swimmer can climb out onto a 1-block shore") {
    World world = make_swim_world();
    Player player(Vec3{10.5f, 10.0f, 8.5f}, /*yaw=*/90.0f);  // face +X (shore)
    PlayerInput swim_east;
    swim_east.forward = true;
    swim_east.jump = true;
    // Track the climb-out itself: afterwards the bunny-hopping player may
    // wander off the fixture's east edge and fall, which is fine.
    bool reached_shore = false;
    for (int i = 0; i < 600; ++i) {
        player.step(Player::kFixedStep, swim_east, world);
        if (player.position().x > 21.0f && player.position().y > 13.5f) {
            reached_shore = true;
        }
    }
    CHECK(reached_shore);
}

TEST_CASE("Falling into water decelerates to the sink speed") {
    World world = make_swim_world();
    Player player(Vec3{12.5f, 30.0f, 8.5f});
    for (int i = 0; i < 600 && !player.in_water(); ++i) {
        player.step(Player::kFixedStep, PlayerInput{}, world);
    }
    REQUIRE(player.in_water());
    run_steps(player, world, PlayerInput{}, 30);
    CHECK(player.velocity().y > -3.0f);  // no longer at terminal velocity
    CHECK(is_near(player.velocity().y, -Player::kSwimSinkSpeed, 0.15f));
}

TEST_CASE("Flight overrides swimming") {
    World world = make_swim_world();
    Player player(Vec3{12.5f, 12.0f, 8.5f});  // inside the water volume
    player.set_flying(true);
    run_steps(player, world, PlayerInput{}, 10);
    CHECK(player.flying());
    CHECK_FALSE(player.in_water());
    CHECK(is_near(player.position().y, 12.0f));  // hovering, not sinking
}

TEST_CASE("Day cycle wraps, lights noon and midnight (P2)") {
    DayCycle cycle;
    cycle.phase = 0.99f;
    cycle.advance(DayCycle::kDayLengthSeconds * 0.02f);
    CHECK(is_near(cycle.phase, 0.01f, 0.002f));
    cycle.advance(0.0f);
    cycle.advance(-5.0f);
    CHECK(is_near(cycle.phase, 0.01f, 0.002f));  // non-positive dt ignored

    // Noon: full daylight, classic sky, untinted light.
    cycle.phase = 0.25f;
    CHECK(is_near(cycle.sun_elevation(), 1.0f, 1e-3f));
    CHECK(is_near(cycle.daylight(), 1.0f, 1e-3f));
    const SkyColor noon_sky = cycle.sky_color();
    CHECK(is_near(noon_sky.r, 0.40f, 0.01f));
    CHECK(is_near(noon_sky.g, 0.75f, 0.01f));
    CHECK(is_near(noon_sky.b, 1.00f, 0.01f));
    const SkyColor noon_tint = cycle.sun_tint();
    CHECK(is_near(noon_tint.r, 1.0f, 0.01f));
    CHECK(is_near(noon_tint.g, 1.0f, 0.01f));
    CHECK(is_near(noon_tint.b, 1.0f, 0.01f));
    CHECK(cycle.hour_of_day() == 12);
    CHECK(cycle.minute_of_day() == 720);  // minutes since midnight

    // Midnight: no daylight, near-black sky, dim blue tint.
    cycle.phase = 0.75f;
    CHECK(is_near(cycle.daylight(), 0.0f, 1e-3f));
    const SkyColor night_sky = cycle.sky_color();
    CHECK(night_sky.r < 0.05f);
    CHECK(night_sky.b < 0.12f);
    const SkyColor night_tint = cycle.sun_tint();
    CHECK(night_tint.b > night_tint.r);  // blue moonlight
    CHECK(night_tint.g < 0.5f);
    CHECK(cycle.hour_of_day() == 0);

    // Sunrise/sunset are warm; clock reads 06:00 / 18:00.
    cycle.phase = 0.0f;
    CHECK(cycle.hour_of_day() == 6);
    CHECK(cycle.minute_of_day() == 360);
    const SkyColor dawn_sky = cycle.sky_color();
    CHECK(dawn_sky.r > dawn_sky.b);
    cycle.phase = 0.5f;
    CHECK(cycle.hour_of_day() == 18);

    // Morning brightens monotonically toward noon (before saturating).
    cycle.phase = 0.02f;
    const float early = cycle.daylight();
    cycle.phase = 0.06f;
    CHECK(cycle.daylight() > early);

    // Start phase is a morning value.
    cycle.phase = DayCycle::kStartPhase;
    CHECK(cycle.hour_of_day() == 7);
}

TEST_CASE("Sky light seeds open columns at 15 (P2 block light)") {
    Chunk chunk(ChunkCoord{0, 0});  // all air
    const ChunkSnapshot snapshot = make_snapshot_from_chunk(chunk);
    const ChunkLighting lighting = compute_lighting(snapshot);
    CHECK(lighting.sky_at_world(snapshot, 8, 64, 8) == 15);
    CHECK(lighting.sky_at_world(snapshot, 8, 0, 8) == 15);
    CHECK(lighting.block_at_world(snapshot, 8, 64, 8) == 0);
}

TEST_CASE("Sky light decays down a sealed tunnel (P2 block light)") {
    // Solid stone everywhere except an open sky shaft at the west edge
    // and a 1-cell air tunnel at y=10, z=0: light enters only from the
    // shaft mouth, losing 1 per cell along the tunnel.
    const ChunkSnapshot snapshot = make_snapshot(
        ChunkCoord{0, 0}, [](int x, int y, int z) -> BlockType {
            if (x == -1) {
                return BlockType::Air;  // open sky shaft (padded edge)
            }
            if (y == 10 && z == 0) {
                return BlockType::Air;  // tunnel
            }
            return BlockType::Stone;
        });
    const ChunkLighting lighting = compute_lighting(snapshot);
    CHECK(lighting.sky_at_world(snapshot, -1, 10, 0) == 15);  // shaft cell
    // Centre is 9 steps east of the shaft: 15 - 9 = 6.
    CHECK(lighting.sky_at_world(snapshot, 8, 10, 0) == 6);
    CHECK(lighting.block_at_world(snapshot, 8, 10, 0) == 0);
}

TEST_CASE("Sky light attenuates by 2 per water cell (P2 block light)") {
    const ChunkSnapshot snapshot = make_snapshot(
        ChunkCoord{0, 0}, [](int, int y, int) -> BlockType {
            if (y < 10) {
                return BlockType::Stone;
            }
            if (y < 13) {
                return BlockType::Water;
            }
            return BlockType::Air;
        });
    const ChunkLighting lighting = compute_lighting(snapshot);
    CHECK(lighting.sky_at_world(snapshot, 8, 13, 8) == 15);  // air above water
    CHECK(lighting.sky_at_world(snapshot, 8, 12, 8) == 13);  // top water cell
    CHECK(lighting.sky_at_world(snapshot, 8, 11, 8) == 11);
    CHECK(lighting.sky_at_world(snapshot, 8, 10, 8) == 9);
}

TEST_CASE("Glowstone emits block light that decays and stops at stone (P2)") {
    Chunk chunk(ChunkCoord{0, 0});
    chunk.set(8, 10, 8, BlockType::Glowstone);
    const ChunkSnapshot snapshot = make_snapshot_from_chunk(chunk);
    const ChunkLighting lighting = compute_lighting(snapshot);
    CHECK(lighting.block_at_world(snapshot, 8, 10, 8) == 15);   // source cell
    CHECK(lighting.block_at_world(snapshot, 9, 10, 8) == 14);   // 1 step
    CHECK(lighting.block_at_world(snapshot, 8, 12, 8) == 13);   // 2 steps up
    CHECK(lighting.block_at_world(snapshot, 12, 10, 8) == 11);  // 4 steps
    // Opaque cells carry no sky light, and the lamp adds no sky light.
    CHECK(lighting.sky_at_world(snapshot, 8, 10, 8) == 0);

    // A lamp sealed inside a stone shell lights nothing outside it.
    Chunk sealed(ChunkCoord{0, 0});
    sealed.set(8, 10, 8, BlockType::Glowstone);
    const int kShell[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
                              {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const auto& offset : kShell) {
        sealed.set(8 + offset[0], 10 + offset[1], 8 + offset[2],
                   BlockType::Stone);
    }
    const ChunkSnapshot sealed_snapshot = make_snapshot_from_chunk(sealed);
    const ChunkLighting sealed_lighting = compute_lighting(sealed_snapshot);
    CHECK(sealed_lighting.block_at_world(sealed_snapshot, 8, 10, 8) == 15);
    CHECK(sealed_lighting.block_at_world(sealed_snapshot, 10, 10, 8) == 0);
    CHECK(sealed_lighting.block_at_world(sealed_snapshot, 8, 13, 8) == 0);
}

TEST_CASE("Mesher folds block light into vertex colours (P2)") {
    // Sealed stone room with an air pocket; the floor block at (8,10,8)
    // has its top face sampled in the air cell (8,11,8).
    const auto room_snapshot = [](bool lamp) {
        return make_snapshot(ChunkCoord{0, 0},
                             [lamp](int x, int y, int z) -> BlockType {
                                 if (lamp && x == 11 && y == 11 && z == 8) {
                                     return BlockType::Glowstone;
                                 }
                                 const bool pocket = y >= 11 && y <= 13 &&
                                                     x >= 5 && x <= 12 &&
                                                     z >= 5 && z <= 12;
                                 return pocket ? BlockType::Air
                                               : BlockType::Stone;
                             });
    };
    const auto floor_top_grays = [](const ChunkSnapshot& snapshot) {
        const ChunkMeshData mesh = build_chunk_mesh(snapshot);
        std::vector<int> grays;
        for (const SubMeshData& sub : mesh.submeshes) {
            for (std::size_t f = 0; f < sub.face_count(); ++f) {
                if (sub.normals[(f * 4u) * 3u + 1u] != 1.0f) {
                    continue;  // not a top face
                }
                float cx = 0.0f, cy = 0.0f, cz = 0.0f;
                for (int c = 0; c < 4; ++c) {
                    cx += sub.positions[(f * 4u + static_cast<std::size_t>(c)) * 3u];
                    cy += sub.positions[(f * 4u + static_cast<std::size_t>(c)) * 3u + 1u];
                    cz += sub.positions[(f * 4u + static_cast<std::size_t>(c)) * 3u + 2u];
                }
                if (std::fabs(cx / 4.0f - 8.5f) < 0.01f &&
                    std::fabs(cy / 4.0f - 11.0f) < 0.01f &&
                    std::fabs(cz / 4.0f - 8.5f) < 0.01f) {
                    for (int c = 0; c < 4; ++c) {
                        grays.push_back(
                            sub.colors[(f * 4u + static_cast<std::size_t>(c)) * 4u]);
                    }
                }
            }
        }
        return grays;
    };

    const std::vector<int> dark = floor_top_grays(room_snapshot(false));
    const std::vector<int> lit = floor_top_grays(room_snapshot(true));
    REQUIRE(dark.size() == 4u);
    REQUIRE(lit.size() == 4u);
    // Sealed room: sky 0 -> light curve 0.30 -> gray ~76.
    CHECK(dark[0] >= 74);
    CHECK(dark[0] <= 78);
    // Lamp 3 cells from the sampled cell: block level 12 -> curve 0.879.
    CHECK(lit[0] > 200);
    CHECK(lit[0] > dark[0] + 100);
}

TEST_CASE("block_change_affects_light classifies edits (P2)") {
    using B = BlockType;
    CHECK(block_change_affects_light(B::Air, B::Stone));       // opacity
    CHECK(block_change_affects_light(B::Air, B::Glowstone));   // emission
    CHECK(block_change_affects_light(B::Glowstone, B::Air));   // removal
    CHECK(block_change_affects_light(B::Air, B::Water));       // attenuation
    CHECK(block_change_affects_light(B::Stone, B::Glass));     // opacity loss
    CHECK_FALSE(block_change_affects_light(B::Stone, B::Dirt));
    CHECK_FALSE(block_change_affects_light(B::Grass, B::Dirt));
    CHECK_FALSE(block_change_affects_light(B::Water, B::Leaves));  // both cost 2
    CHECK_FALSE(block_change_affects_light(B::Stone, B::Stone));
}

TEST_CASE("Light-affecting edits invalidate a 5x5 neighbourhood (P2)") {
    const std::vector<ChunkCoord> wide = affected_chunks(8, 8, true);
    CHECK(wide.size() == 25u);
    CHECK(wide.front() == ChunkCoord{0, 0});
    for (std::size_t i = 0; i < wide.size(); ++i) {
        for (std::size_t j = i + 1; j < wide.size(); ++j) {
            CHECK_FALSE(wide[i] == wide[j]);  // no duplicates
        }
    }
    bool corner = false;
    bool edge = false;
    for (const ChunkCoord coord : wide) {
        corner = corner || (coord == ChunkCoord{2, 2});
        edge = edge || (coord == ChunkCoord{-2, 1});
    }
    CHECK(corner);  // (+2,+2) diagonal included
    CHECK(edge);    // (-2,+1) included

    // Border cells still dedupe to exactly 25 unique chunks.
    CHECK(affected_chunks(0, 0, true).size() == 25u);
    // Default behaviour is unchanged.
    CHECK(affected_chunks(8, 8).size() == 1u);
    CHECK(affected_chunks(0, 8).size() == 2u);
}

TEST_CASE("Render pose interpolates between physics steps (P2)") {
    World world = make_flight_world();
    Player player(Vec3{8.5f, 15.0f, 8.5f});
    player.set_flying(true);

    // Before any step the bracket is collapsed: every alpha is the eye.
    const Player::RenderPose initial = player.render_pose(0.0f);
    CHECK(is_near(initial.eye.x, 8.5f));
    CHECK(is_near(initial.eye.y, 15.0f + Player::kEyeHeight));
    CHECK(is_near(player.render_pose(0.7f).eye.z, initial.eye.z));

    PlayerInput forward{};
    forward.forward = true;  // yaw 0 -> -Z at fly speed
    run_steps(player, world, forward, 30);

    const Player::RenderPose at_prev = player.render_pose(0.0f);
    const Player::RenderPose at_curr = player.render_pose(1.0f);
    const Player::RenderPose at_mid = player.render_pose(0.5f);

    // alpha 1 is exactly the live eye position.
    CHECK(is_near(at_curr.eye.x, player.eye_position().x));
    CHECK(is_near(at_curr.eye.y, player.eye_position().y));
    CHECK(is_near(at_curr.eye.z, player.eye_position().z));
    // The bracket spans exactly one step of travel at fly speed.
    CHECK(at_prev.eye.z > at_curr.eye.z);  // moving -Z: prev is behind
    CHECK(is_near(at_prev.eye.z - at_curr.eye.z,
                  Player::kFlySpeed * Player::kFixedStep, 0.01f));
    // Midpoint is the average of the bracket ends.
    CHECK(is_near(at_mid.eye.z, (at_prev.eye.z + at_curr.eye.z) * 0.5f));
    CHECK(is_near(at_mid.eye.y, at_curr.eye.y));
    // Out-of-range alphas clamp to the bracket ends.
    CHECK(is_near(player.render_pose(2.0f).eye.z, at_curr.eye.z));
    CHECK(is_near(player.render_pose(-1.0f).eye.z, at_prev.eye.z));
    // Look direction tracks the current yaw/pitch (mouse is pre-step).
    CHECK(is_near(at_mid.forward.x, player.forward().x));
    CHECK(is_near(at_mid.forward.y, player.forward().y));
    CHECK(is_near(at_mid.forward.z, player.forward().z));
}

TEST_CASE("Teleport and snap collapse the interpolation bracket (P2)") {
    World world = make_flight_world();
    Player player(Vec3{8.5f, 15.0f, 8.5f});
    player.set_flying(true);
    PlayerInput forward{};
    forward.forward = true;
    run_steps(player, world, forward, 30);

    // Teleport: even alpha 0 renders the new spot (no swoop backwards).
    player.set_position(Vec3{2.5f, 20.0f, 2.5f});
    const Player::RenderPose teleported = player.render_pose(0.0f);
    CHECK(is_near(teleported.eye.x, 2.5f));
    CHECK(is_near(teleported.eye.y, 20.0f + Player::kEyeHeight));
    CHECK(is_near(teleported.eye.z, 2.5f));

    // Steps reopen the bracket; an explicit snap collapses it again.
    run_steps(player, world, forward, 10);
    CHECK(player.render_pose(0.0f).eye.z >
          player.eye_position().z);  // bracket open (moving -Z)
    player.snap_render_state();
    CHECK(is_near(player.render_pose(0.0f).eye.z,
                  player.eye_position().z));
    CHECK(is_near(player.render_pose(0.25f).eye.z,
                  player.eye_position().z));
}

TEST_CASE("Transparent faces sort far-to-near along the view axis (P2)") {
    const auto quad_at = [](float z) {
        SubMeshData sub;
        sub.positions = {-0.5f, -0.5f, z, 0.5f, -0.5f, z,
                         0.5f, 0.5f, z,   -0.5f, 0.5f, z};
        sub.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
        sub.texcoords = {0, 0, 1, 0, 1, 1, 0, 1};
        sub.colors = {255, 255, 255, 255, 255, 255, 255, 255,
                      255, 255, 255, 255, 255, 255, 255, 255};
        sub.indices = {0, 1, 2, 0, 2, 3};
        return sub;
    };
    SubMeshData near_a = quad_at(-2.0f);
    SubMeshData far_quad = quad_at(-10.0f);
    SubMeshData near_b = quad_at(-2.0f);  // same depth as near_a

    const std::array<const SubMeshData*, 3> subs{&near_a, &far_quad, &near_b};
    const std::vector<TransparentFace> faces =
        sort_transparent_faces(subs, Vec3{0, 0, 0}, Vec3{0, 0, -1});
    REQUIRE(faces.size() == 3u);
    CHECK(faces[0].submesh == &far_quad);  // farthest first
    CHECK(is_near(faces[0].view_depth, 10.0f));
    // Equal depths keep input order (stable sort).
    CHECK(faces[1].submesh == &near_a);
    CHECK(faces[2].submesh == &near_b);
    CHECK(is_near(faces[1].view_depth, 2.0f));
    CHECK(faces[0].face_index == 0u);

    // Empty input sorts to nothing; nullptrs are skipped.
    const std::span<const SubMeshData* const> none;
    CHECK(sort_transparent_faces(none, Vec3{}, Vec3{0, 0, -1}).empty());
    const std::array<const SubMeshData*, 2> with_null{nullptr, &near_a};
    CHECK(sort_transparent_faces(with_null, Vec3{}, Vec3{0, 0, -1}).size() == 1u);
}

TEST_CASE("sort_transparent_faces covers real mesher output (P2)") {
    Chunk chunk(ChunkCoord{0, 0});
    chunk.set(5, 10, 5, BlockType::Glass);
    const ChunkMeshData mesh = build_chunk_mesh(chunk);
    REQUIRE(mesh.transparent_submeshes.size() == 1u);
    const SubMeshData& sub = mesh.transparent_submeshes[0];
    const std::array<const SubMeshData*, 1> subs{&sub};

    // Eye at z=20 looking along -Z: the glass north face (z=5) is the
    // farthest; the south face (z=6) is nearest.
    const std::vector<TransparentFace> faces = sort_transparent_faces(
        subs, Vec3{5.5f, 10.5f, 20.0f}, Vec3{0, 0, -1});
    REQUIRE(faces.size() == 6u);
    CHECK(is_near(faces.front().view_depth, 15.0f, 0.01f));
    CHECK(is_near(faces.back().view_depth, 14.0f, 0.01f));
    // Every face of the submesh appears exactly once.
    std::array<int, 6> seen{};
    seen.fill(0);
    for (const TransparentFace& face : faces) {
        REQUIRE(face.face_index < 6u);
        seen[face.face_index] += 1;
    }
    for (const int count : seen) {
        CHECK(count == 1);
    }
}

TEST_CASE("Cloud pattern is deterministic, seeded, partial, and drifts (P2)") {
    const auto covered_count = [](std::uint32_t seed, float drift) {
        int covered = 0;
        for (int z = -32; z < 32; ++z) {
            for (int x = -32; x < 32; ++x) {
                if (is_cloud_cell(seed, x, z, drift)) {
                    ++covered;
                }
            }
        }
        return covered;
    };

    const int covered = covered_count(1337, 0.0f);
    CHECK(covered == covered_count(1337, 0.0f));  // deterministic
    // Partial coverage: clouds exist but most of the sky is clear.
    CHECK(covered > 4096 * 5 / 100);
    CHECK(covered < 4096 * 45 / 100);

    // A different seed changes the pattern somewhere in the region.
    bool seed_differs = false;
    // Drift slides the pattern: some cell flips coverage.
    bool drift_differs = false;
    for (int z = -32; z < 32 && !(seed_differs && drift_differs); ++z) {
        for (int x = -32; x < 32; ++x) {
            seed_differs = seed_differs ||
                           (is_cloud_cell(1337, x, z, 0.0f) !=
                            is_cloud_cell(42, x, z, 0.0f));
            drift_differs = drift_differs ||
                            (is_cloud_cell(1337, x, z, 0.0f) !=
                             is_cloud_cell(1337, x, z, 13.25f));
        }
    }
    CHECK(seed_differs);
    CHECK(drift_differs);
}

TEST_CASE("Cloud triangles are outward boxes with merged runs (P2)") {
    const std::vector<CloudVertex> triangles = build_cloud_triangles(1337, 0, 0, 0.0f);
    REQUIRE(!triangles.empty());
    CHECK(triangles.size() % 36u == 0u);  // 6 faces x 6 verts per box

    // Every vertex sits on the layer slab, untextured grey, cloud alpha.
    for (const CloudVertex& v : triangles) {
        CHECK(v.y >= kCloudBottomY - 0.001f);
        CHECK(v.y <= kCloudBottomY + kCloudThickness + 0.001f);
        CHECK(v.a == kCloudAlpha);
        CHECK(v.r == v.g);
        CHECK(v.g == v.b);
    }

    // Every triangle's geometric normal is axis-aligned, and all six
    // outward directions occur (winding faces away from the box).
    bool seen[6] = {};
    for (std::size_t i = 0; i + 2u < triangles.size(); i += 3u) {
        const CloudVertex& a = triangles[i];
        const Vec3 ab{triangles[i + 1u].x - a.x, triangles[i + 1u].y - a.y,
                      triangles[i + 1u].z - a.z};
        const Vec3 ac{triangles[i + 2u].x - a.x, triangles[i + 2u].y - a.y,
                      triangles[i + 2u].z - a.z};
        const Vec3 n = normalized(cross(ab, ac));
        const float comps[3] = {n.x, n.y, n.z};
        int axis = 0;
        for (int k = 1; k < 3; ++k) {
            if (std::fabs(comps[k]) > std::fabs(comps[axis])) {
                axis = k;
            }
        }
        CHECK(is_near(std::fabs(comps[axis]), 1.0f, 0.01f));
        seen[axis * 2 + (comps[axis] < 0.0f ? 1 : 0)] = true;
    }
    for (const bool direction_seen : seen) {
        CHECK(direction_seen);
    }

    // Runs merged: fewer boxes than covered cells over the same region.
    std::size_t covered_cells = 0;
    for (int z = -kCloudRadiusCells; z <= kCloudRadiusCells; ++z) {
        for (int x = -kCloudRadiusCells; x <= kCloudRadiusCells; ++x) {
            if (is_cloud_cell(1337, x, z, 0.0f)) {
                ++covered_cells;
            }
        }
    }
    CHECK(triangles.size() / 36u < covered_cells);

    // Deterministic rebuild: identical input, identical output.
    const std::vector<CloudVertex> again = build_cloud_triangles(1337, 0, 0, 0.0f);
    REQUIRE(again.size() == triangles.size());
    CHECK(again.front().x == triangles.front().x);
    CHECK(again.back().z == triangles.back().z);
}

TEST_CASE("Block break/place bursts spawn, fly, and expire (P2 particles)") {
    ParticleSystem system(7);
    system.spawn_block_break(Vec3{8.5f, 10.5f, 8.5f}, BlockType::Grass);
    REQUIRE(system.alive_count() == ParticleSystem::kBreakParticleCount);
    for (const Particle& particle : system.particles()) {
        CHECK(particle.g > particle.r);  // grass palette stays green
        CHECK(particle.effective_alpha() == particle.a);
        CHECK(particle.half_size >= 0.045f);
        CHECK(particle.half_size <= 0.09f);
        CHECK(particle.velocity.y > 0.0f);  // debris pops upward
    }

    const float vy0 = system.particles().front().velocity.y;
    system.update(0.1f);  // shortest lifetime is 0.35 s: nobody dies yet
    REQUIRE(system.alive_count() == ParticleSystem::kBreakParticleCount);
    CHECK(is_near(system.particles().front().velocity.y,
                  vy0 - ParticleSystem::kGravity * 0.1f, 0.001f));
    // Fully opaque until the fade window (last 35% of life).
    CHECK(system.particles().front().effective_alpha() ==
          system.particles().front().a);

    system.update(10.0f);
    CHECK(system.alive_count() == 0u);

    ParticleSystem placer(7);
    placer.spawn_block_place(Vec3{}, BlockType::Stone);
    CHECK(placer.alive_count() == ParticleSystem::kPlaceParticleCount);
}

TEST_CASE("Particle bursts are deterministic and capped (P2 particles)") {
    ParticleSystem a(42);
    ParticleSystem b(42);
    a.spawn_block_break(Vec3{1, 2, 3}, BlockType::Stone);
    b.spawn_block_break(Vec3{1, 2, 3}, BlockType::Stone);
    REQUIRE(a.alive_count() == b.alive_count());
    CHECK(a.particles().front().position.x == b.particles().front().position.x);
    CHECK(a.particles().front().velocity.y == b.particles().front().velocity.y);
    CHECK(a.particles().front().r == b.particles().front().r);

    ParticleSystem c(43);
    c.spawn_block_break(Vec3{1, 2, 3}, BlockType::Stone);
    CHECK(c.particles().front().position.x != a.particles().front().position.x);

    ParticleSystem capped(1);
    for (int i = 0; i < 100; ++i) {
        capped.spawn_block_break(Vec3{}, BlockType::Dirt);
    }
    CHECK(capped.alive_count() == ParticleSystem::kMaxParticles);
}

TEST_CASE("Particle palette and life fade (P2 particles)") {
    ParticleSystem glow(9);
    glow.spawn_block_break(Vec3{}, BlockType::Glowstone);
    long sum_r = 0;
    long sum_g = 0;
    long sum_b = 0;
    for (const Particle& particle : glow.particles()) {
        sum_r += particle.r;
        sum_g += particle.g;
        sum_b += particle.b;
    }
    CHECK(sum_r > sum_g);  // warm average palette
    CHECK(sum_g > sum_b);

    glow.update(0.5f);  // 0.35 s particles die; the longest-lived fade
    REQUIRE(glow.alive_count() > 0u);
    bool faded = false;
    for (const Particle& particle : glow.particles()) {
        faded = faded || (particle.effective_alpha() < 200);
    }
    CHECK(faded);

    ParticleSystem glass(9);
    glass.spawn_block_break(Vec3{}, BlockType::Glass);
    CHECK(glass.particles().front().a == 170);  // translucent shards
}

TEST_CASE("Breath drains underwater, refills in air, drowning kills (P2)") {
    World world = make_swim_world();
    // Feet on the lakebed (y=10); eye at 11.62 is inside water (y 10..13).
    Player player(Vec3{12.5f, 10.0f, 8.5f});
    CHECK(is_near(player.air_fraction(), 1.0f));
    CHECK(is_near(player.health(), Player::kMaxHealth));

    run_steps(player, world, PlayerInput{}, 60);  // 1 s submerged
    CHECK(player.eye_submerged());
    CHECK(is_near(player.air_fraction(),
                  1.0f - 1.0f / Player::kMaxAirSeconds, 0.02f));
    CHECK(is_near(player.health(), Player::kMaxHealth));

    // Eye above the surface (14.62 > water top 14): air refills.
    const float air_before = player.air_fraction();
    player.set_position(Vec3{12.5f, 13.0f, 8.5f});
    run_steps(player, world, PlayerInput{}, 5);
    CHECK_FALSE(player.eye_submerged());
    CHECK(player.air_fraction() > air_before);

    // Stay under: lungs empty at ~15 s, then drowning damage to death.
    player.set_position(Vec3{12.5f, 10.0f, 8.5f});
    int guard = 0;
    while (!player.dead() && guard++ < 60) {
        run_steps(player, world, PlayerInput{}, 60);
    }
    CHECK(player.dead());
    CHECK(player.air_fraction() == 0.0f);
    CHECK(player.health() == 0.0f);

    // Respawn restores everything at the new spot.
    player.respawn_at(Vec3{12.5f, 20.0f, 8.5f});
    CHECK_FALSE(player.dead());
    CHECK(is_near(player.health(), Player::kMaxHealth));
    CHECK(is_near(player.air_fraction(), 1.0f));
}

TEST_CASE("Breath stays full in air; damage() clamps (P2)") {
    World world = make_flight_world();
    Player player(Vec3{8.5f, 10.0f, 8.5f});  // standing on the floor, eye in air
    run_steps(player, world, PlayerInput{}, 120);
    CHECK_FALSE(player.eye_submerged());
    CHECK(is_near(player.air_fraction(), 1.0f));

    player.damage(3.0f);
    CHECK(is_near(player.health(), Player::kMaxHealth - 3.0f));
    player.damage(-5.0f);  // negative damage ignored
    CHECK(is_near(player.health(), Player::kMaxHealth - 3.0f));
    player.damage(1000.0f);
    CHECK(player.dead());
}

TEST_CASE("Ambient wind/water levels approach their targets (P2 ambient)") {
    AmbientDirector director(1);
    AmbientState day{};
    day.daylight = 1.0f;
    day.wind_base = 1.0f;
    AmbientLevels levels;
    for (int i = 0; i < 200; ++i) {  // 20 s
        levels = director.update(0.1f, day);
    }
    // Full exposure by day: target 0.85, approached asymptotically.
    CHECK(levels.wind_volume > 0.75f);
    CHECK(levels.wind_volume <= 0.85f);
    CHECK(levels.water_volume == 0.0f);  // no water nearby

    AmbientDirector night(1);
    AmbientState dark{};
    dark.daylight = 0.0f;
    dark.wind_base = 1.0f;
    for (int i = 0; i < 200; ++i) {
        levels = night.update(0.1f, dark);
    }
    // Night wind target is 45% of the day factor: 0.85 * 0.45 = 0.38.
    CHECK(levels.wind_volume > 0.3f);
    CHECK(levels.wind_volume < 0.45f);

    AmbientDirector shore(1);
    AmbientState wet{};
    wet.near_water = true;
    for (int i = 0; i < 100; ++i) {  // 10 s
        levels = shore.update(0.1f, wet);
    }
    CHECK(levels.water_volume > 0.25f);  // target 0.32
    for (int i = 0; i < 200; ++i) {      // leaving the water fades it out
        wet.near_water = false;
        levels = shore.update(0.1f, wet);
    }
    CHECK(levels.water_volume < 0.01f);
}

TEST_CASE("Ambient submersion muffles; birdsong is gated (P2 ambient)") {
    AmbientState dry{};
    dry.daylight = 1.0f;
    dry.wind_base = 1.0f;
    dry.near_water = true;
    AmbientState wet = dry;
    wet.submerged = true;

    AmbientDirector dry_director(5);
    AmbientDirector wet_director(5);
    AmbientLevels dry_levels;
    AmbientLevels wet_levels;
    for (int i = 0; i < 200; ++i) {
        dry_levels = dry_director.update(0.1f, dry);
        wet_levels = wet_director.update(0.1f, wet);
    }
    CHECK(wet_levels.wind_volume < dry_levels.wind_volume * 0.5f);
    CHECK(wet_levels.water_volume < dry_levels.water_volume);

    // Birdsong fires in daylight on dry land (cooldowns are 4..14 s).
    AmbientDirector singer(5);
    int chirps = 0;
    for (int i = 0; i < 1300; ++i) {  // 130 s
        if (singer.update(0.1f, dry).chirp_now) {
            ++chirps;
        }
    }
    CHECK(chirps >= 3);

    // ...never at night, and never with eyes underwater.
    AmbientDirector quiet_night(5);
    AmbientState dark = dry;
    dark.daylight = 0.0f;
    int night_chirps = 0;
    for (int i = 0; i < 600; ++i) {
        if (quiet_night.update(0.1f, dark).chirp_now) {
            ++night_chirps;
        }
    }
    CHECK(night_chirps == 0);

    AmbientDirector quiet_wet(5);
    int wet_chirps = 0;
    for (int i = 0; i < 600; ++i) {
        if (quiet_wet.update(0.1f, wet).chirp_now) {
            ++wet_chirps;
        }
    }
    CHECK(wet_chirps == 0);
}

TEST_CASE("Ambient director is deterministic per seed (P2 ambient)") {
    AmbientState state{};
    state.daylight = 0.8f;
    state.wind_base = 0.6f;
    state.near_water = true;
    AmbientDirector a(99);
    AmbientDirector b(99);
    AmbientLevels la;
    AmbientLevels lb;
    for (int i = 0; i < 300; ++i) {
        la = a.update(0.1f, state);
        lb = b.update(0.1f, state);
        CHECK(la.chirp_now == lb.chirp_now);
    }
    CHECK(la.wind_volume == lb.wind_volume);
    CHECK(la.water_volume == lb.water_volume);
}

TEST_CASE("Sprint kicks the render FOV and releases (P2 feel)") {
    World world = make_flight_world();
    Player player(Vec3{8.5f, 35.0f, 8.5f}, 90.0f);  // flying, facing +X
    player.set_flying(true);
    CHECK(is_near(player.render_fov_degrees(), 75.0f));

    PlayerInput sprint{};
    sprint.forward = true;
    sprint.sprint = true;
    run_steps(player, world, sprint, 90);  // 1.5 s at fly-sprint speed
    CHECK(player.render_fov_degrees() > 82.0f);  // base 75 + ~8 kick

    run_steps(player, world, PlayerInput{}, 180);  // released: eases back
    CHECK(player.render_fov_degrees() < 76.0f);
}

TEST_CASE("Landing registers impact, hurts on big falls, can kill (P2 feel)") {
    World world = make_flight_world();

    // ~1-block drop: registers, but below the safe-landing speed.
    Player small(Vec3{8.5f, 11.0f, 8.5f});
    run_steps(small, world, PlayerInput{}, 120);
    REQUIRE(small.on_ground());
    const float small_impact = small.consume_landing_impact();
    CHECK(small_impact > 5.0f);
    CHECK(small_impact < 12.0f);
    CHECK(small.consume_landing_impact() == 0.0f);  // consumed
    CHECK(is_near(small.health(), Player::kMaxHealth));

    // Terminal-velocity fall: lands at 50 blocks/s, takes 18 hp, survives.
    Player big(Vec3{8.5f, 60.0f, 8.5f});
    run_steps(big, world, PlayerInput{}, 600);
    REQUIRE(big.on_ground());
    const float impact = big.consume_landing_impact();
    CHECK(is_near(impact, 50.0f, 2.0f));
    CHECK(big.health() > 0.0f);
    CHECK(big.health() < 5.0f);
    CHECK(big.death_cause() == Player::DeathCause::None);

    // A second such fall is lethal, and the cause records the fall.
    big.set_position(Vec3{8.5f, 60.0f, 8.5f});
    run_steps(big, world, PlayerInput{}, 600);
    REQUIRE(big.dead());
    CHECK(big.death_cause() == Player::DeathCause::Fall);
}

TEST_CASE("Landing dip kicks the render pose then settles (P2 feel)") {
    World world = make_flight_world();
    Player player(Vec3{8.5f, 16.0f, 8.5f});  // ~6-block fall, impact ~19
    int guard = 0;
    while (!player.on_ground() && guard++ < 600) {
        run_steps(player, world, PlayerInput{}, 1);
    }
    REQUIRE(player.on_ground());
    // Dip active right after touchdown: rendered eye below the true eye.
    CHECK(player.render_pose(1.0f).eye.y < player.eye_position().y - 0.01f);

    run_steps(player, world, PlayerInput{}, 180);  // 3 s: spring settles
    CHECK(is_near(player.render_pose(1.0f).eye.y, player.eye_position().y,
                  0.02f));
}

TEST_CASE("Landing dust spawns a flat puff scaled by strength (P2 feel)") {
    ParticleSystem system(3);
    system.spawn_landing_dust(Vec3{}, BlockType::Dirt, 1.0f);
    CHECK(system.alive_count() == 24u);  // 6 + 18 at full strength
    for (const Particle& particle : system.particles()) {
        // Flat puff: modest upward bias vs. the wide horizontal spread.
        CHECK(particle.velocity.y >
              0.0f);  // up_lo 0.02 * speed is still positive
        CHECK(particle.velocity.y <= 0.35f * 3.6f + 0.01f);
        CHECK(particle.r > particle.g);  // dirt palette stays brown
    }

    ParticleSystem gentle(3);
    gentle.spawn_landing_dust(Vec3{}, BlockType::Dirt, 0.0f);
    CHECK(gentle.alive_count() == 6u);
}

TEST_CASE("Sun and moon directions track the phase (P2 sky bodies)") {
    DayCycle cycle;

    cycle.phase = 0.0f;  // sunrise: east horizon
    Vec3 sun = cycle.sun_direction();
    CHECK(sun.x > 0.9f);
    CHECK(is_near(sun.y, 0.0f, 0.01f));

    cycle.phase = 0.25f;  // noon: overhead (with the southern tilt)
    sun = cycle.sun_direction();
    CHECK(sun.y > 0.95f);
    CHECK(std::fabs(sun.x) < 0.05f);

    cycle.phase = 0.5f;  // sunset: west horizon
    sun = cycle.sun_direction();
    CHECK(sun.x < -0.9f);
    CHECK(is_near(sun.y, 0.0f, 0.01f));

    cycle.phase = 0.75f;  // midnight: below
    sun = cycle.sun_direction();
    CHECK(sun.y < -0.95f);

    // Unit length and exactly opposite the moon at every phase.
    for (const float phase : {0.1f, 0.3f, 0.62f, 0.9f}) {
        cycle.phase = phase;
        CHECK(is_near(length(cycle.sun_direction()), 1.0f, 0.001f));
        CHECK(is_near(length(cycle.moon_direction()), 1.0f, 0.001f));
        CHECK(is_near(dot(cycle.sun_direction(), cycle.moon_direction()),
                      -1.0f, 0.001f));
        // The vertical component agrees in sign with sun_elevation().
        const bool elev_up = cycle.sun_elevation() > 0.05f;
        const bool elev_down = cycle.sun_elevation() < -0.05f;
        if (elev_up) {
            CHECK(cycle.sun_direction().y > 0.0f);
        }
        if (elev_down) {
            CHECK(cycle.sun_direction().y < 0.0f);
        }
    }
}

TEST_CASE("Star field is unit, deterministic, and seed-varied (P2 sky bodies)") {
    const std::vector<Vec3> stars = star_directions(700, 20240);
    REQUIRE(stars.size() == 700u);
    for (const Vec3& star : stars) {
        CHECK(is_near(length(star), 1.0f, 0.001f));
    }

    const std::vector<Vec3> again = star_directions(700, 20240);
    CHECK(again.front().x == stars.front().x);
    CHECK(again.back().z == stars.back().z);

    const std::vector<Vec3> other = star_directions(700, 7);
    int differing = 0;
    for (std::size_t i = 0; i < stars.size(); ++i) {
        if (dot(other[i], stars[i]) < 0.999f) {
            ++differing;
        }
    }
    CHECK(differing > 100);  // the seed visibly reshuffles the field

    CHECK(star_directions(0, 1).empty());
    CHECK(star_directions(1, 1).size() == 1u);
}

TEST_CASE("Viewmodel bob follows walking and settles idle (P2 viewmodel)") {
    ViewmodelAnimator animator;
    const ViewmodelPose idle = animator.pose(0.0f);
    CHECK(idle.bob_up == 0.0f);
    CHECK(idle.bob_right == 0.0f);
    CHECK(idle.swing_angle_degrees == 0.0f);
    CHECK(idle.right_offset > 0.5f);  // rest placement bottom-right

    float max_bob = 0.0f;
    for (int i = 0; i < 240; ++i) {  // 4 s walking at 5 blocks/s
        animator.update(1.0f / 60.0f, 5.0f, true);
        max_bob = std::max(max_bob, animator.pose(0.0f).bob_up);
    }
    CHECK(max_bob > 0.03f);
    CHECK(animator.bob_phase() > 10.0f);  // phase advanced with distance

    for (int i = 0; i < 180; ++i) {  // stand still: bob blend decays
        animator.update(1.0f / 60.0f, 0.0f, true);
    }
    CHECK(animator.pose(0.0f).bob_up < 0.005f);

    // Airborne: phase freezes and bob fades even at speed.
    animator.update(1.0f / 60.0f, 5.0f, true);
    const float phase_before = animator.bob_phase();
    for (int i = 0; i < 120; ++i) {
        animator.update(1.0f / 60.0f, 5.0f, false);
    }
    CHECK(animator.bob_phase() == phase_before);
    CHECK(animator.pose(0.0f).bob_up < 0.005f);
}

TEST_CASE("Viewmodel swing chops and recovers; sway breathes (P2 viewmodel)") {
    ViewmodelAnimator animator;
    animator.trigger_swing();
    CHECK(animator.swing_t() == 0.0f);
    animator.update(0.14f, 0.0f, false);  // half-way: sin(pi/2) = 1
    const ViewmodelPose mid = animator.pose(0.0f);
    CHECK(mid.swing_angle_degrees > 30.0f);
    CHECK(mid.swing_forward > 0.08f);

    animator.update(0.3f, 0.0f, false);  // swing finished
    const ViewmodelPose done = animator.pose(0.0f);
    CHECK(is_near(done.swing_angle_degrees, 0.0f, 0.001f));
    CHECK(is_near(done.swing_forward, 0.0f, 0.001f));

    // Idle sway varies with time but stays small.
    const float a = animator.pose(0.0f).right_offset;
    const float b = animator.pose(1.2f).right_offset;  // sway peak
    CHECK(std::fabs(a - b) > 0.002f);
    CHECK(std::fabs(b - 0.55f) < 0.05f);
}

TEST_CASE("Mining tracker accumulates, breaks, and resets (P2 mining)") {
    using B = BlockType;
    // Hardness ordering: stone slowest, leaves near-instant.
    CHECK(MiningTracker::break_seconds(B::Stone) >
          MiningTracker::break_seconds(B::Planks));
    CHECK(MiningTracker::break_seconds(B::Grass) >
          MiningTracker::break_seconds(B::Glass));
    CHECK(MiningTracker::break_seconds(B::Leaves) > 0.0f);
    CHECK(MiningTracker::break_seconds(B::Air) == 0.0f);

    MiningTracker tracker;
    const MineTarget stone{5, 10, 5, B::Stone, true};
    CHECK(tracker.crack_stage() == -1);
    CHECK_FALSE(tracker.update(0.1f, true, stone));
    CHECK(is_near(tracker.progress(), 0.1f / 0.6f, 0.01f));
    CHECK(tracker.crack_stage() >= 0);
    // 0.6 s total: five more 0.1 s frames; the fifth completes it.
    for (int i = 0; i < 4; ++i) {
        CHECK_FALSE(tracker.update(0.1f, true, stone));
    }
    CHECK(tracker.update(0.1f, true, stone));  // break frame
    CHECK(is_near(tracker.progress(), 0.0f));   // restarted for next block
    CHECK(tracker.crack_stage() == -1);

    // Releasing mid-mine drops progress.
    tracker.update(0.3f, true, stone);
    CHECK(tracker.progress() > 0.4f);
    CHECK_FALSE(tracker.update(0.016f, false, stone));
    CHECK(tracker.progress() == 0.0f);
    CHECK(tracker.crack_stage() == -1);

    // Switching cells restarts on the new block; mid-progress reads ~5+.
    tracker.update(0.3f, true, stone);
    const MineTarget dirt{6, 10, 5, B::Dirt, true};
    CHECK_FALSE(tracker.update(0.2f, true, dirt));  // dirt needs 0.25 s
    CHECK(is_near(tracker.progress(), 0.8f, 0.01f));
    CHECK(tracker.crack_stage() >= 7);

    // Same cell, different block (the block behind broke): restart.
    const MineTarget dirt_as_stone{6, 10, 5, B::Stone, true};
    CHECK_FALSE(tracker.update(0.1f, true, dirt_as_stone));
    CHECK(is_near(tracker.progress(), 0.1f / 0.6f, 0.01f));

    // Losing the target resets; invalid target never breaks.
    const MineTarget none{};
    CHECK_FALSE(tracker.update(0.1f, true, none));
    CHECK(tracker.progress() == 0.0f);
    CHECK_FALSE(tracker.update(1.0f, true, none));
}

TEST_CASE("Instant blocks break on the first held frame (P2 mining)") {
    MiningTracker tracker;
    const MineTarget leaves{0, 0, 0, BlockType::Leaves, true};
    // Leaves have a small but non-zero time; a long frame completes them.
    CHECK(tracker.update(0.2f, true, leaves));

    MiningTracker instant;
    const MineTarget air{0, 0, 0, BlockType::Air, true};
    CHECK(instant.update(0.016f, true, air));  // zero hardness: immediate

    // Crack stage sweeps 0..9 across a full mine.
    MiningTracker sweeper;
    const MineTarget stone{1, 2, 3, BlockType::Stone, true};
    int previous = -1;
    for (int i = 0; i < 11; ++i) {
        sweeper.update(0.05f, true, stone);  // 0.5 s of 0.6 s needed
        const int stage = sweeper.crack_stage();
        CHECK(stage >= previous);
        previous = stage;
    }
    CHECK(previous >= 8);
}

TEST_CASE("Crack strip grows monotonically with stage (P2 mining)") {
    const AtlasPixels strip = generate_crack_strip();
    CHECK(strip.width == 160);
    CHECK(strip.height == 16);
    REQUIRE(strip.rgba.size() == static_cast<std::size_t>(160 * 16 * 4));

    const auto opaque_count = [&strip](int stage) {
        int count = 0;
        for (int py = 0; py < 16; ++py) {
            for (int px = 0; px < 16; ++px) {
                const std::size_t idx = static_cast<std::size_t>(
                    (py * strip.width + stage * 16 + px) * 4 + 3);
                if (strip.rgba[idx] > 0) {
                    ++count;
                }
            }
        }
        return count;
    };
    int previous = -1;
    for (int stage = 0; stage < 10; ++stage) {
        const int count = opaque_count(stage);
        CHECK(count > previous);  // strictly growing crackle
        previous = count;
    }
    CHECK(opaque_count(0) > 0);     // centre cracks from the first stage
    CHECK(opaque_count(9) > 100);   // final stage covers much of the tile

    const auto alpha_at = [&strip](int stage, int px, int py) {
        return strip.rgba[static_cast<std::size_t>(
            (py * strip.width + stage * 16 + px) * 4 + 3)];
    };
    CHECK(alpha_at(9, 7, 7) == 215);  // centre fully cracked at the end
    CHECK(alpha_at(9, 0, 0) == 0);    // corners never crack

    const AtlasPixels again = generate_crack_strip();
    CHECK(again.rgba == strip.rgba);  // deterministic
}

TEST_CASE("Weather director cycles clear/rain with eased amount (P2 weather)") {
    WeatherDirector director(42);
    CHECK(director.kind() == WeatherKind::Clear);
    CHECK(director.rain_amount() == 0.0f);

    bool saw_rain = false;
    bool saw_full = false;
    bool saw_clear_again = false;
    for (int i = 0; i < 2400; ++i) {  // 1200 s at 2 Hz steps
        director.update(0.5f);
        CHECK(director.rain_amount() >= 0.0f);
        CHECK(director.rain_amount() <= 1.0f);
        if (director.raining()) {
            saw_rain = true;
            if (director.rain_amount() > 0.9f) {
                saw_full = true;
            }
        } else if (saw_rain && director.rain_amount() < 0.05f) {
            saw_clear_again = true;
        }
    }
    CHECK(saw_rain);
    CHECK(saw_full);
    CHECK(saw_clear_again);

    // Deterministic per seed.
    WeatherDirector a(7);
    WeatherDirector b(7);
    for (int i = 0; i < 400; ++i) {
        a.update(0.25f);
        b.update(0.25f);
    }
    CHECK(a.kind() == b.kind());
    CHECK(a.rain_amount() == b.rain_amount());
}

TEST_CASE("Rain drop field is gated, bounded, and deterministic (P2 weather)") {
    CHECK(build_rain_drops(1, 0, 64, 0, 0.0f, 0.0f, true).empty());
    CHECK(build_rain_drops(1, 0, 64, 0, 1.0f, 0.0f, false).empty());

    const std::vector<RainDrop> drops =
        build_rain_drops(99, 10, 64, -20, 1.0f, 3.25f, true);
    REQUIRE(!drops.empty());
    CHECK(drops.size() > 1000u);  // most of the 49x49 field at full amount

    float nearest_intensity = 0.0f;
    float farthest_intensity = 1.0f;
    for (const RainDrop& drop : drops) {
        CHECK(std::fabs(drop.x - 10.0f) <= kRainRadiusCells + 1.0f);
        CHECK(std::fabs(drop.z + 20.0f) <= kRainRadiusCells + 1.0f);
        CHECK(drop.y >= 64.0f - kRainFallHeight);
        CHECK(drop.y <= 64.0f + kRainTopOffset + 0.001f);
        CHECK(drop.intensity >= 0.0f);
        CHECK(drop.intensity <= 1.0f);
        const float dist2 = (drop.x - 10.0f) * (drop.x - 10.0f) +
                            (drop.z + 20.0f) * (drop.z + 20.0f);
        if (dist2 < 4.0f) {
            nearest_intensity = std::max(nearest_intensity, drop.intensity);
        }
        if (dist2 > 400.0f) {
            farthest_intensity = std::min(farthest_intensity, drop.intensity);
        }
    }
    CHECK(nearest_intensity > 0.8f);   // centre drops are opaque-ish
    CHECK(farthest_intensity < 0.25f);  // edge drops fade away

    // Partial amount thins the field.
    const std::vector<RainDrop> thin =
        build_rain_drops(99, 10, 64, -20, 0.3f, 3.25f, true);
    CHECK(thin.size() < drops.size() / 2u);

    // Deterministic rebuild.
    const std::vector<RainDrop> again =
        build_rain_drops(99, 10, 64, -20, 1.0f, 3.25f, true);
    REQUIRE(again.size() == drops.size());
    CHECK(again.front().x == drops.front().x);
    CHECK(again.front().y == drops.front().y);
    CHECK(again.back().intensity == drops.back().intensity);

    // Time moves the streaks down (same cell, later time -> lower y for
    // at least the drops that have not wrapped).
    const std::vector<RainDrop> later =
        build_rain_drops(99, 10, 64, -20, 1.0f, 3.75f, true);
    REQUIRE(later.size() == drops.size());
    int lowered = 0;
    for (std::size_t i = 0; i < drops.size(); ++i) {
        if (later[i].y < drops[i].y) {
            ++lowered;
        }
    }
    CHECK(lowered > 0);
}

namespace {

// Flat stone floor (top at kFloorTop) over a 5x5 chunk area, optionally
// with a grass surface layer.
World make_mob_world(bool grass_surface) {
    World world{WorldGenerator{WorldGenParams{}}};
    for (int cx = -2; cx <= 2; ++cx) {
        for (int cz = -2; cz <= 2; ++cz) {
            Chunk chunk(ChunkCoord{cx, cz});
            chunk.fill(BlockType::Stone);
            for (int y = kFloorTop; y < kChunkHeight; ++y) {
                for (int z = 0; z < kChunkDepth; ++z) {
                    for (int x = 0; x < kChunkWidth; ++x) {
                        chunk.set(x, y, z, BlockType::Air);
                    }
                }
            }
            if (grass_surface) {
                for (int z = 0; z < kChunkDepth; ++z) {
                    for (int x = 0; x < kChunkWidth; ++x) {
                        chunk.set(x, kFloorTop - 1, z, BlockType::Grass);
                    }
                }
            }
            world.insert_chunk(chunk);
        }
    }
    return world;
}

}  // namespace

TEST_CASE("Mobs land on the ground, wander, and despawn far away (P2 mobs)") {
    World world = make_mob_world(false);
    MobManager mobs(123);
    const Vec3 player{8.0f, 10.0f, 8.0f};

    {  // spawn_at snaps a mid-air point down onto the surface below
        MobManager dropper(5);
        REQUIRE(dropper.spawn_at(world, Vec3{8.0f, 16.0f, 8.0f},
                                 MobKind::Pig));
        CHECK(dropper.mobs().front().feet.y == 10.0f);
    }
    REQUIRE(world.set_block_world(12, 10, 8, BlockType::Stone));
    CHECK_FALSE(mobs.spawn_at(world, Vec3{12.0f, 10.0f, 8.0f},
                              MobKind::Pig));  // inside the wall block
    REQUIRE(mobs.spawn_at(world, Vec3{8.0f, 16.0f, 8.0f}, MobKind::Pig));

    for (int i = 0; i < 20; ++i) {  // 1 s: falls and lands, no auto-spawn yet
        mobs.update(0.05f, world, player);
    }
    REQUIRE(mobs.alive_count() == 1);
    const Vec3 settled = mobs.mobs().front().feet;
    CHECK(mobs.mobs().front().on_ground);
    CHECK(is_near(mobs.mobs().front().feet.y, 10.0f, 0.01f));

    bool wandered = false;
    for (int i = 0; i < 240 && !wandered; ++i) {  // up to 12 s
        mobs.update(0.05f, world, player);
        const Vec3 now = mobs.mobs().front().feet;
        const float dx = now.x - settled.x;
        const float dz = now.z - settled.z;
        if (dx * dx + dz * dz > 4.0f) {
            wandered = true;
        }
    }
    CHECK(wandered);

    mobs.update(0.05f, world, Vec3{500.0f, 10.0f, 8.0f});  // player left
    CHECK(mobs.alive_count() == 0);
}

TEST_CASE("Mob raycast, damage, knockback, and death (P2 mobs)") {
    World world = make_mob_world(false);
    MobManager mobs(9);
    const Vec3 player{5.0f, 10.0f, 8.0f};
    REQUIRE(mobs.spawn_at(world, Vec3{10.0f, 10.0f, 8.0f}, MobKind::Pig));

    const Vec3 eye{5.0f, 10.45f, 8.0f};
    CHECK(mobs.raycast_mob(eye, Vec3{1.0f, 0.0f, 0.0f}, 6.0f) == 0);
    CHECK(mobs.raycast_mob(eye, Vec3{0.0f, 1.0f, 0.0f}, 6.0f) == -1);
    CHECK(mobs.raycast_mob(eye, Vec3{1.0f, 0.0f, 0.0f}, 3.0f) == -1);

    CHECK_FALSE(mobs.damage_mob(0, 6.0f, Vec3{6.0f, 4.0f, 0.0f}));
    REQUIRE(mobs.alive_count() == 1);
    CHECK(mobs.mobs().front().health == 4.0f);
    CHECK(mobs.mobs().front().flee_timer > 0.0f);
    CHECK(mobs.mobs().front().hurt_flash > 0.0f);
    CHECK_FALSE(mobs.damage_mob(7, 1.0f, Vec3{}));

    const float start_x = mobs.mobs().front().feet.x;
    for (int i = 0; i < 6; ++i) {  // knockback + flee carry it east
        mobs.update(0.05f, world, player);
    }
    CHECK(mobs.mobs().front().feet.x > start_x + 0.5f);

    CHECK(mobs.damage_mob(0, 6.0f, Vec3{}));  // lethal: removed
    CHECK(mobs.alive_count() == 0);
}

TEST_CASE("Mob population tops up on the surface around the player (P2 mobs)") {
    World world = make_mob_world(true);
    MobManager mobs(77);
    const Vec3 player{8.0f, 10.0f, 8.0f};
    for (int i = 0; i < 300; ++i) {  // 30 s
        mobs.update(0.1f, world, player);
    }
    CHECK(mobs.alive_count() >= 6);
    CHECK(mobs.alive_count() <= MobManager::kTargetPopulation);
    for (const Mob& mob : mobs.mobs()) {
        CHECK(is_near(mob.feet.y, 10.0f, 0.6f));
        CHECK(length_squared(mob.feet - player) < 70.0f * 70.0f);
    }
}

TEST_CASE("New blocks are opaque, solid, textured, and mineable (P2 blocks/biomes)") {
    for (BlockType block : {BlockType::Snow, BlockType::Sandstone,
                            BlockType::Brick, BlockType::Cobblestone}) {
        CHECK(is_opaque(block));
        CHECK(is_solid(block));
        CHECK(block_name(block)[0] != '\0');
        const Tile top = tile_for_face(block, Face::Top);
        CHECK(top != Tile::Count);
        for (Face face : {Face::Bottom, Face::North, Face::South, Face::East,
                          Face::West}) {
            CHECK(tile_for_face(block, face) != Tile::Count);
        }
    }
    // Distinct, in-grid tiles.
    CHECK(static_cast<int>(Tile::Cobblestone) < 16);
    CHECK(tile_for_face(BlockType::Brick, Face::Top) !=
          tile_for_face(BlockType::Cobblestone, Face::Top));
    CHECK(MiningTracker::break_seconds(BlockType::Snow) <
          MiningTracker::break_seconds(BlockType::Sand));
    CHECK(MiningTracker::break_seconds(BlockType::Brick) >=
          MiningTracker::break_seconds(BlockType::Stone));
    CHECK(MiningTracker::break_seconds(BlockType::Cobblestone) >
          MiningTracker::break_seconds(BlockType::Sandstone));
}

TEST_CASE("Biomes: cold lands grow snow, hot lowlands desert (P2 biomes)") {
    const WorldGenerator gen{WorldGenParams{}};
    const int sea = gen.sea_level();
    const auto chunk_local = [](int world) {
        return world >= 0 ? world / 16 : -((-world + 15) / 16);
    };

    bool found_snow = false;
    bool found_desert = false;
    bool found_peak = false;
    for (int wx = -300; wx <= 300 && !(found_snow && found_desert); wx += 5) {
        for (int wz = -300; wz <= 300 && !(found_snow && found_desert);
             wz += 5) {
            const int height = gen.terrain_height(wx, wz);
            const float climate = gen.climate_at(wx, wz);
            const ChunkCoord coord{chunk_local(wx), chunk_local(wz)};
            const int lx = wx - coord.x * 16;
            const int lz = wz - coord.z * 16;
            if (!found_snow && climate < -0.5f && height > sea + 1) {
                const Chunk chunk = gen.generate(coord);
                if (chunk.get(lx, height, lz) == BlockType::Snow &&
                    chunk.get(lx, height - 1, lz) == BlockType::Dirt) {
                    found_snow = true;
                }
            }
            if (!found_desert && climate > 0.5f && height > sea + 1 &&
                height <= sea + 8) {
                const Chunk chunk = gen.generate(coord);
                if (chunk.get(lx, height, lz) == BlockType::Sand &&
                    chunk.get(lx, height - 1, lz) == BlockType::Sand &&
                    chunk.get(lx, height - 3, lz) == BlockType::Sandstone) {
                    found_desert = true;
                }
            }
            if (!found_peak && height >= sea + 14 && height > sea + 1 &&
                climate >= -0.35f && climate <= 0.4f) {
                const Chunk chunk = gen.generate(coord);
                if (chunk.get(lx, height, lz) == BlockType::Snow) {
                    found_peak = true;
                }
            }
        }
    }
    CHECK(found_snow);
    CHECK(found_desert);
    CHECK(found_peak);

    // Determinism: same seed, same climate field.
    const WorldGenerator again{WorldGenParams{}};
    CHECK(again.climate_at(37, -91) == gen.climate_at(37, -91));
}

TEST_CASE("Zombies chase at night, shrug off hits, and burn at dawn (P2 mobs)") {
    World world = make_mob_world(false);
    const Vec3 player{18.0f, 10.0f, 8.0f};

    MobManager mobs(31);
    REQUIRE(mobs.spawn_at(world, Vec3{8.0f, 10.0f, 8.0f}, MobKind::Zombie));
    CHECK(mobs.mobs().front().health == MobManager::kZombieHealth);

    // Night chase: closes on the player to the east.
    for (int i = 0; i < 10; ++i) {
        mobs.update(0.05f, world, player, /*daylight=*/0.1f);
    }
    CHECK(mobs.mobs().front().feet.x > 8.5f);
    CHECK(mobs.mobs().front().health == MobManager::kZombieHealth);

    // Tough: two punches do not kill a zombie (20 hp).
    CHECK_FALSE(mobs.damage_mob(0, 6.0f, Vec3{2.0f, 0.0f, 0.0f}));
    CHECK_FALSE(mobs.damage_mob(0, 6.0f, Vec3{2.0f, 0.0f, 0.0f}));
    CHECK(mobs.mobs().front().health == 8.0f);

    // Dawn burn: daylight removes it without any punches.
    for (int i = 0; i < 60; ++i) {
        mobs.update(0.1f, world, player, /*daylight=*/0.9f);
    }
    for (const Mob& mob : mobs.mobs()) {
        CHECK(mob.kind != MobKind::Zombie);
    }

    // Night population: undead join after dark, capped.
    MobManager night(41);
    for (int i = 0; i < 200; ++i) {  // 20 s
        night.update(0.1f, world, player, /*daylight=*/0.1f);
    }
    std::size_t zombies = 0;
    for (const Mob& mob : night.mobs()) {
        if (mob.kind == MobKind::Zombie) {
            ++zombies;
        }
    }
    CHECK(zombies >= 2);
    CHECK(zombies <= MobManager::kMaxZombies);

    // Lethal creature damage records the cause for the respawn message.
    Player victim(Vec3{0.0f, 10.0f, 0.0f});
    victim.damage_from_mob(5.0f);
    CHECK(victim.health() == Player::kMaxHealth - 5.0f);
    CHECK(victim.death_cause() == Player::DeathCause::None);
    victim.damage_from_mob(100.0f);
    CHECK(victim.dead());
    CHECK(victim.death_cause() == Player::DeathCause::Mob);
}
