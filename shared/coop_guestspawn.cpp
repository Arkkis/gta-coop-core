// Objects and peds a mod makes in the guest's game (a trainer such as ZMenu). The host owns the world, so the guest reports each one and
// the host makes the real one there, as with its vehicles (coop_guestcar.cpp). The guest keeps its own: an object's pose goes to the host
// as the mod moves it, and a ped becomes the guest's copy of the host's ped, owned by the guest from the start (coop_ownership.cpp), so
// the orders the mod gave it (follow me, attack) go on running here
#include "coop_internal.h"
#include "coop_multi.h"

#define COOP_SPAWN_ASK_MS 10000	// an unanswered report is given up: longer than the host's own wait for the model
#define COOP_SPAWN_LOAD_MS 8000	// the host's wait for the model
#define COOP_SPAWN_NEAR_M 10.0f	// a list entry of the reported model this near is the reported one, its answer still on the way
#define COOP_SPAWN_GONE_MS 3000	// a removed one stays in the host's lists for a round trip
#define COOP_SPAWN_SETTLE_MS 200	// a mod gives a ped its weapon and orders after making it
#define COOP_SPAWN_POSE_MS 100	// between an object's poses
#define COOP_SPAWN_MOVED_M 0.02f
#define COOP_SPAWN_TURNED 0.0005f	// 1 - the cosine between two of its axes
#define COOP_SPAWN_BODY_MS 3000	// a dead ped goes back to the host after its fall
#define COOP_SPAWN_TOP_M 2000.0f
#define COOP_EMPTY_COL_M 1.0f	// an empty collision model's sphere: about the size of the car parts that lack one
#define COOP_SPAWN_POOL_ROOM 12	// slots left for the engine's own
#define COOP_SPAWN_OBJS 64	// objects made for one guest that still exist: no more past these
#define COOP_SPAWN_PEDS 32
#define COOP_SPAWN_PEDS_MADE 16	// peds made for one guest that still exist
#define COOP_SPAWN_KNOWN 1024	// at least the object pools' size
#define COOP_TURN_UNIT 32767.0f
#define COOP_HEADING_UNIT 10000.0f

// guest: one the mod made
struct GuestSpawn {
	int32 ref;	// its handle here, 0: a free entry
	int32 made;	// the host's handle, -1 before its answer
	int32 model;
	uint32 firstSeen, askedAt, sentAt, deadAt, goneAt;
	bool refused, wasMine, givenBack;
	CVector pos, right, forward;	// as last sent
};
static struct {
	uint32 enteredAt;	// the guest's entry it belongs to
	int32 known[COOP_SPAWN_KNOWN];	// the objects this game had on entering: its own, not a mod's
	int numKnown;
	GuestSpawn objs[COOP_SPAWN_OBJS];
	GuestSpawn peds[COOP_SPAWN_PEDS];
} mine;

// host: what this guest's reports asked for, and what was made of them
static struct {
	bool wantObj, wantPed;
	uint32 objSince, pedSince;
	EvGuestObj obj;
	EvGuestPed ped;
	int32 made[COOP_SPAWN_OBJS];
	int32 madeModel[COOP_SPAWN_OBJS];
	int32 madePeds[COOP_SPAWN_PEDS_MADE];	// 0: a free entry
} order;

template<typename T> static void
SendSpawn(int kind, const T &body)
{
	static_assert(sizeof(T) <= sizeof(CoopEvent) - offsetof(CoopEvent, hit), "a spawn event outgrew its room");
	CoopEvent e = {};
	e.kind = kind;
	memcpy(&e.hit, &body, sizeof(body));
	QueueEvent(e);
}

static void
SendGone(int32 made, int32 model, bool isPed)
{
	EvGuestGone g = {};
	g.made = made;
	g.model = model;
	g.isPed = isPed;
	SendSpawn(EV_GUEST_GONE, g);
	printf("[COOP] guest spawn: %s %d (model %d) was removed here: the host's goes too\n", isPed ? "ped" : "object", made, model);
}

