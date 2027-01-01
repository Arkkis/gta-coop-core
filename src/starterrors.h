// The errors other modules raise before the game's first frame, in the log with the module's name.
#pragma once
#include <windows.h>

void StartErrorsOn(void);	// once, as the plugin loads
void StartErrorSeen(const EXCEPTION_POINTERS *e);	// each first-chance exception before the first frame
