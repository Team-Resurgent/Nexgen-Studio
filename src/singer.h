// A singer track: a DiffSinger voicebank (CHiAKi), or our own models that learned from it (nexgen), sings the track's
// notes and their words. The voicebank is the user's own copy, never bundled, and Python runs it (singer/chiaki.py,
// singer/nexgen.py), so a line takes a while: it is made once, kept with
// the track like a flock's line, and made again when the notes, the words or the tempo change.
#pragma once

#include <string>
#include <vector>

#include "song.h"

namespace studio
{
    inline constexpr const char* kSingers[] = { "chiaki", "nexgen" };
    inline constexpr u32 kSingerCount = 2;
    // The voicebank's terms require this wherever a song with her is shown or published.
    inline constexpr const char* kSingerCredit = "Vocal: CHiAKi (DiffSinger), https://chiaki.ch";
    // Our voice learned from hers, which her terms let be used for research and without charge only.
    inline constexpr const char* kNexgenCredit = "Vocal: Nexgen voice, learned from CHiAKi (DiffSinger), https://chiaki.ch - non-commercial use only";
    inline const char* singerCredit(const std::string& preset) { return preset == "nexgen" ? kNexgenCredit : kSingerCredit; }

    // The pronouncing dictionary, where the user puts it; it may not be there.
    std::string singerDictionary();
    // The lyrics the tune helper sings, a file to write them in (made with an example if it is not there).
    std::string singerWords();
    // A word's syllables: the dictionary's, or a guess by its letters.
    int wordSyllables(const std::string& word);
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
