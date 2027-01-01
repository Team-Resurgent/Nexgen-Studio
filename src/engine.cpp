#include "engine.h"

#include "singer.h"
#include "swarm.h"

#include "tools/cook/third_party.h"

#include <math.h>

#include <cmath>
#include <stdio.h>
#include <string.h>

#include <algorithm>

namespace studio
{
    const EffectKind kEffects[] = {
        { "filter", { { "mode", 0, 2, 0 }, { "cutoff", 30, 18000, 2000 }, { "resonance", 0.5f, 8, 0.8f }, { "sweepTo", 0, 18000, 0 }, { "sweepBars", 1, 32, 8 } } },
        { "drive", { { "amount", 0.5f, 10, 2.5f }, { "mix", 0, 1, 1 }, {}, {}, {} } },
        { "chorus", { { "mix", 0, 1, 0.5f }, { "depth", 0, 1, 0.5f }, { "rate", 0.05f, 3, 0.4f }, {}, {} } },
        { "flanger", { { "mix", 0, 1, 0.6f }, { "depth", 0, 1, 0.7f }, { "beats", 0.5f, 32, 8 }, { "feedback", 0, 0.9f, 0.5f }, {} } },
        { "delay", { { "mix", 0, 1, 0.3f }, { "beats", 0.125f, 2, 0.75f }, { "feedback", 0, 0.85f, 0.45f }, { "tone", 500, 12000, 4500 }, {} } },
        { "reverb", { { "mix", 0, 1, 0.25f }, { "size", 0, 1, 0.7f }, { "damping", 0, 1, 0.4f }, {}, {} } },
        { "eq", { { "low", -15, 15, 0 }, { "mid", -15, 15, 0 }, { "high", -15, 15, 0 }, {}, {} } },
        { "compressor", { { "threshold", -40, 0, -18 }, { "ratio", 1, 12, 4 }, { "makeup", 0, 18, 3 }, {}, {} } },
        { "pump", { { "depth", 0, 1, 0.6f }, { "beats", 0.25f, 4, 1 }, { "release", 0.1f, 1, 0.55f }, {}, {} } },
        { "phaser", { { "mix", 0, 1, 0.7f }, { "depth", 0, 1, 0.8f }, { "beats", 0.5f, 32, 4 }, { "feedback", 0, 0.9f, 0.4f }, {} } },
        { "crush", { { "bits", 2, 16, 8 }, { "hold", 1, 32, 4 }, { "mix", 0, 1, 1 }, {}, {} } },
        { "wobble", { { "low", 60, 2000, 180 }, { "high", 200, 12000, 3000 }, { "beats", 0.125f, 4, 0.5f }, { "resonance", 0.5f, 8, 3 }, { "mix", 0, 1, 1 } } },
    };
    const u32 kEffectCount = sizeof(kEffects) / sizeof(kEffects[0]);

    const EffectKind* effectKind(const std::string& type)
    {
        for (const EffectKind& k : kEffects)
            if (type == k.type) return &k;
        return nullptr;
    }

    Effect newEffect(const std::string& type)
    {
        Effect e;
        e.type = type;
        if (const EffectKind* k = effectKind(type))
            for (const auto& knob : k->knobs)
                if (knob.name) e.params.push_back({ knob.name, knob.start });
        return e;
    }

    namespace
    {
        constexpr double kPi = 3.14159265358979323846;
        constexpr u32 kBlock = 256;

        float knob(const Effect& e, const char* name)
        {
            const EffectKind* k = effectKind(e.type);
            for (const auto& n : k->knobs)
                if (n.name && strcmp(n.name, name) == 0)
                {
                    const float v = e.get(name, n.start);
                    return std::max(n.low, std::min(n.high, v));
                }
            return 0;
        }

        struct Line
        {
            std::vector<float> d;
            u32 at = 0;
            void size(u32 n) { if (d.size() != n) { d.assign(n, 0.0f); at = 0; } }
            void write(float v) { d[at] = v; if (++at >= d.size()) at = 0; }
            // So many frames ago, between samples.
            float read(double back) const
            {
                double p = static_cast<double>(at) - back;
                const double n = static_cast<double>(d.size());
                while (p < 0) p += n;
                const u32 i = static_cast<u32>(p);
                const float f = static_cast<float>(p - i);
                return d[i % d.size()] * (1 - f) + d[(i + 1) % d.size()] * f;
            }
        };

