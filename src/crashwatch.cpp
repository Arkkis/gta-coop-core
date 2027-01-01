// crashwatch.cpp -- every crash of the game shown to the player, who may send the report to the developer (docs/CRASHREPORTS.md).
// The game starts a watcher, a second process (rundll32 running this same DLL's CoopCrashWatch), that waits for the game to end: a crash
// that no handler in the game saw (a failed stack check, heap corruption, a crash inside another mod's or the driver's code) still ends
// the process with an exception code, which only someone outside sees. When the game crashed or froze, the watcher writes the report
// (shared/coop_crashreport.cpp: nothing that names the player, their machine or their friends) beside the log and shows it word for
// word; the player sends it or not. A session no watcher saw (it could not start) is judged from its log at the next start.
#include <winsock2.h>	// before windows.h
#include <windows.h>
#include "coop_os.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include "game.h"
#include "coop_types.h"
#include "coop_rules.h"
#include "coop_crashreport.h"
#include "coopoff.h"
#include "win.h"

// rundll32 calls it by this name: CoopCrashWatch is __stdcall (its decorated name has @16)
#pragma comment(linker, "/EXPORT:CoopCrashWatch=_CoopCrashWatch@16")

// where a report goes when the player says send: the settings file's [crash] url= wins (server/crashd.py, docs/CRASHREPORTS.md)
#ifndef COOP_CRASH_URL
#define COOP_CRASH_URL "https://crash.arkkis.com/v1/report"	// server/crashd.py, one for every game (docs/CRASHREPORTS.md)
#endif
#define COOP_CRASH_REPORT_FILE "coop-crash-report.txt"
#define COOP_BUG_REPORT_FILE "coop-bug-report.txt"
// the bug report window's last word (the server's answer or why not), for the game's log: the window never writes the live log, whose
// own writes (stdout, not in append mode) would overwrite its lines
#define COOP_BUG_SAID_FILE "coop-bug-said.txt"
// how the bug report window ended: its process's exit code
enum { BUGEXIT_SENT = 1, BUGEXIT_NOTSENT, BUGEXIT_CLOSED };
#define COOP_CRASH_READ_MAX (8u * 1024 * 1024)	// a log's last bytes the report is made from (its first 256 KB too: the game and mod lines)
#define COOP_CRASH_HEAD_BYTES (256u * 1024)

extern "C" IMAGE_DOS_HEADER __ImageBase;

// "ask", "off", or in a test build the test's own answer ("send", "no")
static void
ReportMode(char *out, size_t size)
{
	char ini[MAX_PATH];
	WinIniPath(ini, sizeof(ini));
	GetPrivateProfileStringA("crash", "report", "ask", out, (DWORD)size, ini);
#ifdef COOP_TESTHOOKS
	const char *t = TestEnv("COOP_CRASHREPORT");	// a test build asks only when told: a scenario that crashes on purpose shows nothing
	snprintf(out, size, "%s", !t ? "off" : !strcmp(t, "1") ? "ask" : t);
#endif
}

static void
ReportUrl(char *out, size_t size)
{
	char ini[MAX_PATH];
	WinIniPath(ini, sizeof(ini));
	GetPrivateProfileStringA("crash", "url", COOP_CRASH_URL, out, (DWORD)size, ini);
#ifdef COOP_TESTHOOKS
	const char *t = TestEnv("COOP_CRASHURL");	// a scenario's own local crashd.py: a test never reaches the real server
	if(t) snprintf(out, size, "%s", t);
#endif
}

// ---- the game's side: start the watcher
static char watchLog[MAX_PATH];	// this session's log

