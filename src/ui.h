// The window: the toolbar, the tracks, the arrangement and the effects.
#pragma once

#include <string>

namespace studio
{
    // open: a song or file to start with. shot: a BMP to draw the window into after a few frames, then end.
    int runWindow(const std::string& open, const std::string& shot, const std::string& script = "");
}
