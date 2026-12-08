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
	if(Abs(want - a->Doors[d].GetAngleOpenRatio()) > COOP_PUPPET_DOOR_EPS) a->OpenDoor(doorMap[remote.doorIdx].comp, d, want);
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
			// and a door left half open by the interrupted sequence closes (neither closed nor fully open refuses an entry)
			if(m->veh->m_vehType == VEHICLE_TYPE_CAR){
				CAutomobile *a = (CAutomobile*)m->veh;
				for(int i = 0; i < COOP_CAR_DOORS; i++){
					eDoors d = (eDoors)doorMap[i].door;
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
}
