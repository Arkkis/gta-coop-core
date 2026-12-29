// Ownership: the guest simulating a ped or car it asked for, the host granting, refusing and taking it back, the owned entities' state and tasks
// sent and applied, and the collision rules that follow from who owns what.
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
// distances the guest takes and gives back at (metres; the far limit and the wanted host's are in coop_rules.h)
#define COOP_TAKE_COP_CAR_M 40.0f	// a police car that chases me
#define COOP_TAKE_COP_M 30.0f	// a cop on foot that chases me
#define COOP_TAKE_AHEAD_M 25.0f	// a ped in my car's path
#define COOP_GIVE_BACK_M 40.0f	// what I hit or had ahead goes back
#define COOP_GIVE_BACK_BEHIND_M 10.0f	// a ped I have passed goes back

// test switches, read once (release reads none: TestEnv)
#define COOP_DRIVE_ON_CRUISE 15	// cruise speed (the autopilot's units) of a car that had none when its driver is given back in it (DriveOn)
static const bool noTaskCarry = TestEnv("COOP_NOTASKCARRY") != nil;	// an owned ped's task is not taken up by its new owner

static void NoOrders(CPed *p);
static void FillPedTask(CPed *p, int32 id, PedTask &t);
static void ResumePedTask(CPed *ped, const PedTask &t);
static void SendTasks(void);
static bool OwnCooling(int32 id, bool isVeh);
static void OwnRelease(CoopHost::OwnedEnt *o, const char *why);	// host: back to the host (logged, 2 s cooldown)
static void ValidateOwned(void);

// ---------------------------------------------------------------- ownership (`.claude/skills/coop-ownership`)
// The guest simulates a ped or car it asks for (RequestOwn: optimistic, from that frame; the host confirms with owner 1 in its list or
// refuses and the guest drops it). While owned, the guest's engine runs it (the IsMirrorPed/IsMirror early returns are off for it), the
// list's pose is not applied, and SendOwned carries its state every frame (COOP_OWN_MAGIC); the host places its real ped or car from
// that at the shown moment (ApplyOwned, as it places the guest's car) with its own AI off (IsMirrorPed is true on the host for it).
// Given back (or silent for a second, or refused), the host's entity resumes where the guest left it.
// a mirror never carries the host's bIsLawEnforcer
bool coopCopsOwned = true;	// false where the guest's engine cannot drive a cop's pursuit: the host runs every cop (coop.h)

bool CopCarModel(int model) {
	return model == COOP_MODEL_POLICE || model == COOP_MODEL_ENFORCER || model == COOP_MODEL_RHINO || model == COOP_MODEL_BARRACKS
		|| model == COOP_MODEL_FBICAR || CoopCopCarToo(model);
}

static_assert(sizeof(NpcHeader) + COOP_OWN_MAX_PEDS*sizeof(NpcPed) + COOP_OWN_MAX_VEHS*sizeof(NpcVehWire) <= COOP_MAX_PACKET,
	"the guest's owned list must fit one packet (PacketOut drops one that does not)");

static const char *OwnWhy(int code) {
	static const char *w[] = { "",
		"no such entity",
		"a mission entity",
		"a player, its car or the avatar",
		"transferred less than 2 s ago",
		"no room",
		"seated or entering a car",
		"burning",
		"on a call (its destination does not travel)",
		"a police car in the host's chase",
		"coming down a rope" };
	static_assert(sizeof(w)/sizeof(*w) == OWN_REASONS, "OwnWhy has a line for every OwnRefusal code");
	return w[code];
}

// (the record's pointer and its handle both: one deleted since ValidateOwned and its slot made again is another entity)
CoopHost::OwnedEnt *
FindOwnedPed(CEntity *e)
{
	if(!isHost || !e) return nil;
	for(int i = 0; i < host.numOwned; i++) if(!host.owned[i].isVeh && host.owned[i].pm.ped == e && SafePedAt(host.owned[i].id) == e)
		return &host.owned[i];
	return nil;
}

CoopHost::OwnedEnt *
FindOwnedVeh(CEntity *e)
{
	if(!isHost || !e) return nil;
	for(int i = 0; i < host.numOwned; i++) if(host.owned[i].isVeh && host.owned[i].veh == e && SafeVehAt(host.owned[i].id) == e)
		return &host.owned[i];
	return nil;
}

static CoopHost::OwnedEnt *
FindOwnedById(int32 id, bool isVeh)
{
	for(int i = 0; i < host.numOwned; i++) if(host.owned[i].isVeh == isVeh && host.owned[i].id == id) return &host.owned[i];
	return nil;
}

static bool takenBackNow;	// OwnRelease from HostTakesBack: its cooldown entry says so

void
OwnTakeBack(CoopHost::OwnedEnt *o, const char *why)	// host: OwnRelease of the host's own taking (a hit or a touch)
{
	takenBackNow = true;
	OwnRelease(o, why);
	takenBackNow = false;
}

// host: ownCool entry i is set and its cooldown has not run out
static bool
OwnCoolActive(int i)
{
	return host.ownCool[i].until && (int32)(NowMs() - host.ownCool[i].until) < 0;
}

// host: a car the host's car hit or touched back from the guest within 2 s: its contact is this side's again (the guest's pushed state of it,
// sent for 1.5 s after it sees the take-back, would snap it back to the guest's crash a moment ago)
bool
TakenBackByHost(int32 id)
{
	for(int i = 0; i < (int)ARRAY_SIZE(host.ownCool); i++)
		if(OwnCoolActive(i) && host.ownCool[i].byHost && host.ownCool[i].id == id && host.ownCool[i].isVeh)
			return true;
	return false;
}

static bool
OwnCooling(int32 id, bool isVeh)
{
	for(int i = 0; i < (int)ARRAY_SIZE(host.ownCool); i++)
		if(OwnCoolActive(i) && host.ownCool[i].id == id && host.ownCool[i].isVeh == isVeh)
			return true;
	return false;
}

static void
OwnCool(int32 id, bool isVeh)
{
	int k = 0;
	while(k < (int)ARRAY_SIZE(host.ownCool) && OwnCoolActive(k)) k++;
	if(k == (int)ARRAY_SIZE(host.ownCool)) k = 0;
	host.ownCool[k].id = id;
	host.ownCool[k].isVeh = isVeh;
	host.ownCool[k].until = NowMs() + COOP_OWN_COOL_MS;
	host.ownCool[k].byHost = takenBackNow;
}

// host: why a request cannot be granted (0 = it can)
int
OwnRefusal(int32 id, bool isVeh)
{
	if(OwnCooling(id, isVeh)) return OWN_COOLING;
	if(CoopMultiOwned(id, isVeh)) return OWN_PLAYER_SIDE;
	if(host.numOwned >= COOP_MAX_OWNED) return OWN_NO_ROOM;
	if(isVeh){
		CVehicle *v = SafeVehAt(id);
		if(!v) return OWN_NO_SUCH_ENTITY;
		// the RC car made for the guest: a mission car, a heli or plane by model, and the guest's to fly
		if(CCoop::IsGuestRc(v)) return OWN_OK;
		if(v->VehicleCreatedBy == MISSION_VEHICLE) return OWN_MISSION_ENTITY;
		CPed *hp = CCoop::RealHostPed();
		if(CCoop::IsGuestCar(v) || CoopMultiIsProxy(v->pDriver) || (hp && hp->m_pMyVehicle == v)
	 || v->IsTrain() || v->IsPlane() || v->IsHeli()) return OWN_PLAYER_SIDE;
		// a wreck is never granted (the list says so): the guest taking a blown-up cop car would have its AI drive the burnt wreck after it
		// and its fire pay out every frame
		if(v->GetStatus() == STATUS_WRECKED) return OWN_PLAYER_SIDE;
		if(v->m_fHealth < 250.0f) return OWN_BURNING;	// burning: its fire timer ran here (it blew up on the guest the frame it became the guest's)
		// an ambulance or fire truck on a call: its destination does not travel
		if(v->AutoPilot.m_nCarMission == MISSION_GOTOCOORDS || v->AutoPilot.m_nCarMission == MISSION_GOTOCOORDS_STRAIGHT
			|| v->AutoPilot.m_nCarMission == MISSION_GOTOCOORDS_ACCURATE)
			return OWN_ON_CALL;
		// chasing the host: its cops stay in the host's chase
		if(v->bIsLawEnforcer && FindPlayerPed() && FindPlayerPed()->m_pWanted->GetWantedLevel() > 0 && host.sensor
			&& host.sensor->m_pWanted->GetWantedLevel() == 0)
			return OWN_POLICE_CHASE;
		int cars = 0;
		for(int i = 0; i < host.numOwned; i++) cars += host.owned[i].isVeh;
		// SendOwned carries COOP_OWN_MAX_VEHS cars: a fifth would go unsent, "silent" and taken back after a second
		if(cars >= COOP_OWN_MAX_VEHS) return OWN_NO_ROOM;
		return OWN_OK;
	}
	CPed *p = SafePedAt(id);
	if(!p) return OWN_NO_SUCH_ENTITY;
	if(p->CharCreatedBy == MISSION_CHAR) return OWN_MISSION_ENTITY;
	if(p->IsPlayer() || p == proxy || p == host.sensor || CoopMultiIsProxy(p) || CoopMultiIsSensor(p)) return OWN_PLAYER_SIDE;
	// a medic or fireman at work: its patient or fire is this side's, and the duty state does not travel (it would drop the job where it
	// stood)
	if(p->m_nPedType == PEDTYPE_EMERGENCY || p->m_nPedType == PEDTYPE_FIREMAN){
		CEmergencyPed *e = (CEmergencyPed*)p;
		if(e->m_nEmergencyPedState != EMERGENCY_PED_READY || e->m_pAttendedAccident || e->m_pAttendedFire) return OWN_ON_CALL;
		// a ready fireman sets off for the nearest fire, at any distance (VC: FiremanAI 0x4EDAC0, FindNearestFire 0x48F170 from 999999 m);
		// VC's, on its way, drops the fire one frame in three (state 0x100 at 0x4EDBA0, ready again at 0x4EDC30) and looked free then.
		// A script's fire counts too (firemen pass it by): a fireman kept during one is no loss
		if(p->m_nPedType == PEDTYPE_FIREMAN)
			for(int i = 0; i < NUM_FIRES; i++)
				if(gFireManager.m_aFires[i].m_bIsOngoing) return OWN_ON_CALL;
	}
	// taken in the air, the guest's engine would drop him where he hung
	if(GameOnRope(p)) return OWN_ON_ROPE;
	if(p->DyingOrDead()) return OWN_PLAYER_SIDE;	// dead here: granted, the guest's live copy stood it up again
	int peds = 0;
	for(int i = 0; i < host.numOwned; i++) peds += !host.owned[i].isVeh;
	if(peds >= COOP_OWN_MAX_PEDS) return OWN_NO_ROOM;	// SendOwned carries COOP_OWN_MAX_PEDS peds
	// its car's crew goes with an owned car (a cop car's cops)
	if((p->bInVehicle || p->EnteringCar() || p->m_nPedState == COOP_PED_EXIT_CAR || p->m_nPedState == COOP_PED_DRAG_FROM_CAR)
		&& !(p->m_pMyVehicle && FindOwnedVeh(p->m_pMyVehicle)))
		return OWN_SEATED;
	return OWN_OK;
}

