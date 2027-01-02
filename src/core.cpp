// core.cpp -- what every game's frame runs: the frame log and the test thread. No address and no engine class here (game.h).
#include "coop_transport.h"	// first: winsock2.h has to come before windows.h
#include <windows.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "game.h"
#include "starterrors.h"
#include "patch.h"
#include "textguard.h"

static int frames;
static DWORD mainThread;

void
CoreFrame(void)
{
	const float *pos = GamePlayerPos();
	frames++;
	if(frames == 1 || frames == 600) patch::Audit();	// a mod that hooked after us (its DllMain, or its own first frame)
	static DWORD last;	// the rate over the last 300 frames (a mod pack's cost; a test's frame-timed steps)
	if(frames == 1 || frames % 300 == 0){
		DWORD now = GetTickCount();
		if(frames == 1)
			Log("[COOP] frame %d, player at %.1f %.1f %.1f", frames, pos ? pos[0] : 0.0f, pos ? pos[1] : 0.0f, pos ? pos[2] : 0.0f);
		else
			Log("[COOP] frame %d, player at %.1f %.1f %.1f, %.1f fps",
				frames, pos ? pos[0] : 0.0f, pos ? pos[1] : 0.0f, pos ? pos[2] : 0.0f,
				(frames == 300 ? 299 : 300) * 1000.0f / (int)(now - last));
		last = now;
	}
}

// a message box holds the main thread in win32u: its title and texts say why
static BOOL CALLBACK
SayChild(HWND w, LPARAM)
{
	char t[400];
	if(GetWindowTextA(w, t, sizeof(t)) && t[0]) Log("[COOP] test:   text: %s", t);
	return TRUE;
}
static BOOL CALLBACK
SayWindow(HWND w, LPARAM)
{
	char t[200] = "";
	GetWindowTextA(w, t, sizeof(t));
	if(IsWindowVisible(w)){
		Log("[COOP] test: window: %s", t);
		EnumChildWindows(w, SayChild, 0);
	}
	return TRUE;
}

static bool AfterCall(DWORD r);

// The base address of this DLL's image (the one holding `inside`) and its size.
static DWORD
OwnImage(const void *inside, DWORD *size)
{
	MEMORY_BASIC_INFORMATION here;
	VirtualQuery(inside, &here, sizeof(here));
	DWORD base = (DWORD)here.AllocationBase;
	*size = ((IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew))->OptionalHeader.SizeOfImage;
	return base;
}

// The return addresses on the stack from `esp`, appended to `line` at `n`: exe addresses as they are, this image's (`me`, `meSize`) as
// asi+offset. A crash lists only words that follow a call (`onlyAfterCalls`: stale words fill a smashed stack); the sample lists all.
static int
AppendStackWords(char *line, int n, DWORD *esp, DWORD me, DWORD meSize, bool onlyAfterCalls)
{
	MEMORY_BASIC_INFORMATION mi;
	for(DWORD *sp = esp; n < 900 && VirtualQuery(sp, &mi, sizeof(mi)) && mi.State == MEM_COMMIT
		&& !(mi.Protect & PAGE_GUARD); sp++)
	{	// an address inside this DLL is printed as asi+offset (tools/asi-sym.py names it from the link map)
		if(*sp >= gameInfo.codeFrom + 5 && *sp < gameInfo.codeTo && *(unsigned char*)(*sp - 5) == 0xE8)
			n += sprintf(line + n, " %06lx", *sp);
		else if(*sp - me < meSize && (!onlyAfterCalls || AfterCall(*sp)))
			n += sprintf(line + n, " asi+%lx", *sp - me);	// style-ok: unbounded-text: n < 900 of 1024
	}
	return n;
}

