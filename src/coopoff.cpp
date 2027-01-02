// coopoff.cpp -- co-op is off in this game: the player is told why, in a window before the game's first one (firstwindow.cpp) and, when
// another mod is in the way, in the crash window (crashwatch.cpp, which reads the reason from the log). In an exe the plugin is not for,
// that window and one line in the log are all it does (docs/COOPOFF.md). Without the hooks there is no CO-OP menu, so nothing else would say
// it. "Don't show again" is kept in the settings file's [off], one line per reason and exe build, until co-op starts properly.
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include "game.h"
#include "patch.h"
#include "coopoff.h"
#include "firstwindow.h"
#include "win.h"

#ifndef COOP_VERSION
#define COOP_VERSION "0.0.0"
#endif
#ifndef COOP_UPDATE_REPO
#define COOP_UPDATE_REPO ""
#endif
#define COOPOFF_LINE "[COOP] why co-op is off: "	// the crash watcher looks for it
#define COOPOFF_SECTION "off"	// the settings file's

extern "C" IMAGE_DOS_HEADER __ImageBase;

static struct {
	bool show;
	bool wrongExe;	// nothing of ours is left once the window has closed
	std::string head, why, advice;	// the window's heading; what is wrong; what the player can do
	std::string button, page;	// the button that opens a web page, none when empty
	std::string key, detail;	// what "Don't show again" writes: the reason and the build = the mod, or which unknown exe
	char answer[16];	// "ask", or a test's own: "page", "no", "hide"
} off;

// the window is shown: "ask", or in a test build the test's own answer ("off": only the log line)
static void
OffMode(char *out, size_t size)
{
	snprintf(out, size, "ask");
#ifdef COOP_TESTHOOKS
	const char *t = TestEnv("COOP_OFF");	// a test build asks only when told: no scenario waits for a click
	snprintf(out, size, "%s", !t ? "off" : !strcmp(t, "1") ? "ask" : t);
#endif
}

// this exe's entry point: which of the unknown ones it is
static std::string
EntryPoint(void)
{
	uint8_t *base = (uint8_t*)GetModuleHandleA(nullptr);
	char s[16];
	snprintf(s, sizeof(s), "%lX", (unsigned long)((IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew))->OptionalHeader.AddressOfEntryPoint);
	return s;
}

static void
BlockedText(const char *buildName)
{
	std::string mod = patch::Changer();
	off.head = "Co-op is off: another mod is in the way";
	off.why = "Another mod" + (mod.empty() ? "" : " (" + mod + ")") + " has changed a part of " + gameInfo.name + " that co-op needs.";
	off.advice = "The log, coop-asi.log in the game's folder, has the details.\nYou can keep playing without co-op, or remove that mod first.";
	off.key = std::string("blocked-") + buildName;
	off.detail = mod.empty() ? "1" : mod;
}

// the exe is the one this game's other plugin is for
static bool
OtherPluginsExe(const char *buildName)
{
	return gameInfo.otherBuild && !strcmp(buildName, gameInfo.otherBuild);
}

static bool
OtherPluginLoaded(void)
{
	return gameInfo.otherDll && GetModuleHandleA(gameInfo.otherDll);
}

