// World state: pickups, script effects, map edits, objects and fires, breakables, vehicle damage, hits and explosions.
#include <algorithm>
#include "coop_internal.h"
#include "coop_multi.h"

// test switches, read once (release reads none: TestEnv)
const bool worldLog = LogEnv("COOP_WORLDLOG") != nil;	// script objects, doors and map edits sent and applied
const bool noSendChange = TestEnv("COOP_NOSENDCHANGE") != nil;	// the lists go out only at their floor rate, never on a change
static const bool pickListStop = TestEnv("COOP_PICKLISTSTOP") != nil;	// the host's pickup lists are held once the first one showed one
// the partial world list's size (objects per send) and a door's glide span (ms)
static const int partialCap = TestEnv("COOP_PARTIALCAP") ? atoi(TestEnv("COOP_PARTIALCAP")) : 4;
static const int glideMs = TestEnv("COOP_GLIDEMS") ? atoi(TestEnv("COOP_GLIDEMS")) : 100;

// ranges: pickups the host lists (PICK_RANGE_M of either player), effects it sends (FX_RANGE_M) and the guest keeps of its own
// (FX_KEEP_RANGE_M), script objects and fires it sends (WORLD_RANGE_M)
#define COOP_PICK_RANGE_M 200.0f
#define COOP_FX_RANGE_M 300.0f
#define COOP_FX_KEEP_RANGE_M 250.0f
#define COOP_WORLD_RANGE_M 300.0f
#define COOP_PICK_GONE_M 180.0f	// a pickup the full list lacks is gone only within this of a player (inside PICK_RANGE_M)
#define COOP_REAL_OBJ_M 100.0f	// broken objects go only within this of the guest: further off it has no real ones
// the same pickup: positions within this squared distance (m^2) are one
#define COOP_PICK_MATCH_SQ 0.5f
#define COOP_FX_MATCH_SQ 0.36f	// likewise an effect (0.6 m)
#define COOP_OBJ_MATCH_SQ 0.09f	// and a map object, by its original place (0.3 m)
// the same thing on both games, in metres: a map edit, a script prop my own script made too, an object's carrier, a fire
#define COOP_EDIT_MATCH_M 3.0f
#define COOP_TWIN_M 10.0f
#define COOP_CARRIER_M 4.0f
#define COOP_SAME_FIRE_M 2.0f
#define COOP_OBJ_WARP_M 4.0f	// a script object moved further than this between two lists was warped: no glide
#define COOP_BLAST_COPY_M 10.0f	// my blast this near one the host just sent is its copy, not sent back
#define COOP_SAME_BLAST_M 4.0f	// the host's blast this near a wreck or a blast of mine is the same one
// how long things stay as they are: a pickup the guest took is not put back for PICK_GONE_MS; an effect the guest has that the host's
// list lacks is its own removed after FX_MISS_MS, a mirror effect the list no longer names after FX_STALE_MS; a wreck the host's
// damage record calls whole is held wrecked for WRECK_HOLD_MS after it died, an explosion within BLAST_SEEN_MS of the car's death is
// the car already blown up here, the guest's own blast repeated by the host is dropped within OWN_BLAST_MS; a street pickup the guest
// took respawns after PICK_STREET_MS
#define COOP_PICK_GONE_MS 5000
#define COOP_FX_MISS_MS 5000
#define COOP_FX_STALE_MS 4000
#define COOP_WRECK_HOLD_MS 5000
#define COOP_BLAST_SEEN_MS 3000
#define COOP_OWN_BLAST_MS 3000
#define COOP_PICK_STREET_MS 30000
#define COOP_WORLD_MINGAP 50	// ms between two sends of one world object's change (see SendWorld)
#define COOP_MIRROR_FX (COOP_FX_PER_PACKET*2)	// effects the guest keeps made at once: the host's two lists' worth

// the lists below are sent with PacketOut, which drops a packet that would not fit: each full list fits (the old code wrote past its buffer)
static_assert(sizeof(PickHeader) + COOP_PICK_PER_PACKET*sizeof(WorldPick) <= COOP_MAX_PACKET, "a full pickup list must fit one packet");
static_assert(sizeof(FxHeader) + COOP_FX_PER_PACKET*sizeof(WorldFx) <= COOP_MAX_PACKET, "a full effects list must fit one packet");
static_assert(sizeof(EditHeader) + (MAX_NUM_BUILDING_SWAPS + MAX_NUM_INVISIBILITY_SETTINGS)*sizeof(WorldEdit) <= COOP_MAX_PACKET,
	"every map edit must fit one packet");
static_assert(sizeof(WorldHeader) + COOP_WORLD_OBJS_PER_PACKET*sizeof(WorldObj) + COOP_WORLD_MAX_FIRES*sizeof(WorldFire) <= COOP_MAX_PACKET,
	"a world part with its fires must fit one packet");
static_assert(sizeof(DmgHeader) + COOP_DMG_PER_PACKET*sizeof(NpcDmg) <= COOP_MAX_PACKET, "a full damage list must fit one packet");

static bool PersistentFx(int t);
static CEntity* FindMapEntity(int model, const CVector &pos, float radius, bool forVisibility);
static bool Disturbed(CObject *o);
static CObject* FindMapObject(int model, const CVector &key);
static void DropDeadInvisibility(void);
static void ReadDamage(CVehicle *v, NpcDmg &d);
static void ApplyDamage(CVehicle *v, const NpcDmg &d);

// ---------------------------------------------------------------- pickups
static void
FillPick(WorldPick &e, const CPickup &p)
{
	uint32 q = p.m_nQuantity;
	e.model = p.m_eModelIndex;
	e.type = p.m_eType;
	e.pad = 0;
	CoopSplit32(q, e.quantity, e.quantityHi);
	e.x = p.m_vecPos.x;
	e.y = p.m_vecPos.y;
	e.z = p.m_vecPos.z;
	e.extra = GamePickupExtra(p);
}

// the squared distance from the nearer of the two players (the other one only once its state is known)
static float
NearerPlayerDist2(const CVector &pos, const CVector &me, const CVector &other)
{
	float d2 = (pos - me).MagnitudeSqr();
	if(haveRemote) d2 = Min(d2, (pos - other).MagnitudeSqr());
	return d2;
}
// the m nearest of n candidates (index and squared distance, kept in step) moved to the front, nearest first: m selection rounds, the rest unsorted
static void
NearestFirst(int *at, float *d2, int n, int m)
{
	for(int i = 0; i < m; i++){
		int best = i;
		for(int j = i + 1; j < n; j++) if(d2[j] < d2[best]) best = j;
		int ti = at[i];
		at[i] = at[best];
		at[best] = ti;
		float td = d2[i];
		d2[i] = d2[best];
		d2[best] = td;
	}
}

// the first pickup still lying here that is this model within the matching distance of the place (not one already taken: skip[k]), or -1
static int
FindPickupAt(int model, const CVector &pos, const bool *skip = nil)
{
	for(int k = 0; k < NUMPICKUPS; k++){
		CPickup &g = CPickups::aPickUps[k];
		if(g.m_eType != PICKUP_NONE && !g.m_bRemoved && !(skip && skip[k]) && g.m_eModelIndex == model
			&& (g.m_vecPos - pos).MagnitudeSqr() < COOP_PICK_MATCH_SQ)
			return k;
	}
	return -1;
}

// pickups a script made for one player alone (a security desk's confiscated weapons): the host's are not listed to the guest, the
// guest's own are not the host's to list or take back. A ring of handles each, with where each lies (gone from the array when taken)
struct OwnPick {
	int32 handle;
	int16 model;
	CVector pos;
};
static OwnPick hostOwnPick[16], guestOwnPick[16];
static int hostOwnNext, guestOwnNext;

static bool
OwnPickLive(const OwnPick &o)
{
	if(!o.handle) return false;
	CPickup &g = CPickups::aPickUps[o.handle & 0xFFFF];
	return g.m_eType != PICKUP_NONE && !g.m_bRemoved && g.m_nIndex == (uint16)(o.handle >> 16);
}

static bool
IsOwnPick(const OwnPick *list, int k)
{
	for(int i = 0; i < 16; i++) if((list[i].handle & 0xFFFF) == k && OwnPickLive(list[i])) return true;
	return false;
}

void
CCoop::HostOwnPickup(int32 handle)
{
	if(handle < 0 || (handle & 0xFFFF) >= NUMPICKUPS) return;
	CPickup &g = CPickups::aPickUps[handle & 0xFFFF];
	hostOwnPick[hostOwnNext] = { handle, g.m_eModelIndex, g.m_vecPos };
	hostOwnNext = (hostOwnNext + 1) % 16;
	printf("[COOP] own pickup, not sent to the guest: model %d at %.0f %.0f %.0f\n", g.m_eModelIndex, g.m_vecPos.x, g.m_vecPos.y,
		g.m_vecPos.z);
}

// guest: the host's script laid this game's player's weapon out here (the one of this model laid out before goes, as the script removes it
// first)
void
GuestOwnPickup(int model, int type, int32 ammo, const CVector &pos)
{
	if(!guest.guestActive || model <= 0 || model >= MODELINFOSIZE || !CModelInfo::GetModelInfo(model) || !CStreaming::HasModelLoaded(model))
		return;
	for(int i = 0; i < 16; i++){
		if(OwnPickLive(guestOwnPick[i]) && guestOwnPick[i].model == model) CPickups::RemovePickUp(guestOwnPick[i].handle);
		if(guestOwnPick[i].model == model) guestOwnPick[i].handle = 0;
	}
	int32 handle = CPickups::GenerateNewOne(pos, model, type, ammo);
	if(handle < 0) return;
	guestOwnPick[guestOwnNext] = { handle, (int16)model, pos };
	guestOwnNext = (guestOwnNext + 1) % 16;
	// always on
	printf("[COOP] own pickup: %s (ammo %d) at %.0f %.0f %.0f\n", CModelInfo::GetModelInfo(model)->GetModelName(), ammo, pos.x, pos.y, pos.z);
}

// host: pickups made, taken, removed or changed near a player since the last look, counted. (By array entry, not by what the list holds: a
// player on the move brings others into range all the time, which the timed list is soon enough for)
static uint32
CountPickChanges(const CVector &me, const CVector &other)
{
	for(int i = 0; i < NUMPICKUPS; i++){
		const CPickup &p = CPickups::aPickUps[i];
		uint32 sig = 0;
		if(p.m_eType != PICKUP_NONE && !p.m_bRemoved && !IsOwnPick(hostOwnPick, i)){
			WorldPick e;
			FillPick(e, p);
			e.extra = e.extra != 0;	// (an asset's revenue grows all the time: only paid out or not)
			sig = 2166136261u;
			for(const uint8 *b = (const uint8*)&e; b < (const uint8*)(&e + 1); b++) sig = CoopFnv(sig, *b);
			sig |= 1;
		}
		if(sig == host.link.pickSig[i]) continue;
		host.link.pickSig[i] = sig;
		if(NearerPlayerDist2(p.m_vecPos, me, other) <= COOP_PICK_RANGE_M*COOP_PICK_RANGE_M || NearCutscene(p.m_vecPos))
			host.link.pickChanges++;
	}
	return host.link.pickChanges;
}

void
SendPickups(bool full)
{
	if(!HavePeer() || !FindPlayerPed()) return;
	CVector me = FindPlayerCoors();
	CVector other(remote.x, remote.y, remote.z);
	if(!CoopListGoes(host.link.pickGate, CountPickChanges(me, other), full, NowMs(), COOP_LIST_GAP_MS)) return;
	float r2 = COOP_PICK_RANGE_M*COOP_PICK_RANGE_M;
	WorldPick pk[COOP_PICK_PER_PACKET];
	int n = 0;
	// more pickups can be in range than one packet holds (60; VC has far more than III): the nearest to either player go, each player's own surroundings first
	static float dist[COOP_PICK_PER_PACKET];
	int inRange = 0;
	for(int i = 0; i < NUMPICKUPS; i++){
		CPickup &p = CPickups::aPickUps[i];
		if(p.m_eType == PICKUP_NONE || p.m_bRemoved || IsOwnPick(hostOwnPick, i)) continue;
		float d2 = NearerPlayerDist2(p.m_vecPos, me, other);
		if(d2 > r2 && !NearCutscene(p.m_vecPos)) continue;
		inRange++;
		if(n == COOP_PICK_PER_PACKET){	// full: this one replaces the farthest if it is nearer
			int far = 0;
			for(int k = 1; k < n; k++) if(dist[k] > dist[far]) far = k;
			if(d2 >= dist[far]) continue;
			n = far;	// overwrite slot `far`, then restore the count
			WorldPick &e = pk[n];
			FillPick(e, p);
			dist[n] = d2;
			n = COOP_PICK_PER_PACKET;
			continue;
		}
		WorldPick &e = pk[n];
		FillPick(e, p);
		dist[n++] = d2;
	}
	// nearest first, so a list cut to the wire limit loses the farthest
	int order[COOP_PICK_PER_PACKET];
	for(int k = 0; k < n; k++) order[k] = k;
	NearestFirst(order, dist, n, n);
	static uint8 out[COOP_MAX_PACKET];
	for(int k = 0; k < n; k++) memcpy(out + sizeof(PickHeader) + k*sizeof(WorldPick), &pk[order[k]], sizeof(WorldPick));
	PickHeader h;
	memset(&h, 0, sizeof(h));
	WireHead(h.head, COOP_PICK_MAGIC);
	int sent = n;
	for(;;){
		h.n = sent;
		h.cutRange = 0;
		// cut: the guest may still judge what lies nearer than the farthest one sent (a cutscene's pickup can lie farther than the 200 m range:
		// then nothing in range was left out)
		if(inRange > sent) h.cutRange = sent ? (uint16)Clamp(Sqrt(dist[sent - 1]), 1.0f, COOP_PICK_RANGE_M) : 1;
		memcpy(out, &h, sizeof(h));
		if(!sent || PackedLength(out, sizeof(h) + sent*sizeof(WorldPick)) <= WireLimit()) break;
		sent = WireFitCount(out, sizeof(h), sizeof(WorldPick), sent - 1);
	}
	if(inRange > sent){
		static uint32 said;
		// always on
		if(CoopEvery(said, 10000)){
			printf("[COOP] pickups: %d in range of the players, the nearest %d sent (out to %d m)\n", inRange, sent, (int)h.cutRange);
		}
	}
	Out(out, sizeof(h) + sent*sizeof(WorldPick));
}

// test only: a host pickup has been created here (COOP_PICKLISTSTOP waits for it, so a slow guest does not hold the lists before the first one arrives)
bool testPickShown;
// test only (COOP_PICKLISTSTOP): the host's pickup lists are not applied (a slow link's late list, made deterministic)
bool testHoldPickLists;

// guest: pickups this game's player collected since the last list (gone from the snapshot) are remembered for a while, so the host's
// lists do not put them back
static void
NoteCollectedPickups(uint32 nowMs)
{
	PickGone *gone = guest.link.pickGone;
	int &goneHead = guest.link.pickGoneHead;
	bool *snapAlive = guest.link.pickSnapAlive;	// a new host's world starts from no snapshot: its slots are not "gone" from the last one's
	CVector *snapPos = guest.link.pickSnapPos;
	int16 *snapModel = guest.link.pickSnapModel;
	for(int k = 0; k < NUMPICKUPS; k++){
		CPickup &g = CPickups::aPickUps[k];
		if(snapAlive[k] && (g.m_eType == PICKUP_NONE || g.m_bRemoved || g.m_eModelIndex != snapModel[k])){
			gone[goneHead].pos = snapPos[k];
			gone[goneHead].model = snapModel[k];
			gone[goneHead].until = nowMs + COOP_PICK_GONE_MS;	// the host hears about it and stops listing it within moments
			goneHead = (goneHead + 1) % (int)ARRAY_SIZE(guest.link.pickGone);
		}
	}
}

// guest: one pickup of the host's list: skipped if collected here lately, matched with this game's own one, else made (its model
// requested first); matched marks the slots it took (written)
static void
ShowListedPickup(const WorldPick &e, bool *matched, uint32 nowMs)
{
	const PickGone *gone = guest.link.pickGone;
	CVector pos(e.x, e.y, e.z);
	bool suppressed = false;
	for(int k = 0; k < 64; k++)
		if(gone[k].until && (int32)(gone[k].until - nowMs) > 0 && gone[k].model == e.model && (gone[k].pos - pos).MagnitudeSqr() < COOP_PICK_MATCH_SQ)
			suppressed = true;
	if(suppressed) return;
	int found = FindPickupAt(e.model, pos, matched);
	// III: a shop's gun the host's story has put on sale (or taken off it): made again as the host's, its look and its sale go by the type
	int restock = -1;
	if(found >= 0){
		auto shop = [](int type){
			return type == PICKUP_IN_SHOP || type == PICKUP_IN_SHOP_OUT_OF_STOCK;
		};
		int type = CPickups::aPickUps[found].m_eType;
		if(shop(type) && shop(e.type) && type != e.type) restock = found;
	}
	if(found >= 0 && restock < 0){
		matched[found] = true;
		GamePickupApply(CPickups::aPickUps[found], e.extra);
		return;
	}
	CBaseModelInfo *mi = e.model >= 0 && e.model < MODELINFOSIZE ? CModelInfo::GetModelInfo(e.model) : nil;
	if(!mi || !CoopIndexOk(e.type, COOP_PICKUP_TYPES)) return;
	if(!CStreaming::HasModelLoaded(e.model)){
		CStreaming::RequestModel(e.model, STREAMFLAGS_DONT_REMOVE);
		return;
	}
	if(restock >= 0){
		CPickups::RemovePickUp((CPickups::aPickUps[restock].m_nIndex << 16) | restock);
		// always on
		printf("[COOP] shop: %s is %s now, as on the host\n", mi->GetModelName(), e.type == PICKUP_IN_SHOP ? "on sale" : "out of stock");
	}
	int32 handle = CPickups::GenerateNewOne(pos, e.model, e.type, CoopJoin32(e.quantity, e.quantityHi));
	if(handle >= 0){
		matched[(uint16)handle] = true;
		GamePickupApply(CPickups::aPickUps[(uint16)handle], e.extra);
		testPickShown = true;
		// the first list that showed the pickup (one near this player: a mod that randomizes pickups gives each world others, shown
		// first) is the last one applied: after a frame stall (streaming) the later lists of the same read, with the host's take, would
		// otherwise be applied before a timed hold
		if(pickListStop && !testHoldPickLists && (pos - FindPlayerCoors()).MagnitudeSqr() < 40.0f*40.0f){
			testHoldPickLists = true;
			printf("[COOP] test: the host's pickup lists are held from here\n");
		}
		printf("[COOP] pickup shown: %s at %.0f %.0f %.0f\n", mi->GetModelName(), pos.x, pos.y, pos.z);
	}
}

