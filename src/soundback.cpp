// soundback.cpp -- see soundback.h
#include "soundback.h"
#include "game.h"
#include "patch.h"

typedef void (__fastcall *SoundFn)(void *sampleManager);	// thiscall with no arguments
typedef int (__cdecl *BeginUpdateFn)(void);
static SoundFn releaseOrig, reacquireOrig;
static BeginUpdateFn beginUpdateOrig;
static void *closed;	// the sample manager while its sound is closed

static void __fastcall
ReleaseHook(void *sampleManager)
{
	if(closed) return;
	closed = sampleManager;
	releaseOrig(sampleManager);
}

static void __fastcall
ReacquireHook(void *sampleManager)
{
	if(!closed) return;	// the flag was put down by FocusKeep at the end of a session: nothing was closed
	closed = nullptr;
	reacquireOrig(sampleManager);
}

static int __cdecl
BeginUpdateHook(void)
{
	int drawn = beginUpdateOrig();
	if(drawn && closed){
		ReacquireHook(closed);
		Log("[COOP] the screen is back: the sound is open again");
	}
	return drawn;
}

void
SoundBackHooks(uintptr_t release, size_t releaseLen, uintptr_t reacquire, uintptr_t beginUpdate)
{
	patch::Begin("fix: no sound effects after switching windows");
	releaseOrig = (SoundFn)patch::Hook(release, (const void *)ReleaseHook, releaseLen);
	reacquireOrig = (SoundFn)patch::Hook(reacquire, (const void *)ReacquireHook, 10);
	beginUpdateOrig = (BeginUpdateFn)patch::Hook(beginUpdate, (const void *)BeginUpdateHook, 5);
	patch::End();
}
