// Host peds and vehicles mirrored on the guest: NPC packets, prediction of the guest's own car, fading, recovery.
#include "coop_internal.h"
#include "CopPed.h"
#include "Wanted.h"
#include "EmergencyPed.h"
#include "AudioManager.h"
#include "CarCtrl.h"
#include "AnimBlendAssocGroup.h"
#include "WaterCannon.h"
#include "References.h"
#include "PlayerInfo.h"
// distances (metres)
#define COOP_OWN_CAR_WARP_M 8.0f	// my own car put further than this: a warp (new springs, held until there is ground)
#define COOP_NEAR_OWN_CAR_M 6.0f	// a street object within this of my car is watched as one it may hit
#define COOP_SAME_CAR_M 1.0f	// two copies of one model within this of each other are the same car twice
#define COOP_CAR_GLIDE_M 5.0f	// a copy this near its place glides there, further off it is put there
#define COOP_PEDTYPE_GANG_FIRST 7	// the nine gangs' ped types, the same in both games
#define COOP_PEDTYPE_GANG_LAST 15

// test switches, read once (release reads none: TestEnv)
static const bool vanishLog = LogEnv("COOP_VANISHLOG") != nil;	// mirrors removed while on screen
static const bool noKinematic = TestEnv("COOP_NOKINEMATIC") != nil;	// mirrors are never moved kinematically

uint8 pedShots[COOP_POOL_SLOTS];	// host: shots each ped (by pool index) has fired, NpcPed.shots

// A ped's table slot by its pool index (a handle is slot << 8 | id)
int
PedSlot(CPed *p)
{
	return CPools::GetPedPool()->GetJustIndex_NoFreeAssert(p) & (COOP_POOL_SLOTS-1);
}

CPed *seatShotPed;
CVector seatShotAt;
// host: a ped seated in a vehicle fired. The ped list skips seated peds and the seat list carries no gun, so the shot goes as an event:
// at most one per ped every 150 ms, carrying the shots since (a burst's last shots can go unsent: the picture, not the damage)
static void
SeatShot(CPed *p)
{
	SeatShotHeld *held = host.link.seatShots;
	int &next = host.link.seatShotNext;
	int32 id = CPools::GetPedRef(p);
	uint32 now = NowMs();
	int k = -1;
	for(int i = 0; i < (int)ARRAY_SIZE(host.link.seatShots); i++) if(held[i].ped == id) k = i;
	if(k < 0){
		k = next;
		next = (next + 1) % (int)ARRAY_SIZE(host.link.seatShots);
		held[k].ped = id;
		held[k].at = 0;
		held[k].n = 0;
	}
	held[k].n++;
	if(held[k].at && (int32)(now - held[k].at) < 150) return;
	CEntity *t = p->m_pPointGunAt ? p->m_pPointGunAt : p->m_pSeekTarget ? p->m_pSeekTarget : (CEntity*)p->m_pedInObjective;
	CVector at = t ? t->GetPosition() : p->GetPosition() + p->GetForward()*30.0f;
	CoopEvent e = {};
	e.kind = EV_SEATSHOT;
	e.seatShot.ped = id;
	e.seatShot.weapon = (uint8)p->GetWeapon()->m_eWeaponType;
	e.seatShot.count = Min((int)held[k].n, 3);
	PackVec(e.seatShot.at, at);
	QueueEvent(e);
	static uint32 said;
	if(coopAudit && CoopEveryAt(now, said, 1000)){
		printf("[COOP] seated ped %d fired weapon %d from vehicle %d: sent (%d shots)\n",
			id, CoopLogWeapon(p->GetWeapon()->m_eWeaponType), HandleOfVehicle(p->m_pMyVehicle), (int)e.seatShot.count);
	}
	held[k].at = now;
	held[k].n = 0;
}

void
ApplySeatShot(const EvSeatShot &s)
{
	MirrorPed *m = FindMirrorPedById(s.ped);
	if(!m || m->owned || !m->ped->bInVehicle || !m->ped->m_pMyVehicle || !m->ped->m_rwObject || s.weapon >= COOP_WEAPON_TYPES
		|| s.weapon == COOP_WEAPON_UNARMED){
		if(coopAudit)
			printf("[COOP] seat shot of ped %d not shown: copy %d owned %d seated %d model %d weapon %d\n",
				s.ped,
				m != nil,
				m ? (int)m->owned : -1,
				m ? (int)m->ped->bInVehicle : -1,
				m ? (int)(m->ped->m_rwObject != nil) : -1,
				(int)s.weapon);
		return;
	}
	CPed *ped = m->ped;
	CVehicle *v = ped->m_pMyVehicle;
	int wmi = CWeaponInfo::GetWeaponInfo((eWeaponType)s.weapon)->m_nModelId;
	// the weapon's model is asked for: the gun is in hand from the next burst on
	if(wmi > 0 && !CStreaming::HasModelLoaded(wmi)){
		CStreaming::RequestModel(wmi, STREAMFLAGS_DONT_REMOVE);
		if(coopAudit) printf("[COOP] seat shot of ped %d waits for weapon model %d\n", s.ped, wmi);
		return;
	}
	if(ped->GetWeapon()->m_eWeaponType != (eWeaponType)s.weapon) GiveExactWeapon(ped, s.weapon, 9999, true);
	CWeapon *w = ped->GetWeapon();
	if(CWeaponInfo::GetWeaponInfo(w->m_eWeaponType)->m_eWeaponFire != WEAPON_FIRE_INSTANT_HIT){
		if(coopAudit) printf("[COOP] seat shot of ped %d not shown: weapon %d is no bullet weapon\n", s.ped, (int)s.weapon);
		return;
	}
	seatShotAt = WireVec(s.at);
	CVector firePos;
	if(v->IsCar()){	// from beside the car on the side it shoots to, at its seat (the hand would hit the car), as the avatar's drive-by
		float side;
		firePos = DriveByFirePos(ped, v, seatShotAt, side);
	}else{
		firePos = CWeaponInfo::GetWeaponInfo(w->m_eWeaponType)->m_vecFireOffset;
		ped->TransformToNode(firePos, COOP_PED_HANDR);
	}
	seatShotPed = ped;
	for(int k = 0; k < Min((int)s.count, 3); k++){
		FireCopy(ped, w, firePos);
	}
	seatShotPed = nil;
	static uint32 said;
	// always on
	if(CoopEvery(said, 1000)){
		printf("[COOP] seated mirror ped %d fires weapon %d from vehicle %d (%d shots)\n",
			m->id, CoopLogWeapon((eWeaponType)s.weapon), HandleOfVehicle(v), (int)s.count);
	}
}

// guest: an owned ped's shots go up in SendOwned
void CCoop::PedFired(CPed *p) {
	if(isHost || (guest.guestActive && FindMirrorPed(p) && FindMirrorPed(p)->owned)) {
		pedShots[PedSlot(p)]++;
		if(isHost && coopState == COOP_LINKED && p->bInVehicle && p->m_pMyVehicle && !IsProxyEntity(p)) SeatShot(p);
	}
}



// ---------------------------------------------------------------- host world mirrored on the guest
CVehicle*
MakeVehicle(int model, int extra1, int extra2, uint8 createdBy)
{
	CVehicle *v;
	// a variation from the other side, kept to the model info's six extras (0-5, -1 none): past them the engine indexes its atomics with it
	if(extra1 < -2 || extra1 > 5 || extra2 < -2 || extra2 > 5){
		static bool said;
		if(!said){
			said = true;
			printf("[COOP] car model %d: variation %d %d out of range: a random one (said once)\n", model, extra1, extra2);
		}
		if(extra1 < -2 || extra1 > 5) extra1 = -2;
		if(extra2 < -2 || extra2 > 5) extra2 = -2;
	}
	CVehicleModelInfo::SetComponentsToUse(extra1, extra2);	// the host's variation, not a fresh random one (-2: random)
	if(CModelInfo::IsBoatModel(model))
		v = new CBoat(model, createdBy);
	// (III: Catalina's heli too: as a CAutomobile its suspension lines would go into the ped collision model both helis share (a guest crash in
	// every ped collision)
	else if(CoopHeliModel(model))
		v = new CHeli(model, createdBy);
	else if(CVehicle *own = GameOwnKindVehicle(model, createdBy))	// a kind only this game has (VC: bikes)
		v = own;
	else
		v = new CAutomobile(model, createdBy);
	CVehicleModelInfo::SetComponentsToUse(-2, -2);	// only consumed by models that have variations
	v->SetStatus(STATUS_ABANDONED);
	v->bIsLocked = true;
	v->m_nDoorLock = CARLOCK_UNLOCKED;	// the guest can get in; the host decides what that means
	v->bUsesCollision = true;	// the guest must not walk through host cars; PlaceVehicle overwrites any push
	v->bAffectedByGravity = false;
	v->bEngineOn = true;
	v->bHasBeenOwnedByPlayer = true;
	v->bCanBeDamaged = false;	// the host decides what happens to the car
	CWorld::Add(v);
	if(v->IsCar() || v->IsBike())
		// fades in like a generated car (CAutomobile::ProcessControl); boats and helis have no fade
		CVisibilityPlugins::SetClumpAlpha(v->GetClump(), 0);
	return v;
}

// ---- guest: the car it drives is this game's own (its pad, its physics); the host's copy follows it (PlaceGuestCar)
int32 predVehRef = -1;

bool
Predicting(CVehicle *v)
{
	CVehicle *predVeh = SafeVehAt(predVehRef);
	return predVeh && v == predVeh;
}

// guest: after a far warp of its own car (a script, a garage) the ground there may not be loaded yet: the car is held in place
// until it is (up to 3 s), else it fell through the world and the host, placing its copy from the guest's state, followed it down

void
OwnCarWarpHold(void)
{
	if(!guest.link.ownWarpUntil) return;
	CVehicle *v = FindPlayerVehicle();
	if(!v || (int32)(NowMs() - guest.link.ownWarpUntil) > 0){
		if(v) printf("[COOP] my car's far warp: no ground found within 3 s, released\n");
		guest.link.ownWarpUntil = 0;
		return;
	}
	bool found = false;
	float gz = CWorld::FindGroundZFor3DCoord(guest.link.ownWarpAt.x, guest.link.ownWarpAt.y, guest.link.ownWarpAt.z + 2.0f, &found);
	if(found && Abs(gz - guest.link.ownWarpAt.z) < 4.0f){
		guest.link.ownWarpUntil = 0;
		printf("[COOP] my car's far warp: ground under it now\n");
		return;
	}
	CWorld::Remove(v);
	v->SetPosition(guest.link.ownWarpAt);
	v->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
	v->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
	CWorld::Add(v);
}

// a car's two paint colours from the wire's one word (the first in the low byte, the second above it)
void
SetColours(CVehicle *v, int colours)
{
	v->m_currentColour1 = colours & 0xFF;
	v->m_currentColour2 = colours >> 8 & 0xFF;
}

// the guest's own car put where the host's list has it by now (hp, hs: its place and speed; ageMs old); a far one loads the ground first.
// Returns that place
static CVector
PlaceOwnCarAtHost(CVehicle *v, const float *mat, const CVector &hp, const CVector &hs, int32 ageMs, int colours, float far)
{
	float spd[3], p2[3];
	PackVec(spd, hs);
	CVector now = hp + hs*(ageMs/COOP_STEP_MS);
	PackVec(p2, now);
	if(far > COOP_FAR_WARP_M) CStreaming::LoadScene(hp);
	PlaceVehicle(v, mat, p2, spd, colours);
	// stale spring state kicked the moved car into the air and onto its roof
	if(far > COOP_OWN_CAR_WARP_M && v->IsCar()) ((CAutomobile*)v)->ResetSuspension();
	return now;
}

void
Reconcile(CVehicle *v, const float *mat, const float *pos, const float *speed, int32 ageMs, int colours, bool warped, bool scripted)
{
	CVector hp = WireVec(pos), hs = WireVec(speed);
	SetColours(v, colours);
	// the guest owns the car it drives: the host's copy follows this game (PlaceGuestCar); only a warp the host says it made (garage,
	// respawn, script) is taken: the copy is drawn a moment in the past, 8 m behind at speed, so taking "over 8 m off" as a warp would
	// pull the guest's car back again and again
	float far = (hp - v->GetPosition()).Magnitude();
	// this game moved its own car itself since the last list (a teleport): a host warp flag still in flight is from before it (a script's
	// small lift, then the guest's own warp: under lag the lift's flag would pull the car back)
	CVector &lastSeen = guest.link.ownCarSeen;
	uint32 &lastSeenAt = guest.link.ownCarSeenAt, &ownJumpAt = guest.link.ownCarJumpAt;
	if(lastSeenAt && (int32)(NowMs() - lastSeenAt) < 300
		&& (v->GetPosition() - lastSeen).Magnitude() > COOP_OWN_CAR_JUMP_M + v->GetMoveSpeed().Magnitude()*15.0f){
		ownJumpAt = NowMs();
		printf("[COOP] my car jumped %.0f m here: a host warp in flight is ignored for 2 s\n", (v->GetPosition() - lastSeen).Magnitude());
	}
	if(warped && ownJumpAt && (int32)(NowMs() - ownJumpAt) < COOP_OWN_JUMP_MS) warped = false;
	if(scripted){	// the host's script drives it (ScriptDrivesGuestCar): its pose, every list
		CVector now = PlaceOwnCarAtHost(v, mat, hp, hs, ageMs, colours, far);
		// always on
		static uint32 said;
		if(CoopEvery(said, 1000)){
			printf("[COOP] my car is driven by the host's script: at %.1f %.1f %.1f, %.1f m/s (%.1f m off)\n",
				now.x, now.y, now.z, hs.Magnitude()*COOP_STEPS_PER_S, far);
		}
		lastSeen = v->GetPosition();
		lastSeenAt = NowMs();
		return;
	}
	if(far > COOP_OWN_CAR_WARP_M && warped){
		// a far warp (a garage, a script): the ground there is not loaded yet and the car fell through the world (the host then followed it
		// down)
		CVector now = PlaceOwnCarAtHost(v, mat, hp, hs, ageMs, colours, far);
		v->m_fDistanceTravelled = 0.0f;
		// held there until there is ground under it (OwnCarWarpHold)
		if(far > COOP_FAR_WARP_M){
			guest.link.ownWarpAt = now;
			guest.link.ownWarpUntil = NowMs() + 3000;
		}
		// the camera kept its old direction over the turned car (a fire truck's cannon, which follows it, sprayed away from the fire the
		// host's warp faced it to)
		if(far > COOP_FAR_WARP_M) TheCamera.SetCameraDirectlyBehindForFollowPed_CamOnAString();
		printf("[COOP] my car was moved by the host (%.0f m): taken\n", far);
	}
	lastSeen = v->GetPosition();
	lastSeenAt = NowMs();
}

