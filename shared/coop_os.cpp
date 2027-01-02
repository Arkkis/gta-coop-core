// See coop_os.h.
#include "coop_os.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <iphlpapi.h>
#include <stdlib.h>

void
CoopNetInit(void)
{
	static bool done;
	if(done) return;
	done = true;
	WSADATA d;
	WSAStartup(MAKEWORD(2, 2), &d);
}

int
CoopIniInt(const char *section, const char *key, int def)
{
	// this module's own file with .ini for its extension (coopvc.asi -> coopvc.ini)
	HMODULE self = NULL;
	char path[MAX_PATH];
	if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)CoopIniInt, &self)
		|| !GetModuleFileNameA(self, path, sizeof(path)))
		return def;
	char *dot = strrchr(path, '.');
	if(!dot) return def;
	snprintf(dot, sizeof(path) - (size_t)(dot - path), ".ini");
	return (int)GetPrivateProfileIntA(section, key, def, path);
}

void
CoopIniString(const char *section, const char *key, const char *def, char *out, int size)
{
	snprintf(out, size, "%s", def);
	HMODULE self = NULL;
	char path[MAX_PATH];
	if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)CoopIniInt, &self)
		|| !GetModuleFileNameA(self, path, sizeof(path)))
		return;
	char *dot = strrchr(path, '.');
	if(!dot) return;
	snprintf(dot, sizeof(path) - (size_t)(dot - path), ".ini");
	GetPrivateProfileStringA(section, key, def, out, (DWORD)size, path);
}

int
CoopListDir(const char *dir, bool folders, char (*out)[64], int max)
{
	char pattern[MAX_PATH];
	snprintf(pattern, sizeof(pattern), "%s\\*", dir);
	WIN32_FIND_DATAA f;
	HANDLE h = FindFirstFileA(pattern, &f);
	if(h == INVALID_HANDLE_VALUE) return 0;
	int n = 0;
	do{
		bool isDir = (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
		if(isDir != folders || f.cFileName[0] == '.' || strlen(f.cFileName) >= 64) continue;
		snprintf(out[n++], 64, "%s", f.cFileName);
	}while(n < max && FindNextFileA(h, &f));
	FindClose(h);
	return n;
}

void
CoopIniWrite(const char *section, const char *key, const char *value)
{
	HMODULE self = NULL;
	char path[MAX_PATH];
	if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)CoopIniInt, &self)
		|| !GetModuleFileNameA(self, path, sizeof(path)))
		return;
	char *dot = strrchr(path, '.');
	if(!dot) return;
	snprintf(dot, sizeof(path) - (size_t)(dot - path), ".ini");
	WritePrivateProfileStringA(section, key, value, path);
}

bool
CoopRandom(void *out, int size)
{
	// RtlGenRandom, advapi32's SystemFunction036: no import library needed, there since XP
	typedef BOOLEAN (WINAPI *GenRandom)(PVOID, ULONG);
	HMODULE m = LoadLibraryA("advapi32.dll");	// asked once a hosting: no need to keep the function
	GenRandom gen = m ? (GenRandom)GetProcAddress(m, "SystemFunction036") : NULL;
	return gen && gen(out, (ULONG)size);
}

void CoopSleepMs(int ms) { Sleep(ms); }

void
CoopNonBlock(int fd)
{
	u_long on = 1;
	ioctlsocket(fd, FIONBIO, &on);
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
	// an ICMP "port unreachable" from a gone peer made the next recvfrom fail (WSAECONNRESET) and the frame's reading stopped there
	BOOL off = FALSE;
	DWORD got = 0;
	WSAIoctl(fd, SIO_UDP_CONNRESET, &off, sizeof(off), NULL, 0, &got, NULL, NULL);	// fails harmlessly on a TCP socket (UPnP)
}