// keep: the watcher's process handle, for the caller to wait on (the bug report window); else closed
static bool
StartWatcher(const char *mode, const char *log, HANDLE *keep = nullptr)
{
	char sys[MAX_PATH], self[MAX_PATH], cmd[3 * MAX_PATH + 64];
	if(!GetSystemDirectoryA(sys, sizeof(sys))) return false;	// a 32-bit game gets the 32-bit rundll32 (SysWOW64) through the redirection
	GetModuleFileNameA((HMODULE)&__ImageBase, self, sizeof(self));
	if(!strcmp(mode, "wait")) snprintf(cmd, sizeof(cmd), "\"%s\\rundll32.exe\" \"%s\",CoopCrashWatch wait %lu %s", sys, self,
		(unsigned long)GetCurrentProcessId(), log);
	else snprintf(cmd, sizeof(cmd), "\"%s\\rundll32.exe\" \"%s\",CoopCrashWatch %s %s", sys, self, mode, log);
	STARTUPINFOA si = {};
	si.cb = sizeof(si);
	PROCESS_INFORMATION pi;
	// no handles inherited: the watcher must not hold the game's log open (the next start renames it)
	if(!CreateProcessA(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)){
		Log("[COOP] crash watcher: did not start (error %lu)", (unsigned long)GetLastError());
		return false;
	}
	CloseHandle(pi.hThread);
	if(keep) *keep = pi.hProcess;
	else CloseHandle(pi.hProcess);
	return true;
}

static std::string ReadLog(const char *path);

static DWORD WINAPI
WatchThread(LPVOID)
{
	// the session before this one ended in a crash nobody was asked about (its watcher never ran): ask now
	char prev[MAX_PATH];
	CoopLogSibling(prev, sizeof(prev), watchLog, "prev");
	std::string before = ReadLog(prev);
	int end = before.empty() ? CRASHEND_CLEAN : CoopCrashJudge(before.c_str(), false, 0);
	if((end == CRASHEND_CRASH || end == CRASHEND_FROZEN) && !CoopCrashAsked(before.c_str())) StartWatcher("prev", prev);
	if(StartWatcher("wait", watchLog)) Log("[COOP] crash watcher: waits for the game to end");
	return 0;
}

// REPORT BUG: the player is asked before a report goes ([crash] report=ask, the default): the other game's report does not send this one's
// log by itself (coop_bugreport.cpp)
bool
CoopBugReportAsks(void)
{
	char mode[16];
	ReportMode(mode, sizeof(mode));
	return !strcmp(mode, "ask");
}

// from DllMain, whatever the exe's build (the watcher only waits for the process and reads the log): a thread, as a process started inside
// DllMain (under the loader's lock) may hang
void
CrashWatchStart(const char *log)
{
	snprintf(watchLog, sizeof(watchLog), "%s", log);	// the bug report reads it too
	char mode[16];
	ReportMode(mode, sizeof(mode));
	if(!strcmp(mode, "off")) return;
	HANDLE t = CreateThread(nullptr, 0, WatchThread, nullptr, 0, nullptr);
	if(t) CloseHandle(t);
}

// ---- the watcher's side (rundll32)
static std::string
ReadLog(const char *path)
{
	HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
	if(f == INVALID_HANDLE_VALUE) return "";
	DWORD high = 0, size = GetFileSize(f, &high);
	std::string text;
	if(high || size > COOP_CRASH_READ_MAX){	// a huge log: its head (the game and the mods) and its last bytes (the crash)
		text.resize(COOP_CRASH_HEAD_BYTES);
		DWORD got = 0;
		ReadFile(f, &text[0], COOP_CRASH_HEAD_BYTES, &got, nullptr);
		text.resize(got);
		text += "\n";
		LONG back = -(LONG)COOP_CRASH_READ_MAX, backHigh = -1;
		SetFilePointer(f, back, &backHigh, FILE_END);
		size = COOP_CRASH_READ_MAX;
	}
	size_t at = text.size();
	text.resize(at + size);
	DWORD got = 0;
	ReadFile(f, &text[at], size, &got, nullptr);
	text.resize(at + got);
	CloseHandle(f);
	for(char &c : text) if(!c) c = ' ';	// the log is read as one C string
	return text;
}

// the OS in one line: the version Windows really is (GetVersionEx lies to an old exe) and Wine's, if it runs under Wine
static void
SystemLine(char *out, size_t size)
{
	typedef LONG (WINAPI *RtlGetVersionFn)(OSVERSIONINFOW *);
	typedef const char *(*WineVersionFn)(void);
	HMODULE nt = GetModuleHandleA("ntdll.dll");
	RtlGetVersionFn rtl = nt ? (RtlGetVersionFn)(void*)GetProcAddress(nt, "RtlGetVersion") : nullptr;
	WineVersionFn wine = nt ? (WineVersionFn)(void*)GetProcAddress(nt, "wine_get_version") : nullptr;
	OSVERSIONINFOW v = {};
	v.dwOSVersionInfoSize = sizeof(v);
	if(rtl) rtl(&v);
	SYSTEM_INFO si;
	GetNativeSystemInfo(&si);
	snprintf(out, size, "Windows %lu.%lu.%lu%s%s%s", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber,
		si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? " 64-bit" : " 32-bit", wine ? ", Wine " : "", wine ? wine() : "");
}

