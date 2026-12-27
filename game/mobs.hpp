#pragma once

// Passive creatures (P2 extra): pigs and sheep that wander the surface
// around the player. Pure simulation against a World snapshot interface
// (block_at_world), so it is unit-testable headlessly: managers keep a
// small population topped up by terrain scans, mobs wander/flee with
// gravity and axis-separated AABB collision (the same pattern as the
// player), take damage with knockback from a raycast hit test, and
// despawn when the player walks away. The app draws them as shaded
// boxes and turns raycast hits into combat.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "vec3.hpp"

namespace cubestead::game {

class World;

enum class MobKind { Pig, Sheep, Zombie };

inline constexpr float kMobHalfWidth = 0.45f;  // box is 0.9 wide
inline constexpr float kMobHeight = 0.9f;
inline constexpr float kMobMaxHealth = 10.0f;

struct Mob {
    MobKind kind = MobKind::Pig;
    engine::Vec3 feet{};       // centre of the box bottom face
    engine::Vec3 velocity{};   // physics velocity (gravity-integrated)
    engine::Vec3 knockback{};  // decaying horizontal impulse (hits)
    float yaw_degrees = 0.0f;  // facing; 0 = -Z (matches FreeCamera)
    float health = kMobMaxHealth;
    bool on_ground = false;

    float wander_timer = 0.0f;  // seconds until the next wander decision
    bool wandering = false;     // currently walking its heading
    float heading_degrees = 0.0f;
    float flee_timer = 0.0f;    // >0: sprint away from the player
    float hurt_flash = 0.0f;    // >0: drawn tinted red (recently hit)
    float walk_phase = 0.0f;    // leg-swing phase, from distance walked

    [[nodiscard]] engine::Vec3 box_min() const noexcept {
        return engine::Vec3{feet.x - kMobHalfWidth, feet.y,
                            feet.z - kMobHalfWidth};
    }
    [[nodiscard]] engine::Vec3 box_max() const noexcept {
        return engine::Vec3{feet.x + kMobHalfWidth, feet.y + kMobHeight,
                            feet.z + kMobHalfWidth};
    }
    [[nodiscard]] engine::Vec3 centre() const noexcept {
        return engine::Vec3{feet.x, feet.y + kMobHeight * 0.5f, feet.z};
    }
};

class MobManager {
public:
    static constexpr float kWalkSpeed = 1.3f;       // blocks/s wandering
    static constexpr float kChaseSpeed = 3.2f;      // zombies pursuing
    static constexpr float kChaseRange = 24.0f;     // blocks
    static constexpr float kZombieHealth = 20.0f;
    static constexpr std::size_t kMaxZombies = 4;
    static constexpr float kFleeSpeed = 3.4f;       // after being hit
    static constexpr float kGravity = 30.0f;        // matches the player
    static constexpr float kJumpVelocity = 9.5f;    // step-up assist
    static constexpr float kTerminalVelocity = 40.0f;
    static constexpr float kSpawnIntervalSeconds = 1.2f;
    static constexpr std::size_t kTargetPopulation = 8;
    static constexpr std::size_t kMaxMobs = 12;
    static constexpr float kDespawnDistance = 64.0f;
    static constexpr float kSpawnMinDistance = 16.0f;
    static constexpr float kSpawnMaxDistance = 44.0f;

    explicit MobManager(std::uint64_t seed = 0x90B5CA1ED1234567ull) noexcept
        : rng_state_(seed) {}

    [[nodiscard]] const std::vector<Mob>& mobs() const noexcept {
        return mobs_;
    }
    [[nodiscard]] std::size_t alive_count() const noexcept {
        return mobs_.size();
    }

    // Places a mob in the column at `feet`, snapped down onto the
    // highest solid block at or below that height (callers may pass a
    // mid-air point over a surface). False (and no spawn) when there
    // is no solid below, the mob box would overlap a solid, or the
    // population cap is reached.
    bool spawn_at(const World& world, engine::Vec3 feet, MobKind kind);

    // Advances the herd by dt (substepped internally at 60 Hz): wander
    // decisions, fleeing, physics, periodic spawns near the player, and
    // despawns beyond kDespawnDistance. `daylight` (1 = noon) gates the
    // undead: zombies spawn only in deep night and burn off at dawn.
    void update(float dt, const World& world,
                const engine::Vec3& player_feet, float daylight = 1.0f);

    // Nearest mob whose box the ray (origin + t*direction, t within
    // [0, max_distance]) passes through, or -1. Direction need not be
    // normalised; max_distance is measured along it.
    [[nodiscard]] int raycast_mob(const engine::Vec3& origin,
                                  const engine::Vec3& direction,
                                  float max_distance) const noexcept;

    // Applies `amount` damage plus a knockback impulse (horizontal part
    // stored decaying; vertical part applied at once). The mob flees
    // for a few seconds and flashes hurt. Returns true when the amount
    // killed it (the mob is removed).
    bool damage_mob(std::size_t index, float amount,
                    const engine::Vec3& knockback);

private:
    void try_spawn(const World& world, const engine::Vec3& player_feet,
                   float daylight);
    void step_mob(Mob& mob, float dt, const World& world,
                  const engine::Vec3& player_feet, float daylight);

    [[nodiscard]] std::uint64_t next_u64() noexcept;
    [[nodiscard]] float next_float() noexcept;  // [0, 1)
    [[nodiscard]] float uniform(float lo, float hi) noexcept {
        return lo + (hi - lo) * next_float();
    }

    void decide_wander(Mob& mob);

    std::uint64_t rng_state_;
    std::vector<Mob> mobs_;
    float spawn_timer_ = kSpawnIntervalSeconds;
};

}  // namespace cubestead::game
