#include "particles.hpp"

#include <algorithm>
#include <cmath>

namespace cubestead::game {
namespace {

struct BaseColor {
    std::uint8_t r;
    std::uint8_t g;
    std::uint8_t b;
    std::uint8_t a;
};

// Dominant debris colour per block type (presentation palette; slight
// per-particle jitter is applied at spawn).
[[nodiscard]] constexpr BaseColor base_color(BlockType type) noexcept {
    switch (type) {
        case BlockType::Grass:
            return BaseColor{95, 165, 65, 255};
        case BlockType::Dirt:
            return BaseColor{134, 96, 67, 255};
        case BlockType::Stone:
            return BaseColor{130, 130, 130, 255};
        case BlockType::Sand:
            return BaseColor{219, 207, 163, 255};
        case BlockType::Water:
            return BaseColor{64, 112, 220, 255};
        case BlockType::Log:
            return BaseColor{110, 85, 50, 255};
        case BlockType::Leaves:
            return BaseColor{55, 122, 42, 255};
        case BlockType::Planks:
            return BaseColor{168, 136, 82, 255};
        case BlockType::Glass:
            return BaseColor{190, 225, 230, 170};  // translucent shards
        case BlockType::Glowstone:
            return BaseColor{240, 190, 90, 255};
        case BlockType::Snow:
            return BaseColor{242, 248, 252, 255};
        case BlockType::Sandstone:
            return BaseColor{221, 206, 162, 255};
        case BlockType::Brick:
            return BaseColor{156, 86, 68, 255};
        case BlockType::Cobblestone:
            return BaseColor{128, 128, 128, 255};
        case BlockType::Air:
        case BlockType::Count:
            return BaseColor{255, 255, 255, 255};
    }
    return BaseColor{255, 255, 255, 255};
}

}  // namespace

float Particle::life_fraction() const noexcept {
    return max_life > 0.0f ? life / max_life : 0.0f;
}

std::uint8_t Particle::effective_alpha() const noexcept {
    const float fade = std::clamp(life_fraction() / 0.35f, 0.0f, 1.0f);
    return static_cast<std::uint8_t>(static_cast<float>(a) * fade);
}

float ParticleSystem::next_float() noexcept {
    // splitmix64 step.
    rng_state_ += 0x9E3779B97F4A7C15ull;
    std::uint64_t z = rng_state_;
    z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
    z = z ^ (z >> 31u);
    return static_cast<float>(z >> 40u) * (1.0f / 16777216.0f);  // 24 bits
}

void ParticleSystem::spawn_burst(engine::Vec3 centre, BlockType type, int count,
                                 float speed, float life_lo, float life_hi,
                                 float up_lo, float up_hi) {
    const BaseColor base = base_color(type);
    const float spread = speed * 0.7f;
    for (int i = 0; i < count; ++i) {
        if (particles_.size() >= kMaxParticles) {
            return;  // pool full: drop the rest of the burst
        }
        Particle particle;
        particle.position = centre + engine::Vec3{uniform(-0.4f, 0.4f),
                                                  uniform(-0.4f, 0.4f),
                                                  uniform(-0.4f, 0.4f)};
        particle.velocity = engine::Vec3{uniform(-spread, spread),
                                         uniform(up_lo, up_hi) * speed,
                                         uniform(-spread, spread)};
        particle.max_life = uniform(life_lo, life_hi);
        particle.life = particle.max_life;
        particle.half_size = uniform(0.045f, 0.09f);
        const auto jitter = [this](std::uint8_t channel) {
            const float scaled =
                static_cast<float>(channel) * uniform(0.82f, 1.15f);
            return static_cast<std::uint8_t>(std::clamp(scaled, 0.0f, 255.0f));
        };
        particle.r = jitter(base.r);
        particle.g = jitter(base.g);
        particle.b = jitter(base.b);
        particle.a = base.a;
        particles_.push_back(particle);
    }
}

void ParticleSystem::spawn_block_break(engine::Vec3 centre, BlockType type) {
    spawn_burst(centre, type, kBreakParticleCount, /*speed=*/3.2f,
                /*life_lo=*/0.35f, /*life_hi=*/0.65f, /*up_lo=*/0.4f,
                /*up_hi=*/1.0f);
}

void ParticleSystem::spawn_block_place(engine::Vec3 centre, BlockType type) {
    spawn_burst(centre, type, kPlaceParticleCount, /*speed=*/1.6f,
                /*life_lo=*/0.25f, /*life_hi=*/0.45f, /*up_lo=*/0.4f,
                /*up_hi=*/1.0f);
}

void ParticleSystem::spawn_landing_dust(engine::Vec3 centre,
                                        BlockType ground_type,
                                        float strength01) {
    const float strength = std::clamp(strength01, 0.0f, 1.0f);
    const int count = 6 + static_cast<int>(strength * 18.0f + 0.5f);
    // Mostly horizontal puff: tiny upward bias, wide spread.
    spawn_burst(centre, ground_type, count, /*speed=*/1.4f + strength * 2.2f,
                /*life_lo=*/0.3f, /*life_hi=*/0.6f, /*up_lo=*/0.02f,
                /*up_hi=*/0.35f);
}

void ParticleSystem::spawn_coloured_burst(engine::Vec3 centre,
                                          std::uint8_t r, std::uint8_t g,
                                          std::uint8_t b) {
    const float spread = 3.2f * 0.7f;
    for (int i = 0; i < kBreakParticleCount; ++i) {
        if (particles_.size() >= kMaxParticles) {
            return;
        }
        Particle particle;
        particle.position = centre + engine::Vec3{uniform(-0.4f, 0.4f),
                                                  uniform(-0.4f, 0.4f),
                                                  uniform(-0.4f, 0.4f)};
        particle.velocity = engine::Vec3{uniform(-spread, spread),
                                         uniform(0.4f, 1.0f) * 3.2f,
                                         uniform(-spread, spread)};
        particle.max_life = uniform(0.35f, 0.65f);
        particle.life = particle.max_life;
        particle.half_size = uniform(0.045f, 0.09f);
        const auto jitter = [this](std::uint8_t channel) {
            const float scaled =
                static_cast<float>(channel) * uniform(0.82f, 1.15f);
            return static_cast<std::uint8_t>(std::clamp(scaled, 0.0f, 255.0f));
        };
        particle.r = jitter(r);
        particle.g = jitter(g);
        particle.b = jitter(b);
        particle.a = 255;
        particles_.push_back(particle);
    }
}

void ParticleSystem::update(float dt) noexcept {
    if (!(dt > 0.0f) || !std::isfinite(dt)) {
        return;
    }
    for (std::size_t i = 0; i < particles_.size();) {
        Particle& particle = particles_[i];
        particle.velocity.y -= kGravity * dt;
        particle.position += particle.velocity * dt;
        particle.life -= dt;
        if (particle.life <= 0.0f) {
            particles_[i] = particles_.back();  // swap-remove, order-free
            particles_.pop_back();
            continue;  // re-examine the swapped-in particle
        }
        ++i;
    }
}

}  // namespace cubestead::game
