// M3 unit tests: player gravity, AABB collision (walls, floors,
// ceilings, chunk borders), jumping, and fixed-step behaviour. Pure
// logic against hand-built Worlds — no raylib, headless:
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

// A flat floor (top surface at y = kFloorTop) spanning world x in
// [-16, 64), z in [0, 16): four chunks side by side so chunk borders at
// x = 0 and x = 16 are inside the floor.
World make_floor_world() {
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
    return world;
}

void run_steps(Player& player, const World& world, const PlayerInput& input,
               int steps) {
    for (int i = 0; i < steps; ++i) {
        player.step(Player::kFixedStep, input, world);
    }
}

// Drops the player (no input) until it lands on the floor at kFloorTop.
void settle_on_floor(Player& player, const World& world) {
    run_steps(player, world, PlayerInput{}, 600);
    REQUIRE(player.on_ground());
    REQUIRE(is_near(player.position().y, static_cast<float>(kFloorTop)));
}

PlayerInput forward_input() {
    PlayerInput input{};
    input.forward = true;
    return input;
}

}  // namespace

TEST_CASE("Player eye height and bounds") {
    const Player player(Vec3{8.5f, 10.0f, 8.5f});
    CHECK(is_near(player.eye_position().y, 11.62f));
    CHECK(is_near(player.bounds_min().x, 8.2f));
    CHECK(is_near(player.bounds_max().x, 8.8f));
    CHECK(is_near(player.bounds_max().y - player.bounds_min().y, 1.8f));

    Player looking(Vec3{0.0f, 0.0f, 0.0f});
    looking.add_rotation(350.0f, 500.0f);
    CHECK(is_near(looking.yaw_degrees(), -10.0f));
    CHECK(is_near(looking.pitch_degrees(), 89.0f));
}

TEST_CASE("Player falls, lands on the floor, and stays there") {
    World world = make_floor_world();
    Player player(Vec3{8.5f, 15.0f, 8.5f});

    settle_on_floor(player, world);
    CHECK(is_near(player.velocity().y, 0.0f));
    CHECK(is_near(player.position().x, 8.5f));
    CHECK(is_near(player.position().z, 8.5f));

    // Standing still indefinitely: no sinking, no falling through.
    run_steps(player, world, PlayerInput{}, 240);
    CHECK(is_near(player.position().y, static_cast<float>(kFloorTop)));
    CHECK(player.on_ground());
}

TEST_CASE("Player does not fall through a terminal-velocity fall") {
    World world = make_floor_world();
    // Dropped from high up, the fall reaches terminal velocity; the floor
    // is still caught because each fixed step moves < 1 block.
    Player player(Vec3{8.5f, 110.0f, 8.5f});
    run_steps(player, world, PlayerInput{}, 600);
    CHECK(is_near(player.position().y, static_cast<float>(kFloorTop)));
    CHECK(player.on_ground());
}

TEST_CASE("Walking: forward is yaw-relative at walk speed") {
    World world = make_floor_world();
    Player player(Vec3{8.5f, 15.0f, 8.5f});  // yaw 0: looking along -Z
    settle_on_floor(player, world);

    const float z0 = player.position().z;
    run_steps(player, world, forward_input(), 60);  // 1 second
    CHECK(is_near(player.position().z, z0 - Player::kWalkSpeed, 0.05f));
    CHECK(is_near(player.position().y, static_cast<float>(kFloorTop)));
    CHECK(player.on_ground());
}

TEST_CASE("Walking: diagonal movement is not faster") {
    World world = make_floor_world();
    Player player(Vec3{8.5f, 15.0f, 8.5f});
    settle_on_floor(player, world);

    PlayerInput input = forward_input();
    input.right = true;
    const Vec3 start = player.position();
    run_steps(player, world, input, 60);
    const float dx = player.position().x - start.x;
    const float dz = player.position().z - start.z;
    CHECK(is_near(std::sqrt(dx * dx + dz * dz), Player::kWalkSpeed, 0.1f));
    CHECK(is_near(dx, -dz, 0.05f));  // forward-right diagonal at yaw 0
}