// guest: pickups this game has but the host's list no longer has (taken or timed out there) are removed; a full list counts only within
// its reach
static void
RemoveUnlistedPickups(int cutRange, const bool *matched)
{
	CVector me = FindPlayerPed()->GetPosition(), other(remote.x, remote.y, remote.z);
	bool full = cutRange != 0;
	// a cut list (too many for the list or for one datagram) holds the host's nearest to either player (SendPickups), out to cutRange: one here
	// nearer than that, by a margin for the two positions each side measured from, would have been listed: it is gone there
	float fullCut = cutRange - 10.0f;
	// a full list is cut by distance: what it left out past its farthest entry is not gone (a gunfight's drops vanished and came back)
	for(int k = 0; k < NUMPICKUPS && (!full || fullCut > 0.0f); k++){
		CPickup &g = CPickups::aPickUps[k];
		if(g.m_eType == PICKUP_NONE || g.m_bRemoved || matched[k]) continue;
		// outside what the host lists, or past the full list's reach: unknown, kept
		if(!CoopPickupGone(full, fullCut, (g.m_vecPos - me).MagnitudeSqr(), (g.m_vecPos - other).MagnitudeSqr(), COOP_PICK_GONE_M)) continue;
		// always on
		if(full)
			printf("[COOP] pickup gone on the host (the list was full, this one %.0f m inside its reach)\n",
				fullCut - Sqrt(Min((g.m_vecPos - me).MagnitudeSqr(), (g.m_vecPos - other).MagnitudeSqr())));
		if(g.m_eType == PICKUP_IN_SHOP || g.m_eType == PICKUP_IN_SHOP_OUT_OF_STOCK) continue;
		int32 handle = (g.m_nIndex << 16) | k;
		printf("[COOP] pickup gone on the host: model %d (%s) at %.0f %.0f %.0f\n",
			g.m_eModelIndex, CModelInfo::GetModelInfo(g.m_eModelIndex) ? CModelInfo::GetModelInfo(g.m_eModelIndex)->GetModelName() : "?",
			g.m_vecPos.x, g.m_vecPos.y, g.m_vecPos.z);
		CPickups::RemovePickUp(handle);
	}
}

// guest: what this game's pickups are now, against which the next list finds the ones collected here
static void
SnapshotPickups(void)
{
	bool *snapAlive = guest.link.pickSnapAlive;
	CVector *snapPos = guest.link.pickSnapPos;
	int16 *snapModel = guest.link.pickSnapModel;
	for(int k = 0; k < NUMPICKUPS; k++){
		CPickup &g = CPickups::aPickUps[k];
		snapAlive[k] = g.m_eType != PICKUP_NONE && !g.m_bRemoved;
		snapPos[k] = g.m_vecPos;
		snapModel[k] = g.m_eModelIndex;
	}
}

// guest: what lies near either player is what the host says lies there
void
HandlePickPacket(const uint8 *buf, int n)
{
	if(testHoldPickLists) return;
	PickHeader h;
	memcpy(&h, buf, sizeof(h));
	if(n != (int)(sizeof(h) + h.n*sizeof(WorldPick)) || !guest.guestActive || !FindPlayerPed() || !haveRemote) return;
	const WorldPick *pk = (const WorldPick*)(buf + sizeof(h));
	bool matched[NUMPICKUPS] = {0};
	// pickups this game's player collected since the last list: don't put them back just because the host still lists them
	uint32 nowMs = NowMs();
	NoteCollectedPickups(nowMs);
	for(int i = 0; i < h.n; i++){
		WorldPick e;
		memcpy(&e, &pk[i], sizeof(e));
		ShowListedPickup(e, matched, nowMs);
	}
	for(int k = 0; k < NUMPICKUPS; k++) if(IsOwnPick(guestOwnPick, k)) matched[k] = true;	// not the host's: kept
	RemoveUnlistedPickups(h.cutRange, matched);
	SnapshotPickups();
}

// guest: its player's health, armour and weapons just before CPickups::Update (GuestPickupSnapshot at the end of PostWorld, the call
// before it in CGame::Process; again after each take, for two in one frame). What a take gave is the difference, sent with it, so the host
// can give a pickup to whoever took it first: the guest's take of one the host had already given away comes back (EV_TAKEBACK).
// A value of one frame, not per-link state: a snapshot from another frame is never used
static struct { bool valid; uint32 frame; float health, armour; int32 type[COOP_WEAPON_SLOTS], ammo[COOP_WEAPON_SLOTS]; } pickSnap;

void
GuestPickupSnapshot(void)
{
	pickSnap.valid = false;
	CPlayerPed *me = FindPlayerPed();
	if(isHost || !guest.guestActive || !me) return;
	pickSnap.frame = CTimer::GetFrameCounter();
	pickSnap.health = me->m_fHealth;
	pickSnap.armour = me->m_fArmour;
	for(int i = 0; i < COOP_WEAPON_SLOTS; i++){
		pickSnap.type[i] = me->m_weapons[i].m_eWeaponType;
		pickSnap.ammo[i] = me->m_weapons[i].m_nAmmoTotal;
	}
	pickSnap.valid = true;
}

// guest: what this take gave its player. EvTaken.what stays 0 for what the host does not judge: cash (the shared wallet has its own
// rule), a shop's weapon the guest paid for, a hidden package, a bribe, adrenaline, a pickup that gave no health, armour or weapon
static void
GuestPickupGave(EvTaken &t, int model, const CVector &pos)
{
	CPlayerPed *me = FindPlayerPed();
	if(!me) return;
	t.life = guest.lifeEpoch;
	if(!pickSnap.valid || pickSnap.frame != CTimer::GetFrameCounter()){
		printf("[COOP] pickup model %d: no snapshot of this frame, its take cannot be taken back\n", model);	// always on
		return;
	}
	bool judged = model != COOP_MODEL_MONEY && model != COOP_MODEL_PICKUP_BRIBE && model != COOP_MODEL_PICKUP_ADRENALINE;
	for(int i = 0; i < NUMPICKUPS && judged; i++){
		CPickup &p = CPickups::aPickUps[i];
		if((p.m_eType == PICKUP_IN_SHOP || p.m_eType == PICKUP_IN_SHOP_OUT_OF_STOCK || p.m_eType == PICKUP_COLLECTABLE1)
			&& p.m_eModelIndex == model && (p.m_vecPos - pos).MagnitudeSqr() < COOP_PICK_MATCH_SQ)
			judged = false;
	}
	if(judged){
		if(model == COOP_MODEL_PICKUP_HEALTH){
			if(me->m_fHealth > pickSnap.health){
				t.what = COOP_TAKE_HEALTH;
				t.before = pickSnap.health;
				t.gave = me->m_fHealth - pickSnap.health;
			}
		}else if(model == COOP_MODEL_PICKUP_BODYARMOUR){
			if(me->m_fArmour > pickSnap.armour){
				t.what = COOP_TAKE_ARMOUR;
				t.before = pickSnap.armour;
				t.gave = me->m_fArmour - pickSnap.armour;
			}
		}else{
			int32 type[COOP_WEAPON_SLOTS], ammo[COOP_WEAPON_SLOTS], gave, before;
			for(int i = 0; i < COOP_WEAPON_SLOTS; i++){
				type[i] = me->m_weapons[i].m_eWeaponType;
				ammo[i] = me->m_weapons[i].m_nAmmoTotal;
			}
			int i = CoopWeaponGave(pickSnap.type, pickSnap.ammo, type, ammo, COOP_WEAPON_SLOTS, COOP_WEAPON_UNARMED, &gave, &before);
			if(i >= 0){
				t.what = COOP_TAKE_WEAPON;
				t.weapon = type[i];
				t.oldWeapon = pickSnap.type[i];	// held: the same weapon; VC: another of its slot, now replaced; III: unarmed
				t.before = before;
				t.gave = gave;
			}
		}
	}
	GuestPickupSnapshot();	// a second take this frame measures from here
}

void
CCoop::PickupTaken(int model, const CVector &pos)
{
	// the host took it: the guest's copy goes at once (the 2 Hz list would leave it up to half a second, and both would collect it)
	if(isHost && coopState == COOP_LINKED){
		CoopEvent e = {};
		e.kind = EV_TAKEN;
		e.taken.model = model;
		PackVec(e.taken.pos, pos);
		QueueEvent(e);
		return;
	}
	if(!guest.guestActive) return;
	for(int i = 0; i < 16; i++){	// this game's own: the host has no such pickup to judge
		OwnPick &o = guestOwnPick[i];
		if(o.handle && o.model == model && (o.pos - pos).MagnitudeSqr() < COOP_PICK_MATCH_SQ){
			o.handle = 0;
			printf("[COOP] own pickup taken: model %d\n", model);
			return;
		}
	}
	CoopEvent e = {};
	e.kind = EV_TAKEN;
	e.taken.model = model;
	PackVec(e.taken.pos, pos);
	GuestPickupGave(e.taken, model, pos);
	QueueEvent(e);
	printf("[COOP] pickup taken: model %d at %.0f %.0f %.0f (gave kind %d: %.0f over %.0f, weapon %d)\n",
		model, pos.x, pos.y, pos.z, e.taken.what, e.taken.gave, e.taken.before, e.taken.weapon);
}

// guest: the host had given this pickup away before its take arrived (the host's player took it first, or it was gone there): the
// host judges, so what the take gave goes back -- at most what was given, and never under what the player had before the take
// (damage taken or shots fired since stay)
void
GuestLosesPickup(const EvTaken &t)
{
	CPlayerPed *me = FindPlayerPed();
	if(!me || !guest.guestActive) return;
	if(t.life != guest.lifeEpoch){
		printf("[COOP] pickup model %d taken back by the host, but from a past life: kept\n", t.model);	// always on
		return;
	}
	switch(t.what){
	case COOP_TAKE_HEALTH: {
		float was = me->m_fHealth;
		me->m_fHealth = CoopTakeBack(was, t.gave, t.before);
		// always on
		printf("[COOP] pickup taken back, the host gave it away first: model %d health %.0f -> %.0f\n", t.model, was, me->m_fHealth);
		break;
	}
	case COOP_TAKE_ARMOUR: {
		float was = me->m_fArmour;
		me->m_fArmour = CoopTakeBack(was, t.gave, t.before);
		// always on
		printf("[COOP] pickup taken back, the host gave it away first: model %d armour %.0f -> %.0f\n", t.model, was, me->m_fArmour);
		break;
	}
	case COOP_TAKE_WEAPON: {
		int slot = -1;
		for(int i = 0; i < COOP_WEAPON_SLOTS && slot < 0; i++) if(me->m_weapons[i].m_eWeaponType == t.weapon) slot = i;
		// always on
		if(slot < 0){
			printf("[COOP] pickup taken back, the host gave it away first: model %d, weapon %d no longer held\n", t.model, t.weapon);
			break;
		}
		CWeapon &w = me->m_weapons[slot];
		int32 was = w.m_nAmmoTotal;
		if(t.oldWeapon == t.weapon){	// it had that weapon already: the ammo goes back
			w.m_nAmmoTotal = CoopTakeBackAmmo(was, (int32)t.gave, (int32)t.before);
			w.m_nAmmoInClip = Min(w.m_nAmmoInClip, w.m_nAmmoTotal);
			// always on
			printf("[COOP] pickup taken back, the host gave it away first: model %d weapon %d ammo %d -> %d\n",
				t.model, t.weapon, was, w.m_nAmmoTotal);
			break;
		}
		// a weapon it did not have: it goes (its model out of the hand first, while the slot still names it)
		bool current = me->GetWeapon() == &w;
		if(current) WeaponInHand(me, COOP_WEAPON_UNARMED);
		w.m_eWeaponType = COOP_WEAPON_UNARMED;
		w.m_nAmmoTotal = 0;
		w.m_nAmmoInClip = 0;
		if(me->m_nSelectedWepSlot == slot) me->m_nSelectedWepSlot = 0;
		// VC: the weapon of that slot it replaced
		if(t.oldWeapon != COOP_WEAPON_UNARMED && CoopWeaponOK(t.oldWeapon)) GiveExactWeapon(me, t.oldWeapon, (int)t.before, false);
		// always on
		printf("[COOP] pickup taken back, the host gave it away first: model %d weapon %d (ammo %d) removed, weapon %d back\n",
			t.model, t.weapon, was, t.oldWeapon);
		break;
	}
	default: break;
	}
}

// guest: the host took this pickup: this game's copy goes now, not with the next 2 Hz list (meanwhile the guest could collect it too)
void
HostTookPickup(const EvTaken &t)
{
	CVector pos = WireVec(t.pos);
	for(int k = 0; k < NUMPICKUPS; k++){
		CPickup &g = CPickups::aPickUps[k];
		if(g.m_eType == PICKUP_NONE || g.m_bRemoved || g.m_eModelIndex != t.model || (g.m_vecPos - pos).MagnitudeSqr() >= COOP_PICK_MATCH_SQ) continue;
		if(g.m_eType == PICKUP_IN_SHOP || g.m_eType == PICKUP_IN_SHOP_OUT_OF_STOCK) continue;	// shops are each game's own
		// one that stays where it is (VC: an asset's revenue)
		if(GamePickupEmptied(g)){
			printf("[COOP] pickup emptied by the host: model %d stays here\n", t.model);
			return;
		}
		CPickups::RemovePickUp((g.m_nIndex << 16) | k);
		if(coopAudit) printf("[COOP] pickup taken by the host: model %d gone here\n", t.model);
		return;
	}
}

// host: the guest took this pickup. The host's copy goes the way it would for the player (respawn timer or gone) and counts as
// collected for the script (HAS_PICKUP_BEEN_COLLECTED, rampages); what lives on the host -- the guest's wanted level -- gets the
// effect here (the shared time scale of an adrenaline pill comes from the guest's pill clock, EV_GAME 5), the rest (health, armour,
// weapon, money) the guest's own game already gave its player.
void
ApplyTaken(const EvTaken &next)
{
	{
		CVector pos = WireVec(next.pos);
		int found = FindPickupAt(next.model, pos);
		// gone here already: the host took it first. Cash the guest's game paid too comes off the shared wallet (one pickup, paid once)
		if(found < 0){
			int late = CoopLateTake(next.what, host.oldLifeEvent, next.model == COOP_MODEL_MONEY);
			// health, armour or a weapon: the first taker has it, the guest's game gives it back (GuestLosesPickup)
			if(late == COOP_LATE_TAKEBACK || late == COOP_LATE_PASTLIFE){
				// always on
				if(late == COOP_LATE_PASTLIFE)
					printf("[COOP] guest took pickup model %d the host had given away, in a past life: not taken back\n", next.model);
				else{
					CoopEvent e = {};
					e.kind = EV_TAKEBACK;
					e.taken = next;
					QueueEvent(e);
					// always on
					printf("[COOP] guest took pickup model %d at %.0f %.0f %.0f the host had already given away: taken back (kind %d, %.0f)\n",
						next.model, pos.x, pos.y, pos.z, next.what, next.gave);
				}
				return;
			}
			if(late == COOP_LATE_CASH)
				for(int i = 0; i < NUMPICKUPS; i++){
					CPickup &q = CPickups::aPickUps[i];
					if(q.m_eModelIndex == COOP_MODEL_MONEY && q.m_nQuantity && (q.m_vecPos - pos).MagnitudeSqr() < COOP_PICK_MATCH_SQ){
						CWorld::Players[0].m_nMoney = Max(0, CWorld::Players[0].m_nMoney - q.m_nQuantity);
						printf("[COOP] wallet: the guest took cash the host had already taken: -%d\n", q.m_nQuantity);	// always on
						break;
					}
				}
			return;
		}
		CPickup &p = CPickups::aPickUps[found];
		if(p.m_eType == PICKUP_IN_SHOP || p.m_eType == PICKUP_IN_SHOP_OUT_OF_STOCK) return;	// the guest's own shop, its own money
		// always on
		if(GamePickupEmptied(p)){
			printf("[COOP] guest emptied pickup model %d at %.0f %.0f %.0f (it stays; the guest's game paid the wallet)\n",
				next.model, pos.x, pos.y, pos.z);
			return;
		}
		uint32 now = CTimer::GetTimeInMilliseconds();
		if(p.m_pObject){
			CWorld::Remove(p.m_pObject);
			delete p.m_pObject;
			p.m_pObject = nil;
		}
		p.m_bRemoved = true;
		// a hidden package: the PACKAGE script counts the host's total (the money, and the bonus for the last one, came through the wallet)
		// (no message here: only the finder is told)
		if(p.m_eType == PICKUP_COLLECTABLE1){
			CPlayerInfo &pi = CWorld::Players[0];
			pi.m_nCollectedPackages++;
			printf("[COOP] guest found hidden package %d of %d\n", pi.m_nCollectedPackages, pi.m_nTotalPackages);
		}
		if(p.m_eType == PICKUP_ON_STREET) p.m_nTimer = now + COOP_PICK_STREET_MS;
		else if(p.m_eType == PICKUP_ON_STREET_SLOW) p.m_nTimer = now + (next.model == COOP_MODEL_PICKUP_BRIBE ? 300000 : 720000);
		else p.m_eType = PICKUP_NONE;	// once-only kinds
		CPickups::AddToCollectedPickupsArray(found);
		CCoop::NoteGuestCollected(found | (CPickups::aPickUps[found].m_nIndex << 16));	// its info help is the guest's
		if(next.model == COOP_MODEL_PICKUP_BRIBE && host.sensor)
			host.sensor->SetWantedLevel(Max(0, host.sensor->m_pWanted->GetWantedLevel() - 1));
		// where the guest's pill clock is told (EV_GAME 5 on its first slowed frame on foot, off when it ends), it alone decides: a flat 20
		// s of wall clock would slow both worlds for a pill taken while getting into a car, which vanilla ends at the seat
		if(next.model == COOP_MODEL_PICKUP_ADRENALINE){
			// always on
			if(CoopPillClockSent()) printf("[COOP] the guest took an adrenaline pill: its own clock decides the slow motion\n");
			else host.guestAdrenalineUntil = NowMs() + 20000;
		}
		printf("[COOP] guest took pickup model %d at %.0f %.0f %.0f (guest wanted now %d)\n",
			next.model, pos.x, pos.y, pos.z, host.sensor ? host.sensor->m_pWanted->GetWantedLevel() : -1);
	}
}

// ---------------------------------------------------------------- script fire, smoke and steam
static bool
PersistentFx(int t)
{
	return t <= POBJECT_WALL_STEAM_SLOWMOTION || t == POBJECT_DARK_SMOKE || t == POBJECT_FIRE_HYDRANT || t == POBJECT_SMALL_FIRE
		|| t == POBJECT_BIG_FIRE || t == POBJECT_DRY_ICE || t == POBJECT_DRY_ICE_SLOWMOTION;
}

// host: effects started, removed or changed near a player since the last look, counted (as CountPickChanges). A drifting one is no change:
// its place is taken to 4 m
static uint32
CountFxChanges(const CVector &me, const CVector &other)
{
	for(int i = 0; i < MAX_PARTICLEOBJECTS; i++){
		CParticleObject &po = gPObjectArray[i];
		uint32 sig = 0;
		CVector pos = po.GetPosition();
		if(po.m_nState != POBJECTSTATE_FREE && PersistentFx(po.m_Type)){
			sig = CoopFnv(CoopFnv(2166136261u, po.m_Type), po.m_bRemove);
			sig = CoopFnv(CoopFnv(sig, (uint32)(int32)(pos.x*0.25f)), (uint32)(int32)(pos.y*0.25f)) | 1;
		}
		if(sig == host.link.fxSig[i]) continue;
		host.link.fxSig[i] = sig;
		if(NearerPlayerDist2(pos, me, other) <= COOP_FX_RANGE_M*COOP_FX_RANGE_M || NearCutscene(pos)) host.link.fxChanges++;
	}
	return host.link.fxChanges;
}