// guest: map objects (lamp posts, bins, fences) are frozen here -- the host knocks them over and sends the result -- but the car this guest
// drives is this game's own, and driving into an infinite-mass post stopped it dead while the host's copy drove through and toppled it.
// Objects beside that car lose the freeze (uproot and damage work as in single player); the host's copy hits the same thing and its result
// comes back through the breakables list. An object left behind untouched is frozen again.
// ref: the object's handle when taken (a freed slot made again holds another object at the same address). Not reset with the link: an
// object it lists is unfrozen, and only this list freezes it again. A map object made here is not frozen until the host's list has put
// it back once (RestoreMapObject): it is listed too, else its damage was refused and the host's pose, applied over this car's own
// physics, threw the post into the car; frozen: what it was when taken
static struct {
	CObject *obj;
	int32 ref;
	bool frozen;
} ownCarNear[24];
static void
OwnCarNearObjects(void)
{
	CVehicle *v = SafeVehAt(predVehRef);
	for(int i = 0; i < (int)ARRAY_SIZE(ownCarNear); i++){
		CObject *o = ownCarNear[i].obj;
		if(!o) continue;
		bool live = ObjAlive(o, ownCarNear[i].ref);
		bool still = live && v && (o->GetPosition() - v->GetPosition()).Magnitude() < COOP_NEAR_OWN_CAR_M;
		if(!live){
			ownCarNear[i].obj = nil;
			continue;
		}
		if(!still){
			if(ownCarNear[i].frozen && o->GetIsStatic() && !o->bHasBeenDamaged && o->bIsVisible) o->bInfiniteMass = true;
			ownCarNear[i].obj = nil;
		}
	}
	if(!v) return;
	CObjectPool *pool = CPools::GetObjectPool();
	for(int i = 0; i < pool->GetSize(); i++){
		CObject *o = pool->GetSlot(i);
		if(!o || o->ObjectCreatedBy != GAME_OBJECT || !o->GetIsStatic()) continue;
		if(!(o->m_nCollisionDamageEffect || o->m_fUprootLimit > 0.0f)) continue;
		if((o->GetPosition() - v->GetPosition()).Magnitude() > COOP_NEAR_OWN_CAR_M) continue;
		int free = -1;
		bool have = false;
		for(int k = 0; k < (int)ARRAY_SIZE(ownCarNear); k++){
			if(ownCarNear[k].obj == o) have = true;
			if(!ownCarNear[k].obj && free < 0) free = k;
		}
		if(have || free < 0) continue;
		ownCarNear[free].obj = o;
		ownCarNear[free].ref = CPools::GetObjectRef(o);
		ownCarNear[free].frozen = o->bInfiniteMass;
		o->bInfiniteMass = false;
		if(worldLog)
			printf("[COOP] %s beside my car: may break here\n", CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName());
	}
}

bool
CCoop::OwnCarMayBreak(CEntity *o)
{
	for(int i = 0; i < (int)ARRAY_SIZE(ownCarNear); i++) if(ownCarNear[i].obj == o && ObjAlive(ownCarNear[i].obj, ownCarNear[i].ref)) return true;
	return false;
}

void
PredStep(void)	// each frame for the car the guest drives
{
	OwnCarNearObjects();
}

void
PlaceVehicle(CVehicle *v, const float *mat, const float *pos, const float *speed, int colours)
{
	CWorld::Remove(v);
	CMatrix &m = v->GetMatrix();
	SetMatrix9(m, mat);
	m.GetPosition() = WireVec(pos);
	v->m_vecMoveSpeed = WireVec(speed);
	SetColours(v, colours);
	CWorld::Add(v);
}

void
DeleteVehicle(CVehicle *v)
{
	CWorld::Remove(v);
	CWorld::RemoveReferencesToDeletedObject(v);
	delete v;
}

MirrorPed*
FindMirrorPed(CEntity *e)
{
	for(int i = 0; i < COOP_MIRROR_PEDS; i++)
		if(guest.mirrorPeds[i].ped == e) return &guest.mirrorPeds[i];
	return nil;
}

MirrorVeh*
FindMirrorVeh(CEntity *e)
{
	for(int i = 0; i < COOP_MIRROR_VEHS; i++)
		if(guest.mirrorVehs[i].veh == e) return &guest.mirrorVehs[i];
	return nil;
}

// the engine registers references but has no call to drop one pointer: a reference left on a seat slot the ped no longer holds would
// nil whoever sits there later when the ped dies
static void
DropReference(CEntity *e, CEntity **pent)
{
	for(CReference **pp = &e->m_pFirstReference; *pp; pp = &(*pp)->next)
		if((*pp)->pentity == pent){
			CReference *r = *pp;
			*pp = r->next;
			r->next = CReferences::pEmptyList;
			CReferences::pEmptyList = r;
			return;
		}
}

// Every passenger slot of v that still names the ped is emptied, except `keep` (-1: none). WarpPedIntoCar seats a bike's passenger twice (in the
// rider's slot behind the driver and in the next free one), and RemovePassenger clears the first slot only, and none past the bike's own
// count: an avatar that once rode pillion stayed aboard for good, one slot more each ride, and its player died when that bike blew up
static void
ClearPassengerSlots(CVehicle *v, CPed *ped, int keep)
{
	for(int i = 0; i < (int)ARRAY_SIZE(v->pPassengers); i++)
		if(i != keep && v->pPassengers[i] == ped){
			v->pPassengers[i] = nil;
			DropReference(ped, (CEntity**)&v->pPassengers[i]);
		}
}

// The passenger slot (0 = the front seat beside the driver) below `count` that holds the ped, the last one if two do, else -1
int
PassengerSlotOf(CVehicle *v, CPed *ped, int count)
{
	int at = -1;
	for(int i = 0; i < count; i++)
		if(v->pPassengers[i] == ped) at = i;
	return at;
}

// A seated ped follows its car: the seat's place at the car's pose (the ped must be in that car)
void
RefitSeated(CPed *ped)
{
	ped->SetPedPositionInCar();
	ped->GetMatrix().UpdateRW();
	ped->UpdateRwFrame();
}

// Who sits in the car, by seat: 0 the driver, n the passenger slot n-1 of the first `count` slots; the rest nil
void
SeatedPeds(CVehicle *v, CPed *(&seated)[COOP_VEH_SEATS], int count)
{
	for(int i = 0; i < COOP_VEH_SEATS; i++) seated[i] = nil;
	seated[0] = v->pDriver;
	for(int i = 0; i < count; i++) seated[i + 1] = v->pPassengers[i];
}

// a ped just warped in sits at its seat this frame: WarpPedIntoCar gives it the sitting pose at once but leaves it where it stood until its
// next step (a warp after the world's step drew it sitting beside the car for a frame)
static void
SeatNow(CPed *ped)
{
	if(ped->bInVehicle && ped->m_pMyVehicle) RefitSeated(ped);
}

// WarpPedIntoCar puts passengers in the first free slot and doesn't count them; do both properly
void
WarpSeat(CPed *ped, CVehicle *v, int seat)	// 0 = driver, n = passenger slot n-1
{
	ClearPassengerSlots(v, ped, -1);
	ped->m_objective = seat == 0 ? OBJECTIVE_ENTER_CAR_AS_DRIVER : OBJECTIVE_ENTER_CAR_AS_PASSENGER;
	ped->WarpPedIntoCar(v);
	if(seat == 0){
		SeatNow(ped);
		return;
	}
	int want = seat - 1;
	if(want < (int)ARRAY_SIZE(v->pPassengers) && v->pPassengers[want] == ped) ClearPassengerSlots(v, ped, want);	// (a bike's second slot)
	int at = PassengerSlotOf(v, ped, (int)ARRAY_SIZE(v->pPassengers));
	// WarpPedIntoCar looks at the first four slots only (vanilla): a Coach's back rows
	if(at < 0 && want >= 0 && want < v->m_nNumMaxPassengers && want < (int)ARRAY_SIZE(v->pPassengers) && !v->pPassengers[want]){
		// (seats 5-8) left the ped "in" the car with no seat, so the host's list and the guest's copy never had them
		v->pPassengers[want] = ped;
		ped->RegisterReference((CEntity**)&v->pPassengers[want]);
		at = want;
	}
	if(at >= 0 && at != want && want < v->m_nNumMaxPassengers && !v->pPassengers[want]){
		v->pPassengers[want] = ped;
		v->pPassengers[at] = nil;
		DropReference(ped, (CEntity**)&v->pPassengers[at]);	// WarpPedIntoCar registered the first slot
		ped->RegisterReference((CEntity**)&v->pPassengers[want]);
	}
	if(at >= 0) v->m_nNumPassengers++;
	// WarpPedIntoCar gives every seat the driver's pose (hands on the wheel): a passenger sits like one (a passenger warped into a
	// rear seat would sit hunched low)
	if(ped->m_pVehicleAnim && ped->m_rwObject){
		ped->m_pVehicleAnim->blendDelta = -1000.0f;
		GameSitAnim(ped, v, false);	// the engine's own passenger pose (VC: car, low car, bike pillion)
	}
	// as the engine's own seating (PedSetInCarCB): the sit clip stays on its first frame, hands on the lap; played on, CAR_sitp ends with
	// the arms forward as if on a wheel
	if(ped->m_rwObject) ped->StopNonPartialAnims();
	if(ped->m_pVehicleAnim) ped->m_pVehicleAnim->SetCurrentTime(0.0f);
	SeatNow(ped);
}

void
GiveSitAnim(CPed *p)
{
	CVehicle *v = p->m_pMyVehicle;
	if(!p->bInVehicle || !v || !p->m_rwObject) return;
	bool driver = v->pDriver == p;
	GameSitAnim(p, v, driver);	// the engine's own seat pose
	if(!driver) p->StopNonPartialAnims();	// a passenger's sit clip is a pose held on its first frame (WarpSeat)
}

// An association set to fade out and delete itself is freed by the anim update: the ped's m_pVehicleAnim must not keep pointing at it. The engine
// writes through that pointer when the ped next leaves or enters a car (blendDelta = -1000), into whatever the heap gave the block to since.
void
FadeAndDelete(CPed *ped, CAnimBlendAssociation *a, float delta)
{
	a->flags |= ASSOC_DELETEFADEDOUT;
	a->blendDelta = delta;
	if(ped->m_pVehicleAnim == a) ped->m_pVehicleAnim = nil;
}

// a host ped walks to a car and the mirror plays its door anims; seated, the ped leaves the host's list, so the last door anim it was
// handed (the close-door, held at its last frame) stays on the copy for the whole ride: the arm out on the door
bool
IsDoorAnim(int id)
{
	// a van's rear door anims lie apart: left on a seated copy, its passengers would sit outside the van backwards
	return CoopAnimIsCarDoor(id);
}

