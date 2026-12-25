#include "sfx.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <vector>

namespace cubestead::game {
namespace {

// Builds a mono 16-bit Wave of filtered noise bursts. `smoothing` is the
// one-pole low-pass coefficient blend (1 = raw white noise, small = muffled
// rumble); `decay` is the exponential envelope rate in 1/seconds. A 3 ms
// linear attack avoids clicks. The Wave's sample buffer is malloc'd (RL_MALLOC)
// for UnloadWave; LoadSoundFromWave copies it into the audio stream.
[[nodiscard]] Wave make_noise_wave(float seconds, float decay, float smoothing,
                                   float amplitude) {
    constexpr unsigned int kSampleRate = 22050u;
    Wave wave{};
    wave.sampleRate = kSampleRate;
    wave.sampleSize = 16u;
    wave.channels = 1u;
    wave.frameCount = static_cast<unsigned int>(seconds * static_cast<float>(kSampleRate));
    auto* samples =
        static_cast<std::int16_t*>(RL_MALLOC(wave.frameCount * sizeof(std::int16_t)));
    if (samples == nullptr) {
        wave.frameCount = 0u;
        return wave;
    }

    std::mt19937 rng(std::random_device{}());
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    float filtered = 0.0f;
    for (unsigned int i = 0; i < wave.frameCount; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        filtered += smoothing * (noise(rng) - filtered);
        const float attack = t < 0.003f ? t / 0.003f : 1.0f;
        const float envelope = std::exp(-decay * t) * attack * amplitude;
        float value = filtered * envelope;
        if (value > 1.0f) {
            value = 1.0f;
        } else if (value < -1.0f) {
            value = -1.0f;
        }
        samples[i] = static_cast<std::int16_t>(value * 32767.0f);
    }
    wave.data = samples;
    return wave;
}

// Uploads a malloc'd Wave as a Sound and frees the CPU buffer
// (LoadSoundFromWave copies the samples). Empty waves yield a null Sound.
[[nodiscard]] Sound load_from_wave(Wave wave) {  // by value: consumed
    if (wave.frameCount == 0u) {
        return Sound{};
    }
    Sound sound = LoadSoundFromWave(wave);
    UnloadWave(wave);
    return sound;
}

[[nodiscard]] Sound load_burst(float seconds, float decay, float smoothing,
                               float amplitude) {
    Wave wave = make_noise_wave(seconds, decay, smoothing, amplitude);
    return load_from_wave(wave);
}

inline constexpr float kTwoPi = 6.283185307179586f;

// Seamless looping bed: one-pole lowpassed noise (plus a raw-noise mix
// for airiness) with slow amplitude wander (LFO), peak-normalized. The
// first `fade` samples crossfade toward the continuation past the loop
// point, so wrapping from the last sample back to the first is click-free.
[[nodiscard]] Wave make_loop_wave(float seconds, float smoothing, float lfo_hz,
                                  float lfo_depth, float raw_mix,
                                  float amplitude) {
    constexpr unsigned int kSampleRate = 22050u;
    Wave wave{};
    wave.sampleRate = kSampleRate;
    wave.sampleSize = 16u;
    wave.channels = 1u;
    const unsigned int frames =
        static_cast<unsigned int>(seconds * static_cast<float>(kSampleRate));
    const unsigned int fade = std::min(frames / 4u, kSampleRate * 3u / 4u);
    const unsigned int total = frames + fade;

    std::vector<float> raw(total, 0.0f);
    std::mt19937 rng(std::random_device{}());
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    float filtered = 0.0f;
    float peak = 0.0f;
    for (unsigned int i = 0; i < total; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = noise(rng);
        filtered += smoothing * (white - filtered);
        const float lfo = 1.0f - lfo_depth * 0.5f +
                          lfo_depth * 0.5f * std::sin(kTwoPi * lfo_hz * t);
        const float value = (filtered + raw_mix * white) * lfo;
        raw[i] = value;
        if (i < frames) {
            peak = std::max(peak, std::fabs(value));
        }
    }
    if (peak <= 0.0f) {
        peak = 1.0f;
    }

    auto* samples =
        static_cast<std::int16_t*>(RL_MALLOC(frames * sizeof(std::int16_t)));
    if (samples == nullptr) {
        wave.frameCount = 0u;
        return wave;
    }
    const float scale = amplitude * 32767.0f / peak;
    for (unsigned int i = 0; i < frames; ++i) {
        float value = raw[i];
        if (i < fade) {
            const float w = static_cast<float>(i) / static_cast<float>(fade);
            value = raw[frames + i] * (1.0f - w) + raw[i] * w;
        }
        value = std::clamp(value * scale / 32767.0f, -1.0f, 1.0f);
        samples[i] = static_cast<std::int16_t>(value * 32767.0f);
    }
    wave.frameCount = frames;
    wave.data = samples;
    return wave;
}

// One birdsong chirp: sine with a 2400->3400->2700 Hz glide, fast tremolo,
// and an asymmetric envelope.
[[nodiscard]] Wave make_chirp_wave() {
    constexpr unsigned int kSampleRate = 22050u;
    constexpr float kSeconds = 0.24f;
    Wave wave{};
    wave.sampleRate = kSampleRate;
    wave.sampleSize = 16u;
    wave.channels = 1u;
    wave.frameCount =
        static_cast<unsigned int>(kSeconds * static_cast<float>(kSampleRate));
    auto* samples =
        static_cast<std::int16_t*>(RL_MALLOC(wave.frameCount * sizeof(std::int16_t)));
    if (samples == nullptr) {
        wave.frameCount = 0u;
        return wave;
    }
    float phase = 0.0f;
    for (unsigned int i = 0; i < wave.frameCount; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float p = t / kSeconds;
        const float freq = p < 0.4f ? 2400.0f + 1000.0f * (p / 0.4f)
                                    : 3400.0f - 700.0f * ((p - 0.4f) / 0.6f);
        phase += kTwoPi * freq / static_cast<float>(kSampleRate);
        const float envelope =
            p < 0.12f ? p / 0.12f : std::exp(-(p - 0.12f) * 5.0f);
        const float tremolo = 0.8f + 0.2f * std::sin(kTwoPi * 27.0f * t);
        const float value = std::sin(phase) * envelope * tremolo * 0.55f;
        samples[i] = static_cast<std::int16_t>(value * 32767.0f);
    }
    wave.data = samples;
    return wave;
}

[[nodiscard]] float jitter(float lo, float hi) {
    static thread_local std::mt19937 rng(std::random_device{}());
    std::uniform_real_distribution<float> dist(lo, hi);
    return dist(rng);
}

}  // namespace

SoundBank::SoundBank() {
    owns_device_ = !IsAudioDeviceReady();
    if (owns_device_) {
        InitAudioDevice();
    }
    ready_ = IsAudioDeviceReady();
    if (!ready_) {
        return;  // silent no-op bank (e.g. no audio hardware)
    }
    break_sound_ = load_burst(/*seconds=*/0.20f, /*decay=*/20.0f,
                              /*smoothing=*/0.55f, /*amplitude=*/0.85f);
    place_sound_ = load_burst(/*seconds=*/0.09f, /*decay=*/42.0f,
                              /*smoothing=*/0.80f, /*amplitude=*/0.70f);
    step_sound_ = load_burst(/*seconds=*/0.11f, /*decay=*/28.0f,
                             /*smoothing=*/0.35f, /*amplitude=*/0.50f);
    land_sound_ = load_burst(/*seconds=*/0.16f, /*decay=*/16.0f,
                             /*smoothing=*/0.18f, /*amplitude=*/0.9f);
    chirp_sound_ = load_from_wave(make_chirp_wave());
    // Wind: deep muffled rumble with slow gusts. Water: brighter noise
    // with a gentle lapping swell (~0.45 Hz).
    wind_sound_ = load_from_wave(make_loop_wave(
        /*seconds=*/4.0f, /*smoothing=*/0.05f, /*lfo_hz=*/0.13f,
        /*lfo_depth=*/0.55f, /*raw_mix=*/0.12f, /*amplitude=*/0.9f));
    water_sound_ = load_from_wave(make_loop_wave(
        /*seconds=*/3.0f, /*smoothing=*/0.28f, /*lfo_hz=*/0.45f,
        /*lfo_depth=*/0.65f, /*raw_mix=*/0.25f, /*amplitude=*/0.8f));
    // Rain: brighter, denser hiss than the water lap.
    rain_sound_ = load_from_wave(make_loop_wave(
        /*seconds=*/3.5f, /*smoothing=*/0.42f, /*lfo_hz=*/0.35f,
        /*lfo_depth=*/0.35f, /*raw_mix=*/0.5f, /*amplitude=*/0.85f));
}

SoundBank::~SoundBank() {
    if (ready_) {
        UnloadSound(break_sound_);
        UnloadSound(place_sound_);
        UnloadSound(step_sound_);
        UnloadSound(chirp_sound_);
        UnloadSound(land_sound_);
        UnloadSound(wind_sound_);
        UnloadSound(water_sound_);
        UnloadSound(rain_sound_);
    }
    if (owns_device_) {
        CloseAudioDevice();
    }
}

void SoundBank::play(Sound sound, float volume) {
    if (!ready_) {
        return;
    }
    SetSoundPitch(sound, jitter(0.92f, 1.08f));
    SetSoundVolume(sound, volume * jitter(0.9f, 1.1f));
    PlaySound(sound);
}

void SoundBank::play_break() {
    play(break_sound_, 0.9f);
}

void SoundBank::play_place() {
    play(place_sound_, 0.8f);
}

void SoundBank::play_step() {
    play(step_sound_, 0.5f);
}

void SoundBank::play_chirp() {
    play(chirp_sound_, 0.5f);
}

void SoundBank::play_land(float strength01) {
    play(land_sound_,
         0.35f + 0.55f * std::clamp(strength01, 0.0f, 1.0f));
}

void SoundBank::play_mine_tick() {
    play(place_sound_, 0.3f);  // short thock reads as a mining tick
}

void SoundBank::set_wind_volume(float volume) {
    wind_volume_ = std::clamp(volume, 0.0f, 1.0f);
    if (!ready_) {
        return;
    }
    SetSoundVolume(wind_sound_, wind_volume_ * 0.85f);
    if (wind_volume_ > 0.002f && !IsSoundPlaying(wind_sound_)) {
        PlaySound(wind_sound_);
    }
}

void SoundBank::set_water_volume(float volume) {
    water_volume_ = std::clamp(volume, 0.0f, 1.0f);
    if (!ready_) {
        return;
    }
    SetSoundVolume(water_sound_, water_volume_ * 0.9f);
    if (water_volume_ > 0.002f && !IsSoundPlaying(water_sound_)) {
        PlaySound(water_sound_);
    }
}

void SoundBank::set_rain_volume(float volume) {
    rain_volume_ = std::clamp(volume, 0.0f, 1.0f);
    if (!ready_) {
        return;
    }
    SetSoundVolume(rain_sound_, rain_volume_ * 0.8f);
    if (rain_volume_ > 0.002f && !IsSoundPlaying(rain_sound_)) {
        PlaySound(rain_sound_);
    }
}

void SoundBank::update_ambient() {
    if (!ready_) {
        return;
    }
    if (wind_volume_ > 0.002f && !IsSoundPlaying(wind_sound_)) {
        PlaySound(wind_sound_);
    }
    if (water_volume_ > 0.002f && !IsSoundPlaying(water_sound_)) {
        PlaySound(water_sound_);
    }
    if (rain_volume_ > 0.002f && !IsSoundPlaying(rain_sound_)) {
        PlaySound(rain_sound_);
    }
}

}  // namespace cubestead::game
