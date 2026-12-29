// More than one guest (coop_multi.h)
#include "coop_internal.h"
#include "coop_multi.h"
#define COOP_SWAP_RANGE_M 150.0f	// further than this from every guest no guest is swapped in (metres)

#define MULTI_EVENTS 128
extern char coopMultiDataBegin[], coopMultiDataEnd[], coopMultiBssBegin[], coopMultiBssEnd[];
void CoopTransportShared(char *&a, int &aLen, char *&b, int &bLen);	// coop_transport.cpp

// the player's settings, here because a guest's place has its own copy of the variables in coop.cpp and coop_tag.cpp
uint8 CCoop::keys[5] = { 9, 10, 11, 'V', COOP_CHAT_FKEY };
bool CCoop::off;
int8 CCoop::fpsSetting;	// 30 fps unless the .ini's [coop] fps says 60
int8 CCoop::reviveSetting = 1;	// on unless the .ini's [coop] revive says off
int8 CCoop::tagSetting = 1;
char CCoop::playerName[COOP_NAME_CHARS + 1];

static char *saved[MULTI_MAX];
static char *blank;	// a place no guest has been in: what a new one starts from
static int count, cur;
static int want;	// guests the host takes ([coop] players less the host), 0 before it is read; count follows it (Settle)
struct Range {
	char *at;
	int len;
};
static Range range[6];
static int ranges, imageLen;
#define MULTI_WAITING 3	// places open for a guest at a time: one that is taken opens the next
#define MULTI_IDLE 3	// frames a place has been closed after which its variables stay out
struct GuestSeen {
	int closed;
	bool up, linked, hosted, waiting;
	CPed *proxy;
	int32 proxyRef;
	CPlayerPed *sensor;
	CVector at;
	int area;
	uint32 act;
	void *side, *side2, *odd;
	uint32 frame;
	int sideNum;
	bool sideGuest;
	int numOwned;
	struct { int32 id;
	bool isVeh;
	} owned[COOP_MAX_OWNED];
};
static GuestSeen seen[MULTI_MAX];
static PlayerLook looks[MULTI_MAX];
static uint32 sent[MULTI_MAX];	// UDP payload bytes since the last line
int CoopMultiCount(void) { return count; }
void CoopMultiSent(int bytes) { sent[cur] += bytes; }
struct KeptHit {
	int ctx, weapon, piece, dir;
	float damage;
	bool byPlayer;
	int32 by;
	bool byVeh;
};
static CoopPlace places[MULTI_MAX];
static bool hasPlace[MULTI_MAX];
static KeptHit hits[64 + 4*MULTI_MAX];
static int numHits;
static CoopEvent relay[MULTI_MAX][MULTI_EVENTS];
static int numRelay[MULTI_MAX];
static bool relaying;
static int askCtx = -1;	// the guest who would pass the check that just failed
// pickups the guests took, until their script asks
static struct {
	int32 id;
	int ctx;
} taken[16 + MULTI_MAX];
static int takenAt;
static bool leaving;
int menuPending;	// the menu's pick, whichever guest is in: coop.cpp, taken by the next new or loaded game
int hostLoaded;	// 1 host, 2 host online: the save picked in the menu, hosted from its first ready frame (coop.cpp)
static double swapMs, workMs;
static uint32 swaps, workFrames, saidAt;

static double
Ms(void)
{
	static LARGE_INTEGER f;	// style-ok: function-static, the clock's fixed rate
	LARGE_INTEGER t;
	if(!f.QuadPart) QueryPerformanceFrequency(&f);
	QueryPerformanceCounter(&t);
	return t.QuadPart*1000.0/f.QuadPart;
}

// the range without what lies in it and is not a guest's own: [from, to) less the skips, in address order
static void
AddRange(char *from, char *to, Range *skip, int skips)
{
	while(from < to){
		Range *next = nil;
		for(int i = 0; i < skips; i++)
			if(skip[i].at >= from && skip[i].at < to && (!next || skip[i].at < next->at)) next = &skip[i];
		char *end = next ? next->at : to;
		if(end > from){
			range[ranges].at = from;
			range[ranges++].len = (int)(end - from);
			imageLen += (int)(end - from);
		}
		from = next ? next->at + next->len : to;
	}
}

