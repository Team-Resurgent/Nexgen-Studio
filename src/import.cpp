// Songs from elsewhere. A module is played by the engine's own player, unheard, and what every channel does on every
// tick is written down as notes with curves, so its effects sound here as they do there. A MIDI file's notes go to
// built-in instruments, or a SoundFont's.
#include "song.h"
#include "modules.h"
#include "synth.h"

#include "tools/cook/sf2.h"
#include "tools/cook/xm.h"
#include "audio/tracker.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <map>

namespace studio
{
    namespace
    {
        std::string fileName(const std::string& path)
        {
            const size_t slash = path.find_last_of("/\\");
            std::string n = slash == std::string::npos ? path : path.substr(slash + 1);
            const size_t dot = n.find_last_of('.');
            return dot == std::string::npos ? n : n.substr(0, dot);
        }

        std::string tidy(std::string s)
        {
            for (char& c : s)
                if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126) c = ' ';
            while (!s.empty() && s.back() == ' ') s.pop_back();
            return s;
        }

        bool importModule(Song& song, const std::string& bytes, std::string& why)
        {
            nx::TrackerSong* t = nx::openTracker(reinterpret_cast<const nx::u8*>(bytes.data()), bytes.size());
            if (!t) { why = "the engine can't read it"; return false; }

            // Instrument names are not the player's to keep: from the file.
            std::vector<std::string> names;
            const bool isXm = bytes.compare(0, 17, "Extended Module: ") == 0;
            if (isXm)
            {
                xm::Song x;
                std::string ignored;
                if (xm::read(bytes, x, ignored))
                    for (const xm::Instrument& in : x.instruments) names.push_back(tidy(in.name));
            }
            else
            {
                for (int i = 0; i < 31 && 20 + 30 * static_cast<size_t>(i) + 22 <= bytes.size(); i++)
                    names.push_back(tidy(std::string(bytes.data() + 20 + 30 * i, strnlen(bytes.data() + 20 + 30 * i, 22))));
            }
            if (song.name.empty() || song.name == "Untitled")
            {
                const std::string own = tidy(nx::trackerName(*t));
                if (!own.empty()) song.name = own;
            }

            std::map<u32, u16> instrumentOf;      // the module's to ours
            const u32 channels = nx::trackerChannels(*t);
            const float master = nx::trackerMaster(*t);
            struct Open { bool on = false; u32 starts = 0, instrument = 0, sample = 0; };
            std::vector<Open> open(channels);
            song.tracks.resize(channels);
            for (u32 c = 0; c < channels; c++) song.tracks[c].name = "Channel " + std::to_string(c + 1);

            song.tempo.clear();
            std::vector<nx::TrackerVoice> voices(32);
            u32 units = 0;
            // Four units a tick: a beat is 24 ticks, so the tempo is the beats a minute whatever the speed.
            for (u32 ticks = 0; ticks < 400000; ticks++, units += 4)
            {
                u32 tempo = 125;
                const u32 frames = nx::tickTracker(*t, voices.data(), tempo);
                if (frames == 0) break;
                // The tempo as it is really played: a tick is a whole number of samples, so a little off the one written.
                const float bpm = static_cast<float>(60.0 * kRate / (24.0 * frames));
                if (song.tempo.empty() || song.tempo.back().bpm != bpm) song.tempo.push_back({ units, bpm });
                for (u32 c = 0; c < channels; c++)
                {
                    const nx::TrackerVoice& v = voices[c];
                    Open& o = open[c];
                    Track& track = song.tracks[c];
                    if (!v.playing) { o.on = false; continue; }
                    nx::TrackerSample from;
                    if (!nx::trackerSample(*t, v.instrument, v.sample, from)) { o.on = false; continue; }
                    auto found = instrumentOf.find(v.instrument);
                    if (found == instrumentOf.end())
                    {
                        Instrument in;
                        in.kind = "sample";
                        in.name = v.instrument < names.size() && !names[v.instrument].empty() ? names[v.instrument] : "Instrument " + std::to_string(v.instrument + 1);
                        for (u32 k = 0; k < nx::trackerSamples(*t, v.instrument); k++)
                        {
                            Sample s;
                            nx::TrackerSample m;
                            if (nx::trackerSample(*t, v.instrument, k, m))
                            {
                                s.data = std::make_shared<std::vector<short>>(m.data, m.data + m.length);
                                s.loopStart = m.loopStart;
                                s.loopLength = m.loop ? m.loopLength : 0;
                                s.pingpong = m.loop == 2;
                                s.rate = m.rate;
                            }
                            in.samples.push_back(s);
                        }
                        found = instrumentOf.emplace(v.instrument, static_cast<u16>(song.instruments.size())).first;
                        song.instruments.push_back(std::move(in));
                    }
                    const float key = static_cast<float>(60 + 12 * log2(std::max(1.0, v.rate) / from.rate));
                    const float level = v.level * master;
                    if (!o.on || o.starts != v.starts || o.instrument != v.instrument || o.sample != v.sample)
                    {
                        o = { true, v.starts, v.instrument, v.sample };
                        Note n;
                        n.start = units;
                        n.length = 4;
                        n.key = floorf(key + 0.5f);
                        n.velocity = std::min(1.0f, v.level);
                        n.instrument = found->second;
                        n.sample = static_cast<u16>(v.sample);
                        n.offset = static_cast<float>(v.position);
                        n.curve.push_back({ 0, key, level, v.pan });
                        track.notes.push_back(std::move(n));
                    }
                    else
                    {
                        Note& n = track.notes.back();
                        n.length = units - n.start + 4;
                        const Point& last = n.curve.back();
                        if (fabsf(last.key - key) > 0.001f || fabsf(last.level - level) > 0.0002f || fabsf(last.pan - v.pan) > 0.001f)
                            n.curve.push_back({ units - n.start, key, level, v.pan });
                    }
                }
            }
            nx::closeTracker(t);
            for (size_t i = 0; i < song.instruments.size(); i++)
            {
                int seen[128];
                for (int& v : seen) v = -1;
                for (const Track& tr : song.tracks)
                    for (const Note& n : tr.notes)
                        if (n.instrument == i) seen[std::max(0, std::min(127, static_cast<int>(n.key)))] = n.sample;
                for (int k = 0; k < 128; k++)
                    for (int d = 0; d < 128; d++)
                    {
                        const int at = k - d >= 0 && seen[k - d] >= 0 ? k - d : k + d < 128 && seen[k + d] >= 0 ? k + d : -1;
                        if (at >= 0) { song.instruments[i].map[k] = static_cast<u8>(seen[at]); break; }
                    }
            }
            if (song.tempo.empty()) song.tempo.push_back({ 0, 125 });
            song.length = std::max(4u, units);
            // Channels that never sound are left out; the rest named for what they play most.
            song.tracks.erase(std::remove_if(song.tracks.begin(), song.tracks.end(), [](const Track& tr) { return tr.notes.empty(); }), song.tracks.end());
            for (Track& track : song.tracks)
            {
                std::map<u16, int> counts;
                for (const Note& n : track.notes) counts[n.instrument]++;
                u16 most = 0;
                int best = 0;
                for (const auto& [i, n] : counts)
                    if (n > best) { best = n; most = i; }
                track.instrument = most;
                if (!song.instruments[most].name.empty()) track.name += ": " + song.instruments[most].name;
            }
            if (song.tracks.empty()) { why = "nothing in it sounds"; return false; }
            return true;
        }