// this machine's names and addresses, for the scrub
static char userName[128], computerName[128], profileName[128];

static void
MachineScrub(CoopCrashScrub &s)
{
	s = CoopCrashScrub();
	DWORD n = sizeof(userName);
	if(GetUserNameA(userName, &n)) s.words[s.numWords++] = userName;
	n = sizeof(computerName);
	if(GetComputerNameA(computerName, &n)) s.words[s.numWords++] = computerName;
	char profile[MAX_PATH] = "";	// its folder's name can differ from the user name
	GetEnvironmentVariableA("USERPROFILE", profile, sizeof(profile));
	const char *last = strrchr(profile, '\\');
	if(last){
		snprintf(profileName, sizeof(profileName), "%s", last + 1);
		s.words[s.numWords++] = profileName;
	}
	s.numIps = CoopLocalIPv4(s.ips, (int)(sizeof(s.ips) / sizeof(s.ips[0])));
	if(s.numIps < 0) s.numIps = 0;
}

// A line at the log's end, through a handle that follows the file when the next start renames it (FILE_SHARE_DELETE): the game may be
// started again while the report is still shown, and its new log must not get this session's lines
static HANDLE
OpenForLines(const char *log)
{
	return CreateFileA(log, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
}

static void
AddLogLine(HANDLE f, const char *fmt, ...)
{
	if(f == INVALID_HANDLE_VALUE) return;
	char line[512];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(line, sizeof(line) - 1, fmt, ap);
	va_end(ap);
	if(n < 0) return;
	if(n > (int)sizeof(line) - 2) n = (int)sizeof(line) - 2;
	line[n++] = '\n';
	DWORD put;
	WriteFile(f, line, (DWORD)n, &put, nullptr);
}

// POST the report as plain text; the server's answer in `answer`
static bool
SendReport(const char *url, const std::string &report, char *answer, size_t size)
{
	DWORD status = 0;
	std::string body;
	if(!WinHttp("POST", url, L"Content-Type: text/plain; charset=utf-8\r\n", report, 15000, 4096, status, body, answer, size)) return false;
	for(char &b : body) if(b == '\r' || b == '\n') b = ' ';
	bool ok = status == 200 && !strncmp(body.c_str(), "ok", 2);
	if(ok) snprintf(answer, size, "%s", body.c_str());
	else snprintf(answer, size, "the server said %lu %.180s", (unsigned long)status, body.c_str());
	return ok;
}

// ---- the window that shows the report and asks
enum { ID_REPORT = 101, ID_NOTE, ID_SEND, ID_DONT, ID_COPY };
static bool dialogSend, dialogDone;
static std::wstring dialogNote;
static HWND noteBox, reportBox;

// the report as the window shows it onto the clipboard, as Unicode text
static bool
CopyReport(HWND w)
{
	int n = GetWindowTextLengthW(reportBox);
	HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)(n + 1) * sizeof(wchar_t));
	if(!mem) return false;
	GetWindowTextW(reportBox, (wchar_t *)GlobalLock(mem), n + 1);
	GlobalUnlock(mem);
	if(!OpenClipboard(w)){
		GlobalFree(mem);
		return false;
	}
	EmptyClipboard();
	bool ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;	// the clipboard owns mem from here
	CloseClipboard();
	if(!ok) GlobalFree(mem);
	return ok;
}

static LRESULT CALLBACK
DialogProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	switch(msg){
	case WM_COMMAND:
		if(LOWORD(wp) == ID_COPY) SetWindowTextW((HWND)lp, CopyReport(w) ? L"Copied" : L"Could not copy");
		if(LOWORD(wp) == ID_SEND || LOWORD(wp) == ID_DONT){
			dialogSend = LOWORD(wp) == ID_SEND;
			int n = GetWindowTextLengthW(noteBox);
			dialogNote.assign(n + 1, L'\0');
			GetWindowTextW(noteBox, &dialogNote[0], n + 1);
			dialogNote.resize(n);
			DestroyWindow(w);
		}
		return 0;
	case WM_CLOSE:
		dialogSend = false;
		DestroyWindow(w);
		return 0;
	case WM_DESTROY:
		dialogDone = true;
		return 0;
	}
	return DefWindowProcW(w, msg, wp, lp);
}

