// core.cpp -- what every game's frame runs: the frame log and the test thread. No address and no engine class here (game.h).
#include "coop_transport.h"	// first: winsock2.h has to come before windows.h
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "game.h"
#include "patch.h"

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
	if(GetThreadContext(t, &c)){
		DWORD meSize, me = OwnImage((void*)LogMainThread, &meSize);
		char line[1024];
		int n = c.Eip - me < meSize ? sprintf(line, "[COOP] test: main thread at asi+%lx, stack:",
			c.Eip - me) : sprintf(line, "[COOP] test: main thread at %08lx, stack:", c.Eip);
		n = AppendStackWords(line, n, (DWORD*)c.Esp, me, meSize, false);
		HMODULE m;
		char mod[MAX_PATH] = "?";
		if(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)c.Eip, &m))
			GetModuleFileNameA(m, mod, sizeof(mod));
		Log("%s (eip in %s+%lx)", line, mod, c.Eip - (DWORD)m);
	}
	ResumeThread(t);
	CloseHandle(t);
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
static bool
AfterCall(DWORD r)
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

static LONG
CrashLog(EXCEPTION_POINTERS *e)
{
	static LONG said;
	DWORD code = e->ExceptionRecord->ExceptionCode;
	if((code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_INT_DIVIDE_BY_ZERO
		&& code != EXCEPTION_STACK_OVERFLOW)
		|| InterlockedExchange(&said, 1))
		return EXCEPTION_CONTINUE_SEARCH;
	MEMORY_BASIC_INFORMATION mi;
	DWORD meSize, me = OwnImage((void*)CrashLog, &meSize);
	CONTEXT *c = e->ContextRecord;
	char line[1024];
	int n = sprintf(line, "[COOP] CRASH %08lx at ", code);
	n += c->Eip - me < meSize ? sprintf(line + n, "asi+%lx", c->Eip - me) : sprintf(line + n, "%08lx", c->Eip);
	if(code == EXCEPTION_ACCESS_VIOLATION)
		n += sprintf(line + n, " %s %08lx", e->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading",
			(DWORD)e->ExceptionRecord->ExceptionInformation[1]);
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
	return EXCEPTION_CONTINUE_SEARCH;
}

// the hang watch (HangWatch): a main loop that has not turned for 20 s is said with where the main thread stands, and its
// return too. It waits for the first beat (CoreBeat, from the game's timer update in the game and in the menu loop).
static volatile DWORD beatAt;
void
CoreBeat(void)
{
	DWORD t = GetTickCount();
	beatAt = t ? t : 1;
}
static DWORD WINAPI
HangWatch(LPVOID)
{
	DWORD since = 0;
	for(int tick = 0;; tick++){
		Sleep(250);
		fflush(stdout);	// the log is buffered (main.cpp)
		if(tick % 4) continue;
		DWORD b = beatAt, now = GetTickCount();
		if(!b) continue;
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

// Seen first, before any handler of the code that raised it: a fault in the exe or in this plugin is logged here (the game's own
// handler, or another mod's, may end the process before the unhandled-exception filter, CoopCrashInit's, runs). A fault inside
// another library is left to that filter: a library may raise and catch its own (on Windows the intro movie's decoder does at every
// start, and the log called that a crash and the crash watcher sent it as one).
static LONG WINAPI
CrashFirstChance(EXCEPTION_POINTERS *e)
{
	DWORD meSize, me = OwnImage((void*)CrashLog, &meSize);
	DWORD exeSize, exe = OwnImage((void*)GetModuleHandleA(nullptr), &exeSize);
	DWORD eip = e->ContextRecord->Eip;
	if(eip - me >= meSize && eip - exe >= exeSize) return EXCEPTION_CONTINUE_SEARCH;
	return CrashLog(e);
}

void
CoreTestStart(void)
{
	AddVectoredExceptionHandler(1, CrashFirstChance);
	mainThread = GetCurrentThreadId();
	HANDLE hw = CreateThread(nullptr, 0, HangWatch, nullptr, 0, nullptr);
	Log("[COOP] crash watch on: exception handler, hang watch %s", hw ? "on" : "OFF");
	if(hw) CloseHandle(hw);
	if(TestEnv("COOP_BACKGROUND")) CreateThread(nullptr, 0, TestWatch, nullptr, 0, nullptr);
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
		LogModules();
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

// the CO-OP menu page's rows (the game directories put the page in the exe's menu table and ask for its texts here)
const unsigned short *
CoreMenuText(const char *key)
{
	static const char *keys[] = { "CO_MENU", "CO_HOST", "CO_ONLN", "CO_JOIN", "CO_DISC", "CO_BUG" },
		*texts[] = { "CO-OP", "HOST", "HOST ONLINE", "JOIN", "DISCONNECT", "REPORT BUG" };
	static unsigned short wide[sizeof(keys) / sizeof(keys[0])][16];
	if(!key || key[0] != 'C' || key[1] != 'O' || key[2] != '_') return 0;
	for(int i = 0; i < (int)(sizeof(keys) / sizeof(keys[0])); i++)
		if(!strcmp(key, keys[i])){
			if(!wide[i][0]) for(int c = 0; c < 15; c++){
				wide[i][c] = (unsigned char)texts[i][c];
				if(!texts[i][c]) break;
			}
			return wide[i];
		}
	return 0;
}
