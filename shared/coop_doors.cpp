// The doors of cars: the open ratio of each door, bonnet and boot read for the wire and applied to a copy, the doors a puppet entry works
// and the stale door flags a mirror car is cleared of.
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

static const bool hostWalkLog = TestEnv("COOP_HOSTWALK") != nil;	// a mirror's door angles as the host walks in

// the doors of a mirrored car that puppet entries work right now (and for 2 s after): their angles follow the host's even on the car I use myself
static uint32
PuppetDoors(MirrorVeh *m, uint32 now)
{
	uint32 mask = 0;
	for(int k = 0; k < COOP_MIRROR_PEDS; k++){
		MirrorPed *mp = &guest.mirrorPeds[k];
		if(mp->ped && mp->enterVeh == m->id && mp->enterDoor >= 0 && mp->enterDoor < 4 && mp->doorUntil && (int32)(mp->doorUntil - now) > 0)
			mask |= 1 << mp->enterDoor;
	}
	return mask;
}


const CoopDoorMap doorMap[COOP_CAR_DOORS] = {
	{ CAR_DOOR_LF, DOOR_FRONT_LEFT }, { CAR_DOOR_RF, DOOR_FRONT_RIGHT }, { CAR_DOOR_LR, DOOR_REAR_LEFT }, { CAR_DOOR_RR, DOOR_REAR_RIGHT }
};

#ifdef COOP_TESTHOOKS
static float auditLast[2] = { -1.0f, -1.0f };	// the door's last ratio (guest, host), -1 not watched
static float auditDrawn[2];	// the door's last drawn turn (its frame's, radians)
static const char *auditWho[2] = { "", "" };	// the place of the last sample
static uint32 auditSeatedAt;	// guest: when it sat down (watched 3 s more)
// COOP_DOORAUDIT=1: the door a player works through (guest: its own ped's; host: the guest's on the host's copy), on every change, with
// the places in the co-op code sampled around it (the change happened between those two samples)
void
DoorAudit(const char *who)
{
	static const bool on = TestEnv("COOP_DOORAUDIT") != nil;
	if(!on) return;
	CVehicle *v = nil;
	int comp = -1, slot = isHost ? 1 : 0, st = -1;
	if(!isHost){
		CPed *self = FindPlayerPed();
		if(!self) return;
		st = self->m_nPedState;
		bool working = st == COOP_PED_SEEK_CAR || self->EnteringCar() || st == COOP_PED_DRAG_FROM_CAR || st == COOP_PED_EXIT_CAR;
		// seated: watched 3 s more (the door shut after sitting down)
		if(working || !self->bInVehicle) auditSeatedAt = 0;
		else if(!auditSeatedAt) auditSeatedAt = NowMs();
		if(!working && !(auditSeatedAt && (int32)(NowMs() - auditSeatedAt) < 3000)){
			auditLast[0] = -1.0f;
			return;
		}
		v = self->m_carInObjective ? self->m_carInObjective : self->m_pMyVehicle;
		comp = self->m_vehDoor;
	}else{
		if(!haveRemote || remote.doorVeh < 0 || remote.doorIdx < 0 || remote.doorIdx > 3){
			auditLast[1] = -1.0f;
			return;
		}
		v = SafeVehAt(remote.doorVeh);
		comp = doorMap[remote.doorIdx].comp;
		st = remote.pedState;
	}
	if(!v || v->m_vehType != VEHICLE_TYPE_CAR) return;
	int i = 0;
	while(i < COOP_CAR_DOORS && doorMap[i].comp != comp) i++;
	if(i == COOP_CAR_DOORS) return;
	CAutomobile *a = (CAutomobile*)v;
	float r = DoorRatio(a, doorMap[i].door);
	// what is drawn: the door frame's turn (a door turns about its z), beside the angle the engine keeps (CDoor +0xC)
	RwFrame *f = a->m_aCarNodes[comp];
	float drawn = f ? atan2f(RwFrameGetMatrix(f)->right.y, RwFrameGetMatrix(f)->right.x) : 0.0f;
	float angle = AsiAt<float>(&a->Doors[doorMap[i].door], 0xC);
	if(Abs(r - auditLast[slot]) > 0.01f || Abs(drawn - auditDrawn[slot]) > 0.02f){
		printf("[COOP] DOORAUDIT %s t=%u state %d door %d: %.2f -> %.2f angle %.2f drawn %.2f -> %.2f status %d (changed after %s, before %s) "
			"in %x out %x speed %.2f\n", isHost ? "host" : "guest", NowMs(), CoopLogState(st), i, auditLast[slot], r, angle, auditDrawn[slot],
			drawn, a->Damage.GetDoorStatus(doorMap[i].door), auditWho[slot], who, v->m_nGettingInFlags, v->m_nGettingOutFlags,
			v->m_vecMoveSpeed.Magnitude()*50.0f);
		auditLast[slot] = r;
		auditDrawn[slot] = drawn;
	}
	auditWho[slot] = who;
}
#endif

