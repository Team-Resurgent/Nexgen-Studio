#include "ui.h"

#include "swarm.h"
#include "singer.h"
#include "compose.h"
#include "synth.h"
#include "ui_app.h"
#include "vocal.h"

#include <windows.h>
#include <commdlg.h>

#include <math.h>

#include <cmath>
#include <stdio.h>
#include <string.h>

namespace studio
{
    namespace
    {
        std::string narrow(const wchar_t* w)
        {
            const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
            std::string s(n > 0 ? static_cast<size_t>(n - 1) : 0, '\0');
            if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
            return s;
        }

        std::string programFolder()
        {
            wchar_t path[1024] = {};
            GetModuleFileNameW(nullptr, path, 1023);
            const std::string s = narrow(path);
            return s.substr(0, s.find_last_of("\\/"));
        }

        // The system's own dialog. filter is pairs of name and patterns, each ended by a zero.
        std::string dialog(void* window, const wchar_t* filter, bool save, const wchar_t* ending, const std::string& folder = "")
        {
            wchar_t path[1024] = {}, from[1024] = {};
            MultiByteToWideChar(CP_UTF8, 0, folder.c_str(), -1, from, 1023);
            OPENFILENAMEW o = {};
            o.lStructSize = sizeof(o);
            o.hwndOwner = static_cast<HWND>(window);
            o.lpstrFilter = filter;
            o.lpstrFile = path;
            o.nMaxFile = 1023;
            o.lpstrDefExt = ending;
            if (!folder.empty()) o.lpstrInitialDir = from;
            o.Flags = OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
            const BOOL chosen = save ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o);
            return chosen ? narrow(path) : std::string();
        }

