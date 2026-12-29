// One host, up to MULTI_MAX guests (the CO-OP menu's PLAYERS row, [coop] players=; COOP_GUESTS=n for a test). Every guest is a whole copy of the
// one-guest link: the variables of
// the files between coop_multi_begin.obj and coop_multi_end.obj are swapped, so the code in them runs once per guest unchanged. They
// all join on COOP_PORT (coop_transport.cpp hands each its packets); a place a guest leaves is open again at once while the host hosts.
// The first linked guest is in while the engine and the script hooks run.
#pragma once
#include "coop_limits.h"
class CEntity;
class CPlayerPed;
class CVector;
class CVector2D;
class CRunningScript;
class CPed;
class CVehicle;
struct CoopEvent;
void CoopMultiProcess(void);	// CCoop::Process for each guest
bool CoopMultiAll(bool (*f)(void));	// f for each guest's variables, linked or not; true when any f was
void CoopMultiLeaving(void);	// this player disconnects: no place opens again by itself
void CoopMultiRestarted(void);	// after a new or loaded game's reset of each guest: the first one's variables in, nothing kept of the old world
bool CoopMultiPlaceFree(void);	// the host still waits for a guest
bool CoopMultiOthersHosted(void);	// another place than this one is open or taken
bool CoopHostPlace(void);	// coop.cpp: this place open for a guest
void CoopClosePlace(void);	// and closed again before one came
CPlayerPed *CoopMultiOtherSensor(int c);	// guest c's stand-in, nil for the one in
void CoopMultiPostWorld(void);	// CCoop::PostWorld for each guest
bool CoopMultiOwned(int32 id, bool isVeh);	// another guest runs it
bool CoopMultiMany(void);	// a game for more than two
bool CoopMultiPlayerBlip(int slot);	// a player's own radar blip (coop_peers.cpp)
int CoopMultiLook(int c, struct PlayerLook &p);	// the host: guest c as its own link last told, 0 when it is not in
int CoopMultiCount(void);	// guests this host takes
int CoopGuestNum(void);	// the player number of the guest in (host) or of this one (guest): 2 and up
void CoopMultiEach(void (*f)(const void *arg), const void *arg);	// host, in a script command: f with every linked guest's variables in
void CoopPeerNearer(const CVector &from, CVector *at);	// guest: the place of another guest nearer to `from` than *at
bool CoopPeerHasWheel(CVehicle *v);	// another player than the linked one drives v or is on its way to its wheel
int CoopMultiCur(void);	// the guest whose variables are in
void CoopMultiWith(int c, void (*f)(void));	// f with guest c's variables in
bool CoopMultiIsProxy(CEntity *e);	// any guest's avatar
bool CoopMultiIsSensor(CEntity *e);	// any guest's stand-in
bool CoopMultiOtherHit(CEntity *victim, CEntity *by, int weapon, float damage, int piece, int dir);	// a hit on another guest's avatar: kept for it
// where a guest is, for what looks at every player at once (police, traffic, map loading)
struct CoopPlace {
	CPlayerPed *sensor;	// its stand-in, nil for none
	CPed *proxy;	// its avatar, nil for none
	CVector at;
	int area;
	bool dead, outOfPlay;	// out of play: dead or busted
	float carSpeed;	// of the car it sits in, below 0 on foot
	bool hasCam;
	CMatrix cam;	// its camera as a world matrix
};
// a big table written anew at each use: one for all the guests, out of what is swapped
#define COOP_SCRATCH __attribute__((section(".cscr")))
#define COOP_TOGETHER_M 60.0f	// players this near each other share one street: one police chase, one population
bool CoopGuestPlace(CoopPlace &p);	// coop_standin.cpp: the guest whose variables are in
bool CoopMultiPlace(int c, CoopPlace &p);	// host: guest c, false when it is not in the game
bool CoopMultiGuestOf(CEntity *e, CoopPlace &p);	// the guest whose avatar or stand-in e is
int CoopMultiBase(void);	// the context in while the engine runs: the first linked guest
int8 CoopMultiCommand(CRunningScript *s, int8 (*body)(CRunningScript*));	// a script command: in its guest's context, then for the guests it failed for
void CoopMultiScriptsDone(void);
void CoopMultiProbe(CRunningScript *s, uint32 ip, bool cond, uint16 andOr);	// a player check failed: would another guest pass it
bool CoopMultiWithGuest(CPed *p, CVehicle *in);	// a mission's companion with another guest
bool CoopMultiAllNear(const CVector &at, int area, float dist);	// the other guests
int CoopMultiTaxiElsewhere(void);	// the running mission is another guest's context's taxi job: 1 the host's, 2 that guest's; 0 none
void CoopMultiCollected(int32 id);	// the guest in took this pickup
void CoopMultiPassIn(bool forPolice);	// a second population pass: the guests who need one take turns
void CoopMultiPassOut(void);
void CoopMultiGarageIn(int garage, const CVector2D &c);	// the guest this garage would serve is in
void CoopMultiGarageOut(int garage, bool locked);	// locked: its controls stay held by a garage
void CoopMultiRelay(const CoopEvent &e);	// a world event for the other guests too