// A cop's chase objective is given once, when it enters pursuit (CCopPed::SetPursuit); a cop handed over with the pursuit flag still set never
// enters it again and stands idle for good (after a take-back and a re-grant it would do nothing on either side). Every transfer drops the flag and the list
// entry on this side's players (ClearPursuit would read FindPlayerPed only)
static void
DropPursuit(CPed *p, CWanted *w)
{
	if(!p || p->m_nPedType != PEDTYPE_COP) return;
	CCopPed *cop = (CCopPed*)p;
	cop->m_bIsInPursuit = false;
	if(!w) return;
	int n = ARRAY_SIZE(w->m_pCops), hole = -1, last = -1;
	for(int i = 0; i < n; i++){
		if(w->m_pCops[i] == cop){
			w->m_pCops[i] = nil;
			if(w->m_CurrentCops > 0) w->m_CurrentCops--;
			hole = i;
		} else if(w->m_pCops[i]) last = i;
	}
	// packed, as ClearPursuit keeps it
	if(hole >= 0 && last > hole){
		w->m_pCops[hole] = w->m_pCops[last];
		w->m_pCops[last] = nil;
	}
}

// host: a cop leaves the pursuit lists of both of this side's players (the stand-in sensor's and the host's own)
static void
DropPursuitBoth(CPed *p)
{
	DropPursuit(p, host.sensor ? host.sensor->m_pWanted : nil);
	DropPursuit(p, FindPlayerPed() ? FindPlayerPed()->m_pWanted : nil);
}

static void
OwnGrant(int32 id, bool isVeh)
{
	CoopHost::OwnedEnt &o = host.owned[host.numOwned++];
	memset((void*)&o, 0, sizeof(o));
	o.id = id;
	o.isVeh = isVeh;
	o.seq = ++host.ownSeq;
	if(!o.seq) o.seq = ++host.ownSeq;
	o.since = o.lastState = NowMs();
	if(isVeh){
		o.veh = CPools::GetVehicle(id);
		o.savedStatus = o.veh->GetStatus();
		o.savedMission = o.veh->AutoPilot.m_nCarMission;
		o.veh->SetStatus(STATUS_ABANDONED);
		o.veh->AutoPilot.m_nCarMission = MISSION_NONE;
		o.grantPos = o.veh->GetPosition();
	}else{
		o.pm.id = id;
		o.pm.ped = CPools::GetPed(id);
		o.pm.weapon = -1;
		// before its orders go: the guest's engine takes them up
		FillPedTask(o.pm.ped, id, o.grantTask);
		o.task = o.grantTask;
		NoOrders(o.pm.ped);
		DropPursuitBoth(o.pm.ped);
		// as a mirror: the engine's AI is off for it (IsMirrorPed); seated crew stays in PED_DRIVING (BlowUpCar and the car's deletion ask
		// for it)
		o.pm.ped->m_nPedState = o.pm.ped->bInVehicle && o.pm.ped->m_pMyVehicle ? COOP_PED_DRIVING : COOP_PED_NONE;
		o.grantPos = o.pm.ped->GetPosition();
	}
	// always on
	printf("[COOP] owner: %s %d (model %d, made by %d) -> guest (requested), seq %d, %d owned\n",
		isVeh ? "car" : "ped", id, isVeh ? o.veh->GetModelIndex() : o.pm.ped->GetModelIndex(),
		isVeh ? (int)o.veh->VehicleCreatedBy : (int)o.pm.ped->CharCreatedBy, o.seq, host.numOwned);
}

// ---- a ped's task changing hands (PedTask, coop_packets.h)
static void
TaskRef(CEntity *e, uint8 &kind, int32 &ref)
{
	kind = TASKKIND_NOBODY;
	ref = 0;
	if(!e) return;
	if(e == FindPlayerPed()){
		kind = isHost ? TASKKIND_HOST_PLAYER : TASKKIND_GUEST_PLAYER;
		return;
	}
	if(e == proxy || (isHost && e == host.sensor)){
		kind = isHost ? TASKKIND_GUEST_PLAYER : TASKKIND_HOST_PLAYER;
		return;
	}
	if(e->IsPed()){
		MirrorPed *m = isHost ? nil : FindMirrorPed(e);
		if(isHost || m){
			kind = TASKKIND_PED;
			ref = isHost ? CPools::GetPedPool()->GetIndex((CPed*)e) : m->id;
		}
	}else if(e->IsVehicle()){
		MirrorVeh *m = isHost ? nil : FindMirrorVeh(e);
		if(isHost || m){
			kind = TASKKIND_CAR;
			ref = isHost ? CPools::GetVehiclePool()->GetIndex((CVehicle*)e) : m->id;
		}
	}
}

static CEntity*
TaskEnt(uint8 kind, int32 ref)
{
	if(kind == TASKKIND_HOST_PLAYER) return isHost ? (CEntity*)FindPlayerPed() : (CEntity*)proxy;
	if(kind == TASKKIND_GUEST_PLAYER) return isHost ? (CEntity*)proxy : (CEntity*)FindPlayerPed();
	if(kind == TASKKIND_PED){
		// GetAt does not check the index (the handle is the other side's word)
		if(isHost) return (uint32)CoopHandleSlot(ref) < (uint32)CPools::GetPedPool()->GetSize() ? CPools::GetPed(ref) : nil;
		MirrorPed *m = FindMirrorPedById(ref);
		return m ? m->ped : nil;
	}else if(kind == TASKKIND_CAR){
		if(isHost) return (uint32)CoopHandleSlot(ref) < (uint32)CPools::GetVehiclePool()->GetSize() ? CPools::GetVehicle(ref) : nil;
		MirrorVeh *m = FindMirrorVehById(ref);
		return m ? m->veh : nil;
	}
	return nil;
}

static int
ObjectiveTarget(int o)	// 1: SetObjective(o, entity) takes a ped, 2: a car, 0: a point or nothing, -1: not one that travels
{
	switch(o){
		COOP_OBJ_PED_CASES return 1;
		COOP_OBJ_CAR_CASES return 2;
		COOP_OBJ_PLAIN_CASES return 0;
	}
	return -1;	// one that does not travel
}

static int
TaskState(CPed *p)	// the states that travel; a moment's state (a fall, a hit, a turn) over a wander is the wander
{
	int s = p->m_nPedState;
	if(s == COOP_PED_WANDER_PATH || s == COOP_PED_FLEE_POS || s == COOP_PED_FLEE_ENTITY || s == COOP_PED_CHAT || s == COOP_PED_INVESTIGATE)
		return s;
	return p->m_nLastPedState == COOP_PED_WANDER_PATH ? COOP_PED_WANDER_PATH : COOP_PED_NONE;
}

static const char*
TaskName(int s) {
	return s == COOP_PED_WANDER_PATH ? "wandering" : s == COOP_PED_FLEE_POS
		|| s == COOP_PED_FLEE_ENTITY ? "fleeing" : s == COOP_PED_CHAT ? "chatting" : s == COOP_PED_INVESTIGATE ? "looking" : "nothing";
}

static uint16
TaskLeft(uint32 timer) {
	return !timer ? COOP_TASK_NO_LIMIT : (uint16)Clamp((int32)(timer - CTimer::GetTimeInMilliseconds())/100, 1, COOP_TASK_NO_LIMIT - 1);
}

static void
FillPedTask(CPed *p, int32 id, PedTask &t)
{
	memset(&t, 0, sizeof(t));
	t.id = id;
	t.left = t.waitLeft = COOP_TASK_NO_LIMIT;
	t.objective = p->m_objective;
	int cls = ObjectiveTarget(p->m_objective);
	if(cls > 0) TaskRef(cls == 1 ? (CEntity*)p->m_pedInObjective : (CEntity*)p->m_carInObjective, t.kind[0], t.ref[0]);
	else if(p->m_objective != OBJECTIVE_NONE && CoopFinite(&p->m_nextRoutePointPos.x, 3)){
		PackVec(t.pos, p->m_nextRoutePointPos);
	}
	TaskRef(p->m_leader, t.kind[2], t.ref[2]);
	if(p->bInVehicle) return;
	t.waitState = p->m_nWaitState;
	t.waitLeft = TaskLeft(p->m_nWaitTimer);
	t.state = TaskState(p);
	t.pathDir = p->m_nPathDir;
	if(t.state == COOP_PED_FLEE_ENTITY || t.state == COOP_PED_FLEE_POS){
		if(t.state == COOP_PED_FLEE_ENTITY) TaskRef(p->m_fleeFrom, t.kind[1], t.ref[1]);
		t.left = TaskLeft(p->m_fleeTimer);
	}
	else if(t.state == COOP_PED_CHAT){
		TaskRef(p->m_pLookTarget, t.kind[1], t.ref[1]);
		t.left = TaskLeft(p->m_chatTimer);
	}
	else if(t.state == COOP_PED_INVESTIGATE && CoopFinite(&p->m_eventOrThreat.x, 2) && CoopFinite(&p->m_distanceToCountSeekDone, 1)
		&& CoopFinite(&p->m_fAngleToEvent, 1)){
		t.event = p->m_eventType;
		t.spos[0] = p->m_eventOrThreat.x;
		t.spos[1] = p->m_eventOrThreat.y;
		t.sdist = p->m_distanceToCountSeekDone;
		t.sangle = p->m_fAngleToEvent;
		t.left = TaskLeft(p->m_chatTimer);
	}
}