// the other plugin is loaded, or lies beside this one and the ASI loader loads it too
static bool
OtherPluginHere(void)
{
	char path[MAX_PATH];
	if(!gameInfo.otherDll) return false;
	if(OtherPluginLoaded()) return true;
	GetModuleFileNameA((HMODULE)&__ImageBase, path, sizeof(path));
	char *name = strrchr(path, '\\');
	if(!name || (size_t)(name + 1 - path) + strlen(gameInfo.otherDll) >= sizeof(path)) return false;
	snprintf(name + 1, sizeof(path) - (size_t)(name + 1 - path), "%s", gameInfo.otherDll);
	return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

static void
WrongExeText(int build, const char *buildName)
{
	std::string game = gameInfo.name, needs = gameInfo.build ? gameInfo.build : "1.0";
	off.head = "Co-op is off: this game version is not supported";
	off.key = std::string("exe-") + buildName;
	off.detail = build ? "1" : EntryPoint();
	if(!build) off.why = "This version of " + game + " is not recognised.";
	else if(!strcmp(buildName, "Steam")) off.why = "You have the Steam version of " + game + ".";
	else off.why = "You have version " + std::string(buildName) + " of " + game + ".";
	if(OtherPluginsExe(buildName)){	// its plugin is not installed: an update fetched this one alone, or the file was removed
		std::string version = COOP_VERSION;
		version = version.substr(0, version.find('-'));	// a development build's file is named without its suffix
		off.why += std::string(" Co-op needs the file ") + gameInfo.otherDll + " for it.";
		off.advice = std::string("Get ") + gameInfo.otherZip + "-" + version + ".zip, which has it, or keep playing without co-op.";
		off.button = "Open the downloads";
		off.page = "https://github.com/" COOP_UPDATE_REPO "/releases";
		return;
	}
	off.why += " Co-op needs the " + needs + (gameInfo.otherBuild ? std::string(" or ") + gameInfo.otherBuild : "") + " exe.";
	off.advice = "You can keep playing without co-op, or downgrade the game first.";
	off.button = "How to downgrade";
	off.page = gameInfo.downgradePage ? gameInfo.downgradePage : "";
}

// the window before the game's first one, unless the player ticked "Don't show again" for this; false: it will not be shown
static bool
ShowLater(void)
{
	char ini[MAX_PATH], was[MAX_PATH];
	WinIniPath(ini, sizeof(ini));
	OffMode(off.answer, sizeof(off.answer));
	if(!strcmp(off.answer, "off")) return false;
	GetPrivateProfileStringA(COOPOFF_SECTION, off.key.c_str(), "", was, sizeof(was), ini);
	if(off.detail == was){
		Log("[COOP] co-op off: the player is not told again ([" COOPOFF_SECTION "] %s)", off.key.c_str());
		return false;
	}
	off.show = FirstWindowHook();
	if(!off.show) Log("[COOP] co-op off: the player is not told (the game's window could not be hooked)");
	return off.show;
}

bool
CoopOffWrongExe(int build, const char *buildName, const char *log)
{
	// two plugins, one per exe, come in one download: the one for this exe runs, and for an exe neither is for the 1.0 one speaks
	bool second = gameInfo.otherBuild && !strcmp(gameInfo.otherBuild, "1.0");
	if((OtherPluginsExe(buildName) || second) && OtherPluginHere()) return false;
	WrongExeText(build, buildName);
	// Log() is not open and stays so. Added at the end: the last session's lines are still there for a report
	HANDLE f = CreateFileA(log, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if(f != INVALID_HANDLE_VALUE){
		std::string line = std::string("[COOP] version " COOP_VERSION ", exe ") + buildName + ": co-op is off, nothing of it runs. " + off.why + "\n";
		DWORD put;
		WriteFile(f, line.data(), (DWORD)line.size(), &put, nullptr);
		CloseHandle(f);
	}
	off.wrongExe = true;
	return ShowLater();
}

void
CoopOffStart(bool on, const char *buildName)
{
	if(on){
		char ini[MAX_PATH], was[MAX_PATH];
		WinIniPath(ini, sizeof(ini));
		if(GetPrivateProfileSectionA(COOPOFF_SECTION, was, sizeof(was), ini)) WritePrivateProfileStringA(COOPOFF_SECTION, nullptr, nullptr, ini);
		return;
	}
	BlockedText(buildName);
	Log(COOPOFF_LINE "%s", off.why.c_str());
	ShowLater();
}

std::string
CoopOffFromLog(const std::string &log)
{
	size_t at = log.find(COOPOFF_LINE);
	if(at == std::string::npos) return "";
	at += strlen(COOPOFF_LINE);
	return log.substr(at, log.find_first_of("\r\n", at) - at);
}

// ---- the window
enum { ID_PAGE = 301, ID_PLAY, ID_HIDE };
enum { PICK_PLAY, PICK_PAGE };
static int pick;
static bool offDone, hide;

static LRESULT CALLBACK
OffProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	switch(msg){
	case WM_COMMAND:
		if(LOWORD(wp) == ID_PAGE) pick = PICK_PAGE;
		// Enter and Esc come as IDOK and IDCANCEL
		if(LOWORD(wp) == ID_PAGE || LOWORD(wp) == ID_PLAY || LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) SendMessageW(w, WM_CLOSE, 0, 0);
		return 0;
	case WM_CLOSE:
		hide = IsDlgButtonChecked(w, ID_HIDE) == BST_CHECKED;
		DestroyWindow(w);
		return 0;
	case WM_DESTROY:
		offDone = true;
		return 0;
	}
	return DefWindowProcW(w, msg, wp, lp);
}

static void
TellPlayer(void)
{
	WNDCLASSW wc = {};
	wc.lpfnWndProc = OffProc;
	wc.hInstance = (HINSTANCE)&__ImageBase;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
	wc.lpszClassName = L"CoopOff";
	RegisterClassW(&wc);
	const int W = 520, H = 220;
	HWND w = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, WinWide(std::string(gameInfo.name) + " co-op").c_str(),
		WS_CAPTION | WS_SYSMENU | WS_VISIBLE, (GetSystemMetrics(SM_CXSCREEN) - W) / 2, (GetSystemMetrics(SM_CYSCREEN) - H) / 2, W, H,
		nullptr, nullptr, wc.hInstance, nullptr);
	if(!w){
		Log("[COOP] co-op off: the window did not open (error %lu)", (unsigned long)GetLastError());
		return;
	}
	HFONT ui = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
	LOGFONTW lf = {};
	GetObjectW(ui, sizeof(lf), &lf);
	lf.lfWeight = FW_BOLD;
	HFONT bold = CreateFontIndirectW(&lf);
	RECT rc;
	GetClientRect(w, &rc);
	int cw = rc.right - 32, ch = rc.bottom;
	WinControl(w, L"STATIC", WinWide(off.head).c_str(), SS_NOPREFIX, 16, 16, cw, 18, 0, bold ? bold : ui);
	WinControl(w, L"STATIC", WinWide(off.why + "\n\n" + off.advice).c_str(), SS_NOPREFIX, 16, 42, cw, ch - 42 - 52, 0, ui);
	WinControl(w, L"BUTTON", L"Don't show again", BS_AUTOCHECKBOX | WS_TABSTOP, 16, ch - 36, 140, 20, ID_HIDE, ui);
	if(!off.page.empty()) WinControl(w, L"BUTTON", WinWide(off.button).c_str(), BS_PUSHBUTTON | WS_TABSTOP, rc.right - 16 - 290, ch - 40, 140, 28,
		ID_PAGE, ui);
	WinControl(w, L"BUTTON", L"Play without co-op", BS_DEFPUSHBUTTON | WS_TABSTOP, rc.right - 16 - 140, ch - 40, 140, 28, ID_PLAY, ui);
	SetForegroundWindow(w);
	SetFocus(GetDlgItem(w, ID_PLAY));
	Log("[COOP] co-op off: the player is told");
	MSG m;
	while(!offDone && GetMessageW(&m, nullptr, 0, 0) > 0){
		if(IsDialogMessageW(w, &m)) continue;
		TranslateMessage(&m);
		DispatchMessageW(&m);
	}
	if(bold) DeleteObject(bold);
	UnregisterClassW(wc.lpszClassName, wc.hInstance);
}