// test only (COOP_WHERE=<ms>): where the main thread is at that time, its eip and the return addresses into the exe on its stack
static void
LogMainThread(void)
{
	HANDLE t = OpenThread(THREAD_ALL_ACCESS, FALSE, mainThread);
	if(!t) return;
	SuspendThread(t);
	CONTEXT c;
	c.ContextFlags = CONTEXT_CONTROL;
	char line[1024];
	bool got = GetThreadContext(t, &c) != 0;
	if(got){
		DWORD meSize, me = OwnImage((void*)LogMainThread, &meSize);
		int n = c.Eip - me < meSize ? sprintf(line, "[COOP] test: main thread at asi+%lx, stack:",
			c.Eip - me) : sprintf(line, "[COOP] test: main thread at %08lx, stack:", c.Eip);
		AppendStackWords(line, n, (DWORD*)c.Esp, me, meSize, false);
	}
	// the loader lock (GetModuleHandleExA) and the CRT's file lock (Log) only once it runs again: the suspended main thread may hold
	// either, and the watch waiting on it froze the game for good
	ResumeThread(t);
	CloseHandle(t);
	if(got){
		HMODULE m = nullptr;
		char mod[MAX_PATH] = "?";
		if(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)c.Eip, &m))
			GetModuleFileNameA(m, mod, sizeof(mod));
		Log("%s (eip in %s+%lx)", line, mod, c.Eip - (DWORD)m);
	}
	EnumThreadWindows(mainThread, SayWindow, 0);
}

// test only: a game on a display with no window manager never gets the focus, and the main loop waits for it
static DWORD WINAPI
TestWatch(LPVOID)
{
	int last = -1, ms = 0, whereSaid = 0;	// COOP_WHERE: three samples a second apart, a loop shows as different places
	for(;;){
		int s = *gameInfo.state;
		if(s != last){
			Log("[COOP] test: game state %d", s);
			last = s;
		}
		*gameInfo.foreground = 1;
		if((TestEnv("COOP_AUTOSTART") || TestEnv("COOP_MENUSTART")) && (s == gameInfo.movieStates[0] || s == gameInfo.movieStates[1]))
			InterlockedCompareExchange((LONG*)gameInfo.state, s + 1, s);	// the logo and intro movies end as on a key press
		Sleep(20);
		if(TestEnv("COOP_WHERE") && (ms += 20) >= atoi(TestEnv("COOP_WHERE"))){
			LogMainThread();
			ms -= 1000;
			if(++whereSaid == 3) ms = -1000000000;
		}
	}
}