int
CoopLocalIPv4(uint32_t *out, int max)
{
	ULONG size = 16384;
	int n = 0;
	for(int tries = 0; tries < 3; tries++){
		IP_ADAPTER_ADDRESSES *list = (IP_ADAPTER_ADDRESSES*)malloc(size);
		ULONG r = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, list,
			&size);
		if(r == ERROR_BUFFER_OVERFLOW){
			free(list);
			continue;
		}
		if(r == NO_ERROR)
			for(IP_ADAPTER_ADDRESSES *a = list; a && n < max; a = a->Next){
				if(a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
				for(IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u && n < max; u = u->Next)
					if(u->Address.lpSockaddr->sa_family == AF_INET) out[n++] = ((sockaddr_in*)u->Address.lpSockaddr)->sin_addr.s_addr;
			}
		free(list);
		break;
	}
	return n;
}

int
CoopDefaultGateways(uint32_t *out, int max)
{
	ULONG size = 0;
	GetIpForwardTable(NULL, &size, FALSE);
	MIB_IPFORWARDTABLE *t = (MIB_IPFORWARDTABLE*)malloc(size ? size : 1);
	int n = 0;
	if(t && GetIpForwardTable(t, &size, FALSE) == NO_ERROR)
		for(DWORD i = 0; i < t->dwNumEntries && n < max; i++)
			if(t->table[i].dwForwardDest == 0 && t->table[i].dwForwardNextHop != 0) out[n++] = t->table[i].dwForwardNextHop;
	free(t);
	return n;
}

uintptr_t
CoopCodeBase(void)
{
	return (uintptr_t)GetModuleHandleA(NULL);
}

// ---------------------------------------------------------------- crash and hang reports (Windows)
#include <io.h>
#include <signal.h>
#include <stdarg.h>
#include <pthread.h>
#include <exception>

static HANDLE crashMainThread;
static DWORD crashMainId;
static volatile LONG crashOnce;
static volatile ULONGLONG beatAt;	// GetTickCount64 at the last heartbeat (0: none yet)
typedef BOOL (WINAPI *DumpFn)(HANDLE, DWORD, HANDLE, int, void *, void *, void *);
static DumpFn dumpFn;	// MiniDumpWriteDump, found at start (no LoadLibrary inside a crash)

// straight to the log's handle: the C runtime's buffers and locks may be what broke
// (stdout's handle, not 2: a game started from its shortcut has no console, stderr has no handle there and the dup2 onto it at the log's
// opening fails, so a crash would write its dump and not one line, and no session would write its exit line)
static void
CrashW(const char *s)
{
	int fd = _fileno(stdout);
	_write(fd >= 0 ? fd : 2, s, (unsigned)strlen(s));
}
static void
CrashF(const char *fmt, ...)
{
	char b[600];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	b[sizeof(b) - 1] = 0;
	CrashW(b);
}

// an address as the exe's offset (for addr2line -f -e <binary>), or module+offset when it lies in a DLL (a driver, the C runtime)
static void
CrashWhere(uintptr_t a, char *out, size_t n)
{
	HMODULE m = NULL;
	if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m) || !m){
		snprintf(out, n, "?0x%llx", (unsigned long long)a);
		return;
	}
	if(m == GetModuleHandleA(NULL)){
		snprintf(out, n, "+0x%llx", (unsigned long long)(a - (uintptr_t)m));
		return;
	}
	char path[MAX_PATH];
	path[0] = 0;
	GetModuleFileNameA(m, path, sizeof(path));
	const char *base = strrchr(path, '\\');
	snprintf(out, n, "%s+0x%llx", base ? base + 1 : path, (unsigned long long)(a - (uintptr_t)m));
}

#ifndef _WIN64
bool AfterCall(unsigned long r);	// src/core.cpp: a return address, the bytes before it are a call
// code of a loaded module (no loader lock: the hang watch asks while the main thread, which may hold it, is suspended)
static bool
IsCodeAt(uintptr_t a)
{
	MEMORY_BASIC_INFORMATION mi;
	return a >= 0x10000 && VirtualQuery((void*)a, &mi, sizeof(mi)) && mi.State == MEM_COMMIT && mi.Type == MEM_IMAGE
		&& (mi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) && !(mi.Protect & PAGE_GUARD);
}
#endif

