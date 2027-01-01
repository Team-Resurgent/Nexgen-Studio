// The channel rack, the playlist, the piano roll, the mixer and the effects. All draw with the song held.
#include "gpusynth.h"
#include "swarm.h"
#include "singer.h"
#include "helpers.h"
#include "synth.h"
#include "ui_app.h"

#include "base/json_value.h"

#include <math.h>

#include <cmath>
#include <stdio.h>
#include <string.h>

namespace studio
{
    namespace
    {
        const char* const kNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const char* const kScales[] = { "major", "minor", "chromatic" };
        constexpr u32 kStep = kBeat / 4;

        // The key a track mostly plays: where its steps go.
        float usualKey(const std::vector<Note>& notes)
        {
            int count[128] = {};
            float best = 60;
            int most = 0;
            for (const Note& n : notes)
            {
                const int k = std::max(0, std::min(127, static_cast<int>(n.key + 0.5f)));
                if (++count[k] > most) { most = count[k]; best = static_cast<float>(k); }
            }
            return best;
        }

        // A note's loudness changed: a module's is in its curve.
        void setVelocity(Note& n, float v)
        {
            const float by = v / std::max(0.01f, n.velocity);
            for (Point& p : n.curve) p.level = std::min(1.0f, p.level * by);
            n.velocity = v;
        }

        void transpose(Note& n, float by)
        {
            const float to = std::max(0.0f, std::min(127.0f, n.key + by));
            for (Point& p : n.curve) p.key += to - n.key;
            n.key = to;
        }

        // A module's "Channel 5: bass" is "5 bass" where there is little room.
        std::string brief(const std::string& name)
        {
            const size_t colon = name.find(": ");
            if (name.compare(0, 8, "Channel ") != 0 || colon == std::string::npos) return name;
            return name.substr(8, colon - 8) + " " + name.substr(colon + 2);
        }

        std::string freshName(const Track& t)
        {
            for (size_t n = t.patterns.size() + 1;; n++)
            {
                const std::string name = "Pattern " + std::to_string(n);
                bool used = false;
                for (const Pattern& p : t.patterns) used = used || p.name == name;
                if (!used) return name;
            }
        }
    }

    int App::patternOf(size_t i)
    {
        const Track& t = session.song.tracks[i];
        if (t.patterns.empty()) return -1;
        current.resize(session.song.tracks.size(), 0);
        current[i] = std::max(0, std::min(current[i], static_cast<int>(t.patterns.size()) - 1));
        return current[i];
    }

    std::vector<Note>& App::editing(size_t i)
    {
        const int p = patternOf(i);
        Track& t = session.song.tracks[i];
        return p < 0 ? t.notes : t.patterns[static_cast<size_t>(p)].notes;
    }

    u32 App::editLength(size_t i)
    {
        const int p = patternOf(i);
        return p < 0 ? session.song.length : session.song.tracks[i].patterns[static_cast<size_t>(p)].length;
    }

    void App::notesChanged(size_t i)
    {
        std::vector<Note>& notes = editing(i);
        std::stable_sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
        arrange(session.song.tracks[i]);
        renderer.resync(session.song);
        touched();
    }

    void App::select(int track)
    {
        if (track != selected) { panelScroll = 0; lyricNote = -1; }
        selected = track;
    }

    std::vector<Lane>* App::lanesShown()
    {
        Song& song = session.song;
        if (laneKnob.empty()) return nullptr;
        if (laneTrack >= static_cast<int>(song.tracks.size())) return nullptr;
        std::vector<Effect>* list = laneTrack < 0 ? &song.master : &song.tracks[static_cast<size_t>(laneTrack)].effects;
        if (laneEffect >= 0) return laneEffect < static_cast<int>(list->size()) ? &(*list)[static_cast<size_t>(laneEffect)].lanes : nullptr;
        return laneTrack < 0 ? nullptr : &song.tracks[static_cast<size_t>(laneTrack)].lanes;
    }

    namespace { constexpr float kMasterRow = 34.0f; }

    void App::showLane(int track, int effect, const std::string& knob)
    {
        laneTrack = track;
        laneEffect = effect;
        laneKnob = knob;
        lanePoint = -1;
        view = 0;
    }

    // Each master effect's main knob as it goes along the song (a filter's cutoff, with its sweep), so that turning
    // it, sweeping it or drawing it is seen.
    void App::masterRows(float x, float y, float w, float gx, float gw, float px)
    {
        Song& song = session.song;
        for (size_t k = 0; k < song.master.size() && k < 4; k++)
        {
            const Effect& e = song.master[k];
            const EffectKind* kind = effectKind(e.type);
            if (!kind) continue;
            // A drawn knob is the one to show; else a filter's cutoff, else the first.
            const EffectKind::Knob* knob = &kind->knobs[e.type == "filter" ? 1 : 0];
            const Lane* lane = findLane(e.lanes, knob->name);
            for (const auto& n : kind->knobs)
                if (!lane && n.name && findLane(e.lanes, n.name)) { knob = &n; lane = findLane(e.lanes, n.name); }
            const bool cutoff = strcmp(knob->name, "cutoff") == 0;
            auto turnedAt = [&](const char* name, double unit, float otherwise) {
                const Lane* l = findLane(e.lanes, name);
                const float v = e.get(name, otherwise);
                return l ? laneValue(*l, unit, v) : v;
            };
            bool swept = false;
            // As the engine plays it: from the cutoff to sweepTo over sweepBars, and round again.
            auto valueAt = [&](double unit) {
                float v = turnedAt(knob->name, unit, knob->start);
                const float to = cutoff ? turnedAt("sweepTo", unit, 0) : 0.0f;
                if (to > 20)
                {
                    const double span = std::max(1.0f, turnedAt("sweepBars", unit, 8)) * kBar;
                    v *= std::pow(to / v, static_cast<float>(std::fmod(unit, span) / span));
                    swept = true;
                }
                return v;
            };
            const float ry = y + k * kMasterRow, tall = kMasterRow - 8;
            canvas.rect(x + 2, ry, w - 4, kMasterRow - 2, rgb(0x262b31));
            canvas.clip(gx, ry, gw, kMasterRow);
            for (float cx = gx; cx < gx + gw; cx += 3)
            {
                const double unit = listX + (cx - gx) / px;
                if (unit > song.length) break;
                const float v = valueAt(unit);
                const bool curved = cutoff;
                float t = curved ? std::log(std::max(knob->low, v) / knob->low) / std::log(knob->high / knob->low) : (v - knob->low) / (knob->high - knob->low);
                t = std::max(0.0f, std::min(1.0f, t));
                canvas.rect(cx, ry + 3 + tall * (1 - t), 3, 2, rgb(lane || swept ? 0xd9a05b : 0x8d98a6));
            }
            const float head = gx + static_cast<float>(unitsAt(song, renderer.position()) - listX) * px;
            if (head >= gx && head < gx + gw) canvas.rect(head, ry, 2, kMasterRow - 2, rgb(0xd9a05b));
            canvas.noClip();
            const float now = valueAt(unitsAt(song, renderer.position()));
            char number[48];
            snprintf(number, sizeof(number), cutoff ? "%s %.0f Hz" : "%s %.3g", knob->name, now);
            text("master " + e.type, x + 8, ry + 2, rgb(0xf0cf7a), true);
            text(number, x + 8, ry + 16, rgb(0xaeb8c4), true);
            if (over(x, ry, w, kMasterRow - 2))
                hint = lane ? "Drawn by hand, so its slider does nothing. Click the name to edit it, then Clear to give the slider back."
                     : swept ? "Sweeping: cutoff slides to sweepTo over sweepBars, then starts again. Set sweepTo to off to stop."
                             : "Steady: move the slider under Effects and this line follows. Click the name to draw it along the song.";
            if (over(x, ry, gx - x, kMasterRow - 2) && pressed && dragging.empty()) showLane(-1, static_cast<int>(k), knob->name);
        }
    }

    // The selected track's sound: what it is, what it looks like and every knob it has.
    void App::soundView(float x, float y, float w, float h)
    {
        Song& song = session.song;
        canvas.rect(x, y, w, h, rgb(0x2b3138));
        if (button("Close", x + w - 58, y + 5, 52, 22)) { view = 0; return; }
        if (selected < 0 || selected >= static_cast<int>(song.tracks.size()) || song.tracks[static_cast<size_t>(selected)].instrument >= song.instruments.size())
        {
            text("Click a channel in the rack to edit its sound.", x + 10, y + 10, rgb(0xaeb8c4));
            return;
        }
        Track& t = song.tracks[static_cast<size_t>(selected)];
        Instrument& in = song.instruments[t.instrument];
        const bool synth = in.kind == "synth", drum = in.kind == "drum", sample = in.kind == "sample";
        text(t.name + ": " + in.kind + " " + (sample && in.preset == "wav" ? in.name : in.preset), x + 10, y + 8, rgb(0xffffff), true);
        const float key = drum ? 60.0f : usualKey(t.notes);
        float bx = x + w - 58;
        auto tool = [&](const char* label, float wide, const char* what) {
            bx -= wide + 4;
            if (over(bx, y + 5, wide, 22)) hint = what;
            return button(label, bx, y + 5, wide, 22);
        };
        if (tool("Hear", 44, "Plays the sound once (Play must be stopped).")) hear(in, key, "la");
        if ((synth || drum) && tool("Reset", 48, "Every knob back to how the preset has it."))
        {
            session.remember();
            const std::string kind = in.kind, preset = in.preset;
            setPreset(in, kind, preset);
            renderer.seek(song, renderer.position());
            touched();
            soundTurned = true;
        }
        if (tool("Load WAV...", 88, "Your own recording (WAV or Ogg) becomes this channel's sound. Its notes stay.")) act = "sound-wav";
        if (sample && !in.samples.empty() && in.samples[0].data)
        {
            if (tool("Fade out", 64, "Fades the recording away over its last third.")) changeSample("fade");
            if (tool("Trim", 40, "Cuts the silence from its start and end.")) changeSample("trim");
            if (tool("Louder", 54, "As loud as it can go without distorting.")) changeSample("louder");
            if (tool("Reverse", 58, "Backwards.")) changeSample("reverse");
        }

        // Its shape: a synth's note flown on the spot, a drum's or a recording's own samples.
        const float gx = x + 8, gy = y + 32, gw = w - 16, gh = std::min(84.0f, h * 0.25f);
        canvas.rect(gx, gy, gw, gh, rgb(0x1a1e23));
        std::string now = std::to_string(selected) + in.kind + in.preset + std::to_string(key) + std::to_string(in.attack) + std::to_string(in.decay)
            + std::to_string(in.sustain) + std::to_string(in.release);
        for (const Param& p : in.knobs) now += p.name + std::to_string(p.value);
        if (!in.samples.empty()) now += std::to_string(reinterpret_cast<size_t>(in.samples[0].data.get()));
        if (now != shapeOf)
        {
            shapeOf = now;
            shape.clear();
            if (synth || in.kind == "voice")
            {
                shape.assign(kRate, 0.0f);
                SynthVoice voice;
                renderSynth(voice, in, key, 0.8f, "la", kRate / 2, shape.data(), static_cast<u32>(shape.size()));
            }
            else if (!in.samples.empty() && in.samples[0].data)
                for (short s : *in.samples[0].data) shape.push_back(s / 32768.0f);
        }
        float top = 0.001f;
        for (float s : shape) top = std::max(top, std::fabs(s));
        for (float cx = 0; cx < gw && !shape.empty(); cx += 2)
        {
            const size_t from = static_cast<size_t>(cx / gw * shape.size()), to = std::min(shape.size(), static_cast<size_t>((cx + 2) / gw * shape.size()) + 1);
            float low = 0, high = 0;
            for (size_t i = from; i < to; i++) { low = std::min(low, shape[i]); high = std::max(high, shape[i]); }
            const float middle = gy + gh / 2, half = (gh / 2 - 3) / std::max(1.0f, top);
            canvas.rect(gx + cx, middle - high * half, 2, std::max(1.0f, (high - low) * half), rgb(trackColour(static_cast<size_t>(selected))));
        }
        if (shape.empty()) text("No shape to draw for this kind of sound.", gx + 8, gy + 8, rgb(0x8d98a6), true);

        const SoundKnob* knobs = synth ? kSynthKnobs : drum ? kDrumKnobs : nullptr;
        const u32 count = synth ? kSynthKnobCount : drum ? kDrumKnobCount : 0;
        const float rows = gy + gh + 8, wide = (w - 16) / 3;
        const u32 down_ = static_cast<u32>(std::max(1.0f, (y + h - rows) / 19.0f));
        for (u32 i = 0; i < count; i++)
        {
            const float sx = x + 8 + (i / down_) * wide, sy = rows + (i % down_) * 19;
            if (sx >= x + w - 40) break;
            float v = soundKnob(in, knobs[i].name);
            const bool curved = std::string(knobs[i].name) == "cutoff" || std::string(knobs[i].name) == "tone";
            if (over(sx, sy, wide - 6, 16)) hint = std::string(knobs[i].name) + ": " + knobs[i].about + ".";
            if (slider("k" + std::to_string(selected) + knobs[i].name, knobs[i].name, v, knobs[i].low, knobs[i].high, sx, sy, wide - 6, curved))
            {
                setSoundKnob(in, knobs[i].name, v);
                touched();
                soundTurned = true;
            }
        }
        if (!count)
            text(sample ? "A recording: its shape is above, and the buttons change it." : "This kind has its knobs in the panel on the right.",
                 x + 10, rows, rgb(0xaeb8c4), true);
        // Tried when the knob is let go, not all the way there.
        if (soundTurned && !down)
        {
            soundTurned = false;
            hear(in, key, "la");
        }
    }

