// modelfile.cpp -- see modelfile.h
#include <windows.h>
#include <string>
#include "modelfile.h"
#include "game.h"
#include "patch.h"
#include "win.h"

enum { STREAM_MEMORY = 3, STREAM_READ = 1 };	// RwStreamType, RwStreamAccessType
enum { OPEN_ATOMIC, OPEN_CLUMP, OPEN_MARKER, OPENS };
struct StreamMemory {	// RwMemory
	uint8_t *start;
	uint32_t size;
};
typedef void *(__cdecl *StreamOpenFn)(int type, int access, const void *from);
static StreamOpenFn streamOpen;
static StreamOpenFn openOrig[OPENS];	// each call's own: another mod may sit on one of them alone
static const char *const *neededModels;

static void *
EmptyStream(void)
{
	static uint8_t nothing[4];	// style-ok: function-static, the stream keeps the pointer
	StreamMemory memory = { nothing, 0 };
	return streamOpen(STREAM_MEMORY, STREAM_READ, &memory);
}

static bool
IsNeeded(const std::string &file)
{
	size_t slash = file.find_last_of("\\/");
	std::string name = file.substr(slash == std::string::npos ? 0 : slash + 1);
	name = name.substr(0, name.find('.'));
	for(const char *const *n = neededModels; *n; n++) if(!_stricmp(*n, name.c_str())) return true;
	return false;
}

static void
EndWithMessage(const std::string &file)
{
	HWND window = GetActiveWindow();
	if(window) ShowWindow(window, SW_MINIMIZE);	// a full screen game would cover the message
	std::wstring text = WinWide("The game cannot open one of its model files and has to close:\n\n" + file + "\n\nThe file is missing, or another"
		" program is using it. Put the file back (a mod may have replaced or removed it), or install the game again.");
	MessageBoxW(nullptr, text.c_str(), WinWide(std::string(gameInfo.name) + " co-op").c_str(), MB_OK | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
	Log("[COOP] process exits normally");	// ExitProcess skips the atexit line
	ExitProcess(0);
}

template<int WHICH> static void *__cdecl
OpenHook(int type, int access, const void *from)
{
	void *stream = openOrig[WHICH](type, access, from);
	if(stream) return stream;
	DWORD error = GetLastError();
	std::string file = (const char *)from;
	file.erase(file.find_last_not_of(' ') + 1);	// the line's end, which the game reads as a space
	bool needed = WHICH == OPEN_MARKER || IsNeeded(file);
	Log("[COOP] model file \"%s\" cannot be opened (Windows error %lu): %s", file.c_str(), error,
		needed ? "the game cannot run without it and ends" : "skipped");
	if(needed) EndWithMessage(file);
	return EmptyStream();
}

void
ModelFileHooks(const ModelFileSites &sites, const char *const *needed)
{
	neededModels = needed;
	streamOpen = (StreamOpenFn)sites.streamOpen;
	patch::Begin("fix: model file that cannot be opened");
	openOrig[OPEN_ATOMIC] = (StreamOpenFn)patch::Call(sites.atomic, (const void *)OpenHook<OPEN_ATOMIC>);
	openOrig[OPEN_CLUMP] = (StreamOpenFn)patch::Call(sites.clump, (const void *)OpenHook<OPEN_CLUMP>);
	openOrig[OPEN_MARKER] = (StreamOpenFn)patch::Call(sites.marker, (const void *)OpenHook<OPEN_MARKER>);
	patch::End();
}