// a rotation as a quaternion's x, y and z (w made not negative) and back; the matrix's nine floats are its right, forward and up axes
static void
PackTurn(int16 *turn, const float *m)
{
	float q[4];	// w x y z
	float diag[4] = { m[0] + m[4] + m[8], m[0] - m[4] - m[8], m[4] - m[0] - m[8], m[8] - m[0] - m[4] };
	int big = 0;
	for(int i = 1; i < 4; i++) if(diag[i] > diag[big]) big = i;
	float root = Sqrt(Max(diag[big] + 1.0f, 0.0001f))*0.5f, part = 0.25f/root;
	float wx = m[5] - m[7], wy = m[6] - m[2], wz = m[1] - m[3], xy = m[1] + m[3], xz = m[6] + m[2], yz = m[5] + m[7];
	float rows[4][4] = { { 0.0f, wx, wy, wz }, { wx, 0.0f, xy, xz }, { wy, xy, 0.0f, yz }, { wz, xz, yz, 0.0f } };
	for(int i = 0; i < 4; i++) q[i] = i == big ? root : rows[big][i]*part;
	float sign = q[0] < 0.0f ? -1.0f : 1.0f;
	for(int i = 0; i < 3; i++) turn[i] = (int16)(Clamp(q[i + 1]*sign, -1.0f, 1.0f)*COOP_TURN_UNIT);
}

static void
UnpackTurn(float *m, const int16 *turn)
{
	float x = turn[0]/COOP_TURN_UNIT, y = turn[1]/COOP_TURN_UNIT, z = turn[2]/COOP_TURN_UNIT;
	float w = Sqrt(Max(1.0f - x*x - y*y - z*z, 0.0f));
	float size = Sqrt(w*w + x*x + y*y + z*z);	// above 1 only in a broken packet
	x /= size;
	y /= size;
	z /= size;
	w /= size;
	float axes[9] = { 1.0f - 2.0f*(y*y + z*z), 2.0f*(x*y + w*z), 2.0f*(x*z - w*y), 2.0f*(x*y - w*z), 1.0f - 2.0f*(x*x + z*z),
		2.0f*(y*z + w*x), 2.0f*(x*z + w*y), 2.0f*(y*z - w*x), 1.0f - 2.0f*(x*x + y*y) };
	memcpy(m, axes, sizeof(axes));
}

static GuestSpawn *
FindSpawn(GuestSpawn *list, int size, int32 ref)
{
	for(int i = 0; i < size; i++) if(list[i].ref == ref) return &list[i];
	return nil;
}

// the list's one report on its way, nil when there is none
static GuestSpawn *
Asked(GuestSpawn *list, int size)
{
	for(int i = 0; i < size; i++)
		if(list[i].ref && list[i].made < 0 && !list[i].refused && list[i].askedAt && CoopWithin(NowMs(), list[i].askedAt, COOP_SPAWN_ASK_MS))
			return &list[i];
	return nil;
}

// guest: the host's list entry is one the mod made here, or removed here a moment ago: no copy of it is made
static bool
IsMineListed(GuestSpawn *list, int size, int32 id, int model, const CVector &pos)
{
	if(mine.enteredAt != guest.enteredAt) return false;
	for(int i = 0; i < size; i++) if(list[i].ref && list[i].made >= 0 && list[i].made == id && list[i].model == model) return true;
	GuestSpawn *asked = Asked(list, size);
	return asked && asked->model == model && (asked->pos - pos).MagnitudeSqr() < COOP_SPAWN_NEAR_M*COOP_SPAWN_NEAR_M;
}

bool
GuestSpawnedObjListed(int32 id, int model, const CVector &pos)
{
	return IsMineListed(mine.objs, COOP_SPAWN_OBJS, id, model, pos);
}

bool
GuestSpawnedPedListed(int32 id, int model, const CVector &pos)
{
	return IsMineListed(mine.peds, COOP_SPAWN_PEDS, id, model, pos);
}

static bool
IsKnownObj(int32 ref)
{
	for(int k = 0; k < mine.numKnown; k++) if(mine.known[k] == ref) return true;
	return false;
}

// guest: an object of this game that no list entry stands for is a mod's when it was not here on entering, reported yet or not
bool
IsGuestSpawnedObj(CObject *o)
{
	return mine.enteredAt && mine.enteredAt == guest.enteredAt && !IsKnownObj(CPools::GetObjectRef(o));
}

