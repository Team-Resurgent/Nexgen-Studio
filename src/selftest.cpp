// nexgen-studio --selftest: what has broken before, and what mustn't.
#include "selftest.h"

#include "booth.h"
#include "commands.h"
#include "engine.h"
#include "gpusynth.h"
#include "helpers.h"
#include "singer.h"
#include "compose.h"
#include "swarm.h"
#include "synth.h"
#include "vocal.h"

#include <chrono>
#include <thread>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>

namespace studio
{
    namespace
    {
        int failures = 0;
        void check(bool ok, const char* what)
        {
            if (!ok) { fprintf(stderr, "FAILED: %s\n", what); failures++; }
        }
    }

    int runSelfTest()
    {
        // A module's note that ends part way through a block dies away from that very frame: no hole, and no click.
        {
            Song song;
            song.length = kBeat * 4;
            Instrument in;
            in.kind = "sample";
            Sample s;
            s.data = std::make_shared<std::vector<short>>(1000, static_cast<short>(16000));
            s.loopLength = 1000;
            in.samples.push_back(s);
            song.instruments.push_back(in);
            Track t;
            t.name = "t";
            Note n;
            n.length = 10;   // 2500 frames: not a whole number of blocks
            n.curve.push_back({ 0, 60, 0.5f, 0.5f });
            t.notes.push_back(n);
            song.tracks.push_back(t);
            const std::vector<float> out = renderPlain(song);
            float step = 0;
            for (size_t i = 2; i < out.size(); i += 2) step = std::max(step, fabsf(out[i] - out[i - 2]));
            check(out[2 * 2400] > 0.1f, "the note sounds");
            check(step < 0.02f, "a note's end doesn't click");
        }
        // Saved and loaded, a song is the same: it renders the same.
        {
            Song song;
            song.length = kBar;
            Instrument drum;
            setPreset(drum, "drum", "kick");
            song.instruments.push_back(drum);
            Track t;
            t.name = "Kick \"1\"";
            Note n;
            t.notes.push_back(n);
            t.effects.push_back(newEffect("delay"));
            song.tracks.push_back(t);
            char folder[512] = {};
            size_t length = 0;
            getenv_s(&length, folder, sizeof(folder), "TEMP");
            const std::string path = std::string(folder) + "/nexgen-studio-selftest.nxsong";
            std::string why;
            Song back;
            check(saveSong(song, path, why) && loadSong(back, path, why), "a song saves and loads");
            check(back.tracks.size() == 1 && back.tracks[0].name == t.name && renderPlain(back) == renderPlain(song), "and is the same");
            Analysis a;
            renderLoop(back, a);
            check(fabsf(a.lufs - back.lufs) < 0.5f || a.peak > -2, "the loop is brought to its loudness");
            remove(path.c_str());
        }
        // Cut into patterns, a song sounds as it did; and saved, it keeps them.
        {
            Song song;
            song.length = kBar * 4;
            Instrument in;
            setPreset(in, "synth", "pluck");
            song.instruments.push_back(in);
            Track t;
            t.name = "t";
            for (u32 bar = 0; bar < 4; bar++)
            {
                Note n;
                n.start = bar * kBar + kBeat;
                n.length = kBeat * 4;      // over the bar's end
                n.key = bar == 2 ? 67.0f : 60.0f;
                t.notes.push_back(n);
            }
            song.tracks.push_back(t);
            const std::vector<float> plain = renderPlain(song);
            makePatterns(song.tracks[0], 1);
            check(song.tracks[0].patterns.size() == 2 && song.tracks[0].clips.size() == 4, "bars alike are one pattern");
            check(renderPlain(song) == plain, "cut into patterns it sounds the same");
            char folder[512] = {};
            size_t length = 0;
            getenv_s(&length, folder, sizeof(folder), "TEMP");
            const std::string path = std::string(folder) + "/nexgen-studio-selftest2.nxsong";
            std::string why;
            Song back;
            check(saveSong(song, path, why) && loadSong(back, path, why) && back.tracks[0].patterns.size() == 2 && back.tracks[0].clips.size() == 4
                      && renderPlain(back) == plain,
                  "patterns are saved and loaded");
            remove(path.c_str());

            // Changed while it sounds, its notes moved in memory and gone: the one sounding goes on.
            Renderer r;
            std::vector<float> block(2048);
            for (int i = 0; i < 32; i++) r.render(song, block.data(), 1024);   // past beat 2, where the first starts
            song.tracks[0].clips.clear();
            song.tracks[0].notes = std::vector<Note>();
            r.resync(song);
            r.render(song, block.data(), 1024);
            float loud = 0;
            for (float v : block) loud = std::max(loud, fabsf(v));
            check(loud > 0.001f, "a sounding note outlives its removal");
        }
        // Every change can be taken back and made again; one that fails leaves nothing to take back.
        {
            Session session;
            std::string result;
            auto run = [&](const char* name, const std::string& json) {
                nx::JsonValue args;
                std::string error;
                args.parse(json.data(), json.size(), error);
                return runCommand(session, name, args, result);
            };
            auto notes = [&] { return session.song.tracks.empty() ? size_t(0) : session.song.tracks[0].notes.size(); };
            check(run("add_track", R"({"name":"k","kind":"drum","preset":"kick"})"), "a track is added");
            check(run("write_pattern", R"({"track":"k","pattern":"A","steps":"x...x..."})") && notes() == 0, "a pattern is written, not yet placed");
            check(run("place_clip", R"({"track":"k","pattern":"A","bar":1,"times":2})") && notes() == 8, "placed twice it plays twice");
            check(!run("place_clip", R"({"track":"k","pattern":"B","bar":1})"), "there is no pattern B");
            check(run("undo", "{}") && notes() == 0, "undo takes the clips back");
            check(run("redo", "{}") && notes() == 8, "redo places them again");
            check(run("remove_clip", R"({"track":"k","bar":2})") && notes() == 4, "a clip is removed");
            check(run("undo", "{}") && run("undo", "{}") && run("undo", "{}") && run("undo", "{}") && session.song.tracks.empty() && !run("undo", "{}"),
                  "back to the beginning and no further");
        }
        // A knob drawn along the song is followed, and kept.
        {
            Song song;
            song.length = kBar;
            Instrument in;
            setPreset(in, "synth", "organ");
            song.instruments.push_back(in);
            Track t;
            t.name = "t";
            Note n;
            n.length = kBar;
            t.notes.push_back(n);
            t.lanes.push_back({ "volume", { { 0, 0.0f }, { kBar, 1.0f } } });
            t.effects.push_back(newEffect("filter"));
            t.effects[0].lanes.push_back({ "cutoff", { { 0, 200.0f }, { kBar, 8000.0f } } });
            song.tracks.push_back(t);
            const std::vector<float> out = renderPlain(song);   // which leaves automation and effects out
            std::vector<float> turnedUp(out.size());
            Renderer r;
            r.render(song, turnedUp.data(), static_cast<u32>(turnedUp.size() / 2), false);
            auto power = [&](const std::vector<float>& x, size_t from) {
                double sum = 0;
                for (size_t i = from; i < from + 9600; i++) sum += static_cast<double>(x[i]) * x[i];
                return sum;
            };
            check(power(turnedUp, 0) < power(turnedUp, turnedUp.size() - 20000) * 0.05, "an automated volume and filter open up");
            char folder[512] = {};
            size_t length = 0;
            getenv_s(&length, folder, sizeof(folder), "TEMP");
            const std::string path = std::string(folder) + "/nexgen-studio-selftest3.nxsong";
            std::string why;
            Song back;
            check(saveSong(song, path, why) && loadSong(back, path, why) && back.tracks[0].lanes.size() == 1 && back.tracks[0].effects[0].lanes.size() == 1
                      && back.tracks[0].effects[0].lanes[0].keys.size() == 2,
                  "automation is saved and loaded");
            remove(path.c_str());
        }
        // The card adds up what the processor does. (With no card to hand there is nothing to compare.)
        {
            const std::vector<Partial> partials = { { 1201, 77, 0.5f, 0 }, { 3607, 4000, 0.25f, 0 }, { 40001, 9, 0.125f, 0 } };
            std::vector<float> a, b;
            sumPartials(partials, a, false);
            float worst = 0;
            if (sumPartials(partials, b, true))
                for (size_t i = 0; i < a.size(); i++) worst = std::max(worst, fabsf(a[i] - b[i]));
            check(worst < 0.001f, "a pad's table is the same from the card");
            const std::vector<Grain> grains = { { 0.3f, 0.01f, 0.012f, 0.0f, 0.5f, 1, 0.5f, 0 }, { 1.0f, 0.2f, 0.2f, 0.25f, 0.1f, 0.3f, 1, 0 } };
            std::vector<float> c(1024, 0.0f), d(1024, 0.0f);
            sumGrains(grains, 1, 2, 256, c.data(), false);
            worst = 0;
            if (sumGrains(grains, 1, 2, 256, d.data(), true))
                for (size_t i = 0; i < c.size(); i++) worst = std::max(worst, fabsf(c[i] - d[i]));
            check(worst < 0.001f, "a flock's voices are the same from the card");
        }
        // A flock flies the same way twice, again only when something changes, and comes round without a click.
        {
            Song song;
            song.length = kBar;
            Instrument in;
            check(setPreset(in, "swarm", "murmuration"), "there is a murmuration");
            song.instruments.push_back(in);
            Track t;
            t.name = "t";
            Note n;
            n.length = kBar;
            n.key = 57;
            t.notes.push_back(n);
            song.tracks.push_back(t);
            Song again = song;
            bakeSwarms(song);
            bakeSwarms(again);
            const auto first = song.tracks[0].baked;
            check(first && !first->empty() && *first == *again.tracks[0].baked, "the same flock twice");
            bakeSwarms(song);
            check(song.tracks[0].baked == first, "an unchanged flock is not flown again");
            float loud = 0, step = 0, seam = 0;
            for (size_t i = 2; first && i < first->size(); i++)
            {
                loud = std::max(loud, fabsf((*first)[i]));
                step = std::max(step, fabsf((*first)[i] - (*first)[i - 2]));
            }
            if (first && first->size() > 2) seam = fabsf((*first)[0] - (*first)[first->size() - 2]);
            check(loud > 0.05f && seam <= step, "it sounds, and its end meets its start");
            song.tracks[0].notes[0].key = 60;
            bakeSwarms(song);
            check(song.tracks[0].baked != first, "another note, another flight");
            // A recorded finger: exported with the flight, kept in the file, and gone with its removal.
            auto lean = [&]() {
                double l = 1e-12, r = 1e-12;
                const std::vector<float>& line = *song.tracks[0].baked;
                for (size_t i = line.size() / 4; i + 1 < line.size() * 3 / 4; i += 2) { l += line[i] * line[i]; r += line[i + 1] * line[i + 1]; }
                return r / l;
            };
            const auto untouched = song.tracks[0].baked;
            writeTouch(song.tracks[0].touches, 0, { 0, 1, 10, 3, 8, 1 });
            writeTouch(song.tracks[0].touches, 0, { kBar - 1, 1, 10, 3, 8, 0 });
            check(fingerAt(song.tracks[0].touches, kBeat).push == 1 && fingerAt(song.tracks[0].touches, kBar).push == 0, "a recorded finger is down where it was recorded");
            bakeSwarms(song);
            check(lean() > 4, "an exported flock follows the recorded finger");
            auto top = [](const std::vector<float>& line) {
                float most = 0;
                for (float v : line) most = std::max(most, fabsf(v));
                return most;
            };
            // Gathered to a point, not only off to a side.
            writeTouch(song.tracks[0].touches, 0, { 0, 0, 10, 0.4f, 1, 1 });
            bakeSwarms(song);
            printf("flock peak %.2f, gathered %.2f\n", top(*untouched), top(*song.tracks[0].baked));
            check(top(*song.tracks[0].baked) < top(*untouched) * 2.5f, "gathering the flock does not make it blare");
            writeTouch(song.tracks[0].touches, 0, { 0, 1, 10, 3, 8, 1 });
            std::string why;
            const std::string path = "selftest_touch.nxsong";
            Song back;
            check(saveSong(song, path, why) && loadSong(back, path, why) && back.tracks[0].touches.size() == 2 && back.tracks[0].touches[0].push == 1,
                  "recorded touches are kept in the song");
            remove(path.c_str());
            writeTouch(song.tracks[0].touches, 0, { kBar, 0, 0, 1, 1, 0 });
            check(song.tracks[0].touches.size() == 2, "recording over takes the place of what was there");
            song.tracks[0].touches.clear();
            bakeSwarms(song);
            check(*song.tracks[0].baked == *untouched, "cleared, it flies as before");
        }
        // Every effect's every knob is heard, on the master and on a track, and so is a lane drawn for it.
        {
            Song song;
            song.length = kBar * 2;
            auto part = [&](const char* kind, const char* preset, float key, u32 every, u32 length) {
                Instrument in;
                setPreset(in, kind, preset);
                song.instruments.push_back(in);
                Track t;
                t.name = preset;
                t.instrument = static_cast<u16>(song.instruments.size() - 1);
                for (u32 at = 0; at < song.length; at += every)
                {
                    Note n;
                    n.start = at;
                    n.length = length;
                    n.key = key;
                    n.instrument = t.instrument;
                    t.notes.push_back(n);
                }
                song.tracks.push_back(t);
            };
            part("drum", "kick", 60, kBeat, kBeat / 2);
            part("drum", "hat", 60, kBeat / 2, kBeat / 4);
            part("synth", "supersaw", 60, kBeat * 2, kBeat);
            auto heard = [&]() {
                std::vector<float> out(static_cast<size_t>(framesAt(song, song.length)) * 2);
                Renderer r;
                r.render(song, out.data(), static_cast<u32>(out.size() / 2), true);
                return out;
            };
            auto differ = [](const std::vector<float>& a, const std::vector<float>& b) {
                for (size_t i = 0; i < a.size() && i < b.size(); i++)
                    if (fabsf(a[i] - b[i]) > 0.005f) return true;
                return false;
            };
            const std::vector<float> dry = heard();
            for (u32 k = 0; k < kEffectCount; k++)
                for (int where = 0; where < 2; where++)
                {
                    const EffectKind& kind = kEffects[k];
                    std::vector<Effect>& chain = where ? song.tracks[2].effects : song.master;
                    const std::string name = std::string(kind.type) + (where ? " on a track" : " on the master");
                    chain = { newEffect(kind.type) };
                    if (std::string(kind.type) != "eq") check(differ(heard(), dry), (name + " is heard as it is added").c_str());
                    for (const auto& knob : kind.knobs)
                    {
                        if (!knob.name) continue;
                        const std::string what = name + ": " + knob.name;
                        chain = { newEffect(kind.type) };
                        // A sweep's length means nothing with nowhere to sweep to.
                        if (what.find("sweepBars") != std::string::npos) chain[0].set("sweepTo", 9000);
                        const float low = std::string(knob.name) == "sweepTo" ? 200.0f : knob.low;
                        chain[0].set(knob.name, low);
                        const std::vector<float> at = heard();
                        chain[0].set(knob.name, knob.high);
                        check(differ(at, heard()), (what + " is heard").c_str());
                        chain[0].set(knob.name, low);
                        Lane lane;
                        lane.knob = knob.name;
                        lane.keys = { { 0, knob.high } };
                        chain[0].lanes = { lane };
                        check(differ(at, heard()), (what + " follows its lane").c_str());
                    }
                    chain.clear();
                }
        }
        // Played from a part of a frame short of the end, it goes round (it once stood there for ever).
        {
            Song song;
            song.length = kBar;
            Renderer r;
            std::vector<float> block(2048);
            r.seek(song, framesAt(song, song.length) - 0.5);
            r.render(song, block.data(), 1024);
            check(r.position() < 2048, "the end of a song is got past");
            // A marked section goes round and round.
            song.length = kBar * 4;
            r.loopStart = kBar;
            r.loopEnd = kBar * 2;
            r.seek(song, framesAt(song, kBar * 2) - 100.25);
            r.render(song, block.data(), 1024);
            check(r.position() >= framesAt(song, kBar) - 1 && r.position() < framesAt(song, kBar) + 1024, "a looped section starts again at its end");

            // Landing exactly on the end is the end too (it once played on to the end of the song).
            r.seek(song, framesAt(song, kBar * 2) - 1024);
            r.render(song, block.data(), 1024);
            r.render(song, block.data(), 1024);
            check(r.position() == framesAt(song, kBar) + 1024, "a loop that ends on a block goes round");
        }
        // Every sound sounds, every knob of the editor is heard, and a turned one is saved.
        {
            auto played = [](const Instrument& in) {
                std::vector<float> mono(kRate, 0.0f);
                SynthVoice voice;
                renderSynth(voice, in, 57, 0.8f, "", kRate / 2, mono.data(), static_cast<u32>(mono.size()));
                return mono;
            };
            auto loud = [](const std::vector<float>& a) {
                float top = 0;
                for (float s : a) top = std::max(top, fabsf(s));
                return top;
            };
            auto differ = [](const std::vector<float>& a, const std::vector<float>& b) {
                for (size_t i = 0; i < a.size() && i < b.size(); i++)
                    if (fabsf(a[i] - b[i]) > 0.002f) return true;
                return a.size() != b.size();
            };
            for (u32 i = 0; i < kSynthCount; i++)
            {
                Instrument in;
                setPreset(in, "synth", kSynths[i]);
                check(loud(played(in)) > 0.02f, (std::string(kSynths[i]) + " sounds").c_str());
            }
            for (u32 i = 0; i < kSynthKnobCount; i++)
            {
                const std::string name = kSynthKnobs[i].name;
                Instrument in;
                setPreset(in, "synth", "lead");
                // Some knobs mean something only beside others.
                auto with = [&](const char* knob, float value) { setSoundKnob(in, knob, value); };
                with("cutoff", 900);
                if (name == "fm ratio" || name == "fm depth") with("wave", 4);
                if (name == "damping") with("wave", 5);
                if (name.compare(0, 8, "harmonic") == 0) with("wave", 6);
                if (name == "osc2 wave" || name == "osc2 pitch") with("osc2 level", 0.8f);
                if (name == "osc3 wave" || name == "osc3 pitch") with("osc3 level", 0.8f);
                if (name == "lfo rate") with("lfo depth", 2);
                if (name == "decay" || name == "sustain") with("sustain", 0.5f);
                setSoundKnob(in, name, kSynthKnobs[i].low);
                const std::vector<float> low = played(in);
                setSoundKnob(in, name, kSynthKnobs[i].high);
                check(differ(low, played(in)), ("the synth's " + name + " is heard").c_str());
            }
            for (u32 i = 0; i < kDrumKnobCount; i++)
            {
                Instrument in;
                setPreset(in, "drum", "snare");
                setSoundKnob(in, kDrumKnobs[i].name, kDrumKnobs[i].low);
                const std::vector<short> low = *in.samples[0].data;
                setSoundKnob(in, kDrumKnobs[i].name, kDrumKnobs[i].high);
                check(low != *in.samples[0].data, (std::string("the drum's ") + kDrumKnobs[i].name + " is heard").c_str());
            }
            Song song;
            song.length = kBar;
            Instrument drum, synth;
            setPreset(drum, "drum", "kick");
            setSoundKnob(drum, "pitch", 7);
            setPreset(synth, "synth", "guitar");
            setSoundKnob(synth, "damping", 0.8f);
            song.instruments = { drum, synth };
            for (u16 i = 0; i < 2; i++)
            {
                Track t;
                t.name = i ? "g" : "k";
                t.instrument = i;
                Note n;
                n.instrument = i;
                t.notes.push_back(n);
                song.tracks.push_back(t);
            }
            std::string why;
            Song back;
            check(saveSong(song, "selftest_sound.nxsong", why) && loadSong(back, "selftest_sound.nxsong", why) && renderPlain(back) == renderPlain(song),
                  "turned knobs are saved and loaded");
            remove("selftest_sound.nxsong");
        }
        // The tune helper.
        {
            for (u32 s = 0; s < kStyleCount; s++)
            {
                Song song, again;
                std::string said;
                Tune tune;
                tune.style = kStyles[s];
                tune.seed = 7;
                check(compose(song, tune, said) && song.tracks.size() == 6 && song.length == 8 * kBar, "a tune of each type is written");
                compose(again, tune, said);
                bool same = true, fitting = false;
                for (size_t t = 0; t < song.tracks.size(); t++)
                {
                    same = same && song.tracks[t].notes.size() == again.tracks[t].notes.size();
                    for (size_t n = 0; same && n < song.tracks[t].notes.size(); n++)
                        same = song.tracks[t].notes[n].key == again.tracks[t].notes[n].key && song.tracks[t].notes[n].start == again.tracks[t].notes[n].start;
                }
                // Any key will do (a minor one has its relative major's notes): a guess at which can be wrong.
                for (int root = 0; !fitting && root < 12; root++)
                {
                    fitting = true;
                    for (size_t t = 3; t < 6 && t < song.tracks.size(); t++)
                        for (const Note& n : song.tracks[t].notes) fitting = fitting && inScale({ root, 0 }, static_cast<int>(n.key));
                }
                check(same, "the same seed writes the same tune");
                check(fitting, (std::string("bass, chords and melody keep to one key: ") + kStyles[s]).c_str());
                check(!song.tracks[5].notes.empty() && !song.tracks[3].notes.empty(), "with a melody and a bass");
                const std::vector<Note> kick = song.tracks[0].notes, melody = song.tracks[5].notes;
                Tune other = tune;
                other.part = "melody";
                other.seed = 8;
                check(compose(song, other, said) && song.tracks.size() == 6 && song.tracks[0].notes.size() == kick.size(), "one part is written again alone");
                bool changed = song.tracks[5].notes.size() != melody.size();
                for (size_t n = 0; !changed && n < melody.size(); n++)
                    changed = melody[n].key != song.tracks[5].notes[n].key || melody[n].start != song.tracks[5].notes[n].start;
                check(changed, "and comes out another way");
            }
            {
                Song song;
                std::string said;
                Tune tune;
                tune.style = "house";
                tune.sections = true;
                check(compose(song, tune, said) && song.length == 56 * kBar, "a whole song is written");
                const Track& melody = song.tracks[5];
                check(melody.clips.size() == 8 && melody.patterns.size() == 5, "in sections, like ones one pattern");
                auto between = [&](u32 from, u32 bars) {
                    std::string out;
                    for (const Note& n : song.tracks[5].notes)
                        if (n.start >= from * kBar && n.start < (from + bars) * kBar) out += std::to_string(n.start - from * kBar) + ":" + std::to_string(static_cast<int>(n.key)) + " ";
                    return out;
                };
                check(between(12, 8) == between(28, 8) && between(12, 8) != between(4, 8) && between(0, 4).empty(), "the chorus comes back, unlike the verse, after a tuneless intro");
                Tune again = tune;
                again.sections = false;
                again.part = "bass";
                again.seed = 5;
                check(compose(song, again, said) && song.tracks[3].clips.size() == 8 && song.length == 56 * kBar, "a part written again keeps the sections");
            }
            {
                Song song;
                std::string said;
                Tune tune;
                tune.style = "pop";
                tune.sections = true;
                compose(song, tune, said);
                auto count = [](const std::string& w) { return guessSyllables(w); };
                check(guessSyllables("time") == 1 && guessSyllables("little") == 2 && guessSyllables("tonight") == 2, "syllables are counted");
                check(singWords(song, "[verse]\nhold my hand tonight\n[chorus]\nhigher in the sky\n", 3, "nexgen", count, said), "words are sung");
                const Track& vocal = song.tracks.back();
                check(vocal.name == "vocal" && vocal.notes.size() == 5 * 8 + 5 * 12 && song.tracks[5].mute, "every syllable a note, the melody muted");
                check(vocal.notes[3].lyric == "ton-" && vocal.notes[4].lyric == "ight" && vocal.notes.front().start >= 4 * kBar, "a long word joined up, after the intro");
                float low = 127, high = 0;
                for (const Note& n : vocal.notes) { low = std::min(low, n.key); high = std::max(high, n.key); }
                check(low >= 52 && high <= 76, "in a range a voice is comfortable in");
                check(!singWords(song, "  \n", 3, "nexgen", count, said), "no words, nothing sung");
            }
            {
                u32 listed = 0;
                bool known = true;
                for (const StyleFamily& family : kFamilies)
                    for (const char* const* name = family.styles; name < family.styles + 20 && *name; name++, listed++)
                        known = known && std::any_of(std::begin(kStyles), std::end(kStyles), [&](const char* s) { return std::string(s) == *name; });
                check(known && listed == kStyleCount, "every type is in one family");
            }
            Song song;
            std::string said;
            Tune tune;
            tune.style = "polka";
            check(!compose(song, tune, said) && song.tracks.empty(), "only the types there are");
        }
        // A singer: a track of her own, whose line is made again when a word of it changes. (The singing itself needs her
        // voicebank and Python, so is not tried here.)
        {
            Song song;
            Instrument in;
            check(setPreset(in, "singer", "chiaki"), "there is a singer");
            check(!setPreset(in, "singer", "nobody"), "and only the ones there are");
            check(setPreset(in, "singer", "nexgen") && setPreset(in, "singer", "chiaki"), "and our own voice is one");
            song.instruments.push_back(in);
            Track t;
            t.name = "v";
            Note n;
            n.lyric = "light";
            t.notes.push_back(n);
            song.tracks.push_back(t);
            const nx::u64 before = singerKey(song, song.tracks[0]);
            song.tracks[0].notes[0].lyric = "night";
            check(before != singerKey(song, song.tracks[0]), "a new word is sung again");
            std::vector<float> line;
            song.tracks[0].notes.clear();
            check(sing(song, song.tracks[0], line) && !line.empty(), "no notes, a silent line and no Python");
            // Her line comes back through a WAV the loop's length: every sample of it, or the loop's join clicks.
            const std::string path = "selftest-length.wav";
            std::vector<float> ramp(2000, 0.25f);
            std::vector<short> back;
            std::string why;
            check(writeWhole(path, wavBytes(ramp)) && readAudio(path, back, why) && back.size() == 1000 && back.back() != 0,
                "a WAV is read to its last sample");
            remove(path.c_str());
        }
        // The writing helpers: chords named and worked out, and parts that fit them.
        {
            Chord c;
            check(parseChord("F#m7", c) && c.root == 6 && c.tones.size() == 4 && chordName(c) == "F#m7", "a chord is read by its name");
            check(!parseChord("H", c) && !parseChord("Cx", c), "and only a chord is");
            check(chordOn({ 0, 0 }, 62) == std::vector<int>({ 62, 65, 69 }), "the chord on D in C major is D minor");
            const Mode am{ 9, 1 };
            std::vector<Chord> round;
            for (const char* name : { "Am", "F", "C", "G" }) { parseChord(name, c); round.push_back(c); }
            Song song;
            song.length = kBar * 4;
            Instrument in;
            setPreset(in, "synth", "pad");
            song.instruments.push_back(in);
            Track t;
            t.name = "chords";
            t.notes = writePart("chords", am, round, 4, 1);
            song.tracks.push_back(t);
            const Mode found = guessKey(song, -1);
            check(found.root == 9 && found.scale == 1, "the key is found from the chords: A minor, not C major");
            std::string names;
            for (const Chord& g : guessChords(song, am, -1)) names += chordName(g) + " ";
            check(names == "Am F C G ", "and the chords themselves");
            for (const char* part : kParts)
            {
                const std::vector<Note> notes = writePart(part, am, round, 8, 3);
                bool fits = !notes.empty();
                for (const Note& n : notes) fits = fits && inScale(am, static_cast<int>(n.key)) && n.start + n.length <= kBar * 8;
                check(fits, "a part keeps to the key and the length");
                const std::vector<Note> again = writePart(part, am, round, 8, 3);
                check(again.size() == notes.size() && again.back().key == notes.back().key, "the same seed, the same part");
            }
            const std::vector<Note> tune = writePart("melody", am, round, 4, 5);
            std::vector<u32> first, second;
            for (const Note& n : tune)
            {
                if (n.start / kBar == 0) first.push_back(n.length);
                if (n.start / kBar == 2) second.push_back(n.length);
            }
            check(first == second, "a tune's rhythm comes round again");
        }
        // The booth gives the note: the pitch asked for, for as long as asked.
        {
            const std::vector<float> tone = toneSound(57, 1.0f);
            std::vector<short> heard;
            for (float v : tone) heard.push_back(static_cast<short>(v * 32767));
            check(tone.size() == kRate && std::fabs(pitchAt(heard, kRate / 4) - 220.0f) < 2, "the note given is the note asked for");
        }
        // A flat, quiet take played tuned: on the note asked for and brought up, the same length.
        {
            Exercise e;
            e.notes.push_back({ 0.5f, 2.0f, 57, "ah", "AA" });
            std::vector<short> flat(kRate * 3, 0);
            for (size_t i = kRate / 2; i < kRate * 5 / 2; i++)
                for (int h = 1; h <= 3; h++)
                    flat[i] = static_cast<short>(flat[i] + 1500.0 / h * std::sin(2 * 3.141592653589793 * 196.0 * h * i / kRate));
            const std::vector<short> tuned = tuneTake(e, flat);
            int top = 0;
            for (short s : tuned) top = std::max(top, std::abs(static_cast<int>(s)));
            check(tuned.size() == flat.size() && std::fabs(pitchAt(tuned, kRate * 3 / 2) - 220.0f) < 3, "a flat take is played on the note");
            check(top > 26000, "a quiet take is played louder");
        }
        // Flown as it plays: asked for at the pace of playing, it keeps up, goes round the loop, and a knob turned is soon
        // heard.
        {
            Song song;
            song.length = kBar;
            Instrument in;
            setPreset(in, "swarm", "murmuration");
            song.instruments.push_back(in);
            Track t;
            t.name = "t";
            Note n;
            n.length = kBar;
            n.key = 57;
            t.notes.push_back(n);
            song.tracks.push_back(t);
            const u32 loop = static_cast<u32>(framesAt(song, song.length) + 0.5);
            constexpr u32 kAsk = 480;
            FlockStream stream;
            stream.follow(song);
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            if (stream.failed()) printf("no graphics card: flocks are not streamed here\n");
            else
            {
                u32 position = loop - kRate / 2;
                stream.aim(position);
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                auto when = std::chrono::steady_clock::now();
                float loud = 0;
                u32 played = 0, turned = 0, heard = 0;
                bool all = true;
                while (played < kRate * 2 && !heard)
                {
                    float out[kAsk * 2] = {};
                    all = stream.take(0, position, kAsk, loop, out, 1, 1) && all;
                    float apart = 0;
                    for (u32 i = 0; i < kAsk; i++)
                    {
                        loud = std::max(loud, fabsf(out[i * 2]));
                        apart = std::max(apart, fabsf(out[i * 2] - out[i * 2 + 1]));
                    }
                    position = (position + kAsk) % loop;
                    played += kAsk;
                    // After a second, round the loop's end, the flock drawn to the middle: left and right become one.
                    if (!turned && played >= kRate)
                    {
                        for (Param& p : song.instruments[0].knobs)
                            if (p.name == "spread") p.value = 0;
                        stream.follow(song);
                        turned = played;
                    }
                    else if (turned && apart < 1e-6f) heard = played - turned;
                    when += std::chrono::microseconds(1000000ull * kAsk / kRate);
                    std::this_thread::sleep_until(when);
                }
                printf("streamed flock: %u frames missed, a knob heard after %u ms\n", stream.missed(), heard * 1000 / kRate);
                check(all && loud > 0.05f && stream.missed() < kRate / 10, "the flock keeps up with the playing");
                check(heard && heard < kRate / 5, "a knob turned is heard within a fifth of a second");

                // A finger on it: all drawn to the right is heard on the right, and let go they go back.
                auto listen = [&](u32 frames) {
                    double left = 1e-12, right = 1e-12;
                    for (u32 done = 0; done < frames; done += kAsk)
                    {
                        float out[kAsk * 2] = {};
                        stream.take(0, position, kAsk, loop, out, 1, 1);
                        for (u32 i = 0; i < kAsk && done >= frames / 2; i++) { left += out[i * 2] * out[i * 2]; right += out[i * 2 + 1] * out[i * 2 + 1]; }
                        position = (position + kAsk) % loop;
                        when += std::chrono::microseconds(1000000ull * kAsk / kRate);
                        std::this_thread::sleep_until(when);
                    }
                    return right / left;
                };
                when = std::chrono::steady_clock::now();
                Finger finger;
                finger.place = 1;
                finger.pitch = 10;
                finger.wide = 3;
                finger.tall = 8;
                finger.push = 1;
                stream.touch(0, finger);
                const double drawn = listen(kRate);
                std::vector<Dot> voices;
                std::vector<float> notes;
                const bool seen = stream.look(0, position, loop, voices, notes);
                double place = 0;
                for (const Dot& d : voices) place += d.place / voices.size();
                stream.touch(0, Finger());
                const double after = listen(kRate * 2);
                check(drawn > 4 && seen && place > 0.6 && notes.size() == 1, "a finger draws the flock across the speakers");
                check(after > 0.6 && after < 1.6, "let go, it goes back");
            }
        }
        // The voice booth: every sound of English is asked for in the first pass, takes are judged, and kept.
        {
            const std::vector<Exercise> all = exercises(1);
            std::string sounds = " ";
            float seconds = 0;
            for (const Exercise& e : all)
            {
                for (const SungNote& n : e.notes) seconds += n.length;
                if (e.id.compare(0, 5, "line-") == 0 && e.id.back() == '0')
                    for (const SungNote& n : e.notes) sounds += n.phones + " ";
            }
            std::string missing, strange;
            for (u32 i = 0; i < kPhoneCount; i++)
                if (sounds.find(std::string(" ") + kPhones[i] + " ") == std::string::npos) missing += std::string(" ") + kPhones[i];
            for (size_t at = 1; at < sounds.size();)
            {
                const size_t end = sounds.find(' ', at);
                const std::string one = sounds.substr(at, end - at);
                bool known = false;
                for (u32 i = 0; i < kPhoneCount; i++) known = known || one == kPhones[i];
                if (!known) strange += " " + one;
                at = end + 1;
            }
            printf("booth: %zu things to sing, %.0f minutes of notes; sounds missing:%s\n", all.size(), seconds / 60, missing.empty() ? " none" : missing.c_str());
            check(missing.empty() && strange.empty(), "the lines have every sound of English, and no other");
            check(seconds > 25 * 60, "there is half an hour to sing");

            const Exercise& e = all.front();
            auto sing = [&](float key, float loud, float hiss) {
                std::vector<short> take(static_cast<size_t>(e.length() * kRate));
                u32 seed = 1;
                for (size_t i = 0; i < take.size(); i++)
                {
                    const float t = static_cast<float>(i) / kRate;
                    seed = seed * 1664525u + 1013904223u;
                    float v = hiss * (static_cast<float>(seed >> 16) / 32768 - 1);
                    for (const SungNote& n : e.notes)
                        if (t >= n.start && t < n.start + n.length) v += loud * sinf(6.2831853f * 440 * powf(2, (key - 69) / 12) * t);
                    take[i] = static_cast<short>(std::max(-1.0f, std::min(1.0f, v)) * 32767);
                }
                return take;
            };
            const float key = e.notes[0].key;
            const TakeReport good = lookAtTake(e, sing(key, 0.3f, 0.001f));
            check(good.good && good.off < 0.2f && std::fabs(good.late) < 0.2f, "a clean take in tune is good");
            check(lookAtTake(e, sing(key + 12, 0.3f, 0.001f)).good, "an octave away is still the note");
            check(!lookAtTake(e, sing(key + 4, 0.3f, 0.001f)).good, "off the note is said");
            check(!lookAtTake(e, sing(key, 2.0f, 0.001f)).good, "clipping is said");
            check(!lookAtTake(e, sing(key, 0.3f, 0.06f)).good, "a noisy room is said");
            check(!lookAtTake(e, sing(key, 0.0f, 0.0f)).good, "silence is said");

            _putenv_s("NEXGEN_STUDIO_VOICES", "selftest_voices");
            VoiceSet voice;
            std::string why;
            check(!makeVoice(voice, "Test", 1, false, why), "no voice without agreement");
            remove("selftest_voices\\Test\\voice.json");
            const std::vector<short> take = sing(key, 0.3f, 0.001f);
            check(makeVoice(voice, "Test", 1, true, why) && saveTake(voice, e, take, good, why), "a take is kept");
            std::vector<short> back;
            check(keptTake(voice, e) > 2 && readTake(voice, e, back) && back.size() + 1 >= take.size() && std::equal(back.begin(), back.end(), take.begin()) && voiceNames().size() == 1, "and found again, as it was");
            const std::string at = "selftest_voices\\Test\\takes\\" + e.id;
            remove((at + ".wav").c_str());
            remove((at + ".json").c_str());
            remove("selftest_voices\\Test\\voice.json");
            _putenv_s("NEXGEN_STUDIO_VOICES", "");
        }
        printf(failures ? "%d checks failed\n" : "all checks passed\n", failures);
        return failures ? 1 : 0;
    }
}