static void
CopyOut(char *to)
{
	for(int i = 0; i < ranges; i++){
		memcpy(to, range[i].at, range[i].len);
		to += range[i].len;
	}
}

static void
CopyIn(const char *from)
{
	for(int i = 0; i < ranges; i++){
		memcpy(range[i].at, from, range[i].len);
		from += range[i].len;
	}
}

static void
NoteJobs(void)
{
	seen[cur].frame = frames;
	seen[cur].side = CCoop::sideMission;
	seen[cur].side2 = CCoop::sideMission2;
	seen[cur].odd = host.oddJob;
	seen[cur].sideNum = host.sideNum;
	seen[cur].sideGuest = host.sideOwnerGuest;
}

static void
SwapTo(int c)
{
	if(c == cur) return;
	NoteJobs();
	double t = Ms();
	CopyOut(saved[cur]);
	CopyIn(saved[c]);
	cur = c;
	swapMs += Ms() - t;
	swaps++;
}

int CoopMultiCur(void) { return cur; }
static bool Idle(int c) { return c > 0 && seen[c].closed >= MULTI_IDLE; }	// a place nobody uses: the first is this game's own

void
CoopMultiWith(int c, void (*f)(void))
{
	int was = cur;
	if(c < count) SwapTo(c);
	f();
	if(count) SwapTo(was);
}

void
CoopMultiEach(void (*f)(const void *arg), const void *arg)
{
	int was = cur;
	if(count > 1)
		for(int i = 0; i < count; i++){
			if(i == was || !seen[i].linked) continue;
			SwapTo(i);
			f(arg);
		}
	SwapTo(was);
	f(arg);
}

bool
CoopMultiAll(bool (*f)(void))
{
	int was = cur;
	bool any = false;
	for(int i = 0; i < count; i++){
		if(i == was || Idle(i)) continue;
		SwapTo(i);
		any |= f();
	}
	if(count) SwapTo(was);
	return f() || any;
}

static void
CoopMultiEvery(void (*f)(void))	// linked or not
{
	int was = cur;
	for(int i = 0; i < count; i++){
		if(Idle(i)) continue;
		SwapTo(i);
		f();
	}
	SwapTo(was);
}

void CoopMultiLeaving(void) { leaving = count > 1; }

void
CoopMultiRestarted(void)
{
	if(count < 2) return;
	SwapTo(0);
	memset(seen, 0, sizeof(seen));
	memset(numRelay, 0, sizeof(numRelay));
	memset(taken, 0, sizeof(taken));
	numHits = 0;
	askCtx = -1;
	leaving = false;
}

bool
CoopMultiPlaceFree(void)
{
	for(int i = 0; i < count; i++) if(i != cur && seen[i].waiting) return true;
	return false;
}

static int
Hosted(void)	// places open or taken
{
	int n = 0;
	for(int i = 0; i < count; i++) n += seen[i].hosted;
	return n;
}

static bool
WantPlace(void)	// one more place to open for a guest
{
	int n = 0;
	for(int i = 0; i < count; i++) n += seen[i].waiting;
	bool any = false;	// one place hosts, so more do
	for(int i = 0; i < count; i++) any |= seen[i].hosted;
	return !leaving && any && n < MULTI_WAITING && Hosted() < want;
}

bool
CoopMultiOthersHosted(void)
{
	for(int i = 0; i < count; i++) if(i != cur && seen[i].hosted) return true;
	return false;
}

CPlayerPed *CoopMultiOtherSensor(int c) { return c != cur ? seen[c].sensor : nil; }

int
CoopMultiBase(void)
{
	for(int i = 0; i < count; i++) if(seen[i].linked) return i;
	return 0;
}

