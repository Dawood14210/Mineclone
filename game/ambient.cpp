#include "ambient.hpp"

#include <algorithm>
#include <cmath>

namespace cubestead::game {
namespace {

[[nodiscard]] float clamp01(float value) noexcept {
    return std::clamp(value, 0.0f, 1.0f);
}

// Exponential approach: current += (target - current) * (1 - e^(-rate*dt)).
[[nodiscard]] float approach(float current, float target, float dt,
                             float rate) noexcept {
    const float blend = 1.0f - std::exp(-rate * dt);
    return current + (target - current) * blend;
}

}  // namespace

AmbientDirector::AmbientDirector(std::uint64_t seed) noexcept
    : rng_state_(seed) {
    chirp_timer_ = uniform(2.0f, 6.0f);  // first birdsong soon after start
}

float AmbientDirector::next_float() noexcept {
    rng_state_ += 0x9E3779B97F4A7C15ull;
    std::uint64_t z = rng_state_;
    z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
    z = z ^ (z >> 31u);
    return static_cast<float>(z >> 40u) * (1.0f / 16777216.0f);
}

AmbientLevels AmbientDirector::update(float dt, const AmbientState& state) noexcept {
    AmbientLevels levels;
    if (!(dt > 0.0f) || !std::isfinite(dt)) {
        levels.wind_volume = wind_volume_;
        levels.water_volume = water_volume_;
        return levels;
    }

    const float daylight01 = clamp01(state.daylight);
    const float muffle = state.submerged ? 0.3f : 1.0f;

    // Wind: exposure-scaled, calmer at night, muffled underwater.
    const float wind_target = clamp01(state.wind_base) *
                              (0.45f + 0.55f * daylight01) * muffle * 0.85f;
    wind_volume_ = approach(wind_volume_, wind_target, dt, /*rate=*/0.7f);

    // Water lap: present near water, quieter deep under (more muffled).
    float water_target = state.near_water ? 0.32f : 0.0f;
    if (state.submerged) {
        water_target *= 0.5f;
    }
    water_volume_ = approach(water_volume_, water_target, dt, /*rate=*/1.2f);

    // Birdsong: daylight and dry ears only; timer pauses otherwise so
    // dusk/night never stockpiles a dawn burst.
    bool chirp = false;
    if (daylight01 > 0.35f && !state.submerged) {
        chirp_timer_ -= dt;
        if (chirp_timer_ <= 0.0f) {
            chirp = true;
            chirp_timer_ = uniform(4.0f, 14.0f);
        }
    }

    levels.wind_volume = wind_volume_;
    levels.water_volume = water_volume_;
    levels.chirp_now = chirp;
    return levels;
}

}  // namespace cubestead::game