void
SendFx(bool full)
{
	if(!HavePeer() || !FindPlayerPed()) return;
	CVector me = FindPlayerCoors();
	CVector other(remote.x, remote.y, remote.z);
	if(!CoopListGoes(host.link.fxGate, CountFxChanges(me, other), full, NowMs(), COOP_LIST_GAP_MS)) return;
	float r2 = COOP_FX_RANGE_M*COOP_FX_RANGE_M;
	WorldFx fx[COOP_FX_PER_PACKET];
	int n = 0;
	uint32 now = CTimer::GetTimeInMilliseconds();
	// more can be in range than a packet holds: the nearest to either player go (slot order cut them at random)
	int cand[MAX_PARTICLEOBJECTS];
	float cd[MAX_PARTICLEOBJECTS];
	int nc = 0;
	for(int i = 0; i < MAX_PARTICLEOBJECTS; i++){
		CParticleObject &po = gPObjectArray[i];
		if(po.m_nState == POBJECTSTATE_FREE || !PersistentFx(po.m_Type)) continue;
		CVector pos = po.GetPosition();
		float d2 = NearerPlayerDist2(pos, me, other);
		if(NearCutscene(pos)) d2 = 0.0f;
		else if(d2 > r2) continue;
		cand[nc] = i;
		cd[nc] = d2;
		nc++;
	}
	int m = Min(nc, COOP_FX_PER_PACKET);
	NearestFirst(cand, cd, nc, m);	// nearest first also when all go: a list cut to the wire limit loses the farthest
	for(int c = 0; c < m; c++){
		CParticleObject &po = gPObjectArray[cand[c]];
		CVector pos = po.GetPosition();
		WorldFx &e = fx[n++];
		e.type = po.m_Type;
		e.remove = po.m_bRemove;
		e.pad = 0;
		e.x = pos.x;
		e.y = pos.y;
		e.z = pos.z;
		e.tx = po.m_vecTarget.x;
		e.ty = po.m_vecTarget.y;
		e.tz = po.m_vecTarget.z;
		e.size = po.m_fSize;
		e.color = (po.m_Color.r) | (po.m_Color.g << 8) | (po.m_Color.b << 16) | (po.m_Color.a << 24);
		e.life = (po.m_bRemove && po.m_nRemoveTimer > now) ? po.m_nRemoveTimer - now : 0;
	}
	static uint8 out[COOP_MAX_PACKET];
	memcpy(out + sizeof(FxHeader), fx, n*sizeof(WorldFx));
	FxHeader h;
	memset(&h, 0, sizeof(h));
	WireHead(h.head, COOP_FX_MAGIC);
	for(;;){
		h.n = n;
		h.cutRange = nc > n ? (n ? (uint16)Clamp(Sqrt(cd[n - 1]), 1.0f, 60000.0f) : 1) : 0;
		memcpy(out, &h, sizeof(h));
		if(!n || PackedLength(out, sizeof(h) + n*sizeof(WorldFx)) <= WireLimit()) break;
		n = WireFitCount(out, sizeof(h), sizeof(WorldFx), n - 1);
	}
	if(nc > n){
		static uint32 said;
		// always on
		if(CoopEvery(said, 10000)){
			printf("[COOP] effects: %d in range of the players, the nearest %d sent (out to %d m)\n", nc, n, (int)h.cutRange);
		}
	}
	Out(out, sizeof(h) + n*sizeof(WorldFx));
}

// type, pos: what it was made as (the array entry, freed and made again, is another effect)
struct MirrorFx { CParticleObject *po; uint32 seen; int type; CVector pos; };
static MirrorFx mirrorFx[COOP_MIRROR_FX];

// the effect a mirror slot made is still the one at its address (a freed entry made again by anything else is another effect: never removed as ours)
static bool
FxStillOurs(const MirrorFx &m)
{
	return m.po->m_nState != POBJECTSTATE_FREE && m.po->m_Type == m.type && (m.po->GetPosition() - m.pos).MagnitudeSqr() < COOP_FX_MATCH_SQ;
}

void
HandleFxPacket(const uint8 *buf, int n)
{
	FxHeader h;
	memcpy(&h, buf, sizeof(h));
	if(n != (int)(sizeof(h) + h.n*sizeof(WorldFx)) || !guest.guestActive) return;
	uint32 now = NowMs();
	const WorldFx *fx = (const WorldFx*)(buf + sizeof(h));
	// this game's own lasting effects the host's list does not have, since when (0: listed, or not judged)
	uint32 *ownMissSince = guest.link.fxMissSince;
	bool ownListed[MAX_PARTICLEOBJECTS];
	memset(ownListed, 0, sizeof(ownListed));
	for(int i = 0; i < h.n; i++){
		WorldFx e;
		memcpy(&e, &fx[i], sizeof(e));
		if(e.type > POBJECT_CATALINAS_SHOTGUNFLASH) continue;
		CVector pos(e.x, e.y, e.z);
		CParticleObject *have = nil;
		for(int k = 0; k < MAX_PARTICLEOBJECTS && !have; k++){
			CParticleObject &po = gPObjectArray[k];
			if(po.m_nState != POBJECTSTATE_FREE && po.m_Type == e.type && (po.GetPosition() - pos).MagnitudeSqr() < COOP_FX_MATCH_SQ) have = &po;
		}
		MirrorFx *slot = nil, *freeSlot = nil;
		for(int k = 0; k < COOP_MIRROR_FX; k++){
			if(mirrorFx[k].po && mirrorFx[k].po == have){
				slot = &mirrorFx[k];
				break;
			}
			if(!mirrorFx[k].po && !freeSlot) freeSlot = &mirrorFx[k];
		}
		if(slot){
			slot->seen = now;
			continue;
		}
		// the guest has its own, identical effect (map or its own script)
		if(have){
			ownListed[have - gPObjectArray] = true;
			continue;
		}
		if(!freeSlot) continue;
		RwRGBA c = { (RwUInt8)(e.color & 255), (RwUInt8)(e.color >> 8 & 255), (RwUInt8)(e.color >> 16 & 255),
			(RwUInt8)(e.color >> 24 & 255) };
		CParticleObject *po = CParticleObject::AddObject(e.type, pos, CVector(e.tx, e.ty, e.tz), e.size, e.life, c, e.remove);
		if(po){
			freeSlot->po = po;
			freeSlot->seen = now;
			freeSlot->type = e.type;
			freeSlot->pos = pos;
			printf("[COOP] effect started: type %d at %.0f %.0f %.0f\n", e.type, pos.x, pos.y, pos.z);
		}
	}
	// This game's own lasting effects the host's world no longer has: the fires and smoke its own script lit before it joined and, stopped, never
	// puts out (the host's script removes its own with REMOVE_PARTICLE_EFFECTS_IN_AREA). The map's own steam and fires are made for the
	// whole map at start in both games, so the host lists those; an effect near me that a full (uncapped) list has not had for 5 s goes.
	if(!FindPlayerPed()) return;	// (cutRange 0: every lasting effect in range is in the list, a full one too)
	CVector me = FindPlayerCoors(), other(remote.x, remote.y, remote.z);
	// a cut list (the nearest ones): only what lies well inside its farthest is judged (10 m: the players stand a little apart on the two
	// sides)
	float cut = h.cutRange - 10.0f;
	for(int k = 0; k < MAX_PARTICLEOBJECTS; k++){
		CParticleObject &po = gPObjectArray[k];
		bool mine = po.m_nState != POBJECTSTATE_FREE && PersistentFx(po.m_Type) && !po.m_bRemove
			&& (po.GetPosition() - me).MagnitudeSqr() < COOP_FX_KEEP_RANGE_M*COOP_FX_KEEP_RANGE_M;
		if(mine && h.cutRange)
			mine = cut > 0.0f
				&& ((po.GetPosition() - me).MagnitudeSqr() < cut*cut
					|| (haveRemote && (po.GetPosition() - other).MagnitudeSqr() < cut*cut));
		// the host's, made here
		for(int j = 0; mine && j < COOP_MIRROR_FX; j++) if(mirrorFx[j].po == &po && FxStillOurs(mirrorFx[j])) mine = false;
		if(!mine || ownListed[k]){
			ownMissSince[k] = 0;
			continue;
		}
		if(!ownMissSince[k]){
			ownMissSince[k] = now;
			continue;
		}
		if((int32)(now - ownMissSince[k]) < COOP_FX_MISS_MS) continue;
		printf("[COOP] effect type %d at %.0f %.0f %.0f: not in the host's world, this game's own removed\n",
			po.m_Type, po.GetPosition().x, po.GetPosition().y, po.GetPosition().z);
		po.RemoveObject();
		ownMissSince[k] = 0;
	}
}

void
ExpireFx(void)
{
	uint32 now = NowMs();
	for(int i = 0; i < COOP_MIRROR_FX; i++)
		if(!ListsStalled(now, COOP_FX_STALE_MS) && mirrorFx[i].po && (!mirrorFx[i].seen || (int32)(now - mirrorFx[i].seen) > COOP_FX_STALE_MS)){
			if(FxStillOurs(mirrorFx[i])) mirrorFx[i].po->RemoveObject();
			mirrorFx[i].po = nil;
		}
}

void
// link loss (remove: the host's fires and smoke went on in the solo world for good) or a restart (the engine freed them)
ClearMirrorFx(bool remove)
{
	for(int i = 0; i < COOP_MIRROR_FX; i++){
		if(remove && mirrorFx[i].po && FxStillOurs(mirrorFx[i])) mirrorFx[i].po->RemoveObject();
		mirrorFx[i].po = nil;
	}
}

// ---------------------------------------------------------------- map edits the script made
// same search the script commands use
static CEntity*
FindMapEntity(int model, const CVector &pos, float radius, bool forVisibility)
{
	int16 total = 0;
	CEntity *ents[16];
	if(forVisibility) CWorld::FindObjectsOfTypeInRange(model, pos, radius, true, &total, 16, ents, true, false, false, true, true);
	else CWorld::FindObjectsOfTypeInRange(model, pos, radius, true, &total, 16, ents, true, false, false, false, false);
	if(total == 0)
		CWorld::FindObjectsOfTypeInRangeSectorList(model, CWorld::GetBigBuildingList(LEVEL_GENERIC), pos, radius, true, &total, 16, ents);
	if(total == 0)
		CWorld::FindObjectsOfTypeInRangeSectorList(model, CWorld::GetBigBuildingList(CoopLevelAt(pos)), pos, radius, true, &total, 16,
			ents);
	CEntity *best = nil;
	float bd = 2.0f*radius;
	for(int i = 0; i < total; i++){
		float d = (ents[i]->GetPosition() - pos).Magnitude();
		if(d < bd){
			bd = d;
			best = ents[i];
		}
	}
	return best;
}

// host: the script's swaps and hidden things, hashed (each frame: the entities are not looked into, only named)
static uint32
EditsKey(void)
{
	uint32 key = 2166136261u;
	for(int i = 0; i < MAX_NUM_BUILDING_SWAPS; i++){
		const tBuildingSwap &b = CTheScripts::BuildingSwapArray[i];
		key = CoopFnv(key, (uint32)(uintptr_t)b.m_pBuilding);
		if(b.m_pBuilding) key = CoopFnv(CoopFnv(key, b.m_nOldModel), b.m_nNewModel);
	}
	for(int i = 0; i < MAX_NUM_INVISIBILITY_SETTINGS; i++) key = CoopFnv(key, (uint32)(uintptr_t)CTheScripts::InvisibilitySettingArray[i]);
	return key;
}

// host: what the script has swapped or hidden
void
SendEdits(bool full)
{
	if(!HavePeer()) return;
	if(!CoopListGoes(host.link.editGate, EditsKey(), full, NowMs(), COOP_LIST_GAP_MS)) return;
	static WorldEdit edits[MAX_NUM_BUILDING_SWAPS + MAX_NUM_INVISIBILITY_SETTINGS];
	int n = 0;
	for(int i = 0; i < MAX_NUM_BUILDING_SWAPS; i++){
		tBuildingSwap &b = CTheScripts::BuildingSwapArray[i];
		if(!b.m_pBuilding) continue;
		WorldEdit &e = edits[n++];
		e.kind = 1;
		e.modelA = b.m_nOldModel;
		e.modelB = b.m_nNewModel;
		e.pad = 0;
		e.x = b.m_pBuilding->GetPosition().x;
		e.y = b.m_pBuilding->GetPosition().y;
		e.z = b.m_pBuilding->GetPosition().z;
	}
	DropDeadInvisibility();
	for(int i = 0; i < MAX_NUM_INVISIBILITY_SETTINGS; i++){
		CEntity *en = CTheScripts::InvisibilitySettingArray[i];
		if(!en) continue;
		WorldEdit &e = edits[n++];
		e.kind = 2;
		e.modelA = en->GetModelIndex();
		e.modelB = 0;
		e.pad = 0;
		e.x = en->GetPosition().x;
		e.y = en->GetPosition().y;
		e.z = en->GetPosition().z;
	}
	static uint8 out[COOP_MAX_PACKET];
	EditHeader h;
	memset(&h, 0, sizeof(h));
	WireHead(h.head, COOP_EDIT_MAGIC);
	h.n = n;
	PacketOut w(out, sizeof(out));
	if(w.Add(&h, sizeof(h)) && w.AddList(edits, n, sizeof(WorldEdit))) w.Send();
}

// the script's invisibility list holds raw entity pointers: an object made from a map dummy is deleted by ManageObjects and its slot reused.
// This list is read only at save time in vanilla; sent and applied every second, a reused slot would hide or show an unrelated thing
template<class P> static bool
InPoolOf(P *pool, CEntity *e)
{
	for(int i = 0; i < pool->GetSize(); i++) if((CEntity*)pool->GetSlot(i) == e) return true;
	return false;
}

static void
DropDeadInvisibility(void)
{
	for(int i = 0; i < MAX_NUM_INVISIBILITY_SETTINGS; i++){
		CEntity *en = CTheScripts::InvisibilitySettingArray[i];
		if(en && !InPoolOf(CPools::GetObjectPool(), en) && !InPoolOf(CPools::GetDummyPool(), en) && !InPoolOf(CPools::GetBuildingPool(), en)
			&& !InPoolOf(CPools::GetTreadablePool(), en)){
			CTheScripts::InvisibilitySettingArray[i] = nil;
			printf("[COOP] invisibility setting %d: its entity is gone, dropped\n", i);
		}
	}
}

// the listed edit is this kind (1 swap, 2 hide) of this model (a swap: to this one too) within 3 m of the place
static bool
EditMatches(const WorldEdit &e, int kind, int modelA, int modelB, const CVector &pos)
{
	return e.kind == kind && e.modelA == modelA && (kind != 1 || e.modelB == modelB)
		&& (CVector(e.x, e.y, e.z) - pos).MagnitudeSqr() < COOP_EDIT_MATCH_M*COOP_EDIT_MATCH_M;
}

// a free mirror slot takes the host's object id and the object that stands for it here, with no motion, carrier or shot yet
static void
BindMirrorObj(MirrorObj *m, int32 id, CObject *o, const CVector &pos, bool ours)
{
	m->id = id;
	m->obj = o;
	m->objRef = CPools::GetObjectRef(o);
	m->pos = pos;
	m->ours = ours;
	m->moveAt = m->moveFor = 0;
	m->carrierRef = 0;
	m->histN = 0;
	m->shotAt = 0;
}

// guest: make the map match: apply what the host has, undo what it doesn't
void
HandleEditPacket(const uint8 *buf, int n)
{
	EditHeader h;
	memcpy(&h, buf, sizeof(h));
	if(n != (int)(sizeof(h) + h.n*sizeof(WorldEdit)) || !guest.guestActive || h.n > MAX_NUM_BUILDING_SWAPS + MAX_NUM_INVISIBILITY_SETTINGS)
		return;
	const WorldEdit *es = (const WorldEdit*)(buf + sizeof(h));
	DropDeadInvisibility();
	bool hostHasSwap[MAX_NUM_BUILDING_SWAPS] = {0};
	bool hostHasInvis[MAX_NUM_INVISIBILITY_SETTINGS] = {0};
	for(int i = 0; i < h.n; i++){
		WorldEdit e;
		memcpy(&e, &es[i], sizeof(e));
		// off the wire
		if(!CoopIndexOk(e.modelA, MODELINFOSIZE)
			|| (e.kind == 1 && (!CoopIndexOk(e.modelB, MODELINFOSIZE) || !CModelInfo::GetModelInfo(e.modelB))))
			continue;
		CVector pos(e.x, e.y, e.z);
		if(e.kind == 1){
			int have = -1;
			for(int k = 0; k < MAX_NUM_BUILDING_SWAPS; k++){
				tBuildingSwap &b = CTheScripts::BuildingSwapArray[k];
				if(b.m_pBuilding && EditMatches(e, 1, b.m_nOldModel, b.m_nNewModel, b.m_pBuilding->GetPosition())) have = k;
			}
			if(have >= 0){
				hostHasSwap[have] = true;
				continue;
			}
			CEntity *b = FindMapEntity(e.modelA, pos, 5.0f, false);
			if(!b) continue;
			((CBuilding*)b)->ReplaceWithNewModel(e.modelB);
			CTheScripts::AddToBuildingSwapArray((CBuilding*)b, e.modelA, e.modelB);
			printf("[COOP] map edit applied: building %s -> %s at %.0f %.0f %.0f\n",
				CModelInfo::GetModelInfo(e.modelA)->GetModelName(), CModelInfo::GetModelInfo(e.modelB)->GetModelName(), pos.x, pos.y,
				pos.z);
		}else if(e.kind == 2){
			int have = -1;
			for(int k = 0; k < MAX_NUM_INVISIBILITY_SETTINGS; k++){
				CEntity *en = CTheScripts::InvisibilitySettingArray[k];
				if(en && EditMatches(e, 2, en->GetModelIndex(), 0, en->GetPosition())) have = k;
			}
			if(have >= 0){
				hostHasInvis[have] = true;
				continue;
			}
			CEntity *en = FindMapEntity(e.modelA, pos, 5.0f, true);
			if(!en) continue;
			en->bIsVisible = false;
			CTheScripts::AddToInvisibilitySwapArray(en, false);
			printf("[COOP] map edit applied: %s hidden at %.0f %.0f %.0f\n",
				CModelInfo::GetModelInfo(e.modelA)->GetModelName(), pos.x, pos.y, pos.z);
		}
	}
	// edits only the guest has (its own script got further, or the host undid them)
	for(int k = 0; k < MAX_NUM_BUILDING_SWAPS; k++){
		tBuildingSwap &b = CTheScripts::BuildingSwapArray[k];
		if(!b.m_pBuilding || hostHasSwap[k]) continue;
		bool listed = false;
		for(int i = 0; i < h.n; i++)
			if(EditMatches(es[i], 1, b.m_nOldModel, b.m_nNewModel, b.m_pBuilding->GetPosition())) listed = true;
		if(listed) continue;
		b.m_pBuilding->ReplaceWithNewModel(b.m_nOldModel);
		b.m_pBuilding = nil;
		printf("[COOP] map edit undone: building swap %d\n", k);
	}
	for(int k = 0; k < MAX_NUM_INVISIBILITY_SETTINGS; k++){
		CEntity *en = CTheScripts::InvisibilitySettingArray[k];
		if(!en || hostHasInvis[k]) continue;
		bool listed = false;
		for(int i = 0; i < h.n; i++)
			if(EditMatches(es[i], 2, en->GetModelIndex(), 0, en->GetPosition())) listed = true;
		if(listed) continue;
		en->bIsVisible = true;
		CTheScripts::InvisibilitySettingArray[k] = nil;
		printf("[COOP] map edit undone: object %d visible again\n", k);
	}
}

// ---------------------------------------------------------------- world objects and fires
// a rocket, grenade or molotov in flight: a mission object to the engine, but each game flies its own (the host's are not listed, the guest's
// avatar fires its copy); listed, the host's rocket would match the guest's own as its twin, which its projectile code deletes under the record
bool
InFlight(CObject *o)
{
	for(int i = 0; i < NUM_PROJECTILES; i++)
		if(CProjectileInfo::ms_apProjectile[i] == o && CProjectileInfo::GetProjectileInfo(i)->m_bInUse) return true;
	return false;
}

// host: script-made objects near either player, and fires that are not on a vehicle
// Send on change: the full list (the round, fires, everything in range) still goes at 4 Hz; between those a PARTIAL list carries only the objects whose
// model, switches or pose differ from what was last sent (a pose counts at 2 cm / 1.2 degrees, at most every COOP_WORLD_MINGAP ms: a swinging door costs
// one object at ~30 Hz, not the whole list) and the fires when their set changed (a fire's strength is not a change).
// the world lists' number: kept across links, the guest keeps its watermark (guest.link.worldSeq) while it stays in this world through
// a relink, and a restarted count would be dropped there as old
static uint32 worldSeqOut;

