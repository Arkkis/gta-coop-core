// The guns a player works in a vehicle: a Rhino's turret and a fire truck's cannon. Who works one (the gunner's pad, the other player's
// angles and shots as state) and the cannon's water as the engine keeps it.
#include "coop_internal.h"
#include "WaterCannon.h"


// Who works a Rhino's turret or a fire truck's cannon: a passenger when the other player rides along (the driver just drives),
// the driver when alone. Host: the guest's stick and button go to pad 1 when the guest is the gunner. Guest: its own pad for the
// car it sits in when the host says it is the gunner (NpcVeh.vflags 4); a mirror the host works just shows the host's angles.
CPad *
CCoop::GunnerPad(CVehicle *v)
{
	if(!v) return nil;
	// solo as vanilla (a game never hosted returns nil: the Rhino would never fire, the fire truck never spray)
	if(coopState != COOP_LINKED) return v == FindPlayerVehicle() ? CPad::GetPad(0) : nil;
	if(isHost){
		CPed *hp = CCoop::RealHostPed();	// the host's own ped, not the stand-in it may be swapped for while this vehicle is processed
		bool guestIn = host.guestCurVeh >= 0 && haveRemote && v == CPools::GetVehicle(host.guestCurVeh);
		bool hostIn = hp && hp->bInVehicle && hp->m_pMyVehicle == v;
		bool hostDrives = hostIn && v->pDriver == hp;
		// the guest rides along, or drives alone: a token, its angle and shots come as state (GuestGunAngles, GuestGunShot, GuestCannonOn)
		if(guestIn && (host.guestCurSeat != 0 || !hostIn)) return CPad::GetPad(1);
		if(hostIn && (!hostDrives || !guestIn)) return CPad::GetPad(0);	// the host rides along, or drives alone
		return nil;
	}
	if(guest.guestActive && FindPlayerVehicle() == v){
		MirrorVeh *m = FindMirrorVeh(v);
		// always on: who works the gun of the car I sit in, and what my stick says
		if(v->IsCar() && CarHasGun(v)){
			static uint32 lastSaid;
			if(CoopEvery(lastSaid, 2000)){
				printf("[COOP] car gun: I am %s, stick %d/%d mouse %.0f fire %d, angle %.2f (sent as the gunner's angle)\n",
					m && m->guestGunner ? "the gunner" : "not the gunner (the host works it)", CPad::GetPad(0)->GetCarGunLeftRight(),
					CPad::GetPad(0)->GetCarGunUpDown(), CPad::GetPad(0)->NewMouseControllerState.x, (int)CPad::GetPad(0)->GetCarGunFired(),
					((CAutomobile*)v)->m_fCarGunLR);
			}
		}
		if(m && m->guestGunner) return CPad::GetPad(0);
	}
	return nil;
}

bool
CCoop::GuestGunAngles(CVehicle *v, float *lr, float *ud)
{
	if(!isHost || !v || !haveRemote || host.guestCurVeh < 0 || v != CPools::GetVehicle(host.guestCurVeh)) return false;
	CPed *hp = CCoop::RealHostPed();
	bool hostIn = hp && hp->bInVehicle && hp->m_pMyVehicle == v;
	if(!(host.guestCurSeat != 0 || !hostIn)) return false;	// the host works it
	*lr = COOP_TURRET_LR(remote);
	*ud = COOP_TURRET_UD(remote);
	static uint32 lastSaid;
	// always on
	if(CoopEvery(lastSaid, 2000)){
		printf("[COOP] car gun: the guest is the gunner of %d (seat %d, host in it %d): its angle %.2f set on my copy\n",
			host.guestCurVeh, host.guestCurSeat, (int)hostIn, *lr);
	}
	return true;
}

bool
CCoop::GunnerCam(void)
{
	if(GamePillionCam()) return true;
	CVehicle *v = FindPlayerVehicle();
	// solo the vanilla camera
	return coopState == COOP_LINKED && v && CarHasGun(v)
		&& LocalWorksGun(v);
}

bool
CCoop::GuestGunShot(CVehicle *v)
{
	float lr, ud;
	if(!GuestGunAngles(v, &lr, &ud)) return false;
	if(remote.gunShots == host.gunShotsSeen) return false;
	host.gunShotsSeen = remote.gunShots;
	return true;
}

bool
CCoop::GuestCannonOn(CVehicle *v)
{
	float lr, ud;
	return GuestGunAngles(v, &lr, &ud) && remote.cannonOn;
}

void
CCoop::GunFired(void)
{
	guest.gunShots++;
}

bool
CCoop::LocalWorksGun(CVehicle *v)
{
	if(coopState != COOP_LINKED) return true;
	return GunnerPad(v) == CPad::GetPad(0);
}

// the id a car's water cannon goes by in CWaterCannons
int32
CannonIdOf(CVehicle *v)
{
	return (int32)(uintptr)v;
}

// a vehicle with a water cannon
static bool
HasCannon(CVehicle *v)
{
#ifdef COOP_MODEL_SWATTANK
	if(v->GetModelIndex() == COOP_MODEL_SWATTANK) return true;
#endif
	return v->GetModelIndex() == COOP_MODEL_FIRETRUCK;
}

// a fire truck whose cannon has live segments: it sprays now (the state, not the button)
bool
FireTruckSprays(CVehicle *v)
{
	if(!HasCannon(v)) return false;
	for(int k = 0; k < NUM_WATERCANNONS; k++)
		if(CWaterCannons::aCannons[k].m_nId == CannonIdOf(v))
			for(int q = 0; q < CWaterCannon::NUM_SEGMENTPOINTS; q++) if(CWaterCannons::aCannons[k].m_abUsed[q]) return true;
	return false;
}

// its gunLR/gunUD are turret or cannon angles
bool CarHasGun(CVehicle *v) {
	return v->GetModelIndex() == COOP_MODEL_RHINO || HasCannon(v);
}
