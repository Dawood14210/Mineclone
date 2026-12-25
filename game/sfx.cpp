#include "sfx.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <random>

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

[[nodiscard]] Sound load_burst(float seconds, float decay, float smoothing,
                               float amplitude) {
    Wave wave = make_noise_wave(seconds, decay, smoothing, amplitude);
    if (wave.frameCount == 0u) {
        return Sound{};
    }
    Sound sound = LoadSoundFromWave(wave);
    UnloadWave(wave);  // LoadSoundFromWave copied the samples
    return sound;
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
}

SoundBank::~SoundBank() {
    if (ready_) {
        UnloadSound(break_sound_);
        UnloadSound(place_sound_);
        UnloadSound(step_sound_);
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

}  // namespace cubestead::game
