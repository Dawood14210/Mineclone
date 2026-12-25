#include "free_camera.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace cubestead::engine {
namespace {

constexpr float kMaxPitchDegrees = 89.0f;
constexpr float kMinFovDegrees = 1.0f;
constexpr float kMaxFovDegrees = 179.0f;

[[nodiscard]] float degrees_to_radians(float degrees) noexcept {
    return degrees * (std::numbers::pi_v<float> / 180.0f);
}

// Wraps an angle into [-180, 180).
[[nodiscard]] float wrap_degrees(float degrees) noexcept {
    float wrapped = std::fmod(degrees + 180.0f, 360.0f);
    if (wrapped < 0.0f) {
        wrapped += 360.0f;
    }
    return wrapped - 180.0f;
}

[[nodiscard]] float clamp_pitch(float pitch_degrees) noexcept {
    return std::clamp(pitch_degrees, -kMaxPitchDegrees, kMaxPitchDegrees);
}

[[nodiscard]] float clamp_fov(float fov_degrees) noexcept {
    return std::clamp(fov_degrees, kMinFovDegrees, kMaxFovDegrees);
}

}  // namespace

FreeCamera::FreeCamera(Vec3 position, float yaw_degrees, float pitch_degrees,
                       float fov_degrees)
    : position_(position),
      yaw_degrees_(wrap_degrees(yaw_degrees)),
      pitch_degrees_(clamp_pitch(pitch_degrees)),
      fov_degrees_(clamp_fov(fov_degrees)) {}

void FreeCamera::set_fov_degrees(float fov_degrees) noexcept {
    fov_degrees_ = clamp_fov(fov_degrees);
}

void FreeCamera::add_rotation(float delta_yaw_degrees,
                              float delta_pitch_degrees) noexcept {
    yaw_degrees_ = wrap_degrees(yaw_degrees_ + delta_yaw_degrees);
    pitch_degrees_ = clamp_pitch(pitch_degrees_ + delta_pitch_degrees);
}

Vec3 FreeCamera::forward() const noexcept {
    const float yaw = degrees_to_radians(yaw_degrees_);
    const float pitch = degrees_to_radians(pitch_degrees_);
    const float cos_pitch = std::cos(pitch);
    return Vec3{
        std::sin(yaw) * cos_pitch,
        std::sin(pitch),
        -std::cos(yaw) * cos_pitch,
    };
}

Vec3 FreeCamera::right() const noexcept {
    // forward x world-up. At pitch = +/-89 this is still well defined
    // (forward is never exactly vertical), and the result stays horizontal.
    return normalized(cross(forward(), Vec3{0.0f, 1.0f, 0.0f}));
}

Vec3 FreeCamera::up() const noexcept {
    // right x forward: perpendicular to both, tilting with pitch.
    return normalized(cross(right(), forward()));
}

void FreeCamera::update(const FreeCameraInput& input, float delta_seconds) noexcept {
    if (!(delta_seconds > 0.0f) || !std::isfinite(delta_seconds)) {
        return;
    }

    Vec3 wish{};
    if (input.forward) {
        wish += forward();
    }
    if (input.back) {
        wish -= forward();
    }
    if (input.right) {
        wish += right();
    }
    if (input.left) {
        wish -= right();
    }
    if (input.up) {
        wish += Vec3{0.0f, 1.0f, 0.0f};
    }
    if (input.down) {
        wish += Vec3{0.0f, -1.0f, 0.0f};
    }
    if (length_squared(wish) <= 0.0f) {
        return;
    }

    const float speed = input.sprint ? move_speed_ * sprint_multiplier_ : move_speed_;
    position_ += normalized(wish) * (speed * delta_seconds);
}

}  // namespace cubestead::engine