static GuestSpawn *
AddSpawn(GuestSpawn *list, int size, int32 ref, int model)
{
	GuestSpawn *s = FindSpawn(list, size, 0);
	if(!s) return nil;
	memset(s, 0, sizeof(*s));
	s->ref = ref;
	s->made = -1;
	s->model = model;
	s->firstSeen = NowMs();
	return s;
}

static bool
IsMirrorObj(CObject *o)
{
	for(int k = 0; k < COOP_WORLD_MAX_OBJS; k++) if(guest.mirrorObjs[k].obj == o) return true;
	return false;
}

static void
NoteOwnObjects(void)
{
	CObjectPool *pool = CPools::GetObjectPool();
	mine.numKnown = 0;
	for(int i = 0; i < pool->GetSize() && mine.numKnown < COOP_SPAWN_KNOWN; i++){
		CObject *o = pool->GetSlot(i);
		if(o && o->ObjectCreatedBy == MISSION_OBJECT) mine.known[mine.numKnown++] = CPools::GetObjectRef(o);
	}
}

static void
FindNewObjects(void)
{
	CObjectPool *pool = CPools::GetObjectPool();
	for(int i = 0; i < pool->GetSize(); i++){
		CObject *o = pool->GetSlot(i);
		if(!o || o->ObjectCreatedBy != MISSION_OBJECT || o->bIsPickup || !o->bIsVisible || InFlight(o)) continue;
		if(CoopIsCraneHook(o) || IsMirrorObj(o)) continue;
		int32 ref = CPools::GetObjectRef(o);
		if(!IsKnownObj(ref) && !FindSpawn(mine.objs, COOP_SPAWN_OBJS, ref)) AddSpawn(mine.objs, COOP_SPAWN_OBJS, ref, o->GetModelIndex());
	}
}

static void
SendObject(GuestSpawn *s, CObject *o)
{
	EvGuestObj b = {};
	b.token = s->ref;
	b.made = s->made;
	b.model = s->model;
	float mat[9];
	PackMatrix9(mat, o->GetMatrix());
	PackTurn(b.turn, mat);
	PackVec(b.pos, o->GetPosition());
	s->pos = o->GetPosition();
	s->right = o->GetRight();
	s->forward = o->GetForward();
	s->sentAt = NowMs();
	SendSpawn(EV_GUEST_OBJ, b);
}

static void
ObjectFrame(GuestSpawn *s)
{
	uint32 now = NowMs();
	CObject *o = CPools::GetObjectPool()->GetAt(s->ref);
	if(!o){
		if(s->made >= 0 && !s->goneAt){
			s->goneAt = now;
			SendGone(s->made, s->model, false);
		}
		// removed before the host's answer: that says which one goes
		bool waiting = s->goneAt ? CoopWithin(now, s->goneAt, COOP_SPAWN_GONE_MS)
			: s->askedAt && !s->refused && CoopWithin(now, s->askedAt, COOP_SPAWN_ASK_MS);
		if(!waiting) s->ref = 0;
		return;
	}
	if(s->refused) return;
	if(s->made < 0){
		if(s->askedAt && !CoopWithin(now, s->askedAt, COOP_SPAWN_ASK_MS)) s->refused = true;
		if(s->askedAt || Asked(mine.objs, COOP_SPAWN_OBJS)) return;
		s->askedAt = now;
		SendObject(s, o);
		printf("[COOP] guest spawn: object model %d made here by a mod: the host is asked for it\n", s->model);
		return;
	}
	bool moved = (o->GetPosition() - s->pos).MagnitudeSqr() > COOP_SPAWN_MOVED_M*COOP_SPAWN_MOVED_M
		|| DotProduct(o->GetRight(), s->right) < 1.0f - COOP_SPAWN_TURNED || DotProduct(o->GetForward(), s->forward) < 1.0f - COOP_SPAWN_TURNED;
	if(moved && !CoopWithin(now, s->sentAt, COOP_SPAWN_POSE_MS)) SendObject(s, o);
}

static MirrorPed *
MirrorOf(CPed *ped)
{
	for(int k = 0; k < COOP_MIRROR_PEDS; k++) if(guest.mirrorPeds[k].ped == ped) return &guest.mirrorPeds[k];
	return nil;
}