// true: send (note: the player's words). bugId: a bug report (REPORT BUG on the CO-OP page), not a crash; joins: it sends this game's log
// under the friend's report. off: why co-op was off in that session, empty if it was on
static bool
AskPlayer(const std::string &report, int end, bool canSend, const char *savedAt, std::string &note,
	HANDLE lines, bool haveCode, DWORD code, const char *bugId = nullptr, bool joins = false, const std::string &off = "")
{
	WNDCLASSW wc = {};
	wc.lpfnWndProc = DialogProc;
	wc.hInstance = (HINSTANCE)&__ImageBase;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
	wc.lpszClassName = L"CoopCrashReport";
	RegisterClassW(&wc);
	const int W = 760, H = 600;
	std::wstring title = WinWide(std::string(gameInfo.name) + (bugId ? " co-op: bug report" : " co-op: crash report"));
	HWND w = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, title.c_str(), WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
		(GetSystemMetrics(SM_CXSCREEN) - W) / 2, (GetSystemMetrics(SM_CYSCREEN) - H) / 2, W, H, nullptr, nullptr, wc.hInstance, nullptr);
	if(!w) return false;
	if(!bugId)
		AddLogLine(lines, COOP_CRASH_ASKED_LINE " shown to the player (exit code %s%08lx)", haveCode ? "0x" : "unseen ", (unsigned long)code);
	HFONT ui = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
	HFONT mono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, FIXED_PITCH, L"Consolas");
	std::string head = !bugId ? end == CRASHEND_FROZEN ? "The game stopped responding." : "The game crashed."
		: joins ? "Your friend reported a bug: this sends your game's log with theirs, so the developer sees both sides. The game runs on"
			" behind this window."
		: "Report a bug: this report with your game's log goes to the developer (while you play together, your friend's game is asked"
			" for its log too). The game runs on behind this window.";
	if(!off.empty()) head += " Co-op was off: " + off;
	head += " This report can help the developer fix it. Below is everything it holds, word for word: your name, your computer's"
		" name, folders and network addresses (yours and your friends') were taken out.";
	if(canSend) head += " Send it to the developer?";
	else head += std::string(" Sending is not set up in this build: the report is saved as ") + savedAt + ", to pass on if you like.";
	RECT rc;
	GetClientRect(w, &rc);
	int cw = rc.right - 24, ch = rc.bottom;
	int top = off.empty() ? 62 : 78;	// one line more
	WinControl(w, L"STATIC", WinWide(head).c_str(), SS_NOPREFIX, 12, 10, cw, top - 14, 0, ui);
	HWND box = reportBox = WinControl(w, L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL | WS_VSCROLL | WS_HSCROLL, 12, top, cw,
		ch - top - 130, ID_REPORT, mono);
	SendMessageW(box, EM_SETLIMITTEXT, 1 << 20, 0);
	std::string crlf;
	for(char c : report){
		if(c == '\n') crlf += '\r';
		crlf += c;
	}
	SetWindowTextW(box, WinWide(crlf).c_str());
	WinControl(w, L"STATIC", bugId ? L"What went wrong, and what were you doing? (sent with the report; leave out names)"
		: L"What were you doing when it happened? (optional, sent with the report; leave out names)", 0, 12, ch - 122, cw, 18, 0, ui);
	noteBox = WinControl(w, L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, 12, ch - 102, cw, 54, ID_NOTE, ui);
	EnableWindow(noteBox, canSend);
	HWND send = WinControl(w, L"BUTTON", L"Send to the developer", BS_DEFPUSHBUTTON | WS_TABSTOP, rc.right - 12 - 300, ch - 38, 170, 28, ID_SEND, ui);
	WinControl(w, L"BUTTON", canSend ? L"Don't send" : L"Close", BS_PUSHBUTTON | WS_TABSTOP, rc.right - 12 - 120, ch - 38, 120, 28, ID_DONT, ui);
	WinControl(w, L"BUTTON", L"Copy the report", BS_PUSHBUTTON | WS_TABSTOP, 12, ch - 38, 140, 28, ID_COPY, ui);
	EnableWindow(send, canSend);
	ShowWindow(w, SW_SHOWNORMAL);
	BringWindowToTop(w);
	SetForegroundWindow(w);
	if(bugId && canSend) SetFocus(noteBox);	// the player came here to type
	dialogDone = false;
	dialogSend = false;
	MSG m;
	while(!dialogDone && GetMessageW(&m, nullptr, 0, 0) > 0){
		// a box of several lines keeps Tab to itself
		if(m.message == WM_KEYDOWN && m.wParam == VK_TAB && m.hwnd == noteBox){
			SetFocus(GetNextDlgTabItem(w, noteBox, GetKeyState(VK_SHIFT) < 0));
			continue;
		}
		if(IsDialogMessageW(w, &m)) continue;
		TranslateMessage(&m);
		DispatchMessageW(&m);
	}
	if(mono) DeleteObject(mono);
	int n = WideCharToMultiByte(CP_UTF8, 0, dialogNote.c_str(), (int)dialogNote.size(), nullptr, 0, nullptr, nullptr);
	note.assign(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, dialogNote.c_str(), (int)dialogNote.size(), &note[0], n, nullptr, nullptr);
	return dialogSend && canSend;
}

