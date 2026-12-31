// Pad clouds: thousands of slightly detuned partials summed into a table that loops, on the graphics card where there
// is one (a Direct3D 11 compute shader, on a device of the studio's own) and on every core where there isn't. A table is
// made once, when the sound is chosen, and played as a sample: playing costs nothing more, and what is exported is what
// was heard.
#pragma once

#include "song.h"

namespace studio
{
    extern const char* const kClouds[];
    extern const u32 kCloudCount;

    // The instrument's tables made from its preset.
    void makeCloud(Instrument& instrument);

    // One partial: so many whole cycles a table, so the table's end meets its start.
    struct Partial
    {
        u32 cycles, phase;
        float amplitude;
        u32 unused;
    };
    constexpr u32 kCloudTable = 1u << 18;    // frames

    // The partials summed. False if asked of a card and there is none that will.
    bool sumPartials(const std::vector<Partial>& partials, std::vector<float>& into, bool onCard);
    // One voice of a flock over one block of frames: a sine whose pitch and loudness go straight from the block's start
    // to its end.
    struct Grain
    {
        float phase;            // radians at the start
        float w0, w1;           // radians a frame, at the start and the end
        float loud0, loud1;
        float left, right;
        float unused;
    };
    // blocks times voices grains, block by block, added into hop times blocks stereo frames.
    // streaming asks on a second device, so that what plays never waits for a table or a whole line being made.
    bool sumGrains(const std::vector<Grain>& grains, u32 voices, u32 blocks, u32 hop, float* stereo, bool onCard, bool streaming = false);

    // The card's name once it has been used; empty if tables have been made on the processor.
    std::string cloudCard();
}
