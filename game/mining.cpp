#include "mining.hpp"

#include <algorithm>
#include <cmath>

namespace cubestead::game {

bool MiningTracker::update(float dt, bool held, const MineTarget& target) noexcept {
    if (!target.valid || !held || !(dt > 0.0f) || !std::isfinite(dt)) {
        // Idle/lost target: remember where we are, drop all progress.
        current_ = target;
        progress_seconds_ = 0.0f;
        needed_seconds_ =
            target.valid ? break_seconds(target.type) : 0.0f;
        return false;
    }

    if (!current_.same_cell(target)) {
        current_ = target;
        progress_seconds_ = 0.0f;
        needed_seconds_ = break_seconds(target.type);
    }

    if (needed_seconds_ <= 0.0f) {
        return true;  // instant block: breaks on the first held frame
    }

    progress_seconds_ += dt;
    if (progress_seconds_ >= needed_seconds_) {
        progress_seconds_ = 0.0f;  // next held frame starts the next block
        return true;
    }
    return false;
}

float MiningTracker::progress() const noexcept {
    if (needed_seconds_ <= 0.0f) {
        return 0.0f;
    }
    return std::clamp(progress_seconds_ / needed_seconds_, 0.0f, 1.0f);
}

int MiningTracker::crack_stage() const noexcept {
    if (needed_seconds_ <= 0.0f || progress_seconds_ <= 0.0f) {
        return -1;
    }
    const int stage = static_cast<int>(progress() *
                                       static_cast<float>(kCrackStageCount));
    return std::min(stage, kCrackStageCount - 1);
}

}  // namespace cubestead::game