static bool
PoseDiffers(const WorldObj &e, const WorldSent &l)
{
	float dx = e.pos[0] - l.pos[0], dy = e.pos[1] - l.pos[1], dz = e.pos[2] - l.pos[2];
	if(dx*dx + dy*dy + dz*dz > 0.0004f) return true;
	return e.mat[3]*l.mat[3] + e.mat[4]*l.mat[4] + e.mat[5]*l.mat[5] < 0.9998f
		|| e.mat[0]*l.mat[0] + e.mat[1]*l.mat[1] + e.mat[2]*l.mat[2] < 0.9998f;
}

// host: the world objects to list (near a player first, the far ones when farDue with what room is left) into objs; returns how many,
// listable how many there were without the cap (written)
static int
CollectObjects(WorldObj *objs, const CVector &me, const CVector &other, bool farDue, int &listable)
{
	int no = 0;
	float r2 = COOP_WORLD_RANGE_M*COOP_WORLD_RANGE_M;
	CObjectPool *op = CPools::GetObjectPool();
	// the objects near a player first, the far ones (1 Hz) with what room is left: a cap cuts the far ones
	for(int pass = 0; pass < 2; pass++)
	for(int i = 0; i < op->GetSize(); i++){
		CObject *o = op->GetSlot(i);
		// a crane's hook moves with its crane (the misc packet): listed too, it was posed twice a frame
		if(!o || (o->ObjectCreatedBy != MISSION_OBJECT && !CoopWorldObjToo(o)) || o->bIsPickup || InFlight(o) || CoopIsCraneHook(o))
			continue;
		bool far = (o->GetPosition() - me).MagnitudeSqr() > r2 && !(haveRemote && (o->GetPosition() - other).MagnitudeSqr() < r2)
			&& !NearCutscene(o->GetPosition());
		if(far != (pass == 1) || (far && !farDue)) continue;
		listable++;
		if(no == COOP_WORLD_MAX_OBJS) continue;
		WorldObj &e = objs[no++];
		CMatrix &m = o->GetMatrix();
		e.id = op->GetIndex(o);
		e.model = o->GetModelIndex();
		// 64/128: carried under the guest's / the host's RC car (the guest hangs it under the carrier: the list's pose trailed it)
		e.flags = (!o->bUsesCollision ? WOF_NOCOLLISION : 0) | (!o->bIsVisible ? WOF_INVISIBLE : 0) | (o->bHasBlip ? WOF_BLIP : 0)
			| (o->bRenderDamaged ? WOF_DAMAGED : 0)
			| (o->bDrawLast ? WOF_DRAWLAST : 0) | (far ? WOF_FAR : 0) | CoopObjCarried(o) | CoopObjAreaBits(o);
		PackMatrix9(e.mat, m);
		PackVec(e.pos, m.GetPosition());
	}
	return no;
}

// host: the fires to list into fires, the nearest to either player when more burn in range than the list holds; returns how many
static int
CollectFires(WorldFire *fires, const CVector &me, const CVector &other)
{
	int nf = 0;
	float r2 = COOP_WORLD_RANGE_M*COOP_WORLD_RANGE_M;
	// more fires can burn in range than the list holds: the nearest to either player go
	int fireAt[NUM_FIRES];
	float fireD[NUM_FIRES];
	int nfc = 0;
	for(int i = 0; i < NUM_FIRES; i++){
		CFire &f = gFireManager.m_aFires[i];
		if(!f.m_bIsOngoing || f.m_pEntity) continue;	// fires on cars travel with the car's own state
		float d2 = NearerPlayerDist2(f.m_vecPos, me, other);
		if(NearCutscene(f.m_vecPos)) d2 = 0.0f;
		else if(d2 > r2) continue;
		fireAt[nfc] = i;
		fireD[nfc] = d2;
		nfc++;
	}
	if(nfc > COOP_WORLD_MAX_FIRES){
		NearestFirst(fireAt, fireD, nfc, COOP_WORLD_MAX_FIRES);
		std::sort(fireAt, fireAt + COOP_WORLD_MAX_FIRES);	// back in slot order: the fires' key below does not change as the players move
		static uint32 said;
		// always on
		if(CoopEvery(said, 10000)){
			printf("[COOP] fires: %d burning in range of the players, the nearest %d sent\n", nfc, COOP_WORLD_MAX_FIRES);
		}
		nfc = COOP_WORLD_MAX_FIRES;
	}
	for(int c = 0; c < nfc; c++){
		CFire &f = gFireManager.m_aFires[fireAt[c]];
		fires[nf].x = f.m_vecPos.x;
		fires[nf].y = f.m_vecPos.y;
		fires[nf].z = f.m_vecPos.z;
		fires[nf].strength = f.m_fStrength;
		nf++;
	}
	return nf;
}

// host: the partial list: keeps in objs the first no objects that differ from what the guest was last sent (at most partialCap);
// returns how many
static int
PartialFilter(WorldObj *objs, int no, uint32 nowMs)
{
	int kept = 0;
	for(int i = 0; i < no; i++){
		WorldObj &e = objs[i];
		WorldSent &l = HostTables().worldSent[CoopHandleSlot(e.id) & (COOP_OBJECT_SLOTS-1)];
		if(l.used && (int32)(nowMs - l.at) < COOP_WORLD_MINGAP) continue;
		bool diff = !l.used || l.model != e.model || ((l.flags ^ e.flags) & ~WOF_FAR) || PoseDiffers(e, l);
		if(diff && coopAudit){
			static uint32 said;
			if(CoopEveryAt(nowMs, said, 500)){
				printf("[COOP] world partial: object %d (%s) new %d model %d flags %d pose %d\n",
					e.id, CModelInfo::GetModelInfo(e.model)->GetModelName(), !l.used, l.model != e.model, ((l.flags ^ e.flags) & (WOF_FAR - 1)),
					PoseDiffers(e, l));
			}
		}
		// a budget: the rest wait for a later frame (their last-sent time is the oldest, so they go first then)
		if(diff){
			objs[kept++] = e;
			if(kept == partialCap) break;
		}
	}
	return kept;
}

// host: remember what goes out to the guest, the reference of the next partial list
static void
RememberSent(const WorldObj *objs, int no, uint32 nowMs)
{
for(int i = 0; i < no; i++){	// remember what goes out
	const WorldObj &e = objs[i];
	WorldSent &l = HostTables().worldSent[CoopHandleSlot(e.id) & (COOP_OBJECT_SLOTS-1)];
	l.used = true;
	l.model = e.model;
	l.flags = e.flags;
	memcpy(l.mat, e.mat, sizeof(l.mat));
	memcpy(l.pos, e.pos, sizeof(l.pos));
	l.at = nowMs;
}
}

// one part of the world list in out: the head with nObjs objects, then its fires; its length
static int
WorldPart(uint8 *out, WorldHeader &h, const WorldObj *objs, int nObjs, const WorldFire *fires)
{
	h.nObjs = nObjs;
	memcpy(out, &h, sizeof(h));
	memcpy(out + sizeof(h), objs, nObjs*sizeof(WorldObj));
	memcpy(out + sizeof(h) + nObjs*sizeof(WorldObj), fires, h.nFires*sizeof(WorldFire));
	return sizeof(h) + nObjs*sizeof(WorldObj) + h.nFires*sizeof(WorldFire);
}

void
SendWorld(bool floor)
{
	if(!HavePeer() || !FindPlayerPed()) return;
	if(!floor && noSendChange) return;
	static WorldObj objs[COOP_WORLD_MAX_OBJS];
	static WorldFire fires[COOP_WORLD_MAX_FIRES];
	CVector me = FindPlayerCoors();
	CVector other(remote.x, remote.y, remote.z);
	// a cadence (every fourth full list): any start will do
	static int farRound;
	// objects out of everyone's range ride along at 1 Hz, flag 32: the guest's own twins of main-script objects (the road blocks between
	// the cities) learn the host deleted them
	bool farDue = floor && (farRound++ & 3) == 0;
	int listable = 0;	// how many the list would carry without its cap
	int no = CollectObjects(objs, me, other, farDue, listable);
	if(listable > no){	// always on, at most every 10 s
		static uint32 said;
		if(CoopEvery(said, 10000)){
			printf("[COOP] world objects: %d to list, %d fit (the far ones cut): no full round\n", listable, no);
		}
	}
	int nf = CollectFires(fires, me, other);
	uint32 nowMs = NowMs();
	uint32 fk = nf;	// the fires' key: how many and where (strength is not a change)
	for(int i = 0; i < nf; i++)
		fk = fk*31 + (uint32)(int32)(fires[i].x*2.0f) + 7*(uint32)(int32)(fires[i].y*2.0f) + 13*(uint32)(int32)(fires[i].z*2.0f);
	bool sendFires = floor;
	if(!floor){	// the partial list: what differs from what the guest was last sent
		no = PartialFilter(objs, no, nowMs);
		sendFires = (!host.link.worldFiresKnown || fk != host.link.worldKeyFires)
			&& (!host.link.worldFiresAt || CoopElapsed(nowMs, host.link.worldFiresAt) >= COOP_WORLD_MINGAP);
		if(!no && !sendFires) return;
		if(!sendFires) nf = 0;
	}
	if(sendFires){
		host.link.worldKeyFires = fk;
		host.link.worldFiresKnown = true;
		host.link.worldFiresAt = nowMs;
	}
	// remember what goes out
	RememberSent(objs, no, nowMs);
	uint32 seq = ++worldSeqOut;
	static uint8 out[COOP_MAX_PACKET];
	for(int at = 0, first = 1; at < no || first; first = 0){
		WorldHeader h;
		memset(&h, 0, sizeof(h));
		WireHead(h.head, COOP_WORLD_MAGIC);
		h.round = floor && farDue && listable == no;	// a full list (the cap not hit): what the guest's own objects are checked against
		h.roundObjs = no;
		h.first = floor && first;
		h.partial = !floor;
		h.seq = seq;
		h.sentMs = NowMs();
		h.nFires = first ? nf : 0;
		// as many objects as fit one datagram of the wire limit with the fires (the guest counts a round's objects over its parts)
		int most = Min(no - at, COOP_WORLD_OBJS_PER_PACKET);
		int len = WorldPart(out, h, objs + at, most, fires);
		if(PackedLength(out, len) > WireLimit() && most > 1){
			int fits = 0, over = most;	// fits: known to fit (or the one object every part carries); over: known not to
			while(over - fits > 1){
				int mid = (fits + over)/2;
				if(PackedLength(out, WorldPart(out, h, objs + at, mid, fires)) <= WireLimit())
					fits = mid;
				else
					over = mid;
			}
			len = WorldPart(out, h, objs + at, Max(fits, 1), fires);
		}
		memcpy(&h, out, sizeof(h));
		Out(out, len);
		at += h.nObjs;
		if(h.nObjs == 0) break;
	}
}

static bool applyingGlass;	// a window is being cracked/broken from the other side: not reported back
static bool applyingObjects;

bool CCoop::ApplyingObjects(void) { return applyingObjects; }

static bool
Disturbed(CObject *o)
{
	if(!o->GetIsStatic() || o->bRenderDamaged || !o->bIsVisible || !o->bUsesCollision) return true;
	return (o->GetPosition() - o->m_objectMatrix.GetPosition()).MagnitudeSqr() > 0.01f
		|| Abs(o->GetUp().z - o->m_objectMatrix.GetUp().z) > 0.02f;
}

// BrkHeader.pad: a list of what changed only (0, an older host too: the full one). An older guest does not look: it puts a thing back 1.5 s
// after the last list that named it, and the full list comes twice a second
enum { BRK_LIST_PARTIAL = 1 };

// host: one more list to go: the entries a partial one is for (the full one: all), noted as sent; how many
static int
FilterBreakables(BrkEntry *ent, const int *slot, int n, bool full, uint32 now)
{
	int kept = 0;
	for(int i = 0; i < n; i++){
		BrkSent &s = HostTables().brkSent[slot[i]];
		const BrkEntry &e = ent[i];
		bool look = e.flags != s.e.flags || e.model != s.e.model || memcmp(e.key, s.e.key, sizeof(e.key));
		bool motion = (e.flags & BRK_MOVING) || memcmp(e.pos, s.e.pos, sizeof(e.pos)) || memcmp(e.mat, s.e.mat, sizeof(e.mat));
		if(!full && !CoopEntryGoes(now, s.at, look, motion, s.again, COOP_ENTRY_MS)) continue;
		s.again = !s.at || look;
		s.e = e;
		s.at = now;
		ent[kept++] = e;	// (kept <= i)
	}
	return kept;
}

// host: the map objects near the guest that are knocked over, smashed or broken: all of them (full), or those that changed
void
SendBreakables(bool full)
{
	if(!HavePeer() || !haveRemote) return;
	uint32 now = NowMs();
	if(!full && CoopWithin(now, host.link.brkListAt, COOP_LIST_GAP_MS)) return;
	CVector g(remote.x, remote.y, remote.z);
	static int entSlot[COOP_BRK_MAX];	// style-ok: function-static, scratch for ent below
	static BrkEntry ent[COOP_BRK_MAX];
	static float entD[COOP_BRK_MAX];
	int n = 0, found = 0;
	CObjectPool *op = CPools::GetObjectPool();
	for(int i = 0; i < op->GetSize(); i++){
		CObject *o = op->GetSlot(i);
		uint32 &sentAt = HostTables().brkSent[i & (COOP_OBJECT_SLOTS-1)].at;
		uint32 wasSentAt = sentAt;
		sentAt = 0;	// out of the list, unless it gets past these: back in it, it goes at once
		if(!o || o->ObjectCreatedBy != GAME_OBJECT) continue;
		bool glass = IsGlass(o->GetModelIndex());	// windows: cracked or broken (CGlass moves a broken one 100 m down)
		if(glass ? !(o->bGlassCracked || o->bGlassBroken) : !Disturbed(o)) continue;
		float d = (o->m_objectMatrix.GetPosition() - g).Magnitude2D();
		if(d > COOP_REAL_OBJ_M) continue;	// the guest only has real objects within 100 m
		sentAt = wasSentAt;
		found++;
		int at = n;
		// full: the nearest to the guest stay listed (in slot order a pushed lamp post would go back and forth as others come and go)
		if(n == COOP_BRK_MAX){
			at = 0;
			for(int k = 1; k < n; k++) if(entD[k] > entD[at]) at = k;
			if(d >= entD[at]) continue;
		}else n++;
		entD[at] = d;
		entSlot[at] = i & (COOP_OBJECT_SLOTS-1);
		BrkEntry &e = ent[at];
		e.model = o->GetModelIndex();
		e.flags = glass
			? (o->bGlassCracked ? BRK_CRACKED : 0) | (o->bGlassBroken ? BRK_BROKEN : 0)
			: (!o->GetIsStatic() ? BRK_MOVING : 0) | (o->bRenderDamaged ? BRK_DAMAGED : 0) | (!o->bIsVisible ? BRK_HIDDEN : 0)
				| (!o->bUsesCollision ? BRK_NOCOL : 0);
		e.pad = 0;
		memcpy(e.key, &o->m_objectMatrix.GetPosition(), 12);
		memcpy(&e.mat[0], &o->GetRight(), 12);
		memcpy(&e.mat[3], &o->GetForward(), 12);
		memcpy(&e.mat[6], &o->GetUp(), 12);
		memcpy(e.pos, &o->GetPosition(), 12);
		memcpy(e.speed, &o->m_vecMoveSpeed, 12);
		memcpy(e.turn, &o->m_vecTurnSpeed, 12);
	}
	if(found > n){	// always on, at most every 10 s
		static uint32 said;
		if(CoopEvery(said, 10000)){
			printf("[COOP] breakables: %d disturbed near the guest, the nearest %d sent\n", found, n);
		}
	}
	n = FilterBreakables(ent, entSlot, n, full, now);
	if(!full && !n) return;
	host.link.brkListAt = now;
	static uint8 out[COOP_MAX_PACKET];
	const int per = (sizeof(out) - sizeof(BrkHeader))/sizeof(BrkEntry);
	for(int at = 0; at < n || at == 0;){	// an empty list too: it tells the guest to put everything back
		BrkHeader h;
		WireHead(h.head, COOP_BRK_MAGIC);	// (an initializer list filled the head's version, sender and protocol wrong: every list was dropped)
		h.pad = full ? 0 : BRK_LIST_PARTIAL;
		int most = Min(n - at, per);
		h.n = (uint16)most;
		memcpy(out, &h, sizeof(h));
		memcpy(out + sizeof(h), ent + at, most*sizeof(BrkEntry));
		h.n = (uint16)Max(Min(most, 1), WireFitCount(out, sizeof(h), sizeof(BrkEntry), most));	// at least one a part, fitting or not
		memcpy(out, &h, sizeof(h));
		Out(out, sizeof(h) + h.n*sizeof(BrkEntry));
		if(n == 0) break;
		at += h.n;
	}
}

static CObject*
FindMapObject(int model, const CVector &key)
{
	CObjectPool *op = CPools::GetObjectPool();
	for(int i = 0; i < op->GetSize(); i++){
		CObject *o = op->GetSlot(i);
		if(o && o->ObjectCreatedBy == GAME_OBJECT && o->GetModelIndex() == model
			&& (o->m_objectMatrix.GetPosition() - key).MagnitudeSqr() < COOP_OBJ_MATCH_SQ)
			return o;
	}
	return nil;
}

void
RestoreMapObject(CObject *o)
{
	CWorld::Remove(o);
	o->GetMatrix() = o->m_objectMatrix;
	o->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
	o->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
	o->SetIsStatic(true);
	o->bInfiniteMass = true;
	o->bIsVisible = true;
	o->bUsesCollision = true;
	o->bRenderDamaged = false;
	o->bHasBeenDamaged = false;
	o->bGlassCracked = false;
	o->bGlassBroken = false;
	o->GetMatrix().UpdateRW();
	o->UpdateRwFrame();
	CWorld::Add(o);
}

// guest, the link lost (ClearMirrors): knocked-over map objects stand up again
void
ClearBreakables(void)
{
	for(int k = 0; k < COOP_BRK_MAX; k++){
		if(!guest.brkApplied[k].seen) continue;
		CObject *o = CPools::GetObject(guest.brkApplied[k].ref);
		if(o && o->GetModelIndex() == guest.brkApplied[k].model) RestoreMapObject(o);
		guest.brkApplied[k].seen = 0;
	}
}

// guest, the link lost (ClearMirrors): the copies of the host's objects go (this game's own twins stay, scripts keep pointers to them)
void
ClearWorldObjects(void)
{
	for(int i = 0; i < COOP_WORLD_MAX_OBJS; i++)
		if(guest.mirrorObjs[i].obj){
			if(!guest.mirrorObjs[i].ours && ObjAlive(guest.mirrorObjs[i].obj, guest.mirrorObjs[i].objRef)){
				CWorld::Remove(guest.mirrorObjs[i].obj);
				CWorld::RemoveReferencesToDeletedObject(guest.mirrorObjs[i].obj);
				delete guest.mirrorObjs[i].obj;
			}
			guest.mirrorObjs[i].obj = nil;
		}
}
// guest: the bookkeeping slot of a breakable the host lists (found or taken free), stamped seen now; false: no slot left, the entry is skipped
static bool
NoteBreakApplied(const BrkEntry &e, const CVector &key, CObject *o, uint32 now)
{
	BrkApplied *slot = nil, *free = nil;
	for(int k = 0; k < COOP_BRK_MAX; k++){
		if(guest.brkApplied[k].seen && guest.brkApplied[k].model == e.model && (guest.brkApplied[k].key - key).MagnitudeSqr() < COOP_OBJ_MATCH_SQ)
			slot = &guest.brkApplied[k];
		if(!guest.brkApplied[k].seen && !free) free = &guest.brkApplied[k];
	}
	if(!slot && !free) return false;
	if(!slot){
		slot = free;
		slot->model = e.model;
		slot->key = key;
	}
	slot->ref = CPools::GetObjectRef(o);
	slot->seen = now;
	return true;
}

