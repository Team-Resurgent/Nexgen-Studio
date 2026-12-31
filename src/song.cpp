#include "song.h"
#include "gpusynth.h"
#include "swarm.h"
#include "synth.h"

#include "base/json_value.h"

#include <windows.h>

#include <algorithm>
#include <math.h>

#include <cmath>
#include <stdio.h>
#include <string.h>

namespace studio
{
    namespace
    {
        std::wstring wide(const std::string& s)
        {
            const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
            std::wstring w(n > 0 ? static_cast<size_t>(n - 1) : 0, L'\0');
            if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
            return w;
        }

        std::string q(const std::string& s)
        {
            std::string o;
            nx::jsonQuote(o, s);
            return o;
        }

        std::string num(double v)
        {
            char b[32];
            snprintf(b, sizeof(b), "%.9g", std::isfinite(v) ? v : 0.0);
            return b;
        }

        double number(const nx::JsonValue* v, const char* key, double otherwise)
        {
            const nx::JsonValue* f = v ? v->find(key) : nullptr;
            return f && f->type() == nx::JsonValue::Type::Number ? f->number() : otherwise;
        }

        std::string text(const nx::JsonValue* v, const char* key)
        {
            const nx::JsonValue* f = v ? v->find(key) : nullptr;
            return f && f->type() == nx::JsonValue::Type::String ? f->text() : std::string();
        }

        std::string lanesText(const std::vector<Lane>& lanes)
        {
            std::string o = "[";
            for (size_t i = 0; i < lanes.size(); i++)
            {
                o += (i ? ",{" : "{") + std::string("\"knob\":") + q(lanes[i].knob) + ",\"keys\":[";
                for (size_t k = 0; k < lanes[i].keys.size(); k++)
                    o += (k ? ",[" : "[") + num(lanes[i].keys[k].at) + "," + num(lanes[i].keys[k].value) + "]";
                o += "]}";
            }
            return o + "]";
        }

        std::string touchesText(const std::vector<Touch>& touches)
        {
            std::string o = "[";
            for (size_t i = 0; i < touches.size(); i++)
            {
                const Touch& t = touches[i];
                o += (i ? ",[" : "[") + num(t.at) + "," + num(t.place) + "," + num(t.pitch) + "," + num(t.wide) + "," + num(t.tall) + "," + num(t.push) + "]";
            }
            return o + "]";
        }

        std::string effects(const std::vector<Effect>& list)
        {
            std::string o = "[";
            for (size_t i = 0; i < list.size(); i++)
            {
                const Effect& e = list[i];
                o += (i ? ",{" : "{") + std::string("\"type\":") + q(e.type) + ",\"source\":" + q(e.source);
                for (const Param& p : e.params) o += "," + q(p.name) + ":" + num(p.value);
                if (!e.lanes.empty()) o += ",\"automation\":" + lanesText(e.lanes);
                o += "}";
            }
            return o + "]";
        }

        std::string notesText(const std::vector<Note>& notes, std::string& blob)
        {
            std::string o = "[";
            for (size_t k = 0; k < notes.size(); k++)
            {
                const Note& n = notes[k];
                o += (k ? ",[" : "[") + num(n.start) + "," + num(n.length) + "," + num(n.key) + "," + num(n.velocity) + "," + num(n.instrument) + ","
                    + num(n.sample) + "," + num(n.offset) + "," + num(static_cast<double>(blob.size())) + "," + num(static_cast<double>(n.curve.size()));
                if (!n.lyric.empty()) o += "," + q(n.lyric);
                o += "]";
                blob.append(reinterpret_cast<const char*>(n.curve.data()), n.curve.size() * sizeof(Point));
            }
            return o + "]";
        }

        bool readNotes(const nx::JsonValue* notes, const char* blob, size_t blobSize, std::vector<Note>& into)
        {
            for (u32 k = 0; notes && k < notes->count(); k++)
            {
                const nx::JsonValue* a = notes->at(k);
                if (a->count() < 9) continue;
                auto f = [&](u32 j) { return a->at(j)->number(); };
                Note n;
                n.start = static_cast<u32>(f(0));
                n.length = static_cast<u32>(f(1));
                n.key = static_cast<float>(f(2));
                n.velocity = static_cast<float>(f(3));
                n.instrument = static_cast<u16>(f(4));
                n.sample = static_cast<u16>(f(5));
                n.offset = static_cast<float>(f(6));
                const double at = f(7), count = f(8);
                if (at < 0 || count < 0 || at + count * sizeof(Point) > static_cast<double>(blobSize)) return false;
                n.curve.resize(static_cast<size_t>(count));
                if (count > 0) memcpy(n.curve.data(), blob + static_cast<size_t>(at), static_cast<size_t>(count) * sizeof(Point));
                if (a->count() > 9) n.lyric = a->at(9)->text();
                into.push_back(std::move(n));
            }
            return true;
        }