// the new owner's engine takes the task up, through the setters its own AI uses (after the hand-off: they refuse a ped the other side simulates)
static void
ResumePedTask(CPed *ped, const PedTask &t)
{
	if(noTaskCarry || ped->DyingOrDead() || ped->m_nPedType == PEDTYPE_COP) return;	// a cop's pursuit is the police rule's
	CEntity *e = TaskEnt(t.kind[2], t.ref[2]);
	if(e && e->IsPed() && e != ped) ped->SetLeader(e);
	int cls = ObjectiveTarget(t.objective);
	e = TaskEnt(t.kind[0], t.ref[0]);
	// an attractor objective is dropped (the ped strolls on): the attractor it was given stays on the other side, and SetObjective would crash
	// on the nil one
	if(t.objective == OBJECTIVE_NONE || CoopObjectiveNeedsAttractor(t.objective)) ;
	// one outside the lists (a car to follow, an object, a route...): its target or route did not come, so it is dropped
	else if(cls < 0){
		static bool said;
		if(!said){
			said = true;
			printf("[COOP] owner: objective %d does not carry over: dropped (said once)\n", t.objective);
		}
	}
	// a target this side does not have: the objective is dropped
	else if(cls){
		if(e && e != ped && (cls == 1 ? e->IsPed() : e->IsVehicle())) ped->SetObjective((eObjective)t.objective, (void*)e);
	}
	else if(t.pos[0] != 0.0f || t.pos[1] != 0.0f) ped->SetObjective((eObjective)t.objective, WireVec(t.pos));
	else ped->SetObjective((eObjective)t.objective);
	if(!ped->bInVehicle && ped->IsPedInControl()){
		int ms = t.left == COOP_TASK_NO_LIMIT ? 0 : t.left*100, wait = t.waitLeft*100;
		e = TaskEnt(t.kind[1], t.ref[1]);
		if(e == ped) e = nil;
		if(t.state == COOP_PED_WANDER_PATH) ped->SetWanderPath(t.pathDir & 7);
		else if(t.state == COOP_PED_FLEE_ENTITY && e) ped->SetFlee(e, ms);
		// running away from a place, or from something this side does not have: it is behind it
		else if(t.state == COOP_PED_FLEE_ENTITY || t.state == COOP_PED_FLEE_POS){
			CVector behind = ped->GetPosition() - ped->GetForward()*15.0f;
			ped->SetFlee(CVector2D(behind.x, behind.y), ms ? ms : 30000);
		}
		else if(t.state == COOP_PED_CHAT && e && e->IsPed()) ped->SetChat(e, ms ? ms : 10000);
		// an event type past the engine's (a corrupt or foreign one): the investigation is dropped
		else if(t.state == COOP_PED_INVESTIGATE && t.event <= COOP_EVENT_LAST)
			ped->SetInvestigateEvent((eEventType)t.event, CVector2D(t.spos[0], t.spos[1]), t.sdist, Min(ms, 60000), t.sangle);
		if(t.waitState != WAITSTATE_FALSE && t.waitState <= COOP_WAITSTATE_LAST && ped->IsPedInControl()
			&& GameWaitStateReady(t.waitState)){
			// waiting on the spot there (VC: seated, lying in the sun): else the stroll its release starts ends the wait and it gets up
			if(t.state == COOP_PED_NONE && ped->m_nPedState == COOP_PED_WANDER_PATH) ped->SetIdle();
			ped->SetWaitState((eWaitState)t.waitState, t.waitLeft == COOP_TASK_NO_LIMIT ? nil : &wait);
		}
	}
	if(coopAudit || t.objective != OBJECTIVE_NONE || t.kind[2] || (t.state != COOP_PED_NONE && t.state != COOP_PED_WANDER_PATH)
		|| t.waitState != WAITSTATE_FALSE)
		// always on for more than a stroll
		printf("[COOP] owner: ped %d goes on here: objective %d, %s -> objective %d, %s (wait state %d -> %d)\n",
			t.id, t.objective, TaskName(t.state), ped->m_objective, TaskName(TaskState(ped)), t.waitState, (int)ped->m_nWaitState);
}

// host: the task of each ped just granted, for a second (the guest takes the first it gets); guest: the tasks of the peds it owns, 4 a second
static void
SendTasks(void)
{
	if(!HavePeer()) return;
	static PedTask ts[COOP_TASKS_PER_PACKET];
	int n = 0;
	uint32 now = NowMs();
	if(isHost){
		for(int i = 0; i < host.numOwned && n < COOP_TASKS_PER_PACKET; i++){
			CoopHost::OwnedEnt &o = host.owned[i];
			if(o.isVeh || (int32)(now - o.since) > 1000 || (o.taskSent && (int32)(now - o.taskSent) < 100)) continue;
			o.taskSent = now;
			ts[n++] = o.grantTask;
		}
	}else if(guest.guestActive){
		for(int i = 0; i < COOP_MIRROR_PEDS && n < COOP_TASKS_PER_PACKET; i++){
			MirrorPed *m = &guest.mirrorPeds[i];
			// not before the host's own word of it was taken up: the host would get "idle" back
			if(!m->ped || !m->owned || (!m->taskTaken && (int32)(now - m->ownAt) < 1000)) continue;
			if(m->taskSent && (int32)(now - m->taskSent) < 250) continue;
			m->taskSent = now;
			FillPedTask(m->ped, m->id, ts[n++]);
		}
	}
	if(!n) return;
	static uint8 out[sizeof(TaskHeader) + sizeof(ts)];
	TaskHeader h;
	memset(&h, 0, sizeof(h));
	WireHead(h.head, COOP_TASK_MAGIC);
	h.n = n;
	memcpy(out, &h, sizeof(h));
	memcpy(out + sizeof(h), ts, n*sizeof(PedTask));
	Out(out, sizeof(h) + n*sizeof(PedTask));
}

void
HandleTaskPacket(const uint8 *buf, int n)
{
	TaskHeader h;
	memcpy(&h, buf, sizeof(h));
	if(h.n > COOP_TASKS_PER_PACKET || n != (int)(sizeof(h) + h.n*sizeof(PedTask)) || (!isHost && !guest.guestActive)) return;
	const uint8 *q = buf + sizeof(h);
	for(int i = 0; i < h.n; i++, q += sizeof(PedTask)){
		PedTask t;
		memcpy(&t, q, sizeof(t));
		if(!CoopFinite(t.pos, 3) || !CoopFinite(t.spos, 4)) continue;
		if(isHost){
			CoopHost::OwnedEnt *o = FindOwnedById(t.id, false);
			if(o) o->task = t;
			continue;
		}
		for(int k = 0; k < COOP_MIRROR_PEDS; k++){
			MirrorPed *m = &guest.mirrorPeds[k];
			if(m->ped && m->id == t.id && m->owned && !m->taskTaken){
				m->taskTaken = true;
				ResumePedTask(m->ped, t);
			}
		}
	}
}

// host: a ped the guest gives back at the wheel of a car it got into there (a rider back on the bike it was knocked off): seated here by
// WarpSeat, which gives its car no mission, it would sit on a standing bike for good. It drives on as street traffic
static void
DriveOn(CVehicle *car, CPed *driver)
{
	if(car->pDriver != driver || car->VehicleCreatedBy == MISSION_VEHICLE || FindOwnedVeh(car)) return;
	// (the seating itself can put it on STATUS_PHYSICS, with no mission to drive)
	bool standing = car->GetStatus() == STATUS_ABANDONED
		|| (car->GetStatus() == STATUS_PHYSICS && car->AutoPilot.m_nCarMission == MISSION_NONE);
	if(!standing) return;
	car->SetStatus(STATUS_PHYSICS);
	car->bEngineOn = true;
	if(!car->AutoPilot.m_nCruiseSpeed) car->AutoPilot.m_nCruiseSpeed = COOP_DRIVE_ON_CRUISE;
	car->AutoPilot.m_nCarMission = MISSION_CRUISE;
	CCarCtrl::JoinCarWithRoadSystem(car);
	printf("[COOP] owner: ped %d drives car %d on\n", CPools::GetPedRef(driver), CPools::GetVehicleRef(car));
}

static void
OwnRelease(CoopHost::OwnedEnt *o, const char *why)
{
	float moved = 0.0f;
	if(o->isVeh && o->veh){
		moved = (o->veh->GetPosition() - o->grantPos).Magnitude();
		// its driver was lost while the guest had it (a crash throws a bike's rider off): the engine steers a car on STATUS_PHYSICS or
		// STATUS_SIMPLE by its mission without asking for a driver, so the bike would ride on through the streets by itself
		CPed *driver = o->veh->pDriver;
		if(CoopReleasedUnmanned(driver && !driver->DyingOrDead(), o->savedStatus == STATUS_PHYSICS || o->savedStatus == STATUS_SIMPLE)){
			printf("[COOP] owner: car %d comes back with no driver: it stays where it stopped\n", o->id);
			o->savedStatus = STATUS_ABANDONED;
			o->savedMission = MISSION_NONE;
		}
		if(o->savedStatus != STATUS_WRECKED && o->veh->GetStatus() != STATUS_WRECKED){
			// traffic on rails: put back on them it snaps to its path from wherever the guest's crash left it (as the pushed path)
			if(o->savedStatus == STATUS_SIMPLE){
				o->veh->SetStatus(STATUS_PHYSICS);
				CCarCtrl::SwitchVehicleToRealPhysics(o->veh);
			}
			else o->veh->SetStatus((eEntityStatus)o->savedStatus);
		}
		o->veh->AutoPilot.m_nCarMission = o->savedMission;
		// it counted here while the guest owned its fire: a burning car blew up and paid at once on its release
		if(o->veh->IsCar()) ((CAutomobile*)o->veh)->m_fFireBlowUpTimer = 0.0f;
		// its route from where the guest left it
		if(o->veh->GetStatus() == STATUS_PHYSICS && o->savedMission != MISSION_NONE) CCarCtrl::JoinCarWithRoadSystem(o->veh);
		// its move in the next 2 s (OwnFrame)
		if(coopAudit){
			host.link.released.ref = CPools::GetVehicleRef(o->veh);
			host.link.released.at = NowMs();
			host.link.released.pos = o->veh->GetPosition();
		}
	}else if(!o->isVeh && o->pm.ped){
		CPed *ped = o->pm.ped;
		moved = (ped->GetPosition() - o->grantPos).Magnitude();
		if(!ped->DyingOrDead()){
			// its seat (SetIdle left a driver PED_IDLE: never deleted with its car, never carjacked)
			if(ped->bInVehicle && ped->m_pMyVehicle){
				ped->SetPedState(COOP_PED_DRIVING);
				if(o->seatedHere) DriveOn(ped->m_pMyVehicle, ped);
			}
			else{
				if(ped->m_rwObject)	// the guest's anims played on it (held poses, an aim, a dive) are not this engine's to end
					for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
						FadeAndDelete(ped, a, -4.0f);
				ped->SetIdle();	// its own AI again from here (an in-control state)
				// the gait anim fades with the rest: SetMoveAnim starts one again (a ped that goes on running keeps the move state it had,
				// no anim is asked for, and it would run on the spot)
				ped->m_nStoredMoveState = COOP_MOVE_NONE;
				// walking on: nothing restarted a street ped's wander
				if(ped->CharCreatedBy == RANDOM_CHAR && ped->m_nPedType != PEDTYPE_COP && ped->m_objective == OBJECTIVE_NONE)
					ped->SetWanderPath(CGeneral::GetRandomNumber() & 7);
			}
		}
		// into pursuit anew: SetPursuit gives the chase objective
		DropPursuitBoth(o->pm.ped);
	}
	// always on
	printf("[COOP] owner: %s %d -> host (%s): moved %.1f m while the guest had it\n", o->isVeh ? "car" : "ped", o->id, why, moved);
	OwnCool(o->id, o->isVeh);
	CPed *freed = o->isVeh ? nil : o->pm.ped;
	PedTask task = o->task;
	int k = o - host.owned;
	memmove(&host.owned[k], &host.owned[k + 1], (host.numOwned - k - 1)*sizeof(host.owned[0]));
	host.numOwned--;
	if(freed) ResumePedTask(freed, task);	// after the record is gone: SetFlee refuses a ped the guest still owns
}