        std::string quoted(const std::string& s)
        {
            std::string o;
            nx::jsonQuote(o, s);
            return o;
        }
    }

    void App::touched()
    {
        changed = platform->seconds();
        unsaved = true;
    }

    void App::keep()
    {
        if (!kept) session.remember();
        kept = true;
    }

    void App::mix(nx::i16* stereo, nx::u32 frames, void* user)
    {
        App& a = *static_cast<App*>(user);
        std::lock_guard<std::mutex> held(a.lock);
        memset(stereo, 0, frames * 4);
        a.mixed.assign(static_cast<size_t>(frames) * 2, 0.0f);
        if (a.playing) a.renderer.render(a.session.song, a.mixed.data(), frames);
        const Song& song = a.session.song;
        if (!a.playing && (a.hovering || a.hoverLevel > 0) && a.hoverTrack >= 0 && a.hoverTrack < static_cast<int>(song.tracks.size()))
        {
            const Track& t = song.tracks[static_cast<size_t>(a.hoverTrack)];
            const u32 loop = static_cast<u32>(std::max(1.0, std::floor(framesAt(song, song.length) + 0.5)));
            const float level = t.volume * a.renderer.gain * (t.instrument < song.instruments.size() ? song.instruments[t.instrument].gain : 1);
            a.hovered.assign(static_cast<size_t>(frames) * 2, 0.0f);
            a.flocks.take(static_cast<size_t>(a.hoverTrack), a.hoverAt % loop, frames, loop, a.hovered.data(), level, level);
            a.hoverAt = (a.hoverAt + frames) % loop;
            for (nx::u32 i = 0; i < frames; i++)
            {
                // In quickly, and out over most of a second.
                a.hoverLevel = a.hovering ? std::min(1.0f, a.hoverLevel + 1.0f / 960) : std::max(0.0f, a.hoverLevel - 1.0f / 36000);
                a.mixed[i * 2] += a.hovered[i * 2] * a.hoverLevel;
                a.mixed[i * 2 + 1] += a.hovered[i * 2 + 1] * a.hoverLevel;
            }
        }
        if (a.playing) a.hoverLevel = 0;
        for (nx::u32 i = 0; i < frames && a.booth.soundAt < a.booth.sound.size(); i++, a.booth.soundAt++)
        {
            a.mixed[i * 2] += a.booth.sound[a.booth.soundAt];
            a.mixed[i * 2 + 1] += a.booth.sound[a.booth.soundAt];
        }
        if (a.previewLeft)
        {
            const nx::u32 n = std::min(frames, a.previewLeft);
            a.tried.resize(static_cast<size_t>(n) * 2);
            a.preview.render(a.audition, a.tried.data(), n, false);
            for (nx::u32 i = 0; i < n * 2; i++) a.mixed[i] += a.tried[i];
            a.previewLeft -= n;
        }
        float top = 0;
        for (nx::u32 i = 0; i < frames * 2; i++)
        {
            top = std::max(top, fabsf(a.mixed[i]));
            stereo[i] = static_cast<nx::i16>(std::max(-1.0f, std::min(1.0f, a.mixed[i])) * 32767);
        }
        a.masterPeak = std::max(top, a.masterPeak * 0.85f);
    }

    void App::hear(const Instrument& in, float key, const std::string& lyric)
    {
        // (A singer takes too long for a note to be tried: her line is heard when it has been sung.)
        if (playing || in.kind == "singer") return;
        audition = Song();
        audition.instruments.push_back(in);
        audition.length = kBar * 4;
        Note n;
        n.key = key;
        n.length = kBeat;
        n.lyric = lyric;
        Track t;
        t.notes.push_back(n);
        audition.tracks.push_back(std::move(t));
        preview.reset();
        preview.gain = renderer.gain;
        previewLeft = kRate;
        if (in.kind == "swarm")
        {
            audition.length = kBeat * 4;
            audition.tracks[0].notes[0].length = kBeat * 3;
            bakeSwarms(audition);
            previewLeft = kRate * 2;
        }
    }

    void App::findGain()
    {
        if (working || changed < 0 || down || platform->seconds() - changed < 0.4) return;
        if (worker.joinable()) worker.join();
        changed = -1;
        working = true;
        Song copy;
        {
            std::lock_guard<std::mutex> held(lock);
            copy = session.song;
        }
        bool singing = false;
        for (const Track& t : copy.tracks)
            if (t.instrument < copy.instruments.size() && copy.instruments[t.instrument].kind == "singer" && !t.notes.empty()
                && (!t.baked || t.bakedKey != singerKey(copy, t))) singing = true;
        if (singing) message = "The singer is learning the line: it plays when it is ready.";
        worker = std::thread([this, singing, copy = std::move(copy)] {
            // The flocks first, handed to the playing as soon as they are flown.
            Song flown = copy;
            bakeSwarms(flown);
            {
                std::lock_guard<std::mutex> held(lock);
                for (size_t i = 0; i < flown.tracks.size() && i < session.song.tracks.size(); i++)
                    if (flown.tracks[i].baked)
                    {
                        session.song.tracks[i].baked = flown.tracks[i].baked;
                        session.song.tracks[i].bakedKey = flown.tracks[i].bakedKey;
                    }
            }
            Analysis a;
            renderLoop(flown, a);
            std::lock_guard<std::mutex> held(lock);
            if (singing)
            {
                const std::string why = singerProblem();
                message = !why.empty() ? why : !singerRemark().empty() ? singerRemark() : "The singer has the line.";
            }
            renderer.gain = a.gain;
            lufs = a.lufs;
            peak = a.peak;
            working = false;
        });
    }

    bool App::run(const std::string& name, const std::string& json)
    {
        nx::JsonValue args;
        std::string error, result;
        args.parse(json.data(), json.size(), error);
        const bool ok = runCommand(session, name, args, result);
        message = result.substr(0, result.find('\n'));
        if (ok && (name == "open" || name == "new_song"))
        {
            renderer.reset();
            renderer.loopStart = renderer.loopEnd = 0;
            written.clear();
            current.clear();
            laneKnob.clear();
            selected = 0;
            page = 0;
            rollTrack = -1;
            rackScroll = listScroll = mixScroll = panelScroll = listX = rollX = 0;
            listZoom = 1;
        }
        if (ok)
        {
            changed = platform->seconds();
            unsaved = name != "open" && name != "new_song" && name != "save" && name != "export";
        }
        stamp = session.path.empty() ? 0 : fileStamp(session.path);
        return ok;
    }

    void App::command(const std::string& name, const std::string& json)
    {
        std::lock_guard<std::mutex> held(lock);
        run(name, json);
    }

    void App::open(const std::string& path)
    {
        playing = false;
        command("open", "{\"path\":" + quoted(path) + "}");
    }

    void App::useFont(const std::string& path)
    {
        std::string why;
        std::vector<FontPreset> list;
        if (!fontPresets(path, list, why)) { message = why; return; }
        soundFont = path;
        fontList = std::move(list);
        message = "SoundFont ready: " + std::to_string(fontList.size()) + " sounds. Step through them with < and > on a channel.";
    }

    void App::fontPreset(size_t at)
    {
        Song& s = session.song;
        if (at >= fontList.size() || selected < 0 || selected >= static_cast<int>(s.tracks.size())) return;
        Instrument made;
        std::string why;
        if (!fontInstrument(soundFont, fontList[at].bank, fontList[at].program, made, why)) { message = why; return; }
        session.remember();
        // Its own instrument: another track sharing the old one keeps it.
        Track& t = s.tracks[static_cast<size_t>(selected)];
        const u16 was_ = t.instrument;
        s.instruments.push_back(std::move(made));
        t.instrument = static_cast<u16>(s.instruments.size() - 1);
        for (Note& n : t.notes)
            if (n.instrument == was_) n.instrument = t.instrument;
        for (Pattern& p : t.patterns)
            for (Note& n : p.notes)
                if (n.instrument == was_) n.instrument = t.instrument;
        renderer.seek(s, renderer.position());
        hear(s.instruments.back(), 60);
        touched();
    }

    void App::drop(const std::string& path)
    {
        std::string ending = path.size() > 4 ? path.substr(path.size() - 4) : "";
        for (char& c : ending) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        if (ending == ".wav" || ending == ".ogg")
        {
            std::vector<short> mono;
            std::string why;
            if (!readAudio(path, mono, why)) { message = why; return; }
            const size_t slash = path.find_last_of("\\/");
            const std::string name = path.substr(slash == std::string::npos ? 0 : slash + 1);
            std::lock_guard<std::mutex> held(lock);
            session.remember();
            select(addClip(session.song, name.substr(0, name.size() - 4), std::move(mono), static_cast<u32>(unitsAt(session.song, renderer.position()) / kBeat) * kBeat));
            renderer.resync(session.song);
            touched();
            message = "Dropped onto a track of its own, at the playhead.";
        }
        else if (ending == ".sf2")
        {
            std::lock_guard<std::mutex> held(lock);
            useFont(path);
        }
        else
        {
            open(path);
        }
    }

    void App::undo(bool back)
    {
        if (!session.step(back)) { message = back ? "There is nothing to undo." : "There is nothing to redo."; return; }
        renderer.seek(session.song, renderer.position());
        drag = Drag::None;
        lyricNote = -1;
        message = back ? "Undone." : "Redone.";
        touched();
    }

    bool App::button(const std::string& label, float x, float y, float w, float h, bool lit, unsigned colour)
    {
        const bool hover = over(x, y, w, h) && dragging.empty() && drag == Drag::None;
        canvas.roundRect(x, y, w, h, 4, rgb(lit ? 0xd9a05b : hover ? 0x5a6675 : colour));
        const nx::Vec2 size = canvas.measure(*tiny, label.c_str());
        text(label, x + (w - size.x) / 2, y + (h - size.y) / 2, rgb(lit ? 0x14171c : 0xe6eaf0), true);
        return hover && pressed;
    }

    // True as it is moved.
    bool App::slider(const std::string& id, const std::string& label, float& value, float low, float high, float x, float y, float w, bool curved)
    {
        const float h = 16;
        if (over(x, y, w, h) && pressed) { dragging = id; kept = false; }
        bool moved = false;
        auto toValue = [&](float t) { return curved ? low * powf(high / low, t) : low + (high - low) * t; };
        if (dragging == id && down)
        {
            const float v = toValue(std::max(0.0f, std::min(1.0f, (mx - x) / w)));
            moved = v != value;
            // The tune helper's knobs are not the song's: turning one is nothing to undo.
            if (moved && id != "busy" && id != "jumps") keep();
            value = v;
        }
        const float t = curved ? logf(std::max(low, value) / low) / logf(high / low) : (value - low) / (high - low);
        canvas.roundRect(x, y, w, h, 3, rgb(0x1a1e23));
        canvas.roundRect(x, y, std::max(3.0f, w * std::max(0.0f, std::min(1.0f, t))), h, 3, rgb(dragging == id ? 0x6d8ab5 : 0x50678a));
        char number[32];
        static const char* const kModes[] = { "low-pass", "high-pass", "band-pass" };
        if (label.size() >= 4 && label.compare(label.size() - 4, 4, "wave") == 0)
            snprintf(number, sizeof(number), "%s", kWaves[std::max(0, std::min(static_cast<int>(kWaveCount) - 1, static_cast<int>(value + 0.5f)))]);
        else if (label == "mode") snprintf(number, sizeof(number), "%s", kModes[std::max(0, std::min(2, static_cast<int>(value + 0.5f)))]);
        else if (label == "sweepTo" && value <= 20) snprintf(number, sizeof(number), "off");
        else if (label == "cutoff" || label == "sweepTo" || label == "tone") snprintf(number, sizeof(number), "%.0f Hz", value);
        else snprintf(number, sizeof(number), fabsf(value) >= 100 ? "%.0f" : "%.3g", value);
        text(label.empty() ? number : label + "  " + number, x + 4, y + 1, rgb(0xe6eaf0), true);
        return moved;
    }

    // The mixer's: upright, its cap where the value is.
    bool App::fader(const std::string& id, float& value, float low, float high, float x, float y, float w, float h)
    {
        if (over(x, y - 4, w, h + 8) && pressed) { dragging = id; kept = false; }
        bool moved = false;
        if (dragging == id && down)
        {
            const float v = low + (high - low) * std::max(0.0f, std::min(1.0f, (y + h - my) / h));
            moved = v != value;
            if (moved) keep();
            value = v;
        }
        const float t = std::max(0.0f, std::min(1.0f, (value - low) / (high - low)));
        canvas.rect(x + w / 2 - 2, y, 4, h, rgb(0x1a1e23));
        canvas.roundRect(x + 2, y + (1 - t) * h - 6, w - 4, 12, 3, rgb(dragging == id ? 0xd9a05b : 0xb9c2cc));
        canvas.rect(x + 4, y + (1 - t) * h - 1, w - 8, 2, rgb(0x2b3138));
        return moved;
    }

    void App::toolbar(float width)
    {
        Song& song = session.song;
        canvas.rect(0, 0, width, 80, rgb(0x3b434d));
        float x = 8, y = 6;
        auto tool = [&](const char* label, float w, const char* what, bool lit = false) {
            if (button(label, x, y, w, 30, lit)) act = what;
            x += w + 5;
        };
        tool("New", 46, "new");
        tool("Open...", 68, "open");
        tool("Samples...", 80, "samples");
        tool("Save", 50, "save");
        tool("Export OGG", 88, "export");
        x += 14;
        tool(playing ? "Stop" : "Play", 70, "play", playing);
        tool("|<", 32, "rewind");
        tool(recording ? "Stop rec" : "Record", 74, "record", recording);
        tool("Add vocal WAV...", 112, "wav");
        tool("Voice booth", 90, "booth", view == 3);
        if (button("Tune helper", x, y, 88, 30, composing)) { composing = !composing; picking = false; }
        x += 93;
        x += 14;
        tool("Undo", 50, "undo");
        tool("Redo", 50, "redo");
        text((song.name + (unsaved ? " *" : "")).substr(0, 40), x + 14, y + 6, rgb(0xffffff));

        x = 8;
        y = 44;
        tool("-", 24, "slower");
        text(std::to_string(static_cast<int>(song.tempo[0].bpm + 0.5f)) + " BPM", x, y + 7, rgb(0xe6eaf0), true);
        x += 58;
        tool("+", 24, "faster");
        x += 6;
        tool("-", 24, "shorter");
        text(std::to_string(song.length / kBar) + " bars", x, y + 7, rgb(0xe6eaf0), true);
        x += 58;
        tool("+", 24, "longer");
        x += 10;
        if (slider("lufs", "export LUFS", song.lufs, -24, -9, x, y + 7, 150)) touched();
        x += 158;
        char level[96];
        snprintf(level, sizeof(level), working || changed >= 0 ? "measuring..." : "%.1f LUFS, peak %.1f dB", lufs, peak);
        text(level, x, y + 7, rgb(0xaeb8c4), true);

        x = std::max(x + 150, width - 432);
        if (button("Playlist", x, y, 70, 30, view == 0)) view = 0;
        if (button("Piano roll", x + 74, y, 80, 30, view == 1)) view = 1;
        if (button("Flock", x + 158, y, 56, 30, view == 2)) view = 2;
        if (button("Rack", x + 228, y, 56, 30, showRack)) showRack = !showRack;
        if (button("Mixer", x + 288, y, 58, 30, showMixer)) showMixer = !showMixer;
        if (button("Effects", x + 350, y, 70, 30, showEffects)) showEffects = !showEffects;
    }

    // A tune of a type written from rules and chance, and any part of it written again until it suits.
    void App::composer(float width, float y)
    {
        canvas.rect(0, y, width, 76, rgb(0x333a43));
        float x = 8;
        const float by = y + 6;
        const std::string style = kStyles[composeStyle];
        const std::vector<std::string> all = { "kick", "snare", "hat", "bass", "chords", "melody" };
        const std::vector<std::string> drumParts = { "kick", "snare", "hat" };
        // True to go ahead: nothing of the user's is in the way, or this is the second press.
        auto sure = [&](const char* what, const std::vector<std::string>& parts) {
            const std::string mine = yours(parts);
            if (mine.empty() || (asking == what && platform->seconds() - askedAt < 5)) { asking.clear(); return true; }
            asking = what;
            askedAt = platform->seconds();
            message = "This writes over your " + mine + ". Press it again to go ahead (Undo brings it back), or Save first.";
            return false;
        };
        if (!asking.empty() && platform->seconds() - askedAt >= 5) asking.clear();
        auto named = [&](const char* id, const char* label) { return asking == id ? std::string("Sure?") : std::string(label); };
        auto write = [&](const char* part, int beat, bool wholeSong = false) {
            std::string json = "{\"style\":\"" + style + "\",\"seed\":" + std::to_string(++composeTake);
            char knobs[96];
            snprintf(knobs, sizeof(knobs), ",\"busy\":%.2f,\"jumps\":%.2f,\"bars\":%u", composeBusy, composeJumps,
                (session.song.length / kBar == 16 ? 16u : 8u));
            json += knobs;
            if (*part) json += std::string(",\"part\":\"") + part + "\"";
            if (wholeSong) json += ",\"song\":true";
            if (beat >= 0) json += ",\"beat\":" + std::to_string(beat + 1);
            if (run("compose", json + "}"))
            {
                if (!*part) wrote(all);
                else if (std::string(part) == "drums") wrote(drumParts);
                else wrote({ part });
                current.assign(session.song.tracks.size(), 0);
                rollTrack = -1;
                lyricNote = -1;
                renderer.resync(session.song);
                message += ". Undo goes back.";
            }
        };
        auto explain = [&](float left, float w, const char* what) {
            if (over(left, by, w, 26)) hint = what;
        };
        explain(x, 160, "The type of tune. Click to see them all, choose one, then New tune or Full song.");
        if (button(style + "  v", x, by, 160, 26, picking)) picking = !picking;
        x += 168;
        if (over(x, by, 110, 26)) hint = "busy: how many notes the melody and bass have.";
        if (over(x + 116, by, 110, 26)) hint = "jumps: 0 the melody moves step by step, 1 it leaps about.";
        slider("busy", "busy", composeBusy, 0, 1, x, by + 5, 110);
        x += 116;
        slider("jumps", "jumps", composeJumps, 0, 1, x, by + 5, 110);
        x += 118;
        explain(x, 80, "Writes a whole new tune: drums, bass, chords and melody, at the type's speed.");
        if (button(named("new", "New tune"), x, by, 80, 26, asking == "new", 0x50678a) && sure("new", all)) write("", -1);
        x += 86;
        explain(x, 80, "Writes a whole song: intro, verse, chorus, verse, chorus, bridge, chorus, outro.");
        if (button(named("full", "Full song"), x, by, 80, 26, asking == "full", 0x50678a) && sure("full", all)) write("", -1, true);
        x += 92;
        text("rewrite only:", x, by + 6, rgb(0xaeb8c4), true);
        x += 84;
        explain(x, 48, "Keeps everything else and writes a different bass line.");
        explain(x + 52, 58, "Keeps everything else and plays the same chords another way.");
        explain(x + 114, 60, "Keeps everything else and writes a different melody.");
        if (button(named("bass", "Bass"), x, by, 48, 26, asking == "bass") && sure("bass", { "bass" })) write("bass", -1);
        if (button(named("chords", "Chords"), x + 52, by, 58, 26, asking == "chords") && sure("chords", { "chords" })) write("chords", -1);
        if (button(named("melody", "Melody"), x + 114, by, 60, 26, asking == "melody") && sure("melody", { "melody" })) write("melody", -1);
        x += 186;
        explain(x, 120, "Keeps everything else and swaps the drums for the type's next beat (it has three).");
        if (button(named("drums", "Next drum beat"), x, by, 120, 26, asking == "drums") && sure("drums", drumParts))
        {
            write("drums", composeBeat);
            composeBeat = (composeBeat + 1) % static_cast<int>(kBeatCount);
        }
        x += 132;
        explain(x, 72, "Opens the song's words to write in. Save them, then press Sing.");
        if (button("Words...", x, by, 72, 26)) openWords();
        explain(x + 76, 60, "Our voice sings your words over this song. The melody track is muted.");
        if (button(named("sing", "Sing"), x + 76, by, 60, 26, asking == "sing", 0x50678a) && sure("sing", { "vocal" }))
        {
            if (run("sing_words", "{\"seed\":" + std::to_string(++composeTake) + "}"))
            {
                wrote({ "vocal" });
                current.assign(session.song.tracks.size(), 0);
                rollTrack = -1;
                lyricNote = -1;
                renderer.resync(session.song);
                message += ". Press Play when it has sung.";
            }
        }

        // The sounds: each part's instrument, changed here without touching its notes.
        const float row = by + 36;
        x = 8;
        text("sounds:", x, row + 6, rgb(0xaeb8c4), true);
        x += 52;
        for (const char* part : { "kick", "snare", "hat", "bass", "chords", "melody" })
        {
            const int at = findTrack(session.song, part);
            std::string label = std::string(part) + ": -";
            if (at >= 0)
            {
                const u16 which = session.song.tracks[static_cast<size_t>(at)].instrument;
                if (which < session.song.instruments.size()) label = std::string(part) + ": " + session.song.instruments[which].preset;
            }
            const bool hover = over(x, row, 128, 26);
            if (hover) hint = at < 0 ? "Press New tune first: then each part's sound can be changed here."
                                     : "Click for the next sound, right-click to go back. The notes stay as they are.";
            const bool clicked = button(label, x, row, 128, 26);
            if (at >= 0 && (clicked || (hover && rightPressed))) swapSound(at, !clicked);
            x += 134;
        }
    }

    nx::u64 App::fingerprint(const std::string& part) const
    {
        const Song& s = session.song;
        const int at = findTrack(s, part);
        if (at < 0) return 0;
        const Track& t = s.tracks[static_cast<size_t>(at)];
        bool any = !t.notes.empty();
        nx::u64 hash = 1469598103934665603ull;
        auto mix = [&](double v) { hash = (hash ^ static_cast<nx::u64>(static_cast<long long>(v * 1000))) * 1099511628211ull; };
        auto notes = [&](const std::vector<Note>& list) {
            for (const Note& n : list) { mix(n.start); mix(n.length); mix(n.key); mix(n.velocity); }
        };
        notes(t.notes);
        for (const Pattern& p : t.patterns) { mix(p.length); notes(p.notes); any = any || !p.notes.empty(); }
        for (const Clip& c : t.clips) { mix(c.start); mix(c.pattern); }
        if (t.instrument < s.instruments.size())
        {
            const Instrument& in = s.instruments[t.instrument];
            for (char c : in.kind + in.preset) mix(c);
            mix(in.attack); mix(in.decay); mix(in.sustain); mix(in.release);
            for (const Param& p : in.knobs) mix(p.value);
        }
        for (const Effect& e : t.effects)
            for (const Param& p : e.params) mix(p.value);
        // A part with nothing in it is no one's work.
        return any ? hash : 0;
    }

    std::string App::yours(const std::vector<std::string>& parts) const
    {
        std::string out;
        for (const std::string& part : parts)
        {
            const nx::u64 now = fingerprint(part);
            const auto it = written.find(part);
            if (now && (it == written.end() || it->second != now)) out += (out.empty() ? "" : ", ") + part;
        }
        return out;
    }

    void App::wrote(const std::vector<std::string>& parts)
    {
        for (const std::string& part : parts) written[part] = fingerprint(part);
    }

    void App::swapSound(int track, bool back)
    {
        Song& s = session.song;
        Track& t = s.tracks[static_cast<size_t>(track)];
        if (t.instrument >= s.instruments.size()) return;
        const bool drum = t.name == "kick" || t.name == "snare" || t.name == "hat";
        const char* const* list = drum ? kDrums : kSynths;
        const u32 count = drum ? kDrumCount : kSynthCount;
        u32 now = count;
        for (u32 i = 0; i < count; i++)
            if (s.instruments[t.instrument].preset == list[i]) now = i;
        // From a sound that is not in the list (a sample, a voice) it starts at one end.
        const u32 next = now == count ? (back ? count - 1 : 0) : (now + (back ? count - 1 : 1)) % count;
        session.remember();
        Instrument made = s.instruments[t.instrument];
        if (!setPreset(made, drum ? "drum" : "synth", list[next])) return;
        made.name = list[next];
        // Its own instrument: another track sharing the old one keeps it.
        bool shared = false;
        for (const Track& other : s.tracks) shared = shared || (&other != &t && other.instrument == t.instrument);
        if (shared)
        {
            const u16 was_ = t.instrument;
            s.instruments.push_back(std::move(made));
            t.instrument = static_cast<u16>(s.instruments.size() - 1);
            for (Note& n : t.notes)
                if (n.instrument == was_) n.instrument = t.instrument;
            for (Pattern& p : t.patterns)
                for (Note& n : p.notes)
                    if (n.instrument == was_) n.instrument = t.instrument;
        }
        else
        {
            s.instruments[t.instrument] = std::move(made);
        }
        renderer.seek(s, renderer.position());
        hear(s.instruments[t.instrument], t.name == "bass" ? 36.0f : 60.0f);
        touched();
        message = t.name + " now sounds like " + list[next] + ". Undo goes back.";
    }

    // Every type of tune, a family to a column.
    void App::stylePicker(float y, float w, float h)
    {
        canvas.rect(0, y, w, h, rgb(0x2b3138));
        constexpr u32 columns = static_cast<u32>(sizeof(kFamilies) / sizeof(kFamilies[0]));
        const float wide = std::min(190.0f, (w - 16) / columns);
        for (u32 c = 0; c < columns; c++)
        {
            const float x = 8 + c * wide;
            text(kFamilies[c].name, x + 4, y + 8, rgb(0xd9a05b), true);
            float by = y + 30;
            for (const char* const* name = kFamilies[c].styles; name < kFamilies[c].styles + 20 && *name; name++, by += 24)
                if (button(*name, x, by, wide - 8, 21, std::string(kStyles[composeStyle]) == *name))
                    for (u32 i = 0; i < kStyleCount; i++)
                        if (std::string(kStyles[i]) == *name)
                        {
                            composeStyle = static_cast<int>(i);
                            composeBeat = 0;
                            picking = false;
                            message = std::string(*name) + " chosen: New tune or Full song writes it.";
                        }
        }
    }

    // In Notepad, which every machine has.
    void App::openWords()
    {
        const std::string path = singerWords();
        std::wstring line = L"notepad.exe \"";
        const int n = MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), nullptr, 0);
        std::wstring wide(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), wide.data(), n);
        line += wide + L"\"";
        STARTUPINFOW start{};
        start.cb = sizeof(start);
        PROCESS_INFORMATION made{};
        if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &start, &made))
        {
            message = "Write your words in " + path;
            return;
        }
        CloseHandle(made.hThread);
        CloseHandle(made.hProcess);
        message = "Write your words, save, then press Sing.";
    }

    void App::frame(float width, float height)
    {
        std::unique_lock<std::mutex> held(lock);
        Song& song = session.song;
        canvas.rect(0, 0, width, height, rgb(0x23282f));
        act.clear();
        if (pressed || rightPressed || middlePressed) kept = false;
        if (selected >= static_cast<int>(song.tracks.size())) selected = static_cast<int>(song.tracks.size()) - 1;
        current.resize(song.tracks.size(), 0);
        shortcuts();
        toolbar(width);

        const float top = composing && view != 3 ? 162.0f : 84.0f, status = height - 24;
        hint.clear();
        if (top > 84) composer(width, 82);
        const float panel = showEffects ? 290.0f : 0.0f;
        const float main = width - panel;
        const float mixHeight = showMixer ? std::min(268.0f, (status - top) * 0.45f) : 0.0f;
        const float middle = status - top - mixHeight;
        const float rackWidth = showRack ? std::min(404.0f, main * 0.45f) : 0.0f;
        if (view == 3)
        {
            // The booth has the whole window to itself.
            boothView(0, top, width, status - top - 2);
            unhand();
        }
        else if (composing && picking)
        {
            stylePicker(top, width, status - top - 2);
            unhand();
        }
        else
        {
        if (showRack) rack(0, top, rackWidth - 4, middle - 4);
        if (view == 0) playlist(rackWidth, top, main - rackWidth - 4, middle - 4);
        else if (view == 1) roll(rackWidth, top, main - rackWidth - 4, middle - 4);
        else if (view == 4) soundView(rackWidth, top, main - rackWidth - 4, middle - 4);
        else flockView(rackWidth, top, main - rackWidth - 4, middle - 4);
        if (view != 2) unhand();
        if (showMixer) mixer(0, top + middle, main - 4, mixHeight - 2);
        if (showEffects) effects(main, top, panel, status - top - 2);
        }

        canvas.rect(0, status, width, 24, rgb(0x191c20));
        // (A question waiting on a second press shows over what the pointer is on.)
        const bool told = hint.empty() || !asking.empty();
        text(told ? message.substr(0, 180) : hint, 10, status + 4, rgb(!asking.empty() ? 0xf0cf7a : told ? 0xaeb8c4 : 0xe6eaf0), true);

        if (released)
        {
            dragging.clear();
            drag = Drag::None;
        }
        // The flocks told how the song is now, so that what was just turned is flown from here on.
        flocks.follow(session.song);
        const bool droning = !playing && (hovering || hoverLevel > 0);
        flocks.hold(droning ? renderer.position() : -1.0);
        if (!playing && !droning) flocks.aim(static_cast<u32>(renderer.position()));
        held.unlock();
        if (!act.empty()) perform(act);
    }

    void App::shortcuts()
    {
        if (lyrics && view == 1 && lyricNote >= 0) return;   // the letters are the words
        if (view == 3)
        {
            // Space records and stops; while a name is typed it is only a space.
            if (hit(nx::Key::Space) && !booth.voice.name.empty()) act = booth.recording ? "booth-stop" : "booth-record";
            return;
        }
        if (hit(nx::Key::Space)) act = "play";
        if (!ctrl) return;
        if (hit(nx::Key::S)) act = "save";
        if (hit(nx::Key::Z)) act = shift ? "redo" : "undo";
        if (hit(nx::Key::Y)) act = "redo";
    }

    void App::perform(const std::string& what)
    {
        void* window = platform->nativeWindow();
        // No released_ here: no dialog took the mouse, and a button still held is not pressed again.
        if (what == "booth")
        {
            if (view == 3) { boothStop(true); view = 0; return; }
            std::lock_guard<std::mutex> held(lock);
            playing = false;
            view = 3;
            booth.names = voiceNames();
            return;
        }
        if (what == "booth-record") { boothStart(); return; }
        if (what == "booth-stop") { boothStop(false); return; }
        if (what == "new")
        {
            if (unsaved && !platform->showMessage("Nexgen Studio", "Start a new song without saving this one?", true)) { released_(); return; }
            released_();
            playing = false;
            command("new_song", "{\"name\":\"Untitled\",\"bpm\":120,\"bars\":8}");
        }
        else if (what == "open" || what == "samples")
        {
            const std::string path = dialog(window, L"Songs and modules\0*.nxsong;*.mod;*.xm;*.s3m;*.it;*.mid;*.midi\0All files\0*.*\0", false, L"nxsong",
                                            what == "samples" ? programFolder() + "\\songs" : "");
            released_();
            if (path.empty()) return;
            std::string lower = path;
            for (char& c : lower) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
            if (lower.size() > 4 && (lower.rfind(".mid") == lower.size() - 4 || lower.rfind(".midi") == lower.size() - 5))
            {
                // A MIDI file may be given a SoundFont's instruments; cancelled, it has the built-in ones.
                const std::string font_ = dialog(window, L"SoundFont (cancel for the built-in sounds)\0*.sf2\0", false, L"sf2");
                released_();
                playing = false;
                command("open", "{\"path\":" + quoted(path) + ",\"soundfont\":" + quoted(font_) + "}");
            }
            else
            {
                open(path);
            }
        }
        else if (what == "save")
        {
            std::string path = session.path;
            if (path.empty()) path = dialog(window, L"Nexgen Studio song\0*.nxsong\0", true, L"nxsong");
            released_();
            if (!path.empty()) command("save", "{\"path\":" + quoted(path) + "}");
        }
        else if (what == "export")
        {
            const std::string path = dialog(window, L"Ogg Vorbis\0*.ogg\0WAV\0*.wav\0", true, L"ogg");
            released_();
            if (!path.empty()) command("export", "{\"path\":" + quoted(path) + "}");
        }
        else if (what == "wav")
        {
            const std::string path = dialog(window, L"Recorded sound\0*.wav;*.ogg\0", false, L"wav");
            released_();
            if (path.empty()) return;
            std::vector<short> mono;
            std::string why;
            if (!readAudio(path, mono, why)) { message = why; return; }
            std::lock_guard<std::mutex> lockSong(lock);
            session.remember();
            selected = addClip(session.song, "Vocal", std::move(mono), static_cast<u32>(unitsAt(session.song, renderer.position()) / kBeat) * kBeat);
            touched();
        }
        else if (what == "sound-wav")
        {
            const std::string path = dialog(window, L"Recorded sound\0*.wav;*.ogg\0", false, L"wav");
            released_();
            if (path.empty()) return;
            std::lock_guard<std::mutex> lockSong(lock);
            loadSound(path);
        }
        else if (what == "font")
        {
            const std::string path = dialog(window, L"SoundFont\0*.sf2\0", false, L"sf2");
            released_();
            if (path.empty()) return;
            std::lock_guard<std::mutex> lockSong(lock);
            useFont(path);
            if (!fontList.empty()) fontPreset(0);
        }
        else if (what == "record")
        {
            record();
        }
        else
        {
            std::lock_guard<std::mutex> lockSong(lock);
            Song& s = session.song;
            if (what == "play")
            {
                playing = !playing;
                previewLeft = 0;
            }
            else if (what == "rewind")
            {
                // To the looped section's start, if one is marked.
                if (renderer.loopEnd > renderer.loopStart) renderer.seek(s, framesAt(s, renderer.loopStart));
                else renderer.reset();
            }
            else if (what == "undo" || what == "redo")
            {
                undo(what == "undo");
            }
            else if (what == "slower" || what == "faster" || what == "shorter" || what == "longer")
            {
                session.remember();
                if (what == "slower" || what == "faster")
                {
                    // Every tempo of the song alike.
                    const float by = what == "faster" ? 1.0f : -1.0f;
                    for (Tempo& t : s.tempo) t.bpm = std::max(20.0f, std::min(400.0f, t.bpm + by));
                }
                else
                {
                    const u32 bars = std::max(1u, s.length / kBar);
                    s.length = (what == "longer" ? bars + 1 : std::max(1u, bars - 1)) * kBar;
                }
                renderer.seek(s, std::min(renderer.position(), framesAt(s, s.length) - 1));
                touched();
            }
            else if (what.compare(0, 4, "tune") == 0)
            {
                run("autotune", what.substr(4));
            }
        }
    }

    // A dialog swallows the button's release.
    void App::released_()
    {
        down = released = pressed = false;
        rightDown = middleDown = false;
        drag = Drag::None;
        dragging.clear();
    }

        void App::record()
        {
            if (!recording)
            {
                if (!output || !output->listen(true)) { message = "There is no microphone to record from."; return; }
                boothDrain();
                take.clear();
                std::lock_guard<std::mutex> lockSong(lock);
                takeAt = static_cast<u32>(unitsAt(session.song, renderer.position()));
                playing = true;
                recording = true;
                message = "Recording. Wear headphones, so the song isn't heard twice.";
                return;
            }
            recording = false;
            output->listen(false);
            {
                std::lock_guard<std::mutex> lockSong(lock);
                playing = false;
                if (take.size() > kRate / 4)
                {
                    session.remember();
                    selected = addClip(session.song, "Recording", std::move(take), takeAt);
                    message = "Recorded onto a track of its own. Auto-tune is in its panel.";
                    touched();
                }
            }
            take.clear();
        }

        // What the microphone has heard, brought to our rate.
        void App::gather()
        {
            if (!recording) return;
            float heard[8192];
            const nx::u32 rate = output->hearingRate() ? output->hearingRate() : kRate;
            for (nx::u32 n; (n = output->heard(heard, 8192)) > 0 && take.size() < kRate * 600u;)
                for (double p = 0; p < n; p += static_cast<double>(rate) / kRate)
                    take.push_back(static_cast<short>(std::max(-1.0f, std::min(1.0f, heard[static_cast<size_t>(p)])) * 32767));
        }

    namespace
    {
        // As a BMP: rows from the bottom, blue first.
        std::string bitmap(const std::vector<nx::u8>& pixels, u32 w, u32 h)
        {
            std::string bmp = "BM";
            auto put = [&](u32 v, int n) { for (int i = 0; i < n; i++) bmp += static_cast<char>(v >> (i * 8)); };
            put(54 + static_cast<u32>(pixels.size()), 4); put(0, 4); put(54, 4); put(40, 4); put(w, 4); put(h, 4);
            put(1, 2); put(32, 2); put(0, 4); put(static_cast<u32>(pixels.size()), 4); put(0, 4); put(0, 4); put(0, 4); put(0, 4);
            for (u32 y = h; y-- > 0;)
                for (u32 px = 0; px < w; px++)
                {
                    const nx::u8* p = &pixels[(static_cast<size_t>(y) * w + px) * 4];
                    bmp += static_cast<char>(p[2]);
                    bmp += static_cast<char>(p[1]);
                    bmp += static_cast<char>(p[0]);
                    bmp += static_cast<char>(255);
                }
            return bmp;
        }

        // A hand written down, a line a frame, for trying the window with none:
        //   move x y | down | up | rdown | rup | key NAME 0|1 | type text | wheel n | wait n | drop file | shot file.bmp | cmd name {json}
        struct Script
        {
            std::vector<std::string> lines;
            size_t at = 0;
            int waiting = 0;
            nx::InputState state;

            bool load(const std::string& path)
            {
                std::string all;
                if (!readWhole(path, all)) return false;
                for (size_t a = 0; a < all.size();)
                {
                    size_t b = all.find('\n', a);
                    if (b == std::string::npos) b = all.size();
                    std::string line = all.substr(a, b - a);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (!line.empty() && line[0] != '#') lines.push_back(line);
                    a = b + 1;
                }
                return true;
            }

            void type(u32 c)
            {
                state.typed[state.typedCount % nx::InputState::kTyped] = c;
                state.typedCount++;
            }

            bool step(std::string& after)
            {
                if (waiting > 0) { waiting--; return true; }
                if (at >= lines.size()) return false;
                const std::string& line = lines[at++];
                const size_t space = line.find(' ');
                const std::string word = line.substr(0, space), rest = space == std::string::npos ? "" : line.substr(space + 1);
                if (word == "move") sscanf_s(rest.c_str(), "%f %f", &state.mouseX, &state.mouseY);
                else if (word == "down") state.mouseButtons[0] = true;
                else if (word == "up") state.mouseButtons[0] = false;
                else if (word == "rdown") state.mouseButtons[1] = true;
                else if (word == "rup") state.mouseButtons[1] = false;
                else if (word == "drop" || word == "hear") after = line;
                else if (word == "wheel") state.wheel += static_cast<float>(atof(rest.c_str()));
                else if (word == "wait") waiting = atoi(rest.c_str());
                else if (word == "type") for (char c : rest) type(static_cast<u32>(c));
                else if (word == "enter") type(13);
                else if (word == "shot" || word == "cmd") after = line;
                else if (word == "key" && !rest.empty())
                {
                    static const char* const kNames = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
                    const std::string name = rest.substr(0, rest.find(' '));
                    const bool on = rest.back() == '1';
                    nx::Key k = nx::Key::None;
                    if (name.size() == 1 && strchr(kNames, name[0])) k = static_cast<nx::Key>(static_cast<int>(nx::Key::A) + (strchr(kNames, name[0]) - kNames));
                    else if (name == "Up") k = nx::Key::Up;
                    else if (name == "Down") k = nx::Key::Down;
                    else if (name == "Left") k = nx::Key::Left;
                    else if (name == "Right") k = nx::Key::Right;
                    else if (name == "Space") k = nx::Key::Space;
                    else if (name == "Tab") k = nx::Key::Tab;
                    else if (name == "Escape") k = nx::Key::Escape;
                    else if (name == "Backspace") k = nx::Key::Backspace;
                    else if (name == "Shift") k = nx::Key::Shift;
                    else if (name == "Control") k = nx::Key::Control;
                    state.keys[static_cast<size_t>(k)] = on;
                }
                return true;
            }
        };
    }

    int runWindow(const std::string& openPath, const std::string& shot, const std::string& script)
    {
        nx::Platform* platform = nx::createPlatform();
        if (!platform) return 1;
        nx::WindowDesc window;
        window.title = "Nexgen Studio";
        window.width = 1360;
        window.height = 820;
        const bool unseen = !shot.empty() || !script.empty();
        window.hidden = unseen;
        if (!platform->openWindow(window)) return 1;
        // Its own icon (res/nexgen-studio.rc) on the title bar and the taskbar.
        for (const WPARAM size : { ICON_SMALL, ICON_BIG })
        {
            const int wide = GetSystemMetrics(size == ICON_BIG ? SM_CXICON : SM_CXSMICON);
            if (HANDLE icon = LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, wide, wide, LR_SHARED))
                SendMessageW(static_cast<HWND>(platform->nativeWindow()), WM_SETICON, size, reinterpret_cast<LPARAM>(icon));
        }
        nx::gpu::Device* device = nx::gpu::createDevice(platform->nativeWindow());
        if (!device) return 1;
        int code = 0;
        {
            App app;
            app.platform = platform;
            app.renderer.live = &app.flocks;
            if (!app.assets.init(*device, *platform, 64u << 20, 16u << 20) || !app.canvas.init(*device, app.assets)) return 1;
            app.font = app.assets.font("engine/freesans.sfn", 18);
            app.tiny = app.assets.font("engine/freesans.sfn", 13);
            app.assets.finish();
            platform->setMinimumSize(1000, 600);

            app.output = unseen ? nullptr : nx::createAudioOutput();
            if (app.output && !app.output->start(App::mix, &app)) app.message = "No sound: there is nothing to play on.";
            app.boothMicrophones();     // the one chosen last time, for the booth and for Record
            if (!openPath.empty()) app.open(openPath);

            double looked = 0;
            Script hand;
            if (!script.empty() && !hand.load(script))
            {
                fprintf(stderr, "cannot read %s\n", script.c_str());
                return 2;
            }
            float lastWheel = 0, lastWheelX = 0;
            u32 lastTyped = 0;
            for (int frames = 0; platform->pumpEvents(); frames++)
            {
                if (platform->takeClose())
                {
                    if (!app.unsaved || platform->showMessage("Nexgen Studio", "Close without saving the song?", true)) break;
                }
                app.assets.update();
                if (app.output) app.output->tend();
                app.gather();
                if (app.view != 3) app.boothStop(true);
                app.boothGather();
                app.boothMeter();

                std::string dropped;
                while (platform->takeDropped(dropped))
                {
                    // Brought into the player's own folder: read from there.
                    nx::FileData file;
                    const std::string name = dropped.compare(0, 4, "own:") == 0 ? dropped.substr(4) : dropped;
                    if (platform->readFile(("own:" + name).c_str(), file, nx::MemTag::General))
                    {
                        wchar_t temp[512] = {};
                        GetTempPathW(512, temp);
                        const std::string path = narrow(temp) + name;
                        if (writeWhole(path, std::string(reinterpret_cast<const char*>(file.data), file.size))) app.drop(path);
                    }
                }

                // A song saved by someone else (an AI through --mcp) is taken up.
                if (platform->seconds() - looked > 0.5 && !app.session.path.empty())
                {
                    looked = platform->seconds();
                    const nx::u64 now = fileStamp(app.session.path);
                    if (now && now != app.stamp && !app.unsaved)
                    {
                        std::lock_guard<std::mutex> held(app.lock);
                        std::string why;
                        const double at = app.renderer.position();
                        Song before = app.session.song;
                        if (loadSong(app.session.song, app.session.path, why))
                        {
                            app.session.keep(std::move(before));
                            app.renderer.seek(app.session.song, at);
                            app.changed = looked;
                            app.message = "Reloaded: the song was changed outside.";
                        }
                        app.stamp = now;
                    }
                }

                // What the script says this frame: a picture or a command is taken after the frame is drawn.
                std::string after;
                if (!script.empty() && frames >= 3 && !hand.step(after)) break;
                const nx::InputState& in = script.empty() ? platform->input() : hand.state;
                const bool down = in.mouseButtons[0], right = in.mouseButtons[1], middle = in.mouseButtons[2];
                app.pressed = down && !app.down;
                app.released = !down && app.down;
                app.down = down;
                app.rightPressed = right && !app.rightDown;
                app.rightDown = right;
                app.middlePressed = middle && !app.middleDown;
                app.middleDown = middle;
                app.wheel = in.wheel - lastWheel;
                lastWheel = in.wheel;
                app.wheelX = in.wheelX - lastWheelX;
                lastWheelX = in.wheelX;
                memcpy(app.was, app.keys, sizeof(app.keys));
                memcpy(app.keys, in.keys, sizeof(app.keys));
                app.ctrl = app.keys[static_cast<size_t>(nx::Key::Control)];
                app.shift = app.keys[static_cast<size_t>(nx::Key::Shift)];
                app.typed.clear();
                for (; lastTyped != in.typedCount; lastTyped++)
                {
                    const u32 c = in.typed[lastTyped % nx::InputState::kTyped];
                    if (c == 8 || c == 13 || (c >= 32 && c < 127)) app.typed += static_cast<char>(c);
                }

                app.findGain();
                // With nothing to play on (a script), the sound is still made, so that what flies with it moves.
                if (!app.output)
                {
                    nx::i16 unheard[800 * 2];
                    App::mix(unheard, 800, &app);
                }

                nx::u32 w = 0, h = 0;
                device->size(w, h);
                // The display's scaling, but no more than leaves room for all of it; a script's points are pixels.
                const float fits = std::min(w / 1280.0f, h / 760.0f);
                const float scale = script.empty() ? std::max(1.0f, std::min(platform->dpiScale(), fits)) : 1.0f;
                if (!device->beginFrame(Color{ 0, 0, 0, 1 })) { platform->sleep(0.02); continue; }
                app.canvas.begin();
                app.canvas.design(w / scale, h / scale);
                // A script points in the window's design units.
                const nx::Vec2 at = script.empty() ? app.canvas.toDesign(in.mouseX, in.mouseY) : nx::Vec2{ in.mouseX, in.mouseY };
                app.mx = at.x;
                app.my = at.y;
                app.frame(w / scale, h / scale);
                app.canvas.end();
                device->endFrame();

                auto picture = [&](const std::string& path) {
                    std::vector<nx::u8> pixels(static_cast<size_t>(w) * h * 4);
                    if (!device->capture(pixels.data(), pixels.size())) return false;
                    return writeWhole(path, bitmap(pixels, w, h));
                };
                if (after.compare(0, 5, "shot ") == 0)
                {
                    if (!picture(after.substr(5))) code = 1;
                }
                else if (after.compare(0, 5, "hear ") == 0)
                {
                    std::string why;
                    if (!readAudio(after.substr(5), app.booth.fake, why)) { fprintf(stderr, "%s\n", why.c_str()); code = 1; }
                }
                else if (after.compare(0, 5, "drop ") == 0)
                {
                    app.drop(after.substr(5));
                }
                else if (after.compare(0, 4, "cmd ") == 0)
                {
                    const size_t space = after.find(' ', 4);
                    const std::string name = after.substr(4, space == std::string::npos ? std::string::npos : space - 4);
                    const std::string json = space == std::string::npos ? "{}" : after.substr(space + 1);
                    std::lock_guard<std::mutex> held(app.lock);
                    nx::JsonValue args;
                    std::string error, result;
                    args.parse(json.data(), json.size(), error);
                    if (!runCommand(app.session, name, args, result)) code = 1;
                    else app.changed = app.platform->seconds() - 1;
                    printf("%s: %s\n", name.c_str(), result.c_str());
                    fflush(stdout);
                }
                if (!shot.empty() && frames >= 20 && !app.working && app.changed < 0)
                {
                    code = picture(shot) ? 0 : 1;
                    break;
                }
            }
            if (app.output)
            {
                app.output->listen(false);
                app.output->stop();
                nx::destroy(app.output);
            }
            if (app.worker.joinable()) app.worker.join();
            app.assets.release(app.font);
            app.assets.release(app.tiny);
        }
        nx::destroy(device);
        nx::destroy(platform);
        return code;
    }
}