    void App::loadSound(const std::string& path)
    {
        Song& song = session.song;
        if (selected < 0 || selected >= static_cast<int>(song.tracks.size())) return;
        std::vector<short> mono;
        std::string why;
        if (!readAudio(path, mono, why)) { message = why; return; }
        if (mono.empty()) { message = "There is nothing in that recording."; return; }
        session.remember();
        Instrument made;
        made.kind = "sample";
        made.preset = "wav";
        const size_t slash = path.find_last_of("\\/");
        made.name = path.substr(slash == std::string::npos ? 0 : slash + 1);
        made.release = static_cast<float>(mono.size()) / kRate;
        Sample s;
        s.data = std::make_shared<std::vector<short>>(std::move(mono));
        made.samples.push_back(std::move(s));
        // Its own instrument: another track sharing the old one keeps it.
        Track& t = song.tracks[static_cast<size_t>(selected)];
        const u16 was_ = t.instrument;
        song.instruments.push_back(std::move(made));
        t.instrument = static_cast<u16>(song.instruments.size() - 1);
        for (Note& n : t.notes)
            if (n.instrument == was_) n.instrument = t.instrument;
        for (Pattern& p : t.patterns)
            for (Note& n : p.notes)
                if (n.instrument == was_) n.instrument = t.instrument;
        renderer.seek(song, renderer.position());
        touched();
        hear(song.instruments.back(), 60);
        message = t.name + " now plays " + song.instruments.back().name + ". Undo goes back.";
    }

    void App::changeSample(const std::string& how)
    {
        Song& song = session.song;
        Instrument& in = song.instruments[song.tracks[static_cast<size_t>(selected)].instrument];
        if (in.samples.empty() || !in.samples[0].data) return;
        // A copy changed: what Undo goes back to keeps the old one.
        std::vector<short> data = *in.samples[0].data;
        if (how == "reverse") std::reverse(data.begin(), data.end());
        else if (how == "louder")
        {
            int top = 1;
            for (short s : data) top = std::max(top, std::abs(static_cast<int>(s)));
            for (short& s : data) s = static_cast<short>(s * 32000 / top);
        }
        else if (how == "fade")
        {
            const size_t from = data.size() * 2 / 3;
            for (size_t i = from; i < data.size(); i++) data[i] = static_cast<short>(data[i] * static_cast<float>(data.size() - i) / static_cast<float>(data.size() - from));
        }
        else if (how == "trim")
        {
            size_t from = 0, to = data.size();
            while (from < to && std::abs(static_cast<int>(data[from])) < 250) from++;
            while (to > from && std::abs(static_cast<int>(data[to - 1])) < 250) to--;
            if (from >= to) { message = "It is all silence."; return; }
            data = std::vector<short>(data.begin() + from, data.begin() + to);
        }
        session.remember();
        in.release = static_cast<float>(data.size()) / kRate;
        in.samples[0].loopStart = in.samples[0].loopLength = 0;
        in.samples[0].data = std::make_shared<std::vector<short>>(std::move(data));
        renderer.seek(song, renderer.position());
        touched();
        soundTurned = true;
    }

    // The strip under the playlist: a knob's value drawn along the song.
    void App::automation(float x, float y, float w, float h, float gx, float gw, float px)
    {
        Song& song = session.song;
        std::vector<Lane>* lanes = lanesShown();
        if (!lanes) { laneKnob.clear(); return; }
        float low = 0, high = 1, otherwise = 0.5f;
        std::string of = laneTrack < 0 ? "Master" : song.tracks[static_cast<size_t>(laneTrack)].name, what = laneKnob;
        if (laneEffect >= 0)
        {
            const Effect& e = laneTrack < 0 ? song.master[static_cast<size_t>(laneEffect)] : song.tracks[static_cast<size_t>(laneTrack)].effects[static_cast<size_t>(laneEffect)];
            what = e.type + " " + laneKnob;
            if (const EffectKind* k = effectKind(e.type))
                for (const auto& n : k->knobs)
                    if (n.name && laneKnob == n.name) { low = n.low; high = n.high; otherwise = e.get(n.name, n.start); }
        }
        else if (laneKnob == "volume") { high = 2; otherwise = song.tracks[static_cast<size_t>(laneTrack)].volume; }
        else if (laneKnob == "pan") { low = -1; otherwise = song.tracks[static_cast<size_t>(laneTrack)].pan; }
        else
        {
            const Track& t = song.tracks[static_cast<size_t>(laneTrack)];
            if (t.instrument < song.instruments.size())
                for (const Param& p : song.instruments[t.instrument].knobs)
                    if (p.name == laneKnob) otherwise = p.value;
        }
        const bool curved = laneKnob == "cutoff";
        const float top = y + 24, tall = h - 30;
        auto yOf = [&](float v) {
            const float t = curved ? std::log(std::max(low, v) / low) / std::log(high / low) : (v - low) / (high - low);
            return top + tall * (1 - std::max(0.0f, std::min(1.0f, t)));
        };
        auto valueAt = [&](float at) {
            const float t = std::max(0.0f, std::min(1.0f, 1 - (at - top) / tall));
            return curved ? low * std::pow(high / low, t) : low + (high - low) * t;
        };
        auto xOf = [&](double unit) { return gx + static_cast<float>(unit - listX) * px; };

        canvas.rect(x, y, w, h, rgb(0x262b31));
        canvas.rect(x, y, w, 1, rgb(0x67727f));
        text("Automation: " + of.substr(0, 16) + ", " + what, x + 8, y + 5, rgb(0xf0cf7a), true);
        if (button("Clear", x + w - 110, y + 3, 48, 18))
        {
            session.remember();
            lanes->erase(std::remove_if(lanes->begin(), lanes->end(), [&](const Lane& l) { return l.knob == laneKnob; }), lanes->end());
            touched();
        }
        if (button("Close", x + w - 56, y + 3, 50, 18)) { laneKnob.clear(); return; }
        size_t at = 0;
        while (at < lanes->size() && (*lanes)[at].knob != laneKnob) at++;
        const bool exists = at < lanes->size();
        char number[24];
        snprintf(number, sizeof(number), fabsf(high) >= 100 ? "%.0f" : "%.3g", high);
        text(number, x + 8, top, rgb(0x8d98a6), true);
        snprintf(number, sizeof(number), fabsf(low) >= 100 ? "%.0f" : "%.3g", low);
        text(number, x + 8, top + tall - 12, rgb(0x8d98a6), true);

        canvas.clip(gx, top - 4, gw, tall + 8);
        for (u32 bar = 0; bar <= song.length / kBar; bar++) canvas.rect(xOf(bar * static_cast<double>(kBar)), top, 1, tall, rgb(bar % 4 == 0 ? 0x48515d : 0x343b43));
        // The line, or where the knob rests while there is none.
        for (float cx = gx; cx < gx + gw; cx += 3)
        {
            const double unit = listX + (cx - gx) / px;
            if (unit > song.length) break;
            const float v = exists ? laneValue((*lanes)[at], unit, otherwise) : otherwise;
            canvas.rect(cx, yOf(v), 3, 2, rgb(exists ? 0xd9a05b : 0x6b7582));
        }
        if (exists)
            for (const Key& k : (*lanes)[at].keys) canvas.rect(xOf(k.at) - 4, yOf(k.value) - 4, 8, 8, rgb(0xf2f5f8));
        canvas.noClip();

        const double unit = std::max(0.0, std::min<double>(song.length, listX + (mx - gx) / px));
        const u32 snapped = ctrl ? static_cast<u32>(unit) : static_cast<u32>(unit / kBeat + 0.5) * kBeat;
        int under = -1;
        if (exists)
            for (size_t k = 0; k < (*lanes)[at].keys.size(); k++)
                if (std::fabs(xOf((*lanes)[at].keys[k].at) - mx) < 7 && std::fabs(yOf((*lanes)[at].keys[k].value) - my) < 9) under = static_cast<int>(k);
        const bool inside = over(gx - 4, top - 5, gw + 8, tall + 10) && dragging.empty();
        if (inside && rightPressed && under >= 0)
        {
            keep();
            (*lanes)[at].keys.erase((*lanes)[at].keys.begin() + under);
            if ((*lanes)[at].keys.empty()) lanes->erase(lanes->begin() + at);
            touched();
            return;
        }
        if (inside && pressed)
        {
            keep();
            if (!exists) lanes->push_back({ laneKnob, {} });
            std::vector<Key>& points = (*lanes)[at].keys;
            if (under < 0)
            {
                size_t i = 0;
                while (i < points.size() && points[i].at <= snapped) i++;
                points.insert(points.begin() + i, { snapped, valueAt(my) });
                under = static_cast<int>(i);
                touched();
            }
            lanePoint = under;
            drag = Drag::Point;
        }
        if (drag == Drag::Point && down && exists && lanePoint >= 0 && lanePoint < static_cast<int>((*lanes)[at].keys.size()))
        {
            std::vector<Key>& points = (*lanes)[at].keys;
            Key& k = points[static_cast<size_t>(lanePoint)];
            // Held between its neighbours, so it stays the one held.
            const u32 lo = lanePoint > 0 ? points[static_cast<size_t>(lanePoint - 1)].at : 0;
            const u32 hi = lanePoint + 1 < static_cast<int>(points.size()) ? points[static_cast<size_t>(lanePoint + 1)].at : song.length;
            const u32 to = std::max(lo, std::min(hi, snapped));
            const float v = valueAt(my);
            if (to != k.at || std::fabs(v - k.value) > (high - low) * 0.002f)
            {
                k.at = to;
                k.value = v;
                touched();
            }
        }
    }

