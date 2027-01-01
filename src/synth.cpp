#include "synth.h"

#include "gpusynth.h"
#include "swarm.h"
#include "singer.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace studio
{
    const char* const kSynths[] = { "piano", "epiano", "bass", "sub", "808", "acid", "reese", "pluck", "lead", "square",
                                    "supersaw", "pad", "strings", "organ", "bell", "chip", "brass", "flute",
                                    "3osc", "fm", "guitar", "harp", "drawbar", "wobble", "wind" };
    const u32 kSynthCount = sizeof(kSynths) / sizeof(kSynths[0]);
    const char* const kDrums[] = { "kick", "snare", "clap", "hat", "openhat", "crash", "ride", "tom", "rim", "shaker", "cowbell", "conga", "boom" };
    const u32 kDrumCount = sizeof(kDrums) / sizeof(kDrums[0]);
    const char* const kVoices[] = { "soprano", "alto", "tenor", "bass", "child", "choir", "robot", "whisper" };
    const u32 kVoiceCount = sizeof(kVoices) / sizeof(kVoices[0]);
    const char* const kWaves[] = { "saw", "square", "triangle", "sine", "fm", "string", "organ", "noise" };
    const u32 kWaveCount = sizeof(kWaves) / sizeof(kWaves[0]);
    const SoundKnob kSynthKnobs[] = {
        { "wave", 0, 7, "the sound it starts from: four plain waves, FM, a plucked string, organ harmonics or noise" },
        { "attack", 0.001f, 2, "seconds to come in" },
        { "decay", 0.02f, 3, "seconds to fall to where it holds" },
        { "sustain", 0, 1, "how loud a held note stays" },
        { "release", 0.01f, 3, "seconds to die away once let go" },
        { "cutoff", 60, 18000, "the filter: lower is duller" },
        { "env", 0, 6, "octaves the filter opens by at the start of a note" },
        { "resonance", 0.5f, 8, "how much the filter rings at its cutoff" },
        { "drive", 0, 4, "distortion" },
        { "voices", 1, 7, "copies of the main oscillator, for thickness" },
        { "detune", 0, 60, "how far out of tune the copies are (needs voices above 1)" },
        { "sub", 0, 1, "a sine an octave down" },
        { "vibrato", 0, 0.6f, "the pitch wavering" },
        { "fm ratio", 0.5f, 14, "wave fm: the modulator's pitch against the note's" },
        { "fm depth", 0, 8, "wave fm: how hard it modulates" },
        { "damping", 0, 1, "wave string: how quickly the brightness goes" },
        { "harmonic 2", 0, 1, "wave organ: an octave up" },
        { "harmonic 3", 0, 1, "wave organ: an octave and a fifth up" },
        { "harmonic 4", 0, 1, "wave organ: two octaves up" },
        { "osc2 wave", 0, 3, "a second oscillator's wave" },
        { "osc2 pitch", -24, 24, "its pitch, semitones from the note" },
        { "osc2 level", 0, 1, "how loud it is; 0 is off" },
        { "osc3 wave", 0, 3, "a third oscillator's wave" },
        { "osc3 pitch", -24, 24, "its pitch, semitones from the note" },
        { "osc3 level", 0, 1, "how loud it is; 0 is off" },
        { "noise", 0, 1, "breath and hiss mixed in" },
        { "lfo rate", 0.1f, 12, "how fast the filter wobbles, times a second" },
        { "lfo depth", 0, 3, "how far it wobbles, octaves; 0 is off" },
        { "level", 0.05f, 1, "how loud" },
    };
    const u32 kSynthKnobCount = sizeof(kSynthKnobs) / sizeof(kSynthKnobs[0]);
    const SoundKnob kDrumKnobs[] = {
        { "pitch", -24, 24, "semitones up or down" },
        { "length", 0.25f, 4, "how long it rings" },
        { "drive", 0, 1, "distortion" },
        { "tone", 200, 20000, "lower is duller" },
    };
    const u32 kDrumKnobCount = sizeof(kDrumKnobs) / sizeof(kDrumKnobs[0]);

    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        double hz(float key) { return 440.0 * pow(2.0, (key - 69) / 12.0); }

        enum Wave { Saw, Square, Triangle, Sine, Fm, Plucked, Organ, Noise };

        struct Preset
        {
            const char* name;
            Wave wave;
            int unison;
            float detune;       // cents
            float sub;          // a sine an octave down
            float cutoff;       // Hz
            float envelope;     // octaves the cutoff opens by, falling over the decay
            float q;
            float attack, decay, sustain, release;
            float drive, vibrato, fmRatio, fmDepth, level;
            // What the later ones use; the rest leave them off.
            float wave2 = 0, pitch2 = 0, level2 = 0, wave3 = 0, pitch3 = 0, level3 = 0;
            float noise = 0, lfoRate = 4, lfoDepth = 0, damping = 0.4f, h2 = 0.5f, h3 = 0.3f, h4 = 0.2f;
        };

        const Preset kPresets[] = {
            // name      wave      n  cents sub   cutoff env  q     a       d     s     r     drv  vib   ratio depth level
            { "piano",    Fm,       1, 0,    0,    9000,  0,   0.7f, 0.002f, 1.4f, 0.0f, 0.25f, 0,  0,    1,    2.2f, 0.42f },
            { "epiano",   Fm,       1, 0,    0,    7000,  0,   0.7f, 0.003f, 1.8f, 0.2f, 0.3f,  0,  0,    14,   0.7f, 0.38f },
            { "bass",     Saw,      2, 6,    0.6f, 350,   3.0f, 1.2f, 0.003f, 0.25f, 0.7f, 0.06f, 1.5f, 0, 0,   0,    0.4f },
            { "sub",      Sine,     1, 0,    0,    4000,  0,   0.7f, 0.004f, 0.2f, 1.0f, 0.06f, 0,  0,    0,    0,    0.55f },
            { "808",      Sine,     1, 0,    0,    3000,  0,   0.7f, 0.002f, 1.2f, 0.0f, 0.15f, 2.5f, 0,  0,    0,    0.6f },
            { "acid",     Saw,      1, 0,    0,    300,   4.0f, 6.0f, 0.002f, 0.18f, 0.3f, 0.05f, 2.0f, 0, 0,  0,    0.3f },
            { "reese",    Saw,      3, 22,   0.4f, 700,   0,   0.9f, 0.01f,  0.3f, 1.0f, 0.1f,  2.0f, 0,  0,    0,    0.32f },
            { "pluck",    Saw,      3, 9,    0,    500,   4.0f, 1.4f, 0.002f, 0.35f, 0.0f, 0.2f,  0,  0,    0,    0,    0.36f },
            { "lead",     Saw,      3, 12,   0.2f, 3200,  1.0f, 1.1f, 0.006f, 0.3f, 0.75f, 0.12f, 0,  0.18f, 0,   0,    0.3f },
            { "square",   Square,   2, 5,    0,    4500,  0,   0.8f, 0.004f, 0.2f, 0.7f, 0.08f, 0,  0.15f, 0,   0,    0.22f },
            { "supersaw", Saw,      7, 24,   0.25f, 6500, 0.5f, 0.8f, 0.01f, 0.4f, 0.8f, 0.2f,  0,  0,    0,    0,    0.3f },
            { "pad",      Saw,      5, 18,   0.3f, 1500,  0.8f, 0.8f, 0.35f, 1.0f, 0.8f, 0.7f,  0,  0.06f, 0,   0,    0.24f },
            { "strings",  Saw,      5, 14,   0,    3200,  0,   0.7f, 0.18f,  0.5f, 0.85f, 0.4f,  0,  0.14f, 0,  0,    0.24f },
            { "organ",    Fm,       3, 3,    0.5f, 8000,  0,   0.7f, 0.006f, 0.1f, 1.0f, 0.06f, 0,  0.04f, 2,   0.9f, 0.24f },
            { "bell",     Fm,       1, 0,    0,    12000, 0,   0.7f, 0.001f, 2.2f, 0.0f, 0.8f,  0,  0,    3.5f, 3.0f, 0.3f },
            { "chip",     Square,   1, 0,    0,    14000, 0,   0.7f, 0.001f, 0.1f, 0.8f, 0.02f, 0,  0,    0,    0,    0.2f },
            { "brass",    Saw,      3, 8,    0,    700,   2.2f, 0.9f, 0.05f, 0.3f, 0.8f, 0.12f, 0,  0.1f, 0,    0,    0.28f },
            { "flute",    Triangle, 1, 0,    0,    3500,  0,   0.7f, 0.06f,  0.2f, 0.9f, 0.12f, 0,  0.2f, 0,    0,    0.38f },
            { "3osc",     Saw,      1, 0,    0,    4000,  1.0f, 0.9f, 0.005f, 0.4f, 0.7f, 0.15f, 0, 0,    0,    0,    0.24f, 1, -12, 0.7f, 0, 7, 0.4f },
            { "fm",       Fm,       1, 0,    0,    12000, 0,   0.7f, 0.003f, 0.8f, 0.5f, 0.2f,  0,  0,    2,    4.0f, 0.3f },
            { "guitar",   Plucked,  1, 0,    0,    6000,  0,   0.7f, 0.001f, 1.5f, 1.0f, 0.2f,  0,  0,    0,    0,    0.5f },
            { "harp",     Plucked,  1, 0,    0,    12000, 0,   0.7f, 0.001f, 2.0f, 1.0f, 0.6f,  0,  0,    0,    0,    0.45f, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0.1f },
            { "drawbar",  Organ,    1, 0,    0,    9000,  0,   0.7f, 0.006f, 0.1f, 1.0f, 0.06f, 0,  0.04f, 0,   0,    0.35f },
            { "wobble",   Saw,      2, 10,   0.5f, 500,   0,   4.0f, 0.005f, 0.3f, 1.0f, 0.08f, 1.5f, 0,  0,    0,    0.3f, 0, 0, 0, 0, 0, 0, 0, 4, 2.5f },
            { "wind",     Noise,    1, 0,    0,    900,   1.0f, 3.0f, 0.4f,  1.0f, 0.7f, 0.6f,  0,  0,    0,    0,    0.4f, 0, 0, 0, 0, 0, 0, 0, 0.3f, 1.0f },
        };

        const Preset* presetOf(const std::string& name)
        {
            for (const Preset& p : kPresets)
                if (name == p.name) return &p;
            return &kPresets[0];
        }

        // A preset's value for each of the editor's knobs, in their order.
        void presetKnobs(const Preset& p, float* k)
        {
            const float v[] = { static_cast<float>(p.wave), p.attack, p.decay, p.sustain, p.release, p.cutoff, p.envelope, p.q, p.drive,
                                static_cast<float>(p.unison), p.detune, p.sub, p.vibrato,
                                // (One turned to fm from another wave still has something to modulate with.)
                                p.wave == Fm ? p.fmRatio : 2.0f, p.wave == Fm ? p.fmDepth : 2.0f, p.damping, p.h2, p.h3, p.h4,
                                p.wave2, p.pitch2, p.level2, p.wave3, p.pitch3, p.level3, p.noise, p.lfoRate, p.lfoDepth, p.level };
            memcpy(k, v, sizeof(v));
        }

        int synthKnob(const std::string& name)
        {
            for (u32 i = 0; i < kSynthKnobCount; i++)
                if (name == kSynthKnobs[i].name) return static_cast<int>(i);
            return -1;
        }

        float turnedKnob(const Instrument& in, const char* name, float otherwise)
        {
            for (const Param& p : in.knobs)
                if (p.name == name) return p.value;
            return otherwise;
        }

        float blep(double t, double dt)
        {
            if (t < dt) { const double a = t / dt; return static_cast<float>(a + a - a * a - 1); }
            if (t > 1 - dt) { const double a = (t - 1) / dt; return static_cast<float>(a * a + a + a + 1); }
            return 0;
        }

        float saw(double phase, double dt) { return static_cast<float>(2 * phase - 1) - blep(phase, dt); }

        float oscillate(Wave wave, double phase, double dt)
        {
            switch (wave)
            {
            case Saw: return saw(phase, dt);
            case Square: return (phase < 0.5 ? 1.0f : -1.0f) + blep(phase, dt) - blep(fmod(phase + 0.5, 1.0), dt);
            case Triangle: return static_cast<float>(1 - 4 * fabs(phase - 0.5));
            default: return static_cast<float>(sin(2 * kPi * phase));
            }
        }

        // The loudness of a note now: rising, falling to where it holds, and dying away once let go.
        float envelope(SynthVoice& v, float attack, float decay, float sustain, float release, u32 held)
        {
            const float t = static_cast<float>(v.age) / kRate;
            float e = t < attack ? t / attack : sustain + (1 - sustain) * expf(-(t - attack) * 4.0f / std::max(0.005f, decay));
            if (v.age >= held)
            {
                if (v.age == held || v.released == 0) v.fromRelease = v.age == 0 ? 1 : v.env;
                v.released += 1.0f / kRate;
                e = v.fromRelease * std::max(0.0f, 1 - v.released / std::max(0.003f, release));
            }
            v.env = e;
            return e;
        }

        // --- Singing ---

        struct Vowel { float freq[5]; float db[5]; float width[5]; };
        // Soprano, alto, tenor, bass; each a, e, i, o, u: the resonances singers have.
        const Vowel kVowels[4][5] = {
            { { { 800, 1150, 2900, 3900, 4950 }, { 0, -6, -32, -20, -50 }, { 80, 90, 120, 130, 140 } },
              { { 350, 2000, 2800, 3600, 4950 }, { 0, -20, -15, -40, -56 }, { 60, 100, 120, 150, 200 } },
              { { 270, 2140, 2950, 3900, 4950 }, { 0, -12, -26, -26, -44 }, { 60, 90, 100, 120, 120 } },
              { { 450, 800, 2830, 3800, 4950 }, { 0, -11, -22, -22, -50 }, { 70, 80, 100, 130, 135 } },
              { { 325, 700, 2700, 3800, 4950 }, { 0, -16, -35, -40, -60 }, { 50, 60, 170, 180, 200 } } },
            { { { 800, 1150, 2800, 3500, 4950 }, { 0, -4, -20, -36, -60 }, { 80, 90, 120, 130, 140 } },
              { { 400, 1600, 2700, 3300, 4950 }, { 0, -24, -30, -35, -60 }, { 60, 80, 120, 150, 200 } },
              { { 350, 1700, 2700, 3700, 4950 }, { 0, -20, -30, -36, -60 }, { 50, 100, 120, 150, 200 } },
              { { 450, 800, 2830, 3500, 4950 }, { 0, -9, -16, -28, -55 }, { 70, 80, 100, 130, 135 } },
              { { 325, 700, 2530, 3500, 4950 }, { 0, -12, -30, -40, -64 }, { 50, 60, 170, 180, 200 } } },
            { { { 650, 1080, 2650, 2900, 3250 }, { 0, -6, -7, -8, -22 }, { 80, 90, 120, 130, 140 } },
              { { 400, 1700, 2600, 3200, 3580 }, { 0, -14, -12, -14, -20 }, { 70, 80, 100, 120, 120 } },
              { { 290, 1870, 2800, 3250, 3540 }, { 0, -15, -18, -20, -30 }, { 40, 90, 100, 120, 120 } },
              { { 400, 800, 2600, 2800, 3000 }, { 0, -10, -12, -12, -26 }, { 40, 80, 100, 120, 120 } },
              { { 350, 600, 2700, 2900, 3300 }, { 0, -20, -17, -14, -26 }, { 40, 60, 100, 120, 120 } } },
            { { { 600, 1040, 2250, 2450, 2750 }, { 0, -7, -9, -9, -20 }, { 60, 70, 110, 120, 130 } },
              { { 400, 1620, 2400, 2800, 3100 }, { 0, -12, -9, -12, -18 }, { 40, 80, 100, 120, 120 } },
              { { 250, 1750, 2600, 3050, 3340 }, { 0, -30, -16, -22, -28 }, { 60, 90, 100, 120, 120 } },
              { { 400, 750, 2400, 2600, 2900 }, { 0, -11, -21, -20, -40 }, { 40, 80, 100, 120, 120 } },
              { { 350, 600, 2400, 2675, 2950 }, { 0, -20, -32, -28, -36 }, { 40, 80, 100, 120, 120 } } } };

        // A syllable as it is sung: the consonant it starts with, its vowel (which may move to another), and the one it
        // ends with. Spelled roughly as English is.
        struct Syllable { char onset = 0; int vowel = 0, to = 0; char coda = 0; };

        Syllable spell(const std::string& lyric)
        {
            std::string s;
            for (char c : lyric)
                if ((c | 32) >= 'a' && (c | 32) <= 'z') s += static_cast<char>(c | 32);
            Syllable y;
            if (s.empty()) return y;
            auto isVowel = [](char c) { return c && strchr("aeiou", c); };
            size_t i = 0;
            if (s.compare(0, 2, "sh") == 0 || s.compare(0, 2, "ch") == 0) { y.onset = 'S'; i = 2; }
            else if (s.compare(0, 2, "th") == 0) { y.onset = 'f'; i = 2; }
            else if (!isVowel(s[0]) && !(s[0] == 'y' && s.size() == 1)) { y.onset = s[0]; i = 1; }
            while (i < s.size() && !isVowel(s[i]) && s[i] != 'y') i++;   // a cluster's later letters are passed over
            std::string v;
            while (i < s.size() && (isVowel(s[i]) || (s[i] == 'y' && (v.size() || s.find_first_of("aeiou", i) == std::string::npos)) || (s[i] == 'w' && v == "o"))) v += s[i++];
            std::string rest = s.substr(std::min(i, s.size()));
            if (rest.compare(0, 2, "gh") == 0) { if (v == "i") v = "ai"; rest = rest.substr(2); }
            const bool silentE = rest.size() == 2 && rest[1] == 'e' && !isVowel(rest[0]);
            if (!rest.empty()) y.coda = rest.compare(0, 2, "sh") == 0 ? 'S' : rest.back() == 'e' && rest.size() > 1 ? rest[rest.size() - 2] : rest.back();
            enum { A, E, I, O, U };
            auto set = [&](int a, int b) { y.vowel = a; y.to = b; };
            if (v == "ee" || v == "ea" || v == "ie") set(I, I);
            else if (v == "oo" || v == "ue" || v == "ew") set(U, U);
            else if (v == "ai" || v == "ay" || v == "ei" || v == "ey") set(E, I);
            else if (v == "oi" || v == "oy") set(O, I);
            else if (v == "ou" || v == "ow") set(A, U);
            else if (v == "oa" || v == "oh") set(O, U);
            else if (v == "y") set(y.coda ? I : A, I);
            else if (v.empty()) set(A, A);
            else
            {
                const int one = v[0] == 'e' ? E : v[0] == 'i' ? I : v[0] == 'o' ? O : v[0] == 'u' ? U : A;
                if (silentE && one == A) set(E, I);
                else if (silentE && one == I) set(A, I);
                else if (silentE && one == O) set(O, U);
                else set(one, one);
            }
            if (y.coda && (strchr("aeiouhwy", y.coda))) y.coda = 0;
            return y;
        }

        bool renderVoice(SynthVoice& v, const Instrument& in, float key, float velocity, const std::string& lyric,
                         u32 held, float* mono, u32 frames)
        {
            const std::string& type = in.preset;
            const bool robot = type == "robot", whisper = type == "whisper", choir = type == "choir", child = type == "child";
            int who = type == "soprano" || child ? 0 : type == "alto" ? 1 : type == "bass" ? 3 : 2;
            if (choir) who = key >= 72 ? 0 : key >= 62 ? 1 : key >= 50 ? 2 : 3;
            const float scale = child ? 1.18f : 1.0f;
            const Syllable y = spell(lyric);
            const float release = std::max(0.02f, in.release);
            const u32 onset = y.onset ? static_cast<u32>(0.07f * kRate) : 0;

            float gain[5] = {};
            for (u32 i = 0; i < frames; i++, v.age++)
            {
                const float e = envelope(v, robot ? 0.01f : 0.05f, 0.3f, 0.9f, release, held);
                if (v.age >= held && v.released >= release) return false;
                const float t = static_cast<float>(v.age) / kRate;
                // Every 64 frames the mouth moves: its resonances set afresh.
                if (v.age % 64 == 0 || i == 0)
                {
                    const float through = held > 0 ? std::min(1.0f, static_cast<float>(v.age) / held) : 1.0f;
                    const float moving = std::max(0.0f, std::min(1.0f, (through - 0.55f) / 0.35f));
                    const Vowel& a = kVowels[who][y.vowel];
                    const Vowel& b = kVowels[who][y.to];
                    // Gliding in from where the consonant leaves the mouth.
                    const float into = std::max(0.0f, 1 - t / 0.11f);
                    float from1 = a.freq[0], from2 = a.freq[1];
                    if (y.onset == 'l') { from1 = 350; from2 = 1100; }
                    else if (y.onset == 'r') { from1 = 420; from2 = 1300; }
                    else if (y.onset == 'w') { from1 = 320; from2 = 650; }
                    else if (y.onset == 'y') { from1 = 280; from2 = 2200; }
                    else if (y.onset == 'm' || y.onset == 'b' || y.onset == 'p') { from1 = 250; from2 = 800; }
                    else if (y.onset == 'n' || y.onset == 'd' || y.onset == 't') { from1 = 250; from2 = 1700; }
                    else if (y.onset == 'g' || y.onset == 'k') { from1 = 250; from2 = 2000; }
                    const bool hum = (y.onset == 'm' || y.onset == 'n') && v.age < onset;
                    const bool closing = y.coda && held > onset && v.age + static_cast<u32>(0.08f * kRate) > held;
                    for (int f = 0; f < 5; f++)
                    {
                        float freq = a.freq[f] + (b.freq[f] - a.freq[f]) * moving;
                        if (f == 0) freq += (from1 - freq) * into;
                        if (f == 1) freq += (from2 - freq) * into;
                        float db = a.db[f] + (b.db[f] - a.db[f]) * moving;
                        if (hum) { if (f == 0) freq = 260; db -= f * 12.0f; }
                        if (closing && (y.coda == 'm' || y.coda == 'n' || y.coda == 'g')) { if (f == 0) freq = 260; db -= f * 10.0f; }
                        const float width = a.width[f] + (b.width[f] - a.width[f]) * moving;
                        freq *= scale;
                        v.formant[f].set(freq, freq / (width * (whisper ? 2.0f : 1.0f)));
                        gain[f] = powf(10.0f, db / 20.0f) * v.formant[f].k;   // the band's peak made 1
                    }
                }
                // The source: the folds' buzz, its vibrato coming in after a moment, and breath.
                const float vib = robot ? 0 : 0.35f * std::min(1.0f, std::max(0.0f, t - 0.18f) / 0.3f) * static_cast<float>(sin(2 * kPi * 5.4 * t));
                float source = 0;
                if (!whisper)
                {
                    const int singers = choir ? 4 : 1;
                    for (int s = 0; s < singers; s++)
                    {
                        const float off = choir ? (s - 1.5f) * 0.11f + 0.08f * static_cast<float>(sin(2 * kPi * (0.7 + 0.3 * s) * t + s)) : 0;
                        const double dt = hz(key + vib * (choir ? 0.6f + 0.2f * s : 1) + off) / kRate;
                        double& p = v.phase[s];
                        p += dt;
                        if (p >= 1) p -= 1;
                        source += robot ? oscillate(Square, p, dt) * 0.5f : saw(p, dt);
                    }
                    if (choir) source *= 0.4f;
                    if (!robot) source = v.air.low(source) * 1.6f + v.white() * 0.012f;
                }
                if (whisper) source = v.white() * 0.5f;
                if (v.age == 0) v.air.set(static_cast<float>(std::min(6000.0, hz(key) * 8)), 0.6f);
                float out = 0;
                for (int f = 0; f < 5; f++) out += v.formant[f].band(source) * gain[f];
                // A vowel comes in under its consonant.
                float voiced = 1;
                if (onset && strchr("sSfhtkp", y.onset)) voiced = v.age < onset ? 0.0f : std::min(1.0f, (v.age - onset) / (0.02f * kRate));
                out *= voiced;
                // The consonants that are noise.
                auto hiss = [&](char c, float& freq, float& q, float& loud) {
                    switch (c)
                    {
                    case 's': case 'z': case 'c': case 'x': freq = 7000; q = 2.5f; loud = 0.35f; return true;
                    case 'S': case 'j': freq = 2800; q = 2.0f; loud = 0.4f; return true;
                    case 'f': case 'v': freq = 4500; q = 0.6f; loud = 0.16f; return true;
                    case 'h': freq = 1500; q = 0.7f; loud = 0.2f; return true;
                    case 't': case 'd': freq = 4500; q = 1.2f; loud = 0.5f; return true;
                    case 'k': case 'q': case 'g': freq = 2000; q = 2.0f; loud = 0.6f; return true;
                    case 'p': case 'b': freq = 800; q = 0.8f; loud = 0.5f; return true;
                    default: return false;
                    }
                };
                float freq, q, loud;
                const float white = v.white();
                if (v.age < onset && hiss(y.onset, freq, q, loud))
                {
                    if (v.age == 0) v.filter.set(freq, q);
                    const bool stop = strchr("tdkqgpb", y.onset) != nullptr;
                    const float shape = stop ? expf(-t * 90) : std::min(1.0f, t / 0.015f) * std::min(1.0f, (onset - v.age) / (0.02f * kRate));
                    out += v.filter.band(white) * loud * shape;
                }
                else if (y.coda && v.age + static_cast<u32>(0.06f * kRate) > held && v.age < held + static_cast<u32>(0.05f * kRate) && hiss(y.coda, freq, q, loud))
                {
                    v.filter.set(freq, q);
                    out += v.filter.band(white) * loud * 0.8f;
                }
                mono[i] += out * e * velocity * in.gain * (whisper ? 1.6f : 0.75f);
            }
            return true;
        }
    }

    float soundKnob(const Instrument& in, const std::string& name)
    {
        // The envelope is the instrument's own, turned or not.
        if (in.kind == "synth")
        {
            if (name == "attack") return in.attack;
            if (name == "decay") return in.decay;
            if (name == "sustain") return in.sustain;
            if (name == "release") return in.release;
        }
        for (const Param& p : in.knobs)
            if (p.name == name) return p.value;
        if (in.kind == "drum") return name == "length" ? 1.0f : name == "tone" ? 20000.0f : 0.0f;
        float k[sizeof(kSynthKnobs) / sizeof(kSynthKnobs[0])];
        presetKnobs(*presetOf(in.preset), k);
        const int at = synthKnob(name);
        return at < 0 ? 0.0f : k[at];
    }

    void setSoundKnob(Instrument& in, const std::string& name, float value)
    {
        const SoundKnob* knobs = in.kind == "drum" ? kDrumKnobs : kSynthKnobs;
        const u32 count = in.kind == "drum" ? kDrumKnobCount : kSynthKnobCount;
        const SoundKnob* knob = nullptr;
        for (u32 i = 0; i < count; i++)
            if (name == knobs[i].name) knob = &knobs[i];
        if (!knob || (in.kind != "drum" && in.kind != "synth")) return;
        value = std::max(knob->low, std::min(knob->high, value));
        // A wave and a count of voices are whole numbers.
        if (name.find("wave") != std::string::npos || name == "voices") value = floorf(value + 0.5f);
        if (in.kind == "synth" && name == "attack") in.attack = value;
        else if (in.kind == "synth" && name == "decay") in.decay = value;
        else if (in.kind == "synth" && name == "sustain") in.sustain = value;
        else if (in.kind == "synth" && name == "release") in.release = value;
        else
        {
            bool had = false;
            for (Param& p : in.knobs)
                if (p.name == name) { p.value = value; had = true; }
            if (!had) in.knobs.push_back({ name, value });
        }
        if (in.kind == "drum") makeDrum(in);
    }

    bool setPreset(Instrument& in, const std::string& kind, const std::string& preset)
    {
        auto among = [&](const char* const* list, u32 count) {
            for (u32 i = 0; i < count; i++)
                if (preset == list[i]) return true;
            return false;
        };
        if (kind == "swarm") return setSwarm(in, preset);
        if (kind == "singer")
        {
            // Sung as a whole line, not note by note (singer.h).
            if (!among(kSingers, kSingerCount)) return false;
            in.kind = kind;
            in.preset = preset;
            in.samples.clear();
            return true;
        }
        if (kind == "cloud" && among(kClouds, kCloudCount))
        {
            in.kind = kind;
            in.preset = preset;
            makeCloud(in);
            return true;
        }
        if (kind == "synth" && among(kSynths, kSynthCount))
        {
            in.knobs.clear();
            const Preset& p = *presetOf(preset);
            in.attack = p.attack;
            in.decay = p.decay;
            in.sustain = p.sustain;
            in.release = p.release;
        }
        else if (kind == "voice" && among(kVoices, kVoiceCount))
        {
            in.release = 0.12f;
        }
        else if (!(kind == "drum" && among(kDrums, kDrumCount)))
        {
            return false;
        }
        in.kind = kind;
        in.preset = preset;
        in.samples.clear();
        if (kind == "drum")
        {
            in.knobs.clear();
            makeDrum(in);
        }
        return true;
    }

    void makeDrum(Instrument& in)
    {
        const std::string& d = in.preset;
        const float seconds = d == "crash" ? 1.6f : d == "ride" ? 1.0f : d == "openhat" || d == "tom" || d == "kick" ? 0.45f : d == "snare" || d == "clap" || d == "conga" || d == "cowbell" ? 0.3f : d == "boom" ? 0.7f : 0.12f;
        const float tune = powf(2.0f, turnedKnob(in, "pitch", 0) / 12.0f);
        const float stretch = std::max(0.25f, std::min(4.0f, turnedKnob(in, "length", 1)));
        const float drive = turnedKnob(in, "drive", 0), tone = turnedKnob(in, "tone", 20000);
        const u32 n = static_cast<u32>(seconds * stretch * kRate);
        auto data = std::make_shared<std::vector<short>>(n);
        SynthVoice v;
        Svf a, b, dull;
        if (tone < 19999) dull.set(tone, 0.7f);
        double phase = 0, m[6] = {};
        static const double kMetal[6] = { 205.3, 304.4, 369.6, 522.7, 540.0, 800.0 };
        if (d == "snare") a.set(1800 * tune, 0.7f);
        else if (d == "clap") a.set(1300 * tune, 1.4f);
        else if (d == "shaker") a.set(6500 * tune, 2.0f);
        else if (d == "rim") a.set(1700 * tune, 8.0f);
        else if (d == "cowbell") a.set(800 * tune, 2.5f);
        else a.set((d == "ride" ? 5000.0f : 7500.0f) * tune, 0.8f);
        b.set(9000 * tune, 0.7f);
        for (u32 i = 0; i < n; i++)
        {
            const float t = static_cast<float>(i) / kRate / stretch;
            float out = 0;
            const float white = v.white();
            // Six squares that don't agree: a cymbal's metal.
            float metal = 0;
            for (int k = 0; k < 6; k++)
            {
                m[k] += kMetal[k] * tune * (d == "ride" ? 6.0 : 8.0) / kRate;
                m[k] -= floor(m[k]);
                metal += m[k] < 0.5 ? 1.0f : -1.0f;
            }
            metal /= 6;
            if (d == "kick")
            {
                phase += tune * (46 + 120 * exp(-t * 38)) / kRate;
                out = static_cast<float>(tanh(2.2 * sin(2 * kPi * phase))) * expf(-t * 8) + white * 0.25f * expf(-t * 400);
            }
            else if (d == "tom")
            {
                phase += tune * (95 + 70 * exp(-t * 20)) / kRate;
                out = static_cast<float>(sin(2 * kPi * phase)) * expf(-t * 9) + white * 0.1f * expf(-t * 60);
            }
            else if (d == "snare")
            {
                phase += tune * (180 + 60 * exp(-t * 60)) / kRate;
                out = static_cast<float>(sin(2 * kPi * phase)) * 0.6f * expf(-t * 22) + a.high(white) * 0.55f * expf(-t * 15);
            }
            else if (d == "clap")
            {
                const float claps = t < 0.033f ? expf(-fmodf(t, 0.011f) * 500) : expf(-(t - 0.033f) * 18);
                out = a.band(white) * 1.4f * claps;
            }
            else if (d == "boom")
            {
                // A hard kick: a long sine driven until it is nearly square.
                phase += tune * (48 + 190 * exp(-t * 28)) / kRate;
                out = static_cast<float>(tanh(7.0 * sin(2 * kPi * phase))) * expf(-t * 4.5f) + white * 0.2f * expf(-t * 300);
            }
            else if (d == "conga")
            {
                phase += tune * (210 + 40 * exp(-t * 80)) / kRate;
                out = static_cast<float>(sin(2 * kPi * phase) + 0.25 * sin(2 * kPi * phase * 1.59)) * expf(-t * 13) + white * 0.15f * expf(-t * 150);
            }
            else if (d == "cowbell")
            {
                m[0] += tune * 540.0 / kRate;
                m[1] += tune * 800.0 / kRate;
                out = a.band(static_cast<float>((fmod(m[0], 1.0) < 0.5 ? 1 : -1) + (fmod(m[1], 1.0) < 0.5 ? 1 : -1)) * 0.5f) * (0.5f * expf(-t * 60) + 0.5f * expf(-t * 9)) * 2;
            }
            else if (d == "shaker") out = a.band(white) * 0.9f * std::min(1.0f, t / 0.02f) * expf(-t * 35);
            else if (d == "rim") out = a.band(white) * 2.5f * expf(-t * 120);
            else
            {
                const float fall = d == "hat" ? 60.0f : d == "openhat" ? 9.0f : d == "crash" ? 3.0f : 4.0f;
                out = (a.high(metal) * 0.9f + b.high(white) * (d == "ride" ? 0.15f : 0.5f)) * expf(-t * fall) * (d == "crash" ? 0.7f : 0.8f);
                if (d == "ride") out += 0.15f * static_cast<float>(sin(2 * kPi * 3150 * tune * t)) * expf(-t * 3);
            }
            if (drive > 0) out = static_cast<float>(tanh((1 + drive * 8) * out) / tanh(1 + drive * 8));
            if (tone < 19999) out = dull.low(out);
            const float fade = std::min(1.0f, static_cast<float>(n - i) / 200.0f);
            (*data)[i] = static_cast<short>(std::max(-1.0f, std::min(1.0f, out * fade * 0.8f)) * 32767);
        }
        in.samples.clear();
        Sample s;
        s.data = data;
        in.samples.push_back(s);
        memset(in.map, 0, sizeof(in.map));
        in.attack = 0;
        in.sustain = 1;
        in.release = seconds * stretch;
    }

    bool renderSynth(SynthVoice& v, const Instrument& in, float key, float velocity, const std::string& lyric,
                     u32 held, float* mono, u32 frames)
    {
        if (in.kind == "voice") return renderVoice(v, in, key, velocity, lyric, held, mono, frames);
        float knob[sizeof(kSynthKnobs) / sizeof(kSynthKnobs[0])];
        presetKnobs(*presetOf(in.preset), knob);
        for (const Param& turned : in.knobs)
        {
            const int at = synthKnob(turned.name);
            if (at >= 0) knob[at] = turned.value;
        }
        auto of = [&](const char* name) { return knob[synthKnob(name)]; };
        const int wave = static_cast<int>(of("wave") + 0.5f);
        const int n = std::max(1, std::min(7, static_cast<int>(of("voices") + 0.5f)));
        const float detune = of("detune"), under = of("sub"), drive = of("drive"), vibrato = of("vibrato");
        const float cutoff = of("cutoff"), opening = of("env"), q = of("resonance"), level = of("level");
        const float ratio = of("fm ratio"), fmDepth = of("fm depth"), damping = of("damping");
        const float h2 = of("harmonic 2"), h3 = of("harmonic 3"), h4 = of("harmonic 4");
        const int wave2 = static_cast<int>(of("osc2 wave") + 0.5f), wave3 = static_cast<int>(of("osc3 wave") + 0.5f);
        const float level2 = of("osc2 level"), level3 = of("osc3 level"), hiss = of("noise");
        const double apart2 = pow(2.0, of("osc2 pitch") / 12.0), apart3 = pow(2.0, of("osc3 pitch") / 12.0);
        const float wobble = of("lfo rate"), wobbled = of("lfo depth");
        const float release = std::max(0.003f, in.release);
        const bool is808 = in.preset == "808";
        for (u32 i = 0; i < frames; i++, v.age++)
        {
            const float e = envelope(v, std::max(0.0005f, in.attack), in.decay, in.sustain, release, held);
            if (v.age >= held && v.released >= release) return false;
            if (v.age > kRate / 20 && e < 0.0001f && in.sustain <= 0) return false;
            const float t = static_cast<float>(v.age) / kRate;
            float k = key;
            if (vibrato > 0) k += vibrato * std::min(1.0f, std::max(0.0f, t - 0.25f) / 0.3f) * static_cast<float>(sin(2 * kPi * 5.2 * t));
            if (is808) k += 7 * expf(-t * 45);
            const double base = hz(k) / kRate;
            float out = 0;
            if (wave == Plucked)
            {
                // Karplus and Strong: a burst of noise going round a line as long as the wave, dulled each time.
                constexpr u32 kRing = 4096;
                const double period = std::max(2.0, std::min<double>(kRing - 2, 1.0 / base - damping * 0.5));
                if (v.ring.empty())
                {
                    v.ring.assign(kRing, 0.0f);
                    const u32 length = static_cast<u32>(period) + 2;
                    for (u32 j = 0; j < length; j++) v.ring[kRing - 1 - j] = v.white();
                }
                const double from = v.at + kRing - period;
                const u32 whole = static_cast<u32>(from);
                const float part = static_cast<float>(from - whole);
                const float y = v.ring[whole % kRing] * (1 - part) + v.ring[(whole + 1) % kRing] * part;
                v.ring[v.at] = (y * (1 - damping * 0.5f) + v.last * damping * 0.5f) * 0.997f;
                v.last = y;
                v.at = (v.at + 1) % kRing;
                out = y;
            }
            else if (wave == Noise) out = v.white();
            else if (wave == Fm)
            {
                v.mod += base * ratio;
                v.mod -= floor(v.mod);
                const float depth = fmDepth * (in.sustain >= 1 ? 1.0f : 0.15f + 0.85f * expf(-t * 5 / std::max(0.05f, in.decay)));
                const double bend = depth * sin(2 * kPi * v.mod);
                for (int u = 0; u < n; u++)
                {
                    const double dt = base * pow(2.0, (n > 1 ? (u * 2.0 / (n - 1) - 1) * detune : 0) / 1200);
                    v.phase[u] += dt;
                    v.phase[u] -= floor(v.phase[u]);
                    out += static_cast<float>(sin(2 * kPi * v.phase[u] + bend));
                }
                out /= sqrtf(static_cast<float>(n));
            }
            else
            {
                for (int u = 0; u < n; u++)
                {
                    const double dt = base * pow(2.0, (n > 1 ? (u * 2.0 / (n - 1) - 1) * detune : 0) / 1200);
                    if (v.age == 0) v.phase[u] = fmod(u * 0.381966, 1.0);
                    v.phase[u] += dt;
                    v.phase[u] -= floor(v.phase[u]);
                    if (wave == Organ)
                    {
                        const double at = 2 * kPi * v.phase[u];
                        float sum = static_cast<float>(sin(at));
                        if (dt * 2 < 0.5) sum += h2 * static_cast<float>(sin(at * 2));
                        if (dt * 3 < 0.5) sum += h3 * static_cast<float>(sin(at * 3));
                        if (dt * 4 < 0.5) sum += h4 * static_cast<float>(sin(at * 4));
                        out += sum / (1 + h2 + h3 + h4) * 1.4f;
                    }
                    else out += oscillate(static_cast<Wave>(wave), v.phase[u], dt);
                }
                out /= sqrtf(static_cast<float>(n));
            }
            auto beside = [&](double& phase, int shape, double apart, float loud) {
                if (loud <= 0) return;
                const double dt = std::min(0.45, base * apart);
                phase += dt;
                phase -= floor(phase);
                out += loud * oscillate(static_cast<Wave>(shape), phase, dt);
            };
            beside(v.second, wave2, apart2, level2);
            beside(v.third, wave3, apart3, level3);
            if (hiss > 0) out += hiss * v.white();
            if (under > 0)
            {
                v.sub += base * 0.5;
                v.sub -= floor(v.sub);
                out += under * static_cast<float>(sin(2 * kPi * v.sub));
            }
            if (drive > 0) out = static_cast<float>(tanh(drive * out) / tanh(drive));
            if (v.age % 16 == 0)
            {
                float open = opening * expf(-t * 4 / std::max(0.01f, in.decay));
                if (wobbled > 0) open += wobbled * static_cast<float>(sin(2 * kPi * wobble * t));
                v.filter.set(cutoff * powf(2.0f, open), q);
            }
            mono[i] += v.filter.low(out) * e * velocity * level * in.gain;
        }
        return true;
    }

    void Svf::set(float cutoff, float q)
    {
        const float g = tanf(static_cast<float>(kPi) * std::max(20.0f, std::min(cutoff, kRate * 0.45f)) / kRate);
        k = 1 / std::max(0.05f, q);
        a1 = 1 / (1 + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
}