static void
DropDoorAnims(CPed *p)
{
	if(!p->m_rwObject) return;
	for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(p->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
		if(IsDoorAnim(a->animId) && a->blendDelta >= 0.0f) FadeAndDelete(p, a, -4.0f);	// (the seat audit would read its name through the freed pointer)
}

void
SeatRemove(CVehicle *v, CPed *p)
{
	if(v->pDriver == p) v->RemoveDriver();
	else v->RemovePassenger(p);
	ClearPassengerSlots(v, p, -1);
	p->bInVehicle = false;
	p->m_pMyVehicle = nil;
}

bool
CCoop::CopyAlreadyLeaving(CPed *jacker, CPed *victim)
{
	return jacker->IsPlayer() && IsMirrorPed(victim)
		&& (victim->m_nPedState == COOP_PED_DRAG_FROM_CAR || victim->m_nPedState == COOP_PED_EXIT_CAR);
}

void
CCoop::JackMirrorDriver(CVehicle *v)
{
	if(!IsGuest() || !guest.guestActive || !v || !v->pDriver) return;
	// already on its way out: told again, the original's exit restarted without its anim and the copy sat on (the plugin)
	if(v->pDriver->m_nPedState == COOP_PED_EXIT_CAR || v->pDriver->m_nPedState == COOP_PED_DRAG_FROM_CAR) return;
	MirrorPed *mp = FindMirrorPed(v->pDriver);
	if(!mp || mp->owned) return;
	mp->exiting = true;	// not seated back by the host's list meanwhile
	mp->stageStart = NowMs();
	v->pDriver->SetObjective(OBJECTIVE_LEAVE_CAR, v);
	printf("[COOP] taking the driver seat of %d through the passenger door: its driver (mirror ped %d) gets out\n",
		HandleOfVehicle(v), mp->id);
}

MirrorVeh *
FindMirrorVehById(int id)
{
	for(int i = 0; i < COOP_MIRROR_VEHS; i++)
		if(guest.mirrorVehs[i].veh && guest.mirrorVehs[i].id == id) return &guest.mirrorVehs[i];
	return nil;
}

// the guest's mirror of the host's ped with this id (ids are unique in the table), or nil
MirrorPed *
FindMirrorPedById(int id)
{
	for(int i = 0; i < COOP_MIRROR_PEDS; i++)
		if(guest.mirrorPeds[i].ped && guest.mirrorPeds[i].id == id) return &guest.mirrorPeds[i];
	return nil;
}

// a mirrored ped is about to be deleted: no seat cache may keep pointing at it
void
ForgetPed(CPed *p)
{
	for(int i = 0; i < COOP_MIRROR_VEHS; i++)
		for(int k = 0; k < COOP_VEH_SEATS; k++)
			if(guest.mirrorVehs[i].occ[k] == p) guest.mirrorVehs[i].occ[k] = nil;
}

// A ped moved out of the world and back in at a new place (the engine's lists keep its sector)
static void
MovePed(CPed *ped, const CVector &pos)
{
	CWorld::Remove(ped);
	ped->SetPosition(pos);
	CWorld::Add(ped);
}

// Where a seated copy's drive-by shot leaves a car: beside it on the side the shot goes to (-1 left, 1 right), at the ped's seat
// (the hand would hit the car), as CWeapon::FireInstantHitFromCar. The ped sits in the car
CVector
DriveByFirePos(CPed *ped, CVehicle *v, const CVector &shotAt, float &side)
{
	CVehicleModelInfo *mi = (CVehicleModelInfo*)v->GetModelInfo();
	CVector seat = ped == v->pDriver || ped == v->pPassengers[0] ? mi->GetFrontSeatPosn() : mi->m_positions[CAR_POS_BACKSEAT];
	side = DotProduct(shotAt - v->GetPosition(), v->GetRight()) < 0.0f ? -1.0f : 1.0f;
	return v->GetMatrix() * CVector(side*(v->GetColModel()->boundingBox.max.x + 0.2f), seat.y, seat.z + 0.5f);
}

// A copy fires one shot of its original's: its own clip and reload do not hold the shot up
void
FireCopy(CPed *ped, CWeapon *w, CVector &firePos)
{
	w->m_eWeaponState = WEAPONSTATE_READY;
	w->m_nAmmoInClip = Max(w->m_nAmmoInClip, 1);
	w->Fire(ped, &firePos);
}

// Shots a peer fired since the last list: its count (wraps at 256) against the one seen; 0 on the first list and when the count jumped
// by more than 8 (the other game restarted it)
int
NewShots(uint8 &seen, bool &known, uint8 count)
{
	int n = known ? (uint8)(count - seen) : 0;
	seen = count;
	known = true;
	if(n > 8) n = 0;
	return n;
}

// A ped already out of its seat (SeatRemove) stands free on the car's right, 2.5 m off
void
EjectPedBesideCar(CVehicle *v, CPed *p)
{
	p->bUsesCollision = true;
	p->SetPedState(COOP_PED_IDLE);
	CWorld::Remove(p);
	p->SetPosition(v->GetPosition() + v->GetRight()*2.5f);
	CWorld::Add(p);
}

// A ped, seated or not, out of the car at once, as WARP_PLAYER_FROM_CAR_TO_COORD takes a player out (the sitting anims and the car's height left it
// in the ground), standing on the driver's side, where a jack throws the driver out (on the far side the guest drove off over the host's copy of the
// ped and killed it)
void
PutPedOutOfCar(CVehicle *v, CPed *p)
{
	SeatRemove(v, p);
	p->bUsesCollision = true;
	p->SetPedState(COOP_PED_IDLE);
	p->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	p->RemoveInCarAnims();
	if(p->m_pVehicleAnim) p->m_pVehicleAnim->blendDelta = -1000.0f;
	p->m_pVehicleAnim = nil;
	CAnimManager::BlendAnimation(p->GetClump(), p->m_animGroup, COOP_ANIM_IDLE, 100.0f);
	CVector at = v->GetPosition() - v->GetRight()*2.5f;
	bool ground = false;
	float gz = CWorld::FindGroundZFor3DCoord(at.x, at.y, at.z + 2.0f, &ground);
	if(ground) at.z = gz + p->GetDistanceFromCentreOfMassToBaseOfModel();
	CWorld::Remove(p);
	p->SetPosition(at);
	CWorld::Add(p);
}

// A weapon's models loaded and kept (VC's minigun has its barrels as a second model): an unloaded one crashes AddWeaponModel
void
LoadWeaponModels(int weapon)
{
	int mi = CWeaponInfo::GetWeaponInfo((eWeaponType)weapon)->m_nModelId;
	int mi2 = CoopWeaponModel2(weapon);
	bool asked = false;
	if(mi > 0 && !CStreaming::HasModelLoaded(mi)){
		CStreaming::RequestModel(mi, STREAMFLAGS_DONT_REMOVE);
		asked = true;
	}
	if(mi2 > 0 && !CStreaming::HasModelLoaded(mi2)){
		CStreaming::RequestModel(mi2, STREAMFLAGS_DONT_REMOVE);
		asked = true;
	}
	if(asked) CStreaming::LoadAllRequestedModels(false);
}

// A ped given exactly this weapon, in its own slot, and nothing else of its weapons changed: a weapon mod that swaps what GiveWeapon
// gives (Rainbomizer's randomizer) would leave a copy with another gun than its original, a stand-in with another than the guest's.
// Returns the slot; inHand: that slot current too.
int
GiveExactWeapon(CPed *ped, int weapon, int ammo, bool inHand)
{
	eWeaponType w = (eWeaponType)weapon;
	LoadWeaponModels(weapon);
	uint8 before[COOP_WEAPON_SLOTS][sizeof(CWeapon)];
	static_assert(sizeof(before) == sizeof(ped->m_weapons), "one CWeapon a slot");
	memcpy(before, ped->m_weapons, sizeof(before));
	int slot = ped->GiveWeapon(w, ammo);
	if(slot < 0 || slot >= COOP_WEAPON_SLOTS){
		// always on
		printf("[COOP] weapon %d given: no slot came back (%d)\n", CoopLogWeapon(weapon), slot);
		return -1;
	}
	for(int i = 0; i < COOP_WEAPON_SLOTS; i++)
		if(i != slot && memcmp(&ped->m_weapons[i], before[i], sizeof(CWeapon))){
			// always on
			printf("[COOP] weapon %d given: slot %d changed with it, put back\n", CoopLogWeapon(weapon), i);
			memcpy(&ped->m_weapons[i], before[i], sizeof(CWeapon));
		}
	CWeapon &k = ped->m_weapons[slot];
	if(k.m_eWeaponType != w){
		// always on
		printf("[COOP] weapon %d given, %d came: %d put in slot %d\n", CoopLogWeapon(weapon), CoopLogWeapon(k.m_eWeaponType),
			CoopLogWeapon(weapon), slot);
		k.m_eWeaponType = w;
		k.m_nAmmoTotal = ammo;
		k.m_nAmmoInClip = Min(ammo, CWeaponInfo::GetWeaponInfo(w)->m_nAmountofAmmunition);
		k.m_eWeaponState = WEAPONSTATE_READY;
	}
	if(inHand) WeaponInHand(ped, weapon);
	return slot;
}

// A weapon the ped holds made current (unarmed: slot 0, its type in both games). The slot overload of SetCurrentWeapon itself: the
// weapon-type one goes through Rainbomizer's switch logic, which keeps a ped other than the player on its old slot and gives the
// player another. III's SetCurrentWeapon takes the type, its slot there.
void
WeaponInHand(CPed *ped, int weapon)
{
	int slot = weapon == COOP_WEAPON_UNARMED ? (int)COOP_WEAPON_UNARMED : ped->GetWeaponSlot((eWeaponType)weapon);
	if(slot < 0 || slot >= COOP_WEAPON_SLOTS) return;
	if(weapon != COOP_WEAPON_UNARMED) LoadWeaponModels(weapon);
	ped->SetCurrentWeapon(slot);
	if(ped == FindPlayerPed()) ((CPlayerPed*)ped)->m_nSelectedWepSlot = slot;
	if(ped->GetWeapon()->m_eWeaponType != weapon && weapon != COOP_WEAPON_UNARMED)
		// always on
		printf("[COOP] weapon %d not in hand after SetCurrentWeapon (slot %d current, %d asked)\n", CoopLogWeapon(weapon),
			(int)ped->m_currentWeapon, slot);
}

// A copy takes the weapon its original holds (0 = unarmed): given with ammo, then in hand
void
HoldWeapon(CPed *ped, int weapon)
{
	if(weapon) GiveExactWeapon(ped, weapon, 9999, true);
	else WeaponInHand(ped, COOP_WEAPON_UNARMED);
}

// A mirrored ped leaves the world: out of its seat, out of the seat caches and the population, its table slot free
void
ReleaseMirrorPed(MirrorPed *mp)
{
	if(mp->ped->bInVehicle && mp->ped->m_pMyVehicle) SeatRemove(mp->ped->m_pMyVehicle, mp->ped);
	ForgetPed(mp->ped);
	CPopulation::RemovePed(mp->ped);
	mp->ped = nil;
}

// a mirror whose own physics went NaN (a mirror bike beside the guest: matrix and speeds NaN, assert in CPhysical::RemoveAndAdd)
// is put back at the host's last pose
static bool
HealNaNMirror(MirrorVeh &m, bool inPlace = false)
{
	if(!m.veh) return false;
	const CMatrix &vm = m.veh->GetMatrix();
	float sum = vm.GetPosition().x + vm.GetPosition().y + vm.GetPosition().z + vm.GetRight().x + vm.GetForward().y + vm.GetUp().z
		+ m.veh->m_vecMoveSpeed.x + m.veh->m_vecMoveSpeed.y + m.veh->m_vecMoveSpeed.z;
	if(sum == sum && Abs(sum) < 1.0e7f) return false;	// finite
	float hs = m.pos.x + m.pos.y + m.pos.z + m.mat[0] + m.mat[4] + m.mat[8];
	printf("[COOP] mirror car %d (model %d, %s) went NaN here (pos %.1f %.1f %.1f, speed %.2f %.2f %.2f, status %d): %s at wall %u\n",
		m.id, m.model, m.veh->IsBike() ? "bike" : "car", vm.GetPosition().x, vm.GetPosition().y, vm.GetPosition().z,
		m.veh->m_vecMoveSpeed.x, m.veh->m_vecMoveSpeed.y, m.veh->m_vecMoveSpeed.z, (int)m.veh->GetStatus(),
		hs == hs ? "put back at the host's last pose" : "no pose to go back to, left", (unsigned)NowMs());
	if(hs == hs){
		float zero[3] = { 0, 0, 0 };
		m.veh->m_vecTurnSpeed = CVector(0, 0, 0);
		// inside the world step's walk of the moving list: the entity stays on it, only its pose is mended (ProcessCollision's RemoveAndAdd
		// re-files it by the new bounds)
		if(inPlace){
			CMatrix &mm = m.veh->GetMatrix();
			SetMatrix9(mm, m.mat);
			mm.GetPosition() = m.pos;
			m.veh->m_vecMoveSpeed = CVector(0, 0, 0);
		}else PlaceVehicle(m.veh, m.mat, &m.pos.x, zero, m.veh->m_currentColour1 | m.veh->m_currentColour2 << 8);
	}
	return true;
}

static const bool noPoseHeal = TestEnv("COOP_NOPOSEHEAL") != nil;	// test switch: a NaN pose reaches the camera, as before HealOwnPose

// The local player's (or its vehicle's) last sound pose, taken after each world step
static struct {
	float mat[9];
	CVector pos;
	int32 ref;	// the pool handle of the ped or vehicle it is of
	bool inVehicle, set;
	uint32 saidAt;	// NowMs of the last log line: a surface that spoils the pose every frame would fill the log
} soundPose;

// any moving entity whose pose went non-finite or off the map (ProcessCollision's RemoveAndAdd files it by sector, and crashes there): named in the log,
// stopped, set upright beside what it rode or the nearest player
static bool
EntityPoseBad(CEntity *e)
{
	const CMatrix &m = e->GetMatrix();
	CVector p = m.GetPosition();
	const CVector &r = m.GetRight(), &f = m.GetForward(), &u = m.GetUp();
	float s = p.x + p.y + p.z + r.x + r.y + r.z + f.x + f.y + f.z + u.x + u.y + u.z;
	if(e->IsPed() || e->IsVehicle() || e->IsObject()){
		const CVector &v = ((CPhysical*)e)->m_vecMoveSpeed;
		s += v.x + v.y + v.z;
	}
	if(!(s == s && Abs(s) < 1.0e7f)) return true;
	CRect b = e->GetBoundRect();
	return CWorld::GetSectorIndexX(b.left) < 0 || CWorld::GetSectorIndexX(b.right) >= NUMSECTORS_X || CWorld::GetSectorIndexY(b.top) < 0
		|| CWorld::GetSectorIndexY(b.bottom) >= NUMSECTORS_Y;
}

void
CCoop::HealNaNMirrorEntity(CEntity *e)
{
	if(!isHost && guest.guestActive && e->IsVehicle())
		// NaN: back to the host's pose; finite but off the map goes on below
		for(int i = 0; i < COOP_MIRROR_VEHS; i++) if(guest.mirrorVehs[i].veh == e && HealNaNMirror(guest.mirrorVehs[i], true)) return;
	if(!(e->IsPed() || e->IsVehicle() || e->IsObject()) || !EntityPoseBad(e)) return;
	CPhysical *ph = (CPhysical*)e;
	CMatrix &m = e->GetMatrix();
	bool finite = m.GetPosition().x == m.GetPosition().x && m.GetPosition().y == m.GetPosition().y && m.GetPosition().z == m.GetPosition().z;
	// a plane flies its path off the map and back (VC's airliner every flight: set beside the player every frame, both sides); NaN still
	// heals
	if(e->IsVehicle() && ((CVehicle*)e)->IsPlane() && finite) return;
	// player's own heli/boat/ped past the sector grid edge: pull gently back inside the map and cancel outward speed instead of pinning it
	// at FindPlayerCoors() (which is also off the map) every frame
	if(finite && (e == (CEntity*)FindPlayerVehicle() || e == (CEntity*)FindPlayerPed())){
		CVector p = m.GetPosition();
		CoopToMap(&p.x);
		if(p.x != m.GetPosition().x && (p.x - m.GetPosition().x) * ph->m_vecMoveSpeed.x < 0.0f) ph->m_vecMoveSpeed.x = 0.0f;
		if(p.y != m.GetPosition().y && (p.y - m.GetPosition().y) * ph->m_vecMoveSpeed.y < 0.0f) ph->m_vecMoveSpeed.y = 0.0f;
		m.GetPosition().x = p.x;
		m.GetPosition().y = p.y;
		return;
	}
	bool own = e == (CEntity*)FindPlayerVehicle() || e == (CEntity*)FindPlayerPed();
	CVector at = own && soundPose.set ? soundPose.pos : FindPlayerCoors();
	CVehicle *rode = e->IsPed() ? ((CPed*)e)->m_pMyVehicle : nil;
	if(own && soundPose.set) rode = nil;	// back where it last was, not beside a vehicle left long ago
	if(rode && rode != e && !EntityPoseBad(rode)) at = rode->GetPosition() + CVector(0.0f, 0.0f, 1.5f);
	else if(!(own && soundPose.set) && proxy && proxy != e
			&& (e->GetPosition() - proxy->GetPosition()).MagnitudeSqr2D() < (e->GetPosition() - at).MagnitudeSqr2D())
		at = proxy->GetPosition();
	CoopToMap(&at.x);
	CEntity *by = e->IsPed() ? ((CPed*)e)->m_pCollidingEntity : nil;
	printf("[COOP] %s %d (model %d) went %s at %.1f %.1f %.1f, speed %.2f %.2f %.2f, %s%sstate %d, rode %d (model %d), touching %d (model %d), damage by %d (model %d): stopped and set at %.1f %.1f %.1f at wall %u\n",
		e->IsPed() ? "ped" : e->IsVehicle() ? "vehicle" : "object",
		e->IsPed() ? CPools::GetPedRef((CPed*)e) : e->IsVehicle() ? CPools::GetVehicleRef((CVehicle*)e) : CPools::GetObjectRef((CObject*)e),
		e->GetModelIndex(), m.GetPosition().x == m.GetPosition().x ? "off the map" : "NaN", m.GetPosition().x, m.GetPosition().y,
		m.GetPosition().z, ph->m_vecMoveSpeed.x, ph->m_vecMoveSpeed.y, ph->m_vecMoveSpeed.z, isHost ? "host, " : "guest, ",
		IsMirror(e) ? "mirror, " : "", e->IsPed() ? (int)((CPed*)e)->m_nPedState : (int)e->GetStatus(),
		rode ? CPools::GetVehicleRef(rode) : -1, rode ? rode->GetModelIndex() : -1,
		by && by->IsVehicle() ? CPools::GetVehicleRef((CVehicle*)by) : by && by->IsPed() ? CPools::GetPedRef((CPed*)by) : -1,
		by ? by->GetModelIndex() : -1,
		ph->m_pDamageEntity && ph->m_pDamageEntity->IsVehicle() ? CPools::GetVehicleRef((CVehicle*)ph->m_pDamageEntity) : -1,
		ph->m_pDamageEntity ? ph->m_pDamageEntity->GetModelIndex() : -1, at.x, at.y, at.z, (unsigned)NowMs());
	float h = m.GetForward().x == m.GetForward().x && m.GetForward().y == m.GetForward().y
		&& Abs(m.GetForward().x) + Abs(m.GetForward().y) > 0.01f ? CGeneral::GetATanOfXY(m.GetForward().x,
			m.GetForward().y) - HALFPI : 0.0f;
	m.SetRotateZ(h);
	m.GetPosition() = at;	// in place: the moving list keeps it, ProcessCollision's RemoveAndAdd files it by the new bounds
	ph->m_vecMoveSpeed = ph->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
	ph->m_vecMoveFriction = ph->m_vecTurnFriction = CVector(0.0f, 0.0f, 0.0f);
}

static const char *
EntityKind(CEntity *e)
{
	return e->IsPed() ? "ped" : e->IsVehicle() ? "vehicle" : e->IsObject() ? "object" : "building";
}

// Whatever else has a non-finite pose, named: whether the player's own is the only one or came from something beside it
template<class Pool> static void
LogBadPoses(Pool *pool, CEntity *own)
{
	int said = 0;
	for(int i = 0; i < pool->GetSize() && said < 4; i++){
		CEntity *e = (CEntity*)pool->GetSlot(i);
		if(!e || e == own) continue;
		float mat[9];
		PackMatrix9(mat, e->GetMatrix());
		CVector p = e->GetPosition();
		if(CoopFinite(mat, 9) && CoopFinite(&p.x, 3)) continue;
		said++;
		printf("[COOP] pose no number too: %s slot %d (model %d) at %.1f %.1f %.1f, right %.2f %.2f %.2f, forward %.2f %.2f %.2f, up %.2f %.2f %.2f, status %d%s\n",
			EntityKind(e), i, e->GetModelIndex(), p.x, p.y, p.z, mat[0], mat[1], mat[2], mat[3], mat[4], mat[5], mat[6], mat[7], mat[8],
			(int)e->GetStatus(), CCoop::IsMirror(e) ? ", mirror" : "");
	}
}

static void
LogOwnPoseBad(CPhysical *e, uint32 now)
{
	if(soundPose.saidAt && CoopElapsed(now, soundPose.saidAt) < 1000) return;
	soundPose.saidAt = now;
	const CMatrix &m = e->GetMatrix();
	CEntity *on = nil;
	if(e->IsPed()){
		CPed *p = (CPed*)e;
		on = p->m_pCurrentPhysSurface ? (CEntity*)p->m_pCurrentPhysSurface : p->m_pCurSurface;
	}
	printf("[COOP] my %s's pose is no number after the world step: at %.1f %.1f %.1f, speed %.2f %.2f %.2f, standing on %s (model %d), damage by model %d, last sound at %.1f %.1f %.1f: put back at wall %u\n",
		e->IsPed() ? "player" : "vehicle", m.GetPosition().x, m.GetPosition().y, m.GetPosition().z, e->m_vecMoveSpeed.x,
		e->m_vecMoveSpeed.y, e->m_vecMoveSpeed.z, on ? EntityKind(on) : "nothing", on ? on->GetModelIndex() : -1,
		e->m_pDamageEntity ? e->m_pDamageEntity->GetModelIndex() : -1, soundPose.pos.x, soundPose.pos.y, soundPose.pos.z, (unsigned)now);
	LogBadPoses(CPools::GetVehiclePool(), e);
	LogBadPoses(CPools::GetObjectPool(), e);
	LogBadPoses(CPools::GetPedPool(), e);
}

// Both sides, right after the world step: the local player's pose gone non-finite is put back before the camera follows it. The camera
// eases from its own last values, so one frame of NaN stays in it for good: streaming then walks the sectors from INT_MIN (the game stood
// still for half a minute) and the next line of sight from it reads outside the sector array (the crash after).
void
HealOwnPose(void)
{
	CVehicle *v = FindPlayerVehicle();
	CPhysical *e = v ? (CPhysical*)v : (CPhysical*)FindPlayerPed();
	if(!e) return;
	int32 ref = v ? CPools::GetVehicleRef(v) : CPools::GetPedRef((CPed*)e);
	bool same = soundPose.set && soundPose.ref == ref && soundPose.inVehicle == (v != nil);
	CMatrix &m = e->GetMatrix();
	CVector pos = m.GetPosition();
	float mat[9];
	PackMatrix9(mat, m);
	if(CoopFinite(mat, 9) && CoopFinite(&pos.x, 3) && CoopFinite(&e->m_vecMoveSpeed.x, 3) && CoopFinite(&e->m_vecTurnSpeed.x, 3)){
		memcpy(soundPose.mat, mat, sizeof(mat));
		soundPose.pos = pos;
		soundPose.ref = ref;
		soundPose.inVehicle = v != nil;
		soundPose.set = true;
		return;
	}
	if(!soundPose.set || noPoseHeal) return;	// no pose to go back to: HealNaNMirrorEntity rights it before its next step
	LogOwnPoseBad(e, NowMs());
	CWorld::Remove(e);
	if(same) SetMatrix9(m, soundPose.mat);
	else m.SetRotateZ(0.0f);	// just in or out of a vehicle: that pose is the other's, only its place is used
	m.GetPosition() = soundPose.pos;
	e->m_vecMoveSpeed = e->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
	e->m_vecMoveFriction = e->m_vecTurnFriction = CVector(0.0f, 0.0f, 0.0f);
	m.UpdateRW();
	e->UpdateRwFrame();
	CWorld::Add(e);
}

void
ValidateMirrors(void)
{
	for(int i = 0; i < COOP_MIRROR_PEDS; i++)
		if(guest.mirrorPeds[i].ped && !PedAlive(guest.mirrorPeds[i].ped, guest.mirrorPeds[i].pedRef)){
			if(coopAudit) printf("[COOP] mirror ped %d gone from the pool\n", guest.mirrorPeds[i].id);
			ForgetPed(guest.mirrorPeds[i].ped);
			guest.mirrorPeds[i].ped = nil;
		}
	for(int i = 0; i < COOP_MIRROR_VEHS; i++)
		if(guest.mirrorVehs[i].veh && !VehAlive(guest.mirrorVehs[i].veh, guest.mirrorVehs[i].vehRef)){
			guest.mirrorVehs[i].veh = nil;
			memset(guest.mirrorVehs[i].occ, 0, sizeof(guest.mirrorVehs[i].occ));
		}
	for(int i = 0; i < COOP_MIRROR_VEHS; i++) if(guest.mirrorVehs[i].veh) HealNaNMirror(guest.mirrorVehs[i]);
	// a new avatar is made in the world: left set, DressAvatar added it a second time
	if(proxy && !PedAlive(proxy, proxyRef)){
		proxy = nil;
		avatarUndressed = false;
	}
}

// mirror ped churn, reported every 5 s (always on: "peds come and go near the guest" is read from the logs)
static int mpCreated, mpExpired, mpSwept;

// guest: the ped models a copy waits for. SWAT, FBI and army are loaded and dropped by the player's stars (CStreaming::StreamVehiclesAndPeds),
// and dropping one that is still loading cancels the request: without stars here a mission's soldiers, a script's SWAT rope men and the
// law after a host far away would never get a copy.
// (process-wide: an entry counts for 3 s only)
static struct { int model; uint32 at; } wantedModels[4];
static void
NoteWanted(int model)
{
	int k = 0;
	for(int i = 0; i < ARRAY_SIZE(wantedModels); i++){
		if(wantedModels[i].model == model){
			k = i;
			break;
		}
		if((int32)(wantedModels[i].at - wantedModels[k].at) < 0) k = i;
	}
	if(wantedModels[k].model != model) printf("[COOP] a copy waits for ped model %d: kept loading\n", model);
	wantedModels[k].model = model;
	wantedModels[k].at = NowMs();
}

bool
CCoop::MirrorWantsModel(int model)
{
	if(!IsGuest()) return false;
	for(int i = 0; i < ARRAY_SIZE(wantedModels); i++)
		if(wantedModels[i].model == model && wantedModels[i].at && (int32)(NowMs() - wantedModels[i].at) < 3000) return true;
	// ... and while one stands here
	for(int i = 0; i < COOP_MIRROR_PEDS; i++) if(guest.mirrorPeds[i].ped && guest.mirrorPeds[i].ped->GetModelIndex() == model) return true;
	return false;
}

// a ped of the class the model belongs to: a cop has its pursuit and arrest in CCopPed, which runs on this side only while the guest owns it
// (ownership). type: a civilian's, a woman's or a gang's; any other is made a man's
CPed*
NewPedOfModel(int model, int type)
{
	if(type != PEDTYPE_CIVFEMALE && !(type >= COOP_PEDTYPE_GANG_FIRST && type <= COOP_PEDTYPE_GANG_LAST)) type = PEDTYPE_CIVMALE;
	if(model == COOP_MODEL_COP || model == COOP_MODEL_SWAT || model == COOP_MODEL_FBI || model == COOP_MODEL_ARMY)
		return new CCopPed(model == COOP_MODEL_COP ? COP_STREET : model == COOP_MODEL_SWAT ? COP_SWAT : model == COOP_MODEL_FBI ? COP_FBI
			: COP_ARMY);
	if(model == COOP_MODEL_MEDIC) return new CEmergencyPed(PEDTYPE_EMERGENCY);
	if(model == COOP_MODEL_FIREMAN) return new CEmergencyPed(PEDTYPE_FIREMAN);
	return new CCivilianPed((ePedType)type, model);
}

// the mirrored copy of a host ped, created on first sight; a ped keeps the same copy on the street, in a car and back out
MirrorPed*
MirrorPedFor(int32 id, int model, const CVector &pos)
{
	if(model == COOP_MODEL_PLAYER) model = AvatarModel();	// the host player in a seat wears the host's skin
	model = PeerModel(id, model);	// another guest
	MirrorPed *freeSlot = nil;
	for(int k = 0; k < COOP_MIRROR_PEDS; k++){
		if(guest.mirrorPeds[k].ped && guest.mirrorPeds[k].id == id){
			if(guest.mirrorPeds[k].ped->GetModelIndex() == model) return &guest.mirrorPeds[k];
			if(coopAudit)
				printf("[COOP] mirror ped %d is model %d here, %d at the host: made anew\n",
					id, guest.mirrorPeds[k].ped->GetModelIndex(), model);
			ReleaseMirrorPed(&guest.mirrorPeds[k]);	// the handle was reused by another person
		}
		if(!guest.mirrorPeds[k].ped && !freeSlot) freeSlot = &guest.mirrorPeds[k];
	}
	if(GuestSpawnedPedListed(id, model, pos)) return nil;	// one a mod made here: this game has the original
	if(!freeSlot || CPools::GetPedPool()->GetNoOfUsedSpaces() > CPools::GetPedPool()->GetSize() - 12){
		if(coopAudit)
			printf("[COOP] no room for a mirror ped (slot %d, pool %d)\n", freeSlot != nil, CPools::GetPedPool()->GetNoOfUsedSpaces());
		static bool censusSaid;	// once: what fills the pool besides the mirror table (always on)
		if(freeSlot && !censusSaid){
			censusSaid = true;
			int mirrors = 0;
			for(int k = 0; k < COOP_MIRROR_PEDS; k++) mirrors += guest.mirrorPeds[k].ped != nil;
			printf("[COOP] ped pool full with %d in the mirror table, list nodes %d of %d, sector nodes %d of %d; the others:\n",
				mirrors, CPools::GetPtrNodePool()->GetNoOfUsedSpaces(), CPools::GetPtrNodePool()->GetSize(),
				CPools::GetEntryInfoNodePool()->GetNoOfUsedSpaces(), CPools::GetEntryInfoNodePool()->GetSize());
			CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
			for(int i = 0; i < pp->GetSize(); i++){
				CPed *p = pp->GetSlot(i);
				if(!p) continue;
				bool inTable = false;
				for(int k = 0; k < COOP_MIRROR_PEDS && !inTable; k++) inTable = guest.mirrorPeds[k].ped == p;
				if(!inTable)
					printf("[COOP]   pool %d: model %d type %d state %d created by %d at %.0f %.0f %.0f, in car %d, player %d, avatar %d\n",
						i,
						p->GetModelIndex(),
						p->m_nPedType,
						p->m_nPedState,
						p->CharCreatedBy,
						p->GetPosition().x,
						p->GetPosition().y,
						p->GetPosition().z,
						(int)p->bInVehicle,
						(int)p->IsPlayer(),
						(int)(p == proxy));
			}
		}
		return nil;
	}
	CBaseModelInfo *mi = model >= 0 && model < MODELINFOSIZE ? CModelInfo::GetModelInfo(model) : nil;
	if(!mi || mi->GetModelType() != MITYPE_PED){
		printf("[COOP] bad ped model %d\n", model);
		return nil;
	}
	if(!CStreaming::HasModelLoaded(model) || !mi->GetRwObject()){
		if(coopAudit){
			static uint32 lastW;
			if(CoopEvery(lastW, 2000)){
				printf("[COOP] ped model %d (%s) not loaded yet (loaded %d, rw %d)\n",
					model, mi->GetModelName(), (int)CStreaming::HasModelLoaded(model), mi->GetRwObject() != nil);
			}
		}
		// a special-character slot nothing was loaded into (its name not here yet, or a character this game has no file for) has no name in
		// San Andreas, and asking for it hangs the streamer on an empty read
		if(model >= COOP_MODEL_SPECIAL01 && model < COOP_MODEL_SPECIAL01 + COOP_SPECIAL_SLOTS && !mi->GetModelName()[0]) return nil;
		NoteWanted(model);
		CStreaming::RequestModel(model, 0);
		return nil;
	}
	CPed *ped = NewPedOfModel(model, PEDTYPE_CIVMALE);
	ped->SetPosition(pos);
	ped->SetOrientation(0.0f, 0.0f, 0.0f);
	ped->m_nPedState = COOP_PED_NONE;
	ped->bIsStanding = true;
	ped->bExplosionProof = ped->bBulletProof = ped->bFireProof = ped->bCollisionProof = ped->bMeleeProof = true;
	ped->CharCreatedBy = MISSION_CHAR;
	CWorld::Add(ped);
	CVisibilityPlugins::SetClumpAlpha(ped->GetClump(), 0);	// fades in like a ped the engine creates (CPed::ProcessControl)
	mpCreated++;
	if(coopAudit)	// pop-in check, like the cars
		printf("[COOP] mirror ped %d (model %d) appeared %.0f m away, in view %d\n",
			id, model, (pos - TheCamera.GetPosition()).Magnitude(), (int)TheCamera.IsSphereVisible(pos, 1.0f));
	memset(freeSlot, 0, sizeof(*freeSlot));
	freeSlot->id = id;
	freeSlot->ped = ped;
	freeSlot->pedRef = CPools::GetPedRef(ped);
	return freeSlot;
}

bool
EngineDriven(CPed *p)
{
	return p->m_nPedState == COOP_PED_SEEK_CAR || p->m_nPedState == COOP_PED_ENTER_CAR || p->m_nPedState == COOP_PED_EXIT_CAR
		|| p->m_nPedState == COOP_PED_CARJACK || p->m_nPedState == COOP_PED_DRAG_FROM_CAR;
}

// this game's engine is putting the mirror's ped out of its car (EngineDriven), inside the time its exit sequence may take
bool
IsPutOutByEngine(const MirrorPed *mp, CPed *ped, uint32 now)
{
	return mp->exiting && EngineDriven(ped) && mp->stageStart && (int32)(now - mp->stageStart) < COOP_EXIT_BUDGET;
}

// the host's ped is getting out (or is being pulled out): this copy starts the engine's exit sequence now, whatever the engine's own gates say (a cop's
// wait for its car to stand still, CanPedExitCar, the room test: CPed::SetExitCar skips them for a copy). The host's ped is out a one-way trip
// before this one; the seat list and the ped list leave the copy alone while the sequence runs (4 s at most)
void
StartExit(MirrorPed *mp, CVehicle *v, uint8 hostState)
{
	if(mp->exiting) return;
	CPed *ped = mp->ped;
	mp->exiting = true;
	mp->stageStart = NowMs();
	// this game's own engine already puts it out (the guest jacked it): the host's drag is the same one
	if(ped->m_nPedState == COOP_PED_DRAG_FROM_CAR || ped->m_nPedState == COOP_PED_EXIT_CAR){
		printf("[COOP] mirror ped %d is being put out of car %d by this game's engine (state %d): its sequence finishes\n",
			mp->id, HandleOfVehicle(v), CoopLogState(ped->m_nPedState));
		return;
	}
	// pulled out by whoever jacks it on the host (the host player: its avatar here is a puppet and jacks nobody)
	if(hostState == COOP_PED_DRAG_FROM_CAR){
		int door = v->pDriver == ped ? CAR_DOOR_LF : v->pPassengers[0] == ped ? CAR_DOOR_RF : v->pPassengers[1] == ped ? CAR_DOOR_LR
			: CAR_DOOR_RR;
		ped->SetBeingDraggedFromCar(v, door, false);
	}else{
		ped->SetObjective(OBJECTIVE_LEAVE_CAR, v);
		ped->SetExitCar(v, 0);
	}
	printf("[COOP] mirror ped %d %s car %d (host state %d): state here %d\n",
		mp->id, hostState == COOP_PED_DRAG_FROM_CAR ? "is dragged out of" : "gets out of", HandleOfVehicle(v), CoopLogState(hostState),
		CoopLogState(ped->m_nPedState));
}

// guest: the host lists a seat of a mirror car empty: whoever this game still has there goes (unseated, the host's stepped-out avatar
// copy removed), unless this game simulates it or it moved to another seat (mine: the car I sit in, every change logged)
static void
ReleaseSeat(MirrorVeh *m, int seat, const int32 *occIds, bool mine, uint32 now)
{
	CPed *cur = m->occ[seat];
	if(cur){
		MirrorPed *cm = nil;
		for(int k = 0; k < COOP_MIRROR_PEDS; k++) if(guest.mirrorPeds[k].ped == cur) cm = &guest.mirrorPeds[k];
		// a ped I simulate sits there by its own engine: the host's list (a round trip old) does not unseat it
		if(cm && cm->owned) return;
		// moved to another seat (shuffled over to the wheel): that seat's turn re-seats it, not out and in again
		if(cm) for(int k = 0; k < COOP_VEH_SEATS; k++) if(k != seat && occIds[k] == cm->id){
			m->occ[seat] = nil;
			return;
		}
		if(mine)
			printf("[COOP] my car seat %d: host says empty, %s model %d goes (exiting %d, in it %d) at wall %u\n",
				seat,
				cm ? "mirror ped" : "ped",
				cur->GetModelIndex(),
				cm ? (int)cm->exiting : -1,
				(int)(cur->bInVehicle && cur->m_pMyVehicle == m->veh),
				now);
		// this game's own engine is putting it out (the guest jacks it: the host's ped is put out at once and the seat is empty before
		// the drag ends here)
		if(cm && !cm->exiting && (cur->m_nPedState == COOP_PED_EXIT_CAR || cur->m_nPedState == COOP_PED_DRAG_FROM_CAR)){
			cm->exiting = true;
			cm->stageStart = now;
			printf("[COOP] mirror ped %d is being put out of car %d by this game's engine (state %d): its sequence finishes\n",
				cm->id, m->id, cur->m_nPedState);
		}
		if(!(cm && IsPutOutByEngine(cm, cur, now))
			&& cur->bInVehicle && cur->m_pMyVehicle == m->veh)
			SeatRemove(m->veh, cur);
		// the host stepped out: its avatar appears on foot, the seat copy must not stand next to it until it times out
		if(cm && IsAvatarModel(cur->GetModelIndex()) && !cm->exiting){
			ForgetPed(cur);
			CPopulation::RemovePed(cur);
			cm->ped = nil;
		}
		m->occ[seat] = nil;
	}
}

// guest, every second: where a mirror ped seated in my car sits and what it is drawn with
static void
LogMyCarSeat(MirrorVeh *m, MirrorPed *mp, int seat, uint8 state, uint32 now)
{
	CPed *ped = mp->ped;
	static uint32 said;
	if(CoopEveryAt(now, said, 1000)){
		// in the car's frame (vector x matrix = the inverse rotation): x right, y forward, z up
		CVector d = Multiply3x3(ped->GetPosition() - m->veh->GetPosition(), m->veh->GetMatrix());
		char buf[256];
		int n = 0;
		for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a
			&& n < 220; a = RpAnimBlendGetNextAssociation(a))
			if(a->blendAmount > 0.05f)
				n = CoopAppended(n,
					snprintf(buf + n, sizeof(buf) - n, " %d@%.2f(%.2f/%.2f%s%s)", a->animId, a->blendAmount, a->currentTime,
						a->hierarchy->totalLength, (a->flags & ASSOC_PARTIAL) ? "p" : "", a->IsRunning() ? "" : " stopped"),
					sizeof(buf));
		n = CoopAppended(n,
			snprintf(buf + n, sizeof(buf) - n, " [veh anim clip '%s', sit_p clip '%s']",
				ped->m_pVehicleAnim ? ped->m_pVehicleAnim->hierarchy->name : "-",
				CAnimManager::GetAnimAssociation(COOP_ANIMGRP_STD, COOP_ANIM_CAR_SIT_P)->hierarchy->name),
			sizeof(buf));
		buf[n] = 0;
		printf("[COOP] my car seat %d: mirror ped %d sits %.2f right %.2f forward %.2f up of the car's middle, state %d, host state %d, moving list %d, static %d, in world %d, collision %d, changed seat %d, slot %d, drawn at %.1f %.1f %.1f (entity at %.1f %.1f %.1f), drawn with%s (sit %d, sit_p %d, veh anim %d)\n",
			seat, mp->id, d.x, d.y, d.z, ped->m_nPedState, state, ped->m_movingListNode != nil, (int)ped->bIsStatic,
			ped->m_entryInfoList.first != nil, (int)ped->bUsesCollision, (int)ped->bChangedSeat,
			m->veh->pDriver == ped ? 0 : m->veh->pPassengers[0] == ped ? 1 : m->veh->pPassengers[1] == ped ? 2
				: m->veh->pPassengers[2] == ped ? 3 : -1,
			RwFrameGetLTM(RpClumpGetFrame(ped->GetClump()))->pos.x, RwFrameGetLTM(RpClumpGetFrame(ped->GetClump()))->pos.y,
			RwFrameGetLTM(RpClumpGetFrame(ped->GetClump()))->pos.z, ped->GetPosition().x, ped->GetPosition().y,
			ped->GetPosition().z, n ? buf : " nothing", (int)COOP_ANIM_CAR_SIT, (int)COOP_ANIM_CAR_SIT_P,
			ped->m_pVehicleAnim ? (int)ped->m_pVehicleAnim->animId : -1);
	}
}