static void
Start(void)
{
	Range skip[3];
	CoopTransportShared(skip[0].at, skip[0].len, skip[1].at, skip[1].len);
	skip[2].at = (char*)&guest;
	skip[2].len = sizeof(guest);
	AddRange(coopMultiDataBegin, coopMultiDataEnd, skip, 3);
	AddRange(coopMultiBssBegin, coopMultiBssEnd, skip, 3);
	saved[0] = (char*)malloc(imageLen);
	blank = (char*)malloc(imageLen);
	CopyOut(saved[0]);
	CoopTablesForget();
	CopyOut(blank);	// no guest yet: the untouched link
	CopyIn(saved[0]);
	count = 1;
	printf("[COOP] multi: %d bytes a guest\n", imageLen);
}

static void
ReadWant(void)	// the menu's PLAYERS row is up before the first game frame
{
	if(want) return;
	const char *e = TestEnv("COOP_GUESTS");
	want = Clamp(e ? atoi(e) : CoopIniInt("coop", "players", 2) - 1, 1, MULTI_MAX);	// players=4: this game and three guests
}

// the places follow the PLAYERS row in play. More: they are there at once. Fewer: the ones that wait for a guest close, a guest that is
// in stays until it leaves
static void
Settle(void)
{
	int before = count;
	ReadWant();
	while(count < want){
		saved[count] = (char*)malloc(imageLen);
		if(!saved[count]) break;
		memcpy(saved[count], blank, imageLen);
		memset(&seen[count], 0, sizeof(seen[count]));
		seen[count].closed = MULTI_IDLE;
		hasPlace[count] = false;
		numRelay[count] = 0;
		sent[count] = 0;
		count++;
	}
	for(int i = count - 1; i >= 0 && Hosted() > want; i--){
		if(!seen[i].waiting) continue;
		SwapTo(i);
		if(coopState == COOP_HOSTING) CoopClosePlace();
		seen[i].waiting = seen[i].hosted = false;
	}
	while(count > want && Idle(count - 1) && cur != count - 1) free(saved[--count]);
	if(count == before) return;
	if(count == 1) memset(&seen[0], 0, sizeof(seen[0]));
	printf("[COOP] multi: places for %d guests\n", count);
}

int
CCoop::PlayersSetting(void)
{
	ReadWant();
	return want + 1;
}

void
CCoop::PlayersSet(int players)
{
	want = Clamp(players - 1, 1, MULTI_MAX);
	char v[8];
	snprintf(v, sizeof(v), "%d", want + 1);
	CoopIniWrite("coop", "players", v);
	printf("[COOP] menu: players %d\n", want + 1);
}

static void
Note(void)
{
	GuestSeen &g = seen[cur];
	g.closed = coopState == COOP_READY ? g.closed + 1 : 0;
	g.up = coopState == COOP_LINKED;	// sends start here: the guest is ready only once it heard the host
	g.linked = isHost && coopState == COOP_LINKED && haveRemote;
	g.waiting = isHost && coopState == COOP_HOSTING;
	g.hosted = g.waiting || (isHost && coopState == COOP_LINKED);
	g.proxy = proxy;
	g.proxyRef = proxyRef;
	g.sensor = host.sensor;
	g.numOwned = host.numOwned;
	for(int i = 0; i < host.numOwned; i++){
		g.owned[i].id = host.owned[i].id;
		g.owned[i].isVeh = host.owned[i].isVeh;
	}
	g.at = CVector(remote.x, remote.y, remote.z);
	g.area = remote.area;
	g.act = remote.act;
	hasPlace[cur] = CoopGuestPlace(places[cur]);
	if(g.linked) OwnRemoteLook(looks[cur]);
	NoteJobs();
}

static bool
Live(int c)
{
	return seen[c].proxy && CPools::GetPedPool()->GetAt(seen[c].proxyRef) == seen[c].proxy;
}

