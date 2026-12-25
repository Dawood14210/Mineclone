#include "day_cycle.hpp"

#include <algorithm>
#include <cmath>

namespace cubestead::engine {
namespace {

inline constexpr float kPi = 3.14159265358979323846f;

[[nodiscard]] float clamp01(float value) noexcept {
    return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
}

[[nodiscard]] float smooth01(float value) noexcept {
    const float x = clamp01(value);
    return x * x * (3.0f - 2.0f * x);
}

[[nodiscard]] SkyColor lerp_color(const SkyColor& a, const SkyColor& b,
                                  float t) noexcept {
    return SkyColor{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
                    a.b + (b.b - a.b) * t};
}

}  // namespace

void DayCycle::advance(float dt_seconds) noexcept {
    if (!(dt_seconds > 0.0f) || !std::isfinite(dt_seconds)) {
        return;
    }
    phase += dt_seconds / kDayLengthSeconds;
    phase -= std::floor(phase);
}

float DayCycle::sun_elevation() const noexcept {
    return std::sin(phase * 2.0f * kPi);
}

float DayCycle::daylight() const noexcept {
    // Full day once the sun is well up; deep night below the horizon.
    return smooth01((sun_elevation() + 0.12f) / 0.40f);
}

SkyColor DayCycle::sky_color() const noexcept {
    const SkyColor day{0.40f, 0.75f, 1.00f};     // matches the classic sky
    const SkyColor sunset{0.98f, 0.55f, 0.30f};
    const SkyColor night{0.015f, 0.025f, 0.070f};
    const float e = sun_elevation();
    if (e > 0.25f) {
        return day;
    }
    if (e > -0.12f) {
        return lerp_color(sunset, day, smooth01((e + 0.12f) / 0.37f));
    }
    if (e > -0.32f) {
        return lerp_color(night, sunset, smooth01((e + 0.32f) / 0.20f));
    }
    return night;
}

SkyColor DayCycle::sun_tint() const noexcept {
    const SkyColor night{0.30f, 0.36f, 0.55f};  // dim blue moonlight
    const SkyColor warm{1.00f, 0.74f, 0.52f};   // dawn/dusk glow
    const SkyColor day{1.00f, 1.00f, 1.00f};    // baked shading as authored
    const float e = sun_elevation();
    const float d = daylight();
    SkyColor tint = lerp_color(night, day, d);
    // Warm the light near the horizon (strongest exactly at sunrise/sunset,
    // fading into day and night).
    const float warmth = clamp01(1.0f - std::fabs(e + 0.05f) / 0.30f);
    tint = lerp_color(tint, warm, warmth * (1.0f - d) * 0.8f);
    return tint;
}

Vec3 DayCycle::sun_direction() const noexcept {
    const float theta = phase * 2.0f * kPi;
    // Slight southern tilt so noon/sunrise are never perfectly axial.
    return normalized(Vec3{std::cos(theta), std::sin(theta), 0.25f});
}

Vec3 DayCycle::moon_direction() const noexcept {
    const Vec3 sun = sun_direction();
    return Vec3{-sun.x, -sun.y, -sun.z};
}

std::vector<Vec3> star_directions(std::size_t count, std::uint32_t seed) {
    std::vector<Vec3> stars;
    stars.reserve(count);
    constexpr float kGoldenAngle = 2.39996323f;
    const auto hash01 = [seed](std::size_t i, std::uint32_t salt) noexcept {
        std::uint32_t h = seed ^ (salt * 0x9E3779B9u) ^
                          (static_cast<std::uint32_t>(i) * 0x85EBCA6Bu);
        h ^= h >> 16u;
        h *= 0x7FEB352Du;
        h ^= h >> 15u;
        return static_cast<float>(h >> 8u) * (1.0f / 16777216.0f);
    };
    for (std::size_t i = 0; i < count; ++i) {
        const float y = 1.0f - (static_cast<float>(i) + 0.5f) *
                                   (2.0f / static_cast<float>(count));
        const float radius = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const float phi = static_cast<float>(i) * kGoldenAngle +
                          (hash01(i, 1u) - 0.5f) * 0.35f;
        stars.push_back(
            normalized(Vec3{radius * std::cos(phi), y, radius * std::sin(phi)}));
    }
    return stars;
}

int DayCycle::hour_of_day() const noexcept {
    return minute_of_day() / 60;
}

int DayCycle::minute_of_day() const noexcept {
    const float minutes = 360.0f + phase * 1440.0f;  // phase 0 == 06:00
    float wrapped = std::fmod(minutes, 1440.0f);
    if (wrapped < 0.0f) {
        wrapped += 1440.0f;
    }
    return static_cast<int>(wrapped);
}

}  // namespace cubestead::engine