// entering the host's world left only the player and the other players' avatars here: any other ped that is no copy is a mod's
static void
FindNewPeds(void)
{
	CPedPool *pool = CPools::GetPedPool();
	for(int i = 0; i < pool->GetSize(); i++){
		CPed *p = pool->GetSlot(i);
		if(!p || p == proxy || p->IsPlayer() || CoopMultiIsProxy(p) || p->bInVehicle || p->DyingOrDead() || MirrorOf(p)) continue;
		int32 ref = CPools::GetPedRef(p);
		if(!FindSpawn(mine.peds, COOP_SPAWN_PEDS, ref)) AddSpawn(mine.peds, COOP_SPAWN_PEDS, ref, p->GetModelIndex());
	}
}

static void
AskForPed(GuestSpawn *s, CPed *p)
{
	EvGuestPed b = {};
	b.token = s->ref;
	b.made = -1;
	b.model = s->model;
	b.heading = (int16)(CGeneral::LimitRadianAngle(p->m_fRotationCur)*COOP_HEADING_UNIT);
	b.health = (int16)Clamp(p->m_fHealth, 1.0f, 32000.0f);
	b.weapon = p->GetWeapon()->m_eWeaponType;
	b.type = p->m_nPedType;
	PackVec(b.pos, p->GetPosition());
	s->pos = p->GetPosition();
	s->askedAt = NowMs();
	SendSpawn(EV_GUEST_PED, b);
	printf("[COOP] guest spawn: ped model %d (weapon %d) made here by a mod: the host is asked for it\n", s->model, b.weapon);
}

static void
PedFrame(GuestSpawn *s)
{
	uint32 now = NowMs();
	CPed *p = CPools::GetPed(s->ref);
	if(!p){
		if(s->made >= 0 && s->wasMine && !s->goneAt){
			s->goneAt = now;
			SendGone(s->made, s->model, true);
		}
		bool waiting = s->goneAt ? CoopWithin(now, s->goneAt, COOP_SPAWN_GONE_MS)
			: s->made < 0 && s->askedAt && !s->refused && CoopWithin(now, s->askedAt, COOP_SPAWN_ASK_MS);
		if(!waiting) s->ref = 0;
		return;
	}
	if(s->refused) return;
	if(s->made < 0){
		if(s->askedAt && !CoopWithin(now, s->askedAt, COOP_SPAWN_ASK_MS)) s->refused = true;
		if(s->askedAt || p->bInVehicle || CoopWithin(now, s->firstSeen, COOP_SPAWN_SETTLE_MS) || Asked(mine.peds, COOP_SPAWN_PEDS)) return;
		AskForPed(s, p);
		return;
	}
	MirrorPed *m = MirrorOf(p);
	s->wasMine = m && m->owned;
	if(!s->wasMine || !p->DyingOrDead()) return;
	if(!s->deadAt) s->deadAt = now;
	if(!s->givenBack && !CoopWithin(now, s->deadAt, COOP_SPAWN_BODY_MS)){
		s->givenBack = true;
		GiveBackSpawnedPed(m);
	}
}

// guest, linked, each frame
void
GuestSpawnReport(void)
{
	if(!guest.guestActive || !FindPlayerPed() || !(WireCommon() & COOP_FEAT_GUEST_SPAWN)) return;
	if(mine.enteredAt != guest.enteredAt){
		memset(&mine, 0, sizeof(mine));
		mine.enteredAt = guest.enteredAt;
		NoteOwnObjects();
	}
	FindNewObjects();
	FindNewPeds();
	for(int i = 0; i < COOP_SPAWN_OBJS; i++) if(mine.objs[i].ref) ObjectFrame(&mine.objs[i]);
	for(int i = 0; i < COOP_SPAWN_PEDS; i++) if(mine.peds[i].ref) PedFrame(&mine.peds[i]);
}

// guest: the host's answer for an object or a ped
static GuestSpawn *
TakeAnswer(GuestSpawn *list, int size, int32 token, int32 made, bool isPed)
{
	GuestSpawn *s = token ? FindSpawn(list, size, token) : nil;
	if(!s || s->made >= 0) return nil;
	if(made < 0){
		s->refused = true;
		printf("[COOP] guest spawn: the host could not make %s model %d: it stays in this game only\n", isPed ? "ped" : "object", s->model);
		return nil;
	}
	s->made = made;
	s->refused = false;
	printf("[COOP] guest spawn: %s model %d is %d on the host\n", isPed ? "ped" : "object", s->model, made);
	return s;
}