// guest: a mirror ped the host seats where this game already has it: kept seated (re-seated when the engine dropped its sitting state),
// its exit started when the host's ped gets out (mine: the car I sit in)
static void
KeepSeated(MirrorVeh *m, MirrorPed *mp, int seat, uint8 state, bool mine, uint32 now)
{
	CPed *ped = mp->ped;
	m->occ[seat] = ped;
	if(mp->entering && ped->m_nPedState == COOP_PED_DRIVING) mp->entering = false;	// sat down by its own engine's sequence
	if(!mp->exiting && !mp->entering) DropDoorAnims(ped);
	// a passenger of my car, every second: where it sits and what it is drawn with
	if(mine && ped->m_rwObject) LogMyCarSeat(m, mp, seat, state, now);
	if((ped->m_nPedState != COOP_PED_DRIVING || !ped->m_pVehicleAnim) && !EngineDriven(ped) && !mp->exiting && !mp->entering
		&& (!mp->reseat || (int32)(now - mp->reseat) > 500)){
		// the engine dropped the sitting state (the passenger stands inside the car in his idle pose): seat him again properly
		mp->reseat = now;
		SeatRemove(m->veh, ped);
		MovePed(ped, m->veh->GetPosition());
		WarpSeat(ped, m->veh, seat);
		m->veh->SetStatus(STATUS_ABANDONED);
		if(mine || coopAudit) printf("[COOP] re-seated mirror ped %d in %d (seat %d)\n", mp->id, m->id, seat);
	}
	// the host's ped is getting out: the engine's exit sequence here
	if(state == COOP_PED_EXIT_CAR || state == COOP_PED_DRAG_FROM_CAR) StartExit(mp, m->veh, state);
}

