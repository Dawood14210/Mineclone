#pragma once

// A free-flying camera (the M0 "free camera").
//
// Orientation convention (matches raylib's right-handed, +Y-up world):
//   * yaw   = 0 looks along -Z, yaw = +90 looks along +X.
//   * pitch = 0 is horizontal, positive pitch looks up.
//   * pitch is clamped to (-89, 89) degrees so the camera never flips.
//
// This class knows nothing about raylib or input devices. The game layer
// reads the mouse/keyboard, fills a FreeCameraInput, and converts the result
// to a raylib Camera3D when drawing.

#include "vec3.hpp"

namespace cubestead::engine {

// One frame of movement intent, in camera-relative terms.
struct FreeCameraInput {
    bool forward = false;
    bool back = false;
    bool left = false;
    bool right = false;
    bool up = false;
    bool down = false;
    bool sprint = false;
};

class FreeCamera {
public:
    FreeCamera() = default;

    FreeCamera(Vec3 position, float yaw_degrees, float pitch_degrees,
               float fov_degrees = 75.0f);

    [[nodiscard]] Vec3 position() const noexcept { return position_; }
    [[nodiscard]] float yaw_degrees() const noexcept { return yaw_degrees_; }
    [[nodiscard]] float pitch_degrees() const noexcept { return pitch_degrees_; }
    [[nodiscard]] float fov_degrees() const noexcept { return fov_degrees_; }

    void set_position(Vec3 position) noexcept { position_ = position; }
    void set_fov_degrees(float fov_degrees) noexcept;

    // Adds rotation (degrees) and re-applies the yaw wrap / pitch clamp.
    void add_rotation(float delta_yaw_degrees, float delta_pitch_degrees) noexcept;

    // Unit vectors derived from yaw/pitch.
    [[nodiscard]] Vec3 forward() const noexcept;
    [[nodiscard]] Vec3 right() const noexcept;
    // Camera-local up (perpendicular to forward/right). Tilts back when
    // pitching, unlike the world up vector. Used for frustum construction.
    [[nodiscard]] Vec3 up() const noexcept;

    // Moves by `input` for `delta_seconds`. Diagonal movement is normalized
    // so it is not faster than straight movement.
    void update(const FreeCameraInput& input, float delta_seconds) noexcept;

    [[nodiscard]] float move_speed() const noexcept { return move_speed_; }
    void set_move_speed(float speed) noexcept { move_speed_ = speed; }
    [[nodiscard]] float sprint_multiplier() const noexcept { return sprint_multiplier_; }
    void set_sprint_multiplier(float multiplier) noexcept { sprint_multiplier_ = multiplier; }

private:
    Vec3 position_{0.0f, 2.0f, 6.0f};
    float yaw_degrees_ = 0.0f;
    float pitch_degrees_ = 0.0f;
    float fov_degrees_ = 75.0f;
    float move_speed_ = 10.0f;        // blocks per second
    float sprint_multiplier_ = 3.0f;
};

}  // namespace cubestead::engine