static void
PedAnswered(const EvGuestPed &b)
{
	GuestSpawn *s = TakeAnswer(mine.peds, COOP_SPAWN_PEDS, b.token, b.made, true);
	if(!s) return;
	CPed *p = CPools::GetPed(s->ref);
	if(!p){	// the mod removed it meanwhile
		s->wasMine = true;
		return;
	}
	if(MirrorPed *copy = FindMirrorPedById(b.made)) ReleaseMirrorPed(copy);
	for(int k = 0; k < COOP_MIRROR_PEDS; k++){
		MirrorPed *m = &guest.mirrorPeds[k];
		if(m->ped) continue;
		memset(m, 0, sizeof(*m));
		m->id = b.made;
		m->ped = p;
		m->pedRef = s->ref;
		m->seen = NowMs();
		m->weapon = p->GetWeapon()->m_eWeaponType;
		m->listPos = p->GetPosition();
		OwnSpawnedPed(m);
		s->wasMine = true;
		return;
	}
	s->ref = 0;	// no room for one more copy: the host's ped shows up when there is
	CPopulation::RemovePed(p);
}

static bool
SpawnModelOK(int model, int type)
{
	CBaseModelInfo *mi = model >= 0 && model < MODELINFOSIZE ? CModelInfo::GetModelInfo(model) : nil;
	if(!mi || mi->GetModelType() != type) return false;
	// a special-character slot nothing was loaded into: asking for it can hang the streamer (MirrorPedFor)
	return model < COOP_MODEL_SPECIAL01 || model >= COOP_MODEL_SPECIAL01 + COOP_SPECIAL_SLOTS || mi->GetModelName()[0];
}

// The engine looks at an object's collision model without asking whether there is one, and a few models have none (VC's wheel_rim): an object
// of one, which a mod's menu offers like any other, stopped the game. The object cannot be refused either: a mod uses the handle at once.
// The empty one has no shape: nothing hits the object. Its sphere is what the engine draws and places the object by.
static CColModel emptyCol;	// all 0: no spheres, boxes or triangles
void
GiveCollision(int model)
{
	CBaseModelInfo *mi = model >= 0 && model < MODELINFOSIZE ? CModelInfo::GetModelInfo(model) : nil;
	if(!mi || mi->GetColModel() || mi->GetModelType() == MITYPE_VEHICLE || mi->GetModelType() == MITYPE_PED) return;
	emptyCol.boundingSphere.radius = COOP_EMPTY_COL_M;
	mi->SetColModel(&emptyCol);
	printf("[COOP] model %d (%s) has no collision model: given an empty one\n", model, mi->GetModelName());
}

static bool
SpawnPlaceOK(const float *pos)
{
	return CoopFinite(pos, 3) && CoopOnMap(pos[0], pos[1]) && Abs(pos[2]) <= COOP_SPAWN_TOP_M;
}

// host: the model is in, asked for while it is not
static bool
SpawnModelIn(int model)
{
	if(CStreaming::HasModelLoaded(model) && CModelInfo::GetModelInfo(model)->GetRwObject()) return true;
	CStreaming::RequestModel(model, STREAMFLAGS_PRIORITY);
	return false;
}

static int
FindMade(int32 made)
{
	for(int i = 0; i < COOP_SPAWN_OBJS; i++) if(order.made[i] == made && order.madeModel[i]) return i;
	return -1;
}

static CObject *
MadeObject(int i)
{
	CObject *o = order.madeModel[i] ? CPools::GetObjectPool()->GetAt(order.made[i]) : nil;
	return o && o->ObjectCreatedBy == MISSION_OBJECT && o->GetModelIndex() == order.madeModel[i] ? o : nil;
}

static void
RemoveMade(int i)
{
	if(CObject *o = MadeObject(i)){
		CWorld::Remove(o);
		CWorld::RemoveReferencesToDeletedObject(o);
		delete o;
	}
	order.madeModel[i] = 0;
}