// the stack of the thread the context is of: its own frames, not the handler's
static int
CrashWalk(CONTEXT c, uintptr_t *out, int max)
{
	int n = 0;
#ifdef _WIN64
	while(n < max && c.Rip){
		out[n++] = (uintptr_t)c.Rip;
		DWORD64 base = 0;
		PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, NULL);
		if(!f){	// a leaf function: its return address is on top of the stack
			MEMORY_BASIC_INFORMATION mi;
			if(!VirtualQuery((void*)c.Rsp, &mi, sizeof(mi)) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) break;
			c.Rip = *(DWORD64*)c.Rsp;
			c.Rsp += 8;
			continue;
		}
		void *hd = NULL;
		DWORD64 ef = 0;
		RtlVirtualUnwind(0, base, c.Rip, f, &c, &hd, &ef, NULL);
	}
#else
	// (no unwind tables, and the exe and Windows keep no frame pointers: the words on its stack that follow a call, stale ones among them)
	if(max > 0) out[n++] = c.Eip;
	MEMORY_BASIC_INFORMATION mi;
	if(!VirtualQuery((void*)c.Esp, &mi, sizeof(mi)) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return n;
	const DWORD *end = (const DWORD*)((uintptr_t)mi.BaseAddress + mi.RegionSize);
	for(const DWORD *sp = (const DWORD*)(c.Esp & ~3u); sp < end && n < max; sp++)
		if(IsCodeAt(*sp) && AfterCall(*sp)) out[n++] = *sp;
#endif
	return n;
}

static void
CrashFrames(const CONTEXT *c)
{
	uintptr_t fr[40];
	int n = CrashWalk(*c, fr, 40);
	CrashF("[COOP] CRASH stack, %d frames (exe offsets for addr2line -f -e <binary>, others module+offset):", n);
	for(int i = 0; i < n; i++){
		char w[320];
		CrashWhere(fr[i], w, sizeof(w));
		CrashW(" ");
		CrashW(w);
	}
	CrashW("\n");
}

#pragma pack(push, 4)
struct CrashDumpExc { DWORD thread; EXCEPTION_POINTERS *ptrs; BOOL client; };
#pragma pack(pop)

void
CoopMkdir(const char *dir)
{
	CreateDirectoryA(dir, NULL);
}

static void
CrashDump(EXCEPTION_POINTERS *e, const char *kind)
{
	if(!dumpFn){
		CrashW("[COOP] CRASH no minidump: dbghelp.dll was not found at start\n");
		return;
	}
	SYSTEMTIME t;
	GetLocalTime(&t);
	char name[96];
	CoopMkdir("logs");
	snprintf(name, sizeof(name), "logs/coop-%s-%04d%02d%02d-%02d%02d%02d.dmp", kind, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
		t.wSecond);
	HANDLE f = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if(f == INVALID_HANDLE_VALUE){
		CrashF("[COOP] CRASH no minidump: %s could not be made (error %lu)\n", name, (unsigned long)GetLastError());
		return;
	}
	CrashDumpExc x = { GetCurrentThreadId(), e, FALSE };
	// MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory: every thread's stack, a few MB
	BOOL ok = dumpFn(GetCurrentProcess(), GetCurrentProcessId(), f, 0x1000 | 0x40, e ? &x : NULL, NULL, NULL);
	DWORD size = GetFileSize(f, NULL);
	CloseHandle(f);
	if(ok) CrashF("[COOP] CRASH minidump %s written (%lu KB): it can hold names and addresses, send it only to the developer and only when asked\n", name, (unsigned long)(size/1024));
	else CrashF("[COOP] CRASH minidump %s failed (error %lu)\n", name, (unsigned long)GetLastError());
}

static const char *
CrashName(DWORD code)
{
	switch(code){
	case 0xC0000005: return "access violation";
	case 0xC00000FD: return "stack overflow";
	case 0xC000001D: return "illegal instruction";
	case 0xC0000094: return "integer division by zero";
	case 0xC0000096: return "privileged instruction";
	case 0xC0000409: return "stack buffer overrun (security check)";
	case 0xC000041D: return "user callback exception";
	case 0xC0000374: return "heap corruption";
	case 0xC0000006: return "page could not be read (disk)";
	case 0xC0000017: return "out of memory";
	case 0xE06D7363: return "uncaught C++ exception";
	case 0x80000003: return "breakpoint";
	}
	return "exception";
}

