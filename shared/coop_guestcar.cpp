// A vehicle another mod made in the guest's game (a trainer's spawned car). The host owns the world, so the guest reports it (EV_GUEST_CAR,
// behind COOP_FEAT_GUEST_CAR), the host makes the real one there and answers with its handle, and the guest's vehicle becomes the mirror of
// that one with the guest still in its seat. From then on it is a car like any other.
#include "coop_internal.h"
#include "coop_multi.h"

#define COOP_GUESTCAR_NEAR_M 30.0f	// one nobody sits in is reported this near to the guest
#define COOP_GUESTCAR_SETTLE_MS 1000	// ... once it has stood there this long (its mod may still seat the player, or move it)
#define COOP_GUESTCAR_WAIT_MS 10000	// no answer by then: left alone; the host's model load gives up a little sooner
#define COOP_GUESTCAR_LOAD_MS 8000
#define COOP_GUESTCAR_SAME_M 10.0f	// a listed car of the model this near to the reported place is taken for the host's new one
#define COOP_GUESTCAR_POOL_FREE 8	// slots left free in the vehicle pool, as FindOrMakeMirrorVeh does
#define COOP_GUESTCAR_MAX 16	// vehicles made for one guest that still exist: no more past these
#define COOP_GUESTCAR_TOP_M 2000.0f	// a height past this, up or down, is no place in the game
#define COOP_GUESTCAR_REFUSED 16	// vehicles remembered as not to be reported again
#define COOP_GUESTCAR_HEADING 10000.0f	// EvGuestCar.heading: radians times this

// guest: what is asked for now (one at a time) and what stays its own
static struct {
	uint32 enteredAt;	// the link this is of (guest.enteredAt)
	int32 asked;	// the vehicle the host was told of (its handle here), 0 none
	uint32 askedAt;
	CVector askedPos;
	int askedModel;
	int32 watched;	// the one nobody sits in that is looked at, and since when
	uint32 watchedAt;
	int32 refused[COOP_GUESTCAR_REFUSED];	// a ring
	int refusedNext;
} mine;

// host: the vehicle this guest reported, until its model is loaded
static struct {
	bool wanted;
	uint32 linkedAt;	// the link it is of (coopLink.linkedAt)
	uint32 since;
	EvGuestCar car;
	int32 made[COOP_GUESTCAR_MAX];	// the handles of those made for it: a slot is free again once its vehicle is gone
} order;

static void
SendGuestCar(const EvGuestCar &c)
{
	CoopEvent e = {};
	e.kind = EV_GUEST_CAR;
	static_assert(sizeof(EvGuestCar) <= sizeof(CoopEvent) - offsetof(CoopEvent, hit), "a guest car fits an event");
	memcpy(&e.hit, &c, sizeof(c));
	QueueEvent(e);
}

// ---------------------------------------------------------------- guest
static void
Refuse(int32 ref)
{
	mine.refused[mine.refusedNext++ % COOP_GUESTCAR_REFUSED] = ref;
}

static bool
IsRefused(int32 ref)
{
	for(int i = 0; i < COOP_GUESTCAR_REFUSED; i++) if(mine.refused[i] == ref) return true;
	return false;
}

// a whole vehicle of this game's own that no script or AI uses: not a mirror, not an RC toy, nobody but the player in it
static bool
IsOwnVehicle(CVehicle *v)
{
	if(!(v->IsCar() || v->IsBike() || v->IsBoat()) || v->GetStatus() == STATUS_WRECKED || FindMirrorVeh(v)) return false;
	if(!v->m_rwObject || !v->bIsVisible || !v->bUsesCollision || v->bRemoveFromWorld) return false;
	if(v == CWorld::Players[0].m_pRemoteVehicle || CoopRcEndHolds(v)) return false;
	return !v->pDriver || v->pDriver == FindPlayerPed();
}