// a crash: where, what it touched, the registers and the return addresses on the stack (exe addresses as they are, this DLL's as
// asi+offset for tools/asi-sym.py). First chance, so it is logged before the game's own "Unhandled exception" box holds the thread
// a return address: the bytes before it are a call (rel32, or an indirect call by register, [reg+disp8], [reg+disp32] or [abs])
bool
AfterCall(unsigned long r)
{
	MEMORY_BASIC_INFORMATION mi;
	if(!VirtualQuery((void*)(r - 6), &mi, sizeof(mi)) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
		return false;
	const unsigned char *b = (const unsigned char *)r;
	return b[-5] == 0xE8 || (b[-2] == 0xFF && ((b[-1] >> 3) & 7) == 2) || (b[-3] == 0xFF && ((b[-2] >> 3) & 7) == 2)
		|| (b[-6] == 0xFF && ((b[-5] >> 3) & 7) == 2);
}

// crash log: the pool an address lies in (" name[slot]+off free|used"), 0 chars if none. A pool is { entries, flags, size, ... }; a flag
// byte's top bit says free
int
CoreDescribePointer(unsigned long addr, char *out)
{
	for(int i = 0; i < gameInfo.numPools; i++){
		const GamePool &p = gameInfo.pools[i];
		unsigned long *pool = *(unsigned long **)p.at;
		if(!pool) continue;
		unsigned long off = addr - pool[0];
		int slot = off / p.size;
		if(off < pool[2] * p.size)
			return sprintf(out, " = %s[%d]+0x%lx %s", p.name, slot, off % p.size,
				((unsigned char *)pool[1])[slot] & 0x80 ? "free" : "used");
	}
	return 0;
}

static char crashLine[1024];
static char modPath[MAX_PATH];

static bool
IsFatalCrashCode(DWORD code)
{
	return code == 0xC000041Du || code == 0xC0000374u || code == 0xC0000409u || code == EXCEPTION_STACK_OVERFLOW;
}

static bool
IsCrashCode(DWORD code)
{
	return IsFatalCrashCode(code) || code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_ILLEGAL_INSTRUCTION
		|| code == EXCEPTION_INT_DIVIDE_BY_ZERO || code == EXCEPTION_PRIV_INSTRUCTION
		|| code == EXCEPTION_ARRAY_BOUNDS_EXCEEDED || code == EXCEPTION_INT_OVERFLOW
		|| code == EXCEPTION_IN_PAGE_ERROR;
}

// One crash is logged. Before the first frame a few: the exe's own start raises and catches one, which must not use up the real one's place.
enum { CRASHES_AT_START = 3 };
static volatile LONG crashesSaid;
static DWORD startCrashAt[CRASHES_AT_START];	// where those of the start were: the start raises one several times over, which counts once
static volatile DWORD beatAt;	// the hang watch's heartbeat: 0 before the first frame
// Logged crashes of the game's thread at an address in no module. Windows raises and catches such jumps itself (inside DirectDrawCreateEx, which
// Vice City calls as a game starts): a main loop that turns afterwards shows that somebody caught it, and CoreBeat says so (CRASH over).
enum { JUMPS_CAUGHT_MAX = 8 };	// after as many, one is left to the unhandled filter: a mod that lives by them would fill the log
static DWORD jumpAt[CRASHES_AT_START];
static int jumps, jumpsCaught;	// the game's thread only
static LONG
CrashLog(EXCEPTION_POINTERS *e)
{
	DWORD code = e->ExceptionRecord->ExceptionCode;
	if(!IsCrashCode(code)) return EXCEPTION_CONTINUE_SEARCH;
	for(int i = 0; !beatAt && i < crashesSaid && i < CRASHES_AT_START; i++)
		if(startCrashAt[i] == e->ContextRecord->Eip) return EXCEPTION_CONTINUE_SEARCH;
	LONG count = InterlockedIncrement(&crashesSaid);
	if(count > (beatAt ? 1 : CRASHES_AT_START)) return EXCEPTION_CONTINUE_SEARCH;
	if(!beatAt) startCrashAt[count - 1] = e->ContextRecord->Eip;
	MEMORY_BASIC_INFORMATION mi;
	DWORD meSize, me = OwnImage((void*)CrashLog, &meSize);
	DWORD exeSize, exe = OwnImage((void*)GetModuleHandleA(nullptr), &exeSize);
	CONTEXT *c = e->ContextRecord;
	char *line = crashLine;
	int n = snprintf(line, sizeof(crashLine), "[COOP] CRASH %08lx at ", code);
	if(c->Eip - me < meSize)
		n += snprintf(line + n, sizeof(crashLine) - n, "asi+%lx", c->Eip - me);
	else if(c->Eip - exe < exeSize)
		n += snprintf(line + n, sizeof(crashLine) - n, "%08lx", c->Eip);
	else{
		n += snprintf(line + n, sizeof(crashLine) - n, "%08lx", c->Eip);
		HMODULE mod = nullptr;
		if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)c->Eip, &mod)){
			if(GetCurrentThreadId() == mainThread && !IsFatalCrashCode(code) && jumps < CRASHES_AT_START) jumpAt[jumps++] = c->Eip;
		}else if(GetModuleFileNameA(mod, modPath, sizeof(modPath))){
			const char *slash = strrchr(modPath, '\\');
			int w = snprintf(line + n, sizeof(crashLine) - n, " (%s+%lx)", slash ? slash + 1 : modPath, c->Eip - (DWORD)mod);
			if(w > 0) n = n + w < (int)sizeof(crashLine) ? n + w : (int)sizeof(crashLine) - 1;
		}
	}
	if(code == EXCEPTION_ACCESS_VIOLATION){
		ULONG_PTR op = e->ExceptionRecord->ExceptionInformation[0];
		int w = snprintf(line + n, sizeof(crashLine) - n, " %s %08lx", op == 0 ? "reading" : op == 1 ? "writing" : "executing",
			(DWORD)e->ExceptionRecord->ExceptionInformation[1]);
		if(w > 0) n = n + w < (int)sizeof(crashLine) ? n + w : (int)sizeof(crashLine) - 1;
	}
	n += sprintf(line + n, " eax %lx ebx %lx ecx %lx edx %lx esi %lx edi %lx, stack:", c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi);
	n = AppendStackWords(line, n, (DWORD*)c->Esp, me, meSize, true);
	Log("%s", line);
	n = sprintf(line, "[COOP] CRASH raw stack:");	// every word from esp (a smashed frame: the stale return addresses above have no order)
	for(DWORD *sp = (DWORD*)c->Esp; n < 900 && sp < (DWORD*)c->Esp + 96 && VirtualQuery(sp, &mi, sizeof(mi)) && mi.State == MEM_COMMIT
		&& !(mi.Protect & PAGE_GUARD); sp++)
		n += *sp - me < meSize ? sprintf(line + n, " asi+%lx", *sp - me) : sprintf(line + n, " %lx", *sp);
	Log("%s", line);
	// the frame-pointer chain (built with /Oy-): exact callers where the stack scan above also lists stale return addresses
	n = sprintf(line, "[COOP] CRASH %s thread, esp %lx ebp %lx, frames:", GetCurrentThreadId() == mainThread ? "main" : "other", c->Esp,
		c->Ebp);
	for(DWORD *bp = (DWORD*)c->Ebp; n < 900 && bp && !((DWORD)bp & 3) && (DWORD)bp >= c->Esp && VirtualQuery(bp, &mi, sizeof(mi))
		&& mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)); bp = (DWORD*)bp[0]){
		DWORD r = bp[1];
		n += r - me < meSize ? sprintf(line + n, " asi+%lx", r - me) : sprintf(line + n, " %06lx", r);
		if((DWORD)bp[0] <= (DWORD)bp) break;
	}
	Log("%s", line);
	DWORD regs[] = { c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi };
	static const char *names[] = { "eax", "ebx", "ecx", "edx", "esi", "edi" };
	for(int i = 0; i < 6; i++){	// what each register points into, and the first words there
		n = sprintf(line, "[COOP] CRASH %s %lx", names[i], regs[i]);
		int had = CoreDescribePointer(regs[i], line + n);
		n += had;
		if(!VirtualQuery((void*)regs[i], &mi, sizeof(mi)) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS))
			|| regs[i] + 48 > (DWORD)mi.BaseAddress + mi.RegionSize){
			if(had) Log("%s", line);
			continue;
		}
		if(!had && regs[i] < gameInfo.codeTo) continue;
		n += sprintf(line + n, ":");
		for(int k = 0; k < 12; k++) n += sprintf(line + n, " %lx", ((DWORD*)regs[i])[k]);
		Log("%s", line);
	}
	n = snprintf(line, sizeof(crashLine), "[COOP] CRASH ");
	if(TextGuardLast(line + n, sizeof(crashLine) - n)) Log("%s", line);
	int fd = _fileno(stdout);
	if(fd >= 0) FlushFileBuffers((HANDLE)_get_osfhandle(fd));
	return EXCEPTION_CONTINUE_SEARCH;
}