static void
PoseMade(CObject *o, const EvGuestObj &b)
{
	float mat[9];
	UnpackTurn(mat, b.turn);
	CWorld::Remove(o);
	o->SetPosition(WireVec(b.pos));
	SetMatrix9(o->GetMatrix(), mat);
	o->GetMatrix().UpdateRW();
	o->UpdateRwFrame();
	CWorld::Add(o);
}

static int32
MakeObject(const EvGuestObj &b)
{
	int slot = -1;
	for(int i = 0; i < COOP_SPAWN_OBJS && slot < 0; i++) if(!MadeObject(i)) slot = i;
	CObjectPool *pool = CPools::GetObjectPool();
	if(slot < 0 || pool->GetNoOfUsedSpaces() > pool->GetSize() - COOP_SPAWN_POOL_ROOM) return -1;
	CObject *o = new CObject(b.model, false);
	if(!o) return -1;
	o->ObjectCreatedBy = MISSION_OBJECT;
	float mat[9];
	UnpackTurn(mat, b.turn);
	o->SetPosition(WireVec(b.pos));
	SetMatrix9(o->GetMatrix(), mat);
	o->GetMatrix().UpdateRW();
	o->UpdateRwFrame();
	CWorld::Add(o);
	// the guest's game moves it, never this one's physics
	o->SetIsStatic(true);
	order.made[slot] = CPools::GetObjectRef(o);
	order.madeModel[slot] = b.model;
	return order.made[slot];
}

static int32
MakePed(const EvGuestPed &b)
{
	int slot = -1;
	for(int i = 0; i < COOP_SPAWN_PEDS_MADE && slot < 0; i++) if(!order.madePeds[i] || !CPools::GetPed(order.madePeds[i])) slot = i;
	CPedPool *pool = CPools::GetPedPool();
	if(slot < 0 || pool->GetNoOfUsedSpaces() > pool->GetSize() - COOP_SPAWN_POOL_ROOM) return -1;
	CPed *p = NewPedOfModel(b.model, b.type);
	if(!p) return -1;
	// a street ped's: the guest may own it, and the engine clears its body away. A mission's is refused both
	p->CharCreatedBy = RANDOM_CHAR;
	p->SetPosition(WireVec(b.pos));
	p->SetOrientation(0.0f, 0.0f, b.heading/COOP_HEADING_UNIT);
	p->m_fRotationCur = p->m_fRotationDest = b.heading/COOP_HEADING_UNIT;
	p->m_fHealth = Max((float)b.health, 1.0f);
	CWorld::Add(p);
	p->SetIdle();
	if(CoopWeaponOK(b.weapon)) HoldWeapon(p, b.weapon);
	order.madePeds[slot] = CPools::GetPedRef(p);
	return order.madePeds[slot];
}

static void
AnswerObject(int32 made)
{
	order.wantObj = false;
	EvGuestObj b = order.obj;
	b.made = made;
	SendSpawn(EV_GUEST_OBJ, b);
	printf("[COOP] guest spawn: object model %d for the guest: %s %d\n", b.model, made < 0 ? "not made" : "made as", made);
}

static void
AnswerPed(int32 made)
{
	order.wantPed = false;
	EvGuestPed b = order.ped;
	b.made = made;
	SendSpawn(EV_GUEST_PED, b);
	printf("[COOP] guest spawn: ped model %d for the guest: %s %d\n", b.model, made < 0 ? "not made" : "made as", made);
}

// host, linked, each frame
void
HostGuestSpawnFrame(void)
{
	uint32 now = NowMs();
	if(order.wantObj){
		if(SpawnModelIn(order.obj.model)) AnswerObject(MakeObject(order.obj));
		else if(!CoopWithin(now, order.objSince, COOP_SPAWN_LOAD_MS)) AnswerObject(-1);
	}
	if(order.wantPed){
		// its weapon's model too: one given before that is in stays out of its hand
		int weaponModel = CoopWeaponOK(order.ped.weapon) && order.ped.weapon
			? CWeaponInfo::GetWeaponInfo((eWeaponType)order.ped.weapon)->m_nModelId : -1;
		bool isIn = SpawnModelIn(order.ped.model);
		if(weaponModel > 0) isIn = SpawnModelIn(weaponModel) && isIn;
		if(isIn) AnswerPed(MakePed(order.ped));
		else if(!CoopWithin(now, order.pedSince, COOP_SPAWN_LOAD_MS)) AnswerPed(-1);
	}
}

