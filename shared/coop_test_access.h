// What the test hooks (cooptest*.cpp, the game's cooptest_game.*, test builds only) reach of the product beyond coop_internal.h: product
// variables and functions that no other product file uses, declared here and not in coop_internal.h so the product's own surface does
// not grow for a test. Each is defined in the product file named in its block. Everything else the tests use is the product's own
// interface (coop_internal.h, coop.h). Included by the test files only.
#pragma once

// coop_net.cpp
int EventsQueued(void);	// my events the other side has not acknowledged yet (COOP_SOAK)
// coop_world.cpp
extern bool testPickShown;	// a host pickup has been created here (COOP_PICKLISTSTOP waits for it)
extern bool testHoldPickLists;	// COOP_PICKLISTSTOP: the host's pickup lists are not applied
void QueueHit(int32 target, bool isVeh, eWeaponType w, float damage, int piece);	// a guest hit on a host entity, for the host
// coop_script.cpp
// drop the running mission script (cleaned up), start mission script n now (host or solo; n < 0: none)
void LaunchMissionScript(int n, bool byGuest = false, bool fromMenu = false);
bool GuestBlipFromHost(int32 handle);	// a blip the guest made from the host's list
extern MiscDraw drawGuest[COOP_MAX_DRAWS];	// the host's script draws, as the guest has them
extern int numDrawGuest;
// coop_sidejob.cpp
int BlipOwnerOf(int slot);	// the player a radar blip is for alone (1 host, 2 guest), 0 both
