// update.cpp -- a newer release of the mod offered at the game's start, installed from GitHub if the player says so (docs/UPDATES.md).
// DllMain starts the check on a thread (the GitHub API's list of releases; shared/coop_update.cpp picks the one to offer) and hooks the
// exe's own CreateWindowExA: the game's first window waits for the check (at most UPDATE_WAIT_MS) and, before it opens, the player is
// asked. Install: the plugin and the release's checksum file are downloaded, the plugin's SHA-256 must match and it must be a 32-bit
// DLL; the running plugin is renamed aside (a loaded DLL can be renamed, not overwritten), the new one takes its name, and the game starts
// again. The old file is deleted at the next start.
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include "game.h"
#include "coop_types.h"
#include "coop_update.h"
#include "win.h"

#ifndef COOP_VERSION
#define COOP_VERSION "0.0.0"
#endif
#ifndef COOP_DLL_NAME
#define COOP_DLL_NAME "coop.asi"
#endif
#ifndef COOP_UPDATE_REPO
#define COOP_UPDATE_REPO ""	// game.env REPO=: none, no check (the settings file's [update] url= can still name a list)
#endif
#define UPDATE_WAIT_MS 6000	// the most the game's window waits for the check: an offline machine starts the game this much later at worst
#define UPDATE_LIST_MAX (4u * 1024 * 1024)
#define UPDATE_SUMS_MAX (64u * 1024)
#define UPDATE_FILE_MAX (32u * 1024 * 1024)
#define UPDATE_NOTES_MAX 6000
#define UPDATED_ENV "COOP_UPDATED"	// the version the game was started again with: no check that start (a loop guard)
#define UPDATED_PID_ENV "COOP_UPDATED_PID"	// the game that started it: waited for, so two games never run at once

extern "C" IMAGE_DOS_HEADER __ImageBase;

typedef HWND (WINAPI *CreateWindowExAFn)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);

static struct {
	char asi[MAX_PATH], ini[MAX_PATH];
	char answer[16];	// "ask", or a test's own: "install", "no", "skip"
	char url[512];
	bool dev;
	volatile LONG started, asked;
	HANDLE ready;	// the check ended
	bool found;
	CoopRelease rel;
	CreateWindowExAFn createWindow;	// the exe's import before us
	void **slot;	// its import slot
} upd;

// "ask", "off", or in a test build the test's own answer
static void
UpdateMode(char *out, size_t size)
{
	GetPrivateProfileStringA("update", "check", "ask", out, (DWORD)size, upd.ini);
#ifdef COOP_TESTHOOKS
	const char *t = TestEnv("COOP_UPDATE");	// a test build checks only when told: no scenario waits for GitHub
	snprintf(out, size, "%s", !t ? "off" : !strcmp(t, "1") ? "ask" : t);
#endif
}

// ---- the check (its own thread)
static DWORD WINAPI
CheckThread(LPVOID)
{
	DWORD status = 0;
	std::string list;
	char err[256];
	if(!WinHttp("GET", upd.url, L"Accept: application/vnd.github+json\r\n", "", 5000, UPDATE_LIST_MAX, status, list, err, sizeof(err)))
		Log("[COOP] update: no check (%s)", err);
	else if(status != 200) Log("[COOP] update: no check (the server said %lu)", (unsigned long)status);
	else if(!CoopUpdatePick(list.c_str(), COOP_VERSION, upd.dev, COOP_DLL_NAME, upd.rel))
		Log("[COOP] update: %s is the newest (%s)", COOP_VERSION, upd.dev ? "development builds too" : "releases");
	else{
		char skip[64];
		GetPrivateProfileStringA("update", "skip", "", skip, sizeof(skip), upd.ini);
		upd.found = CoopVersionCompare(skip, upd.rel.version.c_str()) != 0;
		Log("[COOP] update: %s is out (this is %s)%s", upd.rel.version.c_str(), COOP_VERSION, upd.found ? "" : ", the player skips it");
	}
	SetEvent(upd.ready);
	return 0;
}