// wait <pid> <log>: wait for the game, then judge; prev <log>: a session that ended earlier; show <log>: any log, judged or not (a test)
static void
Watch(const char *args)
{
	char mode[8] = {};
	unsigned long pid = 0;
	int used = 0;
	if(sscanf(args, "%7s %n", mode, &used) < 1) return;
	const char *log = args + used;
	bool haveCode = false;
	DWORD code = 0;
	if(!strcmp(mode, "wait")){
		if(sscanf(log, "%lu %n", &pid, &used) < 1) return;
		log += used;
		HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
		if(!p && GetLastError() == ERROR_ACCESS_DENIED) p = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)pid);
		if(!p){
			if(GetLastError() != ERROR_INVALID_PARAMETER) return;
		}else{
			WaitForSingleObject(p, INFINITE);
			haveCode = GetExitCodeProcess(p, &code) != 0;
			CloseHandle(p);
		}
	}
	std::string text = ReadLog(log);
	if(text.empty()) return;
	int end = CoopCrashJudge(text.c_str(), haveCode, code);
	if(strcmp(mode, "show") != 0 && ((end != CRASHEND_CRASH && end != CRASHEND_FROZEN) || CoopCrashAsked(text.c_str()))) return;
	char answer[16];
	ReportMode(answer, sizeof(answer));
	if(!strcmp(answer, "off")) return;
	HANDLE lines = OpenForLines(log);
	CoopCrashScrub scrub;
	MachineScrub(scrub);
	char system[160];
	SystemLine(system, sizeof(system));
	std::string report = CoopCrashReportMake(text.c_str(), end, haveCode, code, system, scrub);
	char saved[MAX_PATH];
	snprintf(saved, sizeof(saved), "%s", log);
	char *slash = strrchr(saved, '\\'), *fwd = strrchr(saved, '/');
	char *name = slash > fwd ? slash + 1 : fwd ? fwd + 1 : saved;
	snprintf(name, sizeof(saved) - (name - saved), "%s", COOP_CRASH_REPORT_FILE);
	FILE *f = fopen(saved, "wb");
	if(f){
		fwrite(report.data(), 1, report.size(), f);
		fclose(f);
	}
	char url[512];
	ReportUrl(url, sizeof(url));
	std::string note;
	bool send;
	if(!strcmp(answer, "send") || !strcmp(answer, "no")){	// a test's answer
		AddLogLine(lines, COOP_CRASH_ASKED_LINE " shown to the player (exit code %s%08lx)", haveCode ? "0x" : "unseen ", (unsigned long)code);
		send = !strcmp(answer, "send") && url[0];
	}else send = AskPlayer(report, end, url[0] != 0, COOP_CRASH_REPORT_FILE " in the game's folder", note, lines, haveCode, code,
		nullptr, false, CoopOffFromLog(text));
	if(!send){
		AddLogLine(lines, COOP_CRASH_ASKED_LINE " not sent");
		CloseHandle(lines);
		return;
	}
	CoopCrashReportAddNote(report, note.c_str(), scrub);
	char said[256];
	bool ok = SendReport(url, report, said, sizeof(said));
	AddLogLine(lines, COOP_CRASH_ASKED_LINE " %s: %s", ok ? "sent" : "not sent", said);
	CloseHandle(lines);
	if(strcmp(answer, "send") != 0){
		std::wstring text2 = WinWide(ok ? std::string("Thank you: the report was sent (") + said + ")."
			: std::string("The report was not sent: ") + said + ". It is saved as " COOP_CRASH_REPORT_FILE " in the game's folder.");
		MessageBoxW(nullptr, text2.c_str(), WinWide(std::string(gameInfo.name) + " co-op").c_str(), MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONWARNING));
	}
}

