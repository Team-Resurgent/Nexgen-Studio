#include "booth.h"

#include "vocal.h"

#include <windows.h>
#include <shlobj.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <cmath>
#include <ctime>

#include "base/json_value.h"

namespace studio
{
    const char* const kRanges[] = { "low", "mid-low", "mid-high", "high" };
    const u32 kRangeCount = 4;
    const char* const kPhones[] = { "AA", "AE", "AH", "AO", "AW", "AY", "EH", "ER", "EY", "IH", "IY", "OW", "OY", "UH", "UW",
                                    "B", "CH", "D", "DH", "F", "G", "HH", "JH", "K", "L", "M", "N", "NG", "P", "R", "S", "SH", "T", "TH", "V", "W", "Y", "Z", "ZH" };
    const u32 kPhoneCount = sizeof(kPhones) / sizeof(kPhones[0]);

    namespace
    {
        // Our own lines, each syllable with its sounds.
        const char* const kLines[] = {
            "the=DH.AH morn-=M.AO.R ing=IH.NG light=L.AY.T is=IH.Z on=AA.N the=DH.AH hill=HH.IH.L",
            "a=AH bird=B.ER.D will=W.IH.L sing=S.IH.NG be-=B.IY side=S.AY.D the=DH.AH door=D.AO.R",
            "she=SH.IY chose=CH.OW.Z a=AH quiet=K.W.AY.AH.T road=R.OW.D to=T.UW go=G.OW",
            "we=W.IY watched=W.AA.CH.T the=DH.AH o-=OW cean=SH.AH.N turn=T.ER.N to=T.UW gold=G.OW.L.D",
            "my=M.AY broth-=B.R.AH.DH er=ER brought=B.R.AO.T a=AH blue=B.L.UW bal-=B.AH loon=L.UW.N",
            "how=HH.AW far=F.AA.R a-=AH way=W.EY is=IH.Z home=HH.OW.M to=T.UW night=N.AY.T",
            "the=DH.AH boy=B.OY found=F.AW.N.D a=AH coin=K.OY.N with=W.IH.DH joy=JH.OY",
            "young=Y.AH.NG yel-=Y.EH low=L.OW leaves=L.IY.V.Z are=AA.R fall-=F.AO ing=L.IH.NG",
            "I=AY nev-=N.EH er=V.ER thought=TH.AO.T of=AH.V an-=AE y=N.IY thing=TH.IH.NG else=EH.L.S",
            "please=P.L.IY.Z meas-=M.EH.ZH ure=ER the=DH.AH pleas-=P.L.EH.ZH ure=ER slow-=S.L.OW ly=L.IY",
            "good=G.UH.D cooks=K.UH.K.S could=K.UH.D look=L.UH.K for=F.AO.R wood=W.UH.D",
            "the=DH.AH judge=JH.AH.JH and=AE.N.D jur-=JH.UH y=R.IY jumped=JH.AH.M.P.T for=F.AO.R joy=JH.OY",
            "fresh=F.R.EH.SH fish=F.IH.SH and=AE.N.D chips=CH.IH.P.S at=AE.T the=DH.AH beach=B.IY.CH",
            "hold=HH.OW.L.D my=M.AY hand=HH.AE.N.D un-=AH.N til=T.IH.L the=DH.AH end=EH.N.D",
            "vel-=V.EH vet=V.AH.T voic-=V.OY.S es=IH.Z in=IH.N the=DH.AH eve-=IY.V ning=N.IH.NG",
            "ze-=Z.IY bras=B.R.AH.Z doze=D.OW.Z in=IH.N the=DH.AH haze=HH.EY.Z",
            "three=TH.R.IY thin=TH.IH.N threads=TH.R.EH.D.Z of=AH.V sil-=S.IH.L ver=V.ER rain=R.EY.N",
            "can=K.AE.N you=Y.UW hear=HH.IY.R the=DH.AH church=CH.ER.CH bells=B.EH.L.Z ring=R.IH.NG",
            "out=AW.T side=S.AY.D the=DH.AH town=T.AW.N the=DH.AH clouds=K.L.AW.D.Z roll=R.OW.L down=D.AW.N",
            "u-=Y.UW su-=ZH.UW al-=AH.L ly=L.IY the=DH.AH vi-=V.IH sion=ZH.AH.N fades=F.EY.D.Z",
            "keep=K.IY.P the=DH.AH fire=F.AY.ER burn-=B.ER.N ing=IH.NG bright=B.R.AY.T and=AE.N.D warm=W.AO.R.M",
            "no-=N.OW bod-=B.AA y=D.IY knows=N.OW.Z what=W.AH.T to-=T.UW mor-=M.AA row=R.OW brings=B.R.IH.NG.Z",
            "green=G.R.IY.N grass=G.R.AE.S grows=G.R.OW.Z a=AH long=L.AO.NG the=DH.AH shore=SH.AO.R",
            "take=T.EY.K all=AO.L the=DH.AH time=T.AY.M you=Y.UW need=N.IY.D my=M.AY friend=F.R.EH.N.D",
            "stars=S.T.AA.R.Z shine=SH.AY.N a=AH bove=B.AH.V the=DH.AH sleep=S.L.IY.P ing=IH.NG farm=F.AA.R.M",
            "laugh-=L.AE.F ter=T.ER ech-=EH oes=K.OW.Z through=TH.R.UW the=DH.AH hall=HH.AO.L",
            "they=DH.EY say=S.EY the=DH.AH weath-=W.EH er=DH.ER may=M.EY change=CH.EY.N.JH",
            "run-=R.AH.N ning=IH.NG wild=W.AY.L.D and=AE.N.D free=F.R.IY a-=AH gain=G.EH.N",
            "pa-=P.EY per=P.ER boats=B.OW.T.S float=F.L.OW.T in=IH.N the=DH.AH pool=P.UW.L",
            "give=G.IH.V me=M.IY one=W.AH.N more=M.AO.R rea-=R.IY son=Z.AH.N to=T.UW stay=S.T.EY",
            "win-=W.IH.N ter=T.ER winds=W.IH.N.D.Z whis-=W.IH.S per=P.ER soft-=S.AO.F.T ly=L.IY",
            "each=IY.CH oth-=AH er=DH.ER step=S.T.EH.P we=W.IY take=T.EY.K to-=T.UW geth-=G.EH er=DH.ER",
            "look=L.UH.K how=HH.AW the=DH.AH riv-=R.IH er=V.ER bends=B.EH.N.D.Z a=AH round=R.AW.N.D",
            "some-=S.AH.M thing=TH.IH.NG new=N.UW is=IH.Z just=JH.AH.S.T be-=B.IH gun=G.AH.N",
            "the=DH.AH moun-=M.AW.N tain=T.AH.N air=EH.R is=IH.Z clear=K.L.IY.R and=AE.N.D cool=K.UW.L",
            "I=AY wish=W.IH.SH you=Y.UW health=HH.EH.L.TH and=AE.N.D hap-=HH.AE pi-=P.IY ness=N.AH.S",
            "a=AH ti-=T.AY ny=N.IY lan-=L.AE.N tern=T.ER.N lights=L.AY.T.S the=DH.AH way=W.EY",
            "our=AW.ER voic-=V.OY es=S.IH.Z rise=R.AY.Z in=IH.N har-=HH.AA.R mo-=M.AH ny=N.IY",
            "beau-=B.Y.UW ti-=T.AH ful=F.AH.L mu-=M.Y.UW sic=Z.IH.K fills=F.IH.L.Z the=DH.AH room=R.UW.M",
            "o-=OW pen=P.AH.N up=AH.P the=DH.AH win-=W.IH.N dow=D.OW wide=W.AY.D",
            "down=D.AW.N by=B.AY the=DH.AH old=OW.L.D oak=OW.K tree=T.R.IY we=W.IY lay=L.EY",
            "don't=D.OW.N.T let=L.EH.T the=DH.AH mo-=M.OW ment=M.AH.N.T slip=S.L.IH.P a-=AH way=W.EY",
            "shad-=SH.AE ows=D.OW.Z stretch=S.T.R.EH.CH a-=AH cross=K.R.AO.S the=DH.AH yard=Y.AA.R.D",
            "when=W.EH.N will=W.IH.L the=DH.AH sum-=S.AH mer=M.ER come=K.AH.M a-=AH gain=G.EH.N",
            "there's=DH.EH.R.Z noth-=N.AH ing=TH.IH.NG left=L.EH.F.T to=T.UW fear=F.IY.R",
            "dance=D.AE.N.S with=W.IH.DH me=M.IY till=T.IH.L break=B.R.EY.K of=AH.V day=D.EY",
            "qui-=K.W.AY et=AH.T now=N.AW the=DH.AH world=W.ER.L.D is=IH.Z dream-=D.R.IY ing=M.IH.NG",
            "sing=S.IH.NG it=IH.T loud=L.AW.D and=AE.N.D sing=S.IH.NG it=IH.T true=T.R.UW",
        };
        constexpr u32 kLineCount = sizeof(kLines) / sizeof(kLines[0]);

