#pragma once

// Procedural sound effects (PRD P1): break, place, and footstep sounds
// synthesized at startup as short filtered-noise bursts — no audio files.
// Each play varies pitch/volume slightly so repeated steps/edits don't
// sound machine-identical.
//
// Owns the raylib audio device lifecycle: initializes it if needed and
// closes it on destruction. If no device is available (headless CI, no
// audio hardware), every play call is a safe no-op.
//
// Main thread only (raylib audio calls). This header is only compiled
// into the graphical app (CUBESTEAD_BUILD_APP=ON), like world_renderer.

#include <raylib.h>

namespace cubestead::game {

class SoundBank {
public:
    SoundBank();
    ~SoundBank();

    SoundBank(const SoundBank&) = delete;
    SoundBank& operator=(const SoundBank&) = delete;
    SoundBank(SoundBank&&) = delete;
    SoundBank& operator=(SoundBank&&) = delete;

    void play_break();  // block broken (crunchy burst)
    void play_place();  // block placed (short thock)
    void play_step();   // footstep while walking on the ground

    [[nodiscard]] bool ready() const noexcept { return ready_; }

private:
    void play(Sound sound, float volume);

    Sound break_sound_{};
    Sound place_sound_{};
    Sound step_sound_{};
    bool ready_ = false;
    bool owns_device_ = false;
};

}  // namespace cubestead::game
