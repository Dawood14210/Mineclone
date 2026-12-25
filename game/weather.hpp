#pragma once

// Weather system (P2 extra): a seeded director cycling between clear
// skies and rain with randomized dwell times, easing `rain_amount`
// (0..1) toward its target so showers fade in/out instead of switching.
// Rain drops are a deterministic field of streaks around the camera
// cell (rebuilt per frame from seed + time, so motion is smooth and
// stateless) — the app expands them to camera-facing quads and gates
// them on open sky above the eye. Pure logic, headless-testable.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cubestead::game {

enum class WeatherKind { Clear, Rain };

class WeatherDirector {
public:
    explicit WeatherDirector(std::uint64_t seed = 0x11DEC0DE1234567ull) noexcept;

    void update(float dt) noexcept;

    [[nodiscard]] WeatherKind kind() const noexcept { return kind_; }
    [[nodiscard]] bool raining() const noexcept {
        return kind_ == WeatherKind::Rain;
    }
    // Eased 0 (bone dry) .. 1 (full rain) intensity.
    [[nodiscard]] float rain_amount() const noexcept { return amount_; }

private:
    [[nodiscard]] float next_float() noexcept;  // splitmix64, [0, 1)
    [[nodiscard]] float uniform(float lo, float hi) noexcept {
        return lo + (hi - lo) * next_float();
    }

    std::uint64_t rng_state_;
    WeatherKind kind_ = WeatherKind::Clear;
    float timer_ = 60.0f;  // seconds left in the current kind
    float amount_ = 0.0f;
};

struct RainDrop {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float intensity = 0.0f;  // 0..1 (amount x edge fade)
};

inline constexpr int kRainRadiusCells = 24;
inline constexpr float kRainTopOffset = 16.0f;    // streaks spawn this far above centre
inline constexpr float kRainFallHeight = 26.0f;   // fall cycle length (blocks)
inline constexpr float kRainFallSpeed = 22.0f;    // blocks/second

// Deterministic streak centres for the square of cells around
// (centre_x, centre_z) at `time_seconds`, falling from above
// `centre_y`. Empty when amount <= 0 or the sky is not exposed.
// Each cell contributes at most one drop (included with probability
// `amount` by hash), faded toward the field edge so borders dissolve.
[[nodiscard]] std::vector<RainDrop> build_rain_drops(std::uint32_t seed,
                                                     int centre_x, int centre_y,
                                                     int centre_z, float amount,
                                                     float time_seconds,
                                                     bool sky_exposed);

}  // namespace cubestead::game
