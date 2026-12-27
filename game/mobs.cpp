#include "mobs.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "block.hpp"
#include "chunk.hpp"
#include "world.hpp"

namespace cubestead::game {
namespace {

constexpr float kEps = 0.001f;
constexpr float kPi = 3.14159265358979323846f;

struct BlockPosI {
    int x = 0;
    int y = 0;
    int z = 0;
};

// Solid blocks strictly overlapping the AABB (touching faces do not
// count) — the same rule the player's collision uses.
[[nodiscard]] std::vector<BlockPosI> overlapping_solids(const World& world,
                                                        const engine::Vec3& min_corner,
                                                        const engine::Vec3& max_corner) {
    std::vector<BlockPosI> hits;
    const int x0 = static_cast<int>(std::floor(min_corner.x));
    const int x1 = static_cast<int>(std::floor(max_corner.x));
    const int y0 = static_cast<int>(std::floor(min_corner.y));
    const int y1 = static_cast<int>(std::floor(max_corner.y));
    const int z0 = static_cast<int>(std::floor(min_corner.z));
    const int z1 = static_cast<int>(std::floor(max_corner.z));
    for (int by = y0; by <= y1; ++by) {
        for (int bz = z0; bz <= z1; ++bz) {
            for (int bx = x0; bx <= x1; ++bx) {
                const bool overlaps =
                    min_corner.x < static_cast<float>(bx + 1) &&
                    max_corner.x > static_cast<float>(bx) &&
                    min_corner.y < static_cast<float>(by + 1) &&
                    max_corner.y > static_cast<float>(by) &&
                    min_corner.z < static_cast<float>(bz + 1) &&
                    max_corner.z > static_cast<float>(bz);
                if (overlaps && is_solid(world.block_at_world(bx, by, bz))) {
                    hits.push_back(BlockPosI{bx, by, bz});
                }
            }
        }
    }
    return hits;
}

[[nodiscard]] float shortest_angle_degrees(float from, float to) noexcept {
    return std::fmod(to - from + 540.0f, 360.0f) - 180.0f;
}

[[nodiscard]] engine::Vec3 forward_from_yaw(float yaw_degrees) noexcept {
    const float rad = yaw_degrees * (kPi / 180.0f);
    return engine::Vec3{std::sin(rad), 0.0f, -std::cos(rad)};
}

// Slab ray-vs-AABB. On hit, t_out is the entry distance along the ray
// (0 when the origin starts inside the box).
[[nodiscard]] bool ray_box(const engine::Vec3& origin,
                           const engine::Vec3& direction,
                           const engine::Vec3& box_min,
                           const engine::Vec3& box_max, float& t_out) noexcept {
    float t_min = 0.0f;
    float t_max = std::numeric_limits<float>::infinity();
    const float o[3] = {origin.x, origin.y, origin.z};
    const float d[3] = {direction.x, direction.y, direction.z};
    const float lo[3] = {box_min.x, box_min.y, box_min.z};
    const float hi[3] = {box_max.x, box_max.y, box_max.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (std::fabs(d[axis]) < 1e-9f) {
            if (o[axis] < lo[axis] || o[axis] > hi[axis]) {
                return false;
            }
            continue;
        }
        float t1 = (lo[axis] - o[axis]) / d[axis];
        float t2 = (hi[axis] - o[axis]) / d[axis];
        if (t1 > t2) {
            std::swap(t1, t2);
        }
        t_min = std::max(t_min, t1);
        t_max = std::min(t_max, t2);
        if (t_min > t_max) {
            return false;
        }
    }
    t_out = t_min;
    return true;
}

}  // namespace

std::uint64_t MobManager::next_u64() noexcept {
    // Splitmix64: cheap, deterministic, good enough for wander/spawn.
    std::uint64_t z = (rng_state_ += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

float MobManager::next_float() noexcept {
    return static_cast<float>(next_u64() >> 40) *
           (1.0f / 16777216.0f);  // 2^24
}

void MobManager::decide_wander(Mob& mob) {
    mob.wandering = next_float() > 0.4f;  // 60% walk, 40% graze/idle
    mob.heading_degrees = uniform(-180.0f, 180.0f);
    mob.wander_timer =
        mob.wandering ? uniform(2.5f, 6.0f) : uniform(1.5f, 4.0f);
}

bool MobManager::spawn_at(const World& world, engine::Vec3 feet,
                          MobKind kind) {
    if (mobs_.size() >= kMaxMobs) {
        return false;
    }
    const int below_x = static_cast<int>(std::floor(feet.x));
    const int below_z = static_cast<int>(std::floor(feet.z));
    // Snap down to the highest solid block at or below the given feet
    // height: callers pick a column, the mob drops onto its surface.
    int ground_top = -1;
    const int start_y = static_cast<int>(std::floor(feet.y - 0.01f));
    for (int y = start_y; y >= 0; --y) {
        if (is_solid(world.block_at_world(below_x, y, below_z))) {
            ground_top = y + 1;
            break;
        }
    }
    if (ground_top < 0) {
        return false;  // nothing below (water shaft, unloaded, void)
    }
    feet.y = static_cast<float>(ground_top);
    Mob probe;
    probe.feet = feet;
    if (!overlapping_solids(world, probe.box_min(), probe.box_max()).empty()) {
        return false;  // embedded in a wall/floor
    }
    Mob mob;
    mob.kind = kind;
    mob.health = kind == MobKind::Zombie ? kZombieHealth : kMobMaxHealth;
    mob.feet = feet;
    mob.yaw_degrees = uniform(-180.0f, 180.0f);
    mob.heading_degrees = mob.yaw_degrees;
    mob.wander_timer = uniform(0.5f, 2.0f);
    mobs_.push_back(mob);
    return true;
}

void MobManager::try_spawn(const World& world,
                           const engine::Vec3& player_feet, float daylight) {
    const bool night = daylight < 0.25f;
    const auto zombie_count = [this]() {
        std::size_t count = 0;
        for (const Mob& mob : mobs_) {
            if (mob.kind == MobKind::Zombie) {
                ++count;
            }
        }
        return count;
    };
    if (!night && mobs_.size() >= kTargetPopulation) {
        return;
    }
    if (night && zombie_count() >= kMaxZombies) {
        return;
    }
    int spawned = 0;
    for (int attempt = 0; attempt < 14 && spawned < 2 &&
                            (night ? zombie_count() < kMaxZombies
                                   : mobs_.size() < kTargetPopulation);
         ++attempt) {
        const float angle = uniform(0.0f, 2.0f * kPi);
        const float dist = uniform(kSpawnMinDistance, kSpawnMaxDistance);
        const int bx = static_cast<int>(
            std::floor(player_feet.x + std::sin(angle) * dist));
        const int bz = static_cast<int>(
            std::floor(player_feet.z + std::cos(angle) * dist));
        int ground_y = -1;
        for (int y = kChunkHeight - 1; y >= 1; --y) {
            const BlockType block = world.block_at_world(bx, y, bz);
            if (is_solid(block)) {
                // Surface only: opaque ground (grass, dirt, stone...)
                // with clear air where the mob stands. Unloaded chunks
                // read as air, so nothing spawns into the void.
                if (block_props(block).opaque &&
                    !is_solid(world.block_at_world(bx, y + 1, bz)) &&
                    world.block_at_world(bx, y + 1, bz) != BlockType::Water) {
                    ground_y = y;
                }
                break;
            }
        }
        if (ground_y < 0) {
            continue;
        }
        const MobKind kind =
            night ? MobKind::Zombie
                  : (next_float() < 0.5f ? MobKind::Pig : MobKind::Sheep);
        if (spawn_at(world,
                     engine::Vec3{static_cast<float>(bx) + 0.5f,
                                  static_cast<float>(ground_y + 1),
                                  static_cast<float>(bz) + 0.5f},
                     kind)) {
            ++spawned;
        }
    }
}

void MobManager::step_mob(Mob& mob, float dt, const World& world,
                          const engine::Vec3& player_feet, float daylight) {
    mob.wander_timer -= dt;
    mob.flee_timer -= dt;
    mob.hurt_flash -= dt;

    float speed = 0.0f;
    float turn_rate = 90.0f;  // degrees/s
    // Zombies: burn in daylight, relentlessly chase in range (they do
    // not flee when hit — punching one just earns its attention).
    const engine::Vec3 to_player = player_feet - mob.feet;
    const float horiz2 = to_player.x * to_player.x + to_player.z * to_player.z;
    bool chasing = false;
    if (mob.kind == MobKind::Zombie) {
        if (daylight > 0.35f) {
            mob.health -= 2.0f * dt;
        }
        if (horiz2 < kChaseRange * kChaseRange) {
            mob.heading_degrees =
                std::atan2(to_player.x, -to_player.z) * (180.0f / kPi);
            speed = kChaseSpeed;
            turn_rate = 200.0f;
            chasing = true;
        }
    }
    if (chasing) {
        // Heading/speed set above.
    } else if (mob.flee_timer > 0.0f && mob.kind != MobKind::Zombie) {
        const engine::Vec3 away = mob.feet - player_feet;
        mob.heading_degrees =
            std::atan2(away.x, -away.z) * (180.0f / kPi);
        speed = kFleeSpeed;
        turn_rate = 260.0f;
    } else {
        if (mob.wander_timer <= 0.0f) {
            decide_wander(mob);
        }
        if (mob.wandering) {
            speed = kWalkSpeed;
        }
    }
    if (speed > 0.0f) {
        const float delta =
            shortest_angle_degrees(mob.yaw_degrees, mob.heading_degrees);
        const float step = std::clamp(delta, -turn_rate * dt, turn_rate * dt);
        mob.yaw_degrees = std::fmod(mob.yaw_degrees + step + 540.0f, 360.0f) - 180.0f;
    }

    // Knockback impulses decay exponentially; control velocity steers.
    mob.knockback *= std::exp(-5.0f * dt);
    if (engine::length_squared(mob.knockback) < 0.0001f) {
        mob.knockback = engine::Vec3{};
    }
    const engine::Vec3 control = forward_from_yaw(mob.yaw_degrees) * speed;
    mob.velocity.x = control.x + mob.knockback.x;
    mob.velocity.z = control.z + mob.knockback.z;
    mob.velocity.y -= kGravity * dt;
    if (mob.velocity.y < -kTerminalVelocity) {
        mob.velocity.y = -kTerminalVelocity;
    }

    const engine::Vec3 start = mob.feet;
    const bool was_on_ground = mob.on_ground;
    bool blocked = false;

    // X axis
    mob.feet.x += mob.velocity.x * dt;
    if (mob.velocity.x != 0.0f) {
        const std::vector<BlockPosI> solids =
            overlapping_solids(world, mob.box_min(), mob.box_max());
        if (!solids.empty()) {
            if (mob.velocity.x > 0.0f) {
                float limit = static_cast<float>(solids.front().x);
                for (const BlockPosI& b : solids) {
                    limit = std::min(limit, static_cast<float>(b.x));
                }
                mob.feet.x = limit - kMobHalfWidth - kEps;
            } else {
                float limit = static_cast<float>(solids.front().x + 1);
                for (const BlockPosI& b : solids) {
                    limit = std::max(limit, static_cast<float>(b.x + 1));
                }
                mob.feet.x = limit + kMobHalfWidth + kEps;
            }
            mob.velocity.x = 0.0f;
            blocked = true;
        }
    }

    // Z axis
    mob.feet.z += mob.velocity.z * dt;
    if (mob.velocity.z != 0.0f) {
        const std::vector<BlockPosI> solids =
            overlapping_solids(world, mob.box_min(), mob.box_max());
        if (!solids.empty()) {
            if (mob.velocity.z > 0.0f) {
                float limit = static_cast<float>(solids.front().z);
                for (const BlockPosI& b : solids) {
                    limit = std::min(limit, static_cast<float>(b.z));
                }
                mob.feet.z = limit - kMobHalfWidth - kEps;
            } else {
                float limit = static_cast<float>(solids.front().z + 1);
                for (const BlockPosI& b : solids) {
                    limit = std::max(limit, static_cast<float>(b.z + 1));
                }
                mob.feet.z = limit + kMobHalfWidth + kEps;
            }
            mob.velocity.z = 0.0f;
            blocked = true;
        }
    }

    // Step-up: a blocked, grounded walker hops the 1-block ledge ahead.
    if (blocked && was_on_ground && speed > 0.0f && mob.velocity.y <= 0.0f) {
        mob.velocity.y = kJumpVelocity;
    }

    // Y axis
    mob.on_ground = false;
    mob.feet.y += mob.velocity.y * dt;
    {
        const std::vector<BlockPosI> solids =
            overlapping_solids(world, mob.box_min(), mob.box_max());
        if (!solids.empty()) {
            if (mob.velocity.y < 0.0f) {
                float top = static_cast<float>(solids.front().y + 1);
                for (const BlockPosI& b : solids) {
                    top = std::max(top, static_cast<float>(b.y + 1));
                }
                mob.feet.y = top;
                mob.velocity.y = 0.0f;
                mob.on_ground = true;
            } else if (mob.velocity.y > 0.0f) {
                float bottom = static_cast<float>(solids.front().y);
                for (const BlockPosI& b : solids) {
                    bottom = std::min(bottom, static_cast<float>(b.y));
                }
                mob.feet.y = bottom - kMobHeight - kEps;
                mob.velocity.y = 0.0f;
            }
        }
    }

    if (mob.on_ground) {
        const float dx = mob.feet.x - start.x;
        const float dz = mob.feet.z - start.z;
        mob.walk_phase += std::sqrt(dx * dx + dz * dz) * 2.4f;
    }
}

void MobManager::update(float dt, const World& world,
                        const engine::Vec3& player_feet, float daylight) {
    if (dt <= 0.0f) {
        return;
    }
    dt = std::min(dt, 0.25f);

    // Despawn strays the player has left behind.
    const float despawn2 = kDespawnDistance * kDespawnDistance;
    std::erase_if(mobs_, [&](const Mob& mob) {
        return mob.feet.y < 0.0f ||
               engine::length_squared(mob.feet - player_feet) > despawn2;
    });

    spawn_timer_ -= dt;
    if (spawn_timer_ <= 0.0f) {
        spawn_timer_ = kSpawnIntervalSeconds;
        try_spawn(world, player_feet, daylight);
    }

    const int steps =
        std::max(1, static_cast<int>(std::ceil(dt * 60.0f)));
    const float h = dt / static_cast<float>(steps);
    for (int i = 0; i < steps; ++i) {
        for (Mob& mob : mobs_) {
            step_mob(mob, h, world, player_feet, daylight);
        }
    }
    // Sweep anything that died without going through damage_mob
    // (zombies burning off at dawn).
    std::erase_if(mobs_, [](const Mob& mob) { return mob.health <= 0.0f; });
}

int MobManager::raycast_mob(const engine::Vec3& origin,
                            const engine::Vec3& direction,
                            float max_distance) const noexcept {
    int best = -1;
    float best_t = max_distance;
    for (std::size_t i = 0; i < mobs_.size(); ++i) {
        float t = 0.0f;
        if (ray_box(origin, direction, mobs_[i].box_min(), mobs_[i].box_max(),
                    t) &&
            t <= best_t) {
            best_t = t;
            best = static_cast<int>(i);
        }
    }
    return best;
}

bool MobManager::damage_mob(std::size_t index, float amount,
                            const engine::Vec3& knockback) {
    if (index >= mobs_.size() || amount <= 0.0f) {
        return false;
    }
    Mob& mob = mobs_[index];
    mob.health -= amount;
    mob.knockback.x += knockback.x;
    mob.knockback.z += knockback.z;
    mob.velocity.y = std::max(mob.velocity.y, knockback.y);
    mob.flee_timer = 3.5f;
    mob.wandering = true;
    mob.hurt_flash = 0.35f;
    if (mob.health <= 0.0f) {
        mobs_.erase(mobs_.begin() + static_cast<std::ptrdiff_t>(index));
        return true;
    }
    return false;
}

}  // namespace cubestead::game
