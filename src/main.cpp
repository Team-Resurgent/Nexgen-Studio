// Nexgen Studio: a music studio on the Nexgen engine.
//
//   nexgen-studio [song or module or MIDI file]   the window
//   nexgen-studio --selftest                      its own checks (ctest runs them)
//   nexgen-studio --mcp                           an MCP server on stdin and stdout, for an AI to make songs with
//   nexgen-studio --run script.json               the same commands from a file: [["open", {"path": "a.xm"}], ...]
//   nexgen-studio --export in out.ogg             open and export
//   nexgen-studio --plain in out.wav              a module as imported, nothing added: compare with cook music render
//   nexgen-studio [file] --shot window.bmp        a picture of the window
//   nexgen-studio [file] --input hand.txt         the window unseen, worked by a script of clicks and keys (ui.cpp)
#include "commands.h"
#include "engine.h"
#include "selftest.h"
#include "ui.h"

#include "base/log.h"

#include <windows.h>
#include <shellapi.h>

#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

// Buttons and dialogs as Windows draws them now, not as it did before XP.
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")


int main()
{
    // The command line as UTF-8.
    int count = 0;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> args;
    for (int i = 1; wide && i < count; i++)
    {
        const int n = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
        std::string s(n > 0 ? static_cast<size_t>(n - 1) : 0, '\0');
        if (n > 1) WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, s.data(), n, nullptr, nullptr);
        args.push_back(s);
    }
    LocalFree(wide);

    // The engine's messages go to stderr: stdout is the MCP server's.
    nx::setLogSink([](nx::LogLevel, const char* message) { fprintf(stderr, "%s\n", message); });

    if (args.size() == 1 && args[0] == "--selftest") return studio::runSelfTest();
    if (args.size() == 1 && args[0] == "--mcp") return studio::runMcp();
    if (args.size() == 2 && args[0] == "--run") return studio::runScript(args[1]);
    if (args.size() == 3 && (args[0] == "--export" || args[0] == "--plain"))
    {
        studio::Song song;
        std::string why;
        const std::string& in = args[1];
        const bool own = in.size() > 7 && in.compare(in.size() - 7, 7, ".nxsong") == 0;
        if (own ? !studio::loadSong(song, in, why) : !studio::importFile(song, in, "", why))
        {
            fprintf(stderr, "%s\n", why.c_str());
            return 1;
        }
        if (args[0] == "--plain")
        {
            return studio::writeWhole(args[2], studio::wavBytes(studio::renderPlain(song))) ? 0 : 1;
        }
        studio::Analysis a;
        if (!studio::exportFile(song, args[2], a, why))
        {
            fprintf(stderr, "%s\n", why.c_str());
            return 1;
        }
        printf("%s: %.1f s, %.1f LUFS, peak %.1f dB, seam %.4f\n", args[2].c_str(), studio::framesAt(song, song.length) / studio::kRate, a.lufs, a.peak, a.seam);
        return 0;
    }

    std::string open, shot, script;
    for (size_t i = 0; i < args.size(); i++)
    {
        if (args[i] == "--shot" && i + 1 < args.size()) shot = args[++i];
        else if (args[i] == "--input" && i + 1 < args.size()) script = args[++i];
        else if (args[i].compare(0, 2, "--") != 0) open = args[i];
        else
        {
            fprintf(stderr, "nexgen-studio [file] | --mcp | --run script.json | --export in out.ogg | --plain in out.wav\n");
            return 2;
        }
    }
    // Started by itself, not from a console: the console it was given goes.
    DWORD processes[2];
    if (shot.empty() && script.empty() && GetConsoleProcessList(processes, 2) == 1) FreeConsole();
    return studio::runWindow(open, shot, script);
}