static LONG WINAPI
CrashFilter(EXCEPTION_POINTERS *e)
{
	// one report: a second fault inside it, or another thread's, goes straight on
	if(InterlockedExchange(&crashOnce, 1)) return EXCEPTION_CONTINUE_SEARCH;
	const EXCEPTION_RECORD *r = e->ExceptionRecord;
	char at[320];
	CrashWhere((uintptr_t)r->ExceptionAddress, at, sizeof(at));
	CrashF("[COOP] CRASH exception 0x%lx (%s) at %s, thread %lu (%s)\n", (unsigned long)r->ExceptionCode, CrashName(r->ExceptionCode), at,
		(unsigned long)GetCurrentThreadId(), GetCurrentThreadId() == crashMainId ? "the main thread" : "not the main thread");
	if((r->ExceptionCode == 0xC0000005 || r->ExceptionCode == 0xC0000006) && r->NumberParameters >= 2)
		CrashF("[COOP] CRASH it %s address 0x%llx\n",
			r->ExceptionInformation[0] == 0 ? "read" : r->ExceptionInformation[0] == 1 ? "wrote to" : "ran code at",
			(unsigned long long)r->ExceptionInformation[1]);
	const CONTEXT *c = e->ContextRecord;
#ifdef _WIN64
	CrashF("[COOP] CRASH registers rip %llx rsp %llx rbp %llx rax %llx rbx %llx rcx %llx rdx %llx rsi %llx rdi %llx r8 %llx r9 %llx r10 %llx r11 %llx r12 %llx r13 %llx r14 %llx r15 %llx\n",
		c->Rip, c->Rsp, c->Rbp, c->Rax, c->Rbx, c->Rcx, c->Rdx, c->Rsi, c->Rdi, c->R8, c->R9, c->R10, c->R11, c->R12, c->R13, c->R14,
		c->R15);
#else
	CrashF("[COOP] CRASH registers eip %lx esp %lx ebp %lx eax %lx ebx %lx ecx %lx edx %lx esi %lx edi %lx\n",
		c->Eip, c->Esp, c->Ebp, c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi);
#endif
	if(r->ExceptionCode != 0xC00000FD) CrashFrames(c);	// (a stack overflow: the unwind would need the stack it lacks; the dump has it)
	CrashDump(e, "crash");
	return EXCEPTION_CONTINUE_SEARCH;
}

// abort(): an assert, a failed allocation in the C++ runtime, std::terminate. No exception record: the stack is this thread's from here
static void
CrashAbort(int sig)
{
	(void)sig;
	if(InterlockedExchange(&crashOnce, 1)) return;
	CrashF("[COOP] CRASH abort() on thread %lu (%s): an assert, an uncaught C++ exception or the C runtime gave up\n",
		(unsigned long)GetCurrentThreadId(), GetCurrentThreadId() == crashMainId ? "the main thread" : "not the main thread");
	CONTEXT c;
	memset(&c, 0, sizeof(c));
	RtlCaptureContext(&c);
	CrashFrames(&c);
	CrashDump(NULL, "abort");
	signal(SIGABRT, SIG_DFL);
}
static void
CrashTerminate(void)
{
	CrashW("[COOP] CRASH std::terminate: an uncaught C++ exception\n");
	abort();
}

