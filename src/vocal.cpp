#include "vocal.h"

#include "audio/audio.h"
#include "audio/decoder.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace studio
{
    namespace { constexpr size_t kHop = kPitchHop; }

    bool readAudio(const std::string& path, std::vector<short>& mono, std::string& why)
    {
        std::string bytes;
        if (!readWhole(path, bytes)) { why = "cannot read " + path; return false; }
        nx::SoundData* sound = nx::loadSound(reinterpret_cast<const nx::u8*>(bytes.data()), bytes.size());
        if (!sound || (sound->kind != nx::SoundKind::Pcm && sound->kind != nx::SoundKind::Ogg) || !sound->rate || !sound->channels)
        {
            nx::freeSound(sound);
            why = path + " isn't a WAV or Ogg that can be read";
            return false;
        }
        std::vector<short> all;
        if (sound->kind == nx::SoundKind::Pcm)
        {
            const short* from = reinterpret_cast<const short*>(sound->data);
            all.assign(from, from + static_cast<size_t>(sound->frames) * sound->channels);
        }
        else
        {
            nx::SoundDecoder* d = nx::openDecoder(*sound);
            std::vector<short> block(4096 * sound->channels);
            for (nx::u32 n; d && (n = nx::decode(*d, block.data(), 4096)) > 0 && all.size() < 48000u * 2 * 600;)
                all.insert(all.end(), block.begin(), block.begin() + static_cast<size_t>(n) * sound->channels);
            nx::closeDecoder(d);
        }
        const unsigned channels = sound->channels;
        const double ratio = static_cast<double>(sound->rate) / kRate;
        const size_t frames = all.size() / channels;
        nx::freeSound(sound);
        if (frames < 2) { why = path + " has no sound in it"; return false; }
        mono.resize(static_cast<size_t>(frames / ratio));
        for (size_t i = 0; i < mono.size(); i++)
        {
            const double p = i * ratio;
            const size_t a = static_cast<size_t>(p), b = std::min(frames - 1, a + 1);
            float va = 0, vb = 0;
            for (unsigned c = 0; c < channels; c++) { va += all[a * channels + c]; vb += all[b * channels + c]; }
            mono[i] = static_cast<short>((va + (vb - va) * static_cast<float>(p - a)) / channels);
        }
        return true;
    }

    // YIN: the first lag at which the wave, laid over itself, differs little.
    float pitchAt(const std::vector<short>& x, size_t at)
    {
        constexpr int kWindow = 1024, kLow = kRate / 1000, kHigh = kRate / 65;
        if (at + kWindow + kHigh >= x.size()) return 0;
        double energy = 0;
        for (int i = 0; i < kWindow; i++) energy += static_cast<double>(x[at + i]) * x[at + i];
        if (energy / kWindow < 200.0 * 200.0) return 0;   // silence
        std::vector<double> d(kHigh + 1, 1.0);
        double running = 0;
        for (int lag = 1; lag <= kHigh; lag++)
        {
            double sum = 0;
            for (int i = 0; i < kWindow; i += 2)
            {
                const double diff = static_cast<double>(x[at + i]) - x[at + i + lag];
                sum += diff * diff;
            }
            running += sum;
            d[lag] = running > 0 ? sum * lag / running : 1;
        }
        for (int lag = kLow; lag < kHigh; lag++)
        {
            if (d[lag] < 0.2)
            {
                while (lag + 1 < kHigh && d[lag + 1] < d[lag]) lag++;
                const double a = d[lag - 1], b = d[lag], c = d[lag + 1], bend = a - 2 * b + c;
                const double fine = fabs(bend) > 1e-12 ? 0.5 * (a - c) / bend : 0;
                return static_cast<float>(kRate / (lag + fine));
            }
        }
        return 0;
    }

    namespace
    {
        float nearest(float note, int key, const std::string& scale)
        {
            static const bool kMajor[12] = { 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1 };
            static const bool kMinor[12] = { 1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0 };
            float best = note, far = 100;
            for (int n = static_cast<int>(note) - 3; n <= static_cast<int>(note) + 3; n++)
            {
                const int step = ((n - key) % 12 + 12) % 12;
                if (scale == "major" ? !kMajor[step] : scale == "minor" ? !kMinor[step] : false) continue;
                if (fabsf(n - note) < far) { far = fabsf(n - note); best = static_cast<float>(n); }
            }
            return best;
        }
    }

    std::vector<short> autotune(const std::vector<short>& x, int key, const std::string& scale, float strength, float glide)
    {
        const size_t n = x.size();
        if (n < 8192) return x;
        std::vector<float> pitch, ratio;
        for (size_t at = 0; at < n; at += kHop) pitch.push_back(pitchAt(x, at));
        float shift = 0;
        for (float f : pitch)
        {
            float want = 0;
            if (f > 0)
            {
                const float note = 69 + 12 * log2f(f / 440);
                want = (nearest(note, key, scale) - note) * strength;
            }
            shift += (want - shift) * (1 - 0.95f * std::max(0.0f, std::min(1.0f, glide)));
            ratio.push_back(powf(2.0f, shift / 12));
        }
        return shiftPitch(x, pitch, ratio);
    }

    // Pitch-synchronous overlap-add: two periods at a time, windowed, laid down again closer or further apart, so the
    // pitch moves and the voice's character and length stay.
    std::vector<short> shiftPitch(const std::vector<short>& x, const std::vector<float>& pitch, const std::vector<float>& ratio)
    {
        const size_t n = x.size();
        if (n < 8192 || pitch.empty() || ratio.empty()) return x;
        auto periodAt = [&](size_t at) {
            const float f = pitch[std::min(pitch.size() - 1, at / kHop)];
            return f > 0 ? static_cast<double>(kRate) / f : 240.0;
        };
        // Marks a period apart, each on its period's peak.
        std::vector<size_t> marks;
        for (double at = 0; at < n;)
        {
            const double p = periodAt(static_cast<size_t>(at));
            size_t best = static_cast<size_t>(at);
            const size_t from = static_cast<size_t>(std::max(0.0, at - p * 0.2)), to = std::min(n, static_cast<size_t>(at + p * 0.2) + 1);
            for (size_t i = from; i < to; i++)
                if (x[i] > x[best]) best = i;
            if (!marks.empty() && best <= marks.back()) best = marks.back() + 1;
            marks.push_back(best);
            at = best + p;
        }
        std::vector<float> out(n, 0.0f), weight(n, 0.0f);
        size_t m = 0;
        for (double at = 0; at < n;)
        {
            const size_t here = static_cast<size_t>(at);
            const double p = periodAt(here);
            while (m + 1 < marks.size() && std::llabs(static_cast<long long>(marks[m + 1]) - static_cast<long long>(here)) <= std::llabs(static_cast<long long>(marks[m]) - static_cast<long long>(here))) m++;
            const int half = static_cast<int>(p);
            for (int i = -half; i <= half; i++)
            {
                const long long to = static_cast<long long>(here) + i, from = static_cast<long long>(marks[m]) + i;
                if (to < 0 || from < 0 || to >= static_cast<long long>(n) || from >= static_cast<long long>(n)) continue;
                const float w = 0.5f + 0.5f * cosf(3.14159265f * i / (half + 1));
                out[static_cast<size_t>(to)] += x[static_cast<size_t>(from)] * w;
                weight[static_cast<size_t>(to)] += w;
            }
            at += p / ratio[std::min(ratio.size() - 1, here / kHop)];
        }
        std::vector<short> result(n);
        for (size_t i = 0; i < n; i++)
            result[i] = static_cast<short>(std::max(-32767.0f, std::min(32767.0f, weight[i] > 1e-3f ? out[i] / std::max(0.6f, weight[i]) : 0.0f)));
        return result;
    }

    int addClip(Song& song, const std::string& name, std::vector<short> mono, u32 start)
    {
        const double frames = static_cast<double>(mono.size());
        Instrument in;
        in.kind = "sample";
        in.name = name;
        in.attack = 0.002f;
        in.sustain = 1;
        in.release = 0.02f;
        in.gain = 1.6f;
        Sample s;
        s.data = std::make_shared<std::vector<short>>(std::move(mono));
        in.samples.push_back(s);
        Track t;
        t.name = name;
        for (int i = 2; findTrack(song, t.name) >= 0; i++) t.name = name + " " + std::to_string(i);
        t.instrument = static_cast<u16>(song.instruments.size());
        Note n;
        n.start = start;
        n.length = static_cast<u32>(std::max(1.0, ceil(unitsAt(song, framesAt(song, start) + frames) - start)));
        n.velocity = 1;
        n.instrument = t.instrument;
        t.notes.push_back(n);
        // Long enough to hold it.
        if (n.start + n.length > song.length) song.length = (n.start + n.length + kBar - 1) / kBar * kBar;
        song.instruments.push_back(std::move(in));
        song.tracks.push_back(std::move(t));
        return static_cast<int>(song.tracks.size()) - 1;
    }
}
