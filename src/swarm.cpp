#include "swarm.h"
#include "singer.h"

#include "gpusynth.h"

#include <math.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace studio
{
    const char* const kSwarms[] = { "murmuration", "drift", "locked", "storm", "vowels", "lead" };
    const u32 kSwarmCount = sizeof(kSwarms) / sizeof(kSwarms[0]);
    const SwarmKnob kSwarmKnobs[] = {
        { "pull", "how hard the voices make for the note: low swoops slowly from chord to chord" },
        { "wander", "how far each strays: a tone or a cloud" },
        { "flock", "how much neighbours steer alike: shared swells and vibrato" },
        { "sync", "how much neighbours draw their waves into step: airy to focused" },
        { "spread", "how wide across the speakers" },
    };
    const u32 kSwarmKnobCount = sizeof(kSwarmKnobs) / sizeof(kSwarmKnobs[0]);

    namespace
    {
        struct Kind
        {
            const char* name;
            float knobs[5];
            float tilt;         // harmonics fall as 1 / h^tilt
            bool sung;          // shaped by a mouth's resonances
            float fall = 0.45f; // seconds a voice takes to quieten: short, and one note is clear of the next
            float level = 1;    // turned down where voices in step on one note would add up far louder than a mist of them
        };
        const Kind kKinds[] = {
            { "murmuration", { 0.5f, 0.3f, 0.5f, 0.3f, 0.7f }, 1.1f, false },
            { "drift",       { 0.1f, 0.35f, 0.7f, 0.2f, 0.9f }, 1.2f, false },
            { "locked",      { 0.75f, 0.06f, 0.3f, 0.95f, 0.5f }, 1.0f, false },
            { "storm",       { 0.35f, 0.9f, 0.8f, 0.1f, 1.0f }, 0.8f, false },
            { "vowels",      { 0.55f, 0.18f, 0.5f, 0.5f, 0.6f }, 0.7f, true },
            // For tunes: quick to the note, held close to it, the fundamental well ahead of its harmonics.
            { "lead",        { 0.93f, 0.02f, 0.15f, 0.85f, 0.35f }, 1.8f, false, 0.08f, 0.06f },
        };

        constexpr u32 kVoices = 4096;
        constexpr u32 kHop = 512;           // frames between the flock's steps
        constexpr u32 kHarmonics = 32;
        constexpr float kTwoPi = 6.28318530718f;

        u32 mixed(u32 v)
        {
            v ^= v >> 16;
            v *= 0x7feb352du;
            v ^= v >> 15;
            v *= 0x846ca68bu;
            return v ^ (v >> 16);
        }
        float chance(u32 v) { return (mixed(v) >> 8) / 16777216.0f; }

        struct Voice
        {
            float x = 0, v = 0;         // octaves above 1 Hz, and octaves a second
            float phase = 0, loud = 0, stray = 0, kick = 0, wave = 0;
            float lane = 0;             // which note of a chord is its own, 0 the lowest to 1
            float harmonic = 1, weight = 0;
            float side = 0;
            float off = 0, sway = 0;    // pushed out of its place across the speakers by a finger, and how fast
        };

        // The notes a flock is pulled by, lowest first.
        struct Heard { float octave, velocity; };

        void heardAt(const Track& t, double unit, std::vector<Heard>& out)
        {
            out.clear();
            for (const Note& n : t.notes)
            {
                if (n.start > unit) break;
                if (unit < n.start + n.length) out.push_back({ std::log2(440.0f) + (n.key - 69) / 12.0f, n.velocity });
            }
            std::sort(out.begin(), out.end(), [](const Heard& a, const Heard& b) { return a.octave < b.octave; });
        }

        nx::u64 keyOf(const Song& song, const Track& t, const Instrument& in)
        {
            nx::u64 h = 1469598103934665603ull;
            auto add = [&](const void* data, size_t size) {
                const u8* p = static_cast<const u8*>(data);
                for (size_t i = 0; i < size; i++) h = (h ^ p[i]) * 1099511628211ull;
            };
            add(in.preset.data(), in.preset.size());
            for (const Param& p : in.knobs) { add(p.name.data(), p.name.size()); add(&p.value, 4); }
            for (const Lane& l : t.lanes)
            {
                add(l.knob.data(), l.knob.size());
                for (const Key& k : l.keys) add(&k, sizeof(k));
            }
            for (const Touch& touch : t.touches) add(&touch, sizeof(touch));
            for (const Tempo& tempo : song.tempo) add(&tempo, sizeof(tempo));
            add(&song.length, 4);
            for (const Note& n : t.notes) { add(&n.start, 4); add(&n.length, 4); add(&n.key, 4); add(&n.velocity, 4); }
            return h;
        }

        const Kind& kindOf(const std::string& preset)
        {
            for (const Kind& k : kKinds)
                if (preset == k.name) return k;
            return kKinds[0];
        }

        // Where a track's knobs are at a point of the song.
        void knobsAt(const Instrument& in, const std::vector<Lane>& lanes, double unit, float* knob)
        {
            const Kind& kind = kindOf(in.preset);
            for (u32 k = 0; k < kSwarmKnobCount; k++)
            {
                knob[k] = kind.knobs[k];
                for (const Param& p : in.knobs)
                    if (p.name == kSwarmKnobs[k].name) knob[k] = p.value;
                if (const Lane* lane = findLane(lanes, kSwarmKnobs[k].name)) knob[k] = std::max(0.0f, std::min(1.0f, laneValue(*lane, unit, knob[k])));
            }
        }

        // The voices, flown a step of kHop frames at a time.
        class Flock
        {
        public:
            Flock(u32 seed, const Kind& as) : m_seed(seed), m_voices(kVoices), m_cos(kBins), m_sin(kBins), m_speed(kBins), m_count(kBins)
            {
                for (u32 i = 0; i < kVoices; i++)
                {
                    Voice& v = m_voices[i];
                    const u32 id = seed + i * 7919u;
                    v.lane = chance(id);
                    // More voices low in the series than high.
                    v.harmonic = 1 + std::floor(std::pow(chance(id + 1), 2.0f) * kHarmonics);
                    v.phase = chance(id + 2) * kTwoPi;
                    v.side = chance(id + 3) * 2 - 1;
                    v.x = std::log2(110.0f) + chance(id + 4) * 5;
                    v.wave = kTwoPi * std::exp2(v.x) / kRate;
                }
                become(as);
            }

            // Another preset: the same voices, weighed and shaped its way.
            void become(const Kind& as)
            {
                if (m_kind == &as) return;
                m_kind = &as;
                float power = 0;
                for (Voice& v : m_voices)
                {
                    v.weight = 1.0f / std::pow(v.harmonic, as.tilt - 0.5f);
                    power += v.weight * v.weight;
                }
                m_level = 0.28f * as.level / std::sqrt(power / 2);
            }

            // One step, at the at'th hop of the song. grains, if given, takes what each voice sounds over it.
            void step(const float* knob, const std::vector<Heard>& heard, u32 at, Grain* grains, const Finger* finger = nullptr)
            {
                const float dt = static_cast<float>(kHop) / kRate;
                const float pull = 2.5f * std::pow(24.0f, knob[0]), wander = knob[1], together = knob[2], sync = knob[3] * knob[3], spread = knob[4];
                auto binOf = [](float x) { return std::max(0, std::min(kBins - 1, static_cast<int>(x * 48))); };

                std::fill(m_cos.begin(), m_cos.end(), 0.0f);
                std::fill(m_sin.begin(), m_sin.end(), 0.0f);
                std::fill(m_speed.begin(), m_speed.end(), 0.0f);
                std::fill(m_count.begin(), m_count.end(), 0u);
                for (const Voice& v : m_voices)
                {
                    const int b = binOf(v.x);
                    m_cos[b] += std::cos(v.phase);
                    m_sin[b] += std::sin(v.phase);
                    m_speed[b] += v.v;
                    m_count[b]++;
                }

                const float rise = 1 - std::exp(-dt / 0.06f), fall = 1 - std::exp(-dt / m_kind->fall), forget = std::exp(-dt * 1.5f);
                for (u32 i = 0; i < kVoices; i++)
                {
                    Voice& v = m_voices[i];
                    const int b = binOf(v.x);
                    // The same on every lap, so that the lap kept ends much as it began.
                    const float noise = chance(m_seed + i * 131u + at * 104729u) * 2 - 1;
                    v.stray = v.stray * forget + noise * std::sqrt(dt) * wander * 0.22f;
                    float target = v.x, loud = 0;
                    if (!heard.empty())
                    {
                        const Heard& n = heard[std::min(heard.size() - 1, static_cast<size_t>(v.lane * heard.size()))];
                        target = n.octave + std::log2(v.harmonic) + v.stray;
                        loud = v.weight * n.velocity;
                        const float hz = std::exp2(v.x);
                        if (m_kind->sung)
                        {
                            auto bump = [&](float where, float wide) { return std::exp(-(hz - where) * (hz - where) / (wide * wide)); };
                            loud *= 0.1f + 2.2f * bump(700, 250) + 1.6f * bump(1150, 230) + 0.9f * bump(2800, 450);
                        }
                        if (hz > 14000) loud = 0;
                    }
                    const float neighbours = m_speed[b] / std::max(1u, m_count[b]);
                    const float force = (heard.empty() ? 0.0f : pull * pull * (target - v.x)) - 1.1f * pull * v.v * (1 - together * 0.5f)
                        + together * pull * 1.6f * (neighbours - v.v);
                    v.v += force * dt;
                    if (heard.empty()) v.v += noise * wander * 2 * dt;
                    float under = 0;     // how much the finger has hold of it
                    if (finger && finger->push != 0)
                    {
                        const float across = v.side * spread + v.off - finger->place, up = v.x - finger->pitch;
                        const float far = across * across / (finger->wide * finger->wide) + up * up / (finger->tall * finger->tall);
                        if (far < 6)
                        {
                            const float near = std::exp(-far * 0.7f);
                            under = near;
                            if (finger->push > 0)
                            {
                                // Drawn in harder than its note holds it, and slowed, so that it settles there.
                                v.v -= (up * 900 + v.v * 20) * near * dt;
                                v.sway -= (across * 250 + v.sway * 12) * near * dt;
                            }
                            else
                            {
                                v.v += (up > 0 || (up == 0 && v.side > 0) ? 220.0f : -220.0f) * near * dt;
                                v.sway += (across > 0 ? 60.0f : -60.0f) * near * dt;
                            }
                        }
                    }
                    // And back to its own place when let go.
                    v.sway -= (v.off * 60 + v.sway * 7) * dt;
                    v.off = std::max(-2.0f, std::min(2.0f, v.off + v.sway * dt));
                    v.x = std::max(4.0f, std::min(13.8f, v.x + v.v * dt));
                    const float before = v.loud;
                    v.loud += (loud - v.loud) * (loud > v.loud ? rise : fall);

                    // Where the pitch was is where it was left.
                    const float w1 = kTwoPi * std::exp2(v.x) / kRate, w0 = v.wave + v.kick;
                    v.wave = w1;
                    // Drawn into step with the neighbourhood: a nudge to the pitch that brings the wave round to theirs.
                    const float inStep = std::sqrt(m_cos[b] * m_cos[b] + m_sin[b] * m_sin[b]) / std::max(1u, m_count[b]);
                    const float towards = std::atan2(m_sin[b], m_cos[b]);
                    // Not under a finger: thousands drawn to one pitch and into step would be one wave many times as loud.
                    v.kick = sync * (1 - std::min(1.0f, under * 2)) * 60.0f * inStep * std::sin(towards - v.phase) / kRate;
                    const float end = w1 + v.kick;

                    const float pan = std::max(0.0f, std::min(1.0f, 0.5f + (v.side * spread + v.off) * 0.5f));
                    const float left = std::sqrt(1 - pan), right = std::sqrt(pan);
                    if (grains) grains[i] = { v.phase, w0, end, before * m_level, v.loud * m_level, left, right, 0 };
                    v.phase = std::fmod(v.phase + (w0 + end) * 0.5f * kHop, kTwoPi);
                }
            }

            void look(float spread, std::vector<Dot>& into) const
            {
                into.resize(m_voices.size());
                for (size_t i = 0; i < m_voices.size(); i++)
                {
                    const Voice& v = m_voices[i];
                    into[i] = { std::max(-1.0f, std::min(1.0f, v.side * spread + v.off)), v.x, std::min(1.0f, v.loud / v.weight), v.weight };
                }
            }

        private:
            // Neighbourhoods by pitch: a 48th of an octave each.
            static constexpr int kBins = 48 * 14;
            u32 m_seed;
            const Kind* m_kind = nullptr;
            float m_level = 0;
            std::vector<Voice> m_voices;
            std::vector<float> m_cos, m_sin, m_speed;
            std::vector<u32> m_count;
        };

        u32 seedOf(size_t track) { return static_cast<u32>(track + 1) * 2654435761u; }

        std::vector<float> fly(const Song& song, const Track& t, const Instrument& in, u32 seed)
        {
            const u32 loop = static_cast<u32>(std::max(1.0, std::floor(framesAt(song, song.length) + 0.5)));
            const u32 lap = (loop + kHop - 1) / kHop;
            const u32 over = std::min(lap, kRate / 8 / kHop);      // past the lap, for folding into its start

            Flock flock(seed, kindOf(in.preset));
            std::vector<Heard> heard;
            std::vector<Grain> grains;
            std::vector<float> line((static_cast<size_t>(lap + over) * kHop) * 2, 0.0f);
            u32 first = 0;
            auto flush = [&](u32 upTo) {
                const u32 blocks = static_cast<u32>(grains.size() / kVoices);
                if (!blocks) return;
                float* into = line.data() + static_cast<size_t>(first) * kHop * 2;
                if (!sumGrains(grains, kVoices, blocks, kHop, into, true)) sumGrains(grains, kVoices, blocks, kHop, into, false);
                grains.clear();
                first = upTo;
            };

            // A few seconds from before the loop's start to get the flock flying, then the lap that is kept.
            const u32 warm = std::min(lap, kRate * 4 / kHop);
            const u32 total = warm + lap + over;
            for (u32 step = 0; step < total; step++)
            {
                const u32 at = (step + lap - warm) % lap;           // where in the song
                const double unit = unitsAt(song, static_cast<double>(at) * kHop);
                heardAt(t, unit, heard);
                float knob[5];
                knobsAt(in, t.lanes, unit, knob);

                const bool keep = step >= warm;
                const size_t from = grains.size();
                if (keep) grains.resize(from + kVoices);
                const Finger finger = fingerAt(t.touches, unit);
                flock.step(knob, heard, at, keep ? grains.data() + from : nullptr, &finger);
                if (keep && grains.size() >= static_cast<size_t>(kVoices) * 64) flush(step - warm + 1);
            }
            flush(lap + over);

            // What follows the loop's end faded into its start: it comes round without a step.
            const u32 fold = std::min(over * kHop, loop);
            const size_t available = line.size() / 2;
            for (u32 i = 0; i < fold && loop + i < available; i++)
            {
                const float a = static_cast<float>(i) / fold;
                for (int c = 0; c < 2; c++) line[i * 2 + c] = line[i * 2 + c] * a + line[(static_cast<size_t>(loop) + i) * 2 + c] * (1 - a);
            }
            line.resize(static_cast<size_t>(loop) * 2);
            return line;
        }
    }

    Finger fingerAt(const std::vector<Touch>& touches, double units)
    {
        Finger f;
        const auto next = std::upper_bound(touches.begin(), touches.end(), units, [](double u, const Touch& t) { return u < t.at; });
        if (next == touches.begin()) return f;
        const Touch& from = *(next - 1);
        if (from.push == 0) return f;
        f = { from.place, from.pitch, from.wide, from.tall, from.push };
        if (next != touches.end() && next->push * from.push > 0 && next->at > from.at)
        {
            const float a = static_cast<float>((units - from.at) / (next->at - from.at));
            f.place += (next->place - from.place) * a;
            f.pitch += (next->pitch - from.pitch) * a;
            f.wide += (next->wide - from.wide) * a;
            f.tall += (next->tall - from.tall) * a;
        }
        return f;
    }

    void writeTouch(std::vector<Touch>& touches, u32 after, const Touch& point)
    {
        const u32 from = after < point.at ? after + 1 : point.at;
        const auto first = std::lower_bound(touches.begin(), touches.end(), from, [](const Touch& t, u32 u) { return t.at < u; });
        const auto last = std::upper_bound(first, touches.end(), point.at, [](u32 u, const Touch& t) { return u < t.at; });
        const auto at = touches.erase(first, last);
        if (touches.size() < 20000) touches.insert(at, point);
    }

    bool setSwarm(Instrument& in, const std::string& preset)
    {
        for (const Kind& k : kKinds)
        {
            if (preset != k.name) continue;
            in.kind = "swarm";
            in.preset = preset;
            in.samples.clear();
            in.knobs.clear();
            for (u32 i = 0; i < kSwarmKnobCount; i++) in.knobs.push_back({ kSwarmKnobs[i].name, k.knobs[i] });
            return true;
        }
        return false;
    }

    void bakeSwarms(Song& song)
    {
        for (size_t i = 0; i < song.tracks.size(); i++)
        {
            Track& t = song.tracks[i];
            // A singer's line is kept the same way, and played back the same way.
            if (t.instrument < song.instruments.size() && song.instruments[t.instrument].kind == "singer")
            {
                const nx::u64 key = singerKey(song, t);
                if (t.baked && t.bakedKey == key) continue;
                auto line = std::make_shared<std::vector<float>>();
                const bool sung = sing(song, t, *line);
                if (!sung) line->clear();
                t.baked = std::move(line);
                t.bakedKey = sung ? key : 0;      // tried again next time
                continue;
            }
            if (t.instrument >= song.instruments.size() || song.instruments[t.instrument].kind != "swarm")
            {
                t.baked.reset();
                t.bakedKey = 0;
                continue;
            }
            const Instrument& in = song.instruments[t.instrument];
            const nx::u64 key = keyOf(song, t, in);
            if (t.baked && t.bakedKey == key) continue;
            t.baked = std::make_shared<std::vector<float>>(t.notes.empty() ? std::vector<float>() : fly(song, t, in, seedOf(i)));
            t.bakedKey = key;
        }
    }
    // What the flying thread needs of the song, its own copy.
    struct FlockStream::Impl
    {
        struct Plan
        {
            Song song;                  // tempo, length and, of each flock's track, its notes, lanes and instrument
            std::vector<bool> flock;
        };
        struct Made
        {
            u32 start = 0;
            bool full = false;
            float frames[kBlock * 2];
            std::vector<Dot> voices;    // at its end
            std::vector<float> notes;
        };
        static constexpr u32 kKept = 8;
        struct Line
        {
            Made made[kKept];           // under lock
            u32 next = 0;
            // The flying thread's own.
            std::unique_ptr<Flock> flock;
            u32 cursor = 0;
            std::vector<Dot> voices;    // on their way into a Made
        };

        std::mutex lock;
        std::condition_variable wake;
        std::shared_ptr<const Plan> plan;
        std::vector<std::unique_ptr<Line>> lines;   // by track; none for a track that is no flock
        std::atomic<u32> wanted{ 0 };               // the next frame of the song the playing will ask for
        std::atomic<u32> missed{ 0 };
        std::atomic<double> holdAt{ -1 };
        std::vector<Finger> fingers;                // by track, under lock
        std::atomic<bool> quit{ false }, dead{ false };
        std::thread thread;

        void fly()
        {
            std::vector<Grain> grains(static_cast<size_t>(kVoices) * (kBlock / kHop));
            std::vector<Heard> heard;
            float out[kBlock * 2];
            while (!quit)
            {
                std::shared_ptr<const Plan> now;
                {
                    std::lock_guard<std::mutex> held(lock);
                    now = plan;
                }
                bool made = false;
                if (now)
                {
                    const Song& song = now->song;
                    const u32 loop = static_cast<u32>(std::max(1.0, std::floor(framesAt(song, song.length) + 0.5)));
                    for (size_t i = 0; i < now->flock.size() && !quit; i++)
                    {
                        Line* line = nullptr;
                        {
                            std::lock_guard<std::mutex> held(lock);
                            if (lines.size() < now->flock.size()) lines.resize(now->flock.size());
                            if (!now->flock[i]) { lines[i].reset(); continue; }
                            if (!lines[i]) lines[i] = std::make_unique<Line>();
                            line = lines[i].get();     // only this thread takes a line away
                        }
                        const Track& t = song.tracks[i];
                        const Instrument& in = song.instruments[t.instrument];

                        const u32 want = wanted.load() % loop;
                        u32 ahead = (line->cursor % loop + loop - want) % loop;
                        const bool fresh = !line->flock;
                        if (fresh || ahead > kLead + kBlock)
                        {
                            // The playing is somewhere else: on from there, the flock as it is.
                            std::lock_guard<std::mutex> held(lock);
                            for (Made& m : line->made) m.full = false;
                            line->cursor = want;
                            ahead = 0;
                        }
                        if (ahead >= kLead) continue;

                        float knob[5];
                        const double still = holdAt.load();
                        auto at = [&](u32 frame) {
                            const double unit = unitsAt(song, still < 0 ? frame : still);
                            heardAt(t, unit, heard);
                            knobsAt(in, t.lanes, unit, knob);
                            return unit;
                        };
                        if (fresh)
                        {
                            // A second of flying before it is first heard.
                            line->flock = std::make_unique<Flock>(seedOf(i), kindOf(in.preset));
                            at(line->cursor);
                            for (u32 step = 0; step < kRate / kHop; step++) line->flock->step(knob, heard, step, nullptr);
                        }
                        line->flock->become(kindOf(in.preset));
                        Finger finger;
                        {
                            std::lock_guard<std::mutex> held(lock);
                            if (i < fingers.size()) finger = fingers[i];
                        }
                        for (u32 h = 0; h < kBlock / kHop; h++)
                        {
                            const u32 frame = (line->cursor + h * kHop) % loop;
                            const double unit = at(frame);
                            // A finger on it now; failing that, the one it was recorded with.
                            const Finger touched = finger.push != 0 ? finger : fingerAt(t.touches, unit);
                            line->flock->step(knob, heard, frame / kHop, grains.data() + static_cast<size_t>(h) * kVoices, &touched);
                        }
                        line->flock->look(knob[4], line->voices);
                        memset(out, 0, sizeof(out));
                        if (!sumGrains(grains, kVoices, kBlock / kHop, kHop, out, true, true))
                        {
                            std::lock_guard<std::mutex> held(lock);
                            lines.clear();
                            dead = true;
                            return;
                        }
                        {
                            std::lock_guard<std::mutex> held(lock);
                            Made& m = line->made[line->next++ % kKept];
                            m.start = line->cursor;
                            m.full = true;
                            memcpy(m.frames, out, sizeof(out));
                            m.voices = line->voices;
                            m.notes.clear();
                            for (const Heard& n : heard) m.notes.push_back(n.octave);
                        }
                        line->cursor = (line->cursor + kBlock) % loop;
                        made = true;
                    }
                }
                if (!made)
                {
                    std::unique_lock<std::mutex> held(lock);
                    wake.wait_for(held, std::chrono::milliseconds(4));
                }
            }
        }
    };

    FlockStream::FlockStream() : m_impl(std::make_unique<Impl>()) {}

    FlockStream::~FlockStream()
    {
        m_impl->quit = true;
        m_impl->wake.notify_all();
        if (m_impl->thread.joinable()) m_impl->thread.join();
    }

    void FlockStream::follow(const Song& song)
    {
        auto plan = std::make_shared<Impl::Plan>();
        plan->song.tempo = song.tempo;
        plan->song.length = song.length;
        bool any = false;
        for (const Track& t : song.tracks)
        {
            Track own;
            const bool flock = t.instrument < song.instruments.size() && song.instruments[t.instrument].kind == "swarm";
            if (flock)
            {
                const Instrument& in = song.instruments[t.instrument];
                Instrument copy;
                copy.kind = in.kind;
                copy.preset = in.preset;
                copy.knobs = in.knobs;
                own.instrument = static_cast<u16>(plan->song.instruments.size());
                plan->song.instruments.push_back(std::move(copy));
                own.lanes = t.lanes;
                own.notes = t.notes;
                own.touches = t.touches;
                any = true;
            }
            plan->song.tracks.push_back(std::move(own));
            plan->flock.push_back(flock);
        }
        {
            std::lock_guard<std::mutex> held(m_impl->lock);
            m_impl->plan = std::move(plan);
        }
        if (any && !m_impl->thread.joinable())
        {
            Impl* impl = m_impl.get();
            impl->thread = std::thread([impl] { impl->fly(); });
        }
    }

    void FlockStream::aim(u32 position) { m_impl->wanted = position; }

    bool FlockStream::take(size_t track, u32 position, u32 count, u32 loop, float* stereo, float left, float right)
    {
        Impl& s = *m_impl;
        s.wanted = loop ? (position + count) % loop : 0;
        s.wake.notify_one();
        std::lock_guard<std::mutex> held(s.lock);
        if (track >= s.lines.size() || !s.lines[track]) return false;
        const Impl::Line& line = *s.lines[track];
        bool begun = false;
        for (const Impl::Made& m : line.made) begun = begun || m.full;
        if (!begun) return false;
        u32 done = 0;
        while (done < count)
        {
            const Impl::Made* from = nullptr;
            u32 offset = 0;
            for (const Impl::Made& m : line.made)
            {
                const u32 in = (position + done + loop - m.start % loop) % loop;
                if (m.full && in < kBlock) { from = &m; offset = in; break; }
            }
            if (!from) break;
            const u32 n = std::min(count - done, kBlock - offset);
            for (u32 i = 0; i < n; i++)
            {
                stereo[(done + i) * 2] += from->frames[(offset + i) * 2] * left;
                stereo[(done + i) * 2 + 1] += from->frames[(offset + i) * 2 + 1] * right;
            }
            done += n;
        }
        s.missed += count - done;
        return done > 0;      // none at all, just after a jump: the flight made beforehand stands in
    }

    void FlockStream::touch(size_t track, const Finger& finger)
    {
        std::lock_guard<std::mutex> held(m_impl->lock);
        if (track >= m_impl->fingers.size()) m_impl->fingers.resize(track + 1);
        m_impl->fingers[track] = finger;
    }

    void FlockStream::hold(double frame) { m_impl->holdAt = frame; }

    bool FlockStream::look(size_t track, u32 position, u32 loop, std::vector<Dot>& voices, std::vector<float>& notes) const
    {
        Impl& s = *m_impl;
        std::lock_guard<std::mutex> held(s.lock);
        if (track >= s.lines.size() || !s.lines[track] || !loop) return false;
        const Impl::Line& line = *s.lines[track];
        const Impl::Made* from = nullptr;
        for (const Impl::Made& m : line.made)
            if (m.full && (position + loop - m.start % loop) % loop < kBlock) from = &m;
        if (!from && line.next) from = &line.made[(line.next - 1) % Impl::kKept];
        if (!from || !from->full) return false;
        voices = from->voices;
        notes = from->notes;
        return true;
    }

    u32 FlockStream::missed() const { return m_impl->missed; }
    bool FlockStream::failed() const { return m_impl->dead; }
}