// guest: whoever else this game has in a seat the host gives a mirror ped is put out beside the car; false: the seat is the player's, the
// avatar's or an owned ped's here, left as it is
static bool
EvictSeatOccupant(MirrorVeh *m, CPed *taken)
{
	if(taken == FindPlayerPed() || taken == proxy) return false;
	MirrorPed *tm = FindMirrorPed(taken);
	if(tm && tm->owned) return false;	// my own engine's
	SeatRemove(m->veh, taken);
	EjectPedBesideCar(m->veh, taken);
	for(int k = 0; k < COOP_VEH_SEATS; k++) if(m->occ[k] == taken) m->occ[k] = nil;
	return true;
}

// a seat of a mirrored car as the host describes it
void
SyncOccupant(MirrorVeh *m, int seat, int model, int32 hostId, uint8 state, const int32 *occIds, uint32 now)
{
	// the remote avatar sits, or is walking in, there itself: that is the host player's own seat (model 0) and nobody else's. Returning
	// for the whole car would leave a ped already inside standing where it stopped when the host's avatar walks to the car. The host in a
	// car is always its avatar (GuestPuppetSeat), never a copy from the seat list
	if(proxy && model == COOP_MODEL_PLAYER) return;
	// the guest just pulled the host out of here: not put back while the host's side catches up
	if(model == COOP_MODEL_PLAYER && guest.jackedVeh == m->id) return;
	bool mine = m->veh == FindPlayerVehicle();	// the car I sit in: every seat change is logged
	if(hostId < 0){
		ReleaseSeat(m, seat, occIds, mine, now);
		return;
	}
	MirrorPed *mp = MirrorPedFor(hostId, model, m->veh->GetPosition());
	if(!mp) return;
	mp->seen = now;
	CPed *ped = mp->ped;
	// a ped I simulate (an owned cop) in a car I do not own: its seat is its own engine's, told to the host the other way. The host's list,
	// a round trip old, still has it seated after it got out here: warped back in, it would get out again, round trip after round trip,
	// and the host would show it outside and inside the same car
	if(mp->owned){
		if(!ped->bInVehicle && coopAudit)
			printf("[COOP] owned ped %d: the host's seat list (car %d seat %d) is not applied to it\n", mp->id, m->id, seat);
		return;
	}
	// a copy fading out on foot (its ped had left the ped list's range) and seated now: only the ped list set the flag back, which carries no
	// seated ped, so a bike's rider stayed invisible (a car's people take the car's alpha each frame)
	ped->bFadeOut = m->veh->bFadeOut;
	if(ped->bInVehicle && ped->m_pMyVehicle == m->veh){
		KeepSeated(m, mp, seat, state, mine, now);
		return;
	}
	// a puppet entry (the ped handler): the host's ped sat down at the end of its get-in anim; this copy plays the same anim a one-way trip
	// behind: seated when it ends (1.5 s at most)
	if(mp->entering){
		if(!mp->seatSince) mp->seatSince = now;
		if((int32)(now - mp->seatSince) < 1500 && ped->m_rwObject)
			for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
				if(IsDoorAnim(a->animId) && a->blendDelta >= 0.0f && a->IsRunning() && a->currentTime < a->hierarchy->totalLength - 0.05f)
					return;
	}
	// got out here (the guest jacked it, JackMirrorDriver): the host's list, a round trip old, still seats it
	if(mp->exiting && (mp->stageStart && (int32)(now - mp->stageStart) < COOP_EXIT_BUDGET)) return;
	CPed *taken = seat == 0 ? m->veh->pDriver : m->veh->pPassengers[seat - 1];
	// WarpPedIntoCar overwrites the seat: whoever sat there stayed "in" the car with no seat, drawn there until it timed out
	if(taken && taken != ped && !EvictSeatOccupant(m, taken)) return;
	if(ped->bInVehicle && ped->m_pMyVehicle) SeatRemove(ped->m_pMyVehicle, ped);
	bool entered = mp->entering;
	mp->entering = mp->exiting = false;
	mp->seatSince = 0;
	MovePed(ped, m->veh->GetPosition());
	WarpSeat(ped, m->veh, seat);
	DropDoorAnims(ped);
	m->veh->SetStatus(STATUS_ABANDONED);	// WarpPedIntoCar turns on AI physics; the mirror is moved from the network
	m->occ[seat] = ped;
	printf("[COOP] mirror ped %d model %d seated in car %d seat %d %s (host state %d)%s at wall %u\n",
		mp->id, model, m->id, seat, entered ? "after its get-in anim" : "warped in: no entry seen", CoopLogState(state),
		mine ? ", my car" : "", now);
}