// what the hooks kept for this guest while another's variables were in
static void
TakeKept(void)
{
	for(int i = 0; i < numHits; i++){
		KeptHit &h = hits[i];
		if(h.ctx != cur) continue;
		CEntity *by = h.byPlayer ? (CEntity*)CCoop::RealHostPed() : h.by < 0 ? nil
			: h.byVeh ? (CEntity*)CPools::GetVehiclePool()->GetAt(h.by) : (CEntity*)CPools::GetPedPool()->GetAt(h.by);
		if(proxy) CCoop::AvatarHit(proxy, by, h.weapon, h.damage, h.piece, h.dir);
		h.ctx = -1;
	}
	relaying = true;
	for(int i = 0; i < numRelay[cur]; i++) if(coopState == COOP_LINKED) QueueEvent(relay[cur][i]);
	relaying = false;
	numRelay[cur] = 0;
}

void
CoopMultiProcess(void)
{
	if(!count) Start();
	Settle();
	double t = Ms();
	CoopMultiEvery(ChatNotices);
	ChatFrame();	// first: the keys are the chat's while a line is typed
	if(count == 1){
		CCoop::Process();
		return;
	}
	bool wasLeaving = leaving;
	for(int i = 0; i < count; i++){
		if(Idle(i) && !WantPlace()) continue;
		SwapTo(i);
		// a guest that left can come back while the others play on
		if(coopState == COOP_READY && WantPlace() && CoopHostPlace())
			printf("[COOP] multi: place %d open for a guest\n", i + 1);
		if(i == 0 || coopState != COOP_READY) CCoop::Process();	// the first is this game's own while nobody hosts
		TakeKept();
		Note();
	}
	if(wasLeaving){
		leaving = false;
		for(int i = 0; i < count; i++) leaving |= seen[i].up;
	}
	SwapTo(CoopMultiBase());
	numHits = 0;
	workMs += Ms() - t;
	workFrames++;
	uint32 now = NowMs();
	if(CoopEveryAt(now, saidAt, 5000)){
		int linked = 0;
		for(int i = 0; i < count; i++) linked += seen[i].linked;
		printf("[COOP] multi: %u frames, %.2f ms a frame in co-op (%.2f of it swapping, %.1f swaps), peds %d/%d, cars %d/%d, linked %d of %d\n",
			workFrames, workMs/workFrames, swapMs/workFrames, (double)swaps/workFrames, CPools::GetPedPool()->GetNoOfUsedSpaces(),
			CPools::GetPedPool()->GetSize(), CPools::GetVehiclePool()->GetNoOfUsedSpaces(), CPools::GetVehiclePool()->GetSize(),
			linked, count);
		for(int i = 0; i < count; i++){
			if(!seen[i].up) continue;
			printf("[COOP] multi: guest %d: %.1f KB/s sent, owns %d, avatar %d, at %.0f %.0f %.0f\n", i + 1, sent[i]/5000.0f,
				seen[i].numOwned, Live(i), seen[i].at.x, seen[i].at.y, seen[i].at.z);
			sent[i] = 0;
		}
		workFrames = swaps = 0;
		workMs = swapMs = 0.0;
	}
}

void
CoopMultiPostWorld(void)
{
	double t = Ms();
	if(count > 1) SwapTo(0);
	CCoop::PostWorld();
	for(int i = 1; count > 1 && i < count; i++){
		if(!seen[i].up) continue;
		SwapTo(i);
		CCoop::PostWorld();
		Note();
	}
	if(count > 1) SwapTo(CoopMultiBase());
	workMs += Ms() - t;
}

int
CoopMultiLook(int c, PlayerLook &p)
{
	if(c >= count || !seen[c].linked || !Live(c)) return 0;
	p = looks[c];
	p.ped = seen[c].proxy;
	return seen[c].proxyRef;
}

bool
CoopMultiIsProxy(CEntity *e)
{
	for(int i = 0; e && i < count; i++) if(i != cur && e == seen[i].proxy && Live(i)) return true;
	return false;
}