// guest: a window the host lists cracked or broken: the engine's own crack or shatter (shards, sound), not reported back
static void
ApplyWindowBreak(const BrkEntry &e, const CVector &key, CObject *o)
{
	applyingGlass = true;
	if((e.flags & BRK_BROKEN) && !o->bGlassBroken){
		CGlass::WindowRespondsToCollision(o, 0.0f, CVector(0.0f, 0.0f, 0.0f), o->GetPosition(), false);
		printf("[COOP] window %s at %.0f %.0f %.0f broken from the host\n",
			CModelInfo::GetModelInfo(e.model)->GetModelName(), key.x, key.y, key.z);
	}else if((e.flags & BRK_CRACKED) && !o->bGlassCracked){
		o->bGlassCracked = true;
		printf("[COOP] window %s at %.0f %.0f %.0f cracked from the host\n",
			CModelInfo::GetModelInfo(e.model)->GetModelName(), key.x, key.y, key.z);
	}
	applyingGlass = false;
}

// guest: a breakable the host lists damaged, smashed or moved: the engine's own damage, then the host's pose and motion (not beside the
// car this guest drives: its own physics decide there)
static void
ApplyBreakable(const BrkEntry &e, const CVector &key, CObject *o)
{
	applyingObjects = true;
	for(int k = 0; k < 2 && (((e.flags & BRK_DAMAGED) && !o->bRenderDamaged) || ((e.flags & BRK_HIDDEN) && o->bIsVisible)); k++)
		o->ObjectDamage(100000.0f);	// the engine's own change/smash, with its debris
	applyingObjects = false;
	// beside the car this guest drives: its own physics decide where the thing lies; the host's pose at 10 Hz would teleport a toppled
	// post into the car
	if(CCoop::OwnCarMayBreak(o)){
		if(worldLog)
			printf("[COOP] breakable %s at %.0f %.0f %.0f: flags %d, left to my car\n",
				CModelInfo::GetModelInfo(e.model)->GetModelName(), key.x, key.y, key.z, e.flags);
		return;
	}
	CWorld::Remove(o);
	CMatrix &m = o->GetMatrix();
	SetMatrix9(m, e.mat);
	m.GetPosition() = WireVec(e.pos);
	m.UpdateRW();
	o->UpdateRwFrame();
	o->bRenderDamaged = (e.flags & BRK_DAMAGED) != 0;
	o->bIsVisible = !(e.flags & BRK_HIDDEN);
	o->bUsesCollision = !(e.flags & BRK_NOCOL);
	o->bHasBeenDamaged = true;
	if(e.flags & BRK_MOVING){	// falling or rolling: local physics carries it between packets
		o->bInfiniteMass = false;
		o->SetIsStatic(false);
		o->m_vecMoveSpeed = WireVec(e.speed);
		o->m_vecTurnSpeed = WireVec(e.turn);
	}else{
		o->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
		o->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
		o->SetIsStatic(true);
		o->bInfiniteMass = true;
	}
	CWorld::Add(o);	// puts a non-static object on the moving list itself (a second AddToMovingList would leave a dangling node)
	if(worldLog)
		printf("[COOP] breakable %s at %.0f %.0f %.0f: flags %d\n",
			CModelInfo::GetModelInfo(e.model)->GetModelName(), key.x, key.y, key.z, e.flags);
}

// guest: what the host no longer lists is as the map placed it again
static void
RestoreUnlistedBreakables(uint32 now)
{
	for(int k = 0; k < COOP_BRK_MAX; k++){
		BrkApplied &a = guest.brkApplied[k];
		if(!a.seen || (int32)(now - a.seen) < 1500) continue;
		CObject *o = CPools::GetObject(a.ref);
		// not while my car is on or beside it (put back once the car has left and the host still does not list it)
		if(o && CCoop::OwnCarMayBreak(o)) continue;
		if(o && o->GetModelIndex() == a.model && (o->m_objectMatrix.GetPosition() - a.key).MagnitudeSqr() < COOP_OBJ_MATCH_SQ) RestoreMapObject(o);
		a.seen = 0;
	}
}

void
HandleBreakPacket(const uint8 *buf, int n)
{
	BrkHeader h;
	if(n < (int)sizeof(h) || !guest.guestActive) return;
	memcpy(&h, buf, sizeof(h));
	if(n != (int)(sizeof(h) + h.n*sizeof(BrkEntry))) return;
	uint32 now = NowMs();
	for(int i = 0; i < h.n; i++){
		BrkEntry e;
		memcpy(&e, buf + sizeof(h) + i*sizeof(BrkEntry), sizeof(e));
		if(!CoopFinite(e.key, 3) || !CoopFinite(e.mat, 9) || !CoopFinite(e.pos, 3) || !CoopFinite(e.speed, 3) || !CoopFinite(e.turn, 3)) continue;
		CVector key = WireVec(e.key);
		CObject *o = FindMapObject(e.model, key);
		if(!o) continue;	// still a dummy here (beyond the range of real objects): applied once it becomes real
		if(!NoteBreakApplied(e, key, o, now)) continue;
		if(IsGlass(e.model)){	// a window: the engine's own crack/shatter (shards, sound), nothing else to copy
			ApplyWindowBreak(e, key, o);
			continue;
		}
		ApplyBreakable(e, key, o);
	}
	// what the host no longer lists is as the map placed it again (a partial list says nothing of the others)
	if(!(h.pad & BRK_LIST_PARTIAL)) RestoreUnlistedBreakables(now);
}

// guest: the world list packet's clock offset, drops dead mirror objects, the list order and the round count; false: a list older than the
// newest, dropped
static bool
BookkeepWorldPacket(const WorldHeader &h, uint32 now)
{
	{
		float off = (float)(int32)(now - h.sentMs);
		if(!guest.link.worldClockKnown || off < guest.link.worldClockOff){
			guest.link.worldClockOff = off;
			guest.link.worldClockKnown = true;
		}
		else guest.link.worldClockOff += 0.02f;
	}
	for(int i = 0; i < COOP_WORLD_MAX_OBJS; i++)
		if(guest.mirrorObjs[i].obj && !ObjAlive(guest.mirrorObjs[i].obj, guest.mirrorObjs[i].objRef)) guest.mirrorObjs[i].obj = nil;
	// a list older than the newest (reordered) would undo a door's newer pose; the packets of one list share a seq
	if(guest.link.worldSeqKnown && (int32)(h.seq - guest.link.worldSeq) < 0) return false;
	guest.link.worldSeq = h.seq;
	guest.link.worldSeqKnown = true;
	if(!h.partial){	// a partial list (what changed) is no part of a round
		if(h.first) guest.worldRoundGot = 0;
		guest.worldRoundGot += h.nObjs;
	}
	return true;
}

// guest: the mirror slot of a listed world object: the one already bound, else this game's own twin or a new copy bound to a free slot;
// nil: none (no free slot, unknown or unloaded model, a far one without a twin, the object pool full), the entry is skipped
static MirrorObj*
FindOrMakeMirrorObj(const WorldObj &w, const CVector &pos, bool far)
{
	MirrorObj *m = nil, *freeSlot = nil;
	for(int k = 0; k < COOP_WORLD_MAX_OBJS; k++){
		if(guest.mirrorObjs[k].obj && guest.mirrorObjs[k].id == w.id){
			m = &guest.mirrorObjs[k];
			break;
		}
		if(!guest.mirrorObjs[k].obj && !freeSlot) freeSlot = &guest.mirrorObjs[k];
	}
	if(!m){
		if(!freeSlot || GuestSpawnedObjListed(w.id, w.model, pos)) return nil;	// one a mod made here: this game has the original
		CBaseModelInfo *mi = w.model >= 0 && w.model < MODELINFOSIZE ? CModelInfo::GetModelInfo(w.model) : nil;
		if(!mi) return nil;
		// a far one is only matched with this game's own copy, nothing is made: its model is not needed (asked for, it would stay pinned
		// out of range)
		if(!far && (!CStreaming::HasModelLoaded(w.model) || !mi->GetRwObject())){
			static uint32 lastNote;
			if(worldLog && CoopEvery(lastNote, 3000)){
				printf("[COOP] world object model %d (%s) not loaded here yet, requesting\n", w.model, mi->GetModelName());
			}
			CStreaming::RequestModel(w.model, STREAMFLAGS_DONT_REMOVE);
			return nil;
		}
		// the guest's own script may have made the same prop already: the nearest unclaimed one of that model within 10 m (a door the host
		// has already slid open is up to 7.5 m from its closed twin)
		CObject *twin = nil;
		float best = COOP_TWIN_M*COOP_TWIN_M;
		CObjectPool *pool = CPools::GetObjectPool();
		for(int k = 0; k < pool->GetSize(); k++){
			CObject *c = pool->GetSlot(k);
			// a pickup's object is the engine's to delete (the host sends none)
			if(!c || c->ObjectCreatedBy != MISSION_OBJECT || c->bIsPickup || c->GetModelIndex() != w.model || InFlight(c)) continue;
			float d2 = (c->GetPosition() - pos).MagnitudeSqr();
			if(d2 >= best) continue;
			bool claimed = false;
			for(int j = 0; j < (int)ARRAY_SIZE(guest.mirrorObjs) && !claimed; j++) if(guest.mirrorObjs[j].obj == c) claimed = true;
			if(!claimed){
				twin = c;
				best = d2;
			}
		}
		if(twin){
			// pos: where it stands here (the host's pose below moves it if that differs); ours: never deleted (scripts keep pointers to it)
			BindMirrorObj(freeSlot, w.id, twin, twin->GetPosition(), true);
			m = freeSlot;
			if(best > 0.25f)
				printf("[COOP] world object %s: this game's own copy is %.1f m from the host's, moved there\n",
					CModelInfo::GetModelInfo(w.model)->GetModelName(), Sqrt(best));
		}else if(far) return nil;
		else{
			CObject *o = new CObject(w.model, false);
			if(!o) return nil;	// the object pool is full
			o->ObjectCreatedBy = MISSION_OBJECT;
			o->SetPosition(pos);
			SetMatrix9(o->GetMatrix(), w.mat);
			o->GetMatrix().UpdateRW();
			o->UpdateRwFrame();
			CWorld::Add(o);
			BindMirrorObj(freeSlot, w.id, o, pos, false);
			m = freeSlot;
			printf("[COOP] world object %s mirrored\n", CModelInfo::GetModelInfo(w.model)->GetModelName());
		}
	}
	return m;
}

// guest: the car a listed world object rides under here (an RC car carrying it), kept in m->carrierRef
static void
ResolveCarrier(MirrorObj *m, const WorldObj &w, const CVector &pos)
{
	if(!(w.flags & (WOF_CARRIED_GUEST | WOF_CARRIED_HOST))) m->carrierRef = 0;
	// its carrier here: WOF_CARRIED_GUEST my own RC car, WOF_CARRIED_HOST the nearest other car within 4 m (the host's RC)
	else if(!m->carrierRef || !CPools::GetVehicle(m->carrierRef)){
		CVehicle *rc = CWorld::Players[0].m_pRemoteVehicle, *best = (w.flags & WOF_CARRIED_GUEST) ? rc : nil;
		float bd = COOP_CARRIER_M*COOP_CARRIER_M;
		CVehiclePool *vp = CPools::GetVehiclePool();
		for(int k = 0; k < vp->GetSize() && (w.flags & WOF_CARRIED_HOST); k++){
			CVehicle *v = vp->GetSlot(k);
			if(v && v != rc && (v->GetPosition() - pos).MagnitudeSqr() < bd){
				bd = (v->GetPosition() - pos).MagnitudeSqr();
				best = v;
			}
		}
		m->carrierRef = best ? CPools::GetVehicleRef(best) : 0;
		// always on
		if(best)
			printf("[COOP] world object %s carried under %s %d\n",
				CModelInfo::GetModelInfo(w.model)->GetModelName(), best == rc && rc ? "my RC car" : "car", m->carrierRef);
	}
}

// guest: what the host's script switched on a mirrored world object (collision, visibility, blip, damage, draw order, area)
static void
ApplyObjSwitches(MirrorObj *m, const WorldObj &w, uint32 now)
{
	bool col = !(w.flags & WOF_NOCOLLISION), vis = !(w.flags & WOF_INVISIBLE), blip = (w.flags & WOF_BLIP) != 0,
		dmg = (w.flags & WOF_DAMAGED) != 0, last = (w.flags & WOF_DRAWLAST) != 0;
	// my bullet broke it here: the host's list still has it until my hit gets there
	if(m->shotAt && (int32)(now - m->shotAt) < 1500){
		col = col && m->obj->bUsesCollision;
		vis = vis && m->obj->bIsVisible;
	}
	CoopObjSetArea(m->obj, w.flags);
	if(m->obj->bUsesCollision != col || m->obj->bIsVisible != vis || m->obj->bHasBlip != blip || m->obj->bRenderDamaged != dmg
		|| m->obj->bDrawLast != last){
		m->obj->bUsesCollision = col;
		m->obj->bIsVisible = vis;
		m->obj->bHasBlip = blip;
		m->obj->bRenderDamaged = dmg;
		m->obj->bDrawLast = last;
		printf("[COOP] world object %s: collision %d visible %d blip %d damaged %d from the host\n",
			CModelInfo::GetModelInfo(w.model)->GetModelName(), (int)col, (int)vis, (int)blip, (int)dmg);
	}
}

// guest: a mirrored world object moved or turned on the host: glide there and record its path by the host's clock (sentMs)
static void
SetGlideTarget(MirrorObj *m, const WorldObj &w, const CVector &pos, uint32 sentMs, uint32 now)
{
	CVector hostFwd = WireVec(w.mat + 3), hostRight = WireVec(w.mat);
	// against the pose it is gliding to, not the one it is drawn at: a list repeating the target mid-glide is no new turn
	CVector refFwd = m->moveFor ? WireVec(m->toMat + 3) : m->obj->GetForward(),
		refRight = m->moveFor ? WireVec(m->toMat) : m->obj->GetRight();
	bool turned = DotProduct(hostFwd, refFwd) < 0.9998f || DotProduct(hostRight, refRight) < 0.9998f;
	if(turned && worldLog)
		printf("[COOP] world object %s turned to heading %.0f at wall %u\n",
			CModelInfo::GetModelInfo(w.model)->GetModelName(), RADTODEG(Atan2(-hostFwd.x, hostFwd.y)), now);
	// it moved or turned: glide there over the interval the host's changes come at (snapped at 4 Hz a door swung in steps)
	if((pos - m->pos).MagnitudeSqr() > 0.0004f || turned){
		CMatrix &cm = m->obj->GetMatrix();
		m->fromPos = m->obj->GetPosition();
		PackMatrix9(m->fromMat, cm);
		m->toPos = pos;
		memcpy(m->toMat, w.mat, sizeof(m->toMat));
		// a fixed span, not the time since the last change (250 ms at the 4 Hz list, collapsing to a 60 ms floor when changes come every
		// frame); 100 ms: shorter spans turn a door 30 degrees and more in a frame when jitter bunches its updates
		m->moveFor = glideMs;
		m->moveAt = now;
		if((pos - m->pos).MagnitudeSqr() > 0.0004f){	// its path, by the host's clock
			// a host restart or a reordered list: start over
			if(m->histN && (int32)(sentMs - m->histAt[m->histN - 1]) <= 0) m->histN = 0;
			// it stood still till just now (else it would creep from its last move)
			if(m->histN && (int32)(sentMs - m->histAt[m->histN - 1]) > 300){
				m->hist[0] = m->pos;
				m->histAt[0] = sentMs - 50;
				m->histN = 1;
			}
			if(m->histN == ARRAY_SIZE(m->hist)){
				memmove(m->hist, m->hist + 1, sizeof(m->hist) - sizeof(m->hist[0]));
				memmove(m->histAt, m->histAt + 1, sizeof(m->histAt) - sizeof(m->histAt[0]));
				m->histN--;
			}
			if(!m->histN){
				m->hist[0] = m->pos;
				m->histAt[0] = sentMs - 50;
				m->histN = 1;
			}
			m->hist[m->histN] = pos;
			m->histAt[m->histN] = sentMs;
			m->histN++;
		}
		m->pos = pos;
		// a warp, not a motion: at once
		if((pos - m->fromPos).MagnitudeSqr() > COOP_OBJ_WARP_M*COOP_OBJ_WARP_M){
			m->moveFor = 1;
			m->histN = 0;
		}
	}
}

// guest: the host's full world list is in: this game's own script objects none of it matched are hidden (the host deleted them)
static void
HideUnlistedOwnObjects(void)
{
	CObjectPool *pool = CPools::GetObjectPool();
	for(int k = 0; k < pool->GetSize(); k++){
		CObject *c = pool->GetSlot(k);
		if(!c || c->ObjectCreatedBy != MISSION_OBJECT || c->bIsPickup || InFlight(c) || CoopIsCraneHook(c)
			|| (!c->bIsVisible && !c->bUsesCollision))
			continue;
		bool claimed = false;
		for(int j = 0; j < COOP_WORLD_MAX_OBJS && !claimed; j++) if(guest.mirrorObjs[j].obj == c) claimed = true;
		if(claimed || IsGuestSpawnedObj(c)) continue;
		printf("[COOP] world object %s at %.0f %.0f %.0f: not in the host's list, this game's own copy hidden\n",
			CModelInfo::GetModelInfo(c->GetModelIndex())->GetModelName(), c->GetPosition().x, c->GetPosition().y, c->GetPosition().z);
		c->bIsVisible = false;
		c->bUsesCollision = false;
	}
}

// guest: start the fires the host's list has and this game lacks
static void
StartListedFires(const uint8 *q, int nFires)
{
	for(int i = 0; i < nFires; i++, q += sizeof(WorldFire)){
		WorldFire f;
		memcpy(&f, q, sizeof(f));
		CVector fp(f.x, f.y, f.z);
		bool have = false;
		for(int k = 0; k < NUM_FIRES && !have; k++)
			if(gFireManager.m_aFires[k].m_bIsOngoing && !gFireManager.m_aFires[k].m_pEntity
				&& (gFireManager.m_aFires[k].m_vecPos - fp).MagnitudeSqr() < COOP_SAME_FIRE_M*COOP_SAME_FIRE_M) have = true;
		if(have) continue;
		for(int k = 0; k < COOP_WORLD_MAX_FIRES; k++)
			if(!guest.mirrorFires[k] || !guest.mirrorFires[k]->m_bIsOngoing){
				gFireManager.StartFire(fp, f.strength, false);
				for(int j = 0; j < NUM_FIRES; j++)	// remember which one it became
					if(gFireManager.m_aFires[j].m_bIsOngoing && !gFireManager.m_aFires[j].m_pEntity
						&& (gFireManager.m_aFires[j].m_vecPos - fp).MagnitudeSqr() < 0.25f){
						guest.mirrorFires[k] = &gFireManager.m_aFires[j];
						break;
					}
				printf("[COOP] fire started at %.0f %.0f %.0f\n", fp.x, fp.y, fp.z);
				break;
			}
	}
}