// how far a car's door, bonnet or boot stands open (0 shut, 1 wide); a part the car has lost reads shut
float
DoorRatio(CAutomobile *a, int door)
{
	return a->IsDoorMissing((eDoors)door) ? 0.0f : a->Doors[door].GetAngleOpenRatio();
}

void
ReadDoors(CVehicle *v, uint8 *out)
{
	memset(out, 0, 4);
	if(v->m_vehType != VEHICLE_TYPE_CAR) return;
	CAutomobile *a = (CAutomobile*)v;
	for(int i = 0; i < COOP_CAR_DOORS; i++)
		if(!a->IsDoorMissing((eDoors)doorMap[i].door))
			out[i] = Clamp(DoorRatio(a, doorMap[i].door), 0.0f, 1.0f)*255.0f;
}

// the door the other player works, on this game's copy of that car (its engine does not open doors for an avatar that does not enter itself)
#ifdef COOP_TESTHOOKS
uint32 testRemoteDoorSets;
#endif
void
ApplyRemoteDoor(void)
{
	if(!haveRemote || remote.doorVeh < 0 || remote.doorIdx < 0 || remote.doorIdx > 3) return;
	CVehicle *v = isHost ? SafeVehAt(remote.doorVeh) : (FindMirrorVehById(remote.doorVeh) ? FindMirrorVehById(remote.doorVeh)->veh : nil);
	if(!v || v->m_vehType != VEHICLE_TYPE_CAR) return;
	CPed *me = FindPlayerPed();
	// mine: this game's engine works it
	if(me && (me->EnteringCar() || me->m_nPedState == COOP_PED_EXIT_CAR || me->m_nPedState == COOP_PED_CARJACK)
		&& me->m_vehDoor == doorMap[remote.doorIdx].comp && (me->m_carInObjective == v || me->m_pMyVehicle == v))
		return;
	CAutomobile *a = (CAutomobile*)v;
	eDoors d = (eDoors)doorMap[remote.doorIdx].door;
	if(a->IsDoorMissing(d) || !a->m_aCarNodes[doorMap[remote.doorIdx].comp]) return;
	float want = remote.doorRatio/255.0f;
	if(Abs(want - a->Doors[d].GetAngleOpenRatio()) > COOP_PUPPET_DOOR_EPS){
		a->OpenDoor(doorMap[remote.doorIdx].comp, d, want);
#ifdef COOP_TESTHOOKS
		testRemoteDoorSets++;
#endif
	}
}

// the bonnet and boot of a car as its owner's game has them (the guest's copy of a host car, the host's of a car the guest owns)
void
ApplyLids(CVehicle *v, const NpcVeh &nv, int32 id)
{
	if(!v->IsCar() || CarHasGun(v)) return;
	CAutomobile *a = (CAutomobile*)v;
	static const struct { int comp; eDoors door; const char *name; } lids[2] = { { CAR_BONNET, DOOR_BONNET, "bonnet" },
		{ CAR_BOOT, DOOR_BOOT, "boot" } };
	for(int k = 0; k < 2; k++){
		float want = k ? COOP_BOOT_OPEN(nv) : COOP_BONNET_OPEN(nv);
		if(a->IsDoorMissing(lids[k].door) || !a->m_aCarNodes[lids[k].comp]
			|| Abs(want - a->Doors[lids[k].door].GetAngleOpenRatio()) <= COOP_LID_EPS)
			continue;
		a->OpenDoor(lids[k].comp, lids[k].door, want);
		static uint32 said;
		if(CoopEvery(said, 1000)){
			printf("[COOP] %s %d: its %s stands %.2f open as on the %s\n",
				isHost ? "owned car" : "mirror", id, lids[k].name, want, OtherName());
		}
	}
}

// guest: show the host's door positions (mask: bit i = door i of doorMap), except where this game's own player is working a door
void
ApplyDoors(CVehicle *v, const uint8 *door, uint32 mask)
{
	if(v->m_vehType != VEHICLE_TYPE_CAR || !mask) return;
	CAutomobile *a = (CAutomobile*)v;
	for(int i = 0; i < COOP_CAR_DOORS; i++){
		if(!(mask >> i & 1)) continue;
		eDoors d = (eDoors)doorMap[i].door;
		if(a->IsDoorMissing(d) || !a->m_aCarNodes[doorMap[i].comp]) continue;
		float want = door[i]/255.0f;
		if(Abs(want - a->Doors[d].GetAngleOpenRatio()) > COOP_DOOR_EPS){
			a->OpenDoor(doorMap[i].comp, d, want);
			if(hostWalkLog) printf("[COOP] mirror door %d -> %.2f\n", i, want);
		}
	}
}