        // Tunes the lines are sung to, in semitones above the voice's note.
        const int kShapes[6][8] = {
            { 0, 2, 4, 5, 7, 5, 4, 2 }, { 7, 7, 5, 4, 2, 4, 2, 0 }, { 0, 4, 7, 4, 9, 7, 4, 0 },
            { 5, 4, 5, 7, 4, 2, 4, 5 }, { 2, 0, 2, 4, 7, 9, 7, 7 }, { 12, 11, 9, 7, 5, 4, 2, 0 },
        };

        std::vector<std::pair<std::string, std::string>> syllables(const char* line)
        {
            std::vector<std::pair<std::string, std::string>> out;
            const std::string s = line;
            for (size_t at = 0; at < s.size();)
            {
                size_t end = s.find(' ', at);
                if (end == std::string::npos) end = s.size();
                const std::string one = s.substr(at, end - at);
                const size_t eq = one.find('=');
                std::string phones = one.substr(eq + 1);
                std::replace(phones.begin(), phones.end(), '.', ' ');
                out.push_back({ one.substr(0, eq), phones });
                at = end + 1;
            }
            return out;
        }

        std::wstring wide(const std::string& s)
        {
            const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
            std::wstring w(static_cast<size_t>(std::max(1, n)), 0);
            MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
            w.resize(w.size() - 1);
            return w;
        }
        std::string narrow(const wchar_t* w)
        {
            const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
            std::string s(static_cast<size_t>(std::max(1, n)), 0);
            WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
            s.resize(s.size() - 1);
            return s;
        }
        void folders(const std::string& path)
        {
            for (size_t at = path.find_first_of("\\/", 3); at != std::string::npos; at = path.find_first_of("\\/", at + 1))
                CreateDirectoryW(wide(path.substr(0, at)).c_str(), nullptr);
            CreateDirectoryW(wide(path).c_str(), nullptr);
        }
        std::string quoted(const std::string& s)
        {
            std::string o;
            nx::jsonQuote(o, s);
            return o;
        }
        std::string takePath(const VoiceSet& v, const Exercise& e) { return v.folder + "\\takes\\" + e.id; }
        float decibels(double v) { return v > 1e-9 ? static_cast<float>(20 * std::log10(v)) : -90.0f; }
    }