// ---- installing
static std::string
Sibling(const char *ext)
{
	return std::string(upd.asi) + ext;
}

static bool
Fetch(const std::string &url, size_t maxBytes, std::string &out, const char *what, char *err, size_t size)
{
	DWORD status = 0;
	char why[200];
	if(!WinHttp("GET", url.c_str(), nullptr, "", 30000, maxBytes, status, out, why, sizeof(why))){
		snprintf(err, size, "%s could not be downloaded: %s", what, why);
		return false;
	}
	if(status != 200){
		snprintf(err, size, "%s could not be downloaded: the server said %lu", what, (unsigned long)status);
		return false;
	}
	return true;
}

// download, check, put in place of the running plugin; false: nothing changed, err says why
static bool
Install(char *err, size_t size)
{
	std::string sums, file;
	if(!Fetch(upd.rel.sumsUrl, UPDATE_SUMS_MAX, sums, "the checksum file", err, size)) return false;
	std::string want = CoopSumsFind(sums.c_str(), COOP_DLL_NAME);
	if(want.empty()){
		snprintf(err, size, "the release's checksum file does not list %s", COOP_DLL_NAME);
		return false;
	}
	if(!Fetch(upd.rel.assetUrl, UPDATE_FILE_MAX, file, COOP_DLL_NAME, err, size)) return false;
	if(CoopSha256Hex(file.data(), file.size()) != want){
		snprintf(err, size, "the download does not match its checksum");
		return false;
	}
	if(!CoopLooksLikeDll32(file.data(), file.size())){
		snprintf(err, size, "the download is not a plugin");
		return false;
	}
	std::string fresh = Sibling(".new"), old = Sibling(".old");
	HANDLE f = CreateFileA(fresh.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	DWORD put = 0;
	bool written = f != INVALID_HANDLE_VALUE && WriteFile(f, file.data(), (DWORD)file.size(), &put, nullptr) && put == file.size()
		&& FlushFileBuffers(f);
	if(f != INVALID_HANDLE_VALUE) CloseHandle(f);
	if(!written){
		snprintf(err, size, "%s could not be written beside the plugin (error %lu): is the game's folder read-only?", fresh.c_str(),
			(unsigned long)GetLastError());
		DeleteFileA(fresh.c_str());
		return false;
	}
	if(!MoveFileExA(upd.asi, old.c_str(), MOVEFILE_REPLACE_EXISTING)){
		snprintf(err, size, "the running plugin could not be moved aside (error %lu); the new one is %s", (unsigned long)GetLastError(),
			fresh.c_str());
		return false;
	}
	if(!MoveFileExA(fresh.c_str(), upd.asi, MOVEFILE_REPLACE_EXISTING)){
		snprintf(err, size, "the new plugin could not take its place (error %lu); it is %s", (unsigned long)GetLastError(), fresh.c_str());
		MoveFileExA(old.c_str(), upd.asi, MOVEFILE_REPLACE_EXISTING);	// the old one back
		return false;
	}
	return true;
}

// the game again, with the new plugin: true does not return
static void
Restart(void)
{
	char exe[MAX_PATH], pid[16];
	GetModuleFileNameA(nullptr, exe, sizeof(exe));
	snprintf(pid, sizeof(pid), "%lu", (unsigned long)GetCurrentProcessId());
	SetEnvironmentVariableA(UPDATED_ENV, upd.rel.version.c_str());
	SetEnvironmentVariableA(UPDATED_PID_ENV, pid);
	std::string cmd = GetCommandLineA();
	STARTUPINFOA si = {};
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESTDHANDLES;	// none: our stdout is the log, and a game started with it could not move it aside
	PROCESS_INFORMATION pi;
	if(CreateProcessA(exe, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)){
		Log("[COOP] update: %s installed, the game starts again", upd.rel.version.c_str());
		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
		Log("[COOP] process exits normally");	// ExitProcess skips the atexit line: without it the new game called this end a kill
		ExitProcess(0);
	}
	Log("[COOP] update: %s installed; the game did not start again (error %lu)", upd.rel.version.c_str(), (unsigned long)GetLastError());
	SetEnvironmentVariableA(UPDATED_ENV, nullptr);
	SetEnvironmentVariableA(UPDATED_PID_ENV, nullptr);
	MessageBoxW(nullptr, L"The update is installed: it is used from the next start of the game.",
		WinWide(std::string(gameInfo.name) + " co-op").c_str(), MB_OK | MB_ICONINFORMATION);
}

// ---- the window that asks
enum { ID_INSTALL = 201, ID_LATER, ID_SKIP, WM_INSTALLED = WM_APP + 1 };
enum { PICK_LATER, PICK_INSTALL, PICK_SKIP };
static int pick;
static bool askDone, installOk;
static char installErr[400];
static HWND headText;

static DWORD WINAPI
InstallThread(LPVOID w)
{
	installOk = Install(installErr, sizeof(installErr));
	PostMessageW((HWND)w, WM_INSTALLED, 0, 0);
	return 0;
}

static bool
CanInstall(void)
{
	return !upd.rel.assetUrl.empty() && !upd.rel.sumsUrl.empty();
}

static LRESULT CALLBACK
AskProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	switch(msg){
	case WM_COMMAND:
		if(LOWORD(wp) == ID_INSTALL && CanInstall()){
			pick = PICK_INSTALL;
			SetWindowTextW(headText, WinWide("Downloading version " + upd.rel.version + "...").c_str());
			for(int id = ID_INSTALL; id <= ID_SKIP; id++) EnableWindow(GetDlgItem(w, id), FALSE);
			HANDLE t = CreateThread(nullptr, 0, InstallThread, w, 0, nullptr);
			if(t) CloseHandle(t);
			else{
				snprintf(installErr, sizeof(installErr), "the download did not start (error %lu)", (unsigned long)GetLastError());
				PostMessageW(w, WM_INSTALLED, 0, 0);
			}
			return 0;
		}
		if(LOWORD(wp) == ID_INSTALL) ShellExecuteA(nullptr, "open", upd.rel.pageUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
		if(LOWORD(wp) == ID_INSTALL || LOWORD(wp) == ID_LATER || LOWORD(wp) == ID_SKIP){
			pick = LOWORD(wp) == ID_SKIP ? PICK_SKIP : PICK_LATER;
			DestroyWindow(w);
		}
		return 0;
	case WM_INSTALLED:
		DestroyWindow(w);
		return 0;
	case WM_CLOSE:
		if(pick != PICK_INSTALL) DestroyWindow(w);	// not while the download runs
		return 0;
	case WM_DESTROY:
		askDone = true;
		return 0;
	}
	return DefWindowProcW(w, msg, wp, lp);
}

static void
AskPlayer(void)
{
	WNDCLASSW wc = {};
	wc.lpfnWndProc = AskProc;
	wc.hInstance = (HINSTANCE)&__ImageBase;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
	wc.lpszClassName = L"CoopUpdate";
	RegisterClassW(&wc);
	const int W = 600, H = 440;
	std::wstring title = WinWide(std::string(gameInfo.name) + " co-op: update");
	HWND w = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, title.c_str(), WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
		(GetSystemMetrics(SM_CXSCREEN) - W) / 2, (GetSystemMetrics(SM_CYSCREEN) - H) / 2, W, H, nullptr, nullptr, wc.hInstance, nullptr);
	if(!w) return;
	HFONT ui = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
	std::string head = "Co-op " + std::string(upd.rel.prerelease ? "development build " : "version ") + upd.rel.version
		+ " is out (you have " COOP_VERSION ").";
	if(CanInstall()) head += " Install it now? It is downloaded from GitHub and checked, then the game starts again with it.";
	else head += " This release has no file the game can install by itself: its page has the download.";
	RECT rc;
	GetClientRect(w, &rc);
	int cw = rc.right - 24, ch = rc.bottom;
	headText = WinControl(w, L"STATIC", WinWide(head).c_str(), 0, 12, 10, cw, 44, 0, ui);
	HWND notes = WinControl(w, L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, 12, 58, cw, ch - 58 - 50, 0, ui);
	std::string text = CoopNotesPlain(upd.rel.notes, UPDATE_NOTES_MAX);
	SetWindowTextW(notes, WinWide(text.empty() ? "(no notes)" : text).c_str());
	WinControl(w, L"BUTTON", CanInstall() ? L"Install" : L"Open the download page", BS_DEFPUSHBUTTON | WS_TABSTOP, rc.right - 12 - 420, ch - 38,
		160, 28, ID_INSTALL, ui);
	WinControl(w, L"BUTTON", L"Not now", BS_PUSHBUTTON | WS_TABSTOP, rc.right - 12 - 250, ch - 38, 110, 28, ID_LATER, ui);
	WinControl(w, L"BUTTON", L"Skip this version", BS_PUSHBUTTON | WS_TABSTOP, rc.right - 12 - 130, ch - 38, 130, 28, ID_SKIP, ui);
	SetFocus(GetDlgItem(w, ID_INSTALL));
	SetForegroundWindow(w);
	askDone = false;
	pick = PICK_LATER;
	MSG m;
	while(!askDone && GetMessageW(&m, nullptr, 0, 0) > 0){
		if(IsDialogMessageW(w, &m)) continue;
		TranslateMessage(&m);
		DispatchMessageW(&m);
	}
}

