// host.cpp -- a stand-in for the game: loads the ASI as a loader would and checks that its hooks took.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
// naked, so the first bytes are known whole instructions with no relative operands (what patch::Detour needs)
__declspec(dllexport) __declspec(naked) int __cdecl HostAdd(int, int)
{
	__asm {
		push ebp
		mov ebp, esp
		mov eax, [ebp+8]
		add eax, [ebp+12]
		pop ebp
		ret
	}
}
__declspec(dllexport) int HostAddPrologue = 6;	// push ebp; mov ebp,esp; mov eax,[ebp+8]
// hooked by "another mod" (this file, before the ASI loads): its entry becomes a jmp to OtherModSub; the ASI's detour must chain onto it
__declspec(dllexport) __declspec(naked) int __cdecl HostSub(int, int)
{
	__asm {
		push ebp
		mov ebp, esp
		mov eax, [ebp+8]
		sub eax, [ebp+12]
		pop ebp
		ret
	}
}
// the ASI opens a feature that replaces this and also asks for a site that does not match: nothing of the feature may be written
// the other branch forms patch::Call takes: `call [mem]` (8 bytes in), and a function that is one tail jmp, `jmp rel32` / `jmp [mem]`
__declspec(dllexport) __declspec(noinline) int __cdecl HostSum(int a, int b) { volatile int r = a + b; return r; }
__declspec(dllexport) void *HostSumPtr = (void *)HostSum;
__declspec(dllexport) __declspec(naked) int __cdecl HostCallMem(int, int)
{
	__asm {
		push dword ptr [esp+8]
		push dword ptr [esp+8]
		call dword ptr [HostSumPtr]
		add esp, 8
		ret
	}
}
__declspec(dllexport) __declspec(naked) int __cdecl HostJmpRel(int, int) { __asm { jmp HostSum } }
__declspec(dllexport) __declspec(naked) int __cdecl HostJmpMem(int, int) { __asm { jmp dword ptr [HostSumPtr] } }
__declspec(dllexport) __declspec(noinline) int __cdecl HostDiv(int a, int b) { volatile int r = a / b; return r; }
__declspec(dllexport) __declspec(noinline) int __cdecl HostMul(int a, int b) { volatile int r = a * b; return r; }
}

static int __cdecl OtherModSub(int a, int b) { return a - b + 100; }	// the other mod's hook: replaces the function

int main(void)
{
	unsigned char jmp[5] = { 0xE9 }; int rel = (int)((char *)OtherModSub - ((char *)HostSub + 5)); memcpy(jmp + 1, &rel, 4);
	if(getenv("NOPRE")) goto load; { DWORD old; VirtualProtect((void *)HostSub, 5, PAGE_EXECUTE_READWRITE, &old); memcpy((void *)HostSub, jmp, 5); VirtualProtect((void *)HostSub, 5, old, &old); }
load:
	HMODULE m = LoadLibraryA("patchtest.dll");
	if(!m){ printf("FAIL: LoadLibrary %lu\n", GetLastError()); return 1; }
	int (__cdecl *volatile add)(int, int) = HostAdd;
	int (__cdecl *volatile mul)(int, int) = HostMul;
	int (__cdecl *volatile sub)(int, int) = HostSub;
	int (__cdecl *volatile div)(int, int) = HostDiv;
	int (__cdecl *volatile cm)(int, int) = HostCallMem;
	int (__cdecl *volatile jr)(int, int) = HostJmpRel;
	int (__cdecl *volatile jm)(int, int) = HostJmpMem;
	int c1 = cm(1, 2), c2 = jr(3, 4), c3 = jm(5, 6);
	printf("call [mem] %d (want 1003), jmp rel32 %d (want 1007), jmp [mem] %d (want 1011): patch::Call, the old target still called\n", c1, c2, c3);
	int a = add(2, 3), u = mul(6, 7), s = sub(9, 4), d = div(8, 2);
	printf("add %d (want 1005: original through the trampoline + 1000), mul %d (want 43: replaced)\n", a, u);
	printf("sub %d (want 1105: the other mod's hook + 1000, chained), div %d (want 4: its feature failed, nothing written)\n", s, d);
	bool ok = a == 1005 && u == 43 && s == 1105 && d == 4 && c1 == 1003 && c2 == 1007 && c3 == 1011;
	puts(ok ? "PASS" : "FAIL");
	return ok ? 0 : 1;
}