void
HandleWorldPacket(const uint8 *buf, int n)
{
	WorldHeader h;
	memcpy(&h, buf, sizeof(h));
	if(n != (int)(sizeof(h) + h.nObjs*sizeof(WorldObj) + h.nFires*sizeof(WorldFire)) || !guest.guestActive) return;
	uint32 now = NowMs();
	if(!BookkeepWorldPacket(h, now)) return;
	const uint8 *q = buf + sizeof(h);
	for(int i = 0; i < h.nObjs; i++, q += sizeof(WorldObj)){
		WorldObj w;
		memcpy(&w, q, sizeof(w));
		CVector pos = WireVec(w.pos);
		// out of both players' range on the host: only this game's own twin is matched (so it is not hidden as gone), nothing is made
		bool far = !!(w.flags & WOF_FAR);
		MirrorObj *m = FindOrMakeMirrorObj(w, pos, far);
		if(!m) continue;
		m->seen = now;
		ResolveCarrier(m, w, pos);
		// a twin the guest's own script made (the main script's doors and gates, created before it was held) is never deleted (CCranes etc. keep
		// pointers), but it takes the host's pose and switches like a copy: judged "not ours to move", every scripted door would stay shut
		// what the script switched on the object itself
		ApplyObjSwitches(m, w, now);
		SetGlideTarget(m, w, pos, h.sentMs, now);
	}
	// the host's full list is in: a script object of this game's own that none of it matched is one the host deleted (the road blocks
	// between the cities: the guest's own held script made them again, and a host whose save has the city open never lists them)
	if(h.round && guest.worldRoundGot == h.roundObjs) HideUnlistedOwnObjects();
	// fires: start the ones the host has and we lack
	StartListedFires(q, h.nFires);
}

// guest: objects and fires the host no longer reports go away
void
ExpireWorld(void)
{
	uint32 now = NowMs();
	for(int i = 0; i < COOP_WORLD_MAX_OBJS; i++)
		if(!ListsStalled(now, 2500) && guest.mirrorObjs[i].obj
			&& (!guest.mirrorObjs[i].seen || (int32)(now - guest.mirrorObjs[i].seen) > 2500)){
			if(!guest.mirrorObjs[i].ours && ObjAlive(guest.mirrorObjs[i].obj, guest.mirrorObjs[i].objRef)){
				CWorld::Remove(guest.mirrorObjs[i].obj);
				CWorld::RemoveReferencesToDeletedObject(guest.mirrorObjs[i].obj);
				delete guest.mirrorObjs[i].obj;
			}
			// this game's own copy (the main script made it before the hold): never deleted, but the host's gone from the list, so it goes
			// from the scene
			else if(guest.mirrorObjs[i].ours && ObjAlive(guest.mirrorObjs[i].obj, guest.mirrorObjs[i].objRef)){
				// (a script that swaps a building's intact part for a broken one: this copy would stay whole); a later list brings it back
				// with the host's flags
				CObject *o = guest.mirrorObjs[i].obj;
				if(o->bIsVisible || o->bUsesCollision)
					printf("[COOP] world object %s: gone from the host's list, this game's own copy hidden\n",
					CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName());
				o->bIsVisible = false;
				o->bUsesCollision = false;
			}
			guest.mirrorObjs[i].obj = nil;
		}
}

// ---------------------------------------------------------------- vehicle damage, fire, lights
static const struct { int comp; int door; } doorComp[6] = {
	{ CAR_BONNET, DOOR_BONNET },
	{ CAR_BOOT, DOOR_BOOT },
	{ CAR_DOOR_LF, DOOR_FRONT_LEFT },
	{ CAR_DOOR_RF, DOOR_FRONT_RIGHT },
	{ CAR_DOOR_LR, DOOR_REAR_LEFT },
	{ CAR_DOOR_RR, DOOR_REAR_RIGHT }
};

static const int panelComp[7] = { CAR_WING_LF, CAR_WING_RF, CAR_WING_LR, CAR_WING_RR, CAR_WINDSCREEN, CAR_BUMP_FRONT, CAR_BUMP_REAR };

void
ReadDamageRecord(CVehicle *v, uint8 &engine, uint8 *wheels, uint8 *doors, uint32 &lights, uint32 &panels)
{
	if(v->m_vehType != VEHICLE_TYPE_CAR){
		GameBikeWheels(v, wheels, false);
		return;
	}
	CDamageManager &dm = ((CAutomobile*)v)->Damage;
	engine = dm.m_engineStatus;
	memcpy(wheels, dm.m_wheelStatus, 4);
	memcpy(doors, dm.m_doorStatus, 6);
	lights = dm.m_lightStatus;
	panels = dm.m_panelStatus;
}

static void
ReadDamage(CVehicle *v, NpcDmg &d)
{
	memset(&d, 0, sizeof(d));
	d.model = v->GetModelIndex();
	d.health = Clamp(v->m_fHealth, 0.0f, 1000.0f);
	d.flags = (v->bLightsOn ? NDF_LIGHTS : 0) | (v->m_bSirenOrAlarm ? NDF_SIREN : 0) | (v->bIsHandbrakeOn ? NDF_HANDBRAKE : 0)
		| (v->m_pCarFire ? NDF_BURNING : 0) | (v->bRenderScorched ? NDF_SCORCHED : 0) | (v->GetStatus() == STATUS_WRECKED ? NDF_WRECKED : 0)
		| (v->bIsDamaged ? NDF_DAMAGED : 0) | (v->m_vehType == VEHICLE_TYPE_CAR && ((CAutomobile*)v)->bTaxiLight ? NDF_TAXILIGHT : 0);
	d.brake = Clamp(v->m_fBrakePedal, 0.0f, 1.0f)*255.0f;
	d.gas = Clamp(v->m_fGasPedal, -1.0f, 1.0f)*127.0f;
	d.steer = Clamp(v->m_fSteerAngle*100.0f, -127.0f, 127.0f);
	ReadDamageRecord(v, d.engine, d.wheels, d.doors, d.lights, d.panels);
}

// a bike's tyres as the record has them (GameBikeWheels writes through its pointer, so the record's own bytes are copied first)
static void
SetBikeWheels(CVehicle *v, const uint8 *wheels)
{
	uint8 w[4];
	memcpy(w, wheels, 4);
	GameBikeWheels(v, w, true);
}

// guest: make a mirrored car look like the host's
static void
ApplyDamage(CVehicle *v, const NpcDmg &d)
{
	// the script's (SET_TAXI_LIGHTS), my own taxi too
	if(v->m_vehType == VEHICLE_TYPE_CAR) ((CAutomobile*)v)->bTaxiLight = !!(d.flags & NDF_TAXILIGHT);
	// my own car: its health and damage are mine (the host copies them; what only the host saw comes as dmgToGuestCar)
	if(Predicting(v)) return;
	// blown up here (the car the guest drove, burnt out): wrecked until the host lists it (5 s: a wreck only this game made, on a car it
	// does not own, is put right again by the host's list); this game goes on saying so (vehHealth 0), as the host's "not wrecked", sent
	// before it learnt, would make it whole again with the dead guest inside
	if(v->GetStatus() == STATUS_WRECKED && !(d.flags & NDF_WRECKED) && v->m_nTimeOfDeath
		&& CTimer::GetTimeInMilliseconds() - v->m_nTimeOfDeath < COOP_WRECK_HOLD_MS)
		return;
	// a car this game owns: its health, fire and wreck are this game's (the host's "not wrecked" would put a car blown up here back
	// to abandoned, and its fire timer would blow it up again every 5 s)
	if(MirrorVeh *om = FindMirrorVeh(v)) if(om->owned) return;
	v->m_fHealth = d.health;
	v->bLightsOn = !!(d.flags & NDF_LIGHTS);
	v->m_bSirenOrAlarm = !!(d.flags & NDF_SIREN);
	v->bIsHandbrakeOn = !!(d.flags & NDF_HANDBRAKE);
	v->bRenderScorched = !!(d.flags & NDF_SCORCHED);
	if(d.flags & NDF_DAMAGED) v->bIsDamaged = true;
	v->m_fBrakePedal = d.brake/255.0f;
	if(coopAudit && (d.gas < 0) != (v->m_fGasPedal < 0.0f)) printf("[COOP] mirror %d %s\n", d.id, d.gas < 0 ? "reversing" : "forward");
	v->m_fGasPedal = d.gas/127.0f;	// (steering comes with the 30 Hz vehicle list now)
	if(d.flags & NDF_WRECKED){
		if(v->GetStatus() != STATUS_WRECKED) v->SetStatus(STATUS_WRECKED);
	}else if(v->GetStatus() == STATUS_WRECKED)
		v->SetStatus(STATUS_ABANDONED);
	bool burning = !!(d.flags & NDF_BURNING);
	if(burning && !v->m_pCarFire) gFireManager.StartFire(v, nil, 0.8f, true);
	else if(!burning && v->m_pCarFire) v->m_pCarFire->Extinguish();
	if(v->m_vehType != VEHICLE_TYPE_CAR){
		SetBikeWheels(v, d.wheels);
		return;
	}
	ApplyDamageRecord((CAutomobile*)v, d.engine, d.wheels, d.doors, d.lights, d.panels);
}

static bool
AllZero(const uint8 *p, int n)
{
	for(int i = 0; i < n; i++) if(p[i]) return false;
	return true;
}

void
ApplyDamageRecord(CAutomobile *a, uint8 engine, const uint8 *wheelsIn, const uint8 *doorsIn, uint32 lights, uint32 panelsIn)
{
	CDamageManager &dm = a->Damage;
	// the other side's statuses, kept inside the engine's enums (tyre 0-2, door 0 to missing, panel 0-3): past them they reach the door and
	// panel damage switches. A light is 2 bits, always in range
	uint8 wheels[4], doors[6];
	uint32 panels = 0;
	bool clamped = false;
	for(int i = 0; i < 4; i++){ wheels[i] = wheelsIn[i] > 2 ? 2 : wheelsIn[i]; clamped |= wheels[i] != wheelsIn[i]; }
	for(int i = 0; i < 6; i++){ doors[i] = doorsIn[i] > DOOR_STATUS_MISSING ? DOOR_STATUS_MISSING : doorsIn[i]; clamped |= doors[i] != doorsIn[i]; }
	// a door this car's model has not got (a two-door stand-in for a four-door mod car, a car without doors): left out of the record, its own
	// status stays. The engine draws a swinging one without a look, and opens one not marked missing as a ped gets out (null frame, a crash)
	uint8 own[6];
	for(int i = 0; i < 6; i++){
		own[i] = dm.m_doorStatus[i];
		if(!a->m_aCarNodes[doorComp[i].comp]) doors[i] = own[i] = 0;
	}
	for(int i = 0; i < 7; i++){
		uint32 p = (panelsIn >> (i*4)) & 0xF;
		if(p > 3){
			p = 3;
			clamped = true;
		}
		panels |= p << (i*4);
	}
	static bool saidClamp;
	if(clamped && !saidClamp){
		saidClamp = true;
		printf("[COOP] damage record out of range (tyres %02x%02x%02x%02x, panels %08x): clamped (said once)\n",
			wheelsIn[0], wheelsIn[1], wheelsIn[2], wheelsIn[3], panelsIn);
	}
	bool wantClean = !engine && !lights && !panels && AllZero(doors, 6) && AllZero(wheels, 4);
	bool wasDirty = dm.m_engineStatus || dm.m_lightStatus || dm.m_panelStatus || !AllZero(own, 6) || !AllZero(dm.m_wheelStatus, 4);
	if(wantClean && wasDirty){
		// Fix puts every part's frame back square, an open door drawn shut while its angle stays open (a door a ped jacks through is
		// left swinging by this game's engine, the host's copy is not: the guest's door snapped shut as it pulled the driver out).
		// Each door is turned back to the angle it keeps
		float open[6];
		for(int i = 0; i < 6; i++) open[i] = a->m_aCarNodes[doorComp[i].comp] ? DoorRatio(a, doorComp[i].door) : 0.0f;
		a->Fix();
		for(int i = 0; i < 6; i++)
			if(open[i] > 0.0f) a->OpenDoor(doorComp[i].comp, (eDoors)doorComp[i].door, open[i]);
		return;
	}
	dm.m_engineStatus = engine;
	memcpy(dm.m_wheelStatus, wheels, 4);
	dm.m_lightStatus = lights;
	for(int i = 0; i < 6; i++)
		if(own[i] != doors[i]){
			dm.m_doorStatus[i] = doors[i];
			if(!a->IsDoorMissing((eDoors)doorComp[i].door) || doors[i] == DOOR_STATUS_MISSING)
				a->SetDoorDamage(doorComp[i].comp, (eDoors)doorComp[i].door, true);
		}
	for(int i = 0; i < 7; i++){
		int now = CDamageManager::GetPanelStatus(panels, i), was = CDamageManager::GetPanelStatus(dm.m_panelStatus, i);
		if(now == was) continue;
		dm.SetPanelStatus(i, now);
		if(i >= 5) a->SetBumperDamage(panelComp[i], (ePanels)i, true);
		else a->SetPanelDamage(panelComp[i], (ePanels)i, true);
	}
}

// host: the look of a car the guest owns, as the guest's game has it: its dents, lost doors and lids, broken lights and tyres, headlights,
// siren and scorch (the host's copy takes no damage of its own while owned, and its health, fire and wreck come in the owned state)
static void
ApplyOwnedLook(CVehicle *v, const NpcDmg &d)
{
	bool siren = !!(d.flags & NDF_SIREN);
	// always on: once a change
	if(siren != v->m_bSirenOrAlarm) printf("[COOP] owned car %d: siren %s, as on the guest\n", d.id, siren ? "on" : "off");
	v->bLightsOn = !!(d.flags & NDF_LIGHTS);
	v->m_bSirenOrAlarm = siren;
	v->bRenderScorched = !!(d.flags & NDF_SCORCHED);
	if(d.flags & NDF_DAMAGED) v->bIsDamaged = true;
	if(v->GetStatus() == STATUS_WRECKED) return;	// the wreck's look is the engine's own (BlowUpCar)
	if(v->m_vehType != VEHICLE_TYPE_CAR){
		SetBikeWheels(v, d.wheels);
		return;
	}
	CDamageManager &dm = ((CAutomobile*)v)->Damage;
	// always on: once a change
	if(dm.m_panelStatus != d.panels || dm.m_lightStatus != d.lights || memcmp(dm.m_doorStatus, d.doors, 6)
		|| memcmp(dm.m_wheelStatus, d.wheels, 4) || dm.m_engineStatus != d.engine)
		printf("[COOP] owned car %d: damage from the guest, panels %08x lights %08x doors %d%d%d%d%d%d wheels %d%d%d%d engine %d\n",
			d.id, d.panels, d.lights, d.doors[0], d.doors[1], d.doors[2], d.doors[3], d.doors[4], d.doors[5], d.wheels[0], d.wheels[1],
			d.wheels[2], d.wheels[3], d.engine);
	ApplyDamageRecord((CAutomobile*)v, d.engine, d.wheels, d.doors, d.lights, d.panels);
}

void
HandleDmgPacket(const uint8 *buf, int n)
{
	DmgHeader h;
	memcpy(&h, buf, sizeof(h));
	if(n != (int)(sizeof(h) + h.n*sizeof(NpcDmg))) return;
	if(isHost){	// the guest's list: the cars it owns (SendOwnedDamage)
		const uint8 *p = buf + sizeof(h);
		for(int i = 0; i < h.n; i++, p += sizeof(NpcDmg)){
			NpcDmg d;
			memcpy(&d, p, sizeof(d));
			CVehicle *v = SafeVehAt(d.id);
			if(v && v->GetModelIndex() == d.model && FindOwnedVeh(v)) ApplyOwnedLook(v, d);
		}
		return;
	}
	if(!guest.guestActive) return;
	ValidateMirrors();
	const uint8 *q = buf + sizeof(h);
	for(int i = 0; i < h.n; i++, q += sizeof(NpcDmg)){
		NpcDmg d;
		memcpy(&d, q, sizeof(d));
		for(int k = 0; k < COOP_MIRROR_VEHS; k++)	// the stand-in of a missing model is of the mirror's own kind
			if(guest.mirrorVehs[k].veh && guest.mirrorVehs[k].id == d.id && guest.mirrorVehs[k].model == LocalModel(d.model, MITYPE_VEHICLE,
				CoopVehClass(guest.mirrorVehs[k].veh))){
				ApplyDamage(guest.mirrorVehs[k].veh, d);
				break;
			}
	}
}

// a damage list in parts, each one datagram of the wire limit (each entry stands alone: a car's look)
static void
SendDamageList(const NpcDmg *ds, int n)
{
	static uint8 out[COOP_MAX_PACKET];
	for(int at = 0; at < n;){
		DmgHeader h;
		memset(&h, 0, sizeof(h));
		WireHead(h.head, COOP_DMG_MAGIC);
		int most = Min(n - at, COOP_DMG_PER_PACKET);
		h.n = most;
		memcpy(out, &h, sizeof(h));
		memcpy(out + sizeof(h), ds + at, most*sizeof(NpcDmg));
		h.n = Max(1, WireFitCount(out, sizeof(h), sizeof(NpcDmg), most));	// at least one a part, fitting or not
		memcpy(out, &h, sizeof(h));
		Out(out, sizeof(h) + h.n*sizeof(NpcDmg));
		at += h.n;
	}
}

// the entries of a damage list that go now (full: all), noted as sent: another look at once, the pedals' and the health's drift at
// COOP_ENTRY_MS; how many
static int
FilterDamage(DmgSent *sent, NpcDmg *ds, int n, bool full, uint32 now)
{
	int kept = 0;
	for(int i = 0; i < n; i++){
		const NpcDmg &d = ds[i];
		DmgSent &s = sent[CoopHandleSlot(d.id) & (COOP_POOL_SLOTS-1)];
		// the look: all but the health and how far each pedal is down (braking or not, and which way it drives, are: the lights behind)
		NpcDmg a = d, b = s.d;
		a.health = b.health = 0;
		a.steer = b.steer = 0;	// (nobody reads it)
		a.brake = a.brake > 0;
		b.brake = b.brake > 0;
		a.gas = a.gas < 0;
		b.gas = b.gas < 0;
		bool look = memcmp(&a, &b, sizeof(a)) != 0;
		bool motion = d.health != s.d.health || Abs(d.brake - s.d.brake) > 8 || Abs(d.gas - s.d.gas) > 8;
		if(!full && !CoopEntryGoes(now, s.at, look, motion, s.again, COOP_ENTRY_MS)) continue;
		s.again = !s.at || look;
		s.d = d;
		s.at = now;
		ds[kept++] = d;	// (kept <= i)
	}
	return kept;
}

// host: the look of every car near either player (full), or of those whose look changed
void
SendDamage(bool full)
{
	if(!HavePeer() || !FindPlayerPed()) return;
	uint32 now = NowMs();
	if(!full && CoopWithin(now, host.link.dmgListAt, COOP_LIST_GAP_MS)) return;
	static NpcDmg ds[COOP_NPC_MAX_VEHS];
	int n = 0;
	CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
	CVehicle *near[COOP_NPC_MAX_VEHS];
	int nn = NearVehicles(near);
	for(int i = 0; i < nn; i++){
		CVehicle *v = near[i];
		ReadDamage(v, ds[n]);
		ds[n].id = vp->GetIndex(v);
		n++;
	}
	n = FilterDamage(HostTables().dmgSent, ds, n, full, now);
	if(!n) return;
	host.link.dmgListAt = now;
	SendDamageList(ds, n);
}

// guest: the look of the cars it owns, the damage list the other way (ApplyOwnedLook): else a traffic car crashed while the guest had it
// would come back to the host undented with whole lights (only the guest's own car's hits go up, as contact events)
void
SendOwnedDamage(void)
{
	if(isHost || !guest.guestActive || !HavePeer()) return;
	uint32 now = NowMs();
	if(CoopWithin(now, guest.link.dmgListAt, COOP_LIST_GAP_MS)) return;
	bool full = !CoopWithin(now, guest.link.dmgFullAt, COOP_DMG_MS);
	NpcDmg ds[COOP_DMG_PER_PACKET];
	int n = 0;
	for(int i = 0; i < COOP_MIRROR_VEHS && n < COOP_DMG_PER_PACKET; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		if(!m->veh || !m->owned) continue;
		ReadDamage(m->veh, ds[n]);
		ds[n].id = m->id;
		n++;
	}
	n = FilterDamage(guest.link.dmgSent, ds, n, full, now);
	if(!n) return;
	guest.link.dmgListAt = now;
	if(full) guest.link.dmgFullAt = now;
	SendDamageList(ds, n);
}

