#pragma once

// Frames-per-second counter based on an exponential moving average (EMA) of
// frame times. A raw "frames in the last second" counter jumps around; an EMA
// is smoother and is what the HUD displays. Pure logic - no raylib - so it is
// unit-testable headlessly. The game layer feeds it GetFrameTime() each frame
// and draws format() with raylib text.

#include <cstdint>
#include <string>

namespace cubestead::engine {

class FpsCounter {
public:
    // smoothing in (0, 1]: higher = reacts faster, lower = smoother.
    explicit FpsCounter(double smoothing = 0.1) noexcept;

    // Records one frame. Non-positive or non-finite times are ignored.
    void add_frame(double delta_seconds) noexcept;

    void reset() noexcept;

    [[nodiscard]] double fps() const noexcept;
    [[nodiscard]] double frame_time_ms() const noexcept;
    [[nodiscard]] std::uint64_t frames() const noexcept { return frames_; }

    // e.g. "FPS: 60 (16.7 ms)" - ready to hand to a text draw call.
    [[nodiscard]] std::string format() const;

private:
    double smoothing_ = 0.1;
    double smoothed_dt_seconds_ = 0.0;
    bool has_sample_ = false;
    std::uint64_t frames_ = 0;
};

}  // namespace cubestead::engine
