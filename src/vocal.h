// Recorded voices: a WAV read, and auto-tune, which finds the pitch sung and moves it to the nearest note of a key.
#pragma once

#include "song.h"

namespace studio
{
    // Any WAV or Ogg as mono at kRate.
    bool readAudio(const std::string& path, std::vector<short>& mono, std::string& why);

    // key 0 to 11 (C to B); scale "major", "minor" or "chromatic"; strength 0 to 1; glide how slowly it moves to the
    // note, 0 at once (the robot effect) to 1.
    std::vector<short> autotune(const std::vector<short>& mono, int key, const std::string& scale, float strength, float glide);

    // The pitch at a point, in Hz; 0 where there is none.
    float pitchAt(const std::vector<short>& mono, size_t at);

    // The pitch moved by so much (2 is an octave up) at each step of kPitchHop frames; pitch is what was found there.
    constexpr size_t kPitchHop = 480;
    std::vector<short> shiftPitch(const std::vector<short>& mono, const std::vector<float>& pitch, const std::vector<float>& ratio);

    // A recording put on a track of its own, starting so many units in.
    int addClip(Song& song, const std::string& name, std::vector<short> mono, u32 start);
}