    void App::addTrack(const std::string& kind)
    {
        Song& song = session.song;
        const char* const* list = kind == "synth" ? kSynths : kind == "drum" ? kDrums : kind == "voice" ? kVoices : kind == "cloud" ? kClouds : kind == "singer" ? kSingers : kSwarms;
        const u32 count = kind == "synth" ? kSynthCount : kind == "drum" ? kDrumCount : kind == "voice" ? kVoiceCount : kind == "cloud" ? kCloudCount : kind == "singer" ? kSingerCount : kSwarmCount;
        u32 used = 0;
        for (const Track& t : song.tracks)
            if (t.instrument < song.instruments.size() && song.instruments[t.instrument].kind == kind) used++;
        const std::string preset = list[used % count];
        std::string name = preset;
        for (int n = 2; findTrack(song, name) >= 0; n++) name = preset + " " + std::to_string(n);
        std::string json = "{\"name\":";
        nx::jsonQuote(json, name);
        json += ",\"kind\":\"" + kind + "\",\"preset\":\"" + preset + "\"}";
        if (!run("add_track", json)) return;
        // It starts with a pattern of a bar, all along the song: a step put in it is heard at once.
        Track& t = song.tracks.back();
        // (Four bars for the pads and flocks, which are for chords that change.)
        const u32 length = kind == "cloud" || kind == "swarm" ? kBar * 4 : kBar;
        // A singer's line goes along the whole song, not a pattern round and round.
        if (kind != "singer")
        {
            t.patterns.push_back({ "Pattern 1", length, {} });
            for (u32 at = 0; at < song.length; at += length) t.clips.push_back({ at, 0 });
        }
        current.resize(song.tracks.size(), 0);
        select(static_cast<int>(song.tracks.size()) - 1);
        renderer.resync(song);
    }

    // --- The channel rack: a row a track, sixteen steps of one bar ---

    void App::rack(float x, float y, float w, float h)
    {
        Song& song = session.song;
        canvas.rect(x, y, w, h, rgb(0x343b44));
        const int bars = static_cast<int>(std::max(1u, song.length / kBar));
        if (playing) page = static_cast<int>(unitsAt(song, renderer.position())) / static_cast<int>(kBar);
        page = std::max(0, std::min(page, bars - 1));
        text("Channel rack", x + 8, y + 5, rgb(0xffffff), true);
        // The bar shown, by itself: round and round until stopped, and it goes where < and > go.
        auto loops = [&](int bar) { return renderer.loopStart == bar * kBar && renderer.loopEnd == (bar + 1) * kBar; };
        auto loop = [&](int bar) {
            renderer.loopStart = bar * kBar;
            renderer.loopEnd = (bar + 1) * kBar;
            renderer.seek(song, framesAt(song, bar * static_cast<double>(kBar)));
        };
        auto turn = [&](int to) {
            const bool was = loops(page);
            page = std::max(0, std::min(to, bars - 1));
            if (was && !loops(page)) { loop(page); message = "Looping bar " + std::to_string(page + 1) + "."; }
        };
        const bool sounding = playing && loops(page);
        if (button(sounding ? "Stop bar" : "Play bar", x + w - 214, y + 3, 76, 20, sounding))
        {
            if (sounding) renderer.loopStart = renderer.loopEnd = 0;
            else loop(page);
            if (sounding || !playing) act = "play";
            message = sounding ? "Playing the whole song again." : "Looping bar " + std::to_string(page + 1) + ".";
        }
        if (button("<", x + w - 130, y + 3, 24, 20)) turn(page - 1);
        text("bar " + std::to_string(page + 1), x + w - 96, y + 5, rgb(0xe6eaf0), true);
        if (button(">", x + w - 32, y + 3, 24, 20)) turn(page + 1);

        const float rowH = 27, listY = y + 28, listH = h - 28 - 30;
        if (over(x, listY, w, listH)) rackScroll -= wheel * 30;
        rackScroll = std::max(0.0f, std::min(rackScroll, std::max(0.0f, song.tracks.size() * rowH - listH)));
        const float nameW = 104, stepsX = x + 26 + nameW + 4;
        const float stepW = (x + w - 6 - stepsX) / 16.5f;
        canvas.clip(x, listY, w, listH);
        const bool inside = over(x, listY, w, listH);
        for (size_t i = 0; i < song.tracks.size(); i++)
        {
            Track& t = song.tracks[i];
            const float ry = listY + i * rowH - rackScroll;
            if (ry + rowH < listY || ry > listY + listH) continue;
            const bool chosen = selected == static_cast<int>(i);
            // The light: lit, it sounds.
            canvas.roundRect(x + 7, ry + 7, 12, 12, 6, rgb(t.mute ? 0x1a1e23 : 0x8fd16a));
            if (inside && pressed && over(x + 3, ry + 3, 20, 20)) { session.remember(); t.mute = !t.mute; touched(); }
            canvas.roundRect(x + 26, ry + 2, nameW, rowH - 5, 4, rgb(chosen ? trackColour(i) : 0x4a545f));
            text(brief(t.name).substr(0, 15), x + 31, ry + 5, rgb(chosen ? 0x14171c : 0xe6eaf0), true);
            if (inside && pressed && over(x + 26, ry, nameW, rowH)) select(static_cast<int>(i));

            const std::vector<Note>& notes = editing(i);
            const u32 patternBars = std::max(1u, editLength(i) / kBar);
            const u32 bar = t.patterns.empty() ? static_cast<u32>(page) : static_cast<u32>(page) % patternBars;
            for (u32 s = 0; s < 16; s++)
            {
                const u32 from = bar * kBar + s * kStep, to = from + kStep;
                const Note* on = nullptr;
                for (const Note& n : notes)
                    if (n.start >= from && n.start < to) { on = &n; break; }
                const float sx = stepsX + s * stepW + (s / 4) * 2.0f;
                const bool odd = (s / 4) % 2 == 1;
                canvas.roundRect(sx, ry + 3, stepW - 2, rowH - 7, 3, rgb(on ? 0xdfe7ee : odd ? 0x6b4f57 : 0x56616d));
                if (on) canvas.rect(sx + 2, ry + rowH - 8, (stepW - 6) * std::max(0.1f, on->velocity), 2, rgb(trackColour(i)));
                const bool here = inside && over(sx, ry + 3, stepW - 2, rowH - 7) && drag == Drag::None && dragging.empty();
                if (!here || !(pressed || rightPressed)) continue;
                select(static_cast<int>(i));
                std::vector<Note>& into = editing(i);
                if (on)
                {
                    session.remember();
                    into.erase(std::remove_if(into.begin(), into.end(), [&](const Note& n) { return n.start >= from && n.start < to; }), into.end());
                    notesChanged(i);
                }
                else if (pressed && t.instrument < song.instruments.size())
                {
                    Note n;
                    n.start = from;
                    n.length = kStep;
                    n.key = usualKey(t.notes.empty() ? into : t.notes);
                    n.instrument = t.instrument;
                    session.remember();
                    into.push_back(n);
                    hear(song.instruments[t.instrument], n.key);
                    notesChanged(i);
                }
                break;
            }
        }
        // Where the playing is.
        if (playing)
        {
            const u32 s = static_cast<u32>(unitsAt(song, renderer.position())) % kBar / kStep;
            canvas.rect(stepsX + s * stepW + (s / 4) * 2.0f, listY, stepW - 2, 2, rgb(0xd9a05b));
        }
        if (song.tracks.empty()) text("No channels yet: add one below.", x + 12, listY + 8, rgb(0xaeb8c4), true);
        canvas.noClip();
        const float by = y + h - 26;
        const float add = std::min(62.0f, (w - 80) / 6);
        if (button("+ Synth", x + 6, by, add - 3, 22)) addTrack("synth");
        if (button("+ Drum", x + 6 + add, by, add - 3, 22)) addTrack("drum");
        if (button("+ Voice", x + 6 + add * 2, by, add - 3, 22)) addTrack("voice");
        if (button("+ Pad", x + 6 + add * 3, by, add - 3, 22)) addTrack("cloud");
        if (button("+ Flock", x + 6 + add * 4, by, add - 3, 22)) addTrack("swarm");
        if (button("+ Singer", x + 6 + add * 5, by, add - 3, 22)) addTrack("singer");
        if (selected >= 0 && !song.tracks.empty() && button("Remove", x + w - 68, by, 62, 22))
        {
            std::string json = "{\"track\":";
            nx::jsonQuote(json, song.tracks[static_cast<size_t>(selected)].name);
            current.erase(current.begin() + selected);
            run("set_track", json + ",\"remove\":true}");
            renderer.seek(song, renderer.position());
            rollTrack = -1;
            selected = std::min(selected, static_cast<int>(song.tracks.size()) - 1);
        }
    }

    // The selected track's patterns: made, chosen, added to.
    void App::patternTools(float x, float y)
    {
        Song& song = session.song;
        if (selected < 0 || selected >= static_cast<int>(song.tracks.size())) return;
        const size_t i = static_cast<size_t>(selected);
        Track& t = song.tracks[i];
        if (t.patterns.empty())
        {
            if (button("Make patterns", x, y, 104, 20))
            {
                session.remember();
                makePatterns(t, makeBars);
                touched();
            }
            if (button(std::to_string(makeBars) + (makeBars == 1 ? " bar" : " bars"), x + 108, y, 54, 20)) makeBars = makeBars >= 4 ? 1 : makeBars * 2;
            return;
        }
        const int at = patternOf(i), count = static_cast<int>(t.patterns.size());
        if (button("<", x, y, 22, 20)) current[i] = (at + count - 1) % count;
        canvas.roundRect(x + 25, y, 108, 20, 4, rgb(trackColour(i)));
        text(t.patterns[static_cast<size_t>(at)].name.substr(0, 14), x + 30, y + 3, rgb(0x14171c), true);
        if (button(">", x + 136, y, 22, 20)) current[i] = (at + 1) % count;
        if (button("New", x + 164, y, 40, 20) || button("Copy", x + 208, y, 44, 20))
        {
            Pattern p;
            if (mx >= x + 208) p = t.patterns[static_cast<size_t>(at)];
            else p.length = t.patterns[static_cast<size_t>(at)].length;
            p.name = freshName(t);
            session.remember();
            t.patterns.push_back(std::move(p));
            current[i] = count;
            touched();
            return;
        }
        Pattern& p = t.patterns[static_cast<size_t>(patternOf(i))];
        int change = 0;
        if (button("-", x + 260, y, 20, 20)) change = -1;
        text(std::to_string(p.length / kBar) + (p.length == kBar ? " bar" : " bars"), x + 284, y + 3, rgb(0xe6eaf0), true);
        if (button("+", x + 326, y, 20, 20)) change = 1;
        if (change)
        {
            session.remember();
            p.length = static_cast<u32>(std::max(1, std::min(64, static_cast<int>(p.length / kBar) + change))) * kBar;
            arrange(t);
            renderer.resync(song);
            touched();
        }
        if (button("Unpattern", x + 354, y, 76, 20))
        {
            session.remember();
            unmakePatterns(t);
            touched();
        }
    }