    float Exercise::length() const { return notes.empty() ? leadIn() : notes.back().start + notes.back().length + 1.0f; }

    std::vector<Exercise> exercises(int range)
    {
        const float root = static_cast<float>(45 + 6 * std::max(0, std::min(3, range)));     // A2, Eb3, A3, Eb4
        std::vector<Exercise> out;
        char id[32];

        // Vowels held, low and high.
        const char* const vowels[][2] = { { "ah", "AA" }, { "cat", "AE" }, { "uh", "AH" }, { "awe", "AO" }, { "how", "AW" }, { "eye", "AY" }, { "eh", "EH" },
                                          { "er", "ER" }, { "ay", "EY" }, { "ih", "IH" }, { "ee", "IY" }, { "oh", "OW" }, { "oy", "OY" }, { "book", "UH" }, { "oo", "UW" } };
        for (int high = 0; high < 2; high++)
            for (const auto& v : vowels)
            {
                Exercise e;
                snprintf(id, sizeof(id), "vowel-%s-%d", v[1], high);
                e.id = id;
                e.title = std::string("Hold \"") + v[0] + "\", steady";
                e.notes.push_back({ e.leadIn(), 3.5f, root + (high ? 10 : 3), v[0], v[1] });
                out.push_back(std::move(e));
            }
        // Scales, up and down.
        const char* const scaled[][2] = { { "ma", "M AA" }, { "nee", "N IY" }, { "loo", "L UW" }, { "bay", "B EY" }, { "vo", "V OW" }, { "za", "Z AA" } };
        const int steps[] = { 0, 2, 4, 5, 7, 9, 11, 12, 11, 9, 7, 5, 4, 2, 0 };
        for (int fast = 0; fast < 2; fast++)
            for (const auto& s : scaled)
            {
                Exercise e;
                snprintf(id, sizeof(id), "scale-%s-%d", s[0], fast);
                e.id = id;
                e.title = std::string("Scale on \"") + s[0] + "\"";
                e.beat = fast ? 0.3f : 0.45f;
                float at = e.leadIn();
                for (int step : steps)
                {
                    e.notes.push_back({ at, e.beat, root + step, s[0], s[1] });
                    at += e.beat;
                }
                out.push_back(std::move(e));
            }
        // Lines: once through them all, then again in other keys, to other tunes, faster and slower.
        const int keys[] = { 0, 3, 5, 1, 4, 2 };
        const float beats[] = { 0.6f, 0.5f, 0.7f, 0.45f, 0.65f, 0.55f };
        for (int pass = 0; pass < 6; pass++)
            for (u32 l = 0; l < kLineCount; l++)
            {
                Exercise e;
                snprintf(id, sizeof(id), "line-%02u-%d", l + 1, pass);
                e.id = id;
                e.title = "Sing the line";
                e.beat = beats[pass];
                const auto words = syllables(kLines[l]);
                const int* shape = kShapes[(l + pass) % 6];
                float at = e.leadIn();
                for (size_t i = 0; i < words.size(); i++)
                {
                    const float length = e.beat * (i + 1 == words.size() ? 3.0f : 1.0f);
                    e.notes.push_back({ at, length, root + keys[pass] + shape[i % 8], words[i].first, words[i].second });
                    at += length;
                }
                out.push_back(std::move(e));
            }
        return out;
    }