// a file beside the log: name in place of the log's own
static void
BesideLog(char *out, size_t size, const char *log, const char *file)
{
	snprintf(out, size, "%s", log);
	char *slash = strrchr(out, '\\'), *fwd = strrchr(out, '/');
	char *name = slash > fwd ? slash + 1 : fwd ? fwd + 1 : out;
	snprintf(name, size - (name - out), "%s", file);
}

struct GameWindowFind {
	DWORD pid;
	HWND w;
};
static BOOL CALLBACK
FindGameWindow(HWND w, LPARAM lp)
{
	GameWindowFind *f = (GameWindowFind *)lp;
	DWORD p = 0;
	GetWindowThreadProcessId(w, &p);
	if(p != f->pid || !IsWindowVisible(w) || GetWindow(w, GW_OWNER)) return TRUE;
	f->w = w;
	return FALSE;
}

// the bug report window is done: the game's own window back in front (a fullscreen game went to the taskbar when the window opened)
static void
GameToFront(DWORD pid)
{
	GameWindowFind f = { pid, nullptr };
	EnumWindows(FindGameWindow, (LPARAM)&f);
	if(!f.w) return;
	if(IsIconic(f.w)) ShowWindow(f.w, SW_RESTORE);
	SetForegroundWindow(f.w);
}

// bug <id> <side> <joins> <pid> <log>: REPORT BUG's window, the game still running (CoopBugReportOpen); the exit code says how it ended
// (BUGEXIT_*), COOP_BUG_SAID_FILE beside the log the server's answer or why not
static int
BugWindow(const char *args)
{
	char id[2 * 8 + 1] = {}, side[8] = {};
	int joins = 0, used = 0;
	unsigned long pid = 0;
	if(sscanf(args, "%16s %7s %d %lu %n", id, side, &joins, &pid, &used) < 4) return BUGEXIT_NOTSENT;
	const char *log = args + used;
	std::string text = ReadLog(log);
	CoopCrashScrub scrub;
	MachineScrub(scrub);
	char system[160], url[512], saved[MAX_PATH], said[256] = "";
	SystemLine(system, sizeof(system));
	ReportUrl(url, sizeof(url));
	std::string report = CoopBugReportMake(text.c_str(), id, side, system, "", scrub);
	std::string note;
	bool send = AskPlayer(report, CRASHEND_CLEAN, url[0] != 0, COOP_BUG_REPORT_FILE " in the game's folder", note, INVALID_HANDLE_VALUE,
		false, 0, id, joins != 0);
	if(!note.empty()) report = CoopBugReportMake(text.c_str(), id, side, system, note.c_str(), scrub);	// the note after the head lines
	BesideLog(saved, sizeof(saved), log, COOP_BUG_REPORT_FILE);
	FILE *f = fopen(saved, "wb");
	if(f){
		fwrite(report.data(), 1, report.size(), f);
		fclose(f);
	}
	int result = BUGEXIT_CLOSED;
	if(!send) snprintf(said, sizeof(said), "the player closed the window without sending (%u bytes, note of %u)", (unsigned)report.size(),
		(unsigned)note.size());
	else{
		bool ok = SendReport(url, report, said, sizeof(said));
		result = ok ? BUGEXIT_SENT : BUGEXIT_NOTSENT;
		size_t n = strlen(said);
		snprintf(said + n, sizeof(said) - n, " (%u bytes, note of %u)", (unsigned)report.size(), (unsigned)note.size());
	}
	BesideLog(saved, sizeof(saved), log, COOP_BUG_SAID_FILE);
	f = fopen(saved, "wb");
	if(f){
		fputs(said, f);
		fclose(f);
	}
	GameToFront((DWORD)pid);
	return result;
}

