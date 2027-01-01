#include "singer.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>

#include "compose.h"
#include "engine.h"
#include "vocal.h"
#include "base/json_value.h"

namespace studio
{
    namespace
    {
        std::mutex g_said;
        std::string g_problem, g_remark;

        std::wstring wide(const std::string& s)
        {
            const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
            std::wstring out(static_cast<size_t>(n), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
            return out;
        }

        std::string narrow(const wchar_t* s)
        {
            const int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
            std::string out(static_cast<size_t>(std::max(1, n)) - 1, '\0');
            WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
            return out;
        }

        std::string variable(const wchar_t* name)
        {
            wchar_t set[1024] = {};
            const DWORD n = GetEnvironmentVariableW(name, set, 1023);
            return n && n < 1023 ? narrow(set) : std::string();
        }

        bool isFile(const std::string& path)
        {
            const DWORD a = GetFileAttributesW(wide(path).c_str());
            return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
        }

        std::string singersFolder()
        {
            PWSTR documents = nullptr;
            std::string out = ".";
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) out = narrow(documents);
            CoTaskMemFree(documents);
            return out + "\\Nexgen Studio\\singers";
        }

        // Beside the program.
        std::string helper(const std::string& singer)
        {
            wchar_t path[1024] = {};
            GetModuleFileNameW(nullptr, path, 1023);
            std::string out = narrow(path);
            return out.substr(0, out.find_last_of("\\/")) + "\\singer\\" + singer + ".py";
        }

        // Python, unseen, what it prints gathered. Its exit code, or -1 if it would not start or never ended.
        int runPython(const std::string& arguments, std::string& said)
        {
            SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
            HANDLE from = nullptr, to = nullptr;
            if (!CreatePipe(&from, &to, &inherit, 1 << 20)) return -1;
            SetHandleInformation(from, HANDLE_FLAG_INHERIT, 0);
            std::string python = variable(L"NEXGEN_STUDIO_PYTHON");
            if (python.empty()) python = "python";
            std::wstring line = wide("\"" + python + "\" -P -B " + arguments);
            STARTUPINFOW start{};
            start.cb = sizeof(start);
            start.dwFlags = STARTF_USESTDHANDLES;
            start.hStdOutput = start.hStdError = to;
            PROCESS_INFORMATION made{};
            const BOOL ran = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &made);
            CloseHandle(to);
            if (!ran)
            {
                CloseHandle(from);
                said = "Python would not start: the singer needs Python 3 with numpy, scipy and onnxruntime";
                return -1;
            }
            const ULONGLONG until = GetTickCount64() + 20 * 60 * 1000;
            bool ended = false;
            while (!ended && GetTickCount64() < until)
            {
                ended = WaitForSingleObject(made.hProcess, 50) == WAIT_OBJECT_0;
                for (DWORD waiting = 0; PeekNamedPipe(from, nullptr, 0, nullptr, &waiting, nullptr) && waiting;)
                {
                    char buffer[4096];
                    DWORD got = 0;
                    if (!ReadFile(from, buffer, std::min<DWORD>(waiting, sizeof(buffer)), &got, nullptr) || !got) break;
                    said.append(buffer, got);
                    waiting = 0;
                }
            }
            DWORD code = 1;
            if (ended) GetExitCodeProcess(made.hProcess, &code);
            else TerminateProcess(made.hProcess, 1);
            CloseHandle(made.hProcess);
            CloseHandle(made.hThread);
            CloseHandle(from);
            return ended ? static_cast<int>(code) : -1;
        }

        std::string lastLine(std::string s)
        {
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
            const size_t at = s.find_last_of('\n');
            return at == std::string::npos ? s : s.substr(at + 1);
        }