// from CExplosion::AddExplosion: remember it so the guest sees it too
static bool applyingGuestExpl;	// host: adding an explosion the guest made (not sent back to it)
// guest: the last host explosion shown here. A barrel or pump it sets off here blows with my player as culprit (BlowUpExplosiveThings
// names FindPlayerPed), but the host's went off already: sent back, it blew a second time there as mine
static CVector hostBlastAt;
static uint32 hostBlastWhen;

void
CCoop::OnExplosion(int type, const CVector &pos, CEntity *culprit)
{
	if(coopState != COOP_LINKED) return;
	if(coopAudit && !isHost)
		printf("[COOP] explosion here: type %d at %.0f %.0f %.0f, culprit %s\n",
			type,
			pos.x,
			pos.y,
			pos.z,
			!culprit ? "none (the host's event)" : culprit == FindPlayerPed() ? "my player" : culprit == proxy ? "the avatar" : "another");
	if(!isHost){	// the guest's grenade: the host shows it too (the damage to host-world things goes as hit events already)
		if(!guest.guestActive || !culprit || culprit != FindPlayerPed()) return;
		// (the guest's own weapon blasts always go: a grenade, molotov or rocket of its own that lands there in that time is no copy)
		bool weapon = type == COOP_EXPLOSION_GRENADE || type == COOP_EXPLOSION_MOLOTOV || type == COOP_EXPLOSION_ROCKET;
		if(!weapon && hostBlastWhen && (int32)(NowMs() - hostBlastWhen) < 1500 && (pos - hostBlastAt).Magnitude() < COOP_BLAST_COPY_M){
			printf("[COOP] explosion type %d at %.0f %.0f %.0f: set off by the host's blast, not sent\n", type, pos.x, pos.y, pos.z);
			return;
		}
		guest.link.ownBlastAt = pos;
		guest.link.ownBlastWhen = NowMs();
		guest.link.ownBlastType = type;
	}else if(applyingGuestExpl) return;	// the guest saw this one go off itself
	CoopEvent e = {};
	e.kind = EV_EXPL;
	e.expl.type = type;
	PackVec(e.expl.pos, pos);
	QueueEvent(e);
}

// host: the guest's explosions (grenades) are added with the stand-in as the culprit, harmless to its avatar and car copy (GuestBlastBegin);
// guest: the host's are shown, except its own car's wreck, which it blew up first (it owns the health)
void
ApplyExpl(const EvExpl &e)
{
	CVehicle *predVeh = SafeVehAt(predVehRef);
	CVector at = WireVec(e.pos);
	if(e.type < 0 || e.type > COOP_EXPLOSION_HELI_BOMB) return;	// a type off the wire indexes the explosion tables
	if(isHost){
		applyingGuestExpl = true;
		// the stand-in's: it hurts as the guest (GuestBlastBegin); from a past life of the guest, nobody's (it goes off later: no flag
		// reaches it then)
		CExplosion::AddExplosion(nil, host.oldLifeEvent ? nil : host.sensor ? (CEntity*)host.sensor : (CEntity*)proxy,
			(eExplosionType)e.type, at, 0);
		applyingGuestExpl = false;
		printf("[COOP] guest's explosion type %d shown at %.0f %.0f %.0f\n", e.type, at.x, at.y, at.z);
		if(e.type == COOP_EXPLOSION_ROCKET) GuestRocketAt(at);
		return;
	}
	// the host's copy of a car blown up here first (one this game owned): seen already
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		if(m->veh && m->veh->GetStatus() == STATUS_WRECKED && m->veh != predVeh && e.type == COOP_EXPLOSION_CAR
			&& (at - m->veh->GetPosition()).Magnitude() < COOP_SAME_BLAST_M && m->veh->m_nTimeOfDeath
			&& CTimer::GetTimeInMilliseconds() - m->veh->m_nTimeOfDeath < COOP_BLAST_SEEN_MS){
			printf("[COOP] explosion of car %d on the host: already blown up here\n", m->id);
			return;
		}
	}
	// my car blew up here first (I own its health); the host's copy followed
	if(predVeh && predVeh->GetStatus() == STATUS_WRECKED && (at - predVeh->GetPosition()).Magnitude() < COOP_SAME_BLAST_M){
		printf("[COOP] explosion of my own car on the host: already seen here\n");
		return;
	}
	// my own blast (my RC car's, its wreck gone here already) the host's copy repeated
	if(guest.link.ownBlastWhen && (int32)(NowMs() - guest.link.ownBlastWhen) < COOP_OWN_BLAST_MS && e.type == guest.link.ownBlastType
		&& (at - guest.link.ownBlastAt).Magnitude() < COOP_SAME_BLAST_M){
		printf("[COOP] explosion type %d at %.0f %.0f %.0f is my own, seen here already\n", e.type, at.x, at.y, at.z);
		guest.link.ownBlastWhen = 0;
		return;
	}
	hostBlastAt = at;
	hostBlastWhen = NowMs() | 1;
	CExplosion::AddExplosion(nil, nil, (eExplosionType)e.type, at, 0);
	printf("[COOP] explosion type %d shown at %.0f %.0f %.0f\n", e.type, at.x, at.y, at.z);
}

// host: the guest's explosions (grenade, molotov, rocket) arrive as events and are added here with the guest's stand-in as the culprit
// (Receive). While one hurts things the stand-in is the player, as for the guest's hit events: kills, crimes and wanted level are the
// guest's (the guest's copies of the host's peds are explosion-proof, so it sends no hits of its own for a blast). Its avatar and its car's
// copy are left alone: the guest's own game took that blast, and it would be taken twice.
bool
CCoop::GuestBlastBegin(CEntity *creator)
{
	if(!isHost || coopState != COOP_LINKED || !host.sensor || creator != host.sensor) return false;
	// dead or busted: its avatar and car copy left out as ever, but the blast is nobody's crime
	if(GuestOutOfPlay()){
		PlayerPush(nil, PS_PED);
		host.guestBlast = true;
		return true;
	}
	PlayerPush(host.sensor, PS_PED);
	host.guestBlast = host.applyingHit = true;
	return true;
}

void
CCoop::GuestBlastEnd(void)
{
	host.guestBlast = host.applyingHit = false;
	PlayerPop();
}

// host: as GuestBlastBegin, for damage whose culprit is the stand-in but that lands outside a blast: a ped burning from the guest's
// molotov or flame dies seconds later, the fire's source the culprit (FireSource made it the stand-in), and the exe's InflictDamage
// registers a kill only for the player's own culprit (FindPlayerPed or the car they drive). The stand-in is the player for the call
bool
CCoop::GuestDamageBegin(CEntity *culprit)
{
	if(!isHost || coopState != COOP_LINKED || !host.sensor || culprit != host.sensor) return false;
	// dead or busted: the damage lands, but nobody's kill
	if(GuestOutOfPlay()){
		PlayerPush(nil, PS_PED);
		return true;
	}
	PlayerPush(host.sensor, PS_PED);
	host.applyingHit = true;
	return true;
}

void
CCoop::GuestDamageEnd(void)
{
	host.applyingHit = false;
	PlayerPop();
}

// ---------------------------------------------------------------- guest damage forwarded to the host
void
QueueHit(int32 target, bool isVeh, eWeaponType w, float damage, int piece)
{
	CoopEvent e = {};
	e.kind = EV_HIT;
	e.hit.target = target;
	e.hit.isVeh = isVeh;
	e.hit.weapon = w;
	e.hit.damage = damage;
	e.hit.piece = piece;
	QueueEvent(e);
}

// guest: its own car hit a copy of a host ped. The host decides the hit when its copy of the guest's car gets there, and that copy is drawn
// a moment in the past: the ped fell late, and here it stood in the way meanwhile (the car stopped at people instead of running them over).
// The hit goes to the host now, and the copy lets this car through (the engine's own pass for a ped knocked over)
void
CCoop::GuestRanOver(CPed *p, CVehicle *car, float impulse)
{
	if(!guest.guestActive || !Predicting(car)) return;
	MirrorPed *m = FindMirrorPed(p);
	if(!m) return;
	// a ped in a car, or getting into or out of this one (a taxi fare at the door): no run-over (the host's copy would sit knocked down in
	// the seat); once the host's seat list empties a seat the copy no longer names the car, so a seated ped is tested by bInVehicle alone
	if(p->bInVehicle
		|| (p->m_pMyVehicle == car && (p->EnteringCar() || p->m_nPedState == COOP_PED_SEEK_CAR || p->m_nPedState == COOP_PED_EXIT_CAR)))
		return;
	// the car (nearly) still: a ped beside it (getting out of it, say) is pushed, not run over
	if(car->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S < COOP_RUNOVER_MIN_MS){
		static uint32 said;
		if(CoopEvery(said, 1000)){
			printf("[COOP] my car touched ped %d, standing still: no run-over\n", m->id);
		}
		return;
	}
	// vanilla's knock-down threshold (KillPedWithCar): below it a car only pushes the ped, and the copy must not be made pass-through
	if(!((p->m_vecDamageNormal.z < -0.8f && impulse > 3.0f) || impulse > 6.0f)) return;
	p->m_pCollidingEntity = car;
	CVector d = p->GetPosition() - car->GetPosition();	// the car's slowdown from the hit, as KillPedWithCar gives it
	d.Normalise();
	d *= CoopRunOverScale(car);
	car->ApplyMoveForce(d * (impulse > 12.0f ? -100.0f : -60.0f));
	if(m->ranOverAt && (int32)(NowMs() - m->ranOverAt) < 1000) return;	// one hit per meeting
	m->ranOverAt = NowMs();
	CoopEvent e = {};
	e.kind = EV_CONTACT;
	e.contact.target = m->id;
	e.contact.impulse = impulse;
	e.contact.isPed = 1;
	QueueEvent(e);
	printf("[COOP] my car ran over mirror ped %d (impulse %.0f)\n", m->id, impulse);	// always on
}

// somebody hit the hidden player: the damage belongs to the guest's visible avatar
bool
CCoop::RedirectSensorDamage(CPed *victim, CEntity *by, int weapon, float damage, int piece, int dir)
{
	if(!host.sensor || victim != host.sensor) return false;
	if(proxy && PedAlive(proxy) && !proxy->DyingOrDead())
		proxy->InflictDamage(by, (eWeaponType)weapon, damage, (ePedPieceTypes)piece, dir);
	return true;
}

// guest: damage to a mirrored host entity is not applied here; the host decides
bool
CCoop::OnDamage(CEntity *victim, CEntity *attacker, int weapon, float damage, int piece)
{
	// a ped the guest runs, struck in the host's game: whether it flinches is the guest's game to say
	if(isHost && victim && victim->IsPed()) HarmlessHit((CPed*)victim);
	if(!IsGuest()) return false;
	MirrorPed *mp = FindMirrorPed(victim);
	MirrorVeh *mv = mp ? nil : FindMirrorVeh(victim);
	if(!mp && !mv) return false;
	// ownership: I simulate it, the damage is mine to apply (its health goes to the host in my state)
	if((mp && mp->owned) || (mv && mv->owned)){
		// (my RC toy's too: its rotor, VC)
		bool mine = attacker
			&& (attacker == FindPlayerPed() || attacker == FindPlayerVehicle() || attacker == CWorld::Players[0].m_pRemoteVehicle);
		// who gets its death: the stand-in's kill only when I or my car did it (an owned cop's stray bullet was the guest's crime)
		if(mp && !mp->ped->DyingOrDead()){
			mp->killer = mine ? 1 : 2;
			mp->killWeapon = weapon;	// the host's kill is with this one (a rampage counts by weapon)
		}
		// the request is still open: refused, the hit would be lost (the guest's whole clip would be taken locally); granted, the
		// host's copy takes my state's health anyway
		if(mine && weapon != COOP_WEAPON_EXPLOSION && !(mp ? mp->wasGranted : mv->wasGranted))
			QueueHit(mp ? mp->id : mv->id, mv != nil, (eWeaponType)weapon, damage, piece);
		return false;
	}
	// the guest's blasts are the host's to apply (its copy of the explosion hurts as the guest: GuestBlastBegin); a hit too would double it
	// ... but my own blast on my own car: its health is mine, and the host leaves that blast's damage to the copy out (GuestCarHit)
	if(weapon == COOP_WEAPON_EXPLOSION && mv && Predicting(mv->veh) && attacker && (attacker == FindPlayerPed() || attacker == mv->veh))
		return false;
	if(weapon == COOP_WEAPON_EXPLOSION) return true;
	// always on (once a ped: it dies of it)
	if(attacker && attacker == CWorld::Players[0].m_pRemoteVehicle && mp && mp->ped && mp->ped->m_fHealth > 0.0f)
		printf("[COOP] my RC car hits host ped %d (weapon %d): sent\n", mp->id, weapon);
	// my RC toy's rotor as mine: what the guest sees it cut is cut on the host (the host's copy of the RC lags, leaving workers
	// close to it untouched)
	if(attacker && (attacker == FindPlayerPed() || attacker == FindPlayerVehicle() || attacker == CWorld::Players[0].m_pRemoteVehicle))
		QueueHit(mp ? mp->id : mv->id, mv != nil, (eWeaponType)weapon, damage, piece);
	else if(mp)
		HarmlessHit(mp->ped);	// a copy's blow or bullet: the host's own ped shows whether it landed
	// mine, on a ped the host already has going down: it does not flinch there
	if(mp && (CoopAnimIsDeathPose(mp->playA) || CoopAnimIsDeathPose(mp->playB))) HarmlessHit(mp->ped);
	return true;
}

bool
CCoop::GuestFlame(CPed *ped, CEntity *shooter, bool inReach)
{
	if(!IsGuest() || !ped || shooter != FindPlayerPed()) return false;
	MirrorPed *mp = FindMirrorPed(ped);
	if(!mp || mp->owned) return false;
	if(inReach){
		// a send throttle per mirror slot (500 ms: a ped of an earlier link is long past it
		static uint32 last[COOP_MIRROR_PEDS];
		int k = mp - guest.mirrorPeds;
		if(k >= 0 && k < COOP_MIRROR_PEDS && CoopEvery(last[k], 500)){
			QueueHit(mp->id, false, COOP_WEAPON_FLAMETHROWER, 0.0f, 0);
			printf("[COOP] my flames reach host ped %d: sent\n", mp->id);	// always on, twice a second at most per ped
		}
	}
	return true;
}

void
CCoop::PedPhotographed(CEntity *ped)
{
	if(isHost || !guest.guestActive || !ped->IsPed()) return;
	MirrorPed *m = FindMirrorPed(ped);
	if(!m) return;
	CoopEvent e = {};
	e.kind = EV_PHOTO;
	e.photo.ped = m->id;
	QueueEvent(e);
	printf("[COOP] guest photographed mirror ped %d (model %d)\n", m->id, ped->GetModelIndex());
}

bool
CCoop::GuestShotObject(CEntity *shooter, CObject *obj)
{
	if(isHost) return IsProxy(shooter) && obj->ObjectCreatedBy == MISSION_OBJECT;
	if(!guest.guestActive || shooter != FindPlayerPed()) return false;
	for(int k = 0; k < COOP_WORLD_MAX_OBJS; k++){
		MirrorObj *m = &guest.mirrorObjs[k];
		if(m->obj != obj || !ObjAlive(m->obj, m->objRef)) continue;
		CoopEvent e = {};
		e.kind = EV_OBJHIT;
		e.objHit.obj = m->id;
		QueueEvent(e);
		// a target breaks at once here, where I saw it hit (the host's list still has it a round trip longer)
		if(GameBulletSmashes(obj) && obj->bIsVisible){
			applyingObjects = true;
			obj->ObjectDamage(50.0f);
			applyingObjects = false;
			if(!obj->bIsVisible) m->shotAt = NowMs();
		}
		printf("[COOP] I shot mirror object %d (model %d)\n", m->id, obj->GetModelIndex());
		return false;
	}
	return false;
}

void
ApplyObjHit(const EvObjHit &h)
{
	CObject *o = SafeObjAt(h.obj);	// the handle the object list sends (slot and use count, not a bare slot)
	if(!o || o->ObjectCreatedBy != MISSION_OBJECT){
		printf("[COOP] the guest shot object %d: gone or not a mission object\n", h.obj);
		return;
	}
	bool was = o->bRenderDamaged || !o->bIsVisible;
	// what the host's own bullet does to it (VC: smashes it; III: pushes it, its bullets smash nothing)
	GameBulletOnObject(o, proxy ? proxy->GetPosition() : o->GetPosition());
	printf("[COOP] the guest shot mission object %d (model %d): %s\n",
		h.obj, o->GetModelIndex(), (o->bRenderDamaged || !o->bIsVisible) && !was ? "damaged" : "no change");
}

void
ApplyPhoto(const EvPhoto &p)
{
	CPed *ped = SafePedAt(p.ped);
	if(!ped){
		printf("[COOP] guest photographed ped %d: gone\n", p.ped);
		return;
	}
	GameMarkPhotographed(ped);
	printf("[COOP] the guest photographed ped %d (model %d)\n", p.ped, ped->GetModelIndex());
}

void
CCoop::GlassChanged(CEntity *window, int kind, const CVector &point)
{
	if(isHost || !guest.guestActive || applyingGlass || !window->IsObject()) return;
	CObject *o = (CObject*)window;
	CoopEvent e = {};
	e.kind = EV_GLASS;
	EvGlass &g = e.glass;
	g.model = o->GetModelIndex();
	g.kind = kind;
	memcpy(g.key, &o->m_objectMatrix.GetPosition(), 12);
	PackVec(g.point, point);
	QueueEvent(e);
	printf("[COOP] guest %s window %s at %.0f %.0f %.0f\n",
		kind == 2 ? "broke" : "cracked", CModelInfo::GetModelInfo(g.model)->GetModelName(), g.key[0], g.key[1], g.key[2]);
}

// host: windows the guest cracked or broke in its game
void
ApplyGlass(const EvGlass &g)
{
	CObject *o = FindMapObject(g.model, WireVec(g.key));
	if(!o){
		printf("[COOP] guest's window %d at %.0f %.0f %.0f: no such object here\n", g.model, g.key[0], g.key[1], g.key[2]);
		return;
	}
	applyingGlass = true;
	if(g.kind == 2 && !o->bGlassBroken)
		CGlass::WindowRespondsToCollision(o, 0.0f, CVector(0.0f, 0.0f, 0.0f), WireVec(g.point), false);
	else if(g.kind == 1 && !o->bGlassCracked) o->bGlassCracked = true;
	applyingGlass = false;
	printf("[COOP] guest's window %s at %.0f %.0f %.0f %s here too\n",
		CModelInfo::GetModelInfo(g.model)->GetModelName(), g.key[0], g.key[1], g.key[2], g.kind == 2 ? "broken" : "cracked");
}

// the stand-in's crimes waiting for a witness or the police (CWanted::RegisterCrime)
static int QueuedCrimes(void){
	int q = 0;
	if(host.sensor && host.sensor->m_pWanted)
		for(int i = 0; i < 16; i++) if(host.sensor->m_pWanted->m_aCrimes[i].m_nType != CRIME_NONE) q++;
	return q;
}

