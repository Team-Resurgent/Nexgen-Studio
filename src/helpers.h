// Writing helpers: the song's key and chords worked out from its notes, and parts written to go with them.
#pragma once

#include <string>
#include <vector>

#include "song.h"

namespace studio
{
    inline constexpr const char* kKeyNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    inline constexpr const char* kScaleNames[] = { "major", "minor", "dorian", "major pentatonic", "minor pentatonic" };
    inline constexpr u32 kScaleCount = 5;
    inline constexpr const char* kParts[] = { "melody", "bass", "chords", "arp" };

    struct Mode
    {
        int root = 0;      // 0 C to 11 B
        int scale = 0;     // into kScaleNames
    };

    struct Chord
    {
        int root = 0;
        std::vector<int> tones;    // semitones above the root
    };

    bool inScale(const Mode& mode, int key);
    // "C major", "A minor"...
    std::string modeName(const Mode& mode);
    std::string chordName(const Chord& chord);
    // "Am", "F", "G7", "Bdim", "Dsus4", "Cmaj7". False if it isn't one.
    bool parseChord(const std::string& text, Chord& chord);
    // The triad of the scale on the note at or under key; its notes, from there up.
    std::vector<int> chordOn(const Mode& mode, int key);

    // The major or minor key the notes sit best in, and a chord to each bar. Drums are left out, as is the track
    // skipped (the one about to be written); -1 for none. A song with no notes is in C.
    Mode guessKey(const Song& song, int skip);
    std::vector<Chord> guessChords(const Song& song, const Mode& mode, int skip);

    // A part ("melody", "bass", "chords" or "arp") over a chord to a bar, the chords going round for as long as it is.
    // The same seed writes the same part.
    std::vector<Note> writePart(const std::string& part, const Mode& mode, const std::vector<Chord>& chords, u32 bars, u32 seed);
}