void
DeleteMirrorVeh(MirrorVeh *m)
{
	if(m->veh == SafeVehAt(predVehRef)) predVehRef = -1;
	// my ended RC car (a mirror the host made for me): the engine's ending still reads it and removes it itself (VC); deleted under it,
	// the ending read the nil car and crashed (a new RC made on the old one's spot swept it as a duplicate)
	if(CoopRcEndHolds(m->veh)){
		printf("[COOP] mirror car %d is my ended RC car: left to the engine to remove\n", m->id);	// always on
		for(int i = 0; i < COOP_VEH_SEATS; i++) m->occ[i] = nil;
		m->veh = nil;
		return;
	}
	// always on
	{
		float d = (m->veh->GetPosition() - FindPlayerCoors()).Magnitude();
		if(d < 60.0f)
			printf("[COOP] mirror car %d (%s) deleted %.0f m from me, last listed %d ms ago%s\n",
				m->id,
				CModelInfo::GetModelInfo(m->veh->GetModelIndex())->GetModelName(),
				d,
				m->seen ? (int32)(NowMs() - m->seen) : -1,
				FindPlayerVehicle() == m->veh ? ", I sit in it" : "");
	}
	// always on
	if(CoopHeliModel(m->model))
		printf("[COOP] mirror police heli %d removed at %.0f %.0f %.0f, last listed %d ms ago\n",
			m->id, m->veh->GetPosition().x, m->veh->GetPosition().y, m->veh->GetPosition().z, m->seen ? (int32)(NowMs() - m->seen) : -1);
	// the engine destroys whoever still sits in a deleted car, so take everyone out first (also peds the engine seated itself)
	CPed *self = FindPlayerPed();
	if(m->veh->pDriver) SeatRemove(m->veh, m->veh->pDriver);
	for(int i = 0; i < (int)ARRAY_SIZE(m->veh->pPassengers); i++)
		if(m->veh->pPassengers[i]) SeatRemove(m->veh, m->veh->pPassengers[i]);
	// the player's own seat went with the car: on its feet
	if(self && !self->bInVehicle
		&& (self->m_nPedState == COOP_PED_DRIVING || self->m_nPedState == COOP_PED_DRAG_FROM_CAR
			|| self->m_nPedState == COOP_PED_EXIT_CAR)){
		self->RemoveInCarAnims();	// (left as the seat had it, with no collision, it sat in the air and fell through the ground)
		// the seat anim too: a bike's ride anim is not a driving anim (VC's BIKEs_Ride has no ASSOC_DRIVING), and left on the
		// clump it outlived its anim block, unloaded with the bike's model after a host's load: the next anim update crashed
		if(self->m_pVehicleAnim) self->m_pVehicleAnim->blendDelta = -1000.0f;
		self->m_pVehicleAnim = nil;
		CAnimManager::BlendAnimation(self->GetClump(), self->m_animGroup, COOP_ANIM_IDLE, 100.0f);
		self->bUsesCollision = true;
		self->SetPedState(COOP_PED_IDLE);
		printf("[COOP] the car I sat in is gone from the host: out on foot\n");
	}
	for(int i = 0; i < COOP_VEH_SEATS; i++) m->occ[i] = nil;	// the peds themselves live in mirrorPeds and expire there
	DeleteVehicle(m->veh);
	m->veh = nil;
}
// ReadPuppetState: the car this player sits in and since when, for the get-in's door
static uint32 seatedAt;
static CVehicle *seatedIn;

void
ReadPuppetState(CoopPacket &p)
{
	CPed *me = FindPlayerPed();
	p.seatIdx = -1;
	p.doorIdx = -1;
	p.doorRatio = 0;
	p.seatVeh = -1;
	p.doorVeh = -1;
	p.pedState = 0;
	p.dragVeh = -1;
	p.dragDoor = 0;
	// pulled out or made to step out (a steal through the passenger door): not the other player's own exit
	if(proxy && proxy->m_pMyVehicle
		&& (proxy->m_nPedState == COOP_PED_DRAG_FROM_CAR
			|| (proxy->m_nPedState == COOP_PED_EXIT_CAR && haveRemote && !remote.exiting && remote.seatVeh >= 0
				&& remote.pedState != COOP_PED_EXIT_CAR))){
		p.dragVeh = HandleOfVehicle(proxy->m_pMyVehicle);
		p.dragDoor = proxy->m_vehDoor | (proxy->m_nPedState == COOP_PED_EXIT_CAR ? DRAG_STEP_OUT : 0);
	}
	// the guest jacks a host ped: its engine pulls the copy out, the host pulls its own out at the same moment (it was put out only when
	// the guest sat: still in the seat on the host's screen through the whole jack, then beside the car)
	if(!isHost && me && p.dragVeh < 0 && (me->m_nPedState == COOP_PED_CARJACK || me->EnteringCar())){
		CVehicle *jv = me->m_pMyVehicle ? me->m_pMyVehicle : me->m_carInObjective;
		for(int s = 0; jv && s <= (int)ARRAY_SIZE(jv->pPassengers); s++){
			CPed *o = s == 0 ? jv->pDriver : jv->pPassengers[s - 1];
			if(o && o != proxy && CCoop::IsMirrorPed(o)
				&& (o->m_nPedState == COOP_PED_DRAG_FROM_CAR || o->m_nPedState == COOP_PED_EXIT_CAR)){
				p.dragVeh = HandleOfVehicle(jv);
				p.dragDoor = o->m_vehDoor | (o->m_nPedState == COOP_PED_EXIT_CAR ? DRAG_STEP_OUT : 0) | DRAG_HOST_PED | CoopDragSeatBits(s)
					| (o->bWillBeQuickJacked ? DRAG_QUICK : 0);
				break;
			}
		}
	}
	p.pedPos[0] = p.x;
	p.pedPos[1] = p.y;
	p.pedPos[2] = p.z;
	p.pedHeading = p.heading;
	if(!me) return;
	PackVec(p.pedPos, me->GetPosition());
	p.pedHeading = me->m_fRotationCur;
	p.pedState = me->m_nPedState;
	CVehicle *sv = me->bInVehicle ? me->m_pMyVehicle : nil;
	if(sv){
		p.seatVeh = HandleOfVehicle(sv);
		p.seatIdx = 0;
		if(sv->pDriver != me) p.seatIdx = PassengerSlotOf(sv, me, (int)ARRAY_SIZE(sv->pPassengers)) + 1;
	}
	// Seated, the door goes out only while it is part of getting in or out: the door closing after the get-in (3 s) and the exit.
	// Sent all the time it was a fight: a passenger whose m_vehDoor names another seat's door (the driver's: it got in through it,
	// was moved over) sent that door as its own, each side put the other's reading of it on its copy, a frame late each way, and a door
	// swinging with the car banged open and shut for good
	if(sv != seatedIn){
		seatedIn = sv;
		seatedAt = NowMs();
	}
	bool seatDoor = sv && ((int32)(NowMs() - seatedAt) < 3000 || me->m_nPedState == COOP_PED_EXIT_CAR);
	CVehicle *dv = sv ? (seatDoor ? sv : nil) : (me->m_nPedState == COOP_PED_SEEK_CAR || me->EnteringCar()
		|| me->m_nPedState == COOP_PED_CARJACK) ? me->m_carInObjective : nil;
	if(dv && dv->m_vehType == VEHICLE_TYPE_CAR){
		for(int i = 0; i < COOP_CAR_DOORS; i++) if(doorMap[i].comp == me->m_vehDoor) p.doorIdx = i;
		if(p.doorIdx >= 0){
			uint8 d[COOP_CAR_DOORS];
			ReadDoors(dv, d);
			p.doorVeh = HandleOfVehicle(dv);
			p.doorRatio = d[p.doorIdx];
		}
	}
}

// Car mirrors are kinematic: placed by the list and the glide, then the world step's physics put back (suspension against a car held in place
// would bob it up and down, and float it up when the updates stop). Not a car the guest's own car hit (its
// physics decides that crash, localUntil), the car the host drives (PlaceHostCar after the step) or a boat (it rides the waves)
bool
KinematicMirror(const MirrorVeh *m)
{
	return m->veh && (m->veh->IsCar() || m->veh->IsBike()) && !Predicting(m->veh) && !m->localUntil && !m->hostDrives && !m->owned
		&& !noKinematic;
}

void
KineSave(void)
{
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		m->kineSet = KinematicMirror(m);
		if(!m->kineSet) continue;
		CMatrix &mm = m->veh->GetMatrix();
		CVector r = mm.GetRight(), f = mm.GetForward(), u = mm.GetUp(), p = mm.GetPosition();
		float k[12] = { r.x, r.y, r.z, f.x, f.y, f.z, u.x, u.y, u.z, p.x, p.y, p.z };
		memcpy(m->kine, k, sizeof(k));
	}
}

void
KineRestore(void)
{
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		// the engine leaves a boat's drawn frame behind when the boat is far from the player (a scene's camera can be near it all the same):
		// only its rider would be drawn where the copy is
		if(m->veh && m->veh->IsBoat() && m->veh->m_rwObject && !Predicting(m->veh)){
			m->veh->GetMatrix().UpdateRW();
			m->veh->UpdateRwFrame();
		}
		if(!m->kineSet || !KinematicMirror(m)) continue;
		m->kineSet = false;
		CVehicle *v = m->veh;
		CWorld::Remove(v);
		CMatrix &mm = v->GetMatrix();
		SetMatrix9(mm, m->kine);
		mm.GetPosition() = CVector(m->kine[9], m->kine[10], m->kine[11]);
		v->m_vecMoveSpeed = m->speed;
		mm.UpdateRW();
		v->UpdateRwFrame();
		CWorld::Add(v);
		CPed *seated[COOP_VEH_SEATS];
		SeatedPeds(v, seated, Min(v->m_nNumMaxPassengers, (int)ARRAY_SIZE(v->pPassengers)));
		// not one getting out: bInVehicle until its anim ends, and re-seated every frame its exit would play at the seat and end there
		for(int k = 0; k < COOP_VEH_SEATS; k++)
			if(seated[k] && seated[k]->bInVehicle && seated[k]->m_pMyVehicle == v && seated[k]->m_nPedState != COOP_PED_EXIT_CAR
				&& seated[k]->m_nPedState != COOP_PED_DRAG_FROM_CAR){
				RefitSeated(seated[k]);
			}
	}
}

// One owner for a crash: a host car the guest's own car hit runs on the guest's physics for 1.5 s (localUntil), and the guest sends that state
// so the host places its car from it meanwhile. Each game working the crash out on its own would give two results (the guest's copy of the car hit
// going off at 6 m/s while the host's flew at 16 m/s), the copy gliding across to the host's after the 1.5 s
void
FillPushed(CoopPacket &p)
{
	memset(p.pushed, 0, sizeof(p.pushed));
	if(isHost || !guest.guestActive) return;
	int n = 0;
	for(int i = 0; i < COOP_MIRROR_VEHS && n < COOP_MAX_PUSHED; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		if(!m->veh || !m->localUntil || Predicting(m->veh)) continue;
		CoopPushed &e = p.pushed[n++];
		CMatrix &mm = m->veh->GetMatrix();
		e.id1 = m->id + 1;
		CVector r = mm.GetRight(), f = mm.GetForward(), u = mm.GetUp(), pos = mm.GetPosition();
		float mat[9] = { r.x, r.y, r.z, f.x, f.y, f.z, u.x, u.y, u.z };
		memcpy(e.mat, mat, sizeof(mat));
		PackVec(e.pos, pos);
		PackVec(e.sp, m->veh->m_vecMoveSpeed);
		PackVec(e.tn, m->veh->m_vecTurnSpeed);
	}
}

void
ApplyPushed(void)
{
	if(!isHost || !haveRemote || coopState != COOP_LINKED) return;
	static int32 said[COOP_MAX_PUSHED];
	for(int k = 0; k < COOP_MAX_PUSHED; k++){
		const CoopPushed &e = remote.pushed[k];
		if(!e.id1){
			said[k] = 0;
			continue;
		}
		CVehicle *v = SafeVehAt(e.id1 - 1);
		CPed *hp = CCoop::RealHostPed();
		// never the host's own car or the guest's, nor a cop chasing the guest, nor a car the guest owns (ApplyOwned) (its contact is this
		// side's physics: placed from the past it warped back). A wreck is placed like any other car: if skipped, the guest's push of it never
		// reaches the host, and 1.5 s after the touch the copy glides back to the host's pose, through the guest's car
		if(!v || CCoop::IsGuestCar(v) || (hp && hp->bInVehicle && hp->m_pMyVehicle == v) || CCoop::ChasingCar(v) || FindOwnedVeh(v)
			|| TakenBackByHost(e.id1 - 1))
			continue;
		CMatrix shown;
		CVector sp, tn;
		// at the moment the guest's car is shown (it hit this car there); not yet pushed at that moment: the host's physics has it
		if(!CarShown(e.id1, shown, sp, tn)) continue;
		// as a crash does (ProcessCollisionSectorList): traffic on rails: the path follower would put it back on its road every frame (the rammed
		// car teleporting between there and the guest's crash); a crash here switches it, and the copy of the guest's car no longer crashes
		// here
		if(v->GetStatus() == STATUS_SIMPLE){
			v->SetStatus(STATUS_PHYSICS);
			CCarCtrl::SwitchVehicleToRealPhysics(v);
		}
		CWorld::Remove(v);
		CMatrix &mm = v->GetMatrix();
		// placed last frame from the guest and moved since by something here: counted per car, said once a second (always on; log only, an
		// entry older than 100 ms is never compared)
		{
			static int32 lastId[8];
			static CVector lastAt[8];
			static uint32 lastMs[8];
			static int lastNext, offCount;
			static float offMax;
			static int32 offId;
			static uint32 offSaid;
			int c = 0;
			while(c < (int)ARRAY_SIZE(lastId) && lastId[c] != e.id1) c++;
			if(c == (int)ARRAY_SIZE(lastId)){
				c = lastNext;
				lastNext = (lastNext + 1) % (int)ARRAY_SIZE(lastId);
				lastId[c] = e.id1;
				lastMs[c] = 0;
			}
			float off = (mm.GetPosition() - lastAt[c]).Magnitude();
			if(lastMs[c] && (int32)(NowMs() - lastMs[c]) < 100 && off > 1.5f){
				offCount++;
				if(off > offMax){
					offMax = off;
					offId = e.id1 - 1;
				}
			}
			lastAt[c] = shown.GetPosition();
			lastMs[c] = NowMs();
			if(offCount && CoopEvery(offSaid, 1000)){
				printf("[COOP] pushed car %d was %.1f m from the guest's (%d placings off in the last second)\n", offId, offMax, offCount);
				offCount = 0;
				offMax = 0.0f;
			}
		}
		mm.GetRight() = shown.GetRight();
		mm.GetForward() = shown.GetForward();
		mm.GetUp() = shown.GetUp();
		mm.GetPosition() = shown.GetPosition();
		v->m_vecMoveSpeed = sp;
		v->m_vecTurnSpeed = tn;
		mm.UpdateRW();
		v->UpdateRwFrame();
		CWorld::Add(v);
		if(said[k] != e.id1 && coopAudit)
			printf("[COOP] car %d pushed by the guest's car: placed from the guest's physics (status %d)\n", e.id1 - 1, v->GetStatus());
		said[k] = e.id1;
	}
}

