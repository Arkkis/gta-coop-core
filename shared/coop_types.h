// What the engine-free files (coop_transport, coop_channel, coop_rules, coop_packets) and the engine files share: the integer types, the
// test-switch lookup and the plain structs both sides read. No engine name here (tools/nettest.sh compiles the engine-free files alone).
#pragma once
#include <stdint.h>
#include <stdlib.h>
typedef uint8_t uint8;	// as common.h (repeating an identical typedef is allowed)
typedef int8_t int8;
typedef uint16_t uint16;
typedef int16_t int16;
typedef uint32_t uint32;
typedef int32_t int32;
typedef uint64_t uint64;
typedef int64_t int64;

// Test switches (cooptest*.cpp and the COOP_* lookups in the main files) compile only with COOP_TESTHOOKS (defined by every build but release): a shipped game
// answers no cheat or test variable. A main file reads each switch once, at its top. Plain getenv only for COOP_AUDIT (coopAudit), the
// player settings COOP_PORT and COOP_SESSIONKEY, and LogEnv below.
#ifdef COOP_TESTHOOKS
#define TestEnv(name) getenv(name)
#else
#define TestEnv(name) ((const char*)NULL)
#endif

// Log switches (COOP_*LOG and the like) work in a shipped game too: they change nothing but what the log says, and a player's
// log is how a problem in their session is found. Read once, at the top of the file that uses the switch.
#define LogEnv(name) getenv(name)

// a mod beside the game (GameMods): its file name and a hash of its file (size) or its settings (contents)
struct CoopMod { char name[20]; uint32 hash; };
