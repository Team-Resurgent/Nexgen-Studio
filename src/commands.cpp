#include "commands.h"
#include "engine.h"
#include "gpusynth.h"
#include "swarm.h"
#include "singer.h"
#include "compose.h"
#include "helpers.h"
#include "synth.h"
#include "vocal.h"

#include <math.h>

#include <cmath>
#include <stdio.h>
#include <string.h>

#include <algorithm>

namespace studio
{
#define NX_PATH R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})"
    const Command kCommands[] = {
        { "new_song", "Start an empty song.", R"({"type":"object","properties":{"name":{"type":"string"},"bpm":{"type":"number"},"bars":{"type":"integer"}}})" },
        { "open", "Open a .nxsong, or import a MOD, XM, S3M, IT or MIDI file (a MIDI file may be given a SoundFont).", R"({"type":"object","properties":{"path":{"type":"string"},"soundfont":{"type":"string"}},"required":["path"]})" },
        { "save", "Save as .nxsong. The open window reloads a song when its file changes.", NX_PATH },
        { "info", "The song: tempo, length, instruments, tracks, their effects and note counts.", R"({"type":"object","properties":{}})" },
        { "presets", "The built-in synths, drums, voices and effects (with their knobs and ranges).", R"({"type":"object","properties":{}})" },
        { "set_song", "Change tempo, length in bars, name, or the loudness to export at (LUFS).", R"({"type":"object","properties":{"bpm":{"type":"number"},"bars":{"type":"integer"},"name":{"type":"string"},"lufs":{"type":"number"}}})" },
        { "add_track", "Add a track with an instrument: kind synth, drum, voice, cloud (GPU pads), swarm (Murmuration, a flock of GPU voices) or singer (preset chiaki: a DiffSinger voice, or nexgen: our own models that learned from her; each sings the notes' lyrics, needs her voicebank and Python) with a preset; soundfont with the .sf2 path and a preset number (see soundfont_presets); or sample with a WAV or Ogg path (played at its own pitch at C4).", R"({"type":"object","properties":{"name":{"type":"string"},"kind":{"type":"string","enum":["synth","drum","voice","sample","cloud","swarm","singer","soundfont"]},"preset":{"type":"string"},"path":{"type":"string"},"volume":{"type":"number","description":"0 to 2"},"pan":{"type":"number","description":"-1 to 1"},"program":{"type":"integer","description":"soundfont: 0 to 127"},"bank":{"type":"integer","description":"soundfont: 0 instruments, 128 drum kits"}},"required":["name","kind"]})" },
        { "chords", "The song's key and a chord to each bar, worked out from its notes.", R"({"type":"object","properties":{}})" },
        { "suggest", "Write a melody, bass line, chords or arpeggio to go with the song, in place of the track's notes. The key and chords are worked out from the other tracks unless given. Another seed, another take.", R"({"type":"object","properties":{"track":{"type":"string"},"part":{"type":"string","enum":["melody","bass","chords","arp"]},"chords":{"type":"string","description":"a chord to a bar, going round, e.g. \"Am F C G\""},"key":{"type":"string","description":"e.g. \"A minor\" or \"D dorian\""},"seed":{"type":"integer"}},"required":["track","part"]})" },
        { "compose", "The tune helper: write a whole tune of a type (drums, bass, chords, melody, with its tempo) from rules and chance, or one part of it again with part. Another seed, another tune. Writes the tracks kick, snare, hat, bass, chords and melody, leaving others alone.", R"({"type":"object","properties":{"style":{"type":"string","enum":["eurodance","house","ballad","lofi","chiptune","lullaby","acid","trance","techno","drum and bass","synthwave","trap","pop","rock","disco","funk","reggae","hip hop","club","edm","progressive","ambient","big beat","blood rave","bongo flava","bossa nova","bounce","breakbeat","burundi","celtic","cinematic","country","cyberpunk","darksynth","future bass","garage","goa","hard house","hardstyle","italo","jazz","jungle","keygen","liquid","metal","music box","orchestral","phonk","piano","string quartet","rave","reggaeton","uplifting","vaporwave"],"description":"left out, the one nearest the song's tempo"},"part":{"type":"string","enum":["drums","bass","chords","melody"]},"seed":{"type":"integer"},"busy":{"type":"number","description":"0 sparse to 1 full"},"jumps":{"type":"number","description":"0 step by step to 1 leaping"},"bars":{"type":"integer"},"beat":{"type":"integer","description":"1 to 3: which of the type's drum beats"},"key":{"type":"string","description":"the key's note, C to B"},"song":{"type":"boolean","description":"a whole song: intro, verse, chorus, verse, chorus, bridge, chorus, outro"}}})" },
        { "sing_words", "Have a singer sing words: writes a \"vocal\" track with a tune fitted to their syllables over the song's chords, and mutes the melody track. Lines under [verse], [chorus], [bridge], each two bars. Write a song with compose first.", R"({"type":"object","properties":{"words":{"type":"string"},"path":{"type":"string","description":"a text file of the words, if words is not given"},"singer":{"type":"string","enum":["nexgen","chiaki"]},"seed":{"type":"integer"}}})" },
        { "soundfont_presets", "What a SoundFont holds: bank, program and name of each.", NX_PATH },
        { "set_sound", "Shape a synth's or drum's sound. preset changes it first; knobs is an object of knob names to values (synth: wave 0-7 saw square triangle sine fm string organ noise, attack, decay, sustain, release, cutoff, env, resonance, drive, voices, detune, sub, osc2 level, lfo depth and so on; drum: pitch, length, drive, tone).", R"({"type":"object","properties":{"track":{"type":"string"},"preset":{"type":"string"},"knobs":{"type":"object"}},"required":["track"]})" },
        { "set_swarm", "Turn a swarm track's knobs (each 0 to 1): pull, wander, flock, sync, spread; or change its preset. See presets.", R"({"type":"object","properties":{"track":{"type":"string"},"preset":{"type":"string"},"pull":{"type":"number"},"wander":{"type":"number"},"flock":{"type":"number"},"sync":{"type":"number"},"spread":{"type":"number"}},"required":["track"]})" },
        { "write_notes", "Write notes on a track. bar and beat count from 1 (beat may be fractional, 1 to 4.99); beats is the length in beats; key is a name like C4, F#3, Bb2 or a MIDI number (C4 = 60); velocity 0 to 1; lyric is a syllable for a voice.", R"({"type":"object","properties":{"track":{"type":"string"},"pattern":{"type":"string","description":"write into this pattern of the track (made if new); bar and beat are then within it"},"clear":{"type":"boolean"},"notes":{"type":"array","items":{"type":"object","properties":{"bar":{"type":"integer"},"beat":{"type":"number"},"beats":{"type":"number"},"key":{},"velocity":{"type":"number"},"lyric":{"type":"string"}},"required":["bar"]}}},"required":["track","notes"]})" },
        { "write_pattern", "Write a step pattern, sixteenths, repeated over bars: x a hit, X a hard one, o a soft one, anything else a rest. key defaults to C4.", R"({"type":"object","properties":{"track":{"type":"string"},"pattern":{"type":"string"},"steps":{"type":"string"},"from_bar":{"type":"integer"},"bars":{"type":"integer"},"key":{},"clear":{"type":"boolean"},"swing":{"type":"number","description":"0 to 0.5"}},"required":["track","steps"]})" },
        { "read_notes", "The notes of a track, or of one of its patterns: bar, beat, length in beats, key, velocity, lyric.", R"({"type":"object","properties":{"track":{"type":"string"},"pattern":{"type":"string"},"from_bar":{"type":"integer"},"bars":{"type":"integer"}},"required":["track"]})" },
        { "make_patterns", "Cut a track's notes into patterns so many bars long (those alike become one), placed on the playlist. unmake true turns them back into plain notes.", R"({"type":"object","properties":{"track":{"type":"string"},"bars":{"type":"integer"},"unmake":{"type":"boolean"}},"required":["track"]})" },
        { "place_clip", "Place one of a track's patterns on the playlist at a bar (from 1), times over, end to end. Whatever began where it goes is taken out.", R"({"type":"object","properties":{"track":{"type":"string"},"pattern":{"type":"string"},"bar":{"type":"integer"},"times":{"type":"integer"}},"required":["track","pattern","bar"]})" },
        { "remove_clip", "Take the clip that covers a bar (from 1) off a track's playlist. The pattern is kept.", R"({"type":"object","properties":{"track":{"type":"string"},"bar":{"type":"integer"}},"required":["track","bar"]})" },
        { "undo", "Take back the last change.", R"({"type":"object","properties":{}})" },
        { "redo", "Make the change again that undo took back.", R"({"type":"object","properties":{}})" },
        { "set_track", "A track's volume (0 to 2), pan (-1 to 1), mute or solo; remove it.", R"({"type":"object","properties":{"track":{"type":"string"},"volume":{"type":"number"},"pan":{"type":"number"},"mute":{"type":"boolean"},"solo":{"type":"boolean"},"remove":{"type":"boolean"}},"required":["track"]})" },
        { "set_effects", "Replace a track's effects, or the master's (track \"master\"). Each is {type, knob values...}; pump may name a source track to duck to its notes. See presets.", R"({"type":"object","properties":{"track":{"type":"string"},"effects":{"type":"array","items":{"type":"object","properties":{"type":{"type":"string"},"source":{"type":"string"}},"required":["type"]}}},"required":["track","effects"]})" },
        { "set_automation", "Turn a knob along the song: points at bar and beat (from 1) with a value, straight between them. Without effect, knob is volume or pan of the track. With effect (its type, on the track or on master), knob is one of its knobs. No points takes the automation off.", R"({"type":"object","properties":{"track":{"type":"string"},"effect":{"type":"string"},"knob":{"type":"string"},"points":{"type":"array","items":{"type":"object","properties":{"bar":{"type":"integer"},"beat":{"type":"number"},"value":{"type":"number"}},"required":["bar","value"]}}}},"required":["track","knob"]})" },
        { "autotune", "Auto-tune a sample track (a recording or an imported WAV) to a key.", R"({"type":"object","properties":{"track":{"type":"string"},"key":{"type":"string","description":"C, C#, D ... B"},"scale":{"type":"string","enum":["major","minor","chromatic"]},"strength":{"type":"number"},"glide":{"type":"number","description":"0 snaps (robot), 1 slow"}},"required":["track"]})" },
        { "analyze", "Render the loop and report loudness, peak, the seam, and each track's peak.", R"({"type":"object","properties":{}})" },
        { "export", "Render the seamless loop to .ogg or .wav at the song's loudness.", NX_PATH },
    };
    const u32 kCommandCount = sizeof(kCommands) / sizeof(kCommands[0]);
#undef NX_PATH

    namespace
    {
        const nx::JsonValue* field(const nx::JsonValue& a, const char* name) { return a.find(name); }
        bool has(const nx::JsonValue& a, const char* name, nx::JsonValue::Type type)
        {
            const nx::JsonValue* v = a.find(name);
            return v && v->type() == type;
        }
        std::string str(const nx::JsonValue& a, const char* name, const std::string& otherwise = "")
        {
            return has(a, name, nx::JsonValue::Type::String) ? field(a, name)->text() : otherwise;
        }
        double num(const nx::JsonValue& a, const char* name, double otherwise)
        {
            return has(a, name, nx::JsonValue::Type::Number) && std::isfinite(field(a, name)->number()) ? field(a, name)->number() : otherwise;
        }
        bool flag(const nx::JsonValue& a, const char* name, bool otherwise)
        {
            return has(a, name, nx::JsonValue::Type::Bool) ? field(a, name)->flag() : otherwise;
        }

        std::string say(const char* format, double v)
        {
            char b[64];
            snprintf(b, sizeof(b), format, v);
            return b;
        }

        // C4 is 60, as MIDI's.
        bool keyOf(const nx::JsonValue* v, float& key)
        {
            if (!v) return true;
            if (v->type() == nx::JsonValue::Type::Number) { key = static_cast<float>(std::max(0.0, std::min(127.0, v->number()))); return true; }
            const std::string& s = v->text();
            static const int kStep[7] = { 9, 11, 0, 2, 4, 5, 7 };
            if (s.empty() || (s[0] | 32) < 'a' || (s[0] | 32) > 'g') return false;
            int n = kStep[(s[0] | 32) - 'a'];
            size_t i = 1;
            if (i < s.size() && s[i] == '#') { n++; i++; }
            else if (i < s.size() && s[i] == 'b') { n--; i++; }
            const int octave = i < s.size() ? atoi(s.c_str() + i) : 4;
            key = static_cast<float>(std::max(0, std::min(127, (octave + 1) * 12 + n)));
            return true;
        }

        std::string patternsText(const Track& t)
        {
            std::string o;
            for (size_t i = 0; i < t.patterns.size(); i++)
            {
                std::string at;
                for (const Clip& c : t.clips)
                    if (c.pattern == i) at += " " + say("%.4g", static_cast<double>(c.start) / kBar + 1);
                o += "    pattern \"" + t.patterns[i].name + "\": " + say("%.4g", static_cast<double>(t.patterns[i].length) / kBar) + " bars, "
                    + std::to_string(t.patterns[i].notes.size()) + " notes, at bars" + (at.empty() ? " (none)" : at) + "\n";
            }
            return o;
        }

        std::string automated(const std::vector<Lane>& lanes)
        {
            std::string o;
            for (const Lane& l : lanes) o += ", " + l.knob + " automated";
            return o;
        }

        std::string info(const Song& s)
        {
            std::string o = s.name + ": " + say("%.4g", s.tempo[0].bpm) + " BPM, " + say("%.4g", static_cast<double>(s.length) / kBar) + " bars, "
                + say("%.1f", framesAt(s, s.length) / kRate) + " s, export at " + say("%.1f", s.lufs) + " LUFS\n";
            auto effects = [](const std::vector<Effect>& list) {
                std::string o;
                for (const Effect& e : list)
                {
                    o += " [" + e.type;
                    for (const Param& p : e.params) o += " " + p.name + "=" + say("%.4g", p.value);
                    if (!e.source.empty()) o += " source=" + e.source;
                    for (const Lane& l : e.lanes) o += " " + l.knob + " automated";
                    o += "]";
                }
                return o;
            };
            for (const Track& t : s.tracks)
            {
                const Instrument* in = t.instrument < s.instruments.size() ? &s.instruments[t.instrument] : nullptr;
                o += "- track \"" + t.name + "\": " + (in ? in->kind + " " + (in->preset.empty() || in->kind == "sample" ? in->name : in->preset) : std::string("no instrument"))
                    + ", " + std::to_string(t.notes.size()) + " notes, volume " + say("%.2f", t.volume) + ", pan " + say("%.2f", t.pan)
                    + automated(t.lanes) + (t.touches.empty() ? "" : ", touches recorded")
                    + (t.mute ? ", muted" : "") + (t.solo ? ", solo" : "") + effects(t.effects) + "\n" + patternsText(t);
            }
            if (!s.master.empty()) o += "master:" + effects(s.master) + "\n";
            return o;
        }

        int findPattern(const Track& t, const std::string& name)
        {
            for (size_t i = 0; i < t.patterns.size(); i++)
                if (t.patterns[i].name == name) return static_cast<int>(i);
            return -1;
        }

        std::string report(const Song& song, const Analysis& a)
        {
            std::string o = "loudness " + say("%.1f LUFS", a.lufs) + ", peak " + say("%.1f dB", a.peak) + ", loop seam step " + say("%.4f", a.seam) + "\n";
            for (size_t t = 0; t < a.trackPeaks.size() && t < song.tracks.size(); t++)
                o += "- " + song.tracks[t].name + ": peak " + say("%.1f dB", a.trackPeaks[t]) + "\n";
            if (!cloudCard().empty()) o += "GPU sounds made on " + cloudCard() + "\n";
            return o;
        }
    }

    namespace
    {
        constexpr size_t kPast = 100;

        bool changes(const std::string& name)
        {
            return name.compare(0, 4, "set_") == 0 || name.compare(0, 6, "write_") == 0 || name == "add_track" || name == "autotune"
                || name == "make_patterns" || name == "suggest" || name == "compose" || name == "sing_words" || name == "place_clip" || name == "remove_clip";
        }

        bool doCommand(Session& session, const std::string& name, const nx::JsonValue& args, std::string& result);
    }

    void Session::keep(Song&& before)
    {
        // Flocks' sound is large and made again from the notes: the history does without it.
        for (Track& t : before.tracks) { t.baked.reset(); t.bakedKey = 0; }
        past.push_back(std::move(before));
        if (past.size() > kPast) past.erase(past.begin());
        future.clear();
    }

    void Session::remember() { keep(Song(song)); }

    bool Session::step(bool back)
    {
        std::vector<Song>& from = back ? past : future;
        std::vector<Song>& to = back ? future : past;
        if (from.empty()) return false;
        to.push_back(std::move(song));
        song = std::move(from.back());
        from.pop_back();
        return true;
    }

    bool runCommand(Session& session, const std::string& name, const nx::JsonValue& args, std::string& result)
    {
        if (name == "undo" || name == "redo")
        {
            const bool done = session.step(name == "undo");
            result = done ? name + " done" : "there is nothing to " + name;
            return done;
        }
        if (!changes(name))
        {
            const bool done = doCommand(session, name, args, result);
            if (done && (name == "new_song" || name == "open")) { session.past.clear(); session.future.clear(); }
            return done;
        }
        Song before = session.song;
        const bool done = doCommand(session, name, args, result);
        if (done) session.keep(std::move(before));
        else session.song = std::move(before);
        return done;
    }

    namespace
    {
    bool doCommand(Session& session, const std::string& name, const nx::JsonValue& args, std::string& result)
    {
        Song& song = session.song;
        auto no = [&](const std::string& why) { result = why; return false; };
        auto track = [&]() -> Track* {
            const int i = findTrack(song, str(args, "track"));
            return i < 0 ? nullptr : &song.tracks[static_cast<size_t>(i)];
        };
        const std::string noTrack = "there is no track \"" + str(args, "track") + "\"";

        if (name == "new_song")
        {
            song = Song();
            session.path.clear();
            song.name = str(args, "name", "Untitled");
            song.tempo = { { 0, static_cast<float>(std::max(20.0, std::min(400.0, num(args, "bpm", 120)))) } };
            song.length = static_cast<u32>(std::max(1.0, std::min(2000.0, num(args, "bars", 8)))) * kBar;
            result = "new song";
            return true;
        }
        if (name == "open")
        {
            const std::string path = str(args, "path");
            std::string why;
            const bool own = path.size() > 7 && path.compare(path.size() - 7, 7, ".nxsong") == 0;
            if (own ? !loadSong(song, path, why) : !importFile(song, path, str(args, "soundfont"), why)) return no(why);
            session.path = own ? path : "";
            result = info(song) + (own || why.empty() ? "" : "note: " + why + "\n");
            return true;
        }
        if (name == "save")
        {
            std::string why, path = str(args, "path");
            if (path.size() < 7 || path.compare(path.size() - 7, 7, ".nxsong") != 0) path += ".nxsong";
            if (!saveSong(song, path, why)) return no(why);
            session.path = path;
            result = "saved " + path;
            return true;
        }
        if (name == "info") { result = info(song); return true; }
        if (name == "presets")
        {
            result = "synth:";
            for (u32 i = 0; i < kSynthCount; i++) result += std::string(" ") + kSynths[i];
            result += "\ndrum:";
            for (u32 i = 0; i < kDrumCount; i++) result += std::string(" ") + kDrums[i];
            result += "\nvoice:";
            for (u32 i = 0; i < kVoiceCount; i++) result += std::string(" ") + kVoices[i];
            result += "\ncloud:";
            for (u32 i = 0; i < kCloudCount; i++) result += std::string(" ") + kClouds[i];
            result += "\nswarm:";
            for (u32 i = 0; i < kSwarmCount; i++) result += std::string(" ") + kSwarms[i];
            result += std::string("\nsinger: chiaki nexgen (DiffSinger, and our own; lyrics are words, \"syl-\" joined to the next note, \"+\" holds, \"[hh ah l]\" sounds; ") + kSingerCredit + ")";
            result += "\nswarm knobs (0 to 1; set_swarm, or set_automation without an effect):";
            for (u32 i = 0; i < kSwarmKnobCount; i++) result += std::string("\n- ") + kSwarmKnobs[i].name + ": " + kSwarmKnobs[i].about;
            result += "\neffects (knob low..high, default):\n";
            for (u32 i = 0; i < kEffectCount; i++)
            {
                result += std::string("- ") + kEffects[i].type + ":";
                for (const auto& k : kEffects[i].knobs)
                    if (k.name) result += std::string(" ") + k.name + " " + say("%g", k.low) + ".." + say("%g", k.high) + " (" + say("%g", k.start) + ")";
                result += "\n";
            }
            result += "filter mode: 0 low pass, 1 high pass, 2 band pass; sweepTo above 20 sweeps the cutoff there over sweepBars.\n";
            return true;
        }
        if (name == "set_song")
        {
            if (has(args, "bpm", nx::JsonValue::Type::Number)) song.tempo = { { 0, static_cast<float>(std::max(20.0, std::min(400.0, num(args, "bpm", 120)))) } };
            if (has(args, "bars", nx::JsonValue::Type::Number)) song.length = static_cast<u32>(std::max(1.0, std::min(2000.0, num(args, "bars", 8)))) * kBar;
            song.name = str(args, "name", song.name);
            song.lufs = static_cast<float>(std::max(-30.0, std::min(-8.0, num(args, "lufs", song.lufs))));
            result = info(song);
            return true;
        }
        if (name == "add_track")
        {
            const std::string kind = str(args, "kind"), preset = str(args, "preset"), label = str(args, "name");
            if (label.empty() || label == "master" || findTrack(song, label) >= 0) return no("a track needs a name of its own (not \"master\")");
            if (kind == "sample")
            {
                std::vector<short> mono;
                std::string why;
                if (!readAudio(str(args, "path"), mono, why)) return no(why);
                Instrument in;
                in.kind = "sample";
                in.name = label;
                Sample s;
                s.data = std::make_shared<std::vector<short>>(std::move(mono));
                in.samples.push_back(s);
                song.instruments.push_back(std::move(in));
            }
            else if (kind == "soundfont")
            {
                Instrument in;
                std::string why;
                if (!fontInstrument(str(args, "path"), static_cast<int>(num(args, "bank", 0)), static_cast<int>(num(args, "program", 0)), in, why)) return no(why);
                song.instruments.push_back(std::move(in));
            }
            else
            {
                Instrument in;
                if (!setPreset(in, kind, preset)) return no("there is no " + kind + " \"" + preset + "\"; see presets");
                in.name = preset;
                song.instruments.push_back(std::move(in));
            }
            Track t;
            t.name = label;
            t.instrument = static_cast<u16>(song.instruments.size() - 1);
            t.volume = static_cast<float>(std::max(0.0, std::min(2.0, num(args, "volume", 0.8))));
            t.pan = static_cast<float>(std::max(-1.0, std::min(1.0, num(args, "pan", 0))));
            song.tracks.push_back(std::move(t));
            result = "added track " + label;
            return true;
        }
        if (name == "write_notes" || name == "write_pattern")
        {
            Track* t = track();
            if (!t) return no(noTrack);
            if (t->instrument >= song.instruments.size()) return no("that track has no instrument");
            const std::string into = str(args, "pattern");
            if (into.empty() && !t->patterns.empty()) return no("that track has patterns: say which with pattern, or make_patterns with unmake true");
            std::vector<Note> notes;
            auto add = [&](double start, double length, float key, float velocity, const std::string& lyric) {
                if (start < 0 || start > 4000.0 * kBar || notes.size() > 50000) return;
                Note n;
                n.start = static_cast<u32>(start + 0.5);
                n.length = static_cast<u32>(std::max(1.0, std::min(1000.0 * kBar, length + 0.5)));
                n.key = key;
                n.velocity = std::max(0.0f, std::min(1.0f, velocity));
                n.instrument = t->instrument;
                n.lyric = lyric;
                notes.push_back(std::move(n));
            };
            if (name == "write_notes")
            {
                const nx::JsonValue* list = field(args, "notes");
                for (u32 i = 0; list && i < list->count(); i++)
                {
                    const nx::JsonValue& v = *list->at(i);
                    float key = 60;
                    if (!keyOf(v.find("key"), key)) return no("a note's key is a name like C4 or a MIDI number");
                    add((num(v, "bar", 1) - 1) * kBar + (num(v, "beat", 1) - 1) * kBeat, num(v, "beats", 1) * kBeat, key,
                        static_cast<float>(num(v, "velocity", 0.8)), str(v, "lyric"));
                }
            }
            else
            {
                const std::string steps = str(args, "steps");
                if (steps.empty()) return no("steps is empty");
                float key = 60;
                if (!keyOf(field(args, "key"), key)) return no("key is a name like C4 or a MIDI number");
                const double from = num(args, "from_bar", 1) - 1, bars = num(args, "bars", into.empty() ? song.length / static_cast<double>(kBar) - from : 1);
                const double swing = std::max(0.0, std::min(0.5, num(args, "swing", 0)));
                const u32 step = kBeat / 4;
                const u32 count = static_cast<u32>(std::max(0.0, std::min(4000.0, bars)) * 16);
                for (u32 i = 0; i < count; i++)
                {
                    const char c = steps[i % steps.size()];
                    const float velocity = c == 'X' ? 1.0f : c == 'x' ? 0.75f : c == 'o' ? 0.45f : 0.0f;
                    if (velocity > 0) add(from * kBar + i * step + (i % 2 ? swing * step : 0), step, key, velocity, "");
                }
            }
            if (!into.empty())
            {
                if (t->patterns.empty() && !t->notes.empty()) makePatterns(*t, 1);
                int at = findPattern(*t, into);
                if (at < 0)
                {
                    t->patterns.push_back({ into, kBar, {} });
                    at = static_cast<int>(t->patterns.size()) - 1;
                }
                Pattern& p = t->patterns[static_cast<size_t>(at)];
                if (flag(args, "clear", false)) p.notes.clear();
                for (const Note& n : notes)
                {
                    p.notes.push_back(n);
                    p.length = std::max(p.length, (n.start / kBar + 1) * kBar);
                }
                std::stable_sort(p.notes.begin(), p.notes.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
                arrange(*t);
                result = "wrote " + std::to_string(notes.size()) + " notes into " + into + ", " + say("%.4g", static_cast<double>(p.length) / kBar) + " bars long";
                return true;
            }
            if (flag(args, "clear", false)) t->notes.clear();
            t->notes.insert(t->notes.end(), notes.begin(), notes.end());
            sortNotes(*t);
            for (const Note& n : notes)
                if (n.start + n.length > song.length) song.length = (n.start + n.length + kBar - 1) / kBar * kBar;
            result = "wrote " + std::to_string(notes.size()) + " notes; the song is " + say("%.4g", static_cast<double>(song.length) / kBar) + " bars";
            return true;
        }
        if (name == "chords")
        {
            const Mode mode = guessKey(song, -1);
            result = "key: " + modeName(mode) + "\nchords, a bar each:";
            for (const Chord& c : guessChords(song, mode, -1)) result += " " + chordName(c);
            return true;
        }
        if (name == "compose")
        {
            Tune tune;
            tune.style = str(args, "style");
            tune.part = str(args, "part");
            tune.seed = static_cast<u32>(std::max(0.0, std::min(1e9, num(args, "seed", 1))));
            tune.busy = static_cast<float>(num(args, "busy", 0.5));
            tune.jumps = static_cast<float>(num(args, "jumps", 0.3));
            tune.bars = static_cast<int>(std::max(1.0, std::min(64.0, num(args, "bars", 8))));
            tune.beat = static_cast<int>(std::max(0.0, std::min(3.0, num(args, "beat", 0)))) - 1;
            tune.sections = flag(args, "song", false);
            const std::string key = str(args, "key");
            if (!key.empty())
            {
                Chord root;
                if (!parseChord(key, root)) return no("key is a note, C to B");
                tune.root = root.root;
            }
            return compose(song, tune, result);
        }
        if (name == "sing_words")
        {
            std::string words = str(args, "words");
            const std::string path = str(args, "path", words.empty() ? singerWords() : std::string());
            if (words.empty() && !readWhole(path, words)) return no("cannot read " + path);
            return singWords(song, words, static_cast<u32>(std::max(0.0, std::min(1e9, num(args, "seed", 1)))), str(args, "singer", "nexgen"), wordSyllables, result);
        }
        if (name == "suggest")
        {
            Track* t = track();
            if (!t) return no(noTrack);
            if (t->instrument >= song.instruments.size()) return no("that track has no instrument");
            const std::string part = str(args, "part");
            if (std::none_of(std::begin(kParts), std::end(kParts), [&](const char* p) { return part == p; }))
                return no("part is melody, bass, chords or arp");
            const int self = static_cast<int>(t - song.tracks.data());
            Mode mode = guessKey(song, self);
            const std::string key = str(args, "key");
            if (!key.empty())
            {
                const size_t space = key.find(' ');
                Chord root;
                if (space == std::string::npos || !parseChord(key.substr(0, space), root)) return no("key is like \"A minor\"");
                u32 scale = 0;
                while (scale < kScaleCount && key.substr(space + 1) != kScaleNames[scale]) scale++;
                if (scale == kScaleCount) return no("the scales are major, minor, dorian, major pentatonic and minor pentatonic");
                mode = { root.root, static_cast<int>(scale) };
            }
            std::vector<Chord> chords;
            const std::string named = str(args, "chords");
            for (size_t at = 0; at < named.size();)
            {
                const size_t to = std::min(named.find(' ', at), named.size());
                if (to > at)
                {
                    Chord c;
                    if (!parseChord(named.substr(at, to - at), c)) return no("there is no chord \"" + named.substr(at, to - at) + "\"");
                    chords.push_back(c);
                }
                at = to + 1;
            }
            if (chords.empty()) chords = guessChords(song, mode, self);
            const u32 bars = std::max(1u, (song.length + kBar - 1) / kBar);
            std::vector<Note> notes = writePart(part, mode, chords, bars, static_cast<u32>(std::max(0.0, std::min(1e9, num(args, "seed", 1)))));
            const bool sung = song.instruments[t->instrument].kind == "singer";
            for (Note& n : notes)
            {
                n.instrument = t->instrument;
                if (sung) n.lyric = "la";
            }
            t->patterns.clear();
            t->clips.clear();
            t->notes = std::move(notes);
            sortNotes(*t);
            result = "wrote the " + part + " part, " + std::to_string(t->notes.size()) + " notes in " + modeName(mode) + ", over";
            for (size_t i = 0; i < chords.size() && i < 8; i++) result += " " + chordName(chords[i]);
            if (chords.size() > 8) result += " ...";
            return true;
        }
        if (name == "read_notes")
        {
            Track* t = track();
            if (!t) return no(noTrack);
            const std::vector<Note>* notes = &t->notes;
            if (!str(args, "pattern").empty())
            {
                const int at = findPattern(*t, str(args, "pattern"));
                if (at < 0) return no("there is no pattern \"" + str(args, "pattern") + "\"");
                notes = &t->patterns[static_cast<size_t>(at)].notes;
            }
            const double from = (num(args, "from_bar", 1) - 1) * kBar, to = from + num(args, "bars", 100000) * kBar;
            static const char* const kKeys[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            result = "bar beat beats key velocity\n";
            int count = 0;
            for (const Note& n : *notes)
            {
                if (n.start < from || n.start >= to) continue;
                if (++count > 600) { result += "... more; ask for fewer bars\n"; break; }
                const int key = static_cast<int>(n.key + 0.5f);
                result += std::to_string(n.start / kBar + 1) + " " + say("%.4g", (n.start % kBar) / static_cast<double>(kBeat) + 1) + " "
                    + say("%.4g", n.length / static_cast<double>(kBeat)) + " " + kKeys[((key % 12) + 12) % 12] + std::to_string(key / 12 - 1) + " "
                    + say("%.2f", n.velocity) + (n.lyric.empty() ? "" : " " + n.lyric) + "\n";
            }
            if (!count) result += "(none)\n";
            return true;
        }
        if (name == "make_patterns")
        {
            Track* t = track();
            if (!t) return no(noTrack);
            if (flag(args, "unmake", false))
            {
                unmakePatterns(*t);
                result = "plain notes again";
                return true;
            }
            if (!t->patterns.empty()) return no("that track already has patterns");
            makePatterns(*t, static_cast<u32>(std::max(1.0, std::min(64.0, num(args, "bars", 1)))));
            result = std::to_string(t->patterns.size()) + " patterns:\n" + patternsText(*t);
            return true;
        }
        if (name == "place_clip" || name == "remove_clip")
        {
            Track* t = track();
            if (!t) return no(noTrack);
            const double bar = num(args, "bar", 0);
            if (bar < 1 || bar > 4000) return no("bar counts from 1");
            const u32 at = static_cast<u32>((bar - 1) * kBar);
            if (name == "remove_clip")
            {
                for (size_t i = t->clips.size(); i-- > 0;)
                {
                    const Clip c = t->clips[i];
                    if (c.pattern < t->patterns.size() && at >= c.start && at < c.start + t->patterns[c.pattern].length)
                    {
                        t->clips.erase(t->clips.begin() + i);
                        arrange(*t);
                        result = "removed";
                        return true;
                    }
                }
                return no("there is no clip at that bar");
            }
            const int which = findPattern(*t, str(args, "pattern"));
            if (which < 0) return no("there is no pattern \"" + str(args, "pattern") + "\" on that track");
            const u32 length = t->patterns[static_cast<size_t>(which)].length;
            const int times = static_cast<int>(std::max(1.0, std::min(1000.0, num(args, "times", 1))));
            for (int k = 0; k < times; k++)
            {
                const u32 start = at + k * length;
                t->clips.erase(std::remove_if(t->clips.begin(), t->clips.end(), [&](const Clip& c) { return c.start >= start && c.start < start + length; }),
                    t->clips.end());
                t->clips.push_back({ start, static_cast<u16>(which) });
                if (start + length > song.length) song.length = (start + length + kBar - 1) / kBar * kBar;
            }
            arrange(*t);
            result = "placed";
            return true;
        }
        if (name == "set_track")
        {
            Track* t = track();
            if (!t) return no(noTrack);
            if (flag(args, "remove", false)) { song.tracks.erase(song.tracks.begin() + (t - song.tracks.data())); result = "removed"; return true; }
            t->volume = static_cast<float>(std::max(0.0, std::min(2.0, num(args, "volume", t->volume))));
            t->pan = static_cast<float>(std::max(-1.0, std::min(1.0, num(args, "pan", t->pan))));
            t->mute = flag(args, "mute", t->mute);
            t->solo = flag(args, "solo", t->solo);
            result = "set";
            return true;
        }
        if (name == "set_effects")
        {
            std::vector<Effect>* into = &song.master;
            if (str(args, "track") != "master")
            {
                Track* t = track();
                if (!t) return no(noTrack);
                into = &t->effects;
            }
            std::vector<Effect> effects;
            const nx::JsonValue* list = field(args, "effects");
            for (u32 i = 0; list && i < list->count(); i++)
            {
                const nx::JsonValue& v = *list->at(i);
                const std::string type = str(v, "type");
                if (!effectKind(type)) return no("there is no effect \"" + type + "\"; see presets");
                Effect e = newEffect(type);
                e.source = str(v, "source");
                for (u32 k = 0; k < v.count(); k++)
                    if (v.at(k)->type() == nx::JsonValue::Type::Number && std::isfinite(v.at(k)->number())) e.set(v.key(k), static_cast<float>(v.at(k)->number()));
                effects.push_back(std::move(e));
            }
            *into = std::move(effects);
            result = "set";
            return true;
        }
        if (name == "set_automation")
        {
            const std::string knob = str(args, "knob"), type = str(args, "effect");
            std::vector<Lane>* lanes = nullptr;
            const bool master = str(args, "track") == "master";
            Track* t = master ? nullptr : track();
            if (!master && !t) return no(noTrack);
            if (type.empty())
            {
                bool swarms = false;
                if (t && t->instrument < song.instruments.size() && song.instruments[t->instrument].kind == "swarm")
                    for (u32 k = 0; k < kSwarmKnobCount; k++) swarms = swarms || knob == kSwarmKnobs[k].name;
                if (master || (knob != "volume" && knob != "pan" && !swarms)) return no("without an effect, knob is volume or pan of a track (or a swarm's knob)");
                lanes = &t->lanes;
            }
            else
            {
                std::vector<Effect>& list = master ? song.master : t->effects;
                for (Effect& e : list)
                    if (e.type == type) { lanes = &e.lanes; break; }
                if (!lanes) return no("there is no " + type + " there: add it with set_effects");
                bool known = false;
                for (const auto& k : effectKind(type)->knobs) known = known || (k.name && knob == k.name);
                if (!known) return no("a " + type + " has no knob \"" + knob + "\"");
            }
            Lane lane;
            lane.knob = knob;
            const nx::JsonValue* points = field(args, "points");
            for (u32 i = 0; points && i < points->count() && i < 2000; i++)
            {
                const nx::JsonValue& v = *points->at(i);
                const double at = (num(v, "bar", 1) - 1) * kBar + (num(v, "beat", 1) - 1) * kBeat;
                lane.keys.push_back({ static_cast<u32>(std::max(0.0, std::min(4000.0 * kBar, at))), static_cast<float>(num(v, "value", 0)) });
            }
            std::stable_sort(lane.keys.begin(), lane.keys.end(), [](const Key& a, const Key& b) { return a.at < b.at; });
            lanes->erase(std::remove_if(lanes->begin(), lanes->end(), [&](const Lane& l) { return l.knob == knob; }), lanes->end());
            if (!lane.keys.empty()) lanes->push_back(lane);
            result = lane.keys.empty() ? "automation removed" : "automated " + knob + " with " + std::to_string(lane.keys.size()) + " points";
            return true;
        }
        if (name == "soundfont_presets")
        {
            std::vector<FontPreset> list;
            std::string why;
            if (!fontPresets(str(args, "path"), list, why)) return no(why);
            result = "bank program name\n";
            for (const FontPreset& f : list) result += std::to_string(f.bank) + " " + std::to_string(f.program) + " " + f.name + "\n";
            return true;
        }
        if (name == "set_sound")
        {
            Track* t = track();
            if (!t) return no(noTrack);
            if (t->instrument >= song.instruments.size()) return no("that track has no instrument");
            Instrument& in = song.instruments[t->instrument];
            const std::string preset = str(args, "preset");
            if (!preset.empty() && !setPreset(in, in.kind == "drum" ? "drum" : "synth", preset)) return no("there is no preset \"" + preset + "\"; see presets");
            if (in.kind != "synth" && in.kind != "drum") return no("only a synth or a drum has these knobs");
            const nx::JsonValue* knobs = args.find("knobs");
            for (u32 k = 0; knobs && k < knobs->count(); k++)
            {
                bool known = false;
                const SoundKnob* list = in.kind == "drum" ? kDrumKnobs : kSynthKnobs;
                for (u32 i = 0; i < (in.kind == "drum" ? kDrumKnobCount : kSynthKnobCount); i++) known = known || knobs->key(k) == list[i].name;
                if (!known) return no("there is no knob \"" + std::string(knobs->key(k)) + "\"");
                setSoundKnob(in, knobs->key(k), static_cast<float>(knobs->at(k)->number()));
            }
            result = "sound set: " + t->name + " is " + in.kind + " " + in.preset;
            return true;
        }

        if (name == "set_swarm")
        {
            Track* t = track();
            if (!t) return no(noTrack);
            if (t->instrument >= song.instruments.size() || song.instruments[t->instrument].kind != "swarm") return no("that track is not a swarm");
            Instrument& in = song.instruments[t->instrument];
            const std::string preset = str(args, "preset");
            if (!preset.empty() && !setSwarm(in, preset)) return no("there is no swarm \"" + preset + "\"");
            for (Param& p : in.knobs) p.value = static_cast<float>(std::max(0.0, std::min(1.0, num(args, p.name.c_str(), p.value))));
            result = in.preset + ":";
            for (const Param& p : in.knobs) result += " " + p.name + "=" + say("%.2f", p.value);
            return true;
        }
        if (name == "autotune")
        {
            Track* t = track();
            if (!t) return no(noTrack);
            if (t->instrument >= song.instruments.size() || song.instruments[t->instrument].kind != "sample" || song.instruments[t->instrument].samples.empty())
                return no("auto-tune needs a track of recorded sound");
            float key = 60;
            nx::JsonValue keyName;
            keyName.setText(str(args, "key", "C") + "4");
            if (!keyOf(&keyName, key)) return no("key is C, C#, D ... B");
            Sample& s = song.instruments[t->instrument].samples[0];
            if (!s.data) return no("that track has no sound");
            s.data = std::make_shared<std::vector<short>>(autotune(*s.data, static_cast<int>(key) % 12, str(args, "scale", "major"),
                static_cast<float>(num(args, "strength", 1)), static_cast<float>(num(args, "glide", 0.3))));
            result = "tuned";
            return true;
        }
        if (name == "analyze")
        {
            Analysis a;
            renderLoop(song, a);
            result = report(song, a);
            return true;
        }
        if (name == "export")
        {
            Analysis a;
            std::string why;
            // Her lines are kept with the song, so that the next export need not sing them again.
            std::string credit;
            bakeSwarms(song);
            for (const Track& t : song.tracks)
            {
                if (t.instrument >= song.instruments.size() || song.instruments[t.instrument].kind != "singer" || t.notes.empty()) continue;
                credit = std::string("\ncredit it: ") + singerCredit(song.instruments[t.instrument].preset);
                if (!singerRemark().empty()) credit += "\n" + singerRemark();
            }
            if (!exportFile(song, str(args, "path"), a, why)) return no(why);
            result = "exported " + str(args, "path") + "\n" + report(song, a) + credit;
            return true;
        }
        return no("there is no command \"" + name + "\"");
    }
    }

    int runScript(const std::string& path)
    {
        std::string text, error;
        if (!readWhole(path, text)) { fprintf(stderr, "cannot read %s\n", path.c_str()); return 2; }
        nx::JsonValue root;
        if (!root.parse(text.data(), text.size(), error) || root.type() != nx::JsonValue::Type::Array)
        {
            fprintf(stderr, "%s: a script is a JSON array of [command, arguments]: %s\n", path.c_str(), error.c_str());
            return 2;
        }
        Session session;
        const nx::JsonValue none;
        for (u32 i = 0; i < root.count(); i++)
        {
            const nx::JsonValue* step = root.at(i);
            if (step->count() < 1) continue;
            std::string result;
            if (!runCommand(session, step->at(0)->text(), step->count() > 1 ? *step->at(1) : none, result))
            {
                fprintf(stderr, "step %u (%s): %s\n", i + 1, step->at(0)->text().c_str(), result.c_str());
                return 1;
            }
            printf("%s: %s\n", step->at(0)->text().c_str(), result.c_str());
        }
        return 0;
    }

    // The Model Context Protocol over stdin and stdout: a line of JSON-RPC each way.
    int runMcp()
    {
        Session session;
        std::string line;
        for (;;)
        {
            const int c = getchar();
            if (c == EOF) return 0;
            if (c != '\n') { if (line.size() < 8u * 1024 * 1024) line += static_cast<char>(c); continue; }
            nx::JsonValue m;
            std::string error;
            const bool ok = m.parse(line.data(), line.size(), error);
            const bool empty = line.find_first_not_of(" \r\t") == std::string::npos;
            line.clear();
            if (empty) continue;
            auto send = [](const std::string& body) { fputs(body.c_str(), stdout); fputc('\n', stdout); fflush(stdout); };
            if (!ok) { send(R"({"jsonrpc":"2.0","id":null,"error":{"code":-32700,"message":"parse error"}})"); continue; }
            const nx::JsonValue* id = m.find("id");
            const std::string method = str(m, "method");
            if (!id || method.empty()) continue;   // a notification, or a reply: nothing to say
            const std::string head = "{\"jsonrpc\":\"2.0\",\"id\":" + id->write(true) + ",";
            const nx::JsonValue* params = m.find("params");
            auto quoted = [](const std::string& s) { std::string o; nx::jsonQuote(o, s); return o; };
            if (method == "initialize")
            {
                const std::string version = params ? str(*params, "protocolVersion", "2025-06-18") : "2025-06-18";
                send(head + "\"result\":{\"protocolVersion\":" + quoted(version) + ",\"capabilities\":{\"tools\":{}},\"serverInfo\":{\"name\":\"nexgen-studio\",\"version\":\"1\"}}}");
            }
            else if (method == "ping")
            {
                send(head + "\"result\":{}}");
            }
            else if (method == "tools/list")
            {
                std::string o = head + "\"result\":{\"tools\":[";
                for (u32 i = 0; i < kCommandCount; i++)
                    o += std::string(i ? "," : "") + "{\"name\":" + quoted(kCommands[i].name) + ",\"description\":" + quoted(kCommands[i].about) + ",\"inputSchema\":" + kCommands[i].schema + "}";
                send(o + "]}}");
            }
            else if (method == "tools/call" && params)
            {
                const nx::JsonValue none;
                const nx::JsonValue* args = params->find("arguments");
                std::string result;
                const bool done = runCommand(session, str(*params, "name"), args ? *args : none, result);
                // What has been saved once is kept saved, so the open window follows along.
                std::string why;
                const std::string name = str(*params, "name");
                if (done && !session.path.empty() && (changes(name) || name == "undo" || name == "redo"))
                    saveSong(session.song, session.path, why);
                send(head + "\"result\":{\"content\":[{\"type\":\"text\",\"text\":" + quoted(result) + "}],\"isError\":" + (done ? "false" : "true") + "}}");
            }
            else
            {
                send(head + "\"error\":{\"code\":-32601,\"message\":\"unknown method\"}}");
            }
        }
    }
}