// the main loop standing still: its thread's stack after 20 s, a dump after 60 s, and the moment it turns again
static void *
HangWatch(void *)
{
	bool hung = false, dumped = false;
	ULONGLONG since = 0;
	for(;;){
		Sleep(1000);
		ULONGLONG last = beatAt, now = GetTickCount64();
		if(!last) continue;
		if(now - last < 20000){
			if(hung) CrashF("[COOP] HANG over: the main loop turns again after %llu s\n", (unsigned long long)((now - since)/1000));
			hung = false;
			dumped = false;
			continue;
		}
		if(crashOnce) continue;	// a crash report is being written: that is not a hang
		if(!hung){
			hung = true;
			since = last;
			uintptr_t fr[40];
			int n = 0;
			CONTEXT c;
			memset(&c, 0, sizeof(c));
			c.ContextFlags = CONTEXT_FULL;
			if(crashMainThread && SuspendThread(crashMainThread) != (DWORD)-1){
				if(GetThreadContext(crashMainThread, &c)) n = CrashWalk(c, fr, 40);
				ResumeThread(crashMainThread);
			}
			CrashF("[COOP] HANG: the main loop has not turned for %llu s (frozen, or one very long load); the main thread's stack, %d frames:",
				(unsigned long long)((now - last)/1000), n);
			for(int i = 0; i < n; i++){
				char w[320];
				CrashWhere(fr[i], w, sizeof(w));
				CrashW(" ");
				CrashW(w);
			}
			CrashW("\n");
		}else if(!dumped && now - last > 60000){
			dumped = true;
			CrashF("[COOP] HANG: still standing after %llu s\n", (unsigned long long)((now - last)/1000));
			CrashDump(NULL, "hang");
		}
	}
	return NULL;
}

static void CrashExitLine(void) { CrashW("[COOP] process exits normally\n"); }

void
CoopCrashInit(void)
{
	static bool done;
	SetUnhandledExceptionFilter(CrashFilter);	// (every call: a loaded game runs this again, and something may have replaced it)
	if(done) return;
	done = true;
	crashMainId = GetCurrentThreadId();
	DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &crashMainThread, 0, FALSE, DUPLICATE_SAME_ACCESS);
	ULONG keep = 64*1024;
	SetThreadStackGuarantee(&keep);	// room for the report of a stack overflow
	if(HMODULE h = LoadLibraryA("dbghelp.dll")) dumpFn = (DumpFn)(void*)GetProcAddress(h, "MiniDumpWriteDump");
	signal(SIGABRT, CrashAbort);
	std::set_terminate(CrashTerminate);
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);	// no "insert a disk" boxes holding a dying game
	atexit(CrashExitLine);
	pthread_t th;
	bool watch = pthread_create(&th, NULL, HangWatch, NULL) == 0;
	if(watch) pthread_detach(th);
	printf("[COOP] crash watch on: exception filter, abort handler, minidumps %s, hang watch %s\n",
		dumpFn ? "on" : "OFF (no dbghelp.dll)", watch ? "on" : "OFF");
}

void CoopWindowsCrashHandler(void) { CoopCrashInit(); }

// Real pixels whatever the display scale: a DPI-unaware game is told a scaled-down screen (150 %: 1707x960 of 2560x1440), renders into
// that much of it and the rest stays black. GLFW asks for this too, but only if nothing set it first; here it is set before the window.
static const char *
DpiAwareOnce(void)
{
	typedef BOOL (WINAPI *SetCtx)(HANDLE);
	typedef HRESULT (WINAPI *SetAw)(int);
	HMODULE u = GetModuleHandleA("user32.dll");
	if(SetCtx f = u ? (SetCtx)(void*)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL){
		if(f((HANDLE)-4)) return "per-monitor v2";	// DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
		if(GetLastError() == ERROR_ACCESS_DENIED) return "already set";
	}
	if(HMODULE s = LoadLibraryA("shcore.dll"))
		if(SetAw f = (SetAw)(void*)GetProcAddress(s, "SetProcessDpiAwareness")) if(f(2) == S_OK) return "per-monitor";
	return SetProcessDPIAware() ? "system" : "failed";
}

const char *
CoopDpiAware(void)	// the first call sets it; later ones return what that did
{
	static const char *res;
	if(!res) res = DpiAwareOnce();
	return res;
}


#else
#include <dirent.h>
#include <dlfcn.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/stat.h>

void CoopNetInit(void) {}
int CoopIniInt(const char *, const char *, int def) { return def; }
void CoopIniString(const char *, const char *, const char *def, char *out, int size) { snprintf(out, size, "%s", def); }
void CoopIniWrite(const char *, const char *, const char *) {}