        void readLanes(const nx::JsonValue* from, std::vector<Lane>& into)
        {
            for (u32 i = 0; from && i < from->count(); i++)
            {
                const nx::JsonValue* v = from->at(i);
                Lane lane;
                lane.knob = text(v, "knob");
                const nx::JsonValue* keys = v->find("keys");
                for (u32 k = 0; keys && k < keys->count(); k++)
                    if (keys->at(k)->count() == 2)
                        lane.keys.push_back({ static_cast<u32>(keys->at(k)->at(0)->number()), static_cast<float>(keys->at(k)->at(1)->number()) });
                std::stable_sort(lane.keys.begin(), lane.keys.end(), [](const Key& a, const Key& b) { return a.at < b.at; });
                into.push_back(std::move(lane));
            }
        }

        void readEffects(const nx::JsonValue* from, std::vector<Effect>& into)
        {
            for (u32 i = 0; from && i < from->count(); i++)
            {
                const nx::JsonValue* v = from->at(i);
                Effect e;
                e.type = text(v, "type");
                e.source = text(v, "source");
                for (u32 k = 0; k < v->count(); k++)
                    if (v->at(k)->type() == nx::JsonValue::Type::Number) e.params.push_back({ v->key(k), static_cast<float>(v->at(k)->number()) });
                readLanes(v->find("automation"), e.lanes);
                into.push_back(std::move(e));
            }
        }
    }

    float laneValue(const Lane& lane, double units, float otherwise)
    {
        const std::vector<Key>& k = lane.keys;
        if (k.empty()) return otherwise;
        if (units <= k.front().at) return k.front().value;
        for (size_t i = 1; i < k.size(); i++)
            if (units < k[i].at)
                return k[i - 1].value + (k[i].value - k[i - 1].value) * static_cast<float>((units - k[i - 1].at) / std::max(1u, k[i].at - k[i - 1].at));
        return k.back().value;
    }

    const Lane* findLane(const std::vector<Lane>& lanes, const std::string& knob)
    {
        for (const Lane& l : lanes)
            if (l.knob == knob && !l.keys.empty()) return &l;
        return nullptr;
    }

    void arrange(Track& track)
    {
        if (track.patterns.empty()) return;
        track.notes.clear();
        for (const Clip& c : track.clips)
        {
            if (c.pattern >= track.patterns.size()) continue;
            const Pattern& p = track.patterns[c.pattern];
            for (const Note& n : p.notes)
            {
                if (n.start >= p.length) continue;
                track.notes.push_back(n);
                track.notes.back().start += c.start;
            }
        }
        sortNotes(track);
    }

