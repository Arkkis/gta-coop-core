// patchtest.cpp -- the patch layer alone (asi/src/patch.cpp), as a DLL host.exe loads: hooks placed on the host's own functions,
// one chained onto "another mod's" jump, one feature that must not go in. No game code: the co-op files' static initialisers
// call the exe (a game address in host.exe is nothing).
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include "../src/patch.h"

static FILE *logFile;
void Log(const char *fmt, ...)
{
	if(!logFile) return;
	va_list ap; va_start(ap, fmt); vfprintf(logFile, fmt, ap); va_end(ap);
	fputc('\n', logFile); fflush(logFile);
}
// The stand-in host (asi/test/host.cpp) exports a function for the hook test: the pipeline is proven without the game.
static int (__cdecl *hostAddOrig)(int, int);
static int __cdecl HostAddHook(int a, int b) { return hostAddOrig(a, b) + 1000; }
static int __cdecl HostMulHook(int a, int b) { return a * b + 1; }
static int (__cdecl *hostSubOrig)(int, int);
static int __cdecl HostSubHook(int a, int b) { return hostSubOrig(a, b) + 1000; }
static int __cdecl HostDivHook(int a, int b) { return -1; }
typedef int (__cdecl *Add2)(int, int);
static Add2 sumA, sumB, sumC;
static int __cdecl CallMemHook(int a, int b) { return sumA(a, b) + 1000; }
static int __cdecl JmpRelHook(int a, int b) { return sumB(a, b) + 1000; }
static int __cdecl JmpMemHook(int a, int b) { return sumC(a, b) + 1000; }
static void SelfTest(void)
{
	HMODULE exe = GetModuleHandleA(nullptr);
	uintptr_t add = (uintptr_t)GetProcAddress(exe, "HostAdd"), mul = (uintptr_t)GetProcAddress(exe, "HostMul");
	if(!add || !mul) return;
	int len = *(int*)GetProcAddress(exe, "HostAddPrologue");
	hostAddOrig = (int (__cdecl*)(int, int))patch::Detour(add, HostAddHook, len);
	patch::Jump(mul, HostMulHook);
	uintptr_t sub = (uintptr_t)GetProcAddress(exe, "HostSub"), div = (uintptr_t)GetProcAddress(exe, "HostDiv");
	if(sub) hostSubOrig = (int (__cdecl*)(int, int))patch::Detour(sub, HostSubHook, len);
	if(div){ patch::Begin("selftest: one bad site"); patch::Jump(div, HostDivHook); patch::CallAt(div, HostDivHook, "\xCC\xCC\xCC\xCC\xCC", 5); patch::End(); }
	uintptr_t cm = (uintptr_t)GetProcAddress(exe, "HostCallMem"), jr = (uintptr_t)GetProcAddress(exe, "HostJmpRel"), jm = (uintptr_t)GetProcAddress(exe, "HostJmpMem");
	if(cm && jr && jm){ sumA = (Add2)patch::Call(cm + 8, CallMemHook); sumB = (Add2)patch::Call(jr, JmpRelHook); sumC = (Add2)patch::Call(jm, JmpMemHook); }
	Log("[COOP] selftest: hooks placed (detour %d bytes, jump)", len);
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID)
{
	if(reason != DLL_PROCESS_ATTACH) return TRUE;
	logFile = fopen("coop-asi.log", "w");
	SelfTest();
	return TRUE;
}