    // --- The playlist: the song along, a row a track ---

    void App::playlist(float x, float y, float w, float h)
    {
        Song& song = session.song;
        canvas.rect(x, y, w, h, rgb(0x2b3138));
        patternTools(x + 6, y + 3);

        const float laneH = laneKnob.empty() ? 0.0f : std::min(150.0f, h * 0.45f);
        const float full = h;
        // The master's effects, a thin row each, while no knob's strip is open.
        const float rowsH = laneKnob.empty() ? std::min<size_t>(4, song.master.size()) * kMasterRow : 0.0f;
        h -= laneH + rowsH;
        const float labelW = 92, ruler = y + 26, gridY = ruler + 16, gridH = y + h - gridY;
        const float gx = x + labelW, gw = w - labelW - 4;
        const float rowH = 42;
        if (over(x, ruler, w, h - 26))
        {
            if (ctrl && wheel != 0)
            {
                const float under = listX + (mx - gx) / (gw / song.length * listZoom);
                listZoom = std::max(1.0f, std::min(64.0f, listZoom * (wheel > 0 ? 1.25f : 0.8f)));
                listX = under - (mx - gx) / (gw / song.length * listZoom);
            }
            else if (shift) listX -= wheel * song.length / listZoom / 10;
            else listScroll -= wheel * 30;
            listX += wheelX * song.length / listZoom / 10;
        }
        const float px = gw / song.length * listZoom;    // pixels a unit
        listX = std::max(0.0f, std::min(listX, song.length - gw / px));
        listScroll = std::max(0.0f, std::min(listScroll, std::max(0.0f, song.tracks.size() * rowH + 20 - gridH)));
        auto at = [&](double unit) { return gx + static_cast<float>(unit - listX) * px; };
        const double unit = listX + (mx - gx) / px;

        // The ruler and the bars.
        canvas.rect(gx, ruler, gw, 16, rgb(0x1f2328));
        canvas.clip(gx, ruler, gw, h - 26);
        for (u32 bar = 0; bar <= song.length / kBar; bar++)
        {
            const float bx = at(bar * static_cast<double>(kBar));
            const bool four = bar % 4 == 0;
            if (kBar * px < 14 && !four) continue;
            canvas.rect(bx, gridY, 1, gridH, rgb(four ? 0x48515d : 0x363d46));
            if (bar < song.length / kBar && (four || kBar * px > 30)) text(std::to_string(bar + 1), bx + 3, ruler + 1, rgb(0x8d98a6), true);
        }
        canvas.noClip();
        // On the ruler: a click jumps there, a drag marks bars to go round, a right-click lets them go.
        {
            const double here = std::max(0.0, std::min(unit, song.length - 1.0));
            if (over(gx, ruler, gw, 16))
            {
                hint = "Click to jump there. Drag along the bars to loop that section; right-click to play the whole song again.";
                if (pressed && dragging.empty())
                {
                    drag = Drag::Loop;
                    grabUnit = static_cast<float>(here);
                    renderer.seek(song, framesAt(song, here));
                }
                if (rightPressed && renderer.loopEnd > renderer.loopStart)
                {
                    renderer.loopStart = renderer.loopEnd = 0;
                    message = "Playing the whole song again.";
                }
            }
            if (drag == Drag::Loop && down && std::fabs(here - grabUnit) * px > 6)
            {
                const u32 a = static_cast<u32>(std::min<double>(here, grabUnit)) / kBar;
                const u32 b = static_cast<u32>(std::max<double>(here, grabUnit)) / kBar + 1;
                if (renderer.loopStart != a * kBar || renderer.loopEnd != b * kBar)
                {
                    renderer.loopStart = a * kBar;
                    renderer.loopEnd = b * kBar;
                    renderer.seek(song, framesAt(song, a * static_cast<double>(kBar)));
                    message = a + 1 == b ? "Looping bar " + std::to_string(b) + "." : "Looping bars " + std::to_string(a + 1) + " to " + std::to_string(b) + ".";
                }
            }
            if (renderer.loopEnd > renderer.loopStart)
            {
                const float from = std::max(gx, at(renderer.loopStart)), to = std::min(gx + gw, at(renderer.loopEnd));
                if (to > from)
                {
                    canvas.rect(from, ruler + 11, to - from, 5, rgb(0x8fd16a));
                    canvas.rect(from, gridY, to - from, gridH, rgb(0x8fd16a, 0.07f));
                }
            }
        }

        canvas.clip(x, gridY, w, gridH);
        const bool inside = over(x, gridY, w, gridH) && dragging.empty();
        for (size_t i = 0; i < song.tracks.size(); i++)
        {
            Track& t = song.tracks[i];
            const float ry = gridY + i * rowH - listScroll;
            if (ry + rowH < gridY || ry > gridY + gridH) continue;
            const bool chosen = selected == static_cast<int>(i);
            const bool rowHit = inside && my >= ry && my < ry + rowH - 2;
            canvas.rect(x + 2, ry, labelW - 5, rowH - 2, rgb(chosen ? 0x47515d : 0x363e48));
            canvas.rect(x + 2, ry, 3, rowH - 2, rgb(trackColour(i)));
            text(brief(t.name).substr(0, 12), x + 9, ry + 13, rgb(0xe6eaf0), true);
            canvas.rect(gx, ry + rowH - 2, gw, 1, rgb(0x1f2328));
            if (rowHit && (pressed || rightPressed)) select(static_cast<int>(i));
            canvas.clip(gx, gridY, gw, gridH);

            float low = 127, high = 0;
            for (const Note& n : t.notes) { low = std::min(low, n.key); high = std::max(high, n.key); }
            const float span = std::max(12.0f, high - low + 1);
            auto block = [&](double from, double to, const std::string& name) {
                const float bx = at(from), bw = std::max(3.0f, static_cast<float>(to - from) * px - 1);
                canvas.rect(bx, ry + 1, bw, rowH - 4, rgb(trackColour(i), t.mute ? 0.18f : 0.34f));
                canvas.rect(bx, ry + 1, bw, 12, rgb(trackColour(i), t.mute ? 0.4f : 0.85f));
                // In a narrow clip "Pattern 3" is just its number.
                const bool numbered = bw < 62 && name.compare(0, 8, "Pattern ") == 0;
                if (bw > 14) text(numbered ? name.substr(8) : name.substr(0, static_cast<size_t>(bw / 6.5f)), bx + 3, ry + 1, rgb(0x14171c), true);
            };
            auto marks = [&](const Note& n, double shiftBy) {
                const float nx0 = at(n.start + shiftBy);
                if (nx0 > gx + gw || nx0 + n.length * px < gx) return;
                const float ny = ry + 15 + (rowH - 22) * (1 - (n.key - low + 0.5f) / span);
                canvas.rect(nx0, ny, std::max(1.0f, n.length * px - 0.5f), 2, rgb(0xeef2f6, t.mute ? 0.3f : 0.85f));
            };

            // Recorded touches of a flock, along the bottom of its row.
            auto strokes = [&]() {
                for (size_t k = 0; k + 1 < t.touches.size(); k++)
                {
                    if (t.touches[k].push == 0) continue;
                    const float from = std::max(gx, at(t.touches[k].at)), to = std::min(gx + gw, at(t.touches[k + 1].at));
                    if (to > from) canvas.rect(from, ry + rowH - 7, to - from, 3, rgb(t.touches[k].push > 0 ? 0xffd9a0 : 0x6aa0d9));
                }
            };

            const Instrument* in = t.instrument < song.instruments.size() ? &song.instruments[t.instrument] : nullptr;
            const bool recorded = in && in->kind == "sample" && in->preset.empty() && t.patterns.empty() && !t.notes.empty() && t.notes[0].curve.empty()
                && !in->samples.empty() && in->samples[0].data;
            if (!t.patterns.empty())
            {
                int under = -1;
                for (size_t k = 0; k < t.clips.size(); k++)
                {
                    const Clip& c = t.clips[k];
                    if (c.pattern >= t.patterns.size()) continue;
                    const Pattern& p = t.patterns[c.pattern];
                    if (at(c.start) > gx + gw || at(c.start + p.length) < gx) continue;
                    block(c.start, c.start + p.length, p.name);
                    for (const Note& n : p.notes)
                        if (n.start < p.length) marks(n, c.start);
                    if (chosen && c.pattern == patternOf(i)) canvas.rect(at(c.start), ry + rowH - 4, p.length * px - 1, 1, rgb(0xffffff));
                    if (unit >= c.start && unit < c.start + p.length) under = static_cast<int>(k);
                }
                if (rowHit && mx >= gx)
                {
                    if (rightPressed) drag = Drag::Erase;
                    if (drag == Drag::Erase && rightDown && under >= 0)
                    {
                        keep();
                        t.clips.erase(t.clips.begin() + under);
                        arrange(t);
                        renderer.resync(song);
                        touched();
                        under = -1;
                    }
                    else if (pressed && under >= 0)
                    {
                        current[i] = t.clips[static_cast<size_t>(under)].pattern;
                        drag = Drag::Clip;
                        dragTrack = static_cast<int>(i);
                        grabClip = under;
                        grabStart = t.clips[static_cast<size_t>(under)].start;
                        grabUnit = static_cast<float>(unit);
                    }
                    else if (pressed && unit >= 0 && unit < song.length)
                    {
                        const u32 bar = static_cast<u32>(unit) / kBar * kBar;
                        const int p = patternOf(i);
                        const u32 end = bar + t.patterns[static_cast<size_t>(p)].length;
                        keep();
                        t.clips.erase(std::remove_if(t.clips.begin(), t.clips.end(), [&](const Clip& c) { return c.start >= bar && c.start < end; }), t.clips.end());
                        t.clips.push_back({ bar, static_cast<u16>(p) });
                        arrange(t);
                        renderer.resync(song);
                        touched();
                    }
                }
                if (drag == Drag::Clip && down && dragTrack == static_cast<int>(i) && grabClip >= 0 && grabClip < static_cast<int>(t.clips.size()))
                {
                    const double to = grabStart + unit - grabUnit;
                    const u32 bar = static_cast<u32>(std::max(0.0, std::floor(to / kBar + 0.5))) * kBar;
                    Clip& c = t.clips[static_cast<size_t>(grabClip)];
                    if (bar != c.start && bar < song.length)
                    {
                        keep();
                        c.start = bar;
                        arrange(t);
                        renderer.resync(song);
                        touched();
                    }
                }
            }
            else if (recorded)
            {
                // Each recording its own block, with its shape, to be slid along.
                const Sample& s = in->samples[0];
                const std::vector<short>& data = *s.data;
                int under = -1;
                for (size_t k = 0; k < t.notes.size(); k++)
                {
                    const Note& n = t.notes[k];
                    block(n.start, n.start + n.length, t.name);
                    const float from = std::max(gx, at(n.start)), to = std::min(gx + gw, at(n.start + n.length));
                    for (float cx = from; cx < to; cx += 2)
                    {
                        const double a = framesAt(song, listX + (cx - gx) / px) - framesAt(song, n.start);
                        const double b = framesAt(song, listX + (cx + 2 - gx) / px) - framesAt(song, n.start);
                        int top = 0;
                        for (double f = std::max(0.0, a); f < b && f < data.size(); f += 37) top = std::max(top, abs(static_cast<int>(data[static_cast<size_t>(f)])));
                        const float tall = (rowH - 20) * top / 32768.0f;
                        canvas.rect(cx, ry + 26 - tall / 2, 1, std::max(1.0f, tall), rgb(0xeef2f6, 0.8f));
                    }
                    if (unit >= n.start && unit < n.start + n.length) under = static_cast<int>(k);
                }
                if (rowHit && mx >= gx && under >= 0 && rightPressed)
                {
                    keep();
                    t.notes.erase(t.notes.begin() + under);
                    renderer.resync(song);
                    touched();
                }
                else if (rowHit && mx >= gx && under >= 0 && pressed)
                {
                    drag = Drag::Block;
                    dragTrack = static_cast<int>(i);
                    grabClip = under;
                    grabStart = t.notes[static_cast<size_t>(under)].start;
                    grabUnit = static_cast<float>(unit);
                }
                if (drag == Drag::Block && down && dragTrack == static_cast<int>(i) && grabClip >= 0 && grabClip < static_cast<int>(t.notes.size()))
                {
                    const u32 to = static_cast<u32>(std::max(0.0, std::floor((grabStart + unit - grabUnit) / kBeat + 0.5))) * kBeat;
                    if (to != t.notes[static_cast<size_t>(grabClip)].start && to < song.length)
                    {
                        keep();
                        t.notes[static_cast<size_t>(grabClip)].start = to;
                        renderer.resync(song);
                        touched();
                    }
                }
            }
            else
            {
                // Plain notes: a block for each run of bars that has some.
                for (size_t k = 0; k < t.notes.size();)
                {
                    const u32 from = t.notes[k].start / kBar * kBar;
                    u32 to = from + kBar;
                    size_t end = k;
                    for (; end < t.notes.size() && t.notes[end].start < to + 1; end++)
                        to = std::max(to, (t.notes[end].start + std::max(1u, t.notes[end].length) + kBar - 1) / kBar * kBar);
                    to = std::min(to, std::max(song.length, from + kBar));
                    if (at(from) < gx + gw && at(to) > gx)
                    {
                        block(from, to, t.name);
                        for (size_t n = k; n < end; n++) marks(t.notes[n], 0);
                    }
                    k = end;
                }
            }
            strokes();
            const float loud = std::min(1.0f, renderer.peak(i) * t.volume);
            canvas.noClip();
            canvas.clip(x, gridY, w, gridH);
            canvas.rect(gx - 3, ry + (rowH - 2) * (1 - loud), 2, (rowH - 2) * loud, rgb(0x8fd16a));
        }
        if (song.tracks.empty()) text("No tracks yet.", gx + 12, gridY + 10, rgb(0xaeb8c4), true);
        canvas.noClip();
        const float head = at(unitsAt(song, renderer.position()));
        if (head >= gx && head < gx + gw) canvas.rect(head, ruler, 2, y + h - ruler, rgb(0xd9a05b));
        if (rowsH > 0) masterRows(x, y + full - rowsH, w, gx, gw, px);
        if (laneH > 0) automation(x, y + full - laneH, w, laneH, gx, gw, px);
    }

