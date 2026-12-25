#include "viewmodel.hpp"

#include <algorithm>
#include <cmath>

namespace cubestead::game {
namespace {

inline constexpr float kPi = 3.14159265358979323846f;

[[nodiscard]] float approach(float current, float target, float dt,
                             float rate) noexcept {
    const float blend = 1.0f - std::exp(-rate * dt);
    return current + (target - current) * blend;
}

}  // namespace

void ViewmodelAnimator::update(float dt, float horizontal_speed,
                               bool grounded) noexcept {
    if (!(dt > 0.0f) || !std::isfinite(dt)) {
        return;
    }

    const bool walking = grounded && horizontal_speed > 0.5f;
    if (grounded) {
        bob_phase_ += horizontal_speed * dt * kBobRadiansPerBlock;
    }
    bob_amount_ = approach(bob_amount_, walking ? 1.0f : 0.0f, dt,
                           /*rate=*/6.0f);

    if (swing_t_ < 1.0f) {
        swing_t_ += dt / kSwingDurationSeconds;
    }
}

ViewmodelPose ViewmodelAnimator::pose(float time_seconds) const noexcept {
    ViewmodelPose pose;

    // Walk bob: up-bounce twice per step cycle, side sway once.
    pose.bob_up = std::fabs(std::sin(bob_phase_)) * 0.055f * bob_amount_;
    pose.bob_right = std::sin(bob_phase_) * 0.03f * bob_amount_;

    // Idle breathing sway (only time-dependent term).
    pose.right_offset += std::sin(time_seconds * 1.3f) * 0.008f;
    pose.down_offset += std::sin(time_seconds * 1.7f) * 0.006f;

    // Chop swing: positive angle tips the block's top forward/down.
    const float swing = swing_t_ >= 1.0f
                            ? 0.0f
                            : std::sin(kPi * std::clamp(swing_t_, 0.0f, 1.0f));
    pose.swing_angle_degrees = swing * 38.0f;
    pose.swing_forward = swing * 0.12f;

    return pose;
}

}  // namespace cubestead::game
