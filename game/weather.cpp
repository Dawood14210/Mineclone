#include "weather.hpp"

#include <algorithm>
#include <cmath>

namespace cubestead::game {
namespace {

[[nodiscard]] float clamp01(float value) noexcept {
    return std::clamp(value, 0.0f, 1.0f);
}

[[nodiscard]] float approach(float current, float target, float dt,
                             float rate) noexcept {
    const float blend = 1.0f - std::exp(-rate * dt);
    return current + (target - current) * blend;
}

// Integer hash -> [0, 1) for one (cell, salt) pair under `seed`.
[[nodiscard]] float hash01(std::uint32_t seed, int x, int z,
                           std::uint32_t salt) noexcept {
    std::uint32_t h = seed ^ (salt * 0x9E3779B9u);
    h ^= static_cast<std::uint32_t>(x) * 0x85EBCA6Bu;
    h ^= static_cast<std::uint32_t>(z) * 0xC2B2AE35u;
    h ^= h >> 16u;
    h *= 0x7FEB352Du;
    h ^= h >> 15u;
    return static_cast<float>(h >> 8u) * (1.0f / 16777216.0f);
}

}  // namespace

WeatherDirector::WeatherDirector(std::uint64_t seed) noexcept
    : rng_state_(seed) {
    timer_ = uniform(40.0f, 110.0f);  // first change not immediately at spawn
}

float WeatherDirector::next_float() noexcept {
    rng_state_ += 0x9E3779B97F4A7C15ull;
    std::uint64_t z = rng_state_;
    z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
    z = z ^ (z >> 31u);
    return static_cast<float>(z >> 40u) * (1.0f / 16777216.0f);
}

void WeatherDirector::update(float dt) noexcept {
    if (!(dt > 0.0f) || !std::isfinite(dt)) {
        return;
    }
    timer_ -= dt;
    if (timer_ <= 0.0f) {
        kind_ = (kind_ == WeatherKind::Clear) ? WeatherKind::Rain
                                              : WeatherKind::Clear;
        timer_ = (kind_ == WeatherKind::Rain) ? uniform(35.0f, 90.0f)
                                             : uniform(60.0f, 180.0f);
    }
    const float target = raining() ? 1.0f : 0.0f;
    const float rate = target > amount_ ? 0.35f : 0.18f;  // fade in faster
    amount_ = clamp01(approach(amount_, target, dt, rate));
}

std::vector<RainDrop> build_rain_drops(std::uint32_t seed, int centre_x,
                                       int centre_y, int centre_z, float amount,
                                       float time_seconds, bool sky_exposed) {
    std::vector<RainDrop> drops;
    amount = clamp01(amount);
    if (!sky_exposed || amount <= 0.0f || !(time_seconds >= 0.0f)) {
        return drops;
    }

    const float radius = static_cast<float>(kRainRadiusCells);
    drops.reserve(static_cast<std::size_t>((2 * kRainRadiusCells + 1) *
                                           (2 * kRainRadiusCells + 1)) / 2u);
    for (int dz = -kRainRadiusCells; dz <= kRainRadiusCells; ++dz) {
        for (int dx = -kRainRadiusCells; dx <= kRainRadiusCells; ++dx) {
            const int cell_x = centre_x + dx;
            const int cell_z = centre_z + dz;
            if (hash01(seed, cell_x, cell_z, 1u) >= amount) {
                continue;  // this cell is dry at the current intensity
            }
            const float dist =
                std::sqrt(static_cast<float>(dx * dx + dz * dz)) / radius;
            if (dist > 1.0f) {
                continue;  // corners of the square stay empty
            }
            const float phase = hash01(seed, cell_x, cell_z, 2u);
            const float cycle =
                std::fmod(phase * kRainFallHeight +
                              time_seconds * kRainFallSpeed,
                          kRainFallHeight);
            RainDrop drop;
            drop.x = static_cast<float>(cell_x) + hash01(seed, cell_x, cell_z, 3u);
            drop.z = static_cast<float>(cell_z) + hash01(seed, cell_x, cell_z, 4u);
            drop.y = static_cast<float>(centre_y) + kRainTopOffset - cycle;
            drop.intensity = clamp01(amount * (1.0f - dist));
            drops.push_back(drop);
        }
    }
    return drops;
}

}  // namespace cubestead::game