    // --- The piano roll: the selected track's notes, or its pattern's ---

    void App::roll(float x, float y, float w, float h)
    {
        Song& song = session.song;
        canvas.rect(x, y, w, h, rgb(0x2b3138));
        if (selected < 0 || selected >= static_cast<int>(song.tracks.size()))
        {
            text("Choose a channel to write its notes.", x + 16, y + 16, rgb(0xaeb8c4), true);
            return;
        }
        const size_t i = static_cast<size_t>(selected);
        Track& t = song.tracks[i];
        const bool voice = t.instrument < song.instruments.size() && (song.instruments[t.instrument].kind == "voice" || song.instruments[t.instrument].kind == "singer");
        patternTools(x + 6, y + 3);
        const float toolsEnd = x + 6 + (t.patterns.empty() ? 170.0f : 438.0f);
        static const u32 kSnaps[] = { kBeat / 8, kBeat / 4, kBeat / 2, kBeat, kBar };
        static const char* const kSnapNames[] = { "1/32", "1/16", "1/8", "1/4", "bar" };
        u32 s = 0;
        while (s < 4 && kSnaps[s] != snap) s++;
        if (button(std::string("snap ") + kSnapNames[s], toolsEnd, y + 3, 70, 20)) snap = kSnaps[(s + 1) % 5];
        if (voice && button("Lyrics", toolsEnd + 74, y + 3, 56, 20, lyrics)) { lyrics = !lyrics; lyricNote = -1; }
        if (!voice) lyrics = false;

        // The writing helpers: the key, its guide and chords, and a part written to order.
        const Mode mode = keyRoot < 0 ? guessKey(song, -1) : Mode{ keyRoot, keyScale };
        {
            const float ty = y + 26;
            if (button("Scale", x + 6, ty, 50, 20, scaleGuide)) scaleGuide = !scaleGuide;
            if (button(keyRoot < 0 ? "key: auto" : std::string("key: ") + kKeyNames[keyRoot], x + 60, ty, 76, 20)) keyRoot = keyRoot >= 11 ? -1 : keyRoot + 1;
            if (keyRoot < 0) text(modeName(mode), x + 144, ty + 3, rgb(0xaeb8c4), true);
            else if (button(kScaleNames[keyScale], x + 140, ty, 116, 20)) keyScale = (keyScale + 1) % static_cast<int>(kScaleCount);
            if (button("Chord", x + 262, ty, 52, 20, chordStamp)) chordStamp = !chordStamp;
            const Instrument* in = t.instrument < song.instruments.size() ? &song.instruments[t.instrument] : nullptr;
            const bool drums = in && (in->kind == "drum" || (in->kind == "sample" && in->preset.compare(0, 4, "128:") == 0));
            if (in && !drums)
            {
                std::string about = t.name + " " + in->preset;
                for (char& c : about) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
                const auto says = [&](const char* word) { return about.find(word) != std::string::npos; };
                const int usual = says("bass") ? 1 : in->kind == "cloud" || says("chord") || says("pad") ? 2 : says("arp") ? 3 : 0;
                const int part = partChoice < 0 ? usual : partChoice;
                if (button(kParts[part], x + 322, ty, 62, 20)) partChoice = (part + 1) % 4;
                if (button("Suggest", x + 388, ty, 66, 20))
                {
                    std::string json = "{\"track\":";
                    nx::jsonQuote(json, t.name);
                    json += std::string(",\"part\":\"") + kParts[part] + "\",\"seed\":" + std::to_string(++takes);
                    if (keyRoot >= 0) json += std::string(",\"key\":\"") + kKeyNames[keyRoot] + " " + kScaleNames[keyScale] + "\"";
                    if (run("suggest", json + "}"))
                    {
                        if (i < current.size()) current[i] = 0;
                        rollTrack = -1;
                        lyricNote = -1;
                        renderer.resync(song);
                        message += ". Undo brings the old notes back.";
                    }
                    return;
                }
            }
        }

        const float keysW = 46, ruler = y + 50, gy = ruler + 16, velH = 56;
        const float gx = x + keysW, gw = w - keysW - 4, gh = y + h - velH - gy, rh = 13;
        const float velY = gy + gh + 4, velBottom = y + h - 3;
        const u32 length = editLength(i);
        const int pattern = patternOf(i);
        std::vector<Note>* notes = &editing(i);

        if (rollTrack != selected || rollPattern != pattern)
        {
            // Look where its notes are.
            float low = 127, high = 0;
            for (const Note& n : *notes) { low = std::min(low, n.key); high = std::max(high, n.key); }
            const float middle = notes->empty() ? 60 : (low + high) / 2;
            rollTop = static_cast<int>(middle + gh / rh / 2);
            rollX = 0;
            rollTrack = selected;
            rollPattern = pattern;
            lyricNote = -1;
            for (Note& n : *notes) n.selected = false;
        }

        // Four bars across, or the whole of a shorter pattern, as it opens.
        const float fit = gw / std::min(length, kBar * 4);
        if (over(x, gy, w, y + h - gy))
        {
            if (ctrl && wheel != 0)
            {
                const float under = rollX + (mx - gx) / (fit * rollZoom);
                rollZoom = std::max(0.1f, std::min(16.0f, rollZoom * (wheel > 0 ? 1.25f : 0.8f)));
                rollX = under - (mx - gx) / (fit * rollZoom);
            }
            else if (shift) rollX -= wheel * kBeat / rollZoom;
            else rollTop += static_cast<int>(wheel * 3);
            rollX += wheelX * kBeat / rollZoom;
        }
        const float px = fit * rollZoom;
        if (middlePressed && over(gx, gy, gw, gh)) { drag = Drag::Pan; grabX = mx; grabY = my; grabUnit = rollX; grabKey = rollTop; }
        if (drag == Drag::Pan)
        {
            if (!middleDown) drag = Drag::None;
            rollX = grabUnit - (mx - grabX) / px;
            rollTop = grabKey + static_cast<int>((my - grabY) / rh);
        }
        const int rows = static_cast<int>(gh / rh) + 1;
        rollTop = std::max(rows - 2, std::min(127, rollTop));
        rollX = std::max(0.0f, std::min(rollX, length - gw / px));
        auto at = [&](double unit) { return gx + static_cast<float>(unit - rollX) * px; };
        const double unit = rollX + (mx - gx) / px;
        const int key = rollTop - static_cast<int>(std::floor((my - gy) / rh));

        // The keys and the rows.
        canvas.clip(x, gy, w, gh);
        for (int r = 0; r < rows; r++)
        {
            const int k = rollTop - r;
            if (k < 0) break;
            const float ky = gy + r * rh;
            const int in = k % 12;
            const bool black = in == 1 || in == 3 || in == 6 || in == 8 || in == 10;
            // With the guide, the key's own notes stand out, its root most.
            const u32 row = !scaleGuide ? (black ? 0x2a3037 : 0x323a43) : k % 12 == mode.root ? 0x46515d : inScale(mode, k) ? 0x39424c : 0x23272d;
            canvas.rect(gx, ky, gw, rh - 1, rgb(row));
            canvas.rect(x + 2, ky, keysW - 4, rh - 1, rgb(black ? 0x22262b : 0xcfd6de));
            if (in == 0) text("C" + std::to_string(k / 12 - 1), x + 18, ky - 1, rgb(0x14171c), true);
        }
        canvas.noClip();
        if (over(x, gy, keysW, gh) && pressed && t.instrument < song.instruments.size()) hear(song.instruments[t.instrument], static_cast<float>(key));

        canvas.rect(gx, ruler, gw, 16, rgb(0x1f2328));
        canvas.rect(gx, velY - 2, gw, velBottom - velY + 2, rgb(0x262b31));
        text("vel", x + 8, velY + 14, rgb(0x8d98a6), true);
        canvas.clip(gx, ruler, gw, y + h - ruler);
        const u32 line = snap * px >= 8 ? snap : kBeat;
        for (u32 u = static_cast<u32>(rollX) / line * line; u <= length && at(u) < gx + gw; u += line)
        {
            const bool bar = u % kBar == 0, beat = u % kBeat == 0;
            canvas.rect(at(u), gy, 1, velBottom - gy, rgb(bar ? 0x67727f : beat ? 0x47505b : 0x3a424b));
            if (bar && u < length) text(std::to_string(u / kBar + 1), at(u) + 3, ruler + 1, rgb(0x8d98a6), true);
        }
        canvas.noClip();

        // Which note is under the pointer: the last drawn wins.
        int under = -1;
        for (size_t k = 0; k < notes->size(); k++)
        {
            const Note& n = (*notes)[k];
            const float nx0 = at(n.start), nw = std::max(5.0f, n.length * px);
            if (mx >= nx0 && mx < nx0 + nw && static_cast<int>(n.key + 0.5f) == key) under = static_cast<int>(k);
        }
        const bool inGrid = over(gx, gy, gw, gh) && dragging.empty();
        const u32 cell = static_cast<u32>(std::max(0.0, unit)) / snap * snap;
        auto none = [&] { for (Note& n : *notes) n.selected = false; };
        auto sound = [&](const Note& n) { if (t.instrument < song.instruments.size()) hear(song.instruments[t.instrument], n.key, n.lyric); };

        if (inGrid && rightPressed) drag = Drag::Erase;
        if (drag == Drag::Erase && rightDown && inGrid && under >= 0)
        {
            keep();
            notes->erase(notes->begin() + under);
            lyricNote = -1;
            notesChanged(i);
            under = -1;
        }
        if (inGrid && pressed)
        {
            grabX = mx;
            grabY = my;
            grabUnit = static_cast<float>(unit);
            grabKey = key;
            if (ctrl)
            {
                drag = Drag::Box;
                if (!shift) none();
                orig = *notes;
            }
            else if (under >= 0)
            {
                Note& n = (*notes)[static_cast<size_t>(under)];
                if (shift) n.selected = !n.selected;
                else if (!n.selected) { none(); n.selected = true; }
                if (lyrics) { lyricNote = under; lyricFresh = true; }
                const bool edge = mx > at(n.start) + std::max(5.0f, n.length * px) - 6 && n.length * px > 10;
                drag = shift ? Drag::None : edge ? Drag::Resize : Drag::Move;
                orig = *notes;
                sound(n);
            }
            else if (unit >= 0 && unit < length && key >= 0 && t.instrument < song.instruments.size())
            {
                none();
                Note n;
                n.start = cell;
                n.length = std::max(lastLength, snap);
                n.key = static_cast<float>(key);
                n.instrument = t.instrument;
                n.selected = true;
                keep();
                if (chordStamp)
                    for (int k : chordOn(mode, key))
                    {
                        n.key = static_cast<float>(std::min(127, k));
                        notes->push_back(n);
                    }
                else notes->push_back(n);
                notesChanged(i);
                sound(n);
                drag = Drag::Draw;
                grabStart = n.start;
                if (lyrics)
                {
                    for (size_t k = 0; k < notes->size(); k++)
                        if ((*notes)[k].selected) lyricNote = static_cast<int>(k);
                    lyricFresh = true;
                }
            }
        }
        if (down && drag == Drag::Draw && fabsf(mx - grabX) > 4)
        {
            // The one just put down, drawn out to the pointer.
            const u32 to = static_cast<u32>(std::max(1.0, std::ceil((unit - grabStart) / snap))) * snap;
            bool did = false;
            for (Note& n : *notes)
                if (n.selected && n.length != to) { n.length = to; lastLength = to; did = true; }
            if (did) notesChanged(i);
        }
        if (down && (drag == Drag::Move || drag == Drag::Resize))
        {
            const long du = static_cast<long>(std::floor((unit - grabUnit) / snap + 0.5)) * static_cast<long>(snap);
            const int dk = drag == Drag::Move ? key - grabKey : 0;
            if (du != 0 || dk != 0 || kept)
            {
                std::vector<Note> moved = orig;
                for (Note& n : moved)
                {
                    if (!n.selected) continue;
                    if (drag == Drag::Move)
                    {
                        n.start = static_cast<u32>(std::max(0L, std::min(static_cast<long>(length) - 1, static_cast<long>(n.start) + du)));
                        transpose(n, static_cast<float>(dk));
                    }
                    else
                    {
                        n.length = static_cast<u32>(std::max(static_cast<long>(std::min(snap, n.length)), static_cast<long>(n.length) + du));
                        lastLength = n.length;
                    }
                }
                keep();
                *notes = std::move(moved);
                notesChanged(i);
                lyricNote = -1;
            }
        }
        if (down && drag == Drag::Box)
        {
            const float ax = std::min(grabX, mx), bx = std::max(grabX, mx), ay = std::min(grabY, my), by = std::max(grabY, my);
            for (size_t k = 0; k < notes->size() && k < orig.size(); k++)
            {
                Note& n = (*notes)[k];
                const float nx0 = at(n.start), ny = gy + (rollTop - static_cast<int>(n.key + 0.5f)) * rh;
                n.selected = orig[k].selected || (nx0 < bx && nx0 + n.length * px > ax && ny < by && ny + rh > ay);
            }
        }
        // The velocities.
        if (over(gx, velY - 6, gw, velBottom - velY + 8) && pressed) drag = Drag::Velocity;
        if (drag == Drag::Velocity && down)
        {
            const float v = std::max(0.02f, std::min(1.0f, (velBottom - my) / (velBottom - velY)));
            bool any = false;
            for (const Note& n : *notes) any = any || (n.selected && fabsf(at(n.start) - mx) < 6);
            bool did = false;
            for (Note& n : *notes)
                if (fabsf(at(n.start) - mx) < 6 && (!any || n.selected) && fabsf(n.velocity - v) > 0.001f)
                {
                    keep();
                    setVelocity(n, v);
                    did = true;
                }
            if (did) notesChanged(i);
        }

        // The keyboard's.
        if (lyrics && lyricNote >= 0 && lyricNote < static_cast<int>(notes->size()))
        {
            bool did = false;
            for (char c : typed)
            {
                Note& n = (*notes)[static_cast<size_t>(lyricNote)];
                if (c == 13) { lyricNote = -1; break; }
                if (c == ' ') continue;
                kept = false;
                session.remember();
                if (lyricFresh) n.lyric.clear();
                lyricFresh = false;
                if (c != 8) n.lyric += c;
                else if (!n.lyric.empty()) n.lyric.pop_back();
                did = true;
            }
            if (hit(nx::Key::Tab) || hit(nx::Key::Space))
            {
                lyricNote = lyricNote + 1 < static_cast<int>(notes->size()) ? lyricNote + 1 : -1;
                lyricFresh = true;
            }
            if (did)
            {
                arrange(t);
                renderer.resync(song);
                touched();
            }
        }
        else
        {
            bool any = false;
            for (const Note& n : *notes) any = any || n.selected;
            u32 first = ~0u, last = 0;
            for (const Note& n : *notes)
                if (n.selected) { first = std::min(first, n.start); last = std::max(last, n.start + n.length); }
            auto edit = [&](auto&& how) {
                session.remember();
                how();
                notesChanged(i);
                notes = &editing(i);
            };
            auto paste = [&](const std::vector<Note>& from, u32 where) {
                edit([&] {
                    none();
                    for (Note n : from)
                    {
                        n.start += where;
                        if (n.start >= length) continue;
                        n.instrument = t.instrument;
                        n.selected = true;
                        notes->push_back(n);
                    }
                });
            };
            auto copy = [&] {
                std::vector<Note> out;
                for (Note n : *notes)
                    if (n.selected) { n.start -= first / snap * snap; out.push_back(n); }
                return out;
            };
            if (ctrl && hit(nx::Key::A)) for (Note& n : *notes) n.selected = true;
            if (hit(nx::Key::Escape)) none();
            if (ctrl && hit(nx::Key::C) && any) { clipboard = copy(); message = std::to_string(clipboard.size()) + " notes copied."; }
            if (ctrl && hit(nx::Key::V) && !clipboard.empty())
                paste(clipboard, inGrid ? cell : static_cast<u32>(std::max(0.0, std::min<double>(unitsAt(song, renderer.position()), length - 1))) / snap * snap);
            if (ctrl && hit(nx::Key::D) && any) paste(copy(), first / snap * snap + (last - first / snap * snap + snap - 1) / snap * snap);
            if (ctrl && hit(nx::Key::Q) && !notes->empty())
                edit([&] {
                    for (Note& n : *notes)
                        if (!any || n.selected) n.start = std::min(length - 1, (n.start + snap / 2) / snap * snap);
                });
            if (hit(nx::Key::Backspace) && any)
                edit([&] { notes->erase(std::remove_if(notes->begin(), notes->end(), [](const Note& n) { return n.selected; }), notes->end()); });
            const int up = hit(nx::Key::Up) ? 1 : hit(nx::Key::Down) ? -1 : 0;
            if (up && any) edit([&] { for (Note& n : *notes) if (n.selected) transpose(n, static_cast<float>(up * (shift ? 12 : 1))); });
            const long along = hit(nx::Key::Right) ? static_cast<long>(snap) : hit(nx::Key::Left) ? -static_cast<long>(snap) : 0;
            if (along && any && static_cast<long>(first) + along >= 0 && last + along <= length)
                edit([&] { for (Note& n : *notes) if (n.selected) n.start = static_cast<u32>(n.start + along); });
        }

        // The notes and their velocities.
        canvas.clip(gx, gy, gw, gh);
        for (size_t k = 0; k < notes->size(); k++)
        {
            const Note& n = (*notes)[k];
            const float nx0 = at(n.start), nw = std::max(3.0f, n.length * px - 1);
            const float ny = gy + (rollTop - static_cast<int>(n.key + 0.5f)) * rh;
            if (nx0 > gx + gw || nx0 + nw < gx || ny > gy + gh || ny + rh < gy) continue;
            canvas.rect(nx0, ny, nw, rh - 1, rgb(n.selected ? 0xf2f5f8 : trackColour(i), 0.55f + 0.45f * n.velocity));
            canvas.rect(nx0, ny, 2, rh - 1, rgb(0x14171c, 0.5f));
            if (voice && nw > 12)
                text((lyricNote == static_cast<int>(k) && lyrics ? "> " : "") + n.lyric.substr(0, 10), nx0 + 4, ny - 1, rgb(0x14171c), true);
        }
        if (drag == Drag::Box)
        {
            const float ax = std::min(grabX, mx), ay = std::min(grabY, my);
            canvas.rect(ax, ay, fabsf(mx - grabX), fabsf(my - grabY), rgb(0xffffff, 0.12f));
        }
        canvas.noClip();
        canvas.clip(gx, velY - 4, gw, velBottom - velY + 4);
        for (const Note& n : *notes)
        {
            const float nx0 = at(n.start);
            if (nx0 < gx - 4 || nx0 > gx + gw) continue;
            const float tall = (velBottom - velY) * n.velocity;
            canvas.rect(nx0, velBottom - tall, 3, tall, rgb(n.selected ? 0xf2f5f8 : trackColour(i)));
            canvas.rect(nx0, velBottom - tall, 7, 2, rgb(n.selected ? 0xf2f5f8 : trackColour(i)));
        }
        canvas.noClip();

        // Where the playing is, in the song or in whichever clip of this pattern is sounding.
        double head = unitsAt(song, renderer.position());
        bool shown = t.patterns.empty();
        for (const Clip& c : t.clips)
            if (c.pattern == pattern && head >= c.start && head < c.start + length) { head -= c.start; shown = true; break; }
        if (shown && at(head) >= gx && at(head) < gx + gw) canvas.rect(at(head), ruler, 2, velBottom - ruler, rgb(0xd9a05b));
        if (t.patterns.empty() && over(gx, ruler, gw, 16) && pressed) renderer.seek(song, framesAt(song, std::max(0.0, std::min(unit, song.length - 1.0))));
    }