// the release on offer: the player's answer, or a test's
static void
Offer(void)
{
	if(!strcmp(upd.answer, "install")){
		pick = PICK_INSTALL;
		installOk = Install(installErr, sizeof(installErr));
	}else if(!strcmp(upd.answer, "skip")) pick = PICK_SKIP;
	else if(!strcmp(upd.answer, "no")) pick = PICK_LATER;
	else AskPlayer();
	if(pick == PICK_SKIP){
		WritePrivateProfileStringA("update", "skip", upd.rel.version.c_str(), upd.ini);
		Log("[COOP] update: the player skips %s", upd.rel.version.c_str());
	}
	if(pick == PICK_LATER) Log("[COOP] update: not now");
	if(pick != PICK_INSTALL) return;
	if(installOk){
		Restart();
		return;
	}
	Log("[COOP] update: %s not installed: %s", upd.rel.version.c_str(), installErr);
	if(!strcmp(upd.answer, "ask")){
		std::wstring text = WinWide("The update was not installed: " + std::string(installErr) + ".\n\nThe game starts with the version"
			" you have; its page on GitHub has the download:\n" + upd.rel.pageUrl);
		MessageBoxW(nullptr, text.c_str(), WinWide(std::string(gameInfo.name) + " co-op").c_str(), MB_OK | MB_ICONWARNING);
	}
}

