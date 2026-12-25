#pragma once

// Ambient soundscape director (P2 extra): pure per-frame logic deciding
// how loud the looping wind/water beds should be and when a bird chirps,
// from high-level state (daylight, exposure/altitude, water proximity,
// submersion). The app feeds it state each frame and applies the result
// to SoundBank's synthesized loops (see sfx.hpp); keeping the decisions
// here makes them unit-testable without audio hardware.

#include <cstdint>

namespace cubestead::game {

struct AmbientState {
    float daylight = 1.0f;    // 0 night .. 1 noon (DayCycle::daylight)
    float wind_base = 0.4f;   // exposure/altitude factor, 0..1
    bool near_water = false;  // in or beside water
    bool submerged = false;   // eyes underwater (muffles everything)
};

struct AmbientLevels {
    float wind_volume = 0.0f;   // 0..1
    float water_volume = 0.0f;  // 0..1
    bool chirp_now = false;     // trigger one birdsong chirp this frame
};

class AmbientDirector {
public:
    explicit AmbientDirector(std::uint64_t seed = 0xA11CE55EED123456ull) noexcept;

    // Advances smoothing/timers by `dt` and returns this frame's levels.
    [[nodiscard]] AmbientLevels update(float dt, const AmbientState& state) noexcept;

private:
    [[nodiscard]] float next_float() noexcept;  // splitmix64, [0, 1)
    [[nodiscard]] float uniform(float lo, float hi) noexcept {
        return lo + (hi - lo) * next_float();
    }

    std::uint64_t rng_state_;
    float wind_volume_ = 0.0f;
    float water_volume_ = 0.0f;
    float chirp_timer_ = 3.0f;  // seconds until the next chirp (day/dry only)
};

}  // namespace cubestead::game
