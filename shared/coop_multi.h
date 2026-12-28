// One host, up to three guests (COOP_GUESTS=n on the host). Every guest is a whole copy of the one-guest link: the variables of
// the files between coop_multi_begin.obj and coop_multi_end.obj are swapped, so the code in them runs once per guest unchanged. Guest n
// joins on COOP_PORT + n. The first guest (context 0) is in while the engine and the script hooks run.
#pragma once
class CEntity;
class CPlayerPed;
class CVector;
class CRunningScript;
class CPed;
class CVehicle;
struct CoopEvent;
void CoopMultiProcess(void);	// CCoop::Process for each guest
void CoopMultiPostWorld(void);	// CCoop::PostWorld for each guest
bool CoopMultiOwned(int32 id, bool isVeh);	// another guest runs it
bool CoopMultiMany(void);	// a game for more than two
bool CoopMultiPlayerBlip(int slot);	// a player's own radar blip (coop_peers.cpp)
int CoopMultiLook(int c, struct PlayerLook &p);	// the host: guest c as its own link last told, 0 when it is not in
int CoopMultiCount(void);	// guests this host takes
int CoopGuestNum(void);	// the player number of the guest in (host) or of this one (guest): 2 and up
void CoopMultiEach(void (*f)(const CVector &at), const CVector &at);	// host, in a script command: f with every linked guest's variables in
int CoopMultiCur(void);	// the guest whose variables are in
bool CoopMultiIsProxy(CEntity *e);	// any guest's avatar
bool CoopMultiIsSensor(CEntity *e);	// any guest's stand-in
bool CoopMultiOtherHit(CEntity *victim, CEntity *by, int weapon, float damage, int piece, int dir);	// a hit on another guest's avatar: kept for it
CPlayerPed *CoopMultiSensorFor(CEntity *e, CPlayerPed *own);	// the stand-in nearest e
void CoopMultiNearest(const CVector &pos, CVector &best);	// best = another guest's place when that is nearer
int CoopMultiBase(void);	// the context in while the engine runs: the first linked guest
int8 CoopMultiCommand(CRunningScript *s, int8 (*body)(CRunningScript*));	// a script command: in its guest's context, then for the guests it failed for
void CoopMultiScriptsDone(void);
void CoopMultiProbe(CRunningScript *s, uint32 ip, bool cond, uint16 andOr);	// a player check failed: would another guest pass it
bool CoopMultiWithGuest(CPed *p, CVehicle *in);	// a mission's companion with another guest
bool CoopMultiAllNear(const CVector &at, int area, float dist);	// the other guests
int CoopMultiTaxiElsewhere(void);	// the running mission is another guest's context's taxi job: 1 the host's, 2 that guest's; 0 none
void CoopMultiCollected(int32 id);	// the guest in took this pickup
void CoopMultiPassIn(void);	// a second population pass: the guests take turns
void CoopMultiPassOut(void);
void CoopMultiRelay(const CoopEvent &e);	// a world event for the other guests too
