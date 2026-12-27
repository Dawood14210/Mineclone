#pragma once

// Block debris particles (P2 extra): short-lived coloured specks spawned
// when a block breaks (bigger burst) or is placed (small pop). Pure
// simulation — fixed gravity, per-particle lifetime/scale, deterministic
// splitmix64 jitter — so bursts are unit-testable headlessly. The app
// renders each particle as a camera-facing quad (billboard) and folds
// in the day/night tint at draw time.
//
// Particles do not collide with the world: at their sub-second lifetimes
// the occasional clip through a floor is invisible. The pool is capped;
// bursts past the cap are dropped rather than evicting live particles.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "block.hpp"
#include "vec3.hpp"

namespace cubestead::game {

struct Particle {
    engine::Vec3 position{};
    engine::Vec3 velocity{};
    float life = 0.0f;       // seconds remaining (counts down to death)
    float max_life = 1.0f;   // seconds at spawn
    float half_size = 0.06f;  // billboard half-extent, in blocks
    std::uint8_t r = 255;
    std::uint8_t g = 255;
    std::uint8_t b = 255;
    std::uint8_t a = 255;  // base alpha (glass debris is translucent)

    [[nodiscard]] float life_fraction() const noexcept;
    // Base alpha faded out over the last 35% of life.
    [[nodiscard]] std::uint8_t effective_alpha() const noexcept;
};

class ParticleSystem {
public:
    static constexpr std::size_t kMaxParticles = 1024;
    static constexpr int kBreakParticleCount = 26;
    static constexpr int kPlaceParticleCount = 10;
    static constexpr float kGravity = 20.0f;  // blocks/s^2

    explicit ParticleSystem(std::uint64_t seed = 0xC0FFEE123456789ull) noexcept
        : rng_state_(seed) {}

    // Debris burst for a broken block at `centre` (world coords).
    void spawn_block_break(engine::Vec3 centre, BlockType type);
    // Smaller pop for a placed block at `centre`.
    void spawn_block_place(engine::Vec3 centre, BlockType type);
    // Flat dust puff for a landing at `centre` (feet); `strength01`
    // scales count/speed (0 = gentle step-off, 1 = terminal-velocity
    // arrival). Coloured by the ground block type.
    void spawn_landing_dust(engine::Vec3 centre, BlockType ground_type,
                            float strength01);
    // Burst in an explicit colour (mob deaths, which have no block type).
    void spawn_coloured_burst(engine::Vec3 centre, std::uint8_t r,
                              std::uint8_t g, std::uint8_t b);

    // Integrates gravity for `dt` seconds and removes expired particles.
    void update(float dt) noexcept;

    [[nodiscard]] const std::vector<Particle>& particles() const noexcept {
        return particles_;
    }
    [[nodiscard]] std::size_t alive_count() const noexcept {
        return particles_.size();
    }

private:
    void spawn_burst(engine::Vec3 centre, BlockType type, int count,
                     float speed, float life_lo, float life_hi, float up_lo,
                     float up_hi);

    [[nodiscard]] float next_float() noexcept;  // [0, 1)
    [[nodiscard]] float uniform(float lo, float hi) noexcept {
        return lo + (hi - lo) * next_float();
    }

    std::uint64_t rng_state_;
    std::vector<Particle> particles_;
};

}  // namespace cubestead::game