// the one to report now: the player's at once, else the first near one that nobody has touched for a moment
static CVehicle*
VehicleToReport(void)
{
	CVehicle *own = FindPlayerVehicle();
	if(own && IsOwnVehicle(own) && !IsRefused(CPools::GetVehicleRef(own))) return own;
	CVehicle *found = nil;
	ForEachVehicle([&](CVehicle *v){
		if(found || v == own || v->pDriver || !IsOwnVehicle(v) || IsRefused(CPools::GetVehicleRef(v))) return;
		if((v->GetPosition() - FindPlayerCoors()).MagnitudeSqr() < COOP_GUESTCAR_NEAR_M*COOP_GUESTCAR_NEAR_M) found = v;
	});
	int32 ref = found ? CPools::GetVehicleRef(found) : 0;
	if(ref != mine.watched){
		mine.watched = ref;
		mine.watchedAt = NowMs();
	}
	return found && !CoopWithin(NowMs(), mine.watchedAt, COOP_GUESTCAR_SETTLE_MS) ? found : nil;
}

// guest, each frame before GuestOwnCar
void
GuestCarReport(void)
{
	if(!guest.guestActive || !FindPlayerPed() || !(WireCommon() & COOP_FEAT_GUEST_CAR)) return;
	if(mine.enteredAt != guest.enteredAt){
		memset((void*)&mine, 0, sizeof(mine));
		mine.enteredAt = guest.enteredAt;
	}
	if(mine.asked){
		if(CoopWithin(NowMs(), mine.askedAt, COOP_GUESTCAR_WAIT_MS)) return;
		printf("[COOP] guest car: no answer for my vehicle (model %d): it stays mine alone\n", mine.askedModel);
		Refuse(mine.asked);
		mine.asked = 0;
	}
	CVehicle *v = VehicleToReport();
	if(!v) return;
	const CVector &at = v->GetPosition();
	EvGuestCar c = {};
	c.token = CPools::GetVehicleRef(v);
	c.made = -1;
	c.pos[0] = at.x;
	c.pos[1] = at.y;
	c.pos[2] = at.z;
	c.model = (int16)v->GetModelIndex();
	c.colours[0] = v->m_currentColour1;
	c.colours[1] = v->m_currentColour2;
	c.extras[0] = v->m_aExtras[0];
	c.extras[1] = v->m_aExtras[1];
	c.heading = (int16)(v->GetForward().Heading()*COOP_GUESTCAR_HEADING);
	mine.asked = c.token;
	mine.askedAt = NowMs();
	mine.askedPos = at;
	mine.askedModel = c.model;
	SendGuestCar(c);
	printf("[COOP] guest car: a mod made a vehicle here (model %d at %.1f %.1f %.1f): the host is asked for it\n", c.model, at.x, at.y, at.z);
}

// guest: a listed vehicle is likely the one the host just made for mine: no copy of it until the answer is here
bool
GuestCarAwaited(int model, const CVector &pos)
{
	return mine.asked && mine.enteredAt == guest.enteredAt && model == mine.askedModel
		&& (pos - mine.askedPos).MagnitudeSqr() < COOP_GUESTCAR_SAME_M*COOP_GUESTCAR_SAME_M;
}

// guest: the host's answer: my vehicle is the mirror of the host's from now on
static void
AdoptVehicle(const EvGuestCar &c)
{
	if(c.token != mine.asked) return;	// too late, or an answer of an older link
	mine.asked = 0;
	CVehicle *v = SafeVehAt(c.token);
	if(c.made < 0){
		printf("[COOP] guest car: the host could not make my vehicle (model %d): it stays mine alone\n", c.model);
		Refuse(c.token);
		return;
	}
	if(!v || v->GetModelIndex() != c.model || v->GetStatus() == STATUS_WRECKED || FindMirrorVeh(v)) return;	// the host's one stands there as any car
	MirrorVeh *m = nil;
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *k = &guest.mirrorVehs[i];
		if(k->veh && k->id == c.made) DeleteMirrorVeh(k);
		if(!k->veh && !m) m = k;
	}
	if(!m){
		printf("[COOP] guest car: no free mirror for my vehicle (model %d)\n", c.model);
		Refuse(c.token);
		return;
	}
	memset((void*)m, 0, sizeof(*m));
	m->id = c.made;
	m->model = c.model;
	m->veh = v;
	m->vehRef = c.token;
	m->seen = NowMs();
	m->pos = v->GetPosition();
	m->posTime = NowMs();
	PackMatrix9(m->mat, v->GetMatrix());
	// as MakeVehicle leaves a mirror; GuestOwnCar gives the driver's its physics back
	v->VehicleCreatedBy = MISSION_VEHICLE;
	v->m_nDoorLock = CARLOCK_UNLOCKED;
	v->bAffectedByGravity = false;
	v->bHasBeenOwnedByPlayer = true;
	v->bCanBeDamaged = false;
	printf("[COOP] guest car: my vehicle (model %d) is the host's car %d now%s\n", c.model, c.made, v == FindPlayerVehicle() ? ", I sit in it" : "");
}