    std::vector<float> toneSound(float key, float seconds)
    {
        std::vector<float> out(static_cast<size_t>(std::max(0.0f, seconds) * kRate), 0.0f);
        const double hz = 440 * std::pow(2.0, (key - 69) / 12.0), twoPi = 6.283185307179586;
        for (size_t i = 0; i < out.size(); i++)
        {
            const float edge = std::min(1.0f, std::min(i, out.size() - i) / (kRate * 0.03f));
            const double t = static_cast<double>(i) / kRate;
            out[i] = static_cast<float>(edge * 0.14 * (std::sin(twoPi * hz * t) + 0.35 * std::sin(twoPi * 2 * hz * t) + 0.15 * std::sin(twoPi * 3 * hz * t)));
        }
        return out;
    }

    std::vector<float> guideSound(const Exercise& e, bool clicks, bool notes)
    {
        std::vector<float> out(static_cast<size_t>(e.length() * kRate), 0.0f);
        const double twoPi = 6.283185307179586;
        for (int beat = 0; clicks && beat < 4; beat++)
        {
            const size_t from = static_cast<size_t>(beat * e.beat * kRate);
            for (size_t i = 0; i < kRate / 40 && from + i < out.size(); i++)
                out[from + i] += static_cast<float>(0.25 * std::sin(twoPi * (beat ? 1000 : 1500) * i / kRate) * std::exp(-static_cast<double>(i) / (kRate / 200)));
        }
        for (const SungNote& n : e.notes)
        {
            if (!notes) break;
            const double hz = 440 * std::pow(2.0, (n.key - 69) / 12.0);
            const size_t from = static_cast<size_t>(n.start * kRate), count = static_cast<size_t>(n.length * kRate);
            for (size_t i = 0; i < count && from + i < out.size(); i++)
            {
                const float edge = std::min(1.0f, std::min(i, count - i) / (kRate * 0.02f));
                const double t = static_cast<double>(i) / kRate;
                out[from + i] += static_cast<float>(edge * 0.14 * (std::sin(twoPi * hz * t) + 0.35 * std::sin(twoPi * 2 * hz * t) + 0.15 * std::sin(twoPi * 3 * hz * t)));
            }
        }
        return out;
    }