    // --- The mixer: a strip a track, and the master ---

    void App::mixer(float x, float y, float w, float h)
    {
        Song& song = session.song;
        canvas.rect(x, y, w, h, rgb(0x343b44));
        const float stripW = 58, first = x + stripW + 12;
        if (over(first, y, w - (first - x), h)) mixScroll -= (wheel + wheelX) * stripW;
        mixScroll = std::max(0.0f, std::min(mixScroll, std::max(0.0f, song.tracks.size() * stripW - (w - (first - x)))));
        const float faderY = y + 74, faderH = std::max(30.0f, h - 100);

        auto strip = [&](float sx, const std::string& name, unsigned colour, bool chosen) {
            canvas.rect(sx, y + 3, stripW - 3, h - 6, rgb(chosen ? 0x4a545f : 0x3d4550));
            canvas.rect(sx, y + 3, stripW - 3, 4, rgb(colour));
            text(name.substr(0, 8), sx + 3, y + 10, rgb(0xe6eaf0), true);
        };
        auto meter = [&](float sx, float loud) {
            canvas.rect(sx + stripW - 13, faderY, 6, faderH, rgb(0x1a1e23));
            const float tall = faderH * std::max(0.0f, std::min(1.0f, loud));
            canvas.rect(sx + stripW - 13, faderY + faderH - tall, 6, tall, rgb(loud > 0.98f ? 0xd96b6b : 0x8fd16a));
        };
        auto reading = [&](float sx, const char* format, float v) {
            char b[24];
            snprintf(b, sizeof(b), format, v);
            text(b, sx + 6, y + h - 20, rgb(0xaeb8c4), true);
        };

        // The master: its fader is the loudness the song is exported at.
        const float mx0 = x + 4;
        strip(mx0, "Master", 0xd9a05b, selected < 0);
        text("LUFS", mx0 + 12, y + 46, rgb(0x8d98a6), true);
        if (fader("master", song.lufs, -24, -9, mx0 + 8, faderY, 24, faderH)) touched();
        meter(mx0, playing || previewLeft || hovering || hoverLevel > 0 ? masterPeak : 0);
        reading(mx0, "%.1f", song.lufs);
        if (over(mx0, y, stripW, 40) && pressed) select(-1);

        canvas.clip(first, y, x + w - first, h);
        for (size_t i = 0; i < song.tracks.size(); i++)
        {
            Track& t = song.tracks[i];
            const float sx = first + i * stripW - mixScroll;
            if (sx + stripW < first || sx > x + w) continue;
            const std::string id = "m" + std::to_string(i);
            const bool seen = mx >= first;
            strip(sx, brief(t.name), trackColour(i), selected == static_cast<int>(i));
            if (seen && over(sx, y, stripW, h) && (pressed || rightPressed)) select(static_cast<int>(i));
            if (button("M", sx + 4, y + 28, 22, 17, t.mute) && seen) { session.remember(); t.mute = !t.mute; touched(); }
            if (button("S", sx + 29, y + 28, 22, 17, t.solo) && seen) { session.remember(); t.solo = !t.solo; touched(); }
            // Pan: a short bar from the middle; a right click puts it back there.
            const float panX = sx + 5, panW = stripW - 13;
            if (seen && over(panX, y + 50, panW, 14) && rightPressed) { session.remember(); t.pan = 0; touched(); }
            if (seen && over(panX, y + 50, panW, 14) && pressed) { dragging = id + "p"; kept = false; }
            if (dragging == id + "p" && down)
            {
                const float v = std::max(-1.0f, std::min(1.0f, (mx - panX) / panW * 2 - 1));
                if (v != t.pan) { keep(); t.pan = v; touched(); }
            }
            canvas.roundRect(panX, y + 52, panW, 10, 3, rgb(0x1a1e23));
            const float middle = panX + panW / 2;
            // A mark at the middle growing to one side, and never past the ends of its slot.
            const float to = middle + std::max(-1.0f, std::min(1.0f, t.pan)) * panW / 2;
            const float left = std::min(middle - 1, to), right = std::min(panX + panW, std::max(middle + 1, to));
            canvas.rect(left, y + 52, right - left, 10, rgb(0x6d8ab5));
            if (fader(id, t.volume, 0, 2, sx + 8, faderY, 24, faderH)) touched();
            canvas.rect(sx + 4, faderY + faderH / 2, 4, 1, rgb(0x8d98a6));
            meter(sx, playing ? renderer.peak(i) * t.volume : 0);
            reading(sx, "%.0f%%", t.volume * 100);
        }
        canvas.noClip();
    }