// host, each state packet: what the guest wants (resent while it owns) and gives back
void
OwnRequests(const CoopPacket &p)
{
	ValidateOwned();	// the garages and distant-car removal ran after the last check: a give-back released a car deleted meanwhile
	for(int pass = 0; pass < 2; pass++)
	for(int i = 0; i < COOP_MAX_OWNREQ; i++){
		const OwnReq &r = p.own[i];
		if(!r.want || (r.isVeh != 0) != (pass == 0)) continue;	// cars first: a seated cop is granted with its car
		CoopHost::OwnedEnt *o = FindOwnedById(r.id, r.isVeh != 0);
		if(r.want == 2){
			if(o) OwnRelease(o, "given back");
			continue;
		}
		if(o) continue;
		int why = OwnRefusal(r.id, r.isVeh != 0);
		if(why){
			// one line a reason every 5 s, with how many it stood for (the guest asks again 4 times a second for each ped)
			static uint32 saidAt[16];
			static int held[16];
			int w = why & 15;
			held[w]++;
			if(!saidAt[w] || (int32)(NowMs() - saidAt[w]) > 5000){
				printf("[COOP] owner: %s %d refused to the guest: %s (%d refusals for this reason since the last line)\n",
					r.isVeh ? "car" : "ped", r.id, OwnWhy(why), held[w]);
				saidAt[w] = NowMs();
				held[w] = 0;
			}
			continue;
		}
		OwnGrant(r.id, r.isVeh != 0);
	}
}

// host: the guest's state of what it owns, kept as timed samples for the shown moment
void
HandleOwnPacket(const uint8 *buf, int n)
{
	NpcHeader h;
	memcpy(&h, buf, sizeof(h));
	if(!isHost || n != (int)(sizeof(h) + h.nPeds*sizeof(NpcPed) + h.nVehs*sizeof(NpcVehWire))) return;	// the host's: it owns the records
	// older than the last (reordered): its samples would sit out of order in the ring
	if(host.link.ownSentKnown && (int32)(h.sentMs - host.link.ownSentLast) <= 0) return;
	host.link.ownSentLast = h.sentMs;
	host.link.ownSentKnown = true;
	uint32 now = NowMs();
	uint32 validAt = ArrivedMs() - AgeOf(host.link.ownAge, ArrivedMs(), h.sentMs);
	const uint8 *q = buf + sizeof(h);
	ValidateOwned();
	for(int i = 0; i < h.nPeds; i++, q += sizeof(NpcPed)){
		NpcPed np;
		memcpy(&np, q, sizeof(np));
		if(!CoopFinite(&np.x, 5) || !CoopFinite(&np.aimYaw, 1)) continue;
		CoopHost::OwnedEnt *o = FindOwnedById(np.id, false);
		if(!o || !o->pm.ped) continue;
		// its line on the guest (an owned ped's speech is the guest's engine's): said here once, as a mirror's
		// (the guest puts it in a few packets: COOP_PED_LINE_SENDS)
		if(np.sound != SOUND_NO_SOUND && np.sound < SOUND_TOTAL_SOUNDS && !(o->haveState && o->np.sound == np.sound)){
			o->pm.ped->Say(np.sound);
			printf("[COOP] owned ped %d says %d (from the guest)\n", np.id, np.sound);	// always on: a line every few seconds at most
		}
		o->np = np;
		o->haveState = true;
		o->lastState = now;
		int k = o->ringN % (int)ARRAY_SIZE(o->ring);
		o->ring[k].t = validAt;
		o->ring[k].pos[0] = np.x;
		o->ring[k].pos[1] = np.y;
		o->ring[k].pos[2] = np.z;
		o->ring[k].heading = np.heading;
		o->ringN++;
	}
	for(int i = 0; i < h.nVehs; i++, q += sizeof(NpcVehWire)){
		NpcVeh nv;
		UnpackNpcVeh(nv, q);	// the list's compact record
		if(!CoopFinite(nv.mat, 9) || !CoopFinite(&nv.x, 9)) continue;
		CoopHost::OwnedEnt *o = FindOwnedById(nv.id, true);
		if(!o || !o->veh) continue;
		o->nv = nv;
		o->haveState = true;
		o->lastState = now;
		int k = o->ringN % (int)ARRAY_SIZE(o->ring);
		o->ring[k].t = validAt;
		o->ring[k].pos[0] = nv.x;
		o->ring[k].pos[1] = nv.y;
		o->ring[k].pos[2] = nv.z;
		memcpy(o->ring[k].mat, nv.mat, sizeof(nv.mat));
		memcpy(o->ring[k].sp, nv.sp, sizeof(nv.sp));
		memcpy(o->ring[k].tn, nv.turn, sizeof(nv.turn));
		o->ringN++;
	}
}

// host: the engine can delete a ped or car behind the record's back (population removal, a car deleted with its crew): a record whose
// handle no longer names its entity goes, before anything touches the pointer (CWorld::Remove crashes on it)
static void
ValidateOwned(void)
{
	for(int i = 0; i < host.numOwned; i++){
		CoopHost::OwnedEnt &o = host.owned[i];
		bool gone = o.isVeh ? CPools::GetVehicle(o.id) != o.veh : CPools::GetPed(o.id) != o.pm.ped;
		if(!gone){	// still here: has it become something the guest may not own? (the grant checked once)
			CPed *hp = CCoop::RealHostPed();
			const char *why = nil;
			if(o.isVeh){
				// a script took it (a taxi fare's car, a mission's random car)
				if(o.veh->VehicleCreatedBy == MISSION_VEHICLE && !CCoop::IsGuestRc(o.veh)) why = "a mission car now";
				else if(CCoop::IsGuestCar(o.veh)) why = "the guest drives it now";
				// the host sits in it or walks to it: placed from the guest it could not be driven or jacked
				else if(hp && (hp->m_pMyVehicle == o.veh || hp->m_carInObjective == o.veh)) why = "the host takes it";
			}else{
				// a taxi fare or a patient picked by the script: its orders need the host's AI
				if(o.pm.ped->CharCreatedBy == MISSION_CHAR) why = "a mission ped now";
			}
			if(why){
				OwnRelease(&o, why);
				i--;
			}
			continue;
		}
		printf("[COOP] owner: %s %d deleted here while the guest had it: record dropped\n", o.isVeh ? "car" : "ped", o.id);	// always on
		OwnCool(o.id, o.isVeh);
		memmove(&host.owned[i], &host.owned[i + 1], (host.numOwned - i - 1)*sizeof(host.owned[0]));
		host.numOwned--;
		i--;
	}
}

// an owned entity's pose at the shown moment: the samples before (ia) and after (ib, -1: none, the newest carried on) and how far between
// them (f), the position between them, speed and turn of the one before
struct OwnedPose
{
	int ia, ib;	// ring indexes
	float f;	// 0 at ia, 1 at ib
	float pos[3], sp[3], tn[3];
};

// host: where the guest had an owned entity at the shown moment, from its ring of samples (o.ringN > 0)
static OwnedPose
InterpolateOwned(const CoopHost::OwnedEnt &o, uint32 show)
{
	OwnedPose p;
	int n = Min(o.ringN, 8);
	p.ia = -1;
	p.ib = -1;
	for(int k = 0; k < n; k++){
		int idx = (o.ringN - 1 - k + (int)ARRAY_SIZE(o.ring)) % (int)ARRAY_SIZE(o.ring);
		if((int32)(o.ring[idx].t - show) <= 0){
			p.ia = idx;
			break;
		}
		p.ib = idx;
	}
	if(p.ia < 0){
		p.ia = p.ib;
		p.ib = -1;
	}
	p.f = 0.0f;
	if(p.ib >= 0 && o.ring[p.ib].t != o.ring[p.ia].t)
		p.f = Clamp((float)(int32)(show - o.ring[p.ia].t)/(float)(int32)(o.ring[p.ib].t - o.ring[p.ia].t), 0.0f, 1.0f);
	for(int c = 0; c < 3; c++){
		p.pos[c] = p.ib >= 0 ? o.ring[p.ia].pos[c] + (o.ring[p.ib].pos[c] - o.ring[p.ia].pos[c])*p.f : o.ring[p.ia].pos[c];
		p.sp[c] = o.ring[p.ia].sp[c];
		p.tn[c] = o.ring[p.ia].tn[c];
	}
	return p;
}

// host: an owned car where the guest has it (between two samples), its doors, lids, horn, driver's mood, health, wreck, fire and the seats
// of the crew the guest owns
static void
ApplyOwnedCar(CoopHost::OwnedEnt &o, const OwnedPose &p)
{
	float mat[9];
	CVehicle *v = o.veh;
	if(!v || v->GetStatus() == STATUS_WRECKED) return;
	if(p.ib >= 0){
		CMatrix m;
		LerpMatrix(m, o.ring[p.ia].mat, o.ring[p.ib].mat, p.f);
		PackMatrix9(mat, m);
	}
	else memcpy(mat, o.ring[p.ia].mat, sizeof(mat));
	PlaceVehicle(v, mat, p.pos, p.sp, o.nv.colours);
	memcpy(&v->m_vecTurnSpeed, p.tn, 12);
	v->m_fSteerAngle = o.nv.steer/100.0f;
	// doors, lids and horn as the guest's game has them (its dents, tyres, lights and siren: the guest's damage list,
	// ApplyOwnedLook)
	// but a door this game's engine works (a flag of a ped getting in or out: the host, a cop pulling the guest out): put back to the
	// guest's reading each frame, a frame or more behind, it banged open and shut under the ped's own animation
	uint32 doors = 15;
	for(int i = 0; i < COOP_CAR_DOORS; i++)
		if((v->m_nGettingInFlags | v->m_nGettingOutFlags) & GetCarDoorFlag(doorMap[i].comp)) doors &= ~(1 << i);
#ifdef COOP_TESTHOOKS
	DoorAudit("owned-before");
#endif
	ApplyDoors(v, o.nv.door, doors);
#ifdef COOP_TESTHOOKS
	DoorAudit("owned");
#endif
	ApplyLids(v, o.nv, o.id);
	if(o.nv.horn > v->m_nCarHornTimer || o.nv.hornHeld || !o.nv.horn) v->m_nCarHornTimer = o.nv.horn;
	if(v->IsBike()) GameSetBikeLean(v, COOP_BIKE_LEAN(o.nv));
	// (the host's own AI may set it back each frame: once a car and style, not once a frame)
	if(v->AutoPilot.m_nDrivingStyle != o.nv.style && o.nv.style > v->AutoPilot.m_nDrivingStyle){
		static int32 saidCar = -1;
		static uint8 saidStyle;
		static uint32 saidAt;
		if(o.id != saidCar || o.nv.style != saidStyle || (int32)(NowMs() - saidAt) > 10000){
			saidCar = o.id;
			saidStyle = o.nv.style;
			saidAt = NowMs();
			printf("[COOP] owned car %d: its driver drives style %d now (cruise %d), as on the guest\n",
				o.id, o.nv.style, o.nv.cruise);
		}
	}
	// its driver's mood is the guest's (a ram there panics it: it keeps fleeing when given back here)
	v->AutoPilot.m_nDrivingStyle = CoopDrivingStyle(o.nv.style);
	v->AutoPilot.m_nCruiseSpeed = o.nv.cruise;
	v->m_fHealth = o.nv.health*4.0f;	// its health and fire are the guest's (OwnsCarFire: it blows up there)
	// blown up on the guest: the wreck here too, the blast as the guest's (its own blast has no culprit and never comes here)
	if((o.nv.vflags & NVF_WRECKED) && v->GetStatus() != STATUS_WRECKED && (v->IsCar() || v->IsBike() || v->IsBoat())){
		printf("[COOP] owned car %d blew up on the guest: blowing up the copy\n", o.id);
		v->BlowUpCar(GuestOutOfPlay() ? nil : host.sensor ? (CEntity*)host.sensor : (CEntity*)proxy);
	}
	if(o.nv.vfire && !v->m_pCarFire) gFireManager.StartFire(v, nil, 0.8f, false);
	else if(!o.nv.vfire && v->m_pCarFire) v->m_pCarFire->Extinguish();
	if(v->GetStatus() != STATUS_ABANDONED && v->GetStatus() != STATUS_WRECKED) v->SetStatus(STATUS_ABANDONED);
	v->AutoPilot.m_nCarMission = MISSION_NONE;
	for(int k = 0; k < COOP_ENTRY_SEATS; k++){	// its seats as the guest has them (a cop getting out to arrest, one getting back in)
		CPed *cur = k == 0 ? v->pDriver : v->pPassengers[k - 1];
		CPed *want = o.nv.occId[k] >= 0 ? SafePedAt(o.nv.occId[k]) : nil;
		if(want && !FindOwnedPed(want)) want = nil;	// only crew the guest owns is seated from its state
		if(cur && cur != want && FindOwnedPed(cur)){
			SeatRemove(v, cur);
			cur->bUsesCollision = true;
			cur->m_nPedState = COOP_PED_NONE;
			printf("[COOP] owned ped %d left car %d (as on the guest)\n", CPools::GetPedRef(cur), o.id);
		}
		// someone of the host's own sits there: out beside the car (WarpPedIntoCar overwrote it, left "in" with no seat)
		if(want && cur && cur != want && !FindOwnedPed(cur)){
			CPed *hp = CCoop::RealHostPed();
			if(cur == hp || cur == proxy || cur == host.sensor) want = nil;
			else{
				SeatRemove(v, cur);
				EjectPedBesideCar(v, cur);
				printf("[COOP] ped %d put out of car %d seat %d: the guest's owned ped sits there\n",
					CPools::GetPedRef(cur), o.id, k);
			}
		}
		if(want && cur != want){
			if(want->bInVehicle && want->m_pMyVehicle) SeatRemove(want->m_pMyVehicle, want);
			WarpSeat(want, v, k);
			want->m_nPedState = COOP_PED_DRIVING;
			printf("[COOP] owned ped %d seated in car %d seat %d (as on the guest)\n", o.nv.occId[k], o.id, k);
		}
	}
}