        // --- MIDI ---

        struct MidiNote { u32 tick, length; u8 channel, key, velocity, program; std::string lyric; };
        struct Midi { u32 division = 480; std::vector<MidiNote> notes; std::vector<std::pair<u32, float>> tempo; u32 end = 0; };

        bool readMidi(const std::string& b, Midi& m, std::string& why)
        {
            auto u8at = [&](size_t i) -> unsigned { return i < b.size() ? static_cast<unsigned char>(b[i]) : 0; };
            auto be = [&](size_t i, int n) { unsigned v = 0; for (int k = 0; k < n; k++) v = v << 8 | u8at(i + static_cast<size_t>(k)); return v; };
            if (b.compare(0, 4, "MThd") != 0) { why = "not a MIDI file"; return false; }
            const unsigned tracks = be(10, 2);
            m.division = be(12, 2);
            if (m.division == 0 || (m.division & 0x8000)) { why = "it is timed in frames, not beats"; return false; }
            size_t at = 8 + be(4, 4);
            struct Ev { u32 tick; unsigned status, a, b; };
            std::vector<Ev> events;
            std::vector<std::pair<u32, std::string>> lyrics;
            for (unsigned t = 0; t < tracks && at + 8 <= b.size(); t++)
            {
                const size_t length = be(at + 4, 4), end = std::min(b.size(), at + 8 + length);
                const bool isTrack = b.compare(at, 4, "MTrk") == 0;
                size_t p = at + 8;
                at = end;
                if (!isTrack) continue;
                u32 tick = 0;
                unsigned running = 0;
                auto var = [&] { u32 v = 0; for (int k = 0; k < 4 && p < end; k++) { const unsigned c = u8at(p++); v = v << 7 | (c & 127); if (c < 128) break; } return v; };
                while (p < end)
                {
                    tick += var();
                    unsigned status = u8at(p);
                    if (status & 0x80) p++;
                    else status = running;
                    if (status == 0xFF)
                    {
                        const unsigned type = u8at(p++);
                        const u32 n = var();
                        if (type == 0x51 && n == 3) m.tempo.push_back({ tick, 60000000.0f / static_cast<float>(std::max(1u, be(p, 3))) });
                        if (type == 0x05 && p + n <= end) lyrics.push_back({ tick, tidy(b.substr(p, n)) });
                        p += n;
                        if (type == 0x2F) break;
                    }
                    else if (status == 0xF0 || status == 0xF7)
                    {
                        p += var();
                    }
                    else if (status >= 0x80)
                    {
                        running = status;
                        const unsigned kind = status & 0xF0, a = u8at(p++);
                        const unsigned v = kind == 0xC0 || kind == 0xD0 ? 0 : u8at(p++);
                        events.push_back({ tick, status, a, v });
                    }
                    else break;
                }
                m.end = std::max(m.end, tick);
            }
            std::stable_sort(events.begin(), events.end(), [](const Ev& a, const Ev& c) { return a.tick < c.tick; });
            std::stable_sort(m.tempo.begin(), m.tempo.end(), [](const auto& a, const auto& c) { return a.first < c.first; });
            unsigned program[16] = {};
            std::vector<size_t> held[16][128];
            for (const Ev& e : events)
            {
                const unsigned kind = e.status & 0xF0, ch = e.status & 15, key = e.a & 127;
                if (kind == 0xC0) program[ch] = e.a & 127;
                else if (kind == 0x90 && e.b)
                {
                    held[ch][key].push_back(m.notes.size());
                    m.notes.push_back({ e.tick, 0, static_cast<u8>(ch), static_cast<u8>(key), static_cast<u8>(e.b), static_cast<u8>(program[ch]), {} });
                }
                else if ((kind == 0x80 || kind == 0x90) && !held[ch][key].empty())
                {
                    MidiNote& n = m.notes[held[ch][key].front()];
                    n.length = std::max(1u, e.tick - n.tick);
                    held[ch][key].erase(held[ch][key].begin());
                }
            }
            for (MidiNote& n : m.notes)
                if (!n.length) n.length = std::max(1u, m.end - n.tick);
            for (const auto& l : lyrics)
                for (MidiNote& n : m.notes)
                    if (n.tick == l.first && n.channel != 9) { n.lyric = l.second; break; }
            if (m.notes.empty()) { why = "it has no notes"; return false; }
            return true;
        }

