#pragma once

// Day/night cycle (P2): a sun phase in [0, 1) mapped to sky colour and a
// global light tint. Face shading/AO stay baked in vertex colours (M6);
// nightfall is applied by multiplying the material tint, which the
// default raylib shader folds into the diffuse term.
//
// Phase convention: 0.00 = sunrise, 0.25 = noon, 0.50 = sunset,
// 0.75 = midnight. Sun elevation is sin(2*pi*phase). A full cycle takes
// kDayLengthSeconds of game time (advanced by the app, frozen while
// paused/inventory is open).
//
// Sky bodies (P2 extra): sun_direction()/moon_direction() give unit
// vectors for the sun/moon billboards, and star_directions() returns a
// deterministic fibonacci-sphere star field (seeded per world by the app).

#include <cstddef>
#include <cstdint>
#include <vector>

#include "vec3.hpp"

namespace cubestead::engine {

struct SkyColor {
    float r = 0.0f;  // 0..1
    float g = 0.0f;
    float b = 0.0f;
};

class DayCycle {
public:
    static constexpr float kDayLengthSeconds = 480.0f;  // 8 minutes
    static constexpr float kStartPhase = 0.08f;         // just after dawn

    float phase = kStartPhase;

    // Advances time by dt (seconds), wrapping phase into [0, 1).
    // Non-positive/non-finite dt is ignored.
    void advance(float dt_seconds) noexcept;

    [[nodiscard]] float sun_elevation() const noexcept;  // -1..1
    [[nodiscard]] float daylight() const noexcept;       // 0 night .. 1 noon

    // Unit vectors toward the sun/moon (moon is exactly opposite).
    // Sunrise in +X, noon overheadish, sunset -X, midnight below.
    [[nodiscard]] Vec3 sun_direction() const noexcept;
    [[nodiscard]] Vec3 moon_direction() const noexcept;

    [[nodiscard]] SkyColor sky_color() const noexcept;
    [[nodiscard]] SkyColor sun_tint() const noexcept;

    // Wall-clock reading for the HUD: phase 0 is 06:00.
    [[nodiscard]] int hour_of_day() const noexcept;    // 0..23
    [[nodiscard]] int minute_of_day() const noexcept;  // 0..59
};

// Deterministic star directions (unit vectors, fibonacci sphere with a
// hashed per-star azimuth jitter). Same (count, seed) -> same field.
[[nodiscard]] std::vector<Vec3> star_directions(std::size_t count,
                                                std::uint32_t seed);

}  // namespace cubestead::engine