void
CCoop::OwnedPedEvades(CPed *p, CPhysical *from, const char *how)
{
	CVehicle *predVeh = SafeVehAt(predVehRef);
	if(isHost || !p) return;
	MirrorPed *m = FindMirrorPed(p);
	if(!m || !m->owned) return;
	float d = from ? (from->GetPosition() - p->GetPosition()).Magnitude() : -1.0f;
	// always on
	printf("[COOP] owned ped %d: evasive %s at %.1f m from %s\n",
		m->id, how, d, from && from == predVeh ? "my car" : from ? "something" : "nothing");
}

void
CCoop::OwnedPedRunOver(CPed *p, CVehicle *car, float impulse)
{
	CVehicle *predVeh = SafeVehAt(predVehRef);
	if(isHost || !p) return;
	MirrorPed *m = FindMirrorPed(p);
	if(!m || !m->owned) return;
	// its death goes to the host as a run-over by the guest's car (SendOwned: the crime is a hit-and-run, as KillPedWithCar's)
	if(car == predVeh) m->ranOverAt = NowMs();
	m->killer = car == predVeh ? 1 : 2;
	// always on
	printf("[COOP] my car ran over owned ped %d (impulse %.0f, %s)\n", m->id, impulse, car == predVeh ? "my car" : "another car");
}

void
CCoop::MirrorPedDiesHere(CPed *p)
{
	CVehicle *predVeh = SafeVehAt(predVehRef);
	MirrorPed *m = FindMirrorPed(p);
	// always on
	printf("[COOP] mirror ped %d (%s) ran out of health here (%.1f, state %d, last damage weapon %d by %s): the host's is alive, health given back\n",
		m ? m->id : -1, CModelInfo::GetModelInfo(p->GetModelIndex())->GetModelName(), p->m_fHealth, p->m_nPedState, p->m_lastWepDam,
		p->m_pDamageEntity ? (p->m_pDamageEntity == FindPlayerPed() ? "me" : p->m_pDamageEntity == predVeh ? "my car"
			: p->m_pDamageEntity->IsVehicle() ? "a car" : p->m_pDamageEntity->IsPed() ? "a ped" : "something")
			: "nothing");
}

// guest: a host fire truck spraying: its cannon here too, from the mirrored angles (the engine only sprays for the local player's truck or
// an AI one)
static void
SprayMirrorCannons(void)
{
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		// my own car too when the host works its cannon (the guest drove, the host sprayed: no water here)
		if(!m->veh || !m->cannon || !m->veh->IsCar() || (m->veh == FindPlayerVehicle() && m->guestGunner)) continue;
		CAutomobile *a = (CAutomobile*)m->veh;
#ifdef COOP_GAME_SPRAYS
		GameSprayCannon(a);	// the game's own muzzle and aim
#else
		CVector cannonPos = a->GetMatrix() * CVector(0.0f, 1.5f, 1.9f);
		CVector cannonDir(Sin(a->m_fCarGunLR) * Cos(a->m_fCarGunUD), Cos(a->m_fCarGunLR) * Cos(a->m_fCarGunUD), Sin(a->m_fCarGunUD));
		cannonDir = Multiply3x3(a->GetMatrix(), cannonDir);
		CWaterCannons::UpdateOne(CannonIdOf(a), &cannonPos, &cannonDir);
#endif
		if(m->veh == FindPlayerVehicle()){
			static uint32 lastSaid;
			if(CoopEvery(lastSaid, 2000)){
				printf("[COOP] my car's cannon sprays: the host works it\n");
			}
		}
	}
}

// guest, every 5 s: how the mirrors near this guest come and go (always on)
static void
SayMirrorPedCounts(void)
{
	static uint32 lastSaid;
	if(CoopEvery(lastSaid, 5000)){
		int shown = 0, near = 0;
		for(int i = 0; i < COOP_MIRROR_PEDS; i++) if(guest.mirrorPeds[i].ped){
			shown++;
			if(FindPlayerPed()
				&& (guest.mirrorPeds[i].ped->GetPosition() - FindPlayerPed()->GetPosition()).MagnitudeSqr() < 70.0f*70.0f)
				near++;
		}
		if(shown || mpCreated || mpExpired || mpSwept)
			printf("[COOP] mirror peds: %d shown (%d within 70 m); in 5 s created %d, expired %d, swept as duplicates %d\n",
				shown, near, mpCreated, mpExpired, mpSwept);
		mpCreated = mpExpired = mpSwept = 0;
	}
}

// the longest a gone mirror's fade may take: the engine's takes 1.3 s at 25 fps (cut at one second it went at alpha 55, in plain view)
#define COOP_MIRROR_FADE_MS 1700

// guest: the ped sits in a mirror car that is gone from the host's list too and is about to fade out: it goes with the car
static bool
FadesWithCar(CPed *p, uint32 now)
{
	CVehicle *v = p->bInVehicle ? p->m_pMyVehicle : nil;
	MirrorVeh *m = v && v->IsCar() ? FindMirrorVeh(v) : nil;
	return m && !m->owned && m->seen && (int32)(now - m->seen) > COOP_NPC_TIMEOUT_MS / 2;
}

// guest: mirror peds gone from the host's list (removed or out of range) fade out first, then go; an owned one stays
static void
ExpireMirrorPeds(uint32 now)
{
	for(int i = 0; i < COOP_MIRROR_PEDS; i++)
		// an owned one is mine until I give it back (the host lists it as long as it exists; seated on the host it is not listed at all)
		if(guest.mirrorPeds[i].ped && !guest.mirrorPeds[i].owned
			&& (!guest.mirrorPeds[i].seen || (int32)(now - guest.mirrorPeds[i].seen) > COOP_NPC_TIMEOUT_MS)){
			CPed *p = guest.mirrorPeds[i].ped;
			if((!p->bInVehicle || FadesWithCar(p, now)) && p->m_rwObject && CVisibilityPlugins::GetClumpAlpha(p->GetClump()) > 0
				&& (guest.mirrorPeds[i].seen && (int32)(now - guest.mirrorPeds[i].seen) < COOP_NPC_TIMEOUT_MS + COOP_MIRROR_FADE_MS)){
				p->bFadeOut = true;
				continue;
			}
			if(p->bInVehicle && p->m_pMyVehicle) SeatRemove(p->m_pMyVehicle, p);	// before the test line reads where it stands
			// test only: a ped the host stopped listing, gone in view
			if(vanishLog && FindPlayerPed() && p->GetIsOnScreen() && p->m_rwObject
				&& CVisibilityPlugins::GetClumpAlpha(p->GetClump()) > 0){
				float d = (p->GetPosition() - FindPlayerPed()->GetPosition()).Magnitude();
				if(d < 70.0f) printf("[COOP] test: mirror ped %d vanished in view, %.0f m away, alpha %d\n", guest.mirrorPeds[i].id, d,
					CVisibilityPlugins::GetClumpAlpha(p->GetClump()));
			}
			mpExpired++;
			ReleaseMirrorPed(&guest.mirrorPeds[i]);
		}
}

// guest: mirror cars gone from the host's list fade out first (their seated peds with them), then go; an owned one stays
static void
ExpireMirrorVehs(uint32 now)
{
	for(int i = 0; i < COOP_MIRROR_VEHS; i++)
		if(guest.mirrorVehs[i].veh && !guest.mirrorVehs[i].owned
			&& (!guest.mirrorVehs[i].seen || (int32)(now - guest.mirrorVehs[i].seen) > COOP_NPC_TIMEOUT_MS)){
			CVehicle *v = guest.mirrorVehs[i].veh;
			if(v->IsCar() && v != FindPlayerVehicle() && v->m_rwObject && CVisibilityPlugins::GetClumpAlpha(v->GetClump()) > 0
				&& (guest.mirrorVehs[i].seen && (int32)(now - guest.mirrorVehs[i].seen) < COOP_NPC_TIMEOUT_MS + COOP_MIRROR_FADE_MS)){
				v->bFadeOut = true;
				for(int k = 0; k < COOP_VEH_SEATS; k++) if(guest.mirrorVehs[i].occ[k]) guest.mirrorVehs[i].occ[k]->bFadeOut = true;
				continue;
			}
			// test only
			if(vanishLog && FindPlayerPed() && guest.mirrorVehs[i].veh->GetIsOnScreen()
				&& guest.mirrorVehs[i].veh != FindPlayerVehicle() && v->m_rwObject && CVisibilityPlugins::GetClumpAlpha(v->GetClump()) > 0){
				float d = (guest.mirrorVehs[i].veh->GetPosition() - FindPlayerPed()->GetPosition()).Magnitude();
				if(d < 70.0f) printf("[COOP] test: mirror car %d vanished in view, %.0f m away, alpha %d\n", guest.mirrorVehs[i].id, d,
					CVisibilityPlugins::GetClumpAlpha(v->GetClump()));
			}
			DeleteMirrorVeh(&guest.mirrorVehs[i]);
		}
}

void
ExpireMirrors(void)
{
	LoopSoundAudit();
	SprayMirrorCannons();
	SayMirrorPedCounts();	// every 5 s: how the mirrors near this guest come and go (always on)
	uint32 now = NowMs();
	if(ListsStalled(now, COOP_NPC_TIMEOUT_MS)) return;
	// gone from the host's list (removed or out of range): fade out first instead of vanishing
	ExpireMirrorPeds(now);
	ExpireMirrorVehs(now);
}

void
ClearMirrors(void)
{
	ClearGuestBlips();
	ClearBreakables();
	ClearWorldObjects();
	for(int i = 0; i < COOP_MIRROR_PEDS; i++)
		if(guest.mirrorPeds[i].ped) ReleaseMirrorPed(&guest.mirrorPeds[i]);
	for(int i = 0; i < COOP_MIRROR_VEHS; i++)
		if(guest.mirrorVehs[i].veh) DeleteMirrorVeh(&guest.mirrorVehs[i]);
}


// guest: momentary duplicates: a host handle that changed (slot reused, ped warped/respawned) leaves the old mirror standing for
// the timeout next to the new one. Two mirrors of the same model on the same spot are one person: keep the one seen last; a mirror
// wearing the avatar's model while the host walks, and not in the host's last list, is removed
static void
SweepDuplicatePeds(void)
{
	for(int i = 0; i < COOP_MIRROR_PEDS; i++){
		CPed *a = guest.mirrorPeds[i].ped;
		if(!a) continue;
		// the host is walking around as the avatar: a copy of it still in the avatar's model is stale. The host's list never carries a
		// ped in those models (WireModelOf), but one it carries now is not fought: removed here, it came back on the next list (flicker)
		if(proxy && IsAvatarModel(a->GetModelIndex()) && !a->bInVehicle
			&& !(guest.mirrorPeds[i].seen && (int32)(NowMs() - guest.mirrorPeds[i].seen) < 600)){
			if(coopAudit) printf("[COOP] mirror ped %d wears the avatar's model while the host walks: removed\n", guest.mirrorPeds[i].id);
			ReleaseMirrorPed(&guest.mirrorPeds[i]);	// not seated: the seat step is none
			continue;
		}
		for(int j = i + 1; j < COOP_MIRROR_PEDS; j++){
			CPed *b = guest.mirrorPeds[j].ped;
			// seated peds share the car's position: not duplicates; an owned one is never a stale handle
			if(!b || b->GetModelIndex() != a->GetModelIndex() || a->bInVehicle || b->bInVehicle || guest.mirrorPeds[i].owned
				|| guest.mirrorPeds[j].owned)
				continue;
			if((a->GetPosition() - b->GetPosition()).MagnitudeSqr() > 0.6f*0.6f) continue;
			int old = (int32)(guest.mirrorPeds[i].seen - guest.mirrorPeds[j].seen) < 0 ? i : j;
			// both still in the host's list: two people standing together, not a stale handle (sweeping one would make it come and go)
			if((guest.mirrorPeds[old].seen && (int32)(NowMs() - guest.mirrorPeds[old].seen) < 600)) continue;
			mpSwept++;
			ReleaseMirrorPed(&guest.mirrorPeds[old]);
			if(coopAudit) printf("[COOP] duplicate mirror ped removed (%d)\n", guest.mirrorPeds[old].id);
			if(old == i) break;
		}
	}
}

// guest: the mirror cars: their seated peds fade with them, a copy near this player that stops being drawn is logged, and two of the
// same model on the same spot, one of them no longer listed by the host, are one car (the one seen last stays)
static void
MaintainMirrorCars(void)
{
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *a = &guest.mirrorVehs[i];
		if(!a->veh) continue;
		if(a->veh->IsCar() && a->veh->m_rwObject){	// seated peds run no ProcessControl of their own: they fade with the car
			int alpha = CVisibilityPlugins::GetClumpAlpha(a->veh->GetClump());
			CPed *seat[COOP_VEH_SEATS];
			SeatedPeds(a->veh, seat, (int)ARRAY_SIZE(a->veh->pPassengers));
			for(int k = 0; k < COOP_VEH_SEATS; k++)
				if(seat[k] && seat[k] != FindPlayerPed() && seat[k]->m_rwObject)
					CVisibilityPlugins::SetClumpAlpha(seat[k]->GetClump(), alpha);
		}
		// always on: a copy near this player that stops being drawn
		{
			float d = (a->veh->GetPosition() - FindPlayerCoors()).Magnitude();
			int alpha = a->veh->IsCar() && a->veh->m_rwObject ? CVisibilityPlugins::GetClumpAlpha(a->veh->GetClump()) : 255;
			uint8 low = (alpha < 200 || !a->veh->bIsVisible ? 1 : 0) | (!a->veh->m_rwObject ? 2 : 0);
			if(d > 60.0f) low = 0;
			if(low != a->drawnLow){
				printf("[COOP] mirror car %d (%s) %s at %.0f m: alpha %d, visible %d, model %d, fade bit %d, status %d, mine %d\n",
					a->id, CModelInfo::GetModelInfo(a->veh->GetModelIndex())->GetModelName(), low ? "not drawn whole" : "drawn again", d,
					alpha, (int)a->veh->bIsVisible, a->veh->m_rwObject != nil, (int)a->veh->bFadeOut, a->veh->GetStatus(),
					FindPlayerVehicle() == a->veh);
				a->drawnLow = low;
			}
		}
		for(int j = i + 1; j < COOP_MIRROR_VEHS; j++){
			MirrorVeh *b = &guest.mirrorVehs[j];
			if(!b->veh || b->model != a->model || (a->veh->GetPosition() - b->veh->GetPosition()).MagnitudeSqr() > COOP_SAME_CAR_M*COOP_SAME_CAR_M) continue;
			MirrorVeh *old = (int32)(a->seen - b->seen) < 0 ? a : b;
			// two cars the host still lists (a far still one goes at 2 Hz) are two real cars side by side: the RC race's own two are one model,
			// and the guest's was deleted under it. Never the car this player drives or steers by remote
			if(Abs((int32)(a->seen - b->seen)) < 600) continue;
			if(FindPlayerVehicle() == old->veh || CWorld::Players[0].m_pRemoteVehicle == old->veh || old->owned) continue;
			printf("[COOP] duplicate mirror car removed (%d)\n", old->id);
			DeleteMirrorVeh(old);
			if(old == a) break;
		}
	}
}

