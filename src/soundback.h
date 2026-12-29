// soundback.h -- the game's sound effects after its screen was lost and came back during co-op.
//
// A frame that cannot draw (fullscreen, switched to another window) puts the focus flag down and closes the sound: the effects' output is
// noted and closed. The main loop opens it again when it puts the flag back up. During co-op FocusKeep (core.cpp) puts the flag up instead,
// so the next frame closed the sound a second time, over the note: music came back, the effects stayed silent until a restart.
// Here a closed sound is not closed again, and the first frame that can draw opens it.
#pragma once
#include <stddef.h>
#include <stdint.h>

// The game's cSampleManager::ReleaseDigitalHandle (whole instructions at its start: releaseLen bytes), ReacquireDigitalHandle (10) and
// psCameraBeginUpdate (5).
void SoundBackHooks(uintptr_t release, size_t releaseLen, uintptr_t reacquire, uintptr_t beginUpdate);
