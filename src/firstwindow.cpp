// firstwindow.cpp -- the game's first window, held back while co-op asks the player something: an update (update.cpp), why co-op is off
// (coopoff.cpp). The exe's own import of CreateWindowExA is hooked from DllMain; nothing may be shown there, under the loader's lock.
#include <windows.h>
#include <string.h>
#include "game.h"
#include "firstwindow.h"

#define LOADED_WAIT_MS 500	// the thread below gets its turn within this, unless the window is made under the loader's lock

typedef HWND (WINAPI *CreateWindowExAFn)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static CreateWindowExAFn createWindow;	// the exe's import before us
static HANDLE loaded;	// set by a thread DllMain started: a thread runs only once the loader's lock is free
static volatile LONG asked;

static HWND WINAPI
CreateWindowExAHook(DWORD ex, LPCSTR cls, LPCSTR name, DWORD style, int x, int y, int cx, int cy, HWND parent, HMENU menu, HINSTANCE inst,
	LPVOID param)
{
	// a window made while that thread cannot run is another DLL's, made under the loader's lock: nothing is asked before it
	if(!asked && WaitForSingleObject(loaded, LOADED_WAIT_MS) == WAIT_OBJECT_0 && !InterlockedExchange(&asked, 1)){
		UpdateAtFirstWindow();
		CoopOffAtFirstWindow();
	}
	return createWindow(ex, cls, name, style, x, y, cx, cy, parent, menu, inst, param);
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

static DWORD WINAPI
LoadedThread(LPVOID)
{
	SetEvent(loaded);
	return 0;
}

bool
FirstWindowHook(void)
{
	if(createWindow) return true;
	void **slot = ImportSlot("user32.dll", "CreateWindowExA");
	DWORD was;
	if(!slot) return false;
	if(!loaded) loaded = CreateEventA(nullptr, TRUE, FALSE, nullptr);
	if(!loaded || !VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &was)) return false;
	HANDLE t = CreateThread(nullptr, 0, LoadedThread, nullptr, 0, nullptr);
	if(t){
		CloseHandle(t);
		createWindow = (CreateWindowExAFn)*slot;
		*slot = (void*)CreateWindowExAHook;
	}
	VirtualProtect(slot, sizeof(void*), was, &was);
	return t != nullptr;
}

void
FirstWindowUnhook(void)
{
	void **slot = ImportSlot("user32.dll", "CreateWindowExA");
	DWORD was;
	if(!slot || *slot != (void*)CreateWindowExAHook || !VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &was)) return;
	*slot = (void*)createWindow;
	VirtualProtect(slot, sizeof(void*), was, &was);
}
