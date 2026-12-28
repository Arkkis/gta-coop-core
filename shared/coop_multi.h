// EXPERIMENT: one host, up to three guests (COOP_GUESTS=n on the host). Every guest is a whole copy of the one-guest link: the variables of
// the files between coop_multi_begin.obj and coop_multi_end.obj are swapped, so the code in them runs once per guest unchanged. Guest n
// joins on COOP_PORT + n. The first guest (context 0) is in while the engine and the script hooks run.
#pragma once
class CEntity;
class CPlayerPed;
class CVector;
struct CoopEvent;
void CoopMultiProcess(void);	// CCoop::Process for each guest
void CoopMultiPostWorld(void);	// CCoop::PostWorld for each guest
bool CoopMultiOwned(int32 id, bool isVeh);	// another guest runs it
int CoopMultiCur(void);	// the guest whose variables are in
bool CoopMultiIsProxy(CEntity *e);	// any guest's avatar
bool CoopMultiIsSensor(CEntity *e);	// any guest's stand-in
bool CoopMultiOtherHit(CEntity *victim, CEntity *by, int weapon, float damage, int piece, int dir);	// a hit on another guest's avatar: kept for it
CPlayerPed *CoopMultiSensorFor(CEntity *e, CPlayerPed *own);	// the stand-in nearest e
void CoopMultiNearest(const CVector &pos, CVector &best);	// best = another guest's place when that is nearer
void CoopMultiPassIn(void);	// a second population pass: the guests take turns
void CoopMultiPassOut(void);
void CoopMultiRelay(const CoopEvent &e);	// a world event for the other guests too