        struct Biquad
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
            float run(float x)
            {
                const double y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return static_cast<float>(y);
            }
            void set(double B0, double B1, double B2, double A0, double A1, double A2)
            {
                b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
            }
            // A shelf (low or high) or a bell, so many dB.
            void shape(int kind, double freq, double db)
            {
                const double A = pow(10.0, db / 40), w = 2 * kPi * freq / kRate, c = cos(w), al = sin(w) / 2 * sqrt(2.0), sa = 2 * sqrt(A) * al;
                if (kind == 0) set(A * ((A + 1) - (A - 1) * c + sa), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sa), (A + 1) + (A - 1) * c + sa, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sa);
                else if (kind == 2) set(A * ((A + 1) + (A - 1) * c + sa), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sa), (A + 1) - (A - 1) * c + sa, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sa);
                else set(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
            }
        };

        struct Unit
        {
            std::string type;
            Svf svf[2];
            Line line[2];
            Line comb[2][8], allpass[2][4];
            float store[2][8] = {};
            float tone[2] = {};
            Biquad eq[2][3];
            float level = 0;
            float stage[2][6] = {}, fed[2] = {}, held[2] = {};
            u32 count = 0;
        };

        // What the effects keep their time by: where the block is in the loop.
        struct Time
        {
            double frame, loop;     // frames: now, and the loop's length
            double beat;            // frames a beat now
            double unit;            // song units now
        };

        // A sweep's place, a whole number of times round the loop, so the loop's end meets its start.
        double turn(const Time& t, double seconds, u32 i)
        {
            const double cycles = std::max(1.0, std::floor(t.loop / (seconds * kRate) + 0.5));
            return cycles * fmod(t.frame + i, t.loop) / t.loop;
        }

        void run(Unit& u, const Effect& e, const Time& t, float* x, u32 frames, const float* duck)
        {
            const std::string& type = e.type;
            if (type == "filter")
            {
                const int mode = static_cast<int>(knob(e, "mode") + 0.5f);
                float cutoff = knob(e, "cutoff");
                const float to = knob(e, "sweepTo");
                if (to > 20)
                {
                    const double span = knob(e, "sweepBars") * kBar;
                    const float along = static_cast<float>(fmod(t.unit, span) / span);
                    cutoff = cutoff * powf(to / cutoff, along);
                }
                const float q = knob(e, "resonance");
                for (int s = 0; s < 2; s++)
                {
                    u.svf[s].set(cutoff, q);
                    for (u32 i = 0; i < frames; i++)
                    {
                        float low, band, high;
                        u.svf[s].run(x[i * 2 + s], low, band, high);
                        x[i * 2 + s] = mode == 0 ? low : mode == 1 ? high : band;
                    }
                }
            }
            else if (type == "drive")
            {
                const float amount = knob(e, "amount"), mix = knob(e, "mix"), back = 1 / tanhf(amount);
                for (u32 i = 0; i < frames * 2; i++) x[i] += (tanhf(amount * x[i] * 2) * back * 0.5f - x[i]) * mix;
            }
            else if (type == "chorus")
            {
                const float mix = knob(e, "mix"), depth = knob(e, "depth"), rate = knob(e, "rate");
                for (int s = 0; s < 2; s++)
                {
                    u.line[s].size(kRate / 10);
                    for (u32 i = 0; i < frames; i++)
                    {
                        const float in = x[i * 2 + s];
                        u.line[s].write(in);
                        const double a = sin(2 * kPi * (turn(t, 1 / rate, i) + s * 0.5)), b = sin(2 * kPi * (turn(t, 1.6 / rate, i) + 0.33 + s * 0.5));
                        const float wet = u.line[s].read((0.014 + 0.004 * depth * a) * kRate) + u.line[s].read((0.023 + 0.005 * depth * b) * kRate);
                        x[i * 2 + s] = (in + wet * mix * 0.7f) / (1 + mix * 0.6f);
                    }
                }
            }
            else if (type == "flanger")
            {
                const float mix = knob(e, "mix"), depth = knob(e, "depth"), feedback = knob(e, "feedback");
                const double seconds = knob(e, "beats") * t.beat / kRate;
                for (int s = 0; s < 2; s++)
                {
                    u.line[s].size(kRate / 20);
                    for (u32 i = 0; i < frames; i++)
                    {
                        const float in = x[i * 2 + s];
                        const double sweep = 0.5 - 0.5 * cos(2 * kPi * (turn(t, seconds, i) + s * 0.25));
                        const float wet = u.line[s].read((0.0006 + 0.0055 * depth * sweep) * kRate);
                        u.line[s].write(in + wet * feedback);
                        x[i * 2 + s] = (in + wet * mix) / (1 + mix * 0.5f);
                    }
                }
            }
            else if (type == "delay")
            {
                const float mix = knob(e, "mix"), feedback = knob(e, "feedback"), tone = 1 - expf(-2 * static_cast<float>(kPi) * knob(e, "tone") / kRate);
                const double back = std::min(knob(e, "beats") * t.beat, kRate * 4.0 - 2);
                for (int s = 0; s < 2; s++) u.line[s].size(kRate * 4);
                for (u32 i = 0; i < frames; i++)
                {
                    const float l = u.line[0].read(back - 1), r = u.line[1].read(back - 1);
                    // Ping-pong: what goes in on the left comes back on the right.
                    u.tone[0] += tone * ((x[i * 2] + x[i * 2 + 1]) * 0.5f + r * feedback - u.tone[0]);
                    u.tone[1] += tone * (l * feedback - u.tone[1]);
                    u.line[0].write(u.tone[0]);
                    u.line[1].write(u.tone[1]);
                    x[i * 2] += l * mix * 1.4f;
                    x[i * 2 + 1] += r * mix * 1.4f;
                }
            }
            else if (type == "reverb")
            {
                static const u32 kComb[8] = { 1214, 1293, 1390, 1476, 1548, 1623, 1695, 1760 };
                static const u32 kAll[4] = { 605, 480, 371, 245 };
                const float mix = knob(e, "mix"), feedback = 0.7f + 0.285f * knob(e, "size"), damp = knob(e, "damping") * 0.45f;
                for (int s = 0; s < 2; s++)
                {
                    for (int k = 0; k < 8; k++) u.comb[s][k].size(kComb[k] + s * 25);
                    for (int k = 0; k < 4; k++) u.allpass[s][k].size(kAll[k] + s * 25);
                }
                for (u32 i = 0; i < frames; i++)
                {
                    const float in = (x[i * 2] + x[i * 2 + 1]) * 0.015f;
                    for (int s = 0; s < 2; s++)
                    {
                        float out = 0;
                        for (int k = 0; k < 8; k++)
                        {
                            Line& c = u.comb[s][k];
                            const float y = c.d[c.at];
                            u.store[s][k] = y * (1 - damp) + u.store[s][k] * damp;
                            c.write(in + u.store[s][k] * feedback);
                            out += y;
                        }
                        for (int k = 0; k < 4; k++)
                        {
                            Line& a = u.allpass[s][k];
                            const float y = a.d[a.at];
                            a.write(out + y * 0.5f);
                            out = y - out;
                        }
                        x[i * 2 + s] += out * mix * 2.2f;
                    }
                }
            }
            else if (type == "eq")
            {
                const float db[3] = { knob(e, "low"), knob(e, "mid"), knob(e, "high") };
                static const double kFreq[3] = { 200, 1200, 5000 };
                for (int s = 0; s < 2; s++)
                    for (int k = 0; k < 3; k++)
                    {
                        u.eq[s][k].shape(k, kFreq[k], db[k]);
                        for (u32 i = 0; i < frames; i++) x[i * 2 + s] = u.eq[s][k].run(x[i * 2 + s]);
                    }
            }
            else if (type == "compressor")
            {
                const float threshold = knob(e, "threshold"), slope = 1 - 1 / knob(e, "ratio"), makeup = powf(10, knob(e, "makeup") / 20);
                for (u32 i = 0; i < frames; i++)
                {
                    const float now = std::max(fabsf(x[i * 2]), fabsf(x[i * 2 + 1]));
                    u.level += (now - u.level) * (now > u.level ? 0.02f : 0.0002f);
                    const float over = 20 * log10f(u.level + 1e-6f) - threshold;
                    const float g = makeup * (over > 0 ? powf(10, -over * slope / 20) : 1.0f);
                    x[i * 2] *= g;
                    x[i * 2 + 1] *= g;
                }
            }
            else if (type == "phaser")
            {
                const float mix = knob(e, "mix"), depth = knob(e, "depth"), feedback = knob(e, "feedback");
                const double seconds = knob(e, "beats") * t.beat / kRate;
                for (int s = 0; s < 2; s++)
                    for (u32 i = 0; i < frames; i++)
                    {
                        const float in = x[i * 2 + s];
                        const double sweep = 0.5 - 0.5 * cos(2 * kPi * (turn(t, seconds, i) + s * 0.25));
                        const float hz = 200.0f * powf(2.0f, static_cast<float>(sweep * depth * 4.5));
                        const float w = tanf(static_cast<float>(kPi) * hz / kRate), c = (w - 1) / (w + 1);
                        float v = in + u.fed[s] * feedback;
                        for (float& z : u.stage[s])
                        {
                            const float y = c * v + z;
                            z = v - c * y;
                            v = y;
                        }
                        u.fed[s] = v;
                        x[i * 2 + s] = (in + v * mix) / (1 + mix * 0.5f);
                    }
            }
            else if (type == "crush")
            {
                const float steps = powf(2.0f, knob(e, "bits") - 1), mix = knob(e, "mix");
                const u32 hold = static_cast<u32>(knob(e, "hold") + 0.5f);
                for (u32 i = 0; i < frames; i++)
                {
                    if (u.count++ % std::max(1u, hold) == 0)
                        for (int s = 0; s < 2; s++) u.held[s] = std::floor(x[i * 2 + s] * steps + 0.5f) / steps;
                    for (int s = 0; s < 2; s++) x[i * 2 + s] += (u.held[s] - x[i * 2 + s]) * mix;
                }
            }
            else if (type == "wobble")
            {
                const float low = knob(e, "low"), high = knob(e, "high"), mix = knob(e, "mix"), q = knob(e, "resonance");
                const double period = knob(e, "beats") * t.beat;
                for (u32 i = 0; i < frames; i++)
                {
                    if (i % 16 == 0)
                    {
                        const float open = 0.5f - 0.5f * static_cast<float>(cos(2 * kPi * fmod(t.frame + i, period) / period));
                        for (Svf& f : u.svf) f.set(low * powf(high / low, open), q);
                    }
                    for (int s = 0; s < 2; s++) x[i * 2 + s] += (u.svf[s].low(x[i * 2 + s]) - x[i * 2 + s]) * mix;
                }
            }
            else if (type == "pump")
            {
                const float depth = knob(e, "depth"), release = knob(e, "release");
                const double period = knob(e, "beats") * t.beat;
                for (u32 i = 0; i < frames; i++)
                {
                    float down;
                    if (duck)
                    {
                        down = duck[i];
                    }
                    else
                    {
                        // Back up over part of the beat; down again over its last moments, so it never jumps.
                        const float p = static_cast<float>(fmod(t.frame + i, period) / period);
                        down = std::max(1 - powf(std::min(1.0f, p / release), 0.7f), std::max(0.0f, std::min(1.0f, (p - 0.98f) / 0.02f)));
                    }
                    const float g = 1 - depth * down;
                    x[i * 2] *= g;
                    x[i * 2 + 1] *= g;
                }
            }
        }

        // The effect with its automated knobs where they are now.
        const Effect& turned(const Effect& e, double unit, Effect& scratch)
        {
            if (e.lanes.empty()) return e;
            scratch.type = e.type;
            scratch.source = e.source;
            scratch.params = e.params;
            for (const Lane& l : e.lanes) scratch.set(l.knob, laneValue(l, unit, scratch.get(l.knob.c_str(), 0)));
            return scratch;
        }

        struct Voice
        {
            Note note;              // its own, so the song can be changed as it sounds
            double age = 0;         // frames
            double length = 0;      // the note's
            double position = 0;    // into a sample
            bool backwards = false, done = false;
            u32 stopped = 0;    // the frame of the block it ended at
            u32 point = 0;
            float left = 0, right = 0;          // gains, gliding
            float lastLeft = 0, lastRight = 0;
            SynthVoice synth;
        };

        struct TrackState
        {
            std::vector<Voice> voices;
            std::vector<Unit> units;
            size_t next = 0;        // of its notes
            float memoryLeft = 0, memoryRight = 0;   // a module's channel keeps its gains from note to note
            float tailLeft = 0, tailRight = 0;
            float peak = 0;
            double ducked = 1e12;   // frames since it was last struck
        };

        // A module's note, or a sample played by a written one, into stereo. False when over.
        bool renderSample(Voice& v, const Instrument& in, TrackState& state, const Song& song, float trackPan, float* out, u32 frames)
        {
            const Note& n = v.note;
            const bool module = !n.curve.empty();
            const u32 which = module ? n.sample : in.map[std::max(0, std::min(127, static_cast<int>(n.key + 0.5f)))];
            if (which >= in.samples.size() || !in.samples[which].data) return false;
            const Sample& s = in.samples[which];
            const std::vector<short>& data = *s.data;
            const double length = static_cast<double>(data.size());
            const double end = s.loopLength ? s.loopStart + s.loopLength : length;
            float key = n.key, level = n.velocity * in.gain, pan = 0.5f;
            double step = s.rate * pow(2.0, (key - 60) / 12.0) / kRate;
            float toLeft = 0, toRight = 0;
            auto set = [&](float k, float l, float p) {
                step = s.rate * pow(2.0, (k - 60) / 12.0) / kRate;
                const float at = std::max(0.0f, std::min(1.0f, p + trackPan * 0.5f));
                toLeft = l * sqrtf(1 - at);
                toRight = l * sqrtf(at);
            };
            if (!module) set(key, level * 0.6f, pan);
            const double unitsPerFrame = [&] {
                const double a = framesAt(song, n.start), b = framesAt(song, n.start + kBeat);
                return kBeat / std::max(1.0, b - a);
            }();
            for (u32 i = 0; i < frames; i++)
            {
                if (module)
                {
                    if (v.age >= v.length) { v.stopped = i; return false; }
                    if (v.point < n.curve.size() && (i == 0 || v.age * unitsPerFrame >= n.curve[v.point].at))
                    {
                        const double at = v.age * unitsPerFrame + 0.001;
                        while (v.point + 1 < n.curve.size() && n.curve[v.point + 1].at <= at) v.point++;
                        const Point& p = n.curve[v.point];
                        set(p.key, p.level * in.gain, p.pan);
                        if (v.point + 1 < n.curve.size() && n.curve[v.point + 1].at <= at) v.point++;
                    }
                }
                v.left += (toLeft - v.left) * 0.02f;
                v.right += (toRight - v.right) * 0.02f;
                float envelope = 1;
                if (!module)
                {
                    const float t = static_cast<float>(v.age / kRate);
                    if (in.kind != "drum")
                    {
                        const float held = static_cast<float>(v.length / kRate);
                        auto shape = [&](float at) {
                            return at < in.attack ? at / std::max(1e-4f, in.attack)
                                                  : in.sustain + (1 - in.sustain) * expf(-(at - in.attack) * 4 / std::max(0.005f, in.decay));
                        };
                        envelope = t < held ? shape(t) : shape(held) * std::max(0.0f, 1 - (t - held) / std::max(0.003f, in.release));
                        if (t >= held + in.release) return false;
                    }
                }
                if (v.position >= length) { v.stopped = i; return false; }
                const size_t a = static_cast<size_t>(v.position);
                const float into = static_cast<float>(v.position - a);
                size_t b = a + 1;
                if (static_cast<double>(b) >= end) b = s.loopLength && !s.pingpong ? s.loopStart : a;
                const float value = (data[a] + ((b < data.size() ? data[b] : data[a]) - data[a]) * into) / 32768.0f;
                v.lastLeft = value * v.left * envelope;
                v.lastRight = value * v.right * envelope;
                out[i * 2] += v.lastLeft;
                out[i * 2 + 1] += v.lastRight;
                v.age++;
                v.position += v.backwards ? -step : step;
                if (s.loopLength && s.pingpong)
                {
                    if (!v.backwards && v.position >= end) { v.position = 2 * end - v.position - 1; v.backwards = true; }
                    if (v.backwards && v.position < s.loopStart) { v.position = 2.0 * s.loopStart - v.position; v.backwards = false; }
                }
                else if (v.position >= end)
                {
                    if (!s.loopLength) { v.stopped = i + 1; return false; }
                    while (v.position >= end) v.position -= s.loopLength;
                }
            }
            state.memoryLeft = v.left;
            state.memoryRight = v.right;
            return true;
        }
    }

    namespace
    {
        void decay(TrackState& state, float* out, u32 frames)
        {
            for (u32 i = 0; i < frames && (state.tailLeft != 0 || state.tailRight != 0); i++)
            {
                out[i * 2] += state.tailLeft;
                out[i * 2 + 1] += state.tailRight;
                state.tailLeft *= 0.993f;
                state.tailRight *= 0.993f;
                if (state.tailLeft * state.tailLeft + state.tailRight * state.tailRight < 1e-10f) state.tailLeft = state.tailRight = 0;
            }
        }
    }

    struct Renderer::Impl
    {
        std::vector<TrackState> tracks;
        std::vector<Unit> master;
        float hp[2][2] = {};
    };

    Renderer::Renderer() : m_impl(new Impl) {}
    Renderer::~Renderer() { delete m_impl; }

    void Renderer::reset()
    {
        delete m_impl;
        m_impl = new Impl;
        m_position = 0;
    }

    void Renderer::seek(const Song& song, double frames)
    {
        reset();
        m_position = frames;
        const double units = unitsAt(song, frames);
        m_impl->tracks.resize(song.tracks.size());
        for (size_t t = 0; t < song.tracks.size(); t++)
        {
            const std::vector<Note>& notes = song.tracks[t].notes;
            size_t& next = m_impl->tracks[t].next;
            while (next < notes.size() && notes[next].start < units - 0.5) next++;
        }
    }

    void Renderer::resync(const Song& song)
    {
        const double units = unitsAt(song, m_position);
        m_impl->tracks.resize(song.tracks.size());
        for (size_t t = 0; t < song.tracks.size(); t++)
        {
            const std::vector<Note>& notes = song.tracks[t].notes;
            size_t& next = m_impl->tracks[t].next;
            next = 0;
            while (next < notes.size() && notes[next].start < units + 1 && framesAt(song, notes[next].start) < m_position - 0.5) next++;
        }
    }

    float Renderer::peak(size_t track) const { return track < m_impl->tracks.size() ? m_impl->tracks[track].peak : 0; }

    void Renderer::render(const Song& song, float* stereo, u32 frames, bool master)
    {
        Impl& s = *m_impl;
        s.tracks.resize(song.tracks.size());
        const double loop = std::max(1.0, std::floor(framesAt(song, song.length) + 0.5));
        bool solo = false;
        for (const Track& t : song.tracks) solo = solo || t.solo;

        for (u32 done = 0; done < frames;)
        {
            // Round again at the section's end if one is marked, else at the song's. Less than a frame short is there:
            // a block of no frames would go nowhere for ever.
            const bool section = loopEnd > loopStart && loopStart < song.length;
            const double sectionFrom = section ? std::floor(framesAt(song, loopStart)) : 0.0;
            const double sectionTo = section ? std::min(loop, std::floor(framesAt(song, std::min(loopEnd, song.length)))) : loop;
            // Played on past the section, it goes on to the song's end first.
            double end = m_position <= sectionTo ? sectionTo : loop;
            if (end - m_position < 1)
            {
                m_position = sectionFrom;
                for (size_t t = 0; t < s.tracks.size(); t++)
                {
                    const std::vector<Note>& notes = song.tracks[t].notes;
                    size_t& next = s.tracks[t].next;
                    next = 0;
                    while (section && next < notes.size() && notes[next].start < loopStart) next++;
                }
                end = sectionTo;
            }
            const u32 count = std::max(1u, static_cast<u32>(std::min<double>(std::min(kBlock, frames - done), end - m_position)));
            float* out = stereo + done * 2;
            memset(out, 0, sizeof(float) * 2 * count);
            const double unit = unitsAt(song, m_position);
            const Time time{ m_position, loop, framesAt(song, unit + kBeat) - framesAt(song, unit), unit };

            // Where each pump's source strikes in this block, as how far down it pushes.
            auto duckFrom = [&](const std::string& source, float release, float* into) {
                const int from = findTrack(song, source);
                if (from < 0) return false;
                const std::vector<Note>& notes = song.tracks[static_cast<size_t>(from)].notes;
                const double recovery = release * time.beat;
                size_t n = 0;
                const double start = unitsAt(song, std::max(0.0, m_position - recovery));
                while (n < notes.size() && notes[n].start < start) n++;
                double since = 1e12;
                for (u32 i = 0; i < count; i++)
                {
                    const double now = m_position + i;
                    while (n < notes.size() && framesAt(song, notes[n].start) <= now) { since = now - framesAt(song, notes[n].start); n++; }
                    into[i] = since < recovery ? std::min(1.0f, static_cast<float>(since / 96.0)) * (1 - powf(static_cast<float>(since / recovery), 0.7f)) : 0.0f;
                    since += 1;
                }
                return true;
            };

            for (size_t t = 0; t < song.tracks.size(); t++)
            {
                const Track& track = song.tracks[t];
                TrackState& state = s.tracks[t];
                float buffer[kBlock * 2] = {};
                const Lane* panLane = findLane(track.lanes, "pan");
                const Lane* volumeLane = findLane(track.lanes, "volume");
                const float pan = panLane ? laneValue(*panLane, unit, track.pan) : track.pan;

                // Its notes that begin in this block, each from its own frame.
                u32 at = 0;
                auto renderVoices = [&](u32 upTo) {
                    const u32 n = upTo - at;
                    if (!n) return;
                    decay(state, buffer + at * 2, n);
                    for (Voice& v : state.voices)
                    {
                        if (v.note.instrument >= song.instruments.size()) { v.done = true; continue; }
                        const Instrument& in = song.instruments[v.note.instrument];
                        if (in.kind == "synth" || in.kind == "voice")
                        {
                            float mono[kBlock] = {};
                            v.done = !renderSynth(v.synth, in, v.note.key, v.note.velocity, v.note.lyric, static_cast<u32>(v.length), mono, n);
                            const float p = std::max(0.0f, std::min(1.0f, 0.5f + pan * 0.5f));
                            const float l = sqrtf(1 - p), r = sqrtf(p);
                            for (u32 i = 0; i < n; i++)
                            {
                                buffer[(at + i) * 2] += mono[i] * l;
                                buffer[(at + i) * 2 + 1] += mono[i] * r;
                            }
                        }
                        else
                        {
                            v.done = !renderSample(v, in, state, song, pan, buffer + at * 2, n);
                        }
                        if (v.done && !v.note.curve.empty())
                        {
                            // Cut off mid-wave it would click: what it last gave dies away instead.
                            float left = v.lastLeft, right = v.lastRight;
                            for (u32 i = v.stopped; i < n; i++)
                            {
                                buffer[(at + i) * 2] += left;
                                buffer[(at + i) * 2 + 1] += right;
                                left *= 0.993f;
                                right *= 0.993f;
                            }
                            state.tailLeft += left;
                            state.tailRight += right;
                            state.memoryLeft = v.left;
                            state.memoryRight = v.right;
                        }
                    }
                    state.voices.erase(std::remove_if(state.voices.begin(), state.voices.end(), [](const Voice& v) { return v.done; }), state.voices.end());
                    at = upTo;
                };
                const bool flock = track.instrument < song.instruments.size() && (song.instruments[track.instrument].kind == "swarm" || song.instruments[track.instrument].kind == "singer");
                while (!flock && state.next < track.notes.size() && track.notes[state.next].start < song.length)
                {
                    const Note& note = track.notes[state.next];
                    const double start = std::floor(framesAt(song, note.start) + 0.5);
                    if (start >= m_position + count) break;
                    if (start >= m_position)
                    {
                        renderVoices(static_cast<u32>(start - m_position));
                        if (!note.curve.empty())
                        {
                            // One channel, one note: the module's note before this one stops here.
                            for (Voice& v : state.voices)
                                if (!v.note.curve.empty()) { state.tailLeft += v.lastLeft; state.tailRight += v.lastRight; v.done = true; state.memoryLeft = v.left; state.memoryRight = v.right; }
                            state.voices.erase(std::remove_if(state.voices.begin(), state.voices.end(), [](const Voice& v) { return v.done; }), state.voices.end());
                        }
                        if (state.voices.size() < 48)
                        {
                            Voice v;
                            v.note = note;
                            v.length = std::max(1.0, std::floor(framesAt(song, note.start + note.length) + 0.5) - start);
                            v.position = note.offset;
                            v.left = state.memoryLeft;
                            v.right = state.memoryRight;
                            v.synth.noise = 0x1234567u + note.start * 31u + static_cast<u32>(note.key);
                            state.voices.push_back(v);
                        }
                    }
                    state.next++;
                }
                renderVoices(count);
                if (flock)
                {
                    const float own = song.instruments[track.instrument].gain;
                    const float l = own * std::min(1.0f, 1 - pan), r = own * std::min(1.0f, 1 + pan);
                    const size_t from = static_cast<size_t>(m_position);
                    const bool flying = live && live->take(t, static_cast<u32>(from), count, static_cast<u32>(loop), buffer, l, r);
                    if (!flying && track.baked)
                    {
                        const std::vector<float>& line = *track.baked;
                        for (u32 i = 0; i < count && (from + i) * 2 + 1 < line.size(); i++)
                        {
                            buffer[i * 2] += line[(from + i) * 2] * l;
                            buffer[i * 2 + 1] += line[(from + i) * 2 + 1] * r;
                        }
                    }
                }

                const bool heard = !track.mute && (!solo || track.solo);
                state.units.resize(track.effects.size());
                for (size_t k = 0; k < track.effects.size(); k++)
                {
                    Effect scratch;
                    const Effect& e = turned(track.effects[k], unit, scratch);
                    if (!effectKind(e.type)) continue;
                    Unit& u = state.units[k];
                    if (u.type != e.type) { u = Unit(); u.type = e.type; }
                    float duck[kBlock];
                    const bool ducked = e.type == "pump" && !e.source.empty() && duckFrom(e.source, knob(e, "release"), duck);
                    run(u, e, time, buffer, count, ducked ? duck : nullptr);
                }
                float peak = 0;
                if (heard)
                    for (u32 i = 0; i < count * 2; i++)
                    {
                        float volume = track.volume;
                        if (volumeLane) volume = laneValue(*volumeLane, unit + (time.beat > 0 ? (i / 2) * kBeat / time.beat : 0), volume);
                        const float v = buffer[i] * volume;
                        out[i] += v;
                        peak = std::max(peak, fabsf(v));
                    }
                state.peak = std::max(peak, state.peak * 0.9f);
            }

            if (master)
            {
                s.master.resize(song.master.size());
                for (size_t k = 0; k < song.master.size(); k++)
                {
                    if (!effectKind(song.master[k].type)) continue;
                    Unit& u = s.master[k];
                    if (u.type != song.master[k].type) { u = Unit(); u.type = song.master[k].type; }
                    Effect scratch;
                    run(u, turned(song.master[k], unit, scratch), time, out, count, nullptr);
                }
                // Below what can be heard is taken out; then to the loudness, and the top rounded off.
                for (u32 i = 0; i < count; i++)
                    for (int c = 0; c < 2; c++)
                    {
                        float& v = out[i * 2 + c];
                        const float y = 0.9963f * (s.hp[c][1] + v - s.hp[c][0]);
                        s.hp[c][0] = v;
                        s.hp[c][1] = y;
                        v = y * gain;
                        if (limit && fabsf(v) > 0.6f) v = copysignf(0.6f + 0.24f * tanhf((fabsf(v) - 0.6f) / 0.24f), v);
                    }
            }
            m_position += count;
            done += count;
        }
    }

    namespace
    {
        // ITU-R BS.1770's loudness, gated.
        float loudness(const std::vector<float>& x)
        {
            Biquad shelf[2], high[2];
            for (int c = 0; c < 2; c++)
            {
                shelf[c].set(1.53512485958697, -2.69169618940638, 1.19839281085285, 1, -1.69065929318241, 0.73248077421585);
                high[c].set(1, -2, 1, 1, -1.99004745483398, 0.99007225036621);
            }
            const size_t frames = x.size() / 2, step = kRate / 10;
            std::vector<double> tenths;
            double sum = 0;
            for (size_t i = 0; i < frames; i++)
            {
                for (int c = 0; c < 2; c++)
                {
                    const float v = high[c].run(shelf[c].run(x[i * 2 + c]));
                    sum += static_cast<double>(v) * v;
                }
                if ((i + 1) % step == 0) { tenths.push_back(sum / step); sum = 0; }
            }
            std::vector<double> blocks;
            for (size_t i = 0; i + 4 <= tenths.size(); i++) blocks.push_back((tenths[i] + tenths[i + 1] + tenths[i + 2] + tenths[i + 3]) / 4);
            if (blocks.empty()) return -70;
            auto gated = [&](double floor) {
                double total = 0;
                size_t n = 0;
                for (double b : blocks)
                    if (b > floor) { total += b; n++; }
                return n ? total / n : 0.0;
            };
            const double absolute = pow(10.0, (-70 + 0.691) / 10), first = gated(absolute);
            if (first <= 0) return -70;
            const double second = gated(std::max(absolute, first * 0.1));
            return static_cast<float>(-0.691 + 10 * log10(std::max(1e-12, second)));
        }

        float decibels(float v) { return 20 * log10f(std::max(v, 1e-5f)); }

        void shaped(std::vector<float>& out, const std::vector<float>& in, float gain)
        {
            out.resize(in.size());
            for (size_t i = 0; i < in.size(); i++)
            {
                float v = in[i] * gain;
                if (fabsf(v) > 0.6f) v = copysignf(0.6f + 0.24f * tanhf((fabsf(v) - 0.6f) / 0.24f), v);
                out[i] = v;
            }
        }
    }

    std::vector<float> renderLoop(const Song& original, Analysis& a)
    {
        Song song = original;
        bakeSwarms(song);
        const u32 loop = static_cast<u32>(std::max(1.0, std::floor(framesAt(song, song.length) + 0.5)));
        std::vector<float> twice(static_cast<size_t>(loop) * 4);
        Renderer r;
        r.limit = false;
        r.render(song, twice.data(), loop);
        a.trackPeaks.assign(song.tracks.size(), -90.0f);
        for (u32 done = 0; done < loop;)
        {
            const u32 n = std::min(kBlock * 8, loop - done);
            r.render(song, twice.data() + (static_cast<size_t>(loop) + done) * 2, n);
            for (size_t t = 0; t < song.tracks.size(); t++) a.trackPeaks[t] = std::max(a.trackPeaks[t], decibels(r.peak(t)));
            done += n;
        }
        std::vector<float> kept(twice.begin() + static_cast<size_t>(loop) * 2, twice.end()), out;
        float gain = 1;
        for (int i = 0; i < 4; i++)
        {
            shaped(out, kept, gain);
            const float now = loudness(out);
            if (now <= -69) break;
            gain *= powf(10.0f, (song.lufs - now) / 20);
            gain = std::min(gain, 16.0f);
        }
        shaped(out, kept, gain);
        float peak = 0;
        for (float v : out) peak = std::max(peak, fabsf(v));
        a.lufs = loudness(out);
        a.peak = decibels(peak);
        a.gain = gain;
        a.seam = std::max(fabsf(out[0] - out[out.size() - 2]), fabsf(out[1] - out[out.size() - 1]));
        return out;
    }

    std::vector<float> renderPlain(const Song& song)
    {
        Song plain = song;
        bakeSwarms(plain);
        for (Track& t : plain.tracks) { t.effects.clear(); t.lanes.clear(); t.volume = 1; t.pan = 0; t.mute = t.solo = false; }
        std::vector<float> out(static_cast<size_t>(std::floor(framesAt(song, song.length) + 0.5)) * 2);
        Renderer r;
        r.render(plain, out.data(), static_cast<u32>(out.size() / 2), false);
        return out;
    }

    std::string wavBytes(const std::vector<float>& stereo)
    {
        std::string o;
        auto put = [&](u32 v, int bytes) { for (int i = 0; i < bytes; i++) o += static_cast<char>(v >> (i * 8)); };
        const u32 size = static_cast<u32>(stereo.size() * 2);
        o += "RIFF"; put(36 + size, 4); o += "WAVEfmt "; put(16, 4); put(1, 2); put(2, 2); put(kRate, 4); put(kRate * 4, 4); put(4, 2); put(16, 2);
        o += "data"; put(size, 4);
        for (float v : stereo) put(static_cast<u32>(static_cast<int>(std::max(-1.0f, std::min(1.0f, v)) * 32767)) & 0xFFFF, 2);
        return o;
    }

    bool exportFile(const Song& song, const std::string& path, Analysis& a, std::string& why)
    {
        // A singer's lines first: a song is not written out with her missing.
        Song ready = song;
        bakeSwarms(ready);
        for (const Track& t : ready.tracks)
            if (t.instrument < ready.instruments.size() && ready.instruments[t.instrument].kind == "singer" && !t.notes.empty()
                && (!t.baked || t.baked->empty()))
            {
                why = singerProblem();
                return false;
            }
        const std::vector<float> out = renderLoop(ready, a);
        std::string ending = path.size() > 4 ? path.substr(path.size() - 4) : "";
        for (char& c : ending) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        std::string bytes;
        if (ending == ".wav")
        {
            bytes = wavBytes(out);
        }
        else if (ending == ".ogg")
        {
            std::vector<short> s(out.size());
            for (size_t i = 0; i < out.size(); i++) s[i] = static_cast<short>(std::max(-1.0f, std::min(1.0f, out[i])) * 32767);
            size_t size = 0;
            unsigned char* ogg = cook_ogg(s.data(), s.size() / 2, 2, kRate, 0.6f, &size);
            if (!ogg) { why = "the Ogg couldn't be made"; return false; }
            bytes.assign(reinterpret_cast<const char*>(ogg), size);
            cook_free(ogg);
        }
        else
        {
            why = "export to a name ending .ogg or .wav";
            return false;
        }
        if (!writeWhole(path, bytes)) { why = "cannot write " + path; return false; }
        return true;
    }
}
