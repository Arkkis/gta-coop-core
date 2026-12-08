// tools/nettest: what the test files share. Each file has a table of tests (name, function); main() in nettest.cpp runs them all.
#pragma once
#include <stdio.h>
extern int failures;
#define CHECK(c, ...) do { if(!(c)){ failures++; printf("    FAIL: "); printf(__VA_ARGS__); printf("\n"); return false; } } while(0)
struct NetTest { const char *name; bool (*fn)(void); };
extern const NetTest rulesTests[], linkTests[];	// rules.cpp (shared/coop_rules.cpp), link.cpp (the clock, the silence check, UPnP)
extern const int rulesTestCount, linkTestCount;