// guest: door flags left by a mirrored ped warped in or taken away mid-entry/exit block that door for everyone (SetEnterCar refuses,
// ApplyDoors freezes): cleared, but for a sequence still working the door
void
ClearStaleDoorFlags(MirrorVeh *m)
{
#ifdef COOP_TESTHOOKS
	DoorAudit("stale-before");
#endif
	if(m->veh->m_nGettingInFlags || m->veh->m_nGettingOutFlags){
		bool entering = proxy && proxy->m_carInObjective == m->veh && proxy->EnteringCar(), exiting = proxy && proxy->bInVehicle
			&& proxy->m_pMyVehicle == m->veh && proxy->m_nPedState == COOP_PED_EXIT_CAR;
		for(int k = 0; k < COOP_MIRROR_PEDS; k++){
			CPed *mp = guest.mirrorPeds[k].ped;
			// (a puppet entry sets no flags)
			if(mp && mp->m_pMyVehicle == m->veh && (mp->m_nPedState == COOP_PED_EXIT_CAR || mp->m_nPedState == COOP_PED_DRAG_FROM_CAR))
				exiting = true;
		}
		CPed *self = FindPlayerPed();
		bool mine = self && (self->m_carInObjective == m->veh || self->m_pMyVehicle == m->veh);
		// the player's own door while it works it
		uint32 keepIn = self && self->m_carInObjective == m->veh && self->EnteringCar() ? GetCarDoorFlag(self->m_vehDoor) : 0;
		uint32 keepOut = self && self->m_pMyVehicle == m->veh
			&& self->m_nPedState == COOP_PED_EXIT_CAR ? GetCarDoorFlag(self->m_vehDoor) : 0;
		bool staleIn = !entering && (m->veh->m_nGettingInFlags & ~keepIn), staleOut = !exiting && (m->veh->m_nGettingOutFlags & ~keepOut);
		if(staleIn || staleOut){
			if(mine || coopAudit)
				printf("[COOP] mirror %d: stale door flags cleared (in %x out %x, kept %x/%x)\n",
					m->id, m->veh->m_nGettingInFlags, m->veh->m_nGettingOutFlags, keepIn, keepOut);
			if(staleIn) m->veh->m_nGettingInFlags &= keepIn;
			if(staleOut) m->veh->m_nGettingOutFlags &= keepOut;
			// and a door left half open by the interrupted sequence closes (neither closed nor fully open refuses an entry); not my own
			// door or one a puppet works (closed each time it went stale, it flapped under the animation still opening it)
			if(m->veh->m_vehType == VEHICLE_TYPE_CAR){
				CAutomobile *a = (CAutomobile*)m->veh;
				uint32 puppet = PuppetDoors(m, NowMs());
				for(int i = 0; i < COOP_CAR_DOORS; i++){
					eDoors d = (eDoors)doorMap[i].door;
					if(((keepIn | keepOut) & GetCarDoorFlag(doorMap[i].comp)) || (puppet & 1 << i)) continue;
					if(!a->IsDoorMissing(d) && a->m_aCarNodes[doorMap[i].comp] && !a->IsDoorReady(d) && !a->IsDoorFullyOpen(d))
						a->OpenDoor(doorMap[i].comp, d, 0.0f);
				}
			}
		}
	}
}

// guest: the host's door angles: every door of a car nobody here works; on my own car, or while a sequence here works a door, only the
// doors of puppet entries (a host ped getting into my car), never my own door
void
ApplyListDoors(MirrorVeh *m, const NpcVeh &nv, uint32 now)
{
	CPed *self = FindPlayerPed();
	bool mineInUse = FindPlayerVehicle() == m->veh || (self && self->m_carInObjective == m->veh);
	uint32 doors = (mineInUse || m->veh->m_nGettingInFlags || m->veh->m_nGettingOutFlags) ? 0 : COOP_CAR_DOOR_MASK;
	doors |= PuppetDoors(m, now);
	if(self && (self->m_carInObjective == m->veh || self->m_pMyVehicle == m->veh)
		&& (self->m_nPedState == COOP_PED_SEEK_CAR || self->EnteringCar() || self->m_nPedState == COOP_PED_EXIT_CAR))
		for(int i = 0; i < COOP_CAR_DOORS; i++) if(doorMap[i].comp == self->m_vehDoor) doors &= ~(1 << i);
	ApplyDoors(m->veh, nv.door, doors);
#ifdef COOP_TESTHOOKS
	if(!isHost) DoorAudit("hostlist");
#endif
}
