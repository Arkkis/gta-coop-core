// textguard.cpp -- see textguard.h.
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <string.h>
#include "textguard.h"
#include "game.h"
#include "patch.h"
#include "../shared/coop_rules.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;

enum {
	TEXT_MAX = 4096,	// characters looked through: no text of the games is near it, so one without an end is cut there
	PAGE_SIZE = 4096,
	SHOWN_MAX = 80,	// characters a log line shows
	CALLERS_MAX = 8	// places said, once each
};

static int depth;	// guards alive: the font functions call each other
static DWORD textThread;	// the one that draws
static uint16_t clean[TEXT_MAX + 1];
static const void *saidCallers[CALLERS_MAX];
static int numSaid;

static struct {
	const char *function;	// nil: none yet
	const void *caller;
	char text[SHOWN_MAX + 1];
	int length;
	bool own;
} last;

static bool
InOwnImage(const void *at)
{
	const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)((const char *)&__ImageBase + __ImageBase.e_lfanew);
	return (uintptr_t)at - (uintptr_t)&__ImageBase < nt->OptionalHeader.SizeOfImage;
}

// "<module>+<offset>", or the address where no module is
static void
PlaceName(const void *at, char *out, size_t size)
{
	HMODULE mod = nullptr;
	char path[MAX_PATH];
	if(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)at, &mod)
		&& mod != GetModuleHandleA(nullptr) && GetModuleFileNameA(mod, path, sizeof(path))){
		path[sizeof(path) - 1] = 0;
		const char *slash = strrchr(path, '\\');
		snprintf(out, size, "%s+%x", slash ? slash + 1 : path, (unsigned)((uintptr_t)at - (uintptr_t)mod));
	}
	else snprintf(out, size, "%08x", (unsigned)(uintptr_t)at);
}

static void
Narrow(const uint16_t *text, int length, char *out)
{
	int n = length < SHOWN_MAX ? length : SHOWN_MAX;
	for(int i = 0; i < n; i++) out[i] = text[i] >= ' ' && text[i] < 127 ? (char)text[i] : '?';
	out[n] = 0;
}

static bool
Readable(const void *at)
{
	MEMORY_BASIC_INFORMATION mi;
	return VirtualQuery(at, &mi, sizeof(mi)) && mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS));
}

// CoopTextOpenCode over memory that may end before the text does: a new page is asked for first
static int
OpenCode(const uint16_t *text, int &length, bool &ended)
{
	int room = (int)((PAGE_SIZE - ((uintptr_t)text & (PAGE_SIZE - 1)))/sizeof(*text));
	for(;;){
		int open = CoopTextOpenCode(text, room, length);
		ended = length < room;
		if(ended || room >= TEXT_MAX || !Readable((const char *)text + room*sizeof(*text) + 1)) return open;
		room += PAGE_SIZE/sizeof(*text);
		if(room > TEXT_MAX) room = TEXT_MAX;
	}
}

static void
SayCleaned(const char *function, const void *caller, bool ended)
{
	for(int i = 0; i < numSaid; i++) if(saidCallers[i] == caller) return;
	if(numSaid == CALLERS_MAX) return;
	saidCallers[numSaid++] = caller;
	char place[MAX_PATH + 16];
	PlaceName(caller, place, sizeof(place));
	const char *what = ended ? "a ~ without its partner, drawn as a space" : "no end, cut";
	if(last.own) Log("[COOP] text guard: a text of co-op's own (%d characters) for %s from %s had %s", last.length, function, place, what);
	else Log("[COOP] text guard: a text for %s from %s had %s: \"%s\"", function, place, what, last.text);
}

TextGuard::TextGuard(uint16_t *&text, const char *function, const void *caller)
{
	if(depth++ || !text) return;
	int length;
	bool ended;
	int open = OpenCode(text, length, ended);
	last.function = function;
	last.caller = caller;
	last.length = length;
	last.own = InOwnImage(caller) || InOwnImage(text);
	if(!last.own) Narrow(text, length, last.text);
	if(open < 0 && ended) return;
	static const char *off = TestEnv("COOP_NOTEXTGUARD");	// test only: the crash it is there for
	if(off) return;
	SayCleaned(function, caller, ended);
	memcpy(clean, text, length*sizeof(*text));
	clean[length] = 0;
	if(open >= 0) clean[open] = ' ';
	text = clean;
}

TextGuard::~TextGuard()
{
	depth--;
}

bool
TextGuardInside(void)
{
	return depth > 0 && GetCurrentThreadId() == textThread;
}

bool
TextGuardLast(char *out, size_t size)
{
	if(!last.function) return false;
	char place[MAX_PATH + 16];
	PlaceName(last.caller, place, sizeof(place));
	const char *when = depth ? "in" : "after";	// in: the crash came while the font had it
	if(last.own) snprintf(out, size, "last text %s %s from %s: co-op's own, %d characters", when, last.function, place, last.length);
	else snprintf(out, size, "last text %s %s from %s, %d characters: \"%s\"", when, last.function, place, last.length, last.text);
	return true;
}

typedef void (__cdecl *PrintStringFn)(float x, float y, uint16_t *text);
static PrintStringFn printString;
static void __cdecl
PrintStringHook(float x, float y, uint16_t *text)
{
	TextGuard guard(text, "PrintString", _ReturnAddress());
	printString(x, y, text);
}

typedef float (__cdecl *StringWidthFn)(uint16_t *text, bool whole);
static StringWidthFn stringWidth;
static float __cdecl
StringWidthHook(uint16_t *text, bool whole)
{
	TextGuard guard(text, "GetStringWidth", _ReturnAddress());
	return stringWidth(text, whole);
}

void
TextGuardHooks(const TextGuardSites &sites)
{
	textThread = GetCurrentThreadId();
	patch::Begin("fix: text with an unclosed ~code~");
	printString = (PrintStringFn)patch::Detour(sites.printString, PrintStringHook, sites.printLen);
	stringWidth = (StringWidthFn)patch::Detour(sites.stringWidth, StringWidthHook, sites.widthLen);
	patch::End();
}
