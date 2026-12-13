// tools/nettest: what the test files share. Each file has a table of tests (name, function); main() in nettest.cpp runs them all.
#pragma once
#include <stdio.h>
extern int failures;
#define CHECK(c, ...) do { if(!(c)){ failures++; printf("    FAIL: "); printf(__VA_ARGS__); printf("\n"); return false; } } while(0)
struct NetTest { const char *name; bool (*fn)(void); };
// rules.cpp (shared/coop_rules.cpp), link.cpp (the clock, the silence check, UPnP), wire.cpp (the handshake, the head, the blocks), plugins.cpp (the extras' registry),
// crashreport.cpp (the crash report's judge, scrub and layout), update.cpp (the update check: versions, the release offered, the download checks),
// nat.cpp (joining across the internet: STUN, the invite code, the signal line), natlink.cpp (the same on the socket, against fake servers)
extern const NetTest rulesTests[], linkTests[], wireTests[], pluginTests[], crashTests[], updateTests[], natTests[], natlinkTests[];
extern const int rulesTestCount, linkTestCount, wireTestCount, pluginTestCount, crashTestCount, updateTestCount, natTestCount, natlinkTestCount;