    std::vector<short> tuneTake(const Exercise& e, const std::vector<short>& take)
    {
        std::vector<float> pitch, ratio;
        float shift = 0;
        bool singing = false;
        for (size_t at = 0; at < take.size(); at += kPitchHop)
        {
            const float hz = pitchAt(take, at), t = static_cast<float>(at) / kRate - 0.15f;    // as late as a singer is
            pitch.push_back(hz);
            if (hz > 0 && !e.notes.empty())
            {
                // The note of the moment, or the one last begun.
                const SungNote* meant = &e.notes[0];
                for (const SungNote& n : e.notes)
                    if (t >= n.start - 0.05f) meant = &n;
                float off = meant->key - (69 + 12 * std::log2(hz / 440));
                off -= 12 * std::floor(off / 12 + 0.5f);
                shift = singing ? shift + (off - shift) * 0.35f : off;     // at once as a voice begins, then smoothly
            }
            singing = hz > 0;
            ratio.push_back(std::pow(2.0f, shift / 12));
        }
        std::vector<short> out = shiftPitch(take, pitch, ratio);
        int top = 0;
        for (short s : out) top = std::max(top, std::abs(static_cast<int>(s)));
        // Up to -1 dB, but no more than 20 times: an empty take's hiss is left as it is.
        const float gain = top > 300 ? std::min(20.0f, 0.89f * 32767 / top) : 1.0f;
        if (gain > 1)
            for (short& s : out) s = static_cast<short>(s * gain);
        return out;
    }