    // --- The chosen track's sound and effects, or the master's ---

    void App::effects(float x, float y, float w, float h)
    {
        Song& song = session.song;
        canvas.rect(x, y, w, h, rgb(0x343b44));
        if (button("Track", x + 8, y + 4, 80, 22, selected >= 0) && !song.tracks.empty()) select(std::max(0, selected));
        if (button("Master", x + 92, y + 4, 80, 22, selected < 0)) select(-1);
        if (over(x, y, w, h)) panelScroll -= wheel * 40;
        panelScroll = std::max(0.0f, panelScroll);
        const float viewY = y + 30, bottom = y + h;
        canvas.clip(x, viewY, w, bottom - viewY);
        float py = viewY + 4 - panelScroll;
        const float px = x + 8, pw = w - 16;
        const bool was_ = pressed;
        if (my < viewY) pressed = false;
        if (selected >= 0 && selected < static_cast<int>(song.tracks.size()))
        {
            Track& t = song.tracks[static_cast<size_t>(selected)];
            if (t.instrument < song.instruments.size())
            {
                Instrument& in = song.instruments[t.instrument];
                const char* const* list = in.kind == "synth" ? kSynths : in.kind == "drum" ? kDrums : in.kind == "voice" ? kVoices
                    : in.kind == "cloud" ? kClouds : in.kind == "swarm" ? kSwarms : in.kind == "singer" ? kSingers : nullptr;
                const u32 count = in.kind == "synth" ? kSynthCount : in.kind == "drum" ? kDrumCount : in.kind == "voice" ? kVoiceCount
                    : in.kind == "cloud" ? kCloudCount : in.kind == "singer" ? kSingerCount : kSwarmCount;
                const bool fromFont = in.kind == "sample" && in.preset.find(':') != std::string::npos;
                const std::string kindName = in.kind == "cloud" ? "GPU pad" : in.kind == "swarm" ? (flocks.failed() ? "flock" : "live flock") : fromFont ? "SoundFont" : in.kind;
                text(kindName + ": " + (list ? in.preset : in.name).substr(0, 22), px, py + 3, rgb(0xffffff), true);
                if (fromFont && !fontList.empty())
                {
                    int step = 0;
                    if (button("<", px + pw - 56, py, 26, 20)) step = -1;
                    if (button(">", px + pw - 26, py, 26, 20)) step = 1;
                    if (step)
                    {
                        const std::string now = in.preset;
                        size_t at = 0;
                        while (at + 1 < fontList.size() && std::to_string(fontList[at].bank) + ":" + std::to_string(fontList[at].program) != now) at++;
                        fontPreset((at + fontList.size() + step) % fontList.size());
                        canvas.noClip();
                        pressed = was_;
                        return;
                    }
                }
                if (list)
                {
                    int step = 0;
                    if (button("<", px + pw - 56, py, 26, 20)) step = -1;
                    if (button(">", px + pw - 26, py, 26, 20)) step = 1;
                    if (step)
                    {
                        u32 at = 0;
                        while (at + 1 < count && in.preset != list[at]) at++;
                        const std::string kind = in.kind, preset = list[(at + count + step) % count];
                        session.remember();
                        setPreset(in, kind, preset);
                        in.name = preset;
                        renderer.seek(song, renderer.position());
                        hear(in, usualKey(t.notes), "la");
                        touched();
                    }
                }
                py += 26;
                if (button(fontList.empty() ? "SoundFont..." : fromFont ? "Other font..." : "Use SoundFont", px, py, 96, 20))
                {
                    // One already to hand is used; asked for again, another is chosen.
                    if (fontList.empty() || fromFont) act = "font";
                    else
                    {
                        fontPreset(0);
                        canvas.noClip();
                        pressed = was_;
                        return;
                    }
                }
                if (button("vol ~", px + 100, py, 52, 20, findLane(t.lanes, "volume") != nullptr)) showLane(selected, -1, "volume");
                if (button("pan ~", px + 156, py, 52, 20, findLane(t.lanes, "pan") != nullptr)) showLane(selected, -1, "pan");
                if (button("Edit", px + 212, py, 58, 20, view == 4)) view = view == 4 ? 0 : 4;
                py += 26;
                if (in.kind == "singer")
                {
                    // Her terms: the credit is shown where she is used.
                    const bool ours = in.preset == "nexgen";
                    text(ours ? "Nexgen voice, learned from CHiAKi" : "Vocal: CHiAKi (DiffSinger) v1.8.3", px, py, rgb(0xaeb8c4), true);
                    text(ours ? "chiaki.ch - credit her; no selling" : "https://chiaki.ch - credit her in songs", px, py + 14, rgb(0xaeb8c4), true);
                    text(singerBank().empty() ? "Her voicebank was not found." : "A lyric to a note: Lyrics, in the roll.", px, py + 28, rgb(0xd9a05b), true);
                    py += 48;
                }
                if (in.kind == "swarm")
                {
                    for (Param& p : in.knobs)
                    {
                        if (slider("s" + std::to_string(selected) + p.name, p.name, p.value, 0, 1, px, py, pw - 24)) touched();
                        if (button("~", px + pw - 20, py - 1, 20, 18, findLane(t.lanes, p.name) != nullptr)) showLane(selected, -1, p.name);
                        py += 19;
                    }
                    py += 6;
                }
                if (in.kind == "sample" && in.preset.empty() && !t.notes.empty() && t.notes[0].curve.empty())
                {
                    if (button(std::string("key ") + kNames[tuneKey], px, py, 62, 20)) tuneKey = (tuneKey + 1) % 12;
                    if (button(kScales[tuneScale], px + 66, py, 80, 20)) tuneScale = (tuneScale + 1) % 3;
                    if (button("Auto-tune", px + 150, py, 80, 20))
                    {
                        std::string name;
                        nx::jsonQuote(name, t.name);
                        act = std::string("tune{\"track\":") + name + ",\"key\":\"" + kNames[tuneKey] + "\",\"scale\":\"" + kScales[tuneScale] + "\"}";
                    }
                    py += 26;
                }
            }
        }
        std::vector<Effect>& list = selected >= 0 && selected < static_cast<int>(song.tracks.size()) ? song.tracks[static_cast<size_t>(selected)].effects : song.master;
        text("Effects, in order", px, py, rgb(0xaeb8c4), true);
        py += 18;
        for (size_t k = 0; k < list.size(); k++)
        {
            Effect& e = list[k];
            const EffectKind* kind = effectKind(e.type);
            if (!kind) continue;
            canvas.rect(px - 2, py - 2, pw + 4, 22, rgb(0x4a545f));
            text(std::to_string(k + 1) + "  " + e.type, px + 4, py + 2, rgb(0xf0cf7a), true);
            if (button("x", px + pw - 20, py, 20, 18))
            {
                session.remember();
                list.erase(list.begin() + k);
                laneKnob.clear();
                touched();
                break;
            }
            if (e.type == "pump")
            {
                if (button("from: " + (e.source.empty() ? std::string("beat") : e.source.substr(0, 16)), px + 70, py, 170, 18))
                {
                    const int at = e.source.empty() ? -1 : findTrack(song, e.source);
                    session.remember();
                    e.source = at + 1 < static_cast<int>(song.tracks.size()) ? song.tracks[static_cast<size_t>(at + 1)].name : "";
                    touched();
                }
            }
            py += 24;
            for (const auto& knob : kind->knobs)
            {
                if (!knob.name) continue;
                float v = e.get(knob.name, knob.start);
                const bool curved = strcmp(knob.name, "cutoff") == 0;
                if (slider("e" + std::to_string(selected) + "." + std::to_string(k) + knob.name, knob.name, v, knob.low, knob.high, px, py, pw - 24, curved))
                {
                    // A filter's mode is one of three, not something between.
                    e.set(knob.name, strcmp(knob.name, "mode") == 0 ? std::floor(v + 0.5f) : v);
                    touched();
                }
                if (button("~", px + pw - 20, py - 1, 20, 18, findLane(e.lanes, knob.name) != nullptr)) showLane(selected, static_cast<int>(k), knob.name);
                py += 19;
            }
            py += 6;
        }
        text("Add", px, py, rgb(0xaeb8c4), true);
        py += 18;
        for (u32 i = 0; i < kEffectCount; i++)
        {
            if (button(kEffects[i].type, px + (i % 3) * (pw / 3), py + (i / 3) * 26, pw / 3 - 4, 22))
            {
                session.remember();
                list.push_back(newEffect(kEffects[i].type));
                touched();
            }
        }
        py += (kEffectCount / 3 + 1) * 26;
        panelScroll = std::min(panelScroll, std::max(0.0f, py + panelScroll - bottom));
        canvas.noClip();
        pressed = was_;
    }
    void App::endTouch(u32 at)
    {
        if (recTrack >= 0 && recTrack < static_cast<int>(session.song.tracks.size()))
        {
            writeTouch(session.song.tracks[static_cast<size_t>(recTrack)].touches, recLast, { std::max(at, recLast + 1), 0, 0, 1, 1, 0 });
            touched();
        }
        recTrack = -1;
    }