// host: an owned ped where the guest has it: seated or on foot as there, its death as the stand-in's victim, health, gait, anims, fire,
// weapon and shots
static void
ApplyOwnedPed(CoopHost::OwnedEnt &o, const OwnedPose &p)
{
	CPed *ped = o.pm.ped;
	if(!ped) return;
	const NpcPed &np = o.np;
	float heading = o.ring[p.ia].heading;
	if(p.ib >= 0){
		float dh = o.ring[p.ib].heading - heading;
		while(dh > PI) dh -= TWOPI;
		while(dh < -PI) dh += TWOPI;
		heading += dh*p.f;
	}
	// seated on the guest in a car the guest does not own (a cop commandeering traffic, a cop car over 40 m off): seated here too, or
	// the copy stood at the car
	if((np.flags & NPF_SEATED) && !ped->bInVehicle && np.targetVeh >= 0){
		CVehicle *car = SafeVehAt(np.targetVeh);
		CPed *hp = CCoop::RealHostPed();
		if(car && !FindOwnedVeh(car) && !CCoop::IsGuestCar(car) && !(hp && hp->m_pMyVehicle == car)
			&& car->GetStatus() != STATUS_WRECKED){
			int seat = car->pDriver ? -1 : 0;
			for(int k = 0; seat < 0 && k < car->m_nNumMaxPassengers && k < (int)ARRAY_SIZE(car->pPassengers); k++)
				if(!car->pPassengers[k]) seat = k + 1;
			if(seat >= 0){
				WarpSeat(ped, car, seat);
				ped->m_nPedState = COOP_PED_DRIVING;
				o.seatedHere = seat == 0;
				printf("[COOP] owned ped %d seated in car %d seat %d here (seated on the guest in a car it does not own)\n",
					o.id, np.targetVeh, seat);
			}
		}
	}
	if(ped->bInVehicle && !(np.flags & NPF_SEATED) && ped->m_pMyVehicle){
		SeatRemove(ped->m_pMyVehicle, ped);
		ped->bUsesCollision = true;
		printf("[COOP] owned ped %d is on foot on the guest: out of its car here\n", o.id);
	}
	if(!ped->bInVehicle){
		CWorld::Remove(ped);
		ped->SetPosition(WireVec(p.pos));
		ped->m_fRotationCur = ped->m_fRotationDest = heading;
		ped->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
		CWorld::Add(ped);
	}
	bool dead = (np.flags & NPF_DEAD) != 0;
	if(dead && !ped->DyingOrDead()){	// died on the guest: dies here as the stand-in's victim (kill, crime, the script's checks)
		EvHit h = {};
		h.target = o.id;
		h.weapon = np.weapon ? (int32)np.weapon : (int32)COOP_WEAPON_UNARMED;
		h.damage = 1000.0f;
		h.piece = PEDPIECE_TORSO;
		ped->m_nPedState = COOP_PED_IDLE;
		if(np.health == 1) ApplyHit(h);	// the guest or its car killed it: the stand-in's kill, crime and stars
		// an owned cop's stray bullet, traffic
		else{
			ped->InflictDamage(nil, (eWeaponType)h.weapon, 1000.0f, PEDPIECE_TORSO, 0);
			printf("[COOP] owned ped %d died on the guest by %s (weapon %d): nobody's kill here\n",
				o.id, np.health == 2 ? "another ped or car" : "something unknown", h.weapon);
		}
	}
	if(!ped->DyingOrDead()){
		// seated: PED_DRIVING, which car deletion, carjacks and BlowUpCar ask for
		ped->m_nPedState = ped->bInVehicle && ped->m_pMyVehicle ? COOP_PED_DRIVING : COOP_PED_NONE;
		ped->m_fHealth = np.health;
		uint8 ms = CoopMoveOK(np.moveState & NPM_STATE_MASK) ? np.moveState & NPM_STATE_MASK : (uint8)COOP_MOVE_STILL;
		bool changed = ped->m_nMoveState != ms;
		ped->m_nMoveState = (eMoveState)ms;
		if(np.animGroup < NUM_ANIM_ASSOC_GROUPS && ped->m_animGroup != (AssocGroupId)np.animGroup){
			ped->m_animGroup = (AssocGroupId)np.animGroup;
			changed = true;
		}
		KeepGait(ped, ms, np.animA, np.animB, changed, o.id);
		KeepGaitSpeed(ped, np.moveState >> NPM_SPEED_SHIFT);
	}
	ApplyPedAnims(&o.pm, np);
	// burning on the guest: flames here (its health comes from the guest each frame)
	if((np.flags & NPF_BURNING) && !ped->m_pFire && !dead) gFireManager.StartFire(ped, nil, 0.8f, false);
	else if(!(np.flags & NPF_BURNING) && ped->m_pFire) ped->m_pFire->Extinguish();
	// a dead ped's weapon is what killed it, not one it holds
	if(!dead && np.weapon != o.pm.weapon && np.weapon < COOP_WEAPON_TYPES){
		o.pm.weapon = np.weapon;
		HoldWeapon(ped, np.weapon);
	}
	// its gunfire and aim (an owned cop shooting at the guest would show nothing here)
	if(!dead && o.pm.weapon == np.weapon) ShowPedShots(ped, &o.pm, np);
}

// host, after PlaceGuestCar: each owned entity where the guest had it at the shown moment (between two samples; the newest carried on a little)
void
ApplyOwned(void)
{
	if(!isHost || !host.numOwned) return;
	ValidateOwned();
	uint32 show = ShownMs();
	for(int i = 0; i < host.numOwned; i++){
		CoopHost::OwnedEnt &o = host.owned[i];
		if(!o.haveState || !o.ringN) continue;
		OwnedPose p = InterpolateOwned(o, show);
		if(o.isVeh){
			ApplyOwnedCar(o, p);
			continue;
		}
		ApplyOwnedPed(o, p);
	}
}

// guest
// this side starts simulating a mirror (MirrorPed or MirrorVeh): the list's owner word is read again, the host's grant is waited for
template<class T> static void
TakeOwn(T *m)
{
	m->owned = true;
	m->autoOwned = 0;
	m->ownAt = NowMs();
	m->giveBackUntil = 0;
	m->listOwner = 0;
	m->wasGranted = false;
	m->staleSeq = m->seenSeq;
}

// the host took a mirror back (or never granted it): not asked for again for 8 s, or a host car beside a chasing cop car the guest owned would flip
// it every 2 s (EDGE-CASES 19)
template<class T> static void
NoteTakenBack(T *m, uint32 now)
{
	m->owned = false;
	m->noOwnUntil = now + (m->wasGranted ? COOP_OWN_NOOWN_GRANTED_MS : COOP_OWN_NOOWN_MS);
}

bool
RequestOwn(MirrorPed *m)
{
	if(!m || !m->ped || m->owned) return false;
	// the host's list says never, or it refused within the last 10 s
	if(m->listOwner == 2 || (m->noOwnUntil && (int32)(m->noOwnUntil - NowMs()) > 0)) return false;
	// mid entry or exit: SetIdle would cut the copy's exit short where it stood, inside its car with collision on, and the two would push each other
	// up
	if(m->exiting || EngineDriven(m->ped)) return false;
	// its copy still on its way to where the host's ped stands: a cop's exit ending elsewhere here would make the copy glide to the host's spot
	// through its car, and taken there it would be stuck inside with collision on and push the car up
	if(!m->ped->bInVehicle && (m->ped->GetPosition() - m->listPos).MagnitudeSqr() > 1.0f){
		if(coopAudit)
			printf("[COOP] owner: not taking ped %d yet: its copy is %.1f m from the host's\n",
				m->id, (m->ped->GetPosition() - m->listPos).Magnitude());
		return false;
	}
	TakeOwn(m);
	m->ped->bUsesCollision = !m->ped->bInVehicle;
	// a street ped while I simulate it (the host grants no other): a mission char looks at no accident, answers no threat and never sets
	// off again by itself. CPed::CanBeDeleted, RemoveFallenPeds and CreateDeadPedMoney ask CCoop::IsGuest: the copy stays the mirror
	// table's
	m->ped->CharCreatedBy = RANDOM_CHAR;
	// its damage is mine now (OnDamage applies it here)
	m->ped->bBulletProof = m->ped->bMeleeProof = m->ped->bExplosionProof = m->ped->bFireProof = m->ped->bCollisionProof = false;
	if(!m->ped->bInVehicle){
		bool walking = m->ped->m_nMoveState >= COOP_MOVE_WALK;
		m->ped->SetIdle();	// an in-control state: the engine's objectives run (the mirror early returns are off for an owned ped)
		// a street ped walks on (a mirror is a mission char, which never sets off again by itself: it would stand still while owned)
		if(walking && m->ped->m_nPedType != PEDTYPE_COP) m->ped->SetWanderPath(CGeneral::GetRandomNumber() & 7);
	}
	m->taskTaken = false;	// HandleTaskPacket: what the host's ped was doing comes with the grant
	// a stale pursuit flag from an earlier spell of ownership would leave it idle
	DropPursuit(m->ped, FindPlayerPed() ? FindPlayerPed()->m_pWanted : nil);
	// always on (the host's health, from its list)
	printf("[COOP] owner: I take ped %d (model %s), health %.0f\n",
		m->id, CModelInfo::GetModelInfo(m->ped->GetModelIndex())->GetModelName(), m->ped->m_fHealth);
	return true;
}