// host: the guest left: its objects go with it (its peds are street peds: the engine clears them away)
void
DropGuestSpawns(void)
{
	for(int i = 0; i < COOP_SPAWN_OBJS; i++) RemoveMade(i);
	memset(&order, 0, sizeof(order));
}

// host: a new or loaded game: the old world is gone, and its handles may name the new one's objects
void
ForgetGuestSpawns(void)
{
	memset(&order, 0, sizeof(order));
}

// The engine writes every mission object into the save: a guest's would stay in the host's game for good, with nobody left to remove them.
// They count as the game's own while it saves
static bool
SetMadeCreator(int from, int to)
{
	for(int i = 0; i < COOP_SPAWN_OBJS; i++){
		CObject *o = order.madeModel[i] ? CPools::GetObjectPool()->GetAt(order.made[i]) : nil;
		if(o && o->ObjectCreatedBy == from && o->GetModelIndex() == order.madeModel[i]) o->ObjectCreatedBy = to;
	}
	return false;
}

static bool HideMade(void) { return SetMadeCreator(MISSION_OBJECT, GAME_OBJECT); }
static bool ShowMade(void) { return SetMadeCreator(GAME_OBJECT, MISSION_OBJECT); }

void
GuestSpawnsOffForSave(bool off)
{
	CoopMultiAll(off ? HideMade : ShowMade);
}

static void
HostObjEvent(const EvGuestObj &b)
{
	if(!SpawnPlaceOK(b.pos)) return;
	if(b.made >= 0){
		int i = FindMade(b.made);
		CObject *o = i >= 0 ? MadeObject(i) : nil;
		if(o) PoseMade(o, b);
		return;
	}
	order.obj = b;
	order.objSince = NowMs();
	order.wantObj = true;
	if(!SpawnModelOK(b.model, MITYPE_SIMPLE)) AnswerObject(-1);
}

static void
HostGoneEvent(const EvGuestGone &g)
{
	if(!g.isPed){
		int i = FindMade(g.made);
		if(i < 0) return;
		RemoveMade(i);
		printf("[COOP] guest spawn: object %d removed, as the guest's was\n", g.made);
		return;
	}
	int slot = -1;
	for(int i = 0; i < COOP_SPAWN_PEDS_MADE; i++) if(order.madePeds[i] && order.madePeds[i] == g.made) slot = i;
	if(slot < 0) return;	// only what was made for this guest
	CPed *p = CPools::GetPed(g.made);
	order.madePeds[slot] = 0;
	if(!p || p->IsPlayer() || p == proxy || CoopMultiIsProxy(p) || p->CharCreatedBy != RANDOM_CHAR || p->GetModelIndex() != g.model) return;
	if(p->bInVehicle && p->m_pMyVehicle) SeatRemove(p->m_pMyVehicle, p);
	ForgetPed(p);
	CPopulation::RemovePed(p);
	printf("[COOP] guest spawn: ped %d removed, as the guest's was\n", g.made);
}

void
ApplyGuestSpawnEvent(const CoopEvent &e)
{
	if(e.kind == EV_GUEST_GONE){
		EvGuestGone g;
		memcpy(&g, &e.hit, sizeof(g));
		if(isHost) HostGoneEvent(g);
	}else if(e.kind == EV_GUEST_OBJ){
		EvGuestObj b;
		memcpy(&b, &e.hit, sizeof(b));
		if(isHost) HostObjEvent(b);
		else TakeAnswer(mine.objs, COOP_SPAWN_OBJS, b.token, b.made, false);
	}else{
		EvGuestPed b;
		memcpy(&b, &e.hit, sizeof(b));
		if(!isHost){
			PedAnswered(b);
			return;
		}
		if(!SpawnPlaceOK(b.pos)) return;
		order.ped = b;
		order.pedSince = NowMs();
		order.wantPed = true;
		if(!SpawnModelOK(b.model, MITYPE_PED)) AnswerPed(-1);
	}
}