// A tyre burst on a vehicle whose wheels are the other game's: that game bursts its own (the wheel record it sends would put the tyre
// back within a packet: the host's bullets, spike strip and BURST_CAR_TYRE on the car the guest drives; the guest's bullets on a mirror).
void
CCoop::TyreBurst(CVehicle *v, int wheel)
{
	if(coopState != COOP_LINKED || wheel < 0 || wheel > 3) return;
	if(isHost){
		struct Burst {
			CVehicle *v;
			int wheel;
		} b = { v, wheel };
		CoopMultiEach([](const void *a){	// whichever guest drives it
			const Burst &b = *(const Burst *)a;
			if(!IsGuestCar(b.v)) return;
			CutEvent(CUT_CAR_FLAG, CARFLAG_TYRE_BURST, b.wheel, HandleOfVehicle(b.v));
			printf("[COOP] tyre %d of the car the guest drives burst here: told to the guest\n", b.wheel);	// always on
		}, &b);
		return;
	}
	MirrorVeh *m = FindMirrorVeh(v);
	if(!m || m->owned || Predicting(v)) return;
	QueueHit(m->id, true, (eWeaponType)COOP_WEAPON_UNARMED, 0.0f, HITPIECE_TYRE | wheel);
	printf("[COOP] tyre %d of mirror car %d burst here: told to the host\n", wheel, m->id);	// always on
}
// A blow on a car dents it straight away in the engine, past the damage every hook here sees: the guest's stayed on its own copy, and the
// host's next damage record took it back.
bool
CCoop::MeleeCar(CVehicle *v, CEntity *by, int weapon, float impulse, int piece, const CVector &at, const CVector &normal)
{
	if(coopState != COOP_LINKED || !by || !(WireCommon() & COOP_FEAT_CAR_BLOW)) return false;
	if(isHost) return by == proxy && !host.applyingHit;	// the avatar's swing: the guest's own blow comes as an event
	MirrorVeh *m = FindMirrorVeh(v);
	if(!m || m->owned || Predicting(v)) return false;	// mine: the dent goes to the host with my car's look
	if(by != FindPlayerPed()) return true;	// a copy's swing: the host's car shows what it did
	CVector d = at - v->GetPosition();
	const CVector *axis[3] = { &v->GetRight(), &v->GetForward(), &v->GetUp() };
	EvCarBlow b = {};
	b.target = m->id;
	b.impulse = impulse;
	b.weapon = weapon;
	b.piece = piece;
	for(int i = 0; i < 3; i++){
		b.at[i] = (int16)(Clamp(DotProduct(d, *axis[i]), -300.0f, 300.0f)*100.0f);
		b.normal[i] = (int16)(Clamp(DotProduct(normal, *axis[i]), -1.0f, 1.0f)*32767.0f);
	}
	CoopEvent e = {};
	e.kind = EV_CAR_BLOW;
	static_assert(sizeof(EvCarBlow) <= sizeof(CoopEvent) - offsetof(CoopEvent, hit), "a blow on a car fits an event");
	memcpy(&e.hit, &b, sizeof(b));
	QueueEvent(e);
	printf("[COOP] my blow on mirror car %d: weapon %d, impulse %.1f, piece %d: sent\n", m->id, weapon, impulse, piece);	// always on
	return true;
}

void
ApplyCarBlow(const CoopEvent &e)
{
	if(!isHost) return;
	EvCarBlow b;
	memcpy(&b, &e.hit, sizeof(b));
	CVehicle *v = SafeVehAt(b.target);
	if(!v || b.weapon >= COOP_WEAPON_TYPES || !(b.impulse > 0.0f && b.impulse < COOP_CARBLOW_MAX)
		|| CWeaponInfo::GetWeaponInfo((eWeaponType)b.weapon)->m_eWeaponFire != WEAPON_FIRE_MELEE)
		return;
	CVector at = v->GetPosition(), normal(0.0f, 0.0f, 0.0f);
	const CVector *axis[3] = { &v->GetRight(), &v->GetForward(), &v->GetUp() };
	for(int i = 0; i < 3; i++){
		at += *axis[i]*(b.at[i]/100.0f);
		normal += *axis[i]*(b.normal[i]/32767.0f);
	}
	float was = v->m_fHealth;
	if(GuestOutOfPlay() || !host.sensor)	// as ApplyHit: the damage, but nobody's
		GameMeleeCar(v, nil, b.weapon, b.impulse, b.piece, at, normal);
	else{
		host.applyingHit = true;
		PlayerPush(host.sensor, PS_PED);
		GameMeleeCar(v, FindPlayerPed(), b.weapon, b.impulse, b.piece, at, normal);
		PlayerPop();
		host.applyingHit = false;
	}
	// always on
	printf("[COOP] guest's blow on car %d: weapon %d, impulse %.1f, piece %d, health %.0f -> %.0f\n",
		b.target, b.weapon, b.impulse, b.piece, was, v->m_fHealth);
}
// host: a guest's hit on a car, applied as the host's player (the stand-in pushed by the caller)
static void
ApplyHitToVehicle(const EvHit &h)
{
	if(CVehicle *v = SafeVehAt(h.target)){
		float was = v->m_fHealth;
		v->InflictDamage(FindPlayerPed(), (eWeaponType)h.weapon, h.damage);
		if(h.weapon == COOP_WEAPON_FLAMETHROWER) gFireManager.StartFire(v, FindPlayerPed(), 0.8f, true);
		if(coopAudit)
			printf("[COOP] guest hit applied to vehicle %d: weapon %d damage %.0f, health %.0f -> %.0f\n",
				h.target, CoopLogWeapon(h.weapon), h.damage, was, v->m_fHealth);
		// always on: a side job's target is both players'
		if(CCoop::sideMission && was > 0.0f && v->m_fHealth <= 0.0f)
			printf("[COOP] side job: the guest wrecked car %d (made by %d): it counts for the job\n",
			h.target, v->VehicleCreatedBy);
	}
}

// host: a guest's hit on a ped, applied as the host's player (the stand-in pushed by the caller): the victim's reaction to a blow, the
// damage, the crime the weapon code reports, the guest's flames
static void
ApplyHitToPed(const EvHit &h, CPed *p)
{
	// a blow that lands on one of the guest's own followers (it stands beside the guest's enemy) leaves the enemy as the fight's target:
	// LeaderTarget sends no follower after one of its own
	if(p != proxy && p != host.sensor && !p->IsPlayer() && (!host.sensor || p->m_leader != host.sensor)){
		host.link.fightPed = h.target;
		host.link.fightAt = NowMs();
	}
	bool blow = h.weapon < COOP_WEAPON_TYPES
		&& CWeaponInfo::GetWeaponInfo((eWeaponType)h.weapon)->m_eWeaponFire == WEAPON_FIRE_MELEE && proxy && p != proxy
		&& p != host.sensor && !p->IsPlayer() && !p->DyingOrDead();
	int dir = 0;
	float before = p->m_fHealth;
	// the victim's side of the engine's own strike (CPed::FightStrike): the guest's blows come as damage only, so peds would never
	// react
	if(blow){
		dir = p->GetLocalDirection(CVector2D(proxy->GetPosition() - p->GetPosition()));
		// the guest's stand-in reacts, not the host's player or the avatar: a ped fights the player it saw, and FightStrike's blows
		// land only on a player; the stand-in has no collision, so its blows land on the avatar beside it and go to the guest as
		// hits (AvatarHit); owned, it is the guest
		p->ReactToAttack(host.sensor ? (CPed*)host.sensor : FindPlayerPed());
		p->StartFightDefend(dir, HITLEVEL_HIGH, (int)h.damage);	// the flinch
	}
	p->InflictDamage(FindPlayerPed(), (eWeaponType)h.weapon, h.damage, (ePedPieceTypes)h.piece, dir);
	// always on: a side job's target is both players'
	if(CCoop::sideMission && before > 0.0f && p->DyingOrDead())
		printf("[COOP] side job: the guest killed ped %d (made by %d): it counts for the job\n", h.target, p->CharCreatedBy);
	if(blow && p->m_fHealth > 0.0f && !p->OnGround()
		&& ((p->m_fHealth < 40.0f && before > 40.0f) || (p->m_fHealth < 20.0f && before > 20.0f)
			|| (p->m_pedStats->m_flags & STAT_ONE_HIT_KNOCKDOWN))){
		p->SetFall(0, (AnimationId)CoopAnimHighImpact(dir), 0);	// knocked down, as FightStrike does
		if(p->m_nPedState == COOP_PED_FALL) p->bIsStanding = false;
	}
	// the crime the weapon code reports for a shooter (DoBulletImpact) or a blow: the guest's hits arrive as damage only, so its shots
	// and kills would raise no chaos and its wanted level would stop at 2 stars
	if(h.weapon < COOP_WEAPON_TYPES && p != host.sensor && !p->IsPlayer()){
		bool melee = CWeaponInfo::GetWeaponInfo((eWeaponType)h.weapon)->m_eWeaponFire == WEAPON_FIRE_MELEE;
		bool cop = p->m_nPedType == PEDTYPE_COP;
		CEventList::RegisterEvent(cop ? (melee ? EVENT_ASSAULT_POLICE : EVENT_SHOOT_COP)
			: (melee ? EVENT_ASSAULT : EVENT_SHOOT_PED),
			EVENT_ENTITY_PED, p, FindPlayerPed(), 10000);
	}
	// an owned ped killed under the guest's car (ownership): the crime KillPedWithCar reports
	else if((h.weapon == COOP_WEAPON_RUNOVERBYCAR || h.weapon == COOP_WEAPON_RAMMEDBYCAR) && p != host.sensor
		&& !p->IsPlayer())
		CEventList::RegisterEvent(p->m_nPedType == PEDTYPE_COP ? EVENT_HIT_AND_RUN_COP : EVENT_HIT_AND_RUN, EVENT_ENTITY_PED, p,
			FindPlayerPed(), 1000);
	// always on: why the guest's flames did not take
	if(h.weapon == COOP_WEAPON_FLAMETHROWER && !p->bFireProof && !gFireManager.StartFire(p, FindPlayerPed(), 0.8f, true)
		&& !p->m_pFire)
		printf("[COOP] the guest's flames on ped %d did not take: state %d, in the air %d, landing %d, health %.0f\n", h.target,
			p->m_nPedState, p->bIsInTheAir, p->bIsLanding, p->m_fHealth);
	printf("[COOP] guest hit applied to ped %d (weapon %d): health %.0f, state %d objective %d, host chaos %d wanted %d, %d crimes queued, its target %s\n",
		h.target, h.weapon, p->m_fHealth, p->m_nPedState, p->m_objective,
		FindPlayerPed()->m_pWanted ? FindPlayerPed()->m_pWanted->m_nChaos : -1,
		FindPlayerPed()->m_pWanted ? FindPlayerPed()->m_pWanted->GetWantedLevel() : -1, QueuedCrimes(),
		!p->m_pedInObjective ? "none" : p->m_pedInObjective == host.sensor ? "the guest" : p->m_pedInObjective == FindPlayerPed() ? "the host"
		: p->m_pedInObjective == proxy ? "the guest's avatar" : "another ped");
}


void
ApplyHit(const EvHit &h)
{
	if(h.isVeh && (h.piece & HITPIECE_TYRE)){	// a tyre the guest burst on its copy of this car (TyreBurst)
		CVehicle *v = SafeVehAt(h.target);
		if(v && !CCoop::IsGuestCar(v)){
			GameBurstTyre(v, h.piece & HITPIECE_WHEEL_MASK);
			printf("[COOP] guest burst tyre %d of car %d\n", h.piece & HITPIECE_WHEEL_MASK, h.target);
		}
		return;
	}
	// off the wire: the whole eWeaponType (an owned ped's death comes as RUNOVERBYCAR) and the ped pieces
	if(h.weapon < 0 || h.weapon > COOP_WEAPON_UNIDENTIFIED || h.piece > PEDPIECE_HEAD) return;
	// a blow or shot of the guest's arriving after it died or was busted: the damage, but nobody's (its wanted level was reset; they would
	// bring it back)
	if(GuestOutOfPlay()){
		if(h.isVeh){
			if(CVehicle *v = SafeVehAt(h.target)) v->InflictDamage(nil, (eWeaponType)h.weapon, h.damage);
		}
		else if(CPed *p = SafePedAt(h.target))
			if(p != host.sensor && p != proxy && !p->IsPlayer())
				p->InflictDamage(nil, (eWeaponType)h.weapon, h.damage, (ePedPieceTypes)h.piece, 0);
		// always on
		printf("[COOP] guest hit on %s %d arrives while it is out of play (dead or busted): damage only, no crime\n",
			h.isVeh ? "car" : "ped", h.target);
		return;
	}
	// attributed to the guest's stand-in player: its kills, crimes and wanted level, and victims turn on the guest
	host.applyingHit = true;
	PlayerPush(host.sensor, PS_PED);
	if(h.isVeh) ApplyHitToVehicle(h);
	else if(CPed *p = SafePedAt(h.target)) ApplyHitToPed(h, p);
	PlayerPop();
	host.applyingHit = false;
}

// where the host had a moving object at its clock time T: between the two samples around it, at the newest one past them (it stopped, or the next is late:
// carried on along the last stretch for at most 60 ms)
static CVector
PlayedPos(const MirrorObj *m, uint32 T)
{
	int n = m->histN;
	if((int32)(T - m->histAt[0]) <= 0) return m->hist[0];
	for(int i = 1; i < n; i++)
		if((int32)(T - m->histAt[i]) <= 0){
			float span = (float)(int32)(m->histAt[i] - m->histAt[i-1]);
			return m->hist[i-1] + (m->hist[i] - m->hist[i-1])*((float)(int32)(T - m->histAt[i-1])/span);
		}
	int32 past = (int32)(T - m->histAt[n-1]), span = (int32)(m->histAt[n-1] - m->histAt[n-2]);
	if(span <= 0 || span > 200 || (m->hist[n-1] - m->hist[n-2]).MagnitudeSqr() < 0.0004f) return m->hist[n-1];
	return m->hist[n-1] + (m->hist[n-1] - m->hist[n-2])*((float)Min(past, 60)/(float)span);
}

// guest, each frame: a script object the host moved or turned glides from the pose it had to the new one over a fixed span (COOP_GLIDEMS,
// 100 ms by default), so a swinging door or gate turns smoothly instead of in steps at the rate its changes arrive.
void
GlideWorldObjects(void)
{
	uint32 now = NowMs();
	static uint32 said;
	static float maxStep;
	static const char *maxName;
	COOP_SCRATCH static float glideSteps[4096];	// guest only
	static float glideLagSum, glideLagMax;	// style-ok: function-static, a log line's running sums
	static int glideN;
	static uint32 glideSaid;
	for(int k = 0; k < (int)ARRAY_SIZE(guest.mirrorObjs); k++){
		MirrorObj *m = &guest.mirrorObjs[k];
		if(m->obj && !ObjAlive(m->obj, m->objRef)) m->obj = nil;	// gone since the last list
		if(m->obj && m->carrierRef){	// hung under its carrier, as the script places it (PLACE_OBJECT_RELATIVE_TO_CAR 0 0 -0.4)
			CVehicle *v = CPools::GetVehicle(m->carrierRef);
			if(v){
				CWorld::Remove(m->obj);
				m->obj->SetPosition(v->GetMatrix() * CVector(0.0f, 0.0f, -0.4f));
				m->obj->GetMatrix().UpdateRW();
				m->obj->UpdateRwFrame();
				CWorld::Add(m->obj);
				m->moveFor = 0;
				continue;
			}
			m->carrierRef = 0;
		}
		uint32 hostT = now - (uint32)(int32)guest.link.worldClockOff - COOP_WORLD_PLAYBACK;	// the host's clock COOP_WORLD_PLAYBACK ms back
		// on its path (or just come to rest at its end)
		bool played = m->histN >= 2 && guest.link.worldClockKnown && (int32)(hostT - m->histAt[m->histN - 1]) < 500;
		if(!m->obj || !m->moveAt || (!m->moveFor && !played)) continue;
		float t = m->moveFor ? Min(1.0f, (float)(int32)(now - m->moveAt) / (float)m->moveFor) : 1.0f;
		CVector fwd0 = WireVec(m->fromMat + 3), fwd1 = WireVec(m->toMat + 3);
		CVector right0 = WireVec(m->fromMat), right1 = WireVec(m->toMat);
		CVector fwd = fwd0 + (fwd1 - fwd0)*t, right = right0 + (right1 - right0)*t;
		// near-opposite axes: no lerp between them
		if(fwd.MagnitudeSqr() < 0.01f || right.MagnitudeSqr() < 0.01f){
			fwd = fwd1;
			right = right1;
		}
		fwd.Normalise();
		CVector up = CrossProduct(right, fwd);
		up.Normalise();
		right = CrossProduct(fwd, up);
		right.Normalise();
		CVector pos = played ? PlayedPos(m, hostT) : m->fromPos + (m->toPos - m->fromPos)*t;
		// the playback's numbers: frames, direction flips (a target's own turns at its ends are about one in 2.5 s; more is rubber-banding)
		// and the biggest step
		if(coopAudit && played){
			static CVector lastStep[COOP_WORLD_MAX_OBJS];
			static int playFrames, playFlips;
			static float playMax;
			static uint32 playSaid;
			CVector step = pos - m->obj->GetPosition();
			if(step.MagnitudeSqr() > 1e-8f){
				if(DotProduct(step, lastStep[k]) < 0.0f) playFlips++;
								lastStep[k] = step;
								playFrames++;
								playMax = Max(playMax, step.Magnitude());
			}
			if(CoopEveryAt(now, playSaid, 1000)){
				printf("[COOP] world playback: %d moving frames, %d direction flips, step max %.3f m\n", playFrames, playFlips, playMax);
				playFrames = playFlips = 0;
				playMax = 0.0f;
			}
		}
		CMatrix &cm = m->obj->GetMatrix();
		float step = RADTODEG(Acos(Clamp(DotProduct(cm.GetForward(), fwd), -1.0f, 1.0f)));
		if(coopAudit && step > maxStep){
			maxStep = step;
			maxName = CModelInfo::GetModelInfo(m->obj->GetModelIndex())->GetModelName();
		}
		// the glide's numbers (COOP_GLIDEMS comparison): a frame's turn and how far the drawn pose is behind the newest host sample, frames
		// that move or lag only
		if(coopAudit){
			float lag = RADTODEG(Acos(Clamp(DotProduct(fwd, fwd1), -1.0f, 1.0f)));
			if(step > 0.05f || lag > 0.05f){
				if(glideN < (int)ARRAY_SIZE(glideSteps)){
					glideSteps[glideN++] = step;
					glideLagSum += lag;
				}
				if(lag > glideLagMax) glideLagMax = lag;
			}
		}
		CWorld::Remove(m->obj);
		cm.GetRight() = right;
		cm.GetForward() = fwd;
		cm.GetUp() = up;
		m->obj->SetPosition(pos);
		cm.UpdateRW();
		m->obj->UpdateRwFrame();
		CWorld::Add(m->obj);
		if(t >= 1.0f) m->moveFor = 0;	// arrived: still until the next change (a steady mover is carried on)
	}
	// per second: frames glided, the biggest and the median turn a frame, the mean and the biggest lag behind the newest sample (degrees)
	if(coopAudit && glideN && CoopEveryAt(now, glideSaid, 1000)){
		std::sort(glideSteps, glideSteps + glideN);
		printf("[COOP] world glide stats: n %d max %.2f median %.2f lag mean %.2f max %.2f\n",
			glideN, glideSteps[glideN - 1], glideSteps[glideN/2], glideLagSum/glideN, glideLagMax);
		glideN = 0;
		glideLagSum = glideLagMax = 0.0f;
	}
	if(coopAudit && maxName && CoopEveryAt(now, said, 1000)){
		printf("[COOP] world object glide: %s turned at most %.1f deg in a frame\n", maxName, maxStep);
		maxStep = 0.0f;
		maxName = nil;
	}
}
