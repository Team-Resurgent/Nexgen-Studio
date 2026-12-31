// A singer track: a DiffSinger voicebank (CHiAKi) sings the track's notes and their words. The voicebank is the user's
// own copy, never bundled, and Python runs it (singer/chiaki.py), so a line takes a while: it is made once, kept with
// the track like a flock's line, and made again when the notes, the words or the tempo change.
#pragma once

#include <string>
#include <vector>

#include "song.h"

namespace studio
{
    inline constexpr const char* kSingers[] = { "chiaki" };
    inline constexpr u32 kSingerCount = 1;
    // The voicebank's terms require this wherever a song with her is shown or published.
    inline constexpr const char* kSingerCredit = "Vocal: CHiAKi (DiffSinger), https://chiaki.ch";

    // Where the voicebank is looked for; empty if it is nowhere.
    std::string singerBank();
    // What the line depends on: the notes, their words, the tempo and the length.
    nx::u64 singerKey(const Song& song, const Track& track);
    // The track's line, stereo, the loop's length. False if it couldn't be sung: singerProblem says why.
    bool sing(const Song& song, const Track& track, std::vector<float>& stereo);
    // Why the last line could not be sung, or a word about it (words it guessed at); empty if all was well.
    std::string singerProblem();
    std::string singerRemark();
}
