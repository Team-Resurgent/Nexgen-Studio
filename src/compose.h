// The tune helper: a whole tune of a chosen type written from rules and chance (no AI, nothing learned from anyone's
// songs), or one part of it written again. The same seed writes the same tune.
#pragma once

#include <functional>
#include <string>

#include "song.h"

namespace studio
{
    inline constexpr const char* kStyles[] = { "eurodance", "house", "ballad", "lofi", "chiptune", "lullaby", "acid", "trance", "techno", "drum and bass", "synthwave", "trap", "pop", "rock", "disco", "funk", "reggae", "hip hop", "club", "edm", "progressive", "ambient", "big beat", "blood rave", "bongo flava", "bossa nova", "bounce", "breakbeat", "burundi", "celtic", "cinematic", "country", "cyberpunk", "darksynth", "future bass", "garage", "goa", "hard house", "hardstyle", "italo", "jazz", "jungle", "keygen", "liquid", "metal", "music box", "orchestral", "phonk", "piano", "string quartet", "rave", "reggaeton", "uplifting", "vaporwave" };
    inline constexpr u32 kStyleCount = 54;
    // The types by family, as the window lists them.
    struct StyleFamily
    {
        const char* name;
        const char* styles[20];         // ended by a null
    };
    inline constexpr StyleFamily kFamilies[] = {
        { "Dance", { "eurodance", "house", "club", "edm", "progressive", "trance", "uplifting", "techno", "acid", "hard house", "hardstyle", "rave", "blood rave", "goa", "garage", "italo", "disco", "future bass", "bounce" } },
        { "Breaks", { "drum and bass", "liquid", "jungle", "breakbeat", "big beat" } },
        { "Street & world", { "hip hop", "trap", "phonk", "funk", "reggae", "reggaeton", "bongo flava", "burundi" } },
        { "Chill", { "lofi", "vaporwave", "ambient", "bossa nova", "jazz" } },
        { "Synth", { "synthwave", "darksynth", "cyberpunk", "chiptune", "keygen" } },
        { "Band", { "pop", "rock", "metal", "country", "celtic" } },
        { "Calm & classical", { "ballad", "lullaby", "piano", "music box", "orchestral", "string quartet", "cinematic" } },
    };
    inline constexpr u32 kBeatCount = 3;        // drum beats to a type
    inline constexpr const char* kTuneParts[] = { "drums", "bass", "chords", "melody" };

    struct Tune
    {
        std::string style;          // one of kStyles; empty for the one nearest the song's tempo
        std::string part;           // one of kTuneParts to write that alone; empty for all, tempo and length too
        u32 seed = 1;
        float busy = 0.5f;          // 0 sparse to 1 full: notes in the tune and the bass
        float jumps = 0.3f;         // 0 step by step to 1 leaping
        int bars = 8;
        int beat = -1;              // which of the type's drum beats; -1 by the seed
        int root = -1;              // the key's note, 0 C to 11 B; -1 by the seed
        bool sections = false;      // a whole song: intro, verses, choruses, bridge, outro, each a pattern (bars ignored)
    };

    const char* beatName(const std::string& style, u32 beat);
    // Words made a vocal: a track "vocal" for the singer, with a tune written to fit their syllables over the song's
    // chords, and the melody track muted. Lines go under [verse], [chorus] or [bridge] (verse if under none); each
    // line is two bars. A song without sections takes the lines in turn. syllables says how many a word has.
    bool singWords(Song& song, const std::string& words, u32 seed, const std::string& singer,
                   const std::function<int(const std::string&)>& syllables, std::string& said);
    // A word's syllables by its letters, for one no dictionary knows.
    int guessSyllables(const std::string& word);
    // Writes into the tracks kick, snare, hat, bass, chords and melody (made if they are not there); other tracks are
    // left alone. A part written alone follows the key and chords the song already has. False with why in said.
    bool compose(Song& song, const Tune& tune, std::string& said);
}
