// The modules and mods of the process: the log of what is loaded beside the game and co-op, and the list the co-op check compares
// between the two players (GameMods).
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include "patch.h"
#include "game.h"
#include "coop_rules.h"

#define MAX_MODULES 512
// The modules loaded in the process (at most MAX_MODULES) and the one holding the code at `inside`; -1 when they cannot be listed.
static int
ListModules(HMODULE *mods, HMODULE *self, const void *inside)
{
	DWORD need = 0;
	GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)inside, self);
	if(!EnumProcessModules(GetCurrentProcess(), mods, sizeof(HMODULE) * MAX_MODULES, &need)) return -1;
	int n = need / sizeof(HMODULE);
	return n > MAX_MODULES ? MAX_MODULES : n;
}

// A module that is neither the exe nor `self`: its file path into `path`.
static bool
OtherModulePath(HMODULE mod, HMODULE self, char *path)
{
	return mod != GetModuleHandleA(nullptr) && mod != self && GetModuleFileNameA(mod, path, MAX_PATH);
}

// The log's list of modules, each named once, by path. Those in the Windows directory are not named (Wine's builtins sit there too), nor
// the plugin for the game's other exe, which comes in the same download and does not stay loaded (coopoff.h).
static std::string namedModules;	// "\n<path>\n" of each; changed under the loader's lock, or once no notification can come
static bool
NameModule(const char *path)
{
	char win[MAX_PATH];
	UINT winLen = GetWindowsDirectoryA(win, sizeof(win));
	if(winLen && !_strnicmp(path, win, winLen)) return false;
	const char *file = strrchr(path, '\\');
	if(gameInfo.otherDll && file && !_stricmp(file + 1, gameInfo.otherDll)) return true;
	std::string key = std::string("\n") + path + "\n";
	if(namedModules.find(key) == std::string::npos){
		namedModules += key;
		Log("[COOP] module: %s", path);
	}
	return true;
}

// Names every module but the exe and this one; how many were beside the game and of Windows. False when they cannot be listed.
static bool
NameModules(int *other, int *system)
{
	HMODULE mods[MAX_MODULES], self;
	int n = ListModules(mods, &self, (const void *)&NameModules);
	if(n < 0){
		Log("[COOP] modules: cannot be listed");
		return false;
	}
	*other = *system = 0;
	for(int i = 0; i < n; i++){
		char path[MAX_PATH];
		if(OtherModulePath(mods[i], self, path)) NameModule(path) ? ++*other : ++*system;
	}
	return true;
}

// ntdll's notice of a module being loaded, before its DllMain runs: a mod that crashes in there is named too. Not in the SDK's headers.
struct LoadedName
{
	USHORT length, maxLength;	// in bytes
	const wchar_t *text;
};
struct LoadedData
{
	ULONG flags;
	const LoadedName *path, *name;
	void *base;
	ULONG size;
};
typedef void (CALLBACK *LoadedFn)(ULONG reason, const LoadedData *data, void *context);
static void *loadCookie;
static void CALLBACK
ModuleLoaded(ULONG reason, const LoadedData *data, void *)
{
	if(reason != 1) return;	// 1 loaded, 2 unloaded
	char path[MAX_PATH];
	int n = WideCharToMultiByte(CP_ACP, 0, data->path->text, data->path->length / 2, path, sizeof(path) - 1, nullptr, nullptr);
	path[n] = 0;
	// the sound system tries every driver of its own folder and drops most again: the game's files, not mods
	char lower[MAX_PATH];
	snprintf(lower, sizeof(lower), "%s", path);
	CharLowerA(lower);
	if(n && !strstr(lower, "\\mss\\")) NameModule(path);
}

void
LogModulesStart(void)
{
	int other, system;
	NameModules(&other, &system);
	typedef LONG (NTAPI *RegisterFn)(ULONG, LoadedFn, void *, void **);
	RegisterFn reg = (RegisterFn)GetProcAddress(GetModuleHandleA("ntdll.dll"), "LdrRegisterDllNotification");
	if(reg) reg(0, ModuleLoaded, nullptr, &loadCookie);	// without it the later ones are named at the menu
}

void
LogModulesEnd(void)
{
	typedef LONG (NTAPI *UnregisterFn)(void *);
	UnregisterFn unreg = (UnregisterFn)GetProcAddress(GetModuleHandleA("ntdll.dll"), "LdrUnregisterDllNotification");
	if(unreg && loadCookie) unreg(loadCookie);
	int other, system;
	if(NameModules(&other, &system)) Log("[COOP] modules: %d beside the game and co-op listed above, %d of Windows", other, system);
}