// its own thread: a browser that is slow to start does not hold the game
static DWORD WINAPI
PageThread(LPVOID)
{
	INT_PTR r = (INT_PTR)ShellExecuteA(nullptr, "open", off.page.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
	if(r <= 32) Log("[COOP] co-op off: %s did not open (error %d)", off.page.c_str(), (int)r);
	return 0;
}

void
CoopOffAtFirstWindow(void)
{
	if(!off.show) return;
	// the plugin stays loaded, idle: the ASI loader keeps its handle, and another mod may have hooked the same import over ours
	if(off.wrongExe) FirstWindowUnhook();
	if(off.wrongExe && OtherPluginLoaded()) return;	// from another folder, after this one: it speaks for co-op
	if(!strcmp(off.answer, "ask")) TellPlayer();
	else{
		pick = !strcmp(off.answer, "page") ? PICK_PAGE : PICK_PLAY;
		hide = !strcmp(off.answer, "hide");
	}
	if(hide){
		char ini[MAX_PATH];
		WinIniPath(ini, sizeof(ini));
		WritePrivateProfileStringA(COOPOFF_SECTION, off.key.c_str(), off.detail.c_str(), ini);
	}
	Log("[COOP] co-op off: the game goes on without it%s%s", pick == PICK_PAGE ? ", the page is opened" : "", hide ? ", not shown again" : "");
	if(pick != PICK_PAGE) return;
	HANDLE t = CreateThread(nullptr, 0, PageThread, nullptr, 0, nullptr);
	if(t) CloseHandle(t);
}
