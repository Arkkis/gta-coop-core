#pragma once
#include <string>

// From DllMain before anything else, in an exe this plugin is not for (main.cpp ExeBuild, its name; log: coop-asi.log's path): one line in
// the log and the window before the game's first one, nothing more. False: nothing to show, DllMain answers it and the plugin is unloaded.
bool CoopOffWrongExe(int build, const char *buildName, const char *log);
// From DllMain, once it is known whether the hooks went in (GameHooks' answer). Co-op on: forgets what "Don't show again" hid; off,
// another mod is in the way: says so in the log and has the window shown.
void CoopOffStart(bool on, const char *buildName);
// why co-op was off in the session of this log, in a sentence or two; empty: it was on
std::string CoopOffFromLog(const std::string &log);