TEST_CASE("Sprint is faster than walking") {
    World world = make_floor_world();

    Player walker(Vec3{8.5f, 15.0f, 8.5f}, 90.0f, 0.0f);  // looking +X
    settle_on_floor(walker, world);
    const float walk_x0 = walker.position().x;
    run_steps(walker, world, forward_input(), 60);

    Player sprinter(Vec3{8.5f, 15.0f, 8.5f}, 90.0f, 0.0f);
    settle_on_floor(sprinter, world);
    PlayerInput sprint = forward_input();
    sprint.sprint = true;
    const float sprint_x0 = sprinter.position().x;
    run_steps(sprinter, world, sprint, 60);

    CHECK(is_near(walker.position().x - walk_x0, Player::kWalkSpeed, 0.05f));
    CHECK(is_near(sprinter.position().x - sprint_x0,
                  Player::kWalkSpeed * Player::kSprintMultiplier, 0.1f));
}

TEST_CASE("Jumping clears one block and lands back on the ground") {
    World world = make_floor_world();
    Player player(Vec3{8.5f, 15.0f, 8.5f});
    settle_on_floor(player, world);

    PlayerInput jump = PlayerInput{};
    jump.jump = true;
    player.step(Player::kFixedStep, jump, world);
    CHECK_FALSE(player.on_ground());

    float peak = player.position().y;
    for (int i = 0; i < 120; ++i) {
        player.step(Player::kFixedStep, PlayerInput{}, world);
        peak = player.position().y > peak ? player.position().y : peak;
    }
    CHECK(peak > static_cast<float>(kFloorTop) + 1.2f);   // cleared a block
    CHECK(peak < static_cast<float>(kFloorTop) + 1.9f);   // discrete apex ~1.58
    CHECK(is_near(player.position().y, static_cast<float>(kFloorTop)));
    CHECK(player.on_ground());
}

TEST_CASE("Jumping onto a one-block step") {
    World world = make_floor_world();
    // Step block at world x=12 (top at y=11), one block above the floor.
    REQUIRE(world.set_block_world(12, kFloorTop, 8, BlockType::Stone));

    Player player(Vec3{10.5f, 15.0f, 8.5f}, 90.0f, 0.0f);  // looking +X
    settle_on_floor(player, world);

    PlayerInput input = forward_input();
    input.jump = true;  // held: re-jumps on landing, like holding Space
    bool landed_on_step = false;
    for (int i = 0; i < 240; ++i) {
        player.step(Player::kFixedStep, input, world);
        if (player.on_ground() &&
            is_near(player.position().y, static_cast<float>(kFloorTop + 1)) &&
            player.position().x > 12.3f) {
            landed_on_step = true;
        }
    }
    CHECK(landed_on_step);
}

TEST_CASE("Wall stops movement without clipping") {
    World world = make_floor_world();
    for (int y = kFloorTop; y <= kFloorTop + 3; ++y) {
        for (int z = 7; z <= 9; ++z) {
            REQUIRE(world.set_block_world(12, y, z, BlockType::Stone));
        }
    }

    Player player(Vec3{8.5f, 15.0f, 8.5f}, 90.0f, 0.0f);  // looking +X
    settle_on_floor(player, world);
    run_steps(player, world, forward_input(), 240);

    // Box face rests just before the wall block face at x=12.
    CHECK(player.position().x <= 11.70f);
    CHECK(player.position().x >= 11.69f);
    CHECK(player.bounds_max().x <= 12.001f);
    CHECK(player.on_ground());
}

TEST_CASE("Walking across chunk borders stays on the floor") {
    World world = make_floor_world();  // chunks at x = -1, 0, 1
    Player player(Vec3{-8.5f, 15.0f, 8.5f}, 90.0f, 0.0f);  // walking +X
    settle_on_floor(player, world);

    bool grounded_at_border0 = false;
    bool grounded_at_border16 = false;
    for (int i = 0; i < 360; ++i) {
        player.step(Player::kFixedStep, forward_input(), world);
        if (!grounded_at_border0 && player.position().x >= 0.0f) {
            grounded_at_border0 = player.on_ground() &&
                                  is_near(player.position().y,
                                          static_cast<float>(kFloorTop));
        }
        if (!grounded_at_border16 && player.position().x >= 16.0f) {
            grounded_at_border16 = player.on_ground() &&
                                   is_near(player.position().y,
                                           static_cast<float>(kFloorTop));
        }
    }
    CHECK(grounded_at_border0);
    CHECK(grounded_at_border16);
    CHECK(player.position().x > 17.0f);  // 6 seconds at 5 blocks/s from -8.5
}