// The mods this game runs, for the co-op check that both players run the same (coop_net.cpp ApplyMods): every module loaded from the game's
// folder (other plugins, wrappers; its file size), and every settings file (.ini .cfg .toml) in scripts\ and in a folder of the game's that the
// original has none of (a mod's own folder; its contents). The co-op plugin's own files are left out (the version check covers the plugin; its
// keys may differ). No game names here: a folder the original game has is any that holds none of these files.
static void
ModName(char *out, const char *name)	// 19 characters at most: a long one keeps its end
{
	size_t l = strlen(name);
	if(l <= 19) strcpy(out, name);
	else{
		out[0] = '~';
		strcpy(out + 1, name + l - 18);
	}
}
static bool
OwnFile(const char *name) { return !_strnicmp(name, "coop", 4); }
static int
AddSettings(CoopMod *out, int n, int max, const char *dir, const char *rel)
{
	static const char *exts[] = { "*.ini", "*.cfg", "*.toml" };
	for(const char *ext : exts){
		char pat[MAX_PATH];
		snprintf(pat, sizeof(pat), "%s\\%s", dir, ext);
		WIN32_FIND_DATAA fd;
		HANDLE h = FindFirstFileA(pat, &fd);
		if(h == INVALID_HANDLE_VALUE) continue;
		do{
			if(n >= max || (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || OwnFile(fd.cFileName)) continue;
			char path[MAX_PATH];
			snprintf(path, sizeof(path), "%s\\%s", dir, fd.cFileName);
			FILE *f = fopen(path, "rb");
			if(!f) continue;
			uint32_t hash = 2166136261u;
			for(int c = fgetc(f); c != EOF; c = fgetc(f)) if(c != '\r') hash = (hash ^ (uint8_t)c) * 16777619u;
			fclose(f);
			char name[MAX_PATH];
			snprintf(name, sizeof(name), "%s/%s", rel, fd.cFileName);
			memset(&out[n], 0, sizeof(out[n]));
			ModName(out[n].name, name);
			out[n].hash = hash ? hash : 1;
			n++;
		}while(FindNextFileA(h, &fd));
		FindClose(h);
	}
	return n;
}
int
GameMods(CoopMod *out, int max)
{
	char dir[MAX_PATH];
	GetModuleFileNameA(nullptr, dir, sizeof(dir));
	char *slash = strrchr(dir, '\\');
	if(slash) *slash = 0;
	size_t dl = strlen(dir);
	int n = 0;
	HMODULE mods[MAX_MODULES], self;
	int count = ListModules(mods, &self, (const void *)&GameMods);
	if(count > 0)
		for(int i = 0; i < count && n < max; i++){
			char path[MAX_PATH];
			if(!OtherModulePath(mods[i], self, path)) continue;
			if(_strnicmp(path, dir, dl) || path[dl] != '\\') continue;	// Windows' own, or another folder's
			WIN32_FILE_ATTRIBUTE_DATA fa;
			if(!GetFileAttributesExA(path, GetFileExInfoStandard, &fa)) continue;
			const char *base = strrchr(path, '\\') + 1;
			memset(&out[n], 0, sizeof(out[n]));
			ModName(out[n].name, base);
			out[n].hash = fa.nFileSizeLow ? fa.nFileSizeLow : 1;
			n++;
		}
	char sub[MAX_PATH];
	snprintf(sub, sizeof(sub), "%s\\scripts", dir);
	n = AddSettings(out, n, max, sub, "scripts");
	char pat[MAX_PATH];
	snprintf(pat, sizeof(pat), "%s\\*", dir);
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA(pat, &fd);
	if(h != INVALID_HANDLE_VALUE){
		do{
			// data: the content check's (SendContent)
			if(!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.' || !_stricmp(fd.cFileName, "scripts")
				|| !_stricmp(fd.cFileName, "logs") || !_stricmp(fd.cFileName, "data"))
				continue;
			snprintf(sub, sizeof(sub), "%s\\%s", dir, fd.cFileName);
			n = AddSettings(out, n, max, sub, fd.cFileName);
		}while(FindNextFileA(h, &fd));
		FindClose(h);
	}
	return n;
}