bool
RequestOwnVeh(MirrorVeh *m)
{
	if(!m || !m->veh || m->owned || Predicting(m->veh)) return false;
	if(m->listOwner == 2 || (m->noOwnUntil && (int32)(m->noOwnUntil - NowMs()) > 0)) return false;	// as RequestOwn
	TakeOwn(m);
	// no driver: abandoned, as the host had it (STATUS_PHYSICS with no one at the wheel let the engine's police AI chase in an empty cop car)
	m->veh->SetStatus(m->veh->pDriver ? STATUS_PHYSICS : STATUS_ABANDONED);
	m->veh->bAffectedByGravity = true;
	// the engine's police car logic keys on it (the host's flag does not travel)
	if(CopCarModel(m->veh->GetModelIndex())) m->veh->bIsLawEnforcer = true;
	// a cop car's chase goes on here (CAutomobile::ProcessControl steers STATUS_PHYSICS by its mission)
	// only the missions that need no target or destination of the host's (cruise, ram and block the player: 1-6 in both games); any
	// other (go to a point, follow a path, wait to be deleted, ...) would run on with the autopilot's stale target here: it cruises
	if(m->mission != MISSION_NONE){
		CCarCtrl::JoinCarWithRoadSystem(m->veh);
		bool keep = m->mission >= MISSION_CRUISE && m->mission <= MISSION_BLOCKPLAYER_HANDBRAKESTOP;
		m->veh->AutoPilot.m_nCarMission = keep ? (eCarMission)m->mission : MISSION_CRUISE;
		if(!keep) printf("[COOP] owner: car %d had mission %d on the host: cruising here\n", m->id, (int)m->mission);
	}
	printf("[COOP] owner: I take car %d (%s)\n", m->id, CModelInfo::GetModelInfo(m->veh->GetModelIndex())->GetModelName());	// always on
	return true;
}

// no orders: ClearObjective tells a seated passenger to leave its car (CPed::ClearObjective), and LEAVE_CAR still runs for mirrors and owned peds,
// so a granted or given-back passenger would climb out and the next list warp it back in
static void
NoOrders(CPed *p)
{
	if(p->bInVehicle){
		p->m_objective = OBJECTIVE_NONE;
		p->m_prevObjective = OBJECTIVE_NONE;
		p->bObjectiveCompleted = false;
	}
	else p->ClearObjective();
}

// guest: an owned ped back to a plain mirror (given back, taken back, not granted): off the chase, no orders, proof again, seated in its seat
static void
MirrorPedAgain(MirrorPed *m)
{
	if(!m->ped) return;
	m->ped->CharCreatedBy = MISSION_CHAR;
	// the took-back path would skip it: the cop keeps a pursuit slot and the next one owned stands idle
	DropPursuit(m->ped, FindPlayerPed() ? FindPlayerPed()->m_pWanted : nil);
	NoOrders(m->ped);
	// a crew member left out of PED_DRIVING would stop its car being deleted and a carjack of it
	m->ped->m_nPedState = m->ped->bInVehicle && m->ped->m_pMyVehicle ? COOP_PED_DRIVING : COOP_PED_NONE;
	m->ped->bBulletProof = m->ped->bMeleeProof = m->ped->bExplosionProof = m->ped->bFireProof = m->ped->bCollisionProof = true;
}

void
GiveBackOwn(MirrorPed *m)
{
	if(!m->owned) return;
	m->owned = false;
	m->giveBackUntil = NowMs() + 1000;
	MirrorPedAgain(m);
	printf("[COOP] owner: I give back ped %d\n", m->id);	// always on
}

// guest: a ped a mod made here, bound to the host's ped made for it (coop_guestspawn.cpp): mine from the start, with the orders the mod gave it.
// Nothing the host knows of its ped is taken up. A street ped, as RequestOwn makes them
void
OwnSpawnedPed(MirrorPed *m)
{
	TakeOwn(m);
	m->taskTaken = true;
	m->ped->CharCreatedBy = RANDOM_CHAR;
	printf("[COOP] owner: ped %d is mine, a mod made it here\n", m->id);	// always on
}

void
GiveBackSpawnedPed(MirrorPed *m)
{
	GiveBackOwn(m);
}

void
GiveBackOwnVeh(MirrorVeh *m)
{
	if(!m->owned) return;
	m->owned = false;
	m->giveBackUntil = NowMs() + 1000;
	// its own physics a moment longer (the pushed path), then the glide back as a car my car hit
	if(m->veh){
		m->veh->AutoPilot.m_nCarMission = MISSION_NONE;
		m->localUntil = NowMs() + 1500;
	}
	printf("[COOP] owner: I give back car %d\n", m->id);	// always on
}

// the next ownership request of the packet (n counts them): want 1 keep simulating it, 2 give it back
static void
AddOwnReq(CoopPacket &p, int &n, int32 id, uint8 isVeh, uint8 want)
{
	p.own[n].id = id;
	p.own[n].isVeh = isVeh;
	p.own[n++].want = want;
}

void
FillOwnReqs(CoopPacket &p)
{
	memset(p.own, 0, sizeof(p.own));
	if(isHost || !guest.guestActive) return;
	int n = 0;
	uint32 now = NowMs();
	// give-backs first (they are brief; a full list of owned ones would leave them unsaid and the host wait for silence instead) Cars first:
	// eight owned peds left no room for a car (its crew was then refused as seated in an unowned car)
	for(int pass = 0; pass < 2; pass++){
		for(int i = 0; i < COOP_MIRROR_VEHS && n < COOP_MAX_OWNREQ; i++){
			MirrorVeh *m = &guest.mirrorVehs[i];
			if(!m->veh) continue;
			if(pass == 1 && m->owned) AddOwnReq(p, n, m->id, 1, 1);
			else if(pass == 0 && !m->owned && m->giveBackUntil && (int32)(now - m->giveBackUntil) < 0) AddOwnReq(p, n, m->id, 1, 2);
		}
		for(int i = 0; i < COOP_MIRROR_PEDS && n < COOP_MAX_OWNREQ; i++){
			MirrorPed *m = &guest.mirrorPeds[i];
			if(!m->ped) continue;
			if(pass == 1 && m->owned) AddOwnReq(p, n, m->id, 0, 1);
			else if(pass == 0 && !m->owned && m->giveBackUntil && (int32)(now - m->giveBackUntil) < 0) AddOwnReq(p, n, m->id, 0, 2);
		}
	}
}

static NpcVehWire ownVehs[COOP_OWN_MAX_VEHS];	// SendOwned: the list's compact record (NpcVeh whole was 136 bytes a car)

void
SendOwned(void)
{
	if(isHost || !guest.guestActive || !HavePeer()) return;
	SendOwnedDamage();	// their dents, lights and siren, at the damage list's rate
	// a congested link (PaceScale): every other frame at the least (the host's copies are placed from the newest; it takes one back only after
	// a second of silence)
	float &due = coopLink.stats.ownedDue;
	due = Min(2.0f, due + Max(0.5f, PaceScale()));
	if(due < 1.0f) return;
	due -= 1.0f;
	static NpcPed peds[COOP_OWN_MAX_PEDS];
	int np = 0, nv = 0;
	for(int i = 0; i < COOP_MIRROR_PEDS && np < COOP_OWN_MAX_PEDS; i++){
		MirrorPed *m = &guest.mirrorPeds[i];
		if(!m->ped || !m->owned) continue;
		FillNpcPed(m->ped, peds[np]);
		peds[np].id = m->id;
		peds[np].fade = 0;
		// dead under my car: the host's copy dies of that (a hit-and-run on the guest's wanted level)
		// else what killed it, not what it held itself: a rampage on the host counts by weapon
		if(peds[np].flags & NPF_DEAD){
			bool shot = CoopWeaponIsGun(m->killWeapon) || m->killWeapon == (int)COOP_WEAPON_UZI_DRIVEBY;
			bool ranOver = m->ranOverAt && (int32)(NowMs() - m->ranOverAt) < 5000 && !shot;
			peds[np].weapon = ranOver ? (uint8)COOP_WEAPON_RUNOVERBYCAR : m->killWeapon;
			peds[np].health = m->killer;
		}
		// seated: its car (the host seats the copy in a car the guest does not own too)
		if(m->ped->bInVehicle && m->ped->m_pMyVehicle) peds[np].targetVeh = HandleOfVehicle(m->ped->m_pMyVehicle);
		np++;
	}
	for(int i = 0; i < COOP_MIRROR_VEHS && nv < COOP_OWN_MAX_VEHS; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		if(!m->veh || !m->owned) continue;
		NpcVeh e;
		FillNpcVeh(m->veh, e);
		e.id = m->id;
		e.fade = 0;
		// its crew by the host's handles (a mirror cop the guest owns with the car)
		for(int k = 0; k < COOP_ENTRY_SEATS; k++){
			CPed *o = k == 0 ? m->veh->pDriver : m->veh->pPassengers[k - 1];
			MirrorPed *om = o ? FindMirrorPed(o) : nil;
			e.occ[k] = om ? o->GetModelIndex() : -1;
			e.occId[k] = om ? om->id : -1;
			e.occState[k] = o ? o->m_nPedState : 0;
		}
		PackNpcVeh(ownVehs[nv++], e);
	}
	if(!np && !nv) return;
	// in parts of one datagram of the wire limit, peds first: each entry stands alone, and the host takes a packet only when it was sent after
	// the last, so the parts are stamped a millisecond apart
	static uint8 out[COOP_MAX_PACKET];
	uint32 sentMs = NowMs();
	for(int pi = 0, vi = 0; pi < np || vi < nv; sentMs++){
		NpcHeader h;
		memset(&h, 0, sizeof(h));
		WireHead(h.head, COOP_OWN_MAGIC);
		h.sentMs = sentMs;
		memcpy(out, &h, sizeof(h));	// (its counts are set below: a head packs about the same with any)
		int len;
		if(pi < np){
			memcpy(out + sizeof(h), peds + pi, (np - pi)*sizeof(NpcPed));
			h.nPeds = Max(1, WireFitCount(out, sizeof(h), sizeof(NpcPed), np - pi));
			len = sizeof(h) + h.nPeds*sizeof(NpcPed);
		}else{
			memcpy(out + sizeof(h), ownVehs + vi, (nv - vi)*sizeof(NpcVehWire));
			h.nVehs = Max(1, WireFitCount(out, sizeof(h), sizeof(NpcVehWire), nv - vi));
			len = sizeof(h) + h.nVehs*sizeof(NpcVehWire);
		}
		// the cars that still fit beside the peds of the last ped part
		if(h.nPeds && pi + h.nPeds == np && nv - vi > 0){
			memcpy(out + len, ownVehs + vi, (nv - vi)*sizeof(NpcVehWire));
			h.nVehs = WireFitCount(out, len, sizeof(NpcVehWire), nv - vi);
			len += h.nVehs*sizeof(NpcVehWire);
		}
		memcpy(out, &h, sizeof(h));
		Out(out, len);
		pi += h.nPeds;
		vi += h.nVehs;
	}
}