// a streaming purge (cutscene loads, special characters) can free the model of a ped that still stands: give it its model back,
// or drop it if it is only a mirror (the next list from the host brings it again)
static void
RestoreModellessPeds(void)
{
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	for(int i = 0; i < pp->GetSize(); i++){
		CPed *p = pp->GetSlot(i);
		if(!p || p->m_rwObject || p == host.sensor) continue;
		int mi = p->GetModelIndex();
		bool own = p == FindPlayerPed() || p == proxy;
		if(own && mi >= 0 && CModelInfo::GetModelInfo(mi) && CModelInfo::GetModelInfo(mi)->GetRwObject()){
			p->m_modelIndex = -1;
			p->SetModelIndex(mi);
			continue;
		}
		if(own) continue;
		for(int k = 0; k < COOP_MIRROR_PEDS; k++)
			if(guest.mirrorPeds[k].ped == p){
				if(coopAudit) printf("[COOP] mirror ped %d (model %d) has no model drawn: removed\n", guest.mirrorPeds[k].id, mi);
				ReleaseMirrorPed(&guest.mirrorPeds[k]);
				break;
			}
	}
}

// guest (GuestMiscFrame): duplicate mirrors swept, mirror cars kept, peds whose model a streaming purge freed given it back or dropped
void
MaintainMirrors(void)
{
	SweepDuplicatePeds();
	MaintainMirrorCars();
	RestoreModellessPeds();
}

// guest: the mirrors my own car meets: owned from the first touch, their own physics for a moment, the dents as contact events
void
GuestCarContacts(void)
{
	CVehicle *predVeh = SafeVehAt(predVehRef);
	// a copy the guest's own car runs into is left to this game's physics for 1.5 s: put back where the host had it every frame, it would
	// never yield, the guest's car would go through it and the host's copy of the guest's car, placed inside the real one, would fling it away
	if(guest.guestActive){
		uint32 nw = NowMs();
		for(int i = 0; i < COOP_MIRROR_VEHS; i++){
			MirrorVeh *m = &guest.mirrorVehs[i];
			if(!m->veh || Predicting(m->veh) || m->hostDrives) continue;
			bool hit = predVeh && (predVeh->GetHasCollidedWith(m->veh) || m->veh->GetHasCollidedWith(predVeh));
			// about to hit it: this game's physics must own it from just before the contact, or the host's copy of my car (a frame ahead in
			// its own step) gets there first, the host's push comes back here and this copy glides off ahead of my untouched car
			if(predVeh && !hit){
				CVector d = m->veh->GetPosition() - predVeh->GetPosition();
				float dist = d.Magnitude();
				CVector rel = (predVeh->m_vecMoveSpeed - m->veh->m_vecMoveSpeed)*COOP_STEPS_PER_S;	// m/s
				float closing = dist > 0.1f ? DotProduct(rel, d/dist) : 0.0f;
				float rr = predVeh->GetBoundRadius() + m->veh->GetBoundRadius();
				// and on course to meet: the miss at the closest approach (a car passed 4 m aside is no crash)
				if(closing > 2.0f && dist < rr + closing*0.25f){
					float t = DotProduct(d, rel)/rel.MagnitudeSqr();
					if((d - rel*t).Magnitude() < rr*0.5f) hit = true;
				}
			}
			// ownership phase 4: a car mine meets is mine from the first touch (its crew too); refused (a mission car), the
			// localUntil/pushed path below carries it as before
			if(hit && !m->owned && !m->giveBackUntil && predVeh && (coopCopsOwned || !CopCarModel(m->veh->GetModelIndex()))){
				if(RequestOwnVeh(m)){
					m->autoOwned = 3;
					m->lastTouch = nw;
					for(int k = 0; k < COOP_MIRROR_PEDS; k++){
						MirrorPed *mp = &guest.mirrorPeds[k];
						if(mp->ped && mp->ped->bInVehicle && mp->ped->m_pMyVehicle == m->veh && RequestOwn(mp)) mp->autoOwned = 3;
					}
				}
			}
			if(hit && m->owned) m->lastTouch = nw;
			// last step's impact of my car on it (VehicleDamage's threshold): the host dents its car with it, at the moment its copy of my
			// car gets there (one a tenth of a second per car: a scrape is many steps)
			if((m->owned || m->localUntil) && m->veh->m_pDamageEntity == predVeh && m->veh->m_fDamageImpulse > 25.0f
				&& (!m->contactMs || (int32)(nw - m->contactMs) >= 100)){
				m->contactMs = nw;
				CoopEvent e = {};
				e.kind = EV_CONTACT;
				e.contact.target = m->id;
				e.contact.impulse = m->veh->m_fDamageImpulse;
				e.contact.piece = m->veh->m_nDamagePieceType;
				PackVec(e.contact.normal, m->veh->m_vecDamageNormal);
				QueueEvent(e);
				printf("[COOP] my car dented mirror %d: impulse %.0f, %.1f m apart, my speed %.1f m/s%s\n",
					m->id,
					m->veh->m_fDamageImpulse,
					(m->veh->GetPosition() - predVeh->GetPosition()).Magnitude(),
					predVeh->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S,
					m->owned ? " (owned)" : "");
			}
			// a car I simulate (ownership): its crash with mine is plain local physics; a cop's touch is logged (the chase's reaction time
			// on my screen)
			if(m->owned){
				static uint32 saidAt[COOP_MIRROR_VEHS];
				if(hit && m->veh->GetModelIndex() == COOP_MODEL_POLICE && (!saidAt[i] || (int32)(nw - saidAt[i]) > 2000)){
					saidAt[i] = nw;
					printf("[COOP] owned cop car %d touched my car (mine %.1f m/s, it %.1f m/s)\n",
						m->id, predVeh->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S, m->veh->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S);
				}
			}
			if(hit){
				if(!m->localUntil){
					m->contactMs = 0;
					m->veh->bAffectedByGravity = true;
					if(coopAudit) printf("[COOP] mirror %d hit by my car: its own physics here for a moment\n", m->id);
				}
				m->localUntil = nw + 1500;
			}else if(m->localUntil && (int32)(nw - m->localUntil) >= 0){
				m->localUntil = 0;
				m->veh->bAffectedByGravity = false;	// the host's again: it glides back to the host's position
			}
			// the localUntil/pushed path stays live under ownership: if the host refuses (a mission car) or the car is given back, it is carried
			// the old way from that moment, and the expiry above restores it
			if(m->owned) m->localUntil = nw + 1500;
		}
	}
}

static const float glideK = TestEnv("COOP_GLIDEK") ? atof(TestEnv("COOP_GLIDEK")) : 0.1f;	// mirror cars' glide share per frame

// guest: mirror cars between two lists: a passenger's world drawn in the past, the rest glided toward the extrapolated point
void
GlideMirrors(void)
{
	if(guest.guestActive){	// between packets keep moving at the host's speed instead of waiting for the next one
		uint32 nw = NowMs();
		bool passenger = PassengerRiding();
		for(int i = 0; i < COOP_MIRROR_VEHS; i++){
			MirrorVeh *m = &guest.mirrorVehs[i];
			// a boat at rest too: its own wave physics would sink the copy 2-10 m under the host's
			if(!m->veh || Predicting(m->veh) || m->localUntil || m->owned || (m->speed.MagnitudeSqr() < 0.0004f && !m->veh->IsBoat()))
				continue;
			if(m->hostDrives && haveRemote && remote.vehModel >= 0) continue;
			// a passenger (PassengerRiding): every car exactly where the host had it at the shown moment (the car I sit in is drawn there
			// too: PlaceHostCar)
			if(passenger && m->histN >= 2 && (m->veh->IsCar() || m->veh->IsBike())){
				uint32 show = ShownMs();
				int n = Min(m->histN, 16), ia = -1, ib = -1;
				for(int k = 0; k < n; k++){
					int idx = (m->histN - 1 - k + (int)ARRAY_SIZE(m->hist)) % (int)ARRAY_SIZE(m->hist);
					if((int32)(m->hist[idx].t - show) <= 0){
						ia = idx;
						break;
					}
					ib = idx;
				}
				if(ia < 0){
					ia = ib;
					ib = -1;
				}
				float f = ib >= 0
					&& m->hist[ib].t != m->hist[ia].t
						? Clamp((float)(int32)(show - m->hist[ia].t)/(float)(int32)(m->hist[ib].t - m->hist[ia].t),
						0.0f, 1.0f) : 0.0f;
				CMatrix sm;
				if(ib >= 0) LerpMatrix(sm, m->hist[ia].mat, m->hist[ib].mat, f);
				else SetMatrix9(sm, m->hist[ia].mat);
				CVector pa = WireVec(m->hist[ia].pos),
					pb = ib >= 0 ? WireVec(m->hist[ib].pos) : pa;
				sm.GetPosition() = pa + (pb - pa)*f;
				if(ib < 0){
					int32 over = Min(200, Max(0, (int32)(show - m->hist[ia].t)));
					sm.GetPosition() += m->speed*(over/COOP_STEP_MS);
				}
				CWorld::Remove(m->veh);
				m->veh->GetMatrix() = sm;
				m->veh->m_vecMoveSpeed = m->speed;
				CWorld::Add(m->veh);
				continue;
			}
			// the car the host drives is placed from the state packet after the step (PlaceHostCar); this glide from the older list would
			// pull it the other way every frame
			int age = (int32)(nw - m->posTime);
			if(m->posHeld || age <= 0 || age > 600) continue;
			CVector p = m->pos + m->speed*(age/COOP_STEP_MS);	// move speed is per time step, 20 ms
			CVector cur = m->veh->GetPosition();
			// no physics step moves it (KineRestore): its own way this frame first, and the target is where it is when the frame is drawn,
			// after the step
			if(KinematicMirror(m)){
				cur += m->speed*CTimer::GetTimeStep();
				p += m->speed*CTimer::GetTimeStep();
			}
			// the share of the gap closed per 60 fps frame: a tenth is the measured best (a fifth jerks the drawn path 2x the true one, half
			// follows every update's new target at once and jerks it 10x, a twentieth doubles the error)
			if(m->veh->IsBoat() && !m->hostDrives) p.z = m->pos.z;
			if((p - cur).Magnitude() < COOP_CAR_GLIDE_M) p = cur + (p - cur)*Min(1.0f, glideK*CTimer::GetTimeStep()*1.5f);
			CWorld::Remove(m->veh);
			if(m->turn.MagnitudeSqr() > 0.0f){	// orientation from the packet's, turned on by the host's turn speed over the age
				CMatrix &mm = m->veh->GetMatrix();
				SetMatrix9(mm, m->mat);
				CVector w = m->turn*(age/COOP_STEP_MS);
				TurnMatrix(mm, w);
			}
			m->veh->GetMatrix().GetPosition() = p;
			m->veh->m_vecMoveSpeed = m->speed;
			CWorld::Add(m->veh);
		}
	}
}

// guest: the car this guest drives is its own to simulate (predVeh); a car it stops driving is a plain mirror again
void
GuestOwnCar(void)
{
	if(guest.guestActive){	// the car this guest drives: simulated here (see Reconcile)
		CVehicle *predVeh = SafeVehAt(predVehRef);
		CVehicle *v = FindPlayerVehicle();
		bool want = v && (v->IsCar() || v->IsBike() || v->IsBoat()) && v->pDriver == FindPlayerPed() && FindMirrorVeh(v)
			&& v->GetStatus() != STATUS_WRECKED;
		if(predVeh && (!want || v != predVeh) && FindMirrorVeh(predVeh)){	// back to a plain mirror
			// (a wreck stays one: un-wrecked, the host's record put its health back and it burnt out and blew up again)
			if(predVeh->GetStatus() != STATUS_WRECKED) predVeh->SetStatus(STATUS_ABANDONED);
			predVeh->bAffectedByGravity = false;
			predVeh->bCanBeDamaged = false;
		}
		// its crashes are its own: a mirror is made undamageable, so the car the guest drives is made damageable again (or it never dents)
		if(want && v != predVeh){
			printf("[COOP] predicting the guest's car (it owns it: the host's copy follows this game)\n");
			v->bCanBeDamaged = true;
		}
		predVeh = want ? v : nil;
		predVehRef = predVeh ? CPools::GetVehicleRef(predVeh) : -1;
		if(predVeh){
			// owned and driven: the host's copy was placed from both and set STATUS_ABANDONED
			if(MirrorVeh *om = FindMirrorVeh(predVeh)) if(om->owned){
				GiveBackOwnVeh(om);
				om->localUntil = 0;
				printf("[COOP] owner: car %d is the one I drive now: given back (the state packet carries it)\n", om->id);
			}
			// flying an RC: the van it left must not drive from the same pad
			if(CWorld::Players[0].m_pRemoteVehicle) predVeh->SetStatus(STATUS_PLAYER_DISABLED);
			else if(!CoopTest::autoDriving) predVeh->SetStatus(STATUS_PLAYER);
			predVeh->bAffectedByGravity = true;
			PredStep();
		}
	}
}

// guest: mirrors stay STATUS_ABANDONED (the host-driven car STATUS_PLAYER): entering one made the engine switch it to player/AI control
void
MirrorStatus(void)
{
	// entering a mirror makes the engine switch it to player/AI control; the host drives it. The car the host drives runs as STATUS_PLAYER
	// (its driver is the avatar, no pad is read): the engine moves it by the host's pedals between placings, like the host's copy of the
	// guest's car
	if(guest.guestActive)
		for(int i = 0; i < COOP_MIRROR_VEHS; i++){
			MirrorVeh *mv = &guest.mirrorVehs[i];
			if(!mv->veh || Predicting(mv->veh) || mv->veh->GetStatus() == STATUS_WRECKED || mv->owned) continue;
			uint8 want = mv->hostDrives && mv->veh->pDriver ? STATUS_PLAYER : STATUS_ABANDONED;
			if(mv->veh->GetStatus() != want) mv->veh->SetStatus(want);
		}
}
