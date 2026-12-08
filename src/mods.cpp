// The modules and mods of the process: the log of what is loaded beside the game and co-op, and the list the co-op check compares
// between the two players (GameMods).
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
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

// every module but the exe and this one, once: those in the Windows directory are counted, not named (Wine's builtins sit there too)
void LogModules(void)
{
	static bool said;
	if(said) return;
	said = true;
	HMODULE mods[MAX_MODULES], self;
	int n = ListModules(mods, &self, (const void *)&LogModules);
	if(n < 0){
		Log("[COOP] modules: cannot be listed");
		return;
	}
	char win[MAX_PATH];
	UINT wl = GetWindowsDirectoryA(win, sizeof(win));
	int system = 0, other = 0;
	for(int i = 0; i < n; i++){
		char path[MAX_PATH];
		if(!OtherModulePath(mods[i], self, path)) continue;
		if(wl && !_strnicmp(path, win, wl)){
			system++;
			continue;
		}
		Log("[COOP] module: %s", path);
		other++;
	}
	Log("[COOP] modules: %d beside the game and co-op listed above, %d of Windows", other, system);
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
