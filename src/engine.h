// The studio's sound: the one renderer, which plays the song live and exports it, so that what is heard is what is made.
// Each track's notes go into a buffer of its own, through its effects, its fader and pan, and into the master.
#pragma once

#include "song.h"
#include "synth.h"

namespace studio
{
    struct EffectKind
    {
        const char* type;
        struct Knob { const char* name; float low, high, start; } knobs[5];
    };
    extern const EffectKind kEffects[];
    extern const u32 kEffectCount;
    const EffectKind* effectKind(const std::string& type);
    // With its knobs where they start.
    Effect newEffect(const std::string& type);

    class FlockStream;

    class Renderer
    {
    public:
        Renderer();
        ~Renderer();

        // Back to the start: every note and effect forgotten.
        void reset();
        // After the song's notes have changed as it plays: what sounds goes on, and the rest is found again.
        void resync(const Song& song);
        // To so many frames in.
        void seek(const Song& song, double frames);
        // Adds nothing before what it writes: so many stereo frames of the song from where it is, going round at its end.
        // master false leaves out the master's effects.
        void render(const Song& song, float* stereo, u32 frames, bool master = true);
        double position() const { return m_position; }
        // A section played round and round, in units; the end at or before the start for none (the whole song).
        u32 loopStart = 0, loopEnd = 0;
        float peak(size_t track) const;
        // The master gain: what brings the song to its loudness.
        float gain = 1;
        // The top rounded off under full scale.
        bool limit = true;
        // Flocks flown as they play, if the playing has that; an export hasn't.
        FlockStream* live = nullptr;

    private:
        struct Impl;
        Impl* m_impl;
        double m_position = 0;
    };

    struct Analysis
    {
        float lufs = -70, peak = -90;    // of the exported loop, dB
        float seam = 0;                  // the step from its last sample to its first
        float gain = 1;                  // what the master needs
        std::vector<float> trackPeaks;   // dB
    };

    // The loop as it is exported: round twice, the second kept, so that what rings past the end is heard at the start,
    // and brought to the song's loudness. Interleaved floats.
    std::vector<float> renderLoop(const Song& song, Analysis& analysis);
    // As it was imported: no effects, no master, no loudness, once through. For comparing with cook music render.
    std::vector<float> renderPlain(const Song& song);
    bool exportFile(const Song& song, const std::string& path, Analysis& analysis, std::string& why);   // .ogg or .wav
    std::string wavBytes(const std::vector<float>& stereo);
}
