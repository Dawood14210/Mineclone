// P2 unit tests: creative flight (hover, vertical control, collision,
// sprint boost, toggling back to gravity). Pure logic against hand-built
// Worlds, headless:
//   ctest --test-dir build

#include <doctest/doctest.h>

#include <cmath>

#include "chunk.hpp"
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
