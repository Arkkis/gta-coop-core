// The errors other modules raise before the game's first frame. One that nobody catches ends the game with an exit code alone (0xE06D7363: some
// C++ error), and the crash log leaves faults inside other modules to a filter set only as a game starts. Each is said here as it is
// raised, caught or not: the last one in a log that ends before the menu is the one that ended the game.
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "starterrors.h"
#include "game.h"

enum { CPP_ERROR = 0xE06D7363, MAX_SAID = 16, MAX_ON_STACK = 6, STACK_WORDS = 1024 };

static bool
Readable(DWORD at, DWORD size)
{
	MEMORY_BASIC_INFORMATION mi;
	return at && VirtualQuery((void *)at, &mi, sizeof(mi)) && mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS))
		&& at + size <= (DWORD)mi.BaseAddress + mi.RegionSize;
}

// the text at an address, its length within `size` and its characters printable ("" if it is none)
static void
ReadText(DWORD at, char *out, int size)
{
	int n = 0;
	for(; n < size - 1 && Readable(at + n, 1); n++){
		unsigned char c = *(unsigned char *)(at + n);
		if(c == 0) break;
		out[n] = c < 32 ? ' ' : c;
	}
	out[n] = 0;
}

// "name.asi+offset" of a code address; false (and the address alone) when no module holds it. `ours`: neither the exe nor of Windows
static bool
ModuleAt(DWORD at, char *out, int size, bool *ours)
{
	HMODULE mod = nullptr;
	char path[MAX_PATH], win[MAX_PATH];
	*ours = false;
	snprintf(out, size, "%08lx", at);
	if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)at, &mod)
		|| !GetModuleFileNameA(mod, path, sizeof(path))) return false;
	UINT winLen = GetWindowsDirectoryA(win, sizeof(win));
	*ours = mod != GetModuleHandleA(nullptr) && !(winLen && !_strnicmp(path, win, winLen));
	const char *slash = strrchr(path, '\\');
	snprintf(out, size, "%s+%lx", slash ? slash + 1 : path, at - (DWORD)mod);
	return true;
}

// what a C++ error is, from the tables the compiler leaves beside the throw: its type, and the text of a std::exception
static void
DescribeCppError(const EXCEPTION_RECORD *r, char *out, int size)
{
	*out = 0;
	if(r->NumberParameters < 3) return;
	DWORD object = r->ExceptionInformation[1], info = r->ExceptionInformation[2];	// _ThrowInfo: its 4th word lists the types it is caught as
	if(!Readable(info, 16)) return;
	DWORD types = ((DWORD *)info)[3];
	if(!Readable(types, 4)) return;
	char first[128] = "", what[200] = "";
	int count = *(int *)types;
	for(int i = 0; i < count && i < 8 && Readable(types + 4 + 4*i, 4); i++){
		DWORD type = ((DWORD *)types)[1 + i];
		if(!Readable(type, 8) || !Readable(((DWORD *)type)[1], 9)) continue;
		char name[128];
		ReadText(((DWORD *)type)[1] + 8, name, sizeof(name));	// the name in a type_info, decorated
		if(!*first) snprintf(first, sizeof(first), "%s", name);
		if(!strcmp(name, ".?AVexception@std@@") && Readable(object + 4, 4)) ReadText(((DWORD *)object)[1], what, sizeof(what));
	}
	snprintf(out, size, " %s%s%s%s", first, *what ? " \"" : "", what, *what ? "\"" : "");
}

static void
Describe(const EXCEPTION_POINTERS *e, char *out, int size)
{
	const EXCEPTION_RECORD *r = e->ExceptionRecord;
	bool cpp = r->ExceptionCode == CPP_ERROR, ours;
	char where[MAX_PATH + 16], what[360] = "";
	// a C++ error is raised inside Windows: the module that threw it is the one that holds its tables
	DWORD at = cpp && r->NumberParameters >= 3 && r->ExceptionInformation[2] ? r->ExceptionInformation[2] : (DWORD)r->ExceptionAddress;
	ModuleAt(at, where, sizeof(where), &ours);
	if(cpp) DescribeCppError(r, what, sizeof(what));
	int n = snprintf(out, size, "%s %08lx%s from %s, on the stack:", cpp ? "C++ error" : "fault", r->ExceptionCode, what, where);
	if(n < 0 || n >= size) return;
	// a library's own throw (bad_alloc, a filesystem error) names the library: the mods among the callers say who asked for it
	char last[MAX_PATH + 16] = "";
	int found = 0;
	DWORD sp = e->ContextRecord->Esp;
	for(int i = 0; i < STACK_WORDS && found < MAX_ON_STACK && Readable(sp + 4*i, 4); i++){
		DWORD word = ((DWORD *)sp)[i];
		if(word < 0x10000 || !AfterCall(word) || !ModuleAt(word, where, sizeof(where), &ours) || !ours || !strcmp(where, last)) continue;
		snprintf(last, sizeof(last), "%s", where);
		int w = snprintf(out + n, size - n, " %s", where);
		if(w < 0 || w >= size - n) return;
		n += w;
		found++;
	}
	if(found == 0) snprintf(out + n, size - n, " no mod");
}

static char text[1200];	// (a stack that just overflowed has no room for it)
static volatile LONG busy;
static DWORD said[MAX_SAID];	// where each said one came from
static int saidCount;

void
StartErrorSeen(const EXCEPTION_POINTERS *e)
{
	if(saidCount >= MAX_SAID || InterlockedExchange(&busy, 1)) return;
	const EXCEPTION_RECORD *r = e->ExceptionRecord;
	DWORD key = r->ExceptionCode == CPP_ERROR && r->NumberParameters >= 3 ? r->ExceptionInformation[2] : (DWORD)r->ExceptionAddress;
	bool known = false;
	for(int i = 0; i < saidCount; i++) known |= said[i] == key;
	if(!known){
		said[saidCount++] = key;
		Describe(e, text, sizeof(text));
		Log("[COOP] error before the menu (may be caught): %s", text);
		fflush(stdout);
	}
	InterlockedExchange(&busy, 0);
}

static LPTOP_LEVEL_EXCEPTION_FILTER filterBefore;
static LONG WINAPI
StartErrorUncaught(EXCEPTION_POINTERS *e)
{
	if(!InterlockedExchange(&busy, 1)){
		Describe(e, text, sizeof(text));
		Log("[COOP] CRASH nobody caught this: %s", text);
		fflush(stdout);
		InterlockedExchange(&busy, 0);
	}
	return filterBefore ? filterBefore(e) : EXCEPTION_CONTINUE_SEARCH;
}

void
StartErrorsOn(void)
{
	filterBefore = SetUnhandledExceptionFilter(StartErrorUncaught);	// until CoopCrashInit sets its own, or another mod does
}