    TakeReport lookAtTake(const Exercise& e, const std::vector<short>& take)
    {
        TakeReport r;
        constexpr size_t kWindow = kRate / 10;
        const size_t lead = std::min(take.size(), static_cast<size_t>(e.leadIn() * kRate));
        auto rms = [&](size_t from, size_t count) {
            double sum = 0;
            for (size_t i = from; i < from + count && i < take.size(); i++) sum += static_cast<double>(take[i]) * take[i];
            return std::sqrt(sum / std::max<size_t>(1, count)) / 32768.0;
        };
        int top = 0;
        for (short s : take) top = std::max(top, std::abs(static_cast<int>(s)));
        r.peak = decibels(top / 32768.0);
        // The room: the quietest tenth of a second before the singing, between the count's clicks.
        double quiet = 1;
        for (size_t at = 0; at + kWindow <= lead; at += kWindow) quiet = std::min(quiet, rms(at, kWindow));
        r.noise = lead >= kWindow ? decibels(quiet) : -90.0f;
        // The singing: the windows after it that are well over the room.
        double sum = 0;
        int windows = 0;
        bool begun = false;
        for (size_t at = lead > kWindow * 3 ? lead - kWindow * 3 : 0; at + kWindow / 4 <= take.size(); at += kWindow / 4)
        {
            const double v = rms(at, kWindow / 4);
            if (decibels(v) < std::max(-45.0f, r.noise + 15)) continue;
            if (!begun && !e.notes.empty()) r.late = static_cast<float>(at) / kRate - e.notes[0].start;
            begun = true;
            sum += v * v;
            windows++;
        }
        r.loud = windows ? decibels(std::sqrt(sum / windows)) : -90.0f;

        std::vector<float> errors;
        for (const SungNote& n : e.notes)
        {
            // A little late: the sound's way out and back, and the singer's.
            const float from = n.start + n.length * 0.3f + 0.15f, to = n.start + n.length * 0.9f + 0.15f;
            for (float t = from; t < to; t += 0.05f)
            {
                const float hz = pitchAt(take, static_cast<size_t>(t * kRate));
                if (hz <= 0) continue;
                float off = 69 + 12 * std::log2(hz / 440) - n.key;
                off -= 12 * std::floor(off / 12 + 0.5f);
                errors.push_back(std::fabs(off));
            }
        }
        for (size_t at = lead; at + 4096 < take.size(); at += 2400)
            if (pitchAt(take, at) > 0) r.sung += 0.05f;
        if (!errors.empty())
        {
            std::nth_element(errors.begin(), errors.begin() + errors.size() / 2, errors.end());
            r.off = errors[errors.size() / 2];
        }
        float asked = 0;
        for (const SungNote& n : e.notes) asked += n.length;

        if (!windows || r.sung < asked * 0.25f) r.says = "No singing was heard. Is the right microphone chosen in Windows?";
        else if (r.peak > -0.3f) r.says = "Too loud: it clipped. Turn the microphone down or move back.";
        else if (r.loud < -36) r.says = "Very quiet. Turn the microphone up or move closer.";
        else if (r.loud - r.noise < 25) r.says = "The room is noisy behind your voice. Find a quieter spot, or stop fans and music.";
        else if (r.off > 1.5f) r.says = "Quite far from the notes. Listen to the guide and try again.";
        else
        {
            r.good = true;
            r.says = "Good take.";
        }
        return r;
    }