bool
CoopMultiOwned(int32 id, bool isVeh)
{
	for(int c = 0; c < count; c++)
		for(int i = 0; c != cur && seen[c].linked && i < seen[c].numOwned; i++)
			if(seen[c].owned[i].id == id && seen[c].owned[i].isVeh == isVeh) return true;
	return false;
}

bool
CoopMultiIsSensor(CEntity *e)
{
	for(int i = 0; e && i < count; i++) if(i != cur && e == seen[i].sensor) return true;
	return false;
}

bool
CoopMultiOtherHit(CEntity *victim, CEntity *by, int weapon, float damage, int piece, int dir)
{
	for(int i = 0; i < count; i++){
		if(i == cur || victim != seen[i].proxy || !Live(i)) continue;
		if(numHits == ARRAY_SIZE(hits)) return true;
		CPed *me = CCoop::RealHostPed();
		KeptHit &h = hits[numHits++];
		h.ctx = i;
		h.weapon = weapon;
		h.damage = damage;
		h.piece = piece;
		h.dir = dir;
		h.byPlayer = by && by == me;
		h.byVeh = by && by->IsVehicle();
		h.by = !by ? -1 : h.byVeh ? CPools::GetVehicleRef((CVehicle*)by) : by->IsPed() ? CPools::GetPedRef((CPed*)by) : -1;
		return true;
	}
	return false;
}

bool
CoopMultiPlace(int c, CoopPlace &p)
{
	if(c == cur) return CoopGuestPlace(p);
	if(c < 0 || c >= count || !seen[c].linked || !hasPlace[c]) return false;
	p = places[c];
	if(!Live(c)) p.proxy = nil;
	return true;
}

bool
CoopMultiGuestOf(CEntity *e, CoopPlace &p)
{
	for(int i = 0; e && i < MULTI_MAX; i++) if(CoopMultiPlace(i, p) && (e == p.proxy || e == p.sensor)) return true;
	return false;
}

static bool
Together(const CVector &a, int areaA, const CVector &b, int areaB)
{
	return areaA == areaB && (a - b).Magnitude2D() < COOP_TOGETHER_M;
}

// The host's own pass covers the guests beside it, and one pass covers the guests beside each other. For police the most wanted of a
// group stands for it: also beside the host, when it has more stars.
void
CoopMultiPassIn(bool forPolice)
{
	if(count < 2 || !FindPlayerPed()) return;
	int need[MULTI_MAX], stars[MULTI_MAX], n = 0;
	CoopPlace at[MULTI_MAX];
	CVector h = FindPlayerCoors();
	int hostStars = FindPlayerPed()->m_pWanted->GetWantedLevel();
	for(int i = 0; i < count; i++){
		if(!CoopMultiPlace(i, at[n])) continue;
		stars[n] = forPolice && at[n].sensor && at[n].sensor->m_pWanted ? at[n].sensor->m_pWanted->GetWantedLevel() : 0;
		if(Together(at[n].at, at[n].area, h, CoopArea()) && (!forPolice || stars[n] <= hostStars)) continue;
		need[n++] = i;
	}
	int turn[MULTI_MAX], turns = 0;
	for(int i = 0; i < n; i++){
		bool covered = false;
		for(int j = 0; j < n && !covered; j++)
			covered = j != i && (stars[j] > stars[i] || (stars[j] == stars[i] && j < i)) && Together(at[i].at, at[i].area, at[j].at, at[j].area);
		if(!covered) turn[turns++] = need[i];
	}
	if(turns) SwapTo(turn[NowMs()/2000 % turns]);	// two seconds each: the zone's ped and car models change with the guest
}

void
CoopMultiPassOut(void)
{
	if(count > 1) SwapTo(CoopMultiBase());
}