TEST_CASE("Wall placed exactly on a chunk border blocks correctly") {
    World world = make_floor_world();
    // Wall column at world x=16: chunk (1,0) local x=0, its westmost column.
    for (int y = kFloorTop; y <= kFloorTop + 2; ++y) {
        REQUIRE(world.set_block_world(16, y, 8, BlockType::Stone));
    }

    Player blocked(Vec3{12.5f, 15.0f, 8.5f}, 90.0f, 0.0f);
    settle_on_floor(blocked, world);
    run_steps(blocked, world, forward_input(), 240);
    CHECK(blocked.position().x <= 15.70f);
    CHECK(blocked.position().x >= 15.69f);

    // A player whose box misses the 1-wide wall column walks straight past.
    Player passing(Vec3{12.5f, 15.0f, 10.5f}, 90.0f, 0.0f);
    settle_on_floor(passing, world);
    run_steps(passing, world, forward_input(), 240);
    CHECK(passing.position().x > 17.0f);
    CHECK(is_near(passing.position().y, static_cast<float>(kFloorTop)));
}

TEST_CASE("Diagonal movement slides along a wall") {
    World world = make_floor_world();
    for (int y = kFloorTop; y <= kFloorTop + 3; ++y) {
        for (int z = 0; z < kChunkDepth; ++z) {
            REQUIRE(world.set_block_world(12, y, z, BlockType::Stone));
        }
    }

    Player player(Vec3{8.5f, 15.0f, 8.5f});  // yaw 0
    settle_on_floor(player, world);

    PlayerInput input = forward_input();
    input.right = true;  // diagonal: -Z and +X
    run_steps(player, world, input, 60);

    CHECK(player.position().x >= 11.69f);
    CHECK(player.position().x <= 11.70f);
    // Z movement was unimpeded for the whole second: 5/sqrt(2) blocks.
    CHECK(is_near(player.position().z, 8.5f - 3.5355f, 0.15f));
}

TEST_CASE("Ceiling stops a jump without clipping") {
    World world = make_floor_world();
    for (int dx = 7; dx <= 9; ++dx) {
        for (int dz = 7; dz <= 9; ++dz) {
            REQUIRE(world.set_block_world(dx, kFloorTop + 4, dz, BlockType::Stone));
        }
    }
    // Ceiling block bottom face is at y = kFloorTop + 4 = 14.

    // Spawn below the ceiling (feet at 12, head at 13.8 < ceiling bottom 14).
    Player player(Vec3{8.5f, 12.0f, 8.5f});
    settle_on_floor(player, world);

    PlayerInput jump = PlayerInput{};
    jump.jump = true;
    float peak = player.position().y;
    for (int i = 0; i < 120; ++i) {
        player.step(Player::kFixedStep, i == 0 ? jump : PlayerInput{}, world);
        peak = player.position().y > peak ? player.position().y : peak;
        // Head (feet + 1.8) never enters the ceiling block.
        CHECK(player.bounds_max().y <= static_cast<float>(kFloorTop + 4) + 0.001f);
    }
    CHECK(peak > static_cast<float>(kFloorTop) + 1.0f);  // it did jump
    CHECK(peak < static_cast<float>(kFloorTop) + 2.25f);  // clamped by ceiling
    CHECK(is_near(player.position().y, static_cast<float>(kFloorTop)));
    CHECK(player.on_ground());
}

TEST_CASE("Unloaded chunks are air (the player falls) and dt=0 is a no-op") {
    World world{WorldGenerator{WorldGenParams{}}};  // nothing loaded
    Player player(Vec3{0.5f, 20.0f, 0.5f});

    player.step(0.0f, PlayerInput{}, world);
    CHECK(is_near(player.position().y, 20.0f, 1e-6f));

    run_steps(player, world, PlayerInput{}, 120);  // 2 seconds of falling
    CHECK(player.position().y < 0.0f);
    CHECK(player.velocity().y < 0.0f);
    CHECK(player.velocity().y >= -Player::kTerminalVelocity);
    CHECK_FALSE(player.on_ground());
}
