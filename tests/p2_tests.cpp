// P2 unit tests: creative flight (hover, vertical control, collision,
// sprint boost, toggling back to gravity). Pure logic against hand-built
// Worlds, headless:
//   ctest --test-dir build

#include <doctest/doctest.h>

#include <cmath>

#include "chunk.hpp"
#include "day_cycle.hpp"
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
