// The built-in sounds: synths made as they play, drums made once into samples, and singers made of formants: a buzzing
// or breathing source through the resonances a throat and mouth have for each vowel.
#pragma once

#include "song.h"

#include <vector>

namespace studio
{
    extern const char* const kSynths[];
    extern const u32 kSynthCount;
    extern const char* const kDrums[];
    extern const u32 kDrumCount;
    extern const char* const kVoices[];
    extern const u32 kVoiceCount;

    // The waves a synth can be made of; an oscillator beside the main one has the first four.
    extern const char* const kWaves[];
    extern const u32 kWaveCount;

    // A slider of the sound editor.
    struct SoundKnob
    {
        const char* name;
        float low, high;
        const char* about;
    };
    extern const SoundKnob kSynthKnobs[], kDrumKnobs[];
    extern const u32 kSynthKnobCount, kDrumKnobCount;
    // A synth's or drum's knob: as it has been turned, else as its preset has it.
    float soundKnob(const Instrument& instrument, const std::string& name);
    // Turned; a drum's sample is made again.
    void setSoundKnob(Instrument& instrument, const std::string& name, float value);

    // Sets an instrument to be one of them; false if there is none of that name.
    bool setPreset(Instrument& instrument, const std::string& kind, const std::string& preset);
    // A drum's sample made from its preset.
    void makeDrum(Instrument& instrument);

    // A state-variable filter, stable at any setting.
    struct Svf
    {
        float ic1 = 0, ic2 = 0, a1 = 0, a2 = 0, a3 = 0, k = 1;
        void set(float cutoff, float q);
        void run(float v, float& low, float& band, float& high)
        {
            const float v3 = v - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2 * v1 - ic1;
            ic2 = 2 * v2 - ic2;
            low = v2;
            band = v1;
            high = v - k * v1 - v2;
        }
        float low(float v) { float l, b, h; run(v, l, b, h); return l; }
        float band(float v) { float l, b, h; run(v, l, b, h); return b; }
        float high(float v) { float l, b, h; run(v, l, b, h); return h; }
    };

    // One note of a synth or a singer as it plays.
    struct SynthVoice
    {
        double phase[7] = {}, sub = 0, mod = 0, second = 0, third = 0;
        std::vector<float> ring;    // a plucked string's
        u32 at = 0;
        float last = 0;
        float env = 0, fromRelease = 0, released = 0;
        u32 age = 0;         // frames
        u32 noise = 0x12345;
        Svf filter, formant[5], air;
        float white()
        {
            noise ^= noise << 13;
            noise ^= noise >> 17;
            noise ^= noise << 5;
            return static_cast<float>(noise) / 2147483648.0f - 1.0f;
        }
    };

    // Adds so many frames of the note into mono, the key lasting held frames from its start. False once it has died away.
    bool renderSynth(SynthVoice& voice, const Instrument& instrument, float key, float velocity, const std::string& lyric,
                     u32 held, float* mono, u32 frames);
}