    std::string voicesFolder()
    {
        wchar_t set[1024] = {};
        if (GetEnvironmentVariableW(L"NEXGEN_STUDIO_VOICES", set, 1023)) return narrow(set);
        PWSTR documents = nullptr;
        std::string out = ".";
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) out = narrow(documents);
        CoTaskMemFree(documents);
        return out + "\\Nexgen Studio\\voices";
    }

    std::vector<std::string> voiceNames()
    {
        std::vector<std::string> out;
        const std::string root = voicesFolder();
        WIN32_FIND_DATAW found;
        const HANDLE h = FindFirstFileW(wide(root + "\\*").c_str(), &found);
        if (h == INVALID_HANDLE_VALUE) return out;
        do
        {
            const std::string name = narrow(found.cFileName);
            std::string text;
            if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && name[0] != '.' && readWhole(root + "\\" + name + "\\voice.json", text)) out.push_back(name);
        } while (FindNextFileW(h, &found));
        FindClose(h);
        return out;
    }

    std::string voiceFileName(const std::string& name)
    {
        std::string out;
        for (char c : name)
            if (isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_') out += c;
        while (!out.empty() && out.front() == ' ') out.erase(out.begin());
        while (!out.empty() && out.back() == ' ') out.pop_back();
        return out.substr(0, 40);
    }

    bool makeVoice(VoiceSet& voice, const std::string& name, int range, bool agreed, std::string& why)
    {
        const std::string safe = voiceFileName(name);
        if (safe.empty()) { why = "Give the voice a name."; return false; }
        if (!agreed) { why = "A voice is only learned from its own singer, or one who has agreed in writing: tick the box."; return false; }
        const std::string folder = voicesFolder() + "\\" + safe;
        std::string there;
        if (readWhole(folder + "\\voice.json", there)) { why = "There is a voice of that name already."; return false; }
        folders(folder + "\\takes");
        char day[16] = {};
        const std::time_t now = std::time(nullptr);
        std::tm local = {};
        localtime_s(&local, &now);
        std::strftime(day, sizeof(day), "%Y-%m-%d", &local);
        const std::string text = "{\"name\":" + quoted(safe) + ",\"range\":" + std::to_string(range)
            + ",\"agreed\":\"The singer is the person recording, or has agreed in writing to their voice being learned.\",\"made\":\"" + day + "\"}\n";
        if (!writeWhole(folder + "\\voice.json", text)) { why = "cannot write " + folder; return false; }
        voice = { safe, folder, range };
        return true;
    }

    bool openVoice(VoiceSet& voice, const std::string& name, std::string& why)
    {
        const std::string folder = voicesFolder() + "\\" + name;
        std::string text, error;
        nx::JsonValue root;
        if (!readWhole(folder + "\\voice.json", text) || !root.parse(text.data(), text.size(), error)) { why = "cannot read the voice " + name; return false; }
        const nx::JsonValue* range = root.find("range");
        voice = { name, folder, range ? static_cast<int>(range->number()) : 1 };
        folders(folder + "\\takes");
        return true;
    }

    bool saveTake(const VoiceSet& voice, const Exercise& e, const std::vector<short>& take, const TakeReport& r, std::string& why)
    {
        std::string wav;
        auto put = [&](u32 v, int bytes) { for (int i = 0; i < bytes; i++) wav += static_cast<char>(v >> (i * 8)); };
        const u32 size = static_cast<u32>(take.size() * 2);
        wav += "RIFF"; put(36 + size, 4); wav += "WAVEfmt "; put(16, 4); put(1, 2); put(1, 2); put(kRate, 4); put(kRate * 2, 4); put(2, 2); put(16, 2);
        wav += "data"; put(size, 4);
        wav.append(reinterpret_cast<const char*>(take.data()), size);

        auto num = [](float v) { char t[32]; snprintf(t, sizeof(t), "%.4f", v); return std::string(t); };
        std::string text = "{\"id\":" + quoted(e.id) + ",\"rate\":" + std::to_string(kRate) + ",\"sung\":" + num(r.sung) + ",\"good\":" + (r.good ? "true" : "false")
            + ",\"peak\":" + num(r.peak) + ",\"loud\":" + num(r.loud) + ",\"noise\":" + num(r.noise) + ",\"off\":" + num(r.off) + ",\"late\":" + num(r.late) + ",\"notes\":[";
        for (size_t i = 0; i < e.notes.size(); i++)
        {
            const SungNote& n = e.notes[i];
            text += (i ? ",{" : "{") + std::string("\"start\":") + num(n.start) + ",\"length\":" + num(n.length) + ",\"key\":" + num(n.key)
                + ",\"text\":" + quoted(n.text) + ",\"phones\":" + quoted(n.phones) + "}";
        }
        if (!writeWhole(takePath(voice, e) + ".wav", wav) || !writeWhole(takePath(voice, e) + ".json", text + "]}\n")) { why = "cannot write the take"; return false; }
        return true;
    }

    float keptTake(const VoiceSet& voice, const Exercise& e)
    {
        std::string text, error;
        nx::JsonValue root;
        if (!readWhole(takePath(voice, e) + ".json", text) || !root.parse(text.data(), text.size(), error)) return -1;
        const nx::JsonValue* sung = root.find("sung");
        return sung ? static_cast<float>(sung->number()) : 0;
    }

    bool readTake(const VoiceSet& voice, const Exercise& e, std::vector<short>& into)
    {
        std::string why;
        return readAudio(takePath(voice, e) + ".wav", into, why);
    }
}
