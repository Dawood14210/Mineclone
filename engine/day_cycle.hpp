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

    [[nodiscard]] SkyColor sky_color() const noexcept;
    [[nodiscard]] SkyColor sun_tint() const noexcept;

    // Wall-clock reading for the HUD: phase 0 is 06:00.
    [[nodiscard]] int hour_of_day() const noexcept;    // 0..23
    [[nodiscard]] int minute_of_day() const noexcept;  // 0..59
};

}  // namespace cubestead::engine
