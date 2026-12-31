#include "helpers.h"

#include <algorithm>
#include <cmath>

namespace studio
{
    namespace
    {
        const std::vector<int> kSteps[kScaleCount] = {
            { 0, 2, 4, 5, 7, 9, 11 }, { 0, 2, 3, 5, 7, 8, 10 }, { 0, 2, 3, 5, 7, 9, 10 }, { 0, 2, 4, 7, 9 }, { 0, 3, 5, 7, 10 }
        };

        struct Random
        {
            u32 state;
            u32 next(u32 below)
            {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                return below ? state % below : 0;
            }
        };

        bool isDrum(const Song& song, const Track& t)
        {
            if (t.instrument >= song.instruments.size()) return true;
            const Instrument& in = song.instruments[t.instrument];
            return in.kind == "drum" || (in.kind == "sample" && in.preset.compare(0, 4, "128:") == 0);
        }

        // How long each of the twelve notes sounds between two points of the song.
        void weigh(const Song& song, int skip, u32 from, u32 to, float* weight, int& lowest)
        {
            lowest = 128;
            for (size_t i = 0; i < song.tracks.size(); i++)
            {
                const Track& t = song.tracks[i];
                if (static_cast<int>(i) == skip || isDrum(song, t)) continue;
                for (const Note& n : t.notes)
                {
                    const u32 a = std::max(from, n.start), b = std::min(to, n.start + n.length);
                    if (b <= a) continue;
                    const int key = static_cast<int>(std::floor(n.key + 0.5f));
                    weight[((key % 12) + 12) % 12] += static_cast<float>(b - a) / kBeat;
                    lowest = std::min(lowest, key);
                }
            }
        }

        // The key nearest to `near` that is one of the chord's notes.
        int chordTone(const Chord& c, int near)
        {
            for (int d = 0; d < 12; d++)
                for (int k : { near - d, near + d })
                    for (int tone : c.tones)
                        if ((k - c.root - tone) % 12 == 0) return k;
            return near;
        }

        // So many steps of the scale up or down from a key.
        int stepFrom(const Mode& mode, int key, int steps)
        {
            const int way = steps < 0 ? -1 : 1;
            for (int left = std::abs(steps), guard = 0; left > 0 && guard < 100; guard++)
            {
                key += way;
                if (inScale(mode, key)) left--;
            }
            return key;
        }
    }

    bool inScale(const Mode& mode, int key)
    {
        const int at = (((key - mode.root) % 12) + 12) % 12;
        const std::vector<int>& steps = kSteps[static_cast<u32>(mode.scale) % kScaleCount];
        return std::find(steps.begin(), steps.end(), at) != steps.end();
    }

    std::string modeName(const Mode& mode)
    {
        return std::string(kKeyNames[mode.root % 12]) + " " + kScaleNames[static_cast<u32>(mode.scale) % kScaleCount];
    }

    std::string chordName(const Chord& c)
    {
        std::string out = kKeyNames[c.root % 12];
        const auto has = [&](int t) { return std::find(c.tones.begin(), c.tones.end(), t) != c.tones.end(); };
        if (has(3) && has(6)) out += "dim";
        else if (has(3)) out += "m";
        else if (has(5) && !has(4)) out += "sus4";
        else if (has(2) && !has(4)) out += "sus2";
        if (has(11)) out += "maj7";
        else if (has(10)) out += "7";
        return out;
    }

    bool parseChord(const std::string& text, Chord& chord)
    {
        static const int kLetter[7] = { 9, 11, 0, 2, 4, 5, 7 };
        if (text.empty() || text[0] < 'A' || text[0] > 'G') return false;
        chord.root = kLetter[text[0] - 'A'];
        size_t i = 1;
        if (i < text.size() && (text[i] == '#' || text[i] == 'b')) chord.root = (chord.root + (text[i++] == '#' ? 1 : 11)) % 12;
        const std::string kind = text.substr(i);
        if (kind.empty()) chord.tones = { 0, 4, 7 };
        else if (kind == "m") chord.tones = { 0, 3, 7 };
        else if (kind == "7") chord.tones = { 0, 4, 7, 10 };
        else if (kind == "m7") chord.tones = { 0, 3, 7, 10 };
        else if (kind == "maj7") chord.tones = { 0, 4, 7, 11 };
        else if (kind == "dim") chord.tones = { 0, 3, 6 };
        else if (kind == "sus4") chord.tones = { 0, 5, 7 };
        else if (kind == "sus2") chord.tones = { 0, 2, 7 };
        else return false;
        return true;
    }

    std::vector<int> chordOn(const Mode& mode, int key)
    {
        // A pentatonic's chords are those of the seven-note scale it is taken from.
        Mode full = mode;
        if (full.scale == 3) full.scale = 0;
        if (full.scale == 4) full.scale = 1;
        while (!inScale(full, key)) key--;
        return { key, stepFrom(full, key, 2), stepFrom(full, key, 4) };
    }