// the hang watch (HangWatch): a main loop that has not turned for 20 s is said with where the main thread stands, and its
// return too. It waits for the first beat (CoreBeat, from the game's timer update in the game and in the menu loop).
static DWORD logCapAt;	// CoreBeat: when the log's size was last looked at
void LogCap(void);	// main.cpp
void
CoreBeat(void)
{
	DWORD t = GetTickCount();
	if(t - logCapAt >= 1000){
		logCapAt = t;
		LogCap();
	}
	if(!beatAt) crashesSaid = 0;
	beatAt = t ? t : 1;
	if(!jumps) return;
	for(int i = 0; i < jumps; i++) Log("[COOP] CRASH over at %08lx: the main loop turns again, somebody caught it", jumpAt[i]);
	jumpsCaught += jumps;
	jumps = 0;
	crashesSaid = 0;	// the next one is logged too
}
static DWORD WINAPI
HangWatch(LPVOID)
{
	DWORD since = 0, idleAt = 0;	// idleAt: when the main loop was last seen waiting for the focus (no frames, and no hang)
	for(int tick = 0;; tick++){
		Sleep(250);
		fflush(stdout);	// the log is buffered (main.cpp)
		if(tick % 4) continue;
		DWORD b = beatAt, now = GetTickCount();
		if(!b) continue;
		// a window in the background unlinked: the exe's own loop waits for a message (a quit from the taskbar then read as a freeze)
		if(!since && gameInfo.foreground && !*gameInfo.foreground){
			idleAt = now;
			continue;
		}
		if(!since && idleAt && (int32_t)(idleAt - b) > 0) b = idleAt;	// back in front: the wait was no hang
		if(!since && now - b > 20000){
			since = b;
			Log("[COOP] HANG: the main loop has not turned for %lu s (frozen, or one very long load); the main thread:", (now - b)/1000);
			LogMainThread();
		}
		else if(since && b != since){
			Log("[COOP] HANG over: the main loop turns again after %lu s", (b - since)/1000);
			since = 0;
		}
	}
}

