#pragma once

// Procedural sound effects (PRD P1): break, place, and footstep sounds
// synthesized at startup as short filtered-noise bursts — no audio files.
// Each play varies pitch/volume slightly so repeated steps/edits don't
// sound machine-identical. Ambient beds (P2 extra) are longer seamless
// loops — filtered-noise wind and lapping water, crossfaded at the loop
// point — driven by set_wind_volume/set_water_volume (0..1) and kept
// playing by update_ambient(); play_chirp() fires a swept-sine birdsong
// chirp. Volumes are decided by game/ambient.hpp's AmbientDirector.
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
    void play_chirp();  // birdsong chirp (ambient director trigger)
    void play_land(float strength01);  // landing thud, scaled by impact
    void play_mine_tick();             // crack-stage tick while mining

    // Ambient loop beds: set the target volume (starts the loop when
    // audible); call update_ambient() once per frame to restart any
    // loop that just ended.
    void set_wind_volume(float volume);
    void set_water_volume(float volume);
    void set_rain_volume(float volume);
    void update_ambient();

    [[nodiscard]] bool ready() const noexcept { return ready_; }

private:
    void play(Sound sound, float volume);

    Sound break_sound_{};
    Sound place_sound_{};
    Sound step_sound_{};
    Sound chirp_sound_{};
    Sound land_sound_{};
    Sound wind_sound_{};
    Sound water_sound_{};
    Sound rain_sound_{};
    float wind_volume_ = 0.0f;
    float water_volume_ = 0.0f;
    float rain_volume_ = 0.0f;
    bool ready_ = false;
    bool owns_device_ = false;
};

}  // namespace cubestead::game
