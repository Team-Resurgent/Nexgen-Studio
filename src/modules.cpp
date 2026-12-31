// Scream Tracker 3's S3M and Impulse Tracker's IT, as an XM: notes, samples (IT's compressed ones too), instruments
// with their volume envelopes, and the effects XM has that do the same. An IT's new note actions, filters and channel
// volumes have no XM to be, and are left.
#include "modules.h"

#include "tools/cook/xm.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace studio
{
    namespace
    {
        struct Reader
        {
            const std::string& b;
            unsigned u8(size_t at) const { return at < b.size() ? static_cast<unsigned char>(b[at]) : 0; }
            unsigned u16(size_t at) const { return u8(at) | u8(at + 1) << 8; }
            unsigned u32(size_t at) const { return u16(at) | u16(at + 2) << 16; }
            std::string text(size_t at, size_t size) const
            {
                std::string s = at < b.size() ? b.substr(at, size) : std::string();
                return s.substr(0, s.find('\0'));
            }
        };

        void tune(xm::Sample& m, double rate)
        {
            const double semitones = 12 * log2(std::max(1.0, rate) / 8363.0);
            m.relative = static_cast<int>(floor(semitones));
            m.finetune = static_cast<int>(lround((semitones - m.relative) * 128));
            if (m.finetune > 127) { m.relative++; m.finetune -= 128; }
        }

        // An S3M's or IT's effect (A to Z, 1 to 26) as the XM effect that does the same.
        void effect(int command, int p, bool it, xm::Cell& c)
        {
            const int x = p >> 4, y = p & 15;
            auto set = [&](int e, int v) { c.effect = e; c.param = v; };
            switch (command)
            {
            case 1: if (p) set(0xF, std::min(31, p)); break;
            case 2: set(0xB, p); break;
            case 3: set(0xD, it ? ((p / 10) << 4 | (p % 10)) : p); break;
            case 4:
                if (y == 0xF && x > 0) set(0xE, 0xA0 | x);
                else if (x == 0xF && y > 0) set(0xE, 0xB0 | y);
                else set(0xA, p);
                break;
            case 5: if (x == 0xF) set(0xE, 0x20 | y); else if (x == 0xE) set(33, 0x20 | y); else set(0x2, p); break;
            case 6: if (x == 0xF) set(0xE, 0x10 | y); else if (x == 0xE) set(33, 0x10 | y); else set(0x1, p); break;
            case 7: set(0x3, p); break;
            case 8: case 21: set(0x4, p); break;
            case 9: set(29, p); break;
            case 10: set(0x0, p); break;
            case 11: set(0x6, p); break;
            case 12: set(0x5, p); break;
            case 15: set(0x9, p); break;
            case 16: set(25, p); break;
            case 17: set(27, p); break;
            case 18: set(0x7, p); break;
            case 19:
                switch (x)
                {
                case 1: set(0xE, 0x30 | y); break;
                case 2: set(0xE, 0x50 | y); break;
                case 3: set(0xE, 0x40 | y); break;
                case 4: set(0xE, 0x70 | y); break;
                case 8: set(0x8, y * 17); break;
                case 0xB: set(0xE, 0x60 | y); break;
                case 0xC: set(0xE, 0xC0 | y); break;
                case 0xD: set(0xE, 0xD0 | y); break;
                case 0xE: set(0xE, 0xE0 | y); break;
                default: break;
                }
                break;
            case 20: if (p >= 32) set(0xF, p); break;
            case 22: set(16, std::min(64, it ? p / 2 : p)); break;
            case 23: set(17, p); break;
            case 24: set(0x8, std::min(255, it ? p : p * 2)); break;
            default: break;
            }
        }

        // IT's packed samples: deltas in words whose width changes as they go (IT2.15 takes the delta twice).
        bool unpack(const Reader& r, size_t at, size_t frames, bool wide, bool twice, std::vector<short>& out)
        {
            const int bits = wide ? 16 : 8;
            const size_t block = wide ? 0x4000 : 0x8000;
            out.clear();
            out.reserve(frames);
            while (out.size() < frames)
            {
                if (at + 2 > r.b.size()) return false;
                const size_t end = at + 2 + r.u16(at);
                if (end > r.b.size()) return false;
                size_t bit = (at + 2) * 8;
                auto read = [&](int n) {
                    unsigned v = 0;
                    for (int i = 0; i < n; i++, bit++) v |= ((r.u8(bit / 8) >> (bit & 7)) & 1u) << i;
                    return v;
                };
                int width = bits + 1;
                int d1 = 0, d2 = 0;
                const size_t want = std::min(block, frames - out.size());
                for (size_t n = 0; n < want;)
                {
                    if (bit >= end * 8 || width < 1 || width > bits + 1) return false;
                    unsigned v = read(width);
                    if (width < 7)
                    {
                        if (v == 1u << (width - 1))
                        {
                            const int w = static_cast<int>(read(wide ? 4 : 3)) + 1;
                            width = w < width ? w : w + 1;
                            continue;
                        }
                    }
                    else if (width < bits + 1)
                    {
                        const unsigned border = (((1u << bits) - 1) >> (bits + 1 - width)) - static_cast<unsigned>(bits / 2);
                        if (v > border && v <= border + static_cast<unsigned>(bits))
                        {
                            const int w = static_cast<int>(v - border);
                            width = w < width ? w : w + 1;
                            continue;
                        }
                    }
                    else if (v & (1u << bits))
                    {
                        width = static_cast<int>((v + 1) & 0xFF);
                        continue;
                    }
                    int s = static_cast<int>(v);
                    const int top = std::min(width, bits);
                    if (s & (1 << (top - 1))) s |= ~((1 << top) - 1);
                    else s &= (1 << top) - 1;
                    d1 += s;
                    d2 += d1;
                    const int value = twice ? d2 : d1;
                    out.push_back(wide ? static_cast<short>(value) : static_cast<short>(static_cast<signed char>(value) * 256));
                    n++;
                }
                at = end;
            }
            return true;
        }

        void raw(const Reader& r, size_t at, size_t frames, bool wide, bool isSigned, bool delta, std::vector<short>& out)
        {
            const size_t step = wide ? 2 : 1;
            frames = at < r.b.size() ? std::min(frames, (r.b.size() - at) / step) : 0;
            out.resize(frames);
            int last = 0;
            for (size_t n = 0; n < frames; n++)
            {
                int v = wide ? static_cast<int>(r.u16(at + n * 2)) : static_cast<int>(r.u8(at + n));
                if (delta) v = last = (last + v) & (wide ? 0xFFFF : 0xFF);
                else if (!isSigned) v ^= wide ? 0x8000 : 0x80;
                out[n] = wide ? static_cast<short>(v) : static_cast<short>(static_cast<signed char>(v) * 256);
            }
        }
    }

    bool isS3m(const std::string& b) { return b.size() >= 0x60 && b.compare(0x2C, 4, "SCRM") == 0; }
    bool isIt(const std::string& b) { return b.size() >= 0xC0 && b.compare(0, 4, "IMPM") == 0; }

    bool s3mToXm(const std::string& bytes, std::string& out, std::string& why)
    {
        const Reader r{ bytes };
        xm::Song s;
        s.name = r.text(0, 28);
        const unsigned orders = r.u16(0x20), instruments = r.u16(0x22), patterns = r.u16(0x24);
        const bool isUnsigned = r.u16(0x2A) == 2;
        s.speed = r.u8(0x31) ? static_cast<int>(std::min(31u, r.u8(0x31))) : 6;
        s.tempo = r.u8(0x32) >= 32 ? static_cast<int>(r.u8(0x32)) : 125;
        int map[32], used = 0;
        for (int c = 0; c < 32; c++) map[c] = r.u8(0x40 + static_cast<size_t>(c)) < 16 ? used++ : -1;
        s.channels = std::max(1, used);
        size_t at = 0x60;
        for (unsigned i = 0; i < orders; i++)
        {
            const unsigned o = r.u8(at + i);
            if (o == 255) break;
            if (o != 254 && s.orders.size() < 256) s.orders.push_back(static_cast<int>(o));
        }
        at += orders;
        const size_t instrumentAt = at, patternAt = at + instruments * 2;
        for (unsigned i = 0; i < instruments && i < 128; i++)
        {
            const size_t h = static_cast<size_t>(r.u16(instrumentAt + i * 2)) * 16;
            xm::Sample m;
            m.name = r.text(h + 0x30, 28);
            if (r.u8(h) == 1)
            {
                const size_t data = static_cast<size_t>((r.u8(h + 0x0D) << 16) | r.u16(h + 0x0E)) * 16;
                const unsigned flags = r.u8(h + 0x1F);
                raw(r, data, r.u32(h + 0x10), (flags & 4) != 0, !isUnsigned, false, m.data);
                if (flags & 1)
                {
                    m.loopStart = std::min<size_t>(m.data.size(), r.u32(h + 0x14));
                    const size_t end = std::min<size_t>(m.data.size(), r.u32(h + 0x18));
                    m.loopLength = end > m.loopStart ? end - m.loopStart : 0;
                }
                m.volume = static_cast<int>(std::min(64u, r.u8(h + 0x1C)));
                tune(m, r.u32(h + 0x20));
            }
            s.instruments.emplace_back(m);
        }
        for (unsigned p = 0; p < patterns && p < 255; p++)
        {
            std::vector<xm::Cell> cells(static_cast<size_t>(64 * s.channels));
            size_t a = static_cast<size_t>(r.u16(patternAt + p * 2)) * 16;
            if (a)
            {
                const size_t end = std::min(bytes.size(), a + 2 + r.u16(a));
                a += 2;
                for (int row = 0; row < 64 && a < end;)
                {
                    const unsigned what = r.u8(a++);
                    if (!what) { row++; continue; }
                    const int ch = map[what & 31];
                    xm::Cell c;
                    if (what & 32)
                    {
                        const unsigned note = r.u8(a++);
                        c.instrument = static_cast<int>(r.u8(a++));
                        c.note = note == 255 ? 0 : note == 254 ? 97 : std::max(1, std::min(96, static_cast<int>((note >> 4) * 12 + (note & 15) + 1)));
                    }
                    if (what & 64) c.volume = 0x10 + static_cast<int>(std::min(64u, r.u8(a++)));
                    if (what & 128)
                    {
                        effect(static_cast<int>(r.u8(a)), static_cast<int>(r.u8(a + 1)), false, c);
                        a += 2;
                    }
                    if (ch >= 0) cells[static_cast<size_t>(row * s.channels + ch)] = c;
                }
            }
            s.patterns.push_back(std::move(cells));
            s.rows.push_back(64);
        }
        if (s.patterns.empty() || s.orders.empty()) { why = "it has no patterns"; return false; }
        out = xm::write(s);
        return true;
    }

    bool itToXm(const std::string& bytes, std::string& out, std::string& why, std::string& note)
    {
        const Reader r{ bytes };
        xm::Song s;
        s.name = r.text(4, 26);
        const unsigned orders = r.u16(0x20), instruments = r.u16(0x22), samples = r.u16(0x24), patterns = r.u16(0x26);
        const unsigned version = r.u16(0x2A), flags = r.u16(0x2C);
        const bool useInstruments = (flags & 4) != 0, linear = (flags & 8) != 0;
        s.speed = r.u8(0x32) ? static_cast<int>(std::min(31u, r.u8(0x32))) : 6;
        s.tempo = r.u8(0x33) >= 32 ? static_cast<int>(r.u8(0x33)) : 125;
        for (unsigned i = 0; i < orders; i++)
        {
            const unsigned o = r.u8(0xC0 + i);
            if (o == 255) break;
            if (o < 200 && o < patterns && s.orders.size() < 256) s.orders.push_back(static_cast<int>(o));
        }
        const size_t insAt = 0xC0 + orders, smpAt = insAt + instruments * 4, patAt = smpAt + samples * 4;

        std::vector<xm::Sample> loaded;
        for (unsigned i = 0; i < samples && i < 999; i++)
        {
            const size_t h = r.u32(smpAt + i * 4);
            xm::Sample m;
            m.name = r.text(h + 0x14, 26);
            const unsigned flg = r.u8(h + 0x12), cvt = r.u8(h + 0x2E);
            const size_t length = std::min<size_t>(r.u32(h + 0x30), 1u << 24), data = r.u32(h + 0x48);
            if ((flg & 1) && length)
            {
                const bool wide = (flg & 2) != 0;
                if (flg & 8)
                {
                    if (!unpack(r, data, length, wide, (cvt & 4) != 0 && version >= 0x215, m.data)) { why = "a packed sample is damaged"; return false; }
                }
                else
                {
                    raw(r, data, length, wide, (cvt & 1) != 0, (cvt & 4) != 0, m.data);
                }
                if (flg & (16 | 32))
                {
                    const size_t from = (flg & 16) ? r.u32(h + 0x34) : r.u32(h + 0x40), to = (flg & 16) ? r.u32(h + 0x38) : r.u32(h + 0x44);
                    m.loopStart = std::min<size_t>(m.data.size(), from);
                    m.loopLength = std::min<size_t>(m.data.size(), to) > m.loopStart ? std::min<size_t>(m.data.size(), to) - m.loopStart : 0;
                    // XM's writer has forward loops only: a ping-pong one is played out, there and back.
                    if ((flg & ((flg & 16) ? 64 : 128)) && m.loopLength > 2)
                    {
                        m.data.resize(m.loopStart + m.loopLength);
                        for (size_t k = m.loopLength - 1; k-- > 1;) m.data.push_back(m.data[m.loopStart + k]);
                        m.loopLength = m.data.size() - m.loopStart;
                    }
                }
                m.volume = static_cast<int>(std::min(64u, r.u8(h + 0x13)));
                const unsigned pan = r.u8(h + 0x2F);
                if (pan & 128) m.pan = static_cast<int>(std::min(255u, (pan & 127) * 4));
                tune(m, r.u32(h + 0x3C));
            }
            loaded.push_back(std::move(m));
        }

        bool tooMany = false;
        const unsigned count = useInstruments ? instruments : samples;
        for (unsigned i = 0; i < count && i < 128; i++)
        {
            xm::Instrument in;
            if (!useInstruments || version < 0x200)
            {
                if (i < loaded.size()) in = xm::Instrument(loaded[i]);
            }
            else
            {
                const size_t h = r.u32(insAt + i * 4);
                in.name = r.text(h + 0x20, 26);
                std::vector<int> taken;
                for (int k = 0; k < 96; k++)
                {
                    // XM's key k + 1 is IT's note k + 12.
                    const int smp = static_cast<int>(r.u8(h + 0x40 + static_cast<size_t>(k + 11) * 2 + 1)) - 1;
                    if (smp < 0 || smp >= static_cast<int>(loaded.size())) continue;
                    int at = 0;
                    while (at < static_cast<int>(taken.size()) && taken[static_cast<size_t>(at)] != smp) at++;
                    if (at == static_cast<int>(taken.size()))
                    {
                        if (at == 16) { tooMany = true; continue; }
                        taken.push_back(smp);
                        in.samples.push_back(loaded[static_cast<size_t>(smp)]);
                    }
                    in.map[k] = static_cast<unsigned char>(at);
                }
                in.fadeout = static_cast<int>(std::min(32767u, r.u16(h + 0x14) * 32));
                const unsigned env = r.u8(h + 0x130), nodes = std::min(25u, r.u8(h + 0x131));
                if ((env & 1) && nodes > 1)
                {
                    const unsigned keep = std::min(12u, nodes);
                    for (unsigned n = 0; n < keep; n++)
                    {
                        const unsigned from = n * (nodes - 1) / (keep - 1);
                        const size_t node = h + 0x136 + from * 3;
                        in.volume.emplace_back(static_cast<int>(r.u16(node + 1)), static_cast<int>(std::min(64u, r.u8(node))));
                    }
                    if (env & 4) in.sustain = static_cast<int>(std::min(keep - 1, r.u8(h + 0x134) * (keep - 1) / (nodes - 1)));
                }
            }
            s.instruments.push_back(std::move(in));
        }

        int most = 1;
        std::vector<std::vector<xm::Cell>> wideRows;   // each pattern's, 64 channels wide
        for (unsigned p = 0; p < patterns && p < 200; p++)
        {
            size_t a = r.u32(patAt + p * 4);
            const int rows = a ? std::max(1, std::min(200, static_cast<int>(r.u16(a + 2)))) : 64;
            std::vector<xm::Cell> cells(static_cast<size_t>(rows) * 64);
            if (a)
            {
                const size_t end = std::min(bytes.size(), a + 8 + r.u16(a));
                a += 8;
                unsigned mask[64] = {}, lastNote[64] = {}, lastIns[64] = {}, lastVol[64] = {}, lastCmd[64] = {}, lastVal[64] = {};
                for (int row = 0; row < rows && a < end;)
                {
                    const unsigned var = r.u8(a++);
                    if (!var) { row++; continue; }
                    const unsigned ch = (var - 1) & 63;
                    if (var & 128) mask[ch] = r.u8(a++);
                    const unsigned m = mask[ch];
                    if (m & 1) lastNote[ch] = r.u8(a++);
                    if (m & 2) lastIns[ch] = r.u8(a++);
                    if (m & 4) lastVol[ch] = r.u8(a++);
                    if (m & 8) { lastCmd[ch] = r.u8(a++); lastVal[ch] = r.u8(a++); }
                    xm::Cell c;
                    if (m & 0x11)
                    {
                        const unsigned n = lastNote[ch];
                        c.note = n >= 120 ? 97 : std::max(1, std::min(96, static_cast<int>(n) - 11));
                    }
                    if (m & 0x22) c.instrument = static_cast<int>(std::min(128u, lastIns[ch]));
                    if (m & 0x88) effect(static_cast<int>(lastCmd[ch]), static_cast<int>(lastVal[ch]), true, c);
                    if (m & 0x44)
                    {
                        const unsigned v = lastVol[ch];
                        if (v <= 64) c.volume = 0x10 + static_cast<int>(v);
                        else if (v <= 74) c.volume = 0x90 + static_cast<int>(v - 65);
                        else if (v <= 84) c.volume = 0x80 + static_cast<int>(v - 75);
                        else if (v <= 94) c.volume = 0x70 + static_cast<int>(v - 85);
                        else if (v <= 104) c.volume = 0x60 + static_cast<int>(v - 95);
                        else if (v >= 128 && v <= 192) c.volume = 0xC0 + static_cast<int>(std::min(15u, (v - 128) / 4));
                        else if (v >= 193 && v <= 202) c.volume = 0xF0 + static_cast<int>(v - 193);
                        else if (v >= 203 && v <= 212) c.volume = 0xB0 + static_cast<int>(v - 203);
                    }
                    cells[static_cast<size_t>(row) * 64 + ch] = c;
                    most = std::max(most, static_cast<int>(ch) + 1);
                }
            }
            s.rows.push_back(rows);
            wideRows.push_back(std::move(cells));
        }
        if (wideRows.empty() || s.orders.empty()) { why = "it has no patterns"; return false; }
        s.channels = std::min(32, most);
        for (const auto& w : wideRows)
        {
            std::vector<xm::Cell> cells;
            for (size_t row = 0; row < w.size() / 64; row++)
                for (int c = 0; c < s.channels; c++) cells.push_back(w[row * 64 + static_cast<size_t>(c)]);
            s.patterns.push_back(std::move(cells));
        }
        if (most > 32) note = "channels past 32 were left out";
        else if (instruments > 128 || (!useInstruments && samples > 128)) note = "instruments past 128 were left out";
        else if (tooMany) note = "an instrument's samples past 16 were left out";
        out = xm::write(s);
        if (linear && out.size() > 75) out[74] = 1;   // the header's flags: XM's linear table, as the IT's slides
        return true;
    }
}