extern "C" void CALLBACK
CoopCrashWatch(HWND, HINSTANCE, LPSTR args, int)
{
	if(args && !strncmp(args, "bug ", 4)) ExitProcess((UINT)BugWindow(args + 4));	// rundll32's own exit code says nothing
	if(args) Watch(args);
}

// ---- the bug report (pause CO-OP page, REPORT BUG): this game's log, scrubbed, sent from a thread of the game itself; the partner's
// game sends its own under the same id (shared/coop_bugreport.cpp)
#define COOP_BUG_ID_BYTES 8
static struct {
	char id[2 * COOP_BUG_ID_BYTES + 1];
	char side[8];
	std::string note;
	volatile LONG busy;	// a send is under way: a second press waits for it
	volatile LONG result;	// 1 sent, -1 not sent, 0 nothing new; taken by CoopBugReportResult
	char said[256];
} bug;

static DWORD WINAPI
BugThread(LPVOID)
{
	char mode[16], url[512], system[160], saved[MAX_PATH];
	ReportMode(mode, sizeof(mode));
	ReportUrl(url, sizeof(url));
	std::string text = ReadLog(watchLog);
	CoopCrashScrub scrub;
	MachineScrub(scrub);
	SystemLine(system, sizeof(system));
	std::string report = CoopBugReportMake(text.c_str(), bug.id, bug.side, system, bug.note.c_str(), scrub);
	snprintf(saved, sizeof(saved), "%s", watchLog);
	char *slash = strrchr(saved, '\\'), *fwd = strrchr(saved, '/');
	char *name = slash > fwd ? slash + 1 : fwd ? fwd + 1 : saved;
	snprintf(name, sizeof(saved) - (name - saved), "%s", COOP_BUG_REPORT_FILE);
	FILE *f = fopen(saved, "wb");
	if(f){
		fwrite(report.data(), 1, report.size(), f);
		fclose(f);
	}
	bool ok = false;
	if(!strcmp(mode, "off") || !strcmp(mode, "no")) snprintf(bug.said, sizeof(bug.said), "reports are off here ([crash] report=off)");
	else if(!url[0]) snprintf(bug.said, sizeof(bug.said), "no [crash] url");
	else ok = SendReport(url, report, bug.said, sizeof(bug.said));
	Log("[COOP] bug report %s (%s, %u bytes): %s: %s", bug.id, bug.side, (unsigned)report.size(), ok ? "sent" : "not sent", bug.said);
	InterlockedExchange(&bug.result, ok ? 1 : -1);
	InterlockedExchange(&bug.busy, 0);
	return 0;
}

// a new report's id, random (the server groups the two games' reports by it)
static void
NewBugId(char *id, size_t idSize)
{
	typedef BOOLEAN (WINAPI *GenRandomFn)(PVOID, ULONG);
	HMODULE adv = LoadLibraryA("advapi32.dll");
	GenRandomFn gen = adv ? (GenRandomFn)(void*)GetProcAddress(adv, "SystemFunction036") : nullptr;
	unsigned char bytes[COOP_BUG_ID_BYTES] = {};
	if(!gen || !gen(bytes, sizeof(bytes))){
		LARGE_INTEGER t;
		QueryPerformanceCounter(&t);
		for(int i = 0; i < COOP_BUG_ID_BYTES; i++) bytes[i] = (unsigned char)((t.QuadPart >> (i * 8)) ^ (GetCurrentProcessId() * 131 + i));
	}
	for(int i = 0; i < COOP_BUG_ID_BYTES && 2 * i + 2 < (int)idSize; i++) snprintf(id + 2 * i, 3, "%02x", bytes[i]);
}