// guest: a car of mine that blew up goes back once the host has heard of it. Given back in the same frame, the wreck never reached the
// host: its copy stayed whole and the people the host has in it (a side job's targets are never the guest's) lived on
static bool
WreckTold(CVehicle *v)
{
	return v->GetStatus() == STATUS_WRECKED && CTimer::GetTimeInMilliseconds() - v->m_nTimeOfDeath > 500;
}

// guest, each frame: the plan's transfer rules (phase 2: the police). Wanted and driving: a cop car on a chase within 40 m is taken with its
// crew, a cop on foot within 30 m too; given back 3 s after the wanted level is gone, past 60 m, or 3 s dead
static void
OwnRules(void)
{
	CVehicle *predVeh = SafeVehAt(predVehRef);
	if(!guest.guestActive || !FindPlayerPed()) return;
	uint32 now = NowMs();
	int wanted = FindPlayerPed()->m_pWanted ? FindPlayerPed()->m_pWanted->GetWantedLevel() : 0;
	bool calm = CoopCalm(wanted, guest.wantedZeroSince, now);
	CVector me = FindPlayerCoors();
	// a wanted host keeps the cops nearer to it: owned by the guest they would have no AI on the host and only know the guest here
	int hostWanted = haveRemote ? remote.hostWanted : 0;
	CVector hostAt = proxy ? proxy->GetPosition() : WireVec(remote.pedPos);
	// riding in my car the host is never nearer: its rear seat is, to a cop behind us
	if(proxy && predVeh && proxy->bInVehicle && proxy->m_pMyVehicle == predVeh) hostAt = me;
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		if(!m->veh || Predicting(m->veh)) continue;
		float d = (m->veh->GetPosition() - me).Magnitude(), dh = (m->veh->GetPosition() - hostAt).Magnitude();
		// by 5 m, for 2 s before a give-back: no ping-pong between two wanted players
		bool hostTakes = CoopHostTakes(m->hostNearerSince, m->owned && m->autoOwned == 1 && CoopHostNearer(hostWanted, dh, d), now);
		// a crewed police car near a wanted guest is on the chase or about to be (a parked one with no one in it stays the host's)
		bool chasing = m->veh->pDriver && (CopCarModel(m->veh->GetModelIndex()) || IsChaseMission(m->mission));
		// always on: the chase reaches me on my own engine
		if(m->owned && CopCarModel(m->veh->GetModelIndex()) && predVeh && d < 8.0f){
			static uint32 closeSaid[COOP_MIRROR_VEHS];
			if(CoopEveryAt(now, closeSaid[i], 2000)){
				printf("[COOP] owned cop car %d closes to %.1f m on mission %d (my speed %.1f m/s)\n",
					m->id, d, m->veh->AutoPilot.m_nCarMission, predVeh->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S);
			}
		}
		if(coopAudit && m->veh->GetModelIndex() == COOP_MODEL_POLICE && d < 60.0f){
			static uint32 said[COOP_MIRROR_VEHS];
			if(CoopEveryAt(now, said[i], 2000)){
				printf("[COOP] cop car %d %.0f m away: listed mission %d, here %d (status %d, driver %s), owned %d, wanted %d, driving %d\n",
					m->id, d, m->mission, m->veh->AutoPilot.m_nCarMission, m->veh->GetStatus(),
					m->veh->pDriver ? (FindMirrorPed(m->veh->pDriver)
						&& FindMirrorPed(m->veh->pDriver)->owned ? "owned cop" : "a mirror") : "none",
					(int)m->owned, wanted, predVeh != nil);
			}
		}
		if(coopCopsOwned && !m->owned && predVeh && chasing && !m->giveBackUntil && CoopTakeCop(wanted != 0, d, COOP_TAKE_COP_CAR_M, hostWanted, dh)){
			if(RequestOwnVeh(m)){
				m->autoOwned = 1;
				for(int k = 0; k < COOP_VEH_SEATS; k++) if(m->occ[k]){
					MirrorPed *mp = FindMirrorPed(m->occ[k]);
					if(mp && RequestOwn(mp)) mp->autoOwned = 1;
				}
			}
		// traffic I hit: back once it rests or is far, 2 s after the last touch
		}else if(m->owned && m->autoOwned == 3
			&& (((!m->lastTouch || (int32)(now - m->lastTouch) > COOP_OWN_TOUCH_MS)
				&& (m->veh->m_vecMoveSpeed.MagnitudeSqr() < 0.02f*0.02f || d > COOP_GIVE_BACK_M))
				|| d > COOP_GIVE_BACK_FAR_M || WreckTold(m->veh))){
			for(int k = 0; k < COOP_MIRROR_PEDS; k++){
				MirrorPed *mp = &guest.mirrorPeds[k];
				if(mp->ped && mp->owned && mp->autoOwned == 3 && mp->ped->bInVehicle && mp->ped->m_pMyVehicle == m->veh) GiveBackOwn(mp);
			}
			GiveBackOwnVeh(m);
		}else if(m->owned && m->autoOwned == 1 && CoopGiveCopBack(calm, d, WreckTold(m->veh), hostTakes)){
			if(hostTakes) printf("[COOP] owner: cop car %d goes back: the wanted host is nearer to it (%.0f m, me %.0f m)\n", m->id, dh, d);
			// its crew as seated here (the occupant cache is the host's, stale while owned: a crew given back by silence instead)
			for(int k = 0; k < COOP_MIRROR_PEDS; k++){
				MirrorPed *mp = &guest.mirrorPeds[k];
				if(mp->ped && mp->owned && mp->autoOwned && mp->ped->bInVehicle && mp->ped->m_pMyVehicle == m->veh) GiveBackOwn(mp);
			}
			GiveBackOwnVeh(m);
		}
	}
	float mySpeed = predVeh ? predVeh->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S : 0.0f;	// m/s
	CVector fwd = predVeh ? predVeh->GetForward() : CVector(0.0f, 0.0f, 0.0f);
	for(int i = 0; i < COOP_MIRROR_PEDS; i++){
		MirrorPed *m = &guest.mirrorPeds[i];
		if(!m->ped) continue;
		CVector rel = m->ped->GetPosition() - me;
		float d = rel.Magnitude(), dh = (m->ped->GetPosition() - hostAt).Magnitude();
		bool cop = m->ped->m_nPedType == PEDTYPE_COP;
		bool hostTakes = CoopHostTakes(m->hostNearerSince, m->owned && m->autoOwned == 1 && cop && CoopHostNearer(hostWanted, dh, d), now);
		// phase 3: in my car's path (within 30 degrees of its heading: a 60 degree cone), my car moving over 5 m/s: its dive or fall is my engine's
		bool ahead = predVeh && mySpeed > 5.0f && d > 0.1f && DotProduct(rel, fwd) > d*COOP_AHEAD_COS;
		if(coopCopsOwned && !m->owned && cop && !m->ped->bInVehicle && !m->giveBackUntil && !m->ped->DyingOrDead()
			&& CoopTakeCop(wanted != 0, d, COOP_TAKE_COP_M, hostWanted, dh)){
			if(RequestOwn(m)) m->autoOwned = 1;
		}
		else if((coopCopsOwned || !cop) && !m->owned && ahead && d < COOP_TAKE_AHEAD_M && !m->ped->bInVehicle && !m->giveBackUntil && !m->ped->DyingOrDead()){
			if(RequestOwn(m)) m->autoOwned = 2;
		}
		else if(m->owned && m->autoOwned
			&& !(m->ped->bInVehicle && m->ped->m_pMyVehicle && FindMirrorVeh(m->ped->m_pMyVehicle)
				&& FindMirrorVeh(m->ped->m_pMyVehicle)->owned)){
			if(m->ped->DyingOrDead()){
				if(!m->deadSince) m->deadSince = now;
			} else m->deadSince = 0;
			bool dead3 = m->deadSince && (int32)(now - m->deadSince) > 3000;
			bool behind = !predVeh || DotProduct(rel, fwd) < 0.0f;	// passed it (or I got out)
			if(m->autoOwned == 1 && hostTakes)
				printf("[COOP] owner: cop %d goes back: the wanted host is nearer to it (%.0f m, me %.0f m)\n", m->id, dh, d);
			if(m->autoOwned == 1 ? CoopGiveCopBack(calm, d, dead3,
				hostTakes) : ((behind && d > COOP_GIVE_BACK_BEHIND_M && (!m->ownAt || (int32)(now - m->ownAt) > 2000))
				|| d > COOP_GIVE_BACK_M || dead3))
				GiveBackOwn(m);
		}
	}
}

// guest, each frame: my player arrested here, by a cop I own: the host clears my stand-in's wanted level (the engine's own BUSTED flow
// runs here)
static void
WatchOwnArrest(void)
{
	if(!guest.guestActive || !FindPlayerPed()) return;
	bool &was = guest.link.wasArrested;
	bool arrested = FindPlayerPed()->m_nPedState == COOP_PED_ARRESTED;
	if(arrested && !was){
		guest.bustSeq++;
		printf("[COOP] arrested here (by a cop I own): told the host (%u)\n", guest.bustSeq);
	}
	was = arrested;
}