// ---- the game's first window waits for the check
static HWND WINAPI
CreateWindowExAHook(DWORD ex, LPCSTR cls, LPCSTR name, DWORD style, int x, int y, int cx, int cy, HWND parent, HMENU menu, HINSTANCE inst,
	LPVOID param)
{
	// a window made while the check's thread had not even started is another DLL's, made under the loader's lock: not waited for
	if(upd.started && !InterlockedExchange(&upd.asked, 1)){
		if(WaitForSingleObject(upd.ready, UPDATE_WAIT_MS) != WAIT_OBJECT_0) Log("[COOP] update: the check took too long, not asked");
		else if(upd.found) Offer();
	}
	return upd.createWindow(ex, cls, name, style, x, y, cx, cy, parent, menu, inst, param);
}

// the exe's import slot of user32's CreateWindowExA
static void **
ImportSlot(const char *dll, const char *fn)
{
	uint8_t *base = (uint8_t*)GetModuleHandleA(nullptr);
	IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
	IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if(!dir.VirtualAddress) return nullptr;
	for(IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; d++){
		if(_stricmp((const char*)(base + d->Name), dll) != 0 || !d->OriginalFirstThunk) continue;
		IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA*)(base + d->OriginalFirstThunk), *slots = (IMAGE_THUNK_DATA*)(base + d->FirstThunk);
		for(; names->u1.AddressOfData; names++, slots++){
			if(IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
			if(!strcmp((const char*)((IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData))->Name, fn)) return (void**)&slots->u1.Function;
		}
	}
	return nullptr;
}

