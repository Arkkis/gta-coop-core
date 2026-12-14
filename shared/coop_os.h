// Operating system differences for the co-op code: sockets (BSD or Winsock), this machine's addresses and default gateways,
// where the code is loaded (offsets in logs and crash reports, for addr2line) and the Windows crash report.
// Included by the files that talk to the network (coop_net.cpp, coopupnp.cpp, coop.cpp); the Windows headers stay out of the rest.
#pragma once
#include <stdint.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0601
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0601	// inet_pton/inet_ntop and WSAPoll
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#undef near	// windows.h defines near and far as nothing (16-bit pointers); the co-op code has variables with those names
#undef far
#undef GetObject	// and GetObject as GetObjectA: CPools::GetObject in these files then linked to a CPools::GetObjectA that does not exist
#define CoopCloseSock(s) closesocket(s)
#define poll WSAPoll
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#else
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#define CoopCloseSock(s) close(s)
#endif

void CoopNetInit(void);	// Winsock's startup, once (nothing elsewhere); before the first socket
void CoopNonBlock(int fd);
int CoopIniInt(const char *section, const char *key, int def);	// Windows: the plugin's .ini beside it; elsewhere def
void CoopIniString(const char *section, const char *key, const char *def, char *out, int size);	// the same for a text
// the names in a folder (relative to the game folder): its folders, or else its files; dot entries and names of 64 or more left out
int CoopListDir(const char *dir, bool folders, char (*out)[64], int max);
void CoopIniWrite(const char *section, const char *key, const char *value);	// Windows: a line into that .ini; elsewhere nothing
bool CoopRandom(void *out, int size);	// bytes from the system's secure generator; false when it gave none
void CoopSleepMs(int ms);
void CoopMkdir(const char *dir);	// the folder, if it is not there yet (an existing one or a failure is no news)
int CoopLocalIPv4(uint32_t *out, int max);	// this machine's IPv4 addresses (network order), up and not loopback
int CoopDefaultGateways(uint32_t *out, int max);	// Windows only (Linux reads /proc/net/route, macOS asks route in coopupnp.cpp)
uintptr_t CoopCodeBase(void);	// the game's load address: logged offsets are an address minus this
void CoopWindowsCrashHandler(void);	// (the old name: CoopCrashInit)
// Crash, abort and hang reports in the log.
// CoopCrashInit: once, on the main thread. Windows: an unhandled exception prints its code, the module and offset it happened in, what an
//   access violation touched, the registers and the faulting thread's own stack (unwound from its context), and writes a minidump beside
//   the log (logs/coop-crash-<date>-<time>.dmp); abort() and an uncaught C++ exception do the same; the main thread keeps 64 KB for the report of
//   a stack overflow. Every system: a watch thread reports the main loop standing still (HANG, after 20 s, with the main thread's stack; a
//   dump after 60 s on Windows) and its return.
// CoopCrashPrevEnd: after the log rotation, one line in the new log on how the session in the previous log ended (a crash line, a hang, a
//   normal exit, or nothing at all: killed, or a death no handler sees such as a failed stack-cookie check or heap corruption).
void CoopCrashInit(void);
void CoopCrashPrevEnd(const char *prevLog);
// Windows: the process works in real pixels (call before the window exists); what took effect
// Windows: a crash prints the faulting offset and the stack to the log (POSIX: signals, coop_standin.cpp)
const char *CoopDpiAware(void);
