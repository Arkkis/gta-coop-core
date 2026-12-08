// The extras' way in (docs/PLUGINS.md): the export CoopPluginApi, and at co-op's first frame CoopPluginInit of every other module that
// exports one. The registry itself is the shared coop_plugins.cpp; the interface an extra sees is coop_plugin.h alone.
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
#include "coop_plugins.h"

extern "C" __declspec(dllexport) const CoopApi *COOP_PLUGIN_CALL
CoopPluginApi(uint32_t interfaceVersion)
{
	return CoopPluginApiFor(interfaceVersion);
}

#define COOP_SCAN_MODULES 512
void
PluginScan(void)
{
	HMODULE mods[COOP_SCAN_MODULES], self = nullptr;
	DWORD need = 0;
	GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&PluginScan, &self);
	if(!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &need)){
		printf("[COOP] plugins: the modules cannot be listed, no extra is asked\n");
		return;
	}
	int n = (int)(need / sizeof(HMODULE));
	if(n > COOP_SCAN_MODULES) n = COOP_SCAN_MODULES;
	int found = 0;
	for(int i = 0; i < n; i++){
		if(mods[i] == self) continue;
		CoopPluginInitFn init = (CoopPluginInitFn)(void *)GetProcAddress(mods[i], "CoopPluginInit");
		if(!init) continue;
		char path[MAX_PATH] = "?";
		GetModuleFileNameA(mods[i], path, sizeof(path));
		const char *base = strrchr(path, '\\');
		printf("[COOP] plugins: %s exports CoopPluginInit: called\n", base ? base + 1 : path);
		found++;
		init(CoopPluginApi);
	}
	printf("[COOP] plugins: %d extra(s) asked, %d registered\n", found, CoopPluginsCount());
}