// A co-op session runs on while its window is in the background. The exe's main loop stops while the focus flag (gameInfo.foreground,
// set by its window procedure) is down and waits for a message, so its frames, and with them every packet, stopped: a player who
// switched windows for 5 s (COOP_TIMEOUT_MS) dropped the link and came back beside the host. While the game's frame says a session is
// on (CoreKeepRunning), this thread raises the flag again and wakes the loop; when the session ends in the background it is put down.
static volatile bool keepRunning;
static bool
WindowInBackground(void)
{
	DWORD pid = 0;
	HWND w = GetForegroundWindow();
	if(w) GetWindowThreadProcessId(w, &pid);
	return pid != GetCurrentProcessId();
}
bool CoreInBackground(void) { return keepRunning && WindowInBackground(); }
void CoreKeepRunning(bool on) { keepRunning = on; }
enum { FOCUS_KEEP_POLL_MS = 20 };
static DWORD WINAPI
FocusKeep(LPVOID)
{
	bool raised = false;	// the flag is up because of this thread, not the window procedure
	for(;;){
		Sleep(FOCUS_KEEP_POLL_MS);
		if(keepRunning && !*gameInfo.foreground){
			*gameInfo.foreground = 1;
			PostThreadMessageA(mainThread, WM_NULL, 0, 0);	// the loop may sit in WaitMessage already
			if(!raised) Log("[COOP] the game window lost the focus during co-op: the game runs on in the background");
			raised = true;
		}else if(raised && !WindowInBackground()){
			raised = false;
			Log("[COOP] the game window has the focus again");
		}else if(raised && !keepRunning){
			raised = false;
			*gameInfo.foreground = 0;
			Log("[COOP] co-op ended with the game window in the background: the game waits for the focus as it does alone");
		}
	}
}

// Seen first, before any handler of the code that raised it: a fault in the exe, in this plugin, at an unmapped address, or a
// fatal exception Windows never passes to SetUnhandledExceptionFilter (0xC000041D, 0xC0000374, 0xC0000409, stack overflow) is logged
// here (the game's own handler, or another mod's, may end the process before CoopCrashInit's filter runs). Non-fatal faults inside
// another library are left to that filter: a library may raise and catch its own (on Windows the intro movie's decoder does at every
// start, and the log called that a crash and the crash watcher sent it as one). One while the font has a text (src/textguard.cpp) is said
// at once: it is a mod's own font, and GTA III's own error box comes before the filter.
static LONG WINAPI
CrashFirstChance(EXCEPTION_POINTERS *e)
{
	DWORD code = e->ExceptionRecord->ExceptionCode;
	if(!beatAt && code == 0xE06D7363) StartErrorSeen(e);	// a C++ error
	if(!IsCrashCode(code)) return EXCEPTION_CONTINUE_SEARCH;
	if(IsFatalCrashCode(code)) return CrashLog(e);
	DWORD meSize, me = OwnImage((void*)CrashLog, &meSize);
	DWORD exeSize, exe = OwnImage((void*)GetModuleHandleA(nullptr), &exeSize);
	DWORD eip = e->ContextRecord->Eip;
	HMODULE mod = nullptr;
	if(eip - me >= meSize && eip - exe >= exeSize
		&& GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)eip, &mod)){
		if(!beatAt) StartErrorSeen(e);
		if(beatAt && TextGuardInside()) return CrashLog(e);
		return EXCEPTION_CONTINUE_SEARCH;
	}
	if(eip - me >= meSize && eip - exe >= exeSize && jumpsCaught >= JUMPS_CAUGHT_MAX && GetCurrentThreadId() == mainThread)
		return EXCEPTION_CONTINUE_SEARCH;
	return CrashLog(e);
}

