#include "fps_counter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace cubestead::engine {

FpsCounter::FpsCounter(double smoothing) noexcept
    : smoothing_(std::clamp(smoothing, 0.001, 1.0)) {}

void FpsCounter::add_frame(double delta_seconds) noexcept {
    if (!(delta_seconds > 0.0) || !std::isfinite(delta_seconds)) {
        return;
    }
    ++frames_;
    if (!has_sample_) {
        smoothed_dt_seconds_ = delta_seconds;
        has_sample_ = true;
    } else {
        smoothed_dt_seconds_ += smoothing_ * (delta_seconds - smoothed_dt_seconds_);
    }
}

void FpsCounter::reset() noexcept {
    smoothed_dt_seconds_ = 0.0;
    has_sample_ = false;
    frames_ = 0;
}

double FpsCounter::fps() const noexcept {
    return has_sample_ ? 1.0 / smoothed_dt_seconds_ : 0.0;
}

double FpsCounter::frame_time_ms() const noexcept {
    return smoothed_dt_seconds_ * 1000.0;
}

std::string FpsCounter::format() const {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "FPS: %.0f (%.1f ms)", fps(), frame_time_ms());
    return std::string(buffer);
}

}  // namespace cubestead::engine
