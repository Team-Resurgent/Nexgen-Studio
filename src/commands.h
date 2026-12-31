// Everything that can be asked of a song, by name with JSON arguments: what the MCP server offers an AI, and what a
// script of commands (--run) does.
#pragma once

#include "song.h"

#include "base/json_value.h"

namespace studio
{
    struct Session
    {
        Song song;
        std::string path;     // the .nxsong it is, if it has been saved or opened

        // The song as it was before each change, and as it was before each undoing. The sounds themselves are shared.
        std::vector<Song> past, future;
        void remember();             // to be done before a change
        void keep(Song&& before);    // the same, of a copy taken before it
        bool step(bool back);        // undo, or redo; false when there is nothing to
    };

    struct Command
    {
        const char* name;
        const char* about;
        const char* schema;   // its arguments, as JSON Schema
    };
    extern const Command kCommands[];
    extern const u32 kCommandCount;

    // What it did, or why it couldn't (and false).
    bool runCommand(Session& session, const std::string& name, const nx::JsonValue& args, std::string& result);

    int runMcp();
    int runScript(const std::string& path);
}