// The exe's menu puts the desktop cursor in the middle of its window (SetCursorPos, also from the menu's frame) whenever it believes it has
// the focus, and FocusKeep keeps that flag up while a session runs in the background: the cursor of the program the player switched to
// was pulled into the game's window. The exe's import of SetCursorPos is pointed here, which does nothing while in the background.
typedef BOOL (WINAPI *SetCursorPosFn)(int, int);
static SetCursorPosFn setCursorPosOrig;
static BOOL WINAPI
CursorPosKeep(int x, int y)
{
	if(CoreInBackground()) return TRUE;
	return setCursorPosOrig(x, y);
}
// The original window procedure passes WM_SYSCOMMAND on to DefWindowProc. SC_KEYMENU (Alt or F10: open the menu bar) then waits in there
// for the next key or click, although the window has no menu: the main thread stands still and the link times out. The exe's import of
// DefWindowProcA is pointed here, which drops that command.
// The window procedure leaves WM_CHAR and WM_MOUSEWHEEL to DefWindowProc too: the chat's typing is taken there (shared/coop_chat.cpp),
// as the keyboard layout makes it.
static bool typing, typedOpener;	// opener: the key that opened the chat may still be down, its repeats are not typed
static unsigned char typedChars[256];
static unsigned typedIn, typedOut;
static int typedWheel;
void
CoopTyping(bool on)
{
	typing = typedOpener = on;
	typedIn = typedOut = 0;
	typedWheel = 0;
}
static void
TypedPut(unsigned char c, LPARAM lp)
{
	if(!(lp & (1 << 30))) typedOpener = false;
	if(typedOpener || typedIn - typedOut == sizeof(typedChars)) return;
	typedChars[typedIn++ % sizeof(typedChars)] = c;
}
unsigned char CoopTypedChar(void) { return typedOut == typedIn ? 0 : typedChars[typedOut++ % sizeof(typedChars)]; }
int
CoopTypedWheel(void)
{
	int notches = typedWheel / WHEEL_DELTA;
	typedWheel -= notches * WHEEL_DELTA;
	return notches;
}
bool CoopKeyHeld(int vk) { return !CoreInBackground() && GetKeyState(vk) < 0; }
typedef LRESULT (WINAPI *DefWindowProcFn)(HWND, UINT, WPARAM, LPARAM);
static DefWindowProcFn defWindowProcOrig;
static LRESULT WINAPI
NoKeyMenu(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	if(msg == WM_SYSCOMMAND && (wp & 0xFFF0) == SC_KEYMENU) return 0;
	if(typing && msg == WM_CHAR) TypedPut((unsigned char)wp, lp);
	if(typing && msg == WM_MOUSEWHEEL) typedWheel += (short)HIWORD(wp);
	return defWindowProcOrig(w, msg, wp, lp);
}
// Points the exe's import <name> of user32.dll at <to>; the function it held goes to <orig> first.
static bool
User32Import(const char *name, void *to, void **orig)
{
	uint8_t *base = (uint8_t *)GetModuleHandleA(nullptr);
	IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	IMAGE_DATA_DIRECTORY &dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if(!dir.VirtualAddress) return false;
	for(IMAGE_IMPORT_DESCRIPTOR *imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir.VirtualAddress); imp->Name; imp++){
		if(_stricmp((const char *)(base + imp->Name), "user32.dll")) continue;
		IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
		IMAGE_THUNK_DATA *iat = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
		for(; names->u1.AddressOfData; names++, iat++){
			if(names->u1.Ordinal & IMAGE_ORDINAL_FLAG) continue;
			IMAGE_IMPORT_BY_NAME *n = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
			if(strcmp((const char *)n->Name, name)) continue;
			DWORD was;
			if(!VirtualProtect(&iat->u1.Function, sizeof(iat->u1.Function), PAGE_READWRITE, &was)) return false;
			*orig = (void *)(uintptr_t)iat->u1.Function;
			iat->u1.Function = (DWORD)(uintptr_t)to;
			VirtualProtect(&iat->u1.Function, sizeof(iat->u1.Function), was, &was);
			return true;
		}
	}
	return false;
}