        const char* presetForProgram(int p)
        {
            if (p < 4) return "piano";
            if (p < 8) return "epiano";
            if (p < 16) return "bell";
            if (p < 24) return "organ";
            if (p < 32) return "pluck";
            if (p == 38 || p == 39) return "acid";
            if (p < 40) return "bass";
            if (p < 52) return "strings";
            if (p < 56) return "pad";
            if (p < 64) return "brass";
            if (p < 72) return "lead";
            if (p < 80) return "flute";
            if (p == 80) return "square";
            if (p < 88) return "supersaw";
            if (p < 104) return "pad";
            return "pluck";
        }

        const char* drumForKey(int k)
        {
            switch (k)
            {
            case 35: case 36: return "kick";
            case 37: return "rim";
            case 38: case 40: return "snare";
            case 39: return "clap";
            case 42: case 44: return "hat";
            case 46: return "openhat";
            case 49: case 52: case 55: case 57: return "crash";
            case 51: case 53: case 59: return "ride";
            case 41: case 43: case 45: case 47: case 48: case 50: return "tom";
            default: return "shaker";
            }
        }

        // A SoundFont's preset as one of our sample instruments.
        bool fromFont(const sf2::Font& font, int bank, int program, int drumKey, double tickMs, Instrument& out)
        {
            const sf2::Preset* preset = sf2::find(font, bank, program);
            if (!preset) return false;
            xm::Instrument x;
            if (!(drumKey >= 0 ? sf2::key(font, *preset, drumKey, tickMs, x) : sf2::instrument(font, *preset, tickMs, x))) return false;
            out.kind = "sample";
            out.name = tidy(preset->name);
            for (const xm::Sample& m : x.samples)
            {
                Sample s;
                s.data = std::make_shared<std::vector<short>>(m.data);
                s.loopStart = static_cast<u32>(m.loopStart);
                s.loopLength = static_cast<u32>(m.loopLength);
                s.rate = 8363.0 * pow(2.0, (m.relative + m.finetune / 128.0) / 12.0);
                out.samples.push_back(s);
            }
            for (int k = 0; k < 128; k++) out.map[k] = x.map[std::max(0, std::min(95, k - 12))];
            // Its envelope's loudest and held points, and its fade, as an attack, a decay and a release.
            const double tick = tickMs / 1000;
            if (!x.volume.empty())
            {
                size_t peak = 0;
                for (size_t i = 1; i < x.volume.size(); i++)
                    if (x.volume[i].second > x.volume[peak].second) peak = i;
                const size_t hold = x.sustain >= 0 ? static_cast<size_t>(x.sustain) : x.volume.size() - 1;
                out.attack = std::max(0.002f, static_cast<float>(x.volume[peak].first * tick));
                out.decay = std::max(0.01f, static_cast<float>((x.volume[std::max(peak, hold)].first - x.volume[peak].first) * tick));
                out.sustain = x.volume[hold].second / 64.0f;
            }
            out.release = x.fadeout > 0 ? std::max(0.01f, static_cast<float>(32768.0 / x.fadeout * tick)) : 0.3f;
            return !out.samples.empty();
        }