bool
CoopBugReportStart(char *id, size_t idSize, const char *side, const char *note)
{
	if(InterlockedCompareExchange(&bug.busy, 1, 0) != 0) return false;
	if(!id[0]) NewBugId(id, idSize);
	snprintf(bug.id, sizeof(bug.id), "%s", id);
	snprintf(bug.side, sizeof(bug.side), "%s", side);
	bug.note = note ? note : "";
	fflush(stdout);	// the log as it is now, every line written
	HANDLE t = CreateThread(nullptr, 0, BugThread, nullptr, 0, nullptr);
	if(!t){
		InterlockedExchange(&bug.busy, 0);
		return false;
	}
	CloseHandle(t);
	return true;
}

// REPORT BUG with [crash] report=ask: the crash handler's window (BugWindow, a watcher process) shows the report and takes the player's
// note while the game runs on; the game does not wait for it (CoopBugReportResult hears how it ended). 1 opened, 0 a report is still
// under way, -1 the window did not start (the caller sends without a note)
static HANDLE bugWindow;
int
CoopBugReportOpen(char *id, size_t idSize, const char *side, bool joins)
{
	if(InterlockedCompareExchange(&bug.busy, 1, 0) != 0) return 0;
	if(!id[0]) NewBugId(id, idSize);
	snprintf(bug.id, sizeof(bug.id), "%s", id);
	snprintf(bug.side, sizeof(bug.side), "%s", side);
	char said[MAX_PATH];
	BesideLog(said, sizeof(said), watchLog, COOP_BUG_SAID_FILE);
	DeleteFileA(said);	// an earlier window's word is not this one's
	fflush(stdout);	// the log as it is now, every line written: the window reads it
	char mode[96];
	snprintf(mode, sizeof(mode), "bug %s %s %d %lu", bug.id, bug.side, joins ? 1 : 0, (unsigned long)GetCurrentProcessId());
	if(!StartWatcher(mode, watchLog, &bugWindow)){
		bugWindow = nullptr;
		InterlockedExchange(&bug.busy, 0);
		return -1;
	}
	Log("[COOP] bug report %s (%s): the report window is open", bug.id, bug.side);
	return 1;
}

// the window ended: its result for CoopBugReportResult, its word in the log
static void
BugWindowDone(void)
{
	DWORD code = 0;
	if(!GetExitCodeProcess(bugWindow, &code)) code = BUGEXIT_NOTSENT;
	CloseHandle(bugWindow);
	bugWindow = nullptr;
	char path[MAX_PATH];
	BesideLog(path, sizeof(path), watchLog, COOP_BUG_SAID_FILE);
	bug.said[0] = 0;
	FILE *f = fopen(path, "rb");
	if(f){
		size_t n = fread(bug.said, 1, sizeof(bug.said) - 1, f);
		bug.said[n] = 0;
		fclose(f);
		DeleteFileA(path);
	}
	if(!bug.said[0]) snprintf(bug.said, sizeof(bug.said), "the report window ended with code %lu", (unsigned long)code);
	Log("[COOP] bug report %s (%s, window): %s: %s", bug.id, bug.side, code == BUGEXIT_SENT ? "sent" : "not sent", bug.said);
	InterlockedExchange(&bug.result, code == BUGEXIT_SENT ? 1 : code == BUGEXIT_CLOSED ? 2 : -1);
	InterlockedExchange(&bug.busy, 0);
}

#ifdef COOP_TESTHOOKS
// test only: the report window (another process) as a player would use it: the note typed, then Send or Don't send
bool
CoopBugReportTestPress(bool send, const char *note)
{
	HWND w = FindWindowW(L"CoopCrashReport", nullptr);
	if(!w) return false;
	HWND box = GetDlgItem(w, ID_NOTE), button = GetDlgItem(w, send ? ID_SEND : ID_DONT);
	if(!box || !button) return false;
	if(note) SendMessageW(box, WM_SETTEXT, 0, (LPARAM)WinWide(note).c_str());
	PostMessageW(button, BM_CLICK, 0, 0);
	return true;
}
#endif

int
CoopBugReportResult(char *out, size_t size)
{
	if(bugWindow && WaitForSingleObject(bugWindow, 0) == WAIT_OBJECT_0) BugWindowDone();
	LONG r = InterlockedExchange(&bug.result, 0);
	if(r) snprintf(out, size, "%s", bug.said);
	return (int)r;
}