    void App::recordTouch(int track, const Finger& finger)
    {
        Song& song = session.song;
        if (!touchArmed || !playing || finger.push == 0)
        {
            if (recTrack >= 0) endTouch(recLast + 1);
            return;
        }
        // Where it is heard to act: what is flown now is that far ahead of the playing.
        const double loop = std::max(1.0, std::floor(framesAt(song, song.length) + 0.5));
        const u32 at = static_cast<u32>(unitsAt(song, std::fmod(renderer.position() + FlockStream::kLead, loop)));
        if (recTrack >= 0 && (recTrack != track || at < recLast)) endTouch(recTrack == track ? song.length - 1 : recLast + 1);   // round the end
        const bool begun = recTrack >= 0;
        if (begun && at < recLast + 4) return;
        keep();
        writeTouch(song.tracks[static_cast<size_t>(track)].touches, begun ? recLast : at, { at, finger.place, finger.pitch, finger.wide, finger.tall, finger.push });
        recTrack = track;
        recLast = at;
        touched();
    }

    void App::unhand()
    {
        if (recTrack >= 0) endTouch(recLast + 1);
        if (flockShown >= 0) flocks.touch(static_cast<size_t>(flockShown), Finger());
        hovering = false;
    }

    // The flock in the air: across is across the speakers, up is pitch. A finger on it moves the voices, and so the sound.
    void App::flockView(float x, float y, float w, float h)
    {
        Song& song = session.song;
        canvas.rect(x, y, w, h, rgb(0x171b21));
        auto flies = [&](int i) {
            return i >= 0 && i < static_cast<int>(song.tracks.size()) && song.tracks[static_cast<size_t>(i)].instrument < song.instruments.size()
                && song.instruments[song.tracks[static_cast<size_t>(i)].instrument].kind == "swarm";
        };
        int track = flies(selected) ? selected : -1;
        for (int i = 0; track < 0 && i < static_cast<int>(song.tracks.size()); i++)
            if (flies(i)) track = i;
        if (track != flockShown) { unhand(); dots.clear(); before.clear(); pulls.clear(); flockShown = track; }
        if (track < 0) { text("No flock yet: + Flock adds one.", x + 16, y + 14, rgb(0xaeb8c4)); return; }
        if (flocks.failed()) { text("A flock can't be flown live here: there is no graphics card that will.", x + 16, y + 14, rgb(0xaeb8c4), true); return; }
        const Track& t = song.tracks[static_cast<size_t>(track)];

        // Room for the lowest note's voice up to the highest note's thirty-second harmonic.
        float low = 1000, high = 0;
        for (const Note& n : t.notes)
        {
            const float octave = std::log2(440.0f) + (n.key - 69) / 12.0f;
            low = std::min(low, octave);
            high = std::max(high, octave);
        }
        if (low > high) low = high = 8;
        low = std::max(5.0f, low - 0.6f);
        high = std::min(13.8f, high + 5.3f);
        const float gx = x + 40, gy = y + 28, gw = w - 52, gh = h - 40;
        if (button(touchArmed ? "Recording touches" : "Record touches", x + w - 196, y + 4, 132, 20, touchArmed)) touchArmed = !touchArmed;
        if (button("Clear", x + w - 60, y + 4, 52, 20) && !t.touches.empty())
        {
            keep();
            song.tracks[static_cast<size_t>(track)].touches.clear();
            recTrack = -1;
            touched();
        }
        auto acrossAt = [&](float place) { return gx + (place + 1.1f) / 2.2f * gw; };
        auto upAt = [&](float pitch) { return gy + (high - pitch) / (high - low) * gh; };

        text(touchArmed && !playing ? "Press Space, then drag: it is recorded as the song plays." : t.name + ": drag gathers, right-drag scatters, wheel sizes.",
             x + 10, y + 7, rgb(0xaeb8c4), true);
        for (int c = 0; c < 12; c++)
        {
            const float pitch = std::log2(32.703f) + c;     // the Cs
            if (pitch < low || pitch > high) continue;
            canvas.rect(gx, upAt(pitch), gw, 1, rgb(0x2a313a));
            text("C" + std::to_string(c + 1), x + 10, upAt(pitch) - 8, rgb(0x6c7785), true);
        }
        text("L", gx + 2, gy + gh - 14, rgb(0x6c7785), true);
        text("R", gx + gw - 10, gy + gh - 14, rgb(0x6c7785), true);

        const u32 loop = static_cast<u32>(std::max(1.0, std::floor(framesAt(song, song.length) + 0.5)));
        // What is heard is a little behind what was last asked for: the sound device's own.
        const u32 at = static_cast<u32>(renderer.position());
        const u32 shown = playing ? (at + loop - std::min(loop, 4800u)) % loop : (hovering || hoverLevel > 0 ? (hoverAt + loop - std::min(loop, 4800u)) % loop : at % loop);
        before.swap(dots);
        if (!flocks.look(static_cast<size_t>(track), shown, loop, dots, pulls)) { dots.clear(); pulls.clear(); }

        // Where the notes pull: each one's first harmonics.
        for (float note : pulls)
            for (int harmonic = 1; harmonic <= 8; harmonic++)
            {
                const float pitch = note + std::log2(static_cast<float>(harmonic));
                if (pitch < low || pitch > high) continue;
                canvas.rect(gx, upAt(pitch), gw, 1, rgb(harmonic == 1 ? 0x6b5636 : 0x3a3427));
            }

        const bool trails = before.size() == dots.size();
        for (size_t i = 0; i < dots.size(); i++)
        {
            const Dot& d = dots[i];
            if (d.pitch < low || d.pitch > high) continue;
            const float px = acrossAt(d.place), py = upAt(d.pitch);
            Color c = rgb(d.loud > 0.5f ? 0xffd9a0 : 0x8fa6c4);
            c.a = 0.2f + 0.7f * d.loud;
            const float size = d.weight > 0.3f ? 3.0f : 2.0f;
            // A streak back to where it was, so that a swoop is seen.
            if (trails && std::fabs(upAt(before[i].pitch) - py) > size)
            {
                Color faint = c;
                faint.a *= 0.4f;
                canvas.line(acrossAt(before[i].place), upAt(before[i].pitch), px, py, 1, faint);
            }
            canvas.rect(px - size / 2, py - size / 2, size, size, c);
        }

        const bool inside = over(gx, gy, gw, gh) && dragging.empty() && drag == Drag::None;
        if (over(gx, gy, gw, gh) && wheel != 0) fingerSize = std::max(20.0f, std::min(200.0f, fingerSize * std::pow(1.15f, wheel > 0 ? 1.0f : -1.0f)));
        Finger finger;
        if (inside && (down || rightDown))
        {
            finger.place = (mx - gx) / gw * 2.2f - 1.1f;
            finger.pitch = high - (my - gy) / gh * (high - low);
            finger.wide = fingerSize / gw * 2.2f;
            finger.tall = fingerSize / gh * (high - low);
            finger.push = down ? 1.0f : -1.0f;
        }
        flocks.touch(static_cast<size_t>(track), finger);
        recordTouch(track, finger);
        // The recorded finger, where it is now.
        if (finger.push == 0 && playing)
        {
            const Finger replayed = fingerAt(t.touches, unitsAt(song, shown));
            if (replayed.push != 0)
            {
                Color ring = rgb(replayed.push > 0 ? 0xd9a05b : 0x6aa0d9);
                ring.a = 0.16f;
                canvas.circle(acrossAt(replayed.place), upAt(replayed.pitch), replayed.wide / 2.2f * gw, ring);
            }
        }
        if (finger.push != 0 && !playing && !hovering)
        {
            if (hoverLevel <= 0) hoverAt = at % loop;
            hoverTrack = track;
        }
        hovering = finger.push != 0 && !playing;
        if (inside)
        {
            Color ring = rgb(finger.push > 0 ? 0xd9a05b : finger.push < 0 ? 0x6aa0d9 : 0x8a95a3);
            ring.a = finger.push != 0 ? 0.22f : 0.1f;
            canvas.circle(mx, my, fingerSize, ring);
        }
    }
}