        bool fail(const std::string& why)
        {
            std::lock_guard<std::mutex> held(g_said);
            g_problem = why;
            return false;
        }
    }

    std::string singerDictionary() { return singersFolder() + "\\cmudict.dict"; }

    std::string singerWords()
    {
        const std::string folder = singersFolder().substr(0, singersFolder().find_last_of('\\'));
        CreateDirectoryW(wide(folder).c_str(), nullptr);
        const std::string path = folder + "\\words.txt";
        if (!isFile(path))
            writeWhole(path, "# Your song's words: a line to every two bars. Save, then press Sing in the Tune helper.\r\n"
                "[verse]\r\nI can feel the night alive\r\ncity lights are in your eyes\r\nhold my hand and do not go\r\nwe will dance till we can fly\r\n\r\n"
                "[chorus]\r\nhigher higher in the sky\r\ntake me up tonight\r\nnever never say goodbye\r\nyou and I will shine\r\n");
        return path;
    }

    int wordSyllables(const std::string& word)
    {
        static std::string dictionary;
        static std::once_flag read;
        std::call_once(read, [] {
            if (readWhole(singerDictionary(), dictionary)) dictionary.insert(0, "\n");
        });
        const size_t at = dictionary.find("\n" + word + " ");
        if (at == std::string::npos) return guessSyllables(word);
        // A vowel's sound is the one with a stress number.
        int count = 0;
        for (size_t i = at + 1; i < dictionary.size() && dictionary[i] != '\n' && dictionary[i] != '#'; i++)
            count += dictionary[i] >= '0' && dictionary[i] <= '2';
        return count ? count : guessSyllables(word);
    }

    std::string singerBank()
    {
        const auto holds = [](const std::string& folder) { return isFile(folder + "\\files\\acoustic.onnx"); };
        const std::string set = variable(L"NEXGEN_STUDIO_CHIAKI");
        if (!set.empty()) return holds(set) ? set : std::string();
        std::string named;
        if (readWhole(singersFolder() + "\\chiaki.txt", named))
        {
            named = named.substr(0, named.find_first_of("\r\n"));
            if (holds(named)) return named;
        }
        const std::string inside = singersFolder() + "\\Chiaki";
        return holds(inside) ? inside : std::string();
    }

    nx::u64 singerKey(const Song& song, const Track& track)
    {
        nx::u64 h = 1469598103934665603ull;
        auto add = [&](const void* data, size_t size) {
            const u8* p = static_cast<const u8*>(data);
            for (size_t i = 0; i < size; i++) h = (h ^ p[i]) * 1099511628211ull;
        };
        if (track.instrument < song.instruments.size())
        {
            const std::string& who = song.instruments[track.instrument].preset;
            add(who.c_str(), who.size() + 1);
        }
        for (const Tempo& tempo : song.tempo) add(&tempo, sizeof(tempo));
        add(&song.length, 4);
        for (const Note& n : track.notes)
        {
            add(&n.start, 4);
            add(&n.length, 4);
            add(&n.key, 4);
            add(n.lyric.c_str(), n.lyric.size() + 1);
        }
        return h | 1;
    }

    bool sing(const Song& song, const Track& track, std::vector<float>& stereo)
    {
        const size_t loop = static_cast<size_t>(std::max(1.0, std::floor(framesAt(song, song.length) + 0.5)));
        std::string notes;
        for (const Note& n : track.notes)
        {
            if (n.start >= song.length) continue;
            const double start = framesAt(song, n.start) / kRate;
            char numbers[128];
            snprintf(numbers, sizeof(numbers), "%s{\"start\":%.5f,\"length\":%.5f,\"key\":%.3f,\"lyric\":", notes.empty() ? "" : ",",
                start, framesAt(song, n.start + n.length) / kRate - start, n.key);
            notes += numbers;
            nx::jsonQuote(notes, n.lyric);
            notes += '}';
        }
        stereo.assign(loop * 2, 0.0f);
        if (notes.empty()) return true;

        const std::string bank = singerBank();
        if (bank.empty())
            return fail("CHiAKi's voicebank was not found: write its folder into " + singersFolder() + "\\chiaki.txt");
        // Only the singers there are: the name becomes a file's.
        const bool ours = track.instrument < song.instruments.size() && song.instruments[track.instrument].preset == "nexgen";
        const std::string script = helper(ours ? "nexgen" : "chiaki");
        if (!isFile(script)) return fail("the singer's script is missing: " + script);

        wchar_t temp[MAX_PATH + 1] = {};
        GetTempPathW(MAX_PATH, temp);
        const std::string folder = narrow(temp) + "nexgen-sing";
        CreateDirectoryW(wide(folder).c_str(), nullptr);
        const std::string mine = folder + "\\" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetCurrentThreadId());
        const std::string job = mine + ".json", wav = mine + ".wav";
        std::string json = "{\"bank\":";
        nx::jsonQuote(json, bank);
        json += ",\"dictionary\":";
        nx::jsonQuote(json, singersFolder());
        if (ours)
        {
            json += ",\"models\":";
            nx::jsonQuote(json, singersFolder() + "\\nexgen");
        }
        json += ",\"cache\":";
        nx::jsonQuote(json, folder);
        char length[64];
        snprintf(length, sizeof(length), ",\"seconds\":%.5f,\"notes\":[", static_cast<double>(loop) / kRate);
        json += length + notes + "]}";
        if (!writeWhole(job, json)) return fail("could not write " + job);

        std::string said, why;
        const int code = runPython("\"" + script + "\" \"" + job + "\" \"" + wav + "\"", said);
        std::vector<short> mono;
        const bool read = code == 0 && readAudio(wav, mono, why);
        DeleteFileW(wide(job).c_str());
        DeleteFileW(wide(wav).c_str());
        if (!read) return fail("the singer could not sing: " + (said.empty() ? why : lastLine(said)));
        for (size_t i = 0; i < mono.size() && i < loop; i++) stereo[i * 2] = stereo[i * 2 + 1] = mono[i] / 32768.0f;
        std::lock_guard<std::mutex> held(g_said);
        g_problem.clear();
        g_remark = lastLine(said);
        return true;
    }

    std::string singerProblem()
    {
        std::lock_guard<std::mutex> held(g_said);
        return g_problem;
    }

    std::string singerRemark()
    {
        std::lock_guard<std::mutex> held(g_said);
        return g_remark;
    }
}