// the guest a garage works for: the one it holds, the one bringing its car, the driver of the host's car, else the nearest
static int8 garageOf[NUM_GARAGES];	// 1 + the guest whose controls it holds
void
CoopMultiGarageIn(int garage, const CVector2D &c)
{
	if(count < 2 || garage < 0 || garage >= NUM_GARAGES) return;
	CVehicle *target = CGarages::aGarages[garage].m_pTarget, *hv = FindPlayerVehicle();
	int best = -1, bestRank = -1;
	float bestDist = 0.0f;
	for(int i = 0; i < count; i++){
		CoopPlace p;
		if(!CoopMultiPlace(i, p) || !p.sensor) continue;
		CVehicle *v = p.sensor->bInVehicle ? p.sensor->m_pMyVehicle : nil;
		int rank = garageOf[garage] == i + 1 ? 3 : v && v == target ? 2 : hv && p.proxy && hv->pDriver == p.proxy ? 1 : 0;
		float d = (CVector2D(p.at) - c).MagnitudeSqr();
		if(rank < bestRank || (rank == bestRank && d >= bestDist)) continue;
		best = i;
		bestRank = rank;
		bestDist = d;
	}
	// far from all of them it does the same for any guest: no swap
	if(best >= 0 && (bestRank > 0 || bestDist < COOP_SWAP_RANGE_M*COOP_SWAP_RANGE_M)) SwapTo(best);
}

void
CoopMultiGarageOut(int garage, bool locked)
{
	if(count < 2) return;
	if(garage >= 0 && garage < NUM_GARAGES) garageOf[garage] = locked ? cur + 1 : 0;
	SwapTo(CoopMultiBase());
}

void
CoopMultiRelay(const CoopEvent &e)
{
	if(count < 2 || relaying || !isHost) return;
	for(int i = 0; i < count; i++)
		if(i != cur && seen[i].linked && numRelay[i] < MULTI_EVENTS) relay[i][numRelay[i]++] = e;
}

// ---------------------------------------------------------------- scripts: any guest passes a check
// A script on the map (a shop, a contact, a phone) and a side job run in the context of the guest they last named; a story mission is
// everyone's: it runs in the base context, only what it asks of a player runs in that guest's.
#define MULTI_KEEP_FRAMES 300	// a map script goes back to the base context so long after its guest last passed a check of it

// HAS_PICKUP_BEEN_COLLECTED: the guest who took it, -1 none
static int
TakerOf(CRunningScript *s, uint32 args)
{
	s->CollectParameters(&args, 1);
	for(int i = 0; i < (int)ARRAY_SIZE(taken); i++) if(taken[i].id && taken[i].id == ScriptParams[0]){
		taken[i].id = 0;
		return seen[taken[i].ctx].linked ? taken[i].ctx : -1;
	}
	return -1;
}

static bool
AsksPlayer(int32 cmd)
{
	return IsPlayerCheckCommand(cmd) || cmd == COMMAND_STORE_CAR_PLAYER_IS_IN || cmd == COMMAND_STORE_CAR_PLAYER_IS_IN_NO_SAVE
		|| cmd == 0x010F /* IS_WANTED_LEVEL_GREATER */;
}

// arithmetic and compares on script variables, jumps and calls: the same for any guest, so they run with whoever's variables are in. A mission's
// `if` between them would go to the base context and back each time, 85 of them a frame
static bool
AsksNobody(int32 cmd)
{
	return cmd == 0x0002 /* GOTO */ || cmd == 0x00D6 /* ANDOR */ || (cmd >= 0x0004 && cmd <= 0x0048) || cmd == 0x0050 /* GOSUB */ || cmd == 0x0051 /* RETURN */
		|| (cmd >= 0x0058 && cmd <= 0x0097);
}

static int
HomeOf(CRunningScript *s, int32 cmd)
{
	NoteJobs();
	for(int i = 0; i < count; i++)
		if(seen[i].linked && (s == seen[i].side || s == seen[i].side2 || s == seen[i].odd)) return i;
	// the `if` a guest was asked in ends with that guest's variables in (SubjectBlockEnds), any other with whoever's are
	static CRunningScript *asked;	// style-ok: function-static, one ask in flight for the whole game
	bool asks = AsksPlayer(cmd), ends = cmd == COMMAND_GOTO_IF_FALSE;
	bool ofAsked = ends && asked == s;
	if(asks) asked = s;
	else if(ends) asked = nil;
	if((AsksNobody(cmd) || (ends && !ofAsked)) && seen[cur].linked) return cur;
	int g = s->m_coop.guestNo;
	if(g >= count || !seen[g].linked) return CoopMultiBase();
	if(s->m_bIsMissionScript && s->m_nIp >= SIZE_MAIN_SCRIPT && !asks && !ofAsked) return CoopMultiBase();
	return g;
}