// ---------------------------------------------------------------- host
static bool
OrderIsSane(const EvGuestCar &c)
{
	if(c.model < 0 || c.model >= MODELINFOSIZE || !CoopFinite(c.pos, 3) || !CoopOnMap(c.pos[0], c.pos[1])) return false;
	if(Abs(c.pos[2]) > COOP_GUESTCAR_TOP_M) return false;
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(c.model);
	if(!mi || mi->GetModelType() != MITYPE_VEHICLE) return false;
	int type = ((CVehicleModelInfo*)mi)->m_vehicleType;	// never a train, plane or police heli: the guest reports none (IsOwnVehicle)
	return type == VEHICLE_TYPE_CAR || type == VEHICLE_TYPE_BOAT || type == VEHICLE_TYPE_BIKE;
}

// a place to note one more vehicle for this guest, nil when it has its fill
static int32*
FreeMadeSlot(void)
{
	for(int i = 0; i < COOP_GUESTCAR_MAX; i++) if(!SafeVehAt(order.made[i])) return &order.made[i];
	return nil;
}

static void
Answer(int32 handle)
{
	order.wanted = false;
	order.car.made = handle;
	SendGuestCar(order.car);
}

// host, each frame for each guest: the vehicle it reported is made once its model is here
void
HostGuestCarFrame(void)
{
	if(!order.wanted) return;
	if(order.linkedAt != coopLink.linkedAt){	// reported over a link that is gone
		order.wanted = false;
		return;
	}
	const EvGuestCar &c = order.car;
	CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
	int32 *slot = FreeMadeSlot();
	if(!slot || !OrderIsSane(c) || vp->GetNoOfUsedSpaces() > vp->GetSize() - COOP_GUESTCAR_POOL_FREE
		|| !CoopWithin(NowMs(), order.since, COOP_GUESTCAR_LOAD_MS)){
		printf("[COOP] guest car: not made (model %d, %d of %d vehicles)\n", c.model, vp->GetNoOfUsedSpaces(), vp->GetSize());
		Answer(-1);
		return;
	}
	if(!CStreaming::HasModelLoaded(c.model) || !CModelInfo::GetModelInfo(c.model)->GetRwObject()){
		CStreaming::RequestModel(c.model, STREAMFLAGS_PRIORITY);
		return;
	}
	// the population's to remove once nobody is near, like any car a player left; a real one, not a mirror
	CVehicle *v = MakeVehicle(c.model, c.extras[0], c.extras[1], RANDOM_VEHICLE);
	CWorld::Remove(v);
	v->SetPosition(WireVec(c.pos));
	v->SetHeading(c.heading/COOP_GUESTCAR_HEADING);
	SetColours(v, c.colours[0] | c.colours[1] << 8);
	v->bIsLocked = false;
	v->bAffectedByGravity = true;
	v->bCanBeDamaged = true;
	v->bEngineOn = false;
	CWorld::Add(v);
	int32 handle = vp->GetIndex(v);
	*slot = handle;
	printf("[COOP] guest car: vehicle %d (model %d) made at %.1f %.1f %.1f for the guest's\n", handle, c.model, c.pos[0], c.pos[1], c.pos[2]);
	Answer(handle);
}

void
ApplyGuestCarEvent(const CoopEvent &e)
{
	EvGuestCar c;
	memcpy(&c, &e.hit, sizeof(c));
	if(!isHost){
		AdoptVehicle(c);
		return;
	}
	order.car = c;
	order.wanted = true;
	order.linkedAt = coopLink.linkedAt;
	order.since = NowMs();
}