        bool importMidi(Song& song, const std::string& bytes, const std::string& soundFont, std::string& why)
        {
            Midi m;
            if (!readMidi(bytes, m, why)) return false;
            sf2::Font font;
            if (!soundFont.empty() && !sf2::read(soundFont, font, why)) return false;
            auto units = [&](u32 tick) { return static_cast<u32>((static_cast<nx::u64>(tick) * kBeat + m.division / 2) / m.division); };
            song.tempo.clear();
            if (m.tempo.empty() || m.tempo.front().first > 0) song.tempo.push_back({ 0, 120 });
            for (const auto& t : m.tempo) song.tempo.push_back({ units(t.first), t.second });
            const double tickMs = 2500.0 / std::max(32.0f, song.tempo.front().bpm);

            std::map<int, size_t> trackOf;   // by channel and program; the drums by their key's sound
            std::map<std::string, u16> instrumentOf;
            u32 end = 0;
            for (const MidiNote& n : m.notes)
            {
                const bool drums = n.channel == 9;
                const std::string what = drums ? (font.presets.empty() ? drumForKey(n.key) : "k" + std::to_string(n.key)) : "p" + std::to_string(n.program);
                auto in = instrumentOf.find((drums ? "d" : "") + what);
                if (in == instrumentOf.end())
                {
                    Instrument made;
                    bool ok = !font.presets.empty() && fromFont(font, drums ? 128 : 0, drums ? 0 : n.program, drums ? n.key : -1, tickMs, made);
                    if (!ok)
                    {
                        const std::string preset = drums ? drumForKey(n.key) : presetForProgram(n.program);
                        made = Instrument();
                        setPreset(made, drums ? "drum" : "synth", preset);
                        made.name = preset;
                    }
                    in = instrumentOf.emplace((drums ? "d" : "") + what, static_cast<u16>(song.instruments.size())).first;
                    song.instruments.push_back(std::move(made));
                }
                const int lane = drums ? 100000 + in->second : n.channel * 256 + n.program;
                auto track = trackOf.find(lane);
                if (track == trackOf.end())
                {
                    Track t;
                    t.name = (drums ? "Drums: " + std::string(drumForKey(n.key)) : "Ch " + std::to_string(n.channel + 1) + ": " + song.instruments[in->second].name);
                    for (int k = 2; findTrack(song, t.name) >= 0; k++)
                        t.name = t.name.substr(0, t.name.find(" (")) + " (" + std::to_string(k) + ")";
                    t.instrument = in->second;
                    t.volume = 0.5f;
                    track = trackOf.emplace(lane, song.tracks.size()).first;
                    song.tracks.push_back(std::move(t));
                }
                Note out;
                out.start = units(n.tick);
                out.length = std::max(1u, units(n.length));
                // A drum plays at its own pitch; a font's drum is made to at XM's C-4.
                out.key = drums ? 60.0f : static_cast<float>(n.key);
                out.velocity = n.velocity / 127.0f;
                out.instrument = in->second;
                out.lyric = n.lyric;
                end = std::max(end, out.start + out.length);
                song.tracks[track->second].notes.push_back(std::move(out));
            }
            for (Track& t : song.tracks) sortNotes(t);
            song.length = std::max(kBar, (end + kBar - 1) / kBar * kBar);
            return true;
        }
    }

    namespace
    {
        // The last SoundFont read, kept: they are large and asked for again and again.
        const sf2::Font* fontAt(const std::string& path, std::string& why)
        {
            static sf2::Font font;
            static std::string loaded;
            if (loaded != path)
            {
                sf2::Font fresh;
                if (path.empty() || !sf2::read(path, fresh, why)) { if (why.empty()) why = "give the path of a .sf2"; return nullptr; }
                font = std::move(fresh);
                loaded = path;
            }
            return &font;
        }
    }

    bool fontPresets(const std::string& path, std::vector<FontPreset>& into, std::string& why)
    {
        const sf2::Font* font = fontAt(path, why);
        if (!font) return false;
        into.clear();
        for (const sf2::Preset& p : font->presets) into.push_back({ p.bank, p.program, tidy(p.name) });
        std::sort(into.begin(), into.end(), [](const FontPreset& a, const FontPreset& b) { return a.bank != b.bank ? a.bank < b.bank : a.program < b.program; });
        return !into.empty();
    }

    bool fontInstrument(const std::string& path, int bank, int program, Instrument& into, std::string& why)
    {
        const sf2::Font* font = fontAt(path, why);
        if (!font) return false;
        Instrument made;
        if (!fromFont(*font, bank, program, -1, 20.0, made)) { why = "it has no preset " + std::to_string(bank) + ":" + std::to_string(program) + " that can be played"; return false; }
        // Named for where it came from, to step on to its neighbours from.
        made.preset = std::to_string(bank) + ":" + std::to_string(program);
        if (bank == 128) { made.sustain = 1; made.release = 1.2f; }
        into = std::move(made);
        return true;
    }

    bool importFile(Song& song, const std::string& path, const std::string& soundFont, std::string& why)
    {
        std::string bytes, converted, note;
        if (!readWhole(path, bytes)) { why = "cannot read " + path; return false; }
        Song s;
        s.name = fileName(path);
        bool ok = false;
        if (bytes.compare(0, 4, "MThd") == 0)
        {
            ok = importMidi(s, bytes, soundFont, why);
        }
        else if (isS3m(bytes))
        {
            ok = s3mToXm(bytes, converted, why) && importModule(s, converted, why);
        }
        else if (isIt(bytes))
        {
            ok = itToXm(bytes, converted, why, note) && importModule(s, converted, why);
        }
        else if (nx::isTracker(reinterpret_cast<const nx::u8*>(bytes.data()), bytes.size()))
        {
            ok = importModule(s, bytes, why);
        }
        else
        {
            why = "it isn't a MOD, XM, S3M, IT or MIDI file";
        }
        if (!ok) return false;
        why = note;
        song = std::move(s);
        return true;
    }
}
