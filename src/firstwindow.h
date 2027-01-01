#pragma once
// The moment just before the game's first window opens: where co-op may show a window of its own (firstwindow.cpp).

// From DllMain, any number of times: hook the exe's import of CreateWindowExA. False: it could not be hooked, nothing will be shown.
bool FirstWindowHook(void);

// what is asked there, in this order
void UpdateAtFirstWindow(void);	// update.cpp: a newer release, which may know an exe this one does not
void CoopOffAtFirstWindow(void);	// coopoff.cpp: why co-op is off
