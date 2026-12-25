#pragma once

// Held-block viewmodel animation (P2 extra): pure per-frame logic for
// the block shown at the bottom-right of the camera. The pose blends
// a rest position with walk bobbing (phase advances with distance
// travelled while grounded, in step with the footstep cadence),
// breathing idle-sway, and a chop swing on trigger_swing() (fired by
// break/place edits). The app turns the pose into a textured cube via
// camera-space offsets (see main.cpp's draw_viewmodel).

namespace cubestead::game {

struct ViewmodelPose {
    float right_offset = 0.55f;    // camera-right placement (blocks)
    float down_offset = -0.52f;    // camera-down placement (negative up)
    float forward_offset = 0.95f;  // ahead of the eye
    float bob_right = 0.0f;        // added walk sway (right)
    float bob_up = 0.0f;           // added walk bounce (up)
    float swing_angle_degrees = 0.0f;  // chop rotation about camera-right
    float swing_forward = 0.0f;        // push-out during the chop
};

class ViewmodelAnimator {
public:
    static constexpr float kBobRadiansPerBlock = 2.8f;  // ~1 cycle / 2.24 blocks
    static constexpr float kSwingDurationSeconds = 0.28f;

    // Advances bob phase by distance travelled (grounded only) and the
    // swing on its timeline. `horizontal_speed` in blocks/second.
    void update(float dt, float horizontal_speed, bool grounded) noexcept;

    // Starts (or restarts) the break/place chop swing.
    void trigger_swing() noexcept { swing_t_ = 0.0f; }

    // Current pose; `time_seconds` drives only the idle breathing sway.
    [[nodiscard]] ViewmodelPose pose(float time_seconds) const noexcept;

    [[nodiscard]] float bob_phase() const noexcept { return bob_phase_; }
    [[nodiscard]] float swing_t() const noexcept { return swing_t_; }

private:
    float bob_phase_ = 0.0f;
    float bob_amount_ = 0.0f;  // eased 0..1 walk-bob blend
    float swing_t_ = 1.0f;     // >= 1 means idle (no swing)
};

}  // namespace cubestead::game