static bool
HookCreateWindow(void)
{
	upd.slot = ImportSlot("user32.dll", "CreateWindowExA");
	if(!upd.slot) return false;
	DWORD was;
	if(!VirtualProtect(upd.slot, sizeof(void*), PAGE_READWRITE, &was)) return false;
	upd.createWindow = (CreateWindowExAFn)*upd.slot;
	*upd.slot = (void*)CreateWindowExAHook;
	VirtualProtect(upd.slot, sizeof(void*), was, &was);
	return true;
}

static DWORD WINAPI
StartThread(LPVOID)
{
	InterlockedExchange(&upd.started, 1);
	return CheckThread(nullptr);
}

// from DllMain before the log is opened: a game started again by an update waits for the one that installed it to end (its log is
// still open, and the game runs once at a time)
void
UpdateWaitForOld(void)
{
	char pid[16];
	if(!GetEnvironmentVariableA(UPDATED_PID_ENV, pid, sizeof(pid))) return;
	HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)strtoul(pid, nullptr, 10));
	if(p){
		WaitForSingleObject(p, 10000);
		CloseHandle(p);
	}
}

// from DllMain, whatever the exe's build
void
UpdateStart(void)
{
	GetModuleFileNameA((HMODULE)&__ImageBase, upd.asi, sizeof(upd.asi));
	WinIniPath(upd.ini, sizeof(upd.ini));
	DeleteFileA(Sibling(".old").c_str());	// the plugin an update replaced
	char was[64];
	if(GetEnvironmentVariableA(UPDATED_ENV, was, sizeof(was))){
		SetEnvironmentVariableA(UPDATED_ENV, nullptr);
		SetEnvironmentVariableA(UPDATED_PID_ENV, nullptr);
		Log("[COOP] update: started again after the update to %s (this is %s)", was, COOP_VERSION);
		return;
	}
	UpdateMode(upd.answer, sizeof(upd.answer));
	if(!strcmp(upd.answer, "off")) return;
	char channel[16];
	GetPrivateProfileStringA("update", "channel", CoopVersionIsPre(COOP_VERSION) ? "dev" : "stable", channel, sizeof(channel), upd.ini);
	upd.dev = !_stricmp(channel, "dev");
	char fallback[256] = "";
	if(COOP_UPDATE_REPO[0]) snprintf(fallback, sizeof(fallback), "https://api.github.com/repos/%s/releases?per_page=30", COOP_UPDATE_REPO);
	GetPrivateProfileStringA("update", "url", fallback, upd.url, sizeof(upd.url), upd.ini);
	if(const char *t = TestEnv("COOP_UPDATE_URL")) snprintf(upd.url, sizeof(upd.url), "%s", t);
	if(!upd.url[0]) return;
	upd.ready = CreateEventA(nullptr, TRUE, FALSE, nullptr);
	if(!upd.ready || !HookCreateWindow()){
		Log("[COOP] update: no check (the game's window could not be hooked)");
		return;
	}
	HANDLE t = CreateThread(nullptr, 0, StartThread, nullptr, 0, nullptr);
	if(t) CloseHandle(t);
}