int
CoopListDir(const char *dir, bool folders, char (*out)[64], int max)
{
	DIR *d = opendir(dir);
	if(!d) return 0;
	int n = 0;
	for(struct dirent *e; n < max && (e = readdir(d));){
		char path[512];
		struct stat st;
		snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
		if(e->d_name[0] == '.' || strlen(e->d_name) >= 64 || stat(path, &st) || S_ISDIR(st.st_mode) != folders) continue;
		snprintf(out[n++], 64, "%s", e->d_name);
	}
	closedir(d);
	return n;
}

bool
CoopRandom(void *out, int size)
{
	FILE *f = fopen("/dev/urandom", "rb");
	if(!f) return false;
	bool ok = fread(out, 1, size, f) == (size_t)size;
	fclose(f);
	return ok;
}

void CoopSleepMs(int ms) { usleep(ms * 1000); }

void
CoopMkdir(const char *dir)
{
	mkdir(dir, 0755);
}

void
CoopNonBlock(int fd)
{
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
}

int
CoopLocalIPv4(uint32_t *out, int max)
{
	ifaddrs *list;
	int n = 0;
	if(getifaddrs(&list) != 0) return 0;
	for(ifaddrs *a = list; a && n < max; a = a->ifa_next)
		if(a->ifa_addr && a->ifa_addr->sa_family == AF_INET && !(a->ifa_flags & IFF_LOOPBACK) && (a->ifa_flags & IFF_UP))
			out[n++] = ((sockaddr_in*)a->ifa_addr)->sin_addr.s_addr;
	freeifaddrs(list);
	return n;
}

int
CoopDefaultGateways(uint32_t *out, int max)
{
	(void)out;
	(void)max;
	return 0;
}

uintptr_t
CoopCodeBase(void)
{
	Dl_info di;
	return dladdr((void*)CoopCodeBase, &di) ? (uintptr_t)di.dli_fbase : 0;
}

void CoopWindowsCrashHandler(void) {}
const char *CoopDpiAware(void) { return "n/a"; }

// ---------------------------------------------------------------- hang reports (the crash signals are CrashHandler's, coop_standin.cpp)
#include <signal.h>
#include <pthread.h>
#include <time.h>
#include <stdlib.h>
#if defined(__APPLE__) || defined(__GLIBC__)
#include <execinfo.h>
#define COOP_HAVE_BACKTRACE 1
#endif

static pthread_t hangMain;
static volatile unsigned long long beatAt;	// monotonic ms at the last heartbeat (0: none yet)
static volatile int hangSeconds;
static unsigned long long
HangNow(void)
{
	timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (unsigned long long)t.tv_sec*1000 + t.tv_nsec/1000000;
}
static void
HangW(const char *s)
{
	size_t n = strlen(s);
	while(n){
		ssize_t w = write(2, s, n);
		if(w <= 0) break;
		s += w;
		n -= w;
	}
}

// on the main thread, by the watch thread's signal: where it stands
static void
HangSignal(int)
{
	char b[160];
	snprintf(b, sizeof(b),
		"[COOP] HANG: the main loop has not turned for %d s (frozen, or one very long load); the main thread's stack (offsets for addr2line):",
		hangSeconds);
	HangW(b);
#ifdef COOP_HAVE_BACKTRACE
	void *fr[40];
	int n = backtrace(fr, 40);
	uintptr_t base = CoopCodeBase();
	for(int i = 0; i < n; i++){
		snprintf(b, sizeof(b), " +0x%llx", (unsigned long long)((uintptr_t)fr[i] - base));
		HangW(b);
	}
#endif
	HangW("\n");
}

static void *
HangWatch(void *)
{
	bool hung = false;
	unsigned long long since = 0;
	for(;;){
		sleep(1);
		unsigned long long last = beatAt, now = HangNow();
		if(!last) continue;
		if(now - last < 20000){
			if(hung){
				char b[120];
				snprintf(b, sizeof(b), "[COOP] HANG over: the main loop turns again after %llu s\n", (now - since)/1000);
				HangW(b);
			}
			hung = false;
			continue;
		}
		if(hung) continue;
		hung = true;
		since = last;
		hangSeconds = (int)((now - last)/1000);
		pthread_kill(hangMain, SIGUSR2);
	}
	return NULL;
}