// a key of another guest's the command asks about
static void
ProbeKey(int32 key)
{
	uint32 bit = key == 4 ? COOP_ACT_ANSWER : key == 16 ? COOP_ACT_TRIANGLE : key == 19 || key == 14 ? COOP_ACT_MISSIONKEY : 0;
	if(!bit || CCoop::GuestShopping()) return;
	CVehicle *asked = FindPlayerVehicle();
	if(!asked && host.sensor && host.sensor->bInVehicle) asked = host.sensor->m_pMyVehicle;
	for(int i = 0; i < count; i++){
		if(i == cur || !seen[i].linked || !(seen[i].act & bit)) continue;
		if(bit == COOP_ACT_MISSIONKEY){	// starts the job of the car the check before it found
			CPlayerPed *p = seen[i].sensor;
			CVehicle *v = p && p->bInVehicle ? p->m_pMyVehicle : nil;
			if(!v || !asked || v->GetModelIndex() != asked->GetModelIndex()) continue;
		}
		askCtx = i;
		return;
	}
}

void
CoopMultiProbe(CRunningScript *s, uint32 ip, bool cond, uint16 andOr)
{
	if(count < 2 || askCtx >= 0) return;
	uint32 ipAfter = s->m_nIp;
	bool condAfter = s->m_bCondResult;
	uint16 andOrAfter = s->m_nAndOrState;
	CoopScriptState coop = s->m_coop;
	void *locate = CCoop::guestLocateScript;
	for(int i = 0; i < count && askCtx < 0; i++){
		if(i == cur || !seen[i].linked || !seen[i].sensor) continue;
		s->m_nIp = ip;
		s->m_bCondResult = cond;
		s->m_nAndOrState = andOr;
		CCoop::CompareBegin();
		PlayerPush(seen[i].sensor, PS_PED);
		s->ProcessOneCommandInner();
		PlayerPop();
		if(CCoop::GuestCheckPassed()) askCtx = i;
	}
	s->m_nIp = ipAfter;
	s->m_bCondResult = condAfter;
	s->m_nAndOrState = andOrAfter;
	s->m_coop = coop;
	CCoop::guestLocateScript = locate;
	CCoop::CompareBegin();
	CCoop::NoteCompare(false);
}

// a story mission a script launched in one guest's context: everyone's, so the other contexts know of it too
static void
ShareLaunch(void)
{
	NoteJobs();
	int from = cur, n = CCoop::lastLaunch;
	unsigned launches = CCoop::missionLaunches;
	bool own = CCoop::sideMission || host.oddJob;
	for(int i = 0; i < count; i++){
		if(i == from || !seen[i].up) continue;
		SwapTo(i);
		CCoop::lastLaunch = n;
		CCoop::missionLaunches = launches;
		if(!own){
			CCoop::missionByGuest = false;	// the cutscene's lead is the host unless the base guest started it
			CCoop::sideMission = nil;
			host.oddJob = nil;
			guestMissionHold = false;
		}
	}
	SwapTo(from);
}