// both sides, each frame: the guest drops what the host did not grant (its list still says owner 0 after 600 ms, or says so again after a
// grant: refused or revoked), the host releases what the guest stopped sending
void
OwnFrame(void)
{
	CVehicle *predVeh = SafeVehAt(predVehRef);
	uint32 now = NowMs();
	SeatedCopTrace(now);
	SendTasks();
	if(isHost){
		ValidateOwned();
		for(int i = 0; i < host.numOwned; i++) if((!host.owned[i].lastState || (int32)(now - host.owned[i].lastState) > 1000)){
			OwnRelease(&host.owned[i], "the guest went silent on it");
			i--;
		}
		// audit: a car given back moves on from where the guest left it; a jump is its path follower putting it back on its road
		// (EDGE-CASES 11)
		if(host.link.released.at && (int32)(now - host.link.released.at) > 2000){
			CVehicle *v = CPools::GetVehicle(host.link.released.ref);
			if(v)
				printf("[COOP] owner: car %d moved %.1f m in the 2 s after its release (status %d, %.1f m/s)\n",
					host.link.released.ref,
					(v->GetPosition() - host.link.released.pos).Magnitude(),
					v->GetStatus(),
					v->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S);
			host.link.released.at = 0;
		}
		return;
	}
	// the give-back's window is over:
	for(int i = 0; i < COOP_MIRROR_PEDS; i++)
		if(guest.mirrorPeds[i].giveBackUntil && (int32)(now - guest.mirrorPeds[i].giveBackUntil) > 0) guest.mirrorPeds[i].giveBackUntil = 0;
	// ... and for cars: else a cop car given back once would never be taken again
	for(int i = 0; i < COOP_MIRROR_VEHS; i++)
		if(guest.mirrorVehs[i].giveBackUntil && (int32)(now - guest.mirrorVehs[i].giveBackUntil) > 0) guest.mirrorVehs[i].giveBackUntil = 0;
	OwnRules();
	WatchOwnArrest();
	// a car this guest owns burns out and blows up here (OwnsCarFire): left undamageable as a mirror, BlowUpCar would return at once and its
	// explosion reward be paid out every frame
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		if(m->veh && m->veh != predVeh) m->veh->bCanBeDamaged = m->owned;
	}
	bool stalled = ListsStalled(now, 1500);	// the host's answer and its lists are late, not gone
	for(int i = 0; i < COOP_MIRROR_PEDS; i++){ MirrorPed *m = &guest.mirrorPeds[i]; if(!m->ped || !m->owned) continue;
		// a seated ped is not in the host's ped list: its car's grant is its crew's
		MirrorVeh *in = m->ped->bInVehicle && m->ped->m_pMyVehicle ? FindMirrorVeh(m->ped->m_pMyVehicle) : nil;
		if(in && in->owned) m->listOwner = in->listOwner;
		// deleted there (a script's clear): a ghost otherwise, an owned mirror never expires
		if(!stalled && m->wasGranted && (!m->seen || (int32)(now - m->seen) > 1500) && !(in && in->owned)){
			printf("[COOP] owner: the host no longer lists ped %d: ownership ends\n", m->id);
			GiveBackOwn(m);
			continue;
		}
		if(!stalled && m->listOwner != 1 && (!m->ownAt || (int32)(now - m->ownAt) > 600)){
			printf("[COOP] owner: the host %s ped %d\n", m->wasGranted ? "took back" : "did not grant", m->id);
			NoteTakenBack(m, now);
			m->giveBackUntil = 0;
			MirrorPedAgain(m);
		}
	}
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		if(!m->veh || !m->owned) continue;
		if(!stalled && m->wasGranted && (!m->seen || (int32)(now - m->seen) > 1500)){
			printf("[COOP] owner: the host no longer lists car %d: ownership ends\n", m->id);
			GiveBackOwnVeh(m);
			continue;
		}
	}
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		if(!m->veh || !m->owned) continue;
		if(!stalled && m->listOwner != 1 && (!m->ownAt || (int32)(now - m->ownAt) > 600)){
			printf("[COOP] owner: the host %s car %d\n", m->wasGranted ? "took back" : "did not grant", m->id);
			NoteTakenBack(m, now);
			m->autoOwned = 0;
			m->giveBackUntil = 0;
			m->veh->AutoPilot.m_nCarMission = MISSION_NONE;
			m->localUntil = NowMs() + 1500;
		}
	}
}

bool
CCoop::OwnsCarFire(CVehicle *v)
{
	// the host's cars blow up there and come as its explosion and wreck; a car the guest owns burns and blows up here (its explosion is the
	// guest's event)
	if(IsGuest()){
		MirrorVeh *m = FindMirrorVeh(v);
		return Predicting(v) || !m || m->owned;
	}
	// the car the guest drives and the cars it owns blow up on the guest (their health reaches 0 here after; the fire shows here from the
	// owned state). A car the guest only rides in is the host's: it never burns out on the guest, and left to it it blew up as the guest got out
	return v != GuestDrives() && !FindOwnedVeh(v);
}

// host: the copy of the guest's car is drawn a moment in the past, the host's cars now, so it touched cars the guest's car never met and the host's
// physics threw them; the guest's game decides its car's crashes with cars and sends the cars it pushed (ApplyPushed). The host's own car still crashes
bool
CCoop::SkipContact(CEntity *a, CEntity *b)
{
	if(coopState != COOP_LINKED) return false;
	if(GameSkipContact(a, b)) return true;
	// guest: two things placed from the host (mirror cars and peds not owned here, the host's avatar) met there, not here. A chasing cop
	// mirror that rammed the host's car copy on this side too would have the copy corrected every frame (a passenger's ride jerking)
	if(!isHost){
		if(!guest.guestActive) return false;
		MirrorVeh *va = a->IsVehicle() ? FindMirrorVeh(a) : nil, *vb = b->IsVehicle() ? FindMirrorVeh(b) : nil;
		MirrorPed *pa = a->IsPed() ? FindMirrorPed(a) : nil, *pb = b->IsPed() ? FindMirrorPed(b) : nil;
		// not the car I drive (a mirror record too): its crashes are mine
		bool ha = (va && !va->owned && !Predicting((CVehicle*)a)) || (pa && !pa->owned) || a == proxy;
		bool hb = (vb && !vb->owned && !Predicting((CVehicle*)b)) || (pb && !pb->owned) || b == proxy;
		return ha && hb;
	}
	// SkipContact is asked before the sector list's touching test: a take-back on every pair in the sector gave a ped back the frame it was
	// granted
	// the host's own car met a thing the guest owns: the host's again, and this contact is the host's physics
	if(a->GetIsTouching(b->GetBoundCentre(), b->GetBoundRadius())
		&& (CCoop::HostTakesBack(a, b, "touched") || CCoop::HostTakesBack(b, a, "touched")))
		return false;
	{	// ownership: two things placed from the guest (its car's copy, cars and peds it owns) met there, not here
		bool ga = FindOwnedVeh(a) || FindOwnedPed(a) || (a->IsVehicle() && CCoop::IsGuestCar((CVehicle*)a)) || a == proxy;
		bool gb = FindOwnedVeh(b) || FindOwnedPed(b) || (b->IsVehicle() && CCoop::IsGuestCar((CVehicle*)b)) || b == proxy;
		if(ga && gb) return true;
	}
	if(a->IsVehicle() && b->IsVehicle()) return SkipCarCrash((CVehicle*)a, (CVehicle*)b);
	if(a->IsVehicle() && b->IsPed()) return SkipPedHit((CVehicle*)a, (CPed*)b);
	if(a->IsPed() && b->IsVehicle()) return SkipPedHit((CVehicle*)b, (CPed*)a);
	return false;
}

// host: peds are run over by the guest's game (GuestRanOver): the copy, drawn late, would hit people the guest's car never touched
// over the vehicle's footprint (its collision box seen from above, 0.3 m round it)
bool
OverFootprint(CVehicle *v, CPed *p)
{
	CVector l = Multiply3x3(p->GetPosition() - v->GetPosition(), v->GetMatrix());	// in the vehicle's frame
	const auto &bb = v->GetColModel()->boundingBox;
	return l.x > bb.min.x - 0.3f && l.x < bb.max.x + 0.3f && l.y > bb.min.y - 0.3f && l.y < bb.max.y + 0.3f;
}

// a ped DeckWatch saw standing on this vehicle, still over it: it rides the deck, nobody runs it over
static bool
OnDeck(CVehicle *v, CPed *p)
{
	int pr = CPools::GetPedRef(p), vr = CPools::GetVehicleRef(v);
	for(int i = 0; i < ARRAY_SIZE(host.link.deck); i++)
		if(host.link.deck[i].ped == pr && host.link.deck[i].veh == vr) return OverFootprint(v, p);
	return false;
}

bool
CCoop::SkipPedHit(CVehicle *v, CPed *p)
{
	if(!(IsGuestCar(v) && v->pDriver == proxy && !p->IsPlayer() && p != proxy)) return false;
	// mission peds standing on a boat's deck are free bodies; with the guest at the wheel this skip would take the deck from under them on
	// the host and they would fall into the water and drown. A ped standing on the copy rides it: its contact stays.
	if(OnDeck(v, p)){
		// always on
		if(CoopEvery(host.link.deckSkipSaid, 2000)){
			printf("[COOP] ped %d stands on the deck of the guest's car %d (model %d): its contact kept\n",
				CPools::GetPedRef(p), HandleOfVehicle(v), v->GetModelIndex());
		}
		return false;
	}
	// a copy standing or creeping runs nobody over (nor does the guest's car, GuestRanOver): its contact stays, so peds walk round it and a
	// cop arrests its riders at the door as
	// the exe does (skipped, a cop walked through the car to the driver)
	if(v->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S < COOP_RUNOVER_MIN_MS) return false;
	return true;
}

bool
CCoop::SkipCarCrash(CVehicle *a, CVehicle *b)
{
	CVehicle *g = IsGuestCar(a) ? a : IsGuestCar(b) ? b : nil;
	if(!g || g->pDriver != proxy) return false;	// only while the guest drives it
	CVehicle *o = g == a ? b : a;
	CPed *hp = CCoop::RealHostPed();
	if(hp && hp->bInVehicle && hp->m_pMyVehicle == o) return false;
	if(CCoop::ChasingCar(o)){	// a cop ramming or blocking the guest: this side's physics decides that contact (see ChasingCar)
		// said once a second per car (two cops taking turns would print every frame)
		static int32 saidId[8];
		static uint32 saidAt[8];
		static int saidNext;
		int id = HandleOfVehicle(o), k = 0;
		while(k < (int)ARRAY_SIZE(saidId) && saidId[k] != id) k++;
		if(k == (int)ARRAY_SIZE(saidId)){
			k = saidNext;
			saidNext = (saidNext + 1) % (int)ARRAY_SIZE(saidId);
			saidId[k] = id;
			saidAt[k] = 0;
		}
		// always on
		if(CoopEvery(saidAt[k], 1000)){
			printf("[COOP] cop car %d rams the copy of the guest's car here (mission %d)\n", id, o->AutoPilot.m_nCarMission);
		}
		return false;
	}
	// the dents come from the guest too (EV_CONTACT): by the time the copy here touches a car, that car already moves as the guest's crash
	// left it, no impact to count
	return true;
}

// host: the host player hits or its car touches a ped or car the guest owns: the host takes it back (the plan's rule: an entity the host
// is interacting with is the host's), with the 2 s cooldown against a tug of war; the hit itself goes on here as the host's own
bool
CCoop::HostTakesBack(CEntity *victim, CEntity *by, const char *how)
{
	if(!isHost || !victim || !by || !host.numOwned) return false;
	CPed *hp = CCoop::RealHostPed();
	// the car the host drives, not one it rides in (the guest's: as passenger the host would take back every ped the guest's car touched,
	// and no run-over would ever reach the host as the guest's crime)
	bool byHost = by == hp || (hp && hp->bInVehicle && by == hp->m_pMyVehicle && hp->m_pMyVehicle->pDriver == hp);
	if(!byHost) return false;
	// a touch counts only from the car the host drives: the host player standing by a cop the guest had taken touched it (bound spheres)
	// every frame, and the cop would be granted and taken back ten times a second and run its AI on neither side
	if(by == hp && how[0] == 't') return false;
	// the RC car made for the guest is the guest's to drive whatever the host's car does to it (made beside the host's van, it would be
	// taken back the moment it came)
	if(victim->IsVehicle() && CCoop::IsGuestRc((CVehicle*)victim)) return false;
	CoopHost::OwnedEnt *o = victim->IsVehicle() ? FindOwnedVeh(victim) : FindOwnedPed(victim);
	if(!o) return false;
	char why[64];
	snprintf(why, sizeof(why), "the host %s it", how);
	OwnTakeBack(o, why);
	if(victim->IsVehicle())	// its crew with it: left owned, the host's driver had no AI (no flight, no getting out) and could not be jacked
		for(int i = host.numOwned - 1; i >= 0; i--){
			CoopHost::OwnedEnt *c = &host.owned[i];
			if(!c->isVeh && c->pm.ped && c->pm.ped->bInVehicle && c->pm.ped->m_pMyVehicle == victim)
				OwnTakeBack(c, "its car went back to the host");
		}
	return true;
}
