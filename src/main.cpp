// The co-op mod as a plugin of an original game exe (asi/<game>/ says which). An ASI loader loads this DLL into the game.
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "patch.h"
#include "game.h"
#include "coop_rules.h"
#include "coopoff.h"

static FILE *logFile;
static char logName[MAX_PATH];	// its path (LogCap)

void Log(const char *fmt, ...)
{
	if(!logFile) return;
	va_list ap;
	va_start(ap, fmt);
	vfprintf(logFile, fmt, ap);
	va_end(ap);
	fputc('\n', logFile);
	fflush(logFile);
}

// The log of the session before this one is kept as coop-asi.prev.log, the one before that as coop-asi.prev2.log: a crash is
// usually looked at after the game was started again. An empty log is not a session (the test runner empties the file before a run).
static void
RotateLogs(const char *log)
{
	WIN32_FILE_ATTRIBUTE_DATA info;
	if(!GetFileAttributesExA(log, GetFileExInfoStandard, &info) || (!info.nFileSizeLow && !info.nFileSizeHigh)) return;
	char prev[MAX_PATH], prev2[MAX_PATH];
	CoopLogSibling(prev, sizeof(prev), log, "prev");
	CoopLogSibling(prev2, sizeof(prev2), log, "prev2");
	MoveFileExA(prev, prev2, MOVEFILE_REPLACE_EXISTING);
	MoveFileExA(log, prev, MOVEFILE_REPLACE_EXISTING);
}

// Main thread, once a second (CoreBeat): a log past 256 MB is set aside as coop-asi.cut.log and a fresh one goes on (a 7 h session with the
// audit lines on wrote 2 GB); the disk holds at most two parts, and the newest lines, the ones a crash is read from, are in the live one.
void
LogCap(void)
{
	if(!logFile || ftell(logFile) < (256L << 20)) return;
	char cut[MAX_PATH];
	CoopLogSibling(cut, sizeof(cut), logName, "cut");
	Log("[COOP] the log reached 256 MB: this part is kept as %s, the session goes on in a fresh log", cut);
	freopen("NUL", "wb", stdout);	// closes the log, so it can be moved
	MoveFileExA(logName, cut, MOVEFILE_REPLACE_EXISTING);
	logFile = freopen(logName, "wb", stdout);
	if(logFile) setvbuf(logFile, nullptr, _IOFBF, 1 << 16);
	Log("[COOP] log continued: its first part is %s", cut);
}

// Which exe this is, 0 = unknown (no hooks are placed): the PE header's entry point, as plugin-sdk's GetGameVersion reads it, against
// the game's list (gameInfo.entryPoints: 1.0, 1.1, Steam)
enum { EXE_STEAM = 3 };
static int
ExeBuild(void)
{
	uint8_t *base = (uint8_t*)GetModuleHandleA(nullptr);
	IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
#ifdef COOP_TESTHOOKS
	if(const char *t = TestEnv("COOP_EXEBUILD")) return atoi(t) & 3;	// the supported exe played as another build: 0 unknown, 1, 2, 3
#endif
	for(int b = 0; b < (int)(sizeof(gameInfo.entryPoints) / sizeof(*gameInfo.entryPoints)); b++)
		if(nt->OptionalHeader.AddressOfEntryPoint == gameInfo.entryPoints[b]) return b + 1;
	// the exe as Steam installs it starts in Steam's own wrapper, a section named .bind, and hides the game's entry point
	IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
	for(int i = 0; i < nt->FileHeader.NumberOfSections; i++)
		if(!memcmp(s[i].Name, ".bind", 6) && nt->OptionalHeader.AddressOfEntryPoint - s[i].VirtualAddress < s[i].Misc.VirtualSize) return EXE_STEAM;
	return 0;
}

static const char *
ExeBuildName(int b)
{
	static const char *n[] = { "unknown", "1.0", "1.1", "Steam" };
	return n[b];
}

void CrashWatchStart(const char *log);	// crashwatch.cpp
void UpdateStart(void);	// update.cpp
void UpdateWaitForOld(void);

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID)
{
	if(reason != DLL_PROCESS_ATTACH) return TRUE;
	char path[MAX_PATH];
	GetModuleFileNameA(nullptr, path, sizeof(path));
	const char *exe = strrchr(path, '\\');
	if(!_stricmp(exe ? exe + 1 : path, "rundll32.exe")) return TRUE;	// the crash watcher (crashwatch.cpp): no log, no hooks
	int b = ExeBuild();
	char *slash = strrchr(path, '\\');	// beside the exe: the ASI loader makes scripts/ the current directory while it loads
	strcpy(slash ? slash + 1 : path, "coop-asi.log");
	// another exe than this plugin is for: nothing of co-op starts, and the loader unloads the plugin unless it has a window to show
	if(strcmp(ExeBuildName(b), gameInfo.build ? gameInfo.build : "1.0") != 0) return CoopOffWrongExe(b, ExeBuildName(b), path);
	extern char logPath[256];	// the shared files read the previous session's log beside it (coop_standin.cpp)
	snprintf(logPath, sizeof(logPath), "%s", path);
	for(char *c = logPath; *c; c++) if(*c == '\\') *c = '/';	// its name is what follows the last '/'
	UpdateWaitForOld();
	RotateLogs(path);
	// the shared co-op files log with printf; binary: text mode wrote "\r\n" and checks anchored at a line's end missed (blips_short_range)
	logFile = freopen(path, "wb", stdout);
	snprintf(logName, sizeof(logName), "%s", path);
	// buffered: unbuffered, every line was a WriteFile, and under Wine a chatty log (COOP_QUIET=0 with
	if(logFile) setvbuf(logFile, nullptr, _IOFBF, 1 << 16);
	// traffic, 200 lines a second) held frames 60-110 ms (ride_guest_drives_traffic); the hang watch flushes it 4 times a second, Log at once
	// first of all, for a crash before the menu: what a report needs to be read at all (coop_crashreport.cpp takes both from here)
	Log("[COOP] version " COOP_VERSION ", build %s %s", __DATE__, __TIME__);
	Log("[COOP] asi loaded into %s %s", gameInfo.name, ExeBuildName(b));
	LogModulesStart();
	UpdateStart();
	CrashWatchStart(path);
	bool on = GameHooks(b);
	if(on){
		CoreTestStart();
		Log("[COOP] hooks placed");
	}
	CoopOffStart(on, ExeBuildName(b));
	return TRUE;
}