    namespace
    {
        bool alike(const std::vector<Note>& a, const std::vector<Note>& b)
        {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); i++)
            {
                const Note &x = a[i], &y = b[i];
                if (x.start != y.start || x.length != y.length || x.instrument != y.instrument || x.sample != y.sample || x.lyric != y.lyric
                    || std::fabs(x.key - y.key) > 0.01f || std::fabs(x.velocity - y.velocity) > 0.01f || std::fabs(x.offset - y.offset) > 1
                    || x.curve.size() != y.curve.size())
                    return false;
                for (size_t k = 0; k < x.curve.size(); k++)
                {
                    const Point &p = x.curve[k], &q = y.curve[k];
                    if (p.at != q.at || std::fabs(p.key - q.key) > 0.01f || std::fabs(p.level - q.level) > 0.002f || std::fabs(p.pan - q.pan) > 0.01f)
                        return false;
                }
            }
            return true;
        }
    }

    void makePatterns(Track& track, u32 bars)
    {
        if (!track.patterns.empty()) return;
        const u32 block = std::max(1u, bars) * kBar;
        sortNotes(track);
        for (size_t i = 0; i < track.notes.size();)
        {
            const u32 from = track.notes[i].start / block * block;
            std::vector<Note> notes;
            for (; i < track.notes.size() && track.notes[i].start < from + block; i++)
            {
                notes.push_back(track.notes[i]);
                notes.back().start -= from;
                notes.back().selected = false;
            }
            size_t which = 0;
            while (which < track.patterns.size() && !alike(track.patterns[which].notes, notes)) which++;
            if (which == track.patterns.size())
                track.patterns.push_back({ "Pattern " + std::to_string(which + 1), block, std::move(notes) });
            track.clips.push_back({ from, static_cast<u16>(which) });
        }
        if (track.patterns.empty()) track.patterns.push_back({ "Pattern 1", block, {} });
        arrange(track);
    }

    void unmakePatterns(Track& track)
    {
        arrange(track);
        track.patterns.clear();
        track.clips.clear();
    }

    bool readWhole(const std::string& path, std::string& into)
    {
        FILE* f = _wfopen(wide(path).c_str(), L"rb");
        if (!f) return false;
        into.clear();
        char block[65536];
        for (size_t n; (n = fread(block, 1, sizeof(block), f)) > 0;) into.append(block, n);
        const bool ok = !ferror(f);
        fclose(f);
        return ok;
    }

    bool writeWhole(const std::string& path, const std::string& bytes)
    {
        // Beside it first, then over it, so a failure leaves what was there.
        const std::wstring to = wide(path), fresh = to + L".new";
        FILE* f = _wfopen(fresh.c_str(), L"wb");
        if (!f) return false;
        bool ok = fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
        ok = fclose(f) == 0 && ok;
        ok = ok && MoveFileExW(fresh.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING);
        if (!ok) DeleteFileW(fresh.c_str());
        return ok;
    }

    nx::u64 fileStamp(const std::string& path)
    {
        WIN32_FILE_ATTRIBUTE_DATA d;
        if (!GetFileAttributesExW(wide(path).c_str(), GetFileExInfoStandard, &d)) return 0;
        return (static_cast<nx::u64>(d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime;
    }

    double framesAt(const Song& song, double units)
    {
        double frames = 0, at = 0, bpm = song.tempo.empty() ? 120 : song.tempo[0].bpm;
        for (const Tempo& t : song.tempo)
        {
            if (t.at >= units) break;
            frames += (t.at - at) * (60.0 / bpm / kBeat * kRate);
            at = t.at;
            bpm = t.bpm;
        }
        return frames + (units - at) * (60.0 / bpm / kBeat * kRate);
    }

    double unitsAt(const Song& song, double frames)
    {
        double done = 0, at = 0, bpm = song.tempo.empty() ? 120 : song.tempo[0].bpm;
        for (const Tempo& t : song.tempo)
        {
            const double next = done + (t.at - at) * (60.0 / bpm / kBeat * kRate);
            if (next >= frames) break;
            done = next;
            at = t.at;
            bpm = t.bpm;
        }
        return at + (frames - done) / (60.0 / bpm / kBeat * kRate);
    }

    void sortNotes(Track& track)
    {
        std::stable_sort(track.notes.begin(), track.notes.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
    }

    int findTrack(const Song& song, const std::string& name)
    {
        for (size_t i = 0; i < song.tracks.size(); i++)
            if (song.tracks[i].name == name) return static_cast<int>(i);
        return -1;
    }

    // The file: "NXSONG1\n", the JSON's length in 8 digits of hex and a newline, the JSON, then the binary parts it
    // names by where they are after it (samples and curves).
    bool saveSong(const Song& song, const std::string& path, std::string& why)
    {
        std::string blob;
        std::string o = "{\"name\":" + q(song.name) + ",\"length\":" + num(song.length) + ",\"lufs\":" + num(song.lufs) + ",\"tempo\":[";
        for (size_t i = 0; i < song.tempo.size(); i++) o += (i ? ",[" : "[") + num(song.tempo[i].at) + "," + num(song.tempo[i].bpm) + "]";
        o += "],\"instruments\":[";
        for (size_t i = 0; i < song.instruments.size(); i++)
        {
            const Instrument& in = song.instruments[i];
            o += (i ? ",{" : "{") + std::string("\"name\":") + q(in.name) + ",\"kind\":" + q(in.kind) + ",\"preset\":" + q(in.preset)
                + ",\"attack\":" + num(in.attack) + ",\"decay\":" + num(in.decay) + ",\"sustain\":" + num(in.sustain)
                + ",\"release\":" + num(in.release) + ",\"gain\":" + num(in.gain);
            if (!in.knobs.empty())
            {
                o += ",\"knobs\":{";
                for (size_t k = 0; k < in.knobs.size(); k++) o += (k ? "," : "") + q(in.knobs[k].name) + ":" + num(in.knobs[k].value);
                o += "}";
            }
            if (in.kind == "sample")
            {
                o += ",\"map\":[";
                for (int k = 0; k < 128; k++) o += (k ? "," : "") + num(in.map[k]);
                o += "],\"samples\":[";
                for (size_t k = 0; k < in.samples.size(); k++)
                {
                    const Sample& s = in.samples[k];
                    const size_t frames = s.data ? s.data->size() : 0;
                    o += (k ? ",{" : "{") + std::string("\"at\":") + num(static_cast<double>(blob.size())) + ",\"frames\":" + num(static_cast<double>(frames))
                        + ",\"loopStart\":" + num(s.loopStart) + ",\"loopLength\":" + num(s.loopLength) + ",\"pingpong\":" + num(s.pingpong ? 1 : 0)
                        + ",\"rate\":" + num(s.rate) + "}";
                    if (frames) blob.append(reinterpret_cast<const char*>(s.data->data()), frames * 2);
                }
                o += "]";
            }
            o += "}";
        }
        o += "],\"tracks\":[";
        for (size_t i = 0; i < song.tracks.size(); i++)
        {
            const Track& t = song.tracks[i];
            o += (i ? ",{" : "{") + std::string("\"name\":") + q(t.name) + ",\"instrument\":" + num(t.instrument) + ",\"volume\":" + num(t.volume)
                + ",\"pan\":" + num(t.pan) + ",\"mute\":" + num(t.mute ? 1 : 0) + ",\"solo\":" + num(t.solo ? 1 : 0) + ",\"effects\":" + effects(t.effects) + ",\"automation\":" + lanesText(t.lanes) + ",\"touches\":" + touchesText(t.touches)
                + ",\"notes\":" + (t.patterns.empty() ? notesText(t.notes, blob) : std::string("[]")) + ",\"patterns\":[";
            for (size_t k = 0; k < t.patterns.size(); k++)
            {
                const Pattern& p = t.patterns[k];
                o += (k ? ",{" : "{") + std::string("\"name\":") + q(p.name) + ",\"length\":" + num(p.length) + ",\"notes\":" + notesText(p.notes, blob) + "}";
            }
            o += "],\"clips\":[";
            for (size_t k = 0; k < t.clips.size(); k++) o += (k ? ",[" : "[") + num(t.clips[k].start) + "," + num(t.clips[k].pattern) + "]";
            o += "]}";
        }
        o += "],\"master\":" + effects(song.master) + "}";
        char head[32];
        snprintf(head, sizeof(head), "NXSONG1\n%08x\n", static_cast<unsigned>(o.size()));
        if (!writeWhole(path, head + o + blob))
        {
            why = "cannot write " + path;
            return false;
        }
        return true;
    }

    bool loadSong(Song& song, const std::string& path, std::string& why)
    {
        std::string bytes;
        if (!readWhole(path, bytes)) { why = "cannot read " + path; return false; }
        if (bytes.size() < 17 || bytes.compare(0, 8, "NXSONG1\n") != 0) { why = path + " isn't a Nexgen Studio song"; return false; }
        const size_t length = strtoul(bytes.substr(8, 8).c_str(), nullptr, 16);
        if (length > bytes.size() - 17) { why = path + " is cut short"; return false; }
        nx::JsonValue root;
        std::string error;
        if (!root.parse(bytes.data() + 17, length, error)) { why = path + ": " + error; return false; }
        const char* blob = bytes.data() + 17 + length;
        const size_t blobSize = bytes.size() - 17 - length;
        auto fits = [&](double at, double size) { return at >= 0 && size >= 0 && at + size <= static_cast<double>(blobSize); };

        Song s;
        s.name = text(&root, "name");
        s.length = std::max(1u, static_cast<u32>(number(&root, "length", kBar * 8)));
        s.lufs = static_cast<float>(number(&root, "lufs", -14));
        s.tempo.clear();
        if (const nx::JsonValue* t = root.find("tempo"))
            for (u32 i = 0; i < t->count(); i++)
                if (t->at(i)->count() == 2)
                    s.tempo.push_back({ static_cast<u32>(t->at(i)->at(0)->number()), std::max(20.0f, static_cast<float>(t->at(i)->at(1)->number())) });
        if (s.tempo.empty()) s.tempo.push_back({ 0, 120 });
        const nx::JsonValue* ins = root.find("instruments");
        for (u32 i = 0; ins && i < ins->count(); i++)
        {
            const nx::JsonValue* v = ins->at(i);
            Instrument in;
            in.name = text(v, "name");
            in.kind = text(v, "kind");
            in.preset = text(v, "preset");
            in.attack = static_cast<float>(number(v, "attack", 0.002));
            in.decay = static_cast<float>(number(v, "decay", 0.1));
            in.sustain = static_cast<float>(number(v, "sustain", 1));
            in.release = static_cast<float>(number(v, "release", 0.08));
            in.gain = static_cast<float>(number(v, "gain", 1));
            const nx::JsonValue* knobs = v->find("knobs");
            for (u32 k = 0; knobs && k < knobs->count(); k++)
                if (knobs->at(k)->type() == nx::JsonValue::Type::Number) in.knobs.push_back({ knobs->key(k), static_cast<float>(knobs->at(k)->number()) });
            if (in.kind == "drum") makeDrum(in);
            if (in.kind == "cloud") makeCloud(in);
            const nx::JsonValue* map = v->find("map");
            for (u32 k = 0; map && k < map->count() && k < 128; k++) in.map[k] = static_cast<u8>(map->at(k)->number());
            const nx::JsonValue* samples = v->find("samples");
            for (u32 k = 0; samples && k < samples->count(); k++)
            {
                const nx::JsonValue* m = samples->at(k);
                const double at = number(m, "at", 0), frames = number(m, "frames", 0);
                if (!fits(at, frames * 2)) { why = path + " is cut short"; return false; }
                auto data = std::make_shared<std::vector<short>>(static_cast<size_t>(frames));
                if (frames > 0) memcpy(data->data(), blob + static_cast<size_t>(at), static_cast<size_t>(frames) * 2);
                Sample sm;
                sm.data = data;
                sm.loopStart = static_cast<u32>(number(m, "loopStart", 0));
                sm.loopLength = static_cast<u32>(number(m, "loopLength", 0));
                if (static_cast<nx::u64>(sm.loopStart) + sm.loopLength > data->size()) sm.loopStart = sm.loopLength = 0;
                sm.pingpong = number(m, "pingpong", 0) != 0;
                sm.rate = std::max(1.0, number(m, "rate", kRate));
                in.samples.push_back(sm);
            }
            s.instruments.push_back(std::move(in));
        }
        const nx::JsonValue* tracks = root.find("tracks");
        for (u32 i = 0; tracks && i < tracks->count(); i++)
        {
            const nx::JsonValue* v = tracks->at(i);
            Track t;
            t.name = text(v, "name");
            t.instrument = static_cast<u16>(number(v, "instrument", 0));
            t.volume = static_cast<float>(number(v, "volume", 1));
            t.pan = static_cast<float>(number(v, "pan", 0));
            t.mute = number(v, "mute", 0) != 0;
            t.solo = number(v, "solo", 0) != 0;
            readEffects(v->find("effects"), t.effects);
            readLanes(v->find("automation"), t.lanes);
            const nx::JsonValue* touches = v->find("touches");
            for (u32 k = 0; touches && k < touches->count(); k++)
            {
                const nx::JsonValue& p = *touches->at(k);
                if (p.count() != 6) continue;
                auto at = [&](u32 i) { return static_cast<float>(p.at(i)->number()); };
                t.touches.push_back({ static_cast<u32>(p.at(0)->number()), at(1), at(2), std::max(0.001f, at(3)), std::max(0.001f, at(4)), at(5) });
            }
            std::stable_sort(t.touches.begin(), t.touches.end(), [](const Touch& a, const Touch& b) { return a.at < b.at; });
            if (!readNotes(v->find("notes"), blob, blobSize, t.notes)) { why = path + " is cut short"; return false; }
            const nx::JsonValue* patterns = v->find("patterns");
            for (u32 k = 0; patterns && k < patterns->count(); k++)
            {
                Pattern p;
                p.name = text(patterns->at(k), "name");
                p.length = std::max(1u, static_cast<u32>(number(patterns->at(k), "length", kBar)));
                if (!readNotes(patterns->at(k)->find("notes"), blob, blobSize, p.notes)) { why = path + " is cut short"; return false; }
                t.patterns.push_back(std::move(p));
            }
            const nx::JsonValue* clips = v->find("clips");
            for (u32 k = 0; clips && k < clips->count(); k++)
                if (clips->at(k)->count() == 2)
                    t.clips.push_back({ static_cast<u32>(clips->at(k)->at(0)->number()), static_cast<u16>(clips->at(k)->at(1)->number()) });
            arrange(t);
            sortNotes(t);
            s.tracks.push_back(std::move(t));
        }
        readEffects(root.find("master"), s.master);
        song = std::move(s);
        return true;
    }
}