static void CrashExitLine(void) { HangW("[COOP] process exits normally\n"); }

void
CoopCrashInit(void)
{
	static bool done;
	if(done) return;
	done = true;
	hangMain = pthread_self();
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = HangSignal;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_RESTART;
	sigaction(SIGUSR2, &sa, NULL);
	atexit(CrashExitLine);
	pthread_t th;
	bool watch = pthread_create(&th, NULL, HangWatch, NULL) == 0;
	if(watch) pthread_detach(th);
	printf("[COOP] crash watch on: signal handlers, hang watch %s\n", watch ? "on" : "OFF");
}

#endif

static const char *
FindLineStart(const char *s, const char *prefix)
{
	size_t n = strlen(prefix);
	for(const char *p = s; p; p = strchr(p, '\n')){
		if(*p == '\n') p++;
		if(!strncmp(p, prefix, n)) return p;
	}
	return NULL;
}

// How the session in the previous log ended, said in the new one. Judged only for a log of a build that has the crash watch (its start line):
// an older build wrote no exit line.
void
CoopCrashPrevEnd(const char *prevLog)
{
	FILE *f = fopen(prevLog, "rb");
	if(!f) return;
	static char head[16384], tail[16384];
	size_t hn = fread(head, 1, sizeof(head) - 1, f);
	head[hn] = 0;
	for(size_t i = 0; i < hn; i++) if(!head[i]) head[i] = ' ';
	bool watched = FindLineStart(head, "[COOP] crash watch on") != NULL;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	long from = size > (long)sizeof(tail) - 1 ? size - ((long)sizeof(tail) - 1) : 0;
	fseek(f, from, SEEK_SET);
	size_t tn = fread(tail, 1, sizeof(tail) - 1, f);
	tail[tn] = 0;
	fclose(f);
	for(size_t i = 0; i < tn; i++) if(!tail[i]) tail[i] = ' ';
	const char *crash = FindLineStart(tail, "[COOP] CRASH");
	if(!crash) crash = FindLineStart(head, "[COOP] CRASH");
	while(const char *over = crash ? FindLineStart(crash, "[COOP] CRASH over at ") : NULL) crash = FindLineStart(over + 1, "[COOP] CRASH");	// caught
	const char *hang = NULL;
	for(const char *q = FindLineStart(tail, "[COOP] HANG"); q; q = FindLineStart(q + 1, "[COOP] HANG")) hang = q;	// the last one
	bool hangOver = hang && !strncmp(hang, "[COOP] HANG over", 16);
	bool clean = FindLineStart(tail, "[COOP] process exits normally") != NULL;
	char last[240];
	last[0] = 0;
	{	// its last line that says something
		long e = (long)tn;
		while(e > 0 && (tail[e-1] == '\n' || tail[e-1] == '\r' || tail[e-1] == ' ')) e--;
		long b = e;
		while(b > 0 && tail[b-1] != '\n') b--;
		snprintf(last, sizeof(last), "%.*s", (int)(e - b > 200 ? 200 : e - b), tail + b);
	}
	if(crash){
		char line[400];
		int n = 0;
		while(crash[n] && crash[n] != '\n' && n < (int)sizeof(line) - 1){
			line[n] = crash[n];
			n++;
		}
		line[n] = 0;
		printf("[COOP] previous session (%s) CRASHED: %s\n", prevLog, line);
	}else if(clean) printf("[COOP] previous session (%s) ended normally\n", prevLog);
	else if(!watched)
		printf("[COOP] previous session (%s) was an older build's: it wrote no exit line, how it ended is not known\n", prevLog);
	else if(hang && !hangOver)
		printf("[COOP] previous session (%s) ended FROZEN: its main loop stood still and it never came back (see its HANG lines; a hang dump if one was written)\n",
			prevLog);
	else
		printf("[COOP] previous session (%s) ended with NO exit line and NO crash line: it was killed (task manager, power), or died in a way no handler sees (a failed stack check, heap corruption). Its last line: %s\n",
			prevLog, last);
}