void
CoreTestStart(void)
{
	ULONG keep = 64 * 1024;
	SetThreadStackGuarantee(&keep);
	AddVectoredExceptionHandler(1, CrashFirstChance);
	StartErrorsOn();
	mainThread = GetCurrentThreadId();
	HANDLE hw = CreateThread(nullptr, 0, HangWatch, nullptr, 0, nullptr);
	Log("[COOP] crash watch on: exception handler, hang watch %s", hw ? "on" : "OFF");
	if(hw) CloseHandle(hw);
	if(TestEnv("COOP_BACKGROUND")) CreateThread(nullptr, 0, TestWatch, nullptr, 0, nullptr);
	if(User32Import("SetCursorPos", (void *)CursorPosKeep, (void **)&setCursorPosOrig))
		Log("[COOP] the exe's SetCursorPos waits while co-op runs in the background");
	if(User32Import("DefWindowProcA", (void *)NoKeyMenu, (void **)&defWindowProcOrig))
		Log("[COOP] Alt and F10 no longer stop the game in a window menu it does not have");
	HANDLE fk = CreateThread(nullptr, 0, FocusKeep, nullptr, 0, nullptr);
	if(fk) CloseHandle(fk);
	else Log("[COOP] no focus keeper: co-op stops while the game window is in the background");
}

void
CoreMenuFrame(void)
{
	static bool started;
	static int menuFrames;
	// the game's CO-OP menu page
	// here, not in DllMain: the plugins loaded after us are in too
	if(++menuFrames == 1){
		Log("[COOP] in the menu");
		LogModulesEnd();
		GameMenuPageHooks();
	}
	// test only: the front-end frame the page's row is picked at (a screenshot of the page wants longer)
	int pickAt = TestEnv("COOP_MENUPICKAT") ? atoi(TestEnv("COOP_MENUPICKAT")) : 90;
	int openAt = TestEnv("COOP_MENUOPENAT") ? atoi(TestEnv("COOP_MENUOPENAT")) : 31;	// test only: the front-end frame the page opens at
	if(TestEnv("COOP_MENUSTART") && !started && menuFrames == openAt) GameMenuPageTest(atoi(TestEnv("COOP_MENUSTART")), 0);
	// test only: the co-op menu's start (the host's story holds until linked, the guest runs no script of its own)
	if(TestEnv("COOP_MENUSTART") && !started && menuFrames > pickAt){
		started = true;
		if(!GameMenuPageTest(atoi(TestEnv("COOP_MENUSTART")), 1)) GameMenuCoopStart(atoi(TestEnv("COOP_MENUSTART")));
		Log("[COOP] test: co-op game started from the menu (mode %s)", TestEnv("COOP_MENUSTART"));
	}
	if(TestEnv("COOP_AUTOSTART") && !started && menuFrames > 30){	// test only: same as menu > New Game
		started = true;
		GameMenuNewGame();
		Log("[COOP] test: new game started from the menu");
	}
}

// the CO-OP menu page's rows (the game directories put the page in the exe's menu table and ask for its texts here), and the co-op race's
// lines (the side jobs show them by key: the game's text table has none of them)
const unsigned short *
CoreMenuText(const char *key)
{
	static const char *keys[] = { "CO_MENU", "CO_HOST", "CO_ONLN", "CO_JOIN", "CO_DISC", "CO_BUG", "CO_RACE", "CO_RACE1", "CO_5TH", "CO_NEW" },
		*texts[] = { "CO-OP", "HOST", "HOST ONLINE", "JOIN", "DISCONNECT", "REPORT BUG", "~g~Both players must stop in a starting marker each.",
			"~g~Both players must stop in the marker, each in a vehicle.", "~g~5th", "NEW GAME" };
	static unsigned short wide[sizeof(keys) / sizeof(keys[0])][64];
	if(!key || key[0] != 'C' || key[1] != 'O' || key[2] != '_') return 0;
	for(int i = 0; i < (int)(sizeof(keys) / sizeof(keys[0])); i++)
		if(!strcmp(key, keys[i])){
			if(!wide[i][0]) for(int c = 0; c < 63; c++){
				wide[i][c] = (unsigned char)texts[i][c];
				if(!texts[i][c]) break;
			}
			return wide[i];
		}
	return 0;
}