    Mode guessKey(const Song& song, int skip)
    {
        float weight[12] = {};
        int lowest = 128;
        weigh(song, skip, 0, song.length, weight, lowest);
        // How much each degree belongs to a major and to a minor key.
        static const float kProfile[2][12] = {
            { 6.35f, 2.23f, 3.48f, 2.33f, 4.38f, 4.09f, 2.52f, 5.19f, 2.39f, 3.66f, 2.29f, 2.88f },
            { 6.33f, 2.68f, 3.52f, 5.38f, 2.60f, 3.53f, 2.54f, 4.75f, 3.98f, 2.69f, 3.34f, 3.17f }
        };
        float total = 0;
        for (float w : weight) total += w;
        Mode best;
        if (total <= 0) return best;
        // A key and its relative share their notes: the bass the song begins on tells them apart.
        float opening[12] = {};
        int home = 128;
        weigh(song, skip, 0, kBar, opening, home);
        float bestFit = -1e9f;
        for (int scale = 0; scale < 2; scale++)
            for (int root = 0; root < 12; root++)
            {
                float mean = 0;
                for (float p : kProfile[scale]) mean += p / 12;
                float along = 0, size = 0;
                for (int i = 0; i < 12; i++)
                {
                    const float p = kProfile[scale][(i - root + 12) % 12] - mean;
                    along += p * (weight[i] - total / 12);
                    size += p * p;
                }
                const float fit = along / std::sqrt(size) + (home < 128 && home % 12 == root ? total * 0.08f : 0.0f);
                if (fit > bestFit) { bestFit = fit; best = { root, scale }; }
            }
        return best;
    }

    std::vector<Chord> guessChords(const Song& song, const Mode& mode, int skip)
    {
        const u32 bars = std::max(1u, (song.length + kBar - 1) / kBar);
        std::vector<Chord> out;
        std::vector<bool> heard;
        for (u32 bar = 0; bar < bars; bar++)
        {
            float weight[12] = {};
            int lowest = 128;
            weigh(song, skip, bar * kBar, (bar + 1) * kBar, weight, lowest);
            Chord best;
            float bestFit = 0;
            for (int degree = 0; degree < 12; degree++)
            {
                const int root = (mode.root + degree) % 12;
                if (!inScale(mode, root)) continue;
                const std::vector<int> notes = chordOn(mode, 48 + root);
                float fit = 0;
                for (int k : notes) fit += weight[k % 12];
                for (int i = 0; i < 12; i++)
                    if (std::none_of(notes.begin(), notes.end(), [&](int k) { return k % 12 == i; })) fit -= weight[i] * 0.3f;
                fit += weight[root] * 0.4f;
                if (lowest < 128 && lowest % 12 == root) fit += 1.5f;
                if (degree == 0) fit += 0.1f;
                if (fit > bestFit) { bestFit = fit; best = { root, { 0, (notes[1] - notes[0]) % 12, (notes[2] - notes[0]) % 12 } }; }
            }
            out.push_back(best);
            heard.push_back(bestFit > 0);
        }
        // Silent bars take the chord before; a song silent throughout, a well-worn round of four.
        if (std::none_of(heard.begin(), heard.end(), [](bool h) { return h; }))
        {
            const int major[4] = { 0, 7, 9, 5 }, minor[4] = { 0, 8, 3, 10 };
            const bool isMinor = mode.scale == 1 || mode.scale == 2 || mode.scale == 4;
            for (u32 bar = 0; bar < bars; bar++)
            {
                const std::vector<int> notes = chordOn(mode, 48 + (mode.root + (isMinor ? minor : major)[bar % 4]) % 12);
                out[bar] = { notes[0] % 12, { 0, (notes[1] - notes[0]) % 12, (notes[2] - notes[0]) % 12 } };
            }
            return out;
        }
        size_t first = 0;
        while (!heard[first]) first++;
        for (u32 bar = 0; bar < bars; bar++)
            if (!heard[bar]) out[bar] = bar ? out[bar - 1] : out[first];
        return out;
    }

