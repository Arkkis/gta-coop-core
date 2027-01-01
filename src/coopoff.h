#pragma once
#include <string>

// From DllMain, once it is known whether the hooks went in: GameHooks' answer for this build (main.cpp ExeBuild, its name). Co-op on:
// forgets what "Don't show again" hid; off: says why in the log and has the window shown before the game's first one.
void CoopOffStart(bool on, int build, const char *buildName);
// why co-op was off in the session of this log, in a sentence or two; empty: it was on
std::string CoopOffFromLog(const std::string &log);