int8
CoopMultiCommand(CRunningScript *s, int8 (*body)(CRunningScript*))
{
	static int depth;	// style-ok: function-static, nesting of the one main thread
	if(count < 2 || !isHost || depth) return body(s);
	bool any = false;
	for(int i = 0; i < count; i++) any |= seen[i].linked;
	if(!any) return body(s);
	uint32 ip = s->m_nIp, args = ip;
	bool cond = s->m_bCondResult, notFlag = s->m_bNotFlag;
	uint16 andOr = s->m_nAndOrState;
	int32 cmd = (uint16)CTheScripts::Read2BytesFromScript(&args) & 0x7FFF;
	int taker = cmd == 0x0214 /* HAS_PICKUP_BEEN_COLLECTED */ ? TakerOf(s, args) : -1;
	if(taker >= 0){
		s->m_coop.guestNo = taker;
		s->m_coop.guestOnlyFrame = seen[taker].frame;
	}
	SwapTo(taker >= 0 ? taker : HomeOf(s, cmd));
	bool world = s->m_nIp < SIZE_MAIN_SCRIPT;
	if(world && s->m_coop.guestNo == cur && cur != CoopMultiBase() && !CCoop::guestOnlyHold && !CCoop::scriptHoldsPlayer
		&& host.link.shopVisit != s && s != CCoop::sideMission && (uint32)frames - s->m_coop.guestOnlyFrame > MULTI_KEEP_FRAMES)
		s->m_coop.guestNo = CoopMultiBase();
	unsigned launches = CCoop::missionLaunches;
	askCtx = -1;
	depth++;
	int8 r = body(s);
	if(cmd == 0x00E1 /* IS_BUTTON_PRESSED */ && CCoop::GuestCheckFailed()){
		int32 key[2];
		memcpy(key, ScriptParams, sizeof(key));
		if(key[0] == 0) ProbeKey(key[1]);
	}
	if(askCtx >= 0){
		int first = cur, to = askCtx;
		uint32 ipAfter = s->m_nIp;
		bool condAfter = s->m_bCondResult, notAfter = s->m_bNotFlag;
		uint16 andOrAfter = s->m_nAndOrState;
		CoopScriptState coop = s->m_coop;
		SwapTo(to);
		s->m_nIp = ip;
		s->m_bCondResult = cond;
		s->m_bNotFlag = notFlag;
		s->m_nAndOrState = andOr;
		s->m_coop.stuntTurn = false;
		CCoop::CompareBegin();
		int8 r2 = body(s);
		if(CCoop::GuestCheckPassed()){
			r = r2;
			if(coop.guestNo != to) printf("[COOP] %.8s: guest %d passed the check at %d\n", s->m_abScriptName, to + 1, (int)ip);	// always on
			s->m_coop.guestNo = to;
			s->m_coop.guestOnlyFrame = frames;
		}else{
			s->m_nIp = ipAfter;
			s->m_bCondResult = condAfter;
			s->m_bNotFlag = notAfter;
			s->m_nAndOrState = andOrAfter;
			s->m_coop = coop;
			SwapTo(first);
		}
		askCtx = -1;
	}
	depth--;
	if(CCoop::missionLaunches != launches) ShareLaunch();
	return r;
}

void
CoopMultiScriptsDone(void)
{
	if(count > 1) SwapTo(CoopMultiBase());
}

bool
CoopMultiWithGuest(CPed *p, CVehicle *in)
{
	for(int i = 0; i < count; i++){
		CPlayerPed *g = seen[i].sensor;
		if(i == cur || !seen[i].linked || !g) continue;
		if(p->m_leader == g || (Live(i) && p->m_leader == seen[i].proxy) || (in && g->bInVehicle && g->m_pMyVehicle == in)) return true;
	}
	return false;
}

bool
CoopMultiAllNear(const CVector &at, int area, float dist)
{
	for(int i = 0; i < count; i++)
		if(i != cur && seen[i].linked && (seen[i].area != area || (seen[i].at - at).Magnitude() > dist)) return false;
	return true;
}

int
CoopMultiTaxiElsewhere(void)
{
	for(int i = 0; i < count; i++)
		if(i != cur && seen[i].linked && seen[i].side && seen[i].sideNum == COOP_SIDE_TAXI) return seen[i].sideGuest ? 2 : 1;
	return 0;
}

void
CoopMultiCollected(int32 id)
{
	taken[takenAt].id = id;
	taken[takenAt].ctx = cur;
	takenAt = (takenAt + 1) % (int)ARRAY_SIZE(taken);
}