    std::vector<Note> writePart(const std::string& part, const Mode& mode, const std::vector<Chord>& chords, u32 bars, u32 seed)
    {
        std::vector<Note> out;
        if (chords.empty()) return out;
        Random random{ seed * 2654435761u + 0x9e3779b9u };
        const u32 e = kBeat / 2;     // an eighth
        auto add = [&](u32 bar, u32 from, u32 length, int key, float velocity) {
            Note n;
            n.start = bar * kBar + from;
            n.length = length;
            n.key = static_cast<float>(std::max(0, std::min(127, key)));
            n.velocity = velocity;
            out.push_back(n);
        };
        if (part == "chords")
        {
            for (u32 bar = 0; bar < bars; bar++)
            {
                const Chord& c = chords[bar % chords.size()];
                // Each chord sits about middle C, so that they move as little as they can.
                const int base = 55 + ((c.root - 55) % 12 + 12) % 12;
                for (int tone : c.tones) add(bar, 0, kBar, base + tone > 67 ? base + tone - 12 : base + tone, 0.55f);
            }
        }
        else if (part == "bass")
        {
            // Eighths of a bar it sounds on: the root on the first, then its octave or fifth.
            static const std::vector<std::vector<u32>> kRhythms = { { 0, 3, 4, 6 }, { 0, 2, 4, 6 }, { 0, 3, 6 }, { 0, 1, 3, 4, 6, 7 } };
            const std::vector<u32>& rhythm = kRhythms[random.next(static_cast<u32>(kRhythms.size()))];
            const u32 second = random.next(2) ? 12 : 7;
            for (u32 bar = 0; bar < bars; bar++)
            {
                const Chord& c = chords[bar % chords.size()];
                const int root = 36 + c.root;
                for (size_t i = 0; i < rhythm.size(); i++)
                {
                    const u32 to = i + 1 < rhythm.size() ? rhythm[i + 1] : 8;
                    add(bar, rhythm[i] * e, (to - rhythm[i]) * e * 9 / 10, i == 0 || i + 2 < rhythm.size() ? root : root + static_cast<int>(second), i ? 0.65f : 0.85f);
                }
            }
        }
        else if (part == "arp")
        {
            const u32 shape = random.next(3);
            for (u32 bar = 0; bar < bars; bar++)
            {
                const Chord& c = chords[bar % chords.size()];
                const int base = 60 + c.root;
                std::vector<int> keys;
                for (int tone : c.tones) keys.push_back(base + tone);
                keys.push_back(base + 12);
                const u32 n = static_cast<u32>(keys.size());
                for (u32 i = 0; i < 16; i++)
                {
                    const u32 up = i % (n * 2 - 2);
                    const u32 at = shape == 0 ? i % n : shape == 1 ? n - 1 - i % n : up < n ? up : n * 2 - 2 - up;
                    add(bar, i * kBeat / 4, kBeat / 5, keys[at], i % 4 ? 0.5f : 0.7f);
                }
            }
        }
        else if (part == "melody")
        {
            // A tune is said, said again, and answered: two bars of rhythm and shape, repeated over the chords, the
            // fourth bar of each four closing it.
            static const std::vector<std::vector<u32>> kRhythms = {     // lengths in eighths, a bar each
                { 2, 2, 1, 3 }, { 3, 1, 2, 2 }, { 2, 1, 1, 4 }, { 1, 1, 2, 2, 2 }, { 3, 3, 2 }, { 2, 2, 4 }
            };
            const std::vector<u32>& a = kRhythms[random.next(static_cast<u32>(kRhythms.size()))];
            const std::vector<u32>& b = kRhythms[random.next(static_cast<u32>(kRhythms.size()))];
            std::vector<int> shape[2];
            for (int which = 0; which < 2; which++)
                for (size_t i = 0; i < (which ? b : a).size(); i++)
                {
                    static const int kMoves[] = { -2, -1, -1, 1, 1, 2 };
                    shape[which].push_back(kMoves[random.next(6)]);
                }
            const int home = 69 + static_cast<int>(random.next(6));
            int key = home;
            for (u32 bar = 0; bar < bars; bar++)
            {
                const Chord& c = chords[bar % chords.size()];
                const bool closing = bar % 4 == 3 || bar + 1 == bars;
                const bool second = bar % 2 == 1;
                if (closing)
                {
                    key = chordTone(c, stepFrom(mode, key, shape[1][0]));
                    add(bar, 0, e * 2, key, 0.85f);
                    // The last bar of all comes home.
                    int rest = chordTone(c, home);
                    if (bar + 1 == bars)
                    {
                        const int tonic = home - ((home - mode.root) % 12 + 12) % 12;
                        if (chordTone(c, tonic) == tonic) rest = tonic;
                    }
                    add(bar, e * 2, e * 5, rest, 0.75f);
                    key = rest;
                    continue;
                }
                const std::vector<u32>& rhythm = second ? b : a;
                key = chordTone(c, home + (second ? 2 : 0));     // each bar starts afresh, so the repeat is heard
                u32 from = 0;
                for (size_t i = 0; i < rhythm.size(); i++)
                {
                    if (i)
                    {
                        key = stepFrom(mode, key, shape[second][i]);
                        if (key > 79) key = stepFrom(mode, key, -3);
                        if (key < 64) key = stepFrom(mode, key, 3);
                        if (from % (e * 4) == 0 || rhythm[i] >= 3) key = chordTone(c, key);     // the strong ones fit the chord
                    }
                    add(bar, from, rhythm[i] * e * 9 / 10, key, from == 0 ? 0.85f : 0.7f);
                    from += rhythm[i] * e;
                }
            }
        }
        return out;
    }
}
