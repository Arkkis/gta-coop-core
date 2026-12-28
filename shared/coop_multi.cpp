// EXPERIMENT: more than one guest (coop_multi.h)
#include "coop_internal.h"
#include "coop_multi.h"

#define MULTI_MAX 3
#define MULTI_EVENTS 32
extern char coopMultiDataBegin[], coopMultiDataEnd[], coopMultiBssBegin[], coopMultiBssEnd[];
void CoopTransportScratch(char *&lag, int &lagLen, char *&rx, int &rxLen);	// coop_transport.cpp

static char *saved[MULTI_MAX];
static int count, cur;
struct Range { char *at; int len; };
static Range range[6];
static int ranges, imageLen;
struct GuestSeen { bool up, linked; CPed *proxy; int32 proxyRef; CPlayerPed *sensor; CVector at; int numOwned; struct { int32 id; bool isVeh; } owned[COOP_MAX_OWNED]; };
static GuestSeen seen[MULTI_MAX];
static uint32 sent[MULTI_MAX];	// UDP payload bytes since the last line
void CoopMultiSent(int bytes) { sent[cur] += bytes; }
struct KeptHit { int ctx, weapon, piece, dir; float damage; bool byPlayer; int32 by; bool byVeh; };
static KeptHit hits[64];
static int numHits;
static CoopEvent relay[MULTI_MAX][MULTI_EVENTS];
static int numRelay[MULTI_MAX];
static bool relaying;
static double swapMs, workMs;
static uint32 swaps, workFrames, saidAt;

static double
Ms(void)
{
	static LARGE_INTEGER f;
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
SwapTo(int c)
{
	if(c == cur) return;
	double t = Ms();
	CopyOut(saved[cur]);
	CopyIn(saved[c]);
	cur = c;
	swapMs += Ms() - t;
	swaps++;
}

int CoopMultiCur(void) { return cur; }

static void
Start(void)
{
	const char *e = getenv("COOP_GUESTS");
	count = e ? atoi(e) : 1;
	if(count < 1) count = 1;
	if(count > MULTI_MAX) count = MULTI_MAX;
	if(count == 1) return;
	Range skip[3];
	CoopTransportScratch(skip[0].at, skip[0].len, skip[1].at, skip[1].len);
	skip[2].at = (char*)&guest;
	skip[2].len = sizeof(guest);
	AddRange(coopMultiDataBegin, coopMultiDataEnd, skip, 3);
	AddRange(coopMultiBssBegin, coopMultiBssEnd, skip, 3);
	for(int i = 0; i < count; i++){
		saved[i] = (char*)malloc(imageLen);
		CopyOut(saved[i]);	// no guest yet: each starts as the untouched link
	}
	printf("[COOP] multi: %d guests, %d bytes each\n", count, imageLen);
}

static void
Note(void)
{
	GuestSeen &g = seen[cur];
	g.up = coopState == COOP_LINKED;	// sends start here: the guest is ready only once it heard the host
	g.linked = isHost && coopState == COOP_LINKED && haveRemote;
	g.proxy = proxy;
	g.proxyRef = proxyRef;
	g.sensor = host.sensor;
	g.numOwned = host.numOwned;
	for(int i = 0; i < host.numOwned; i++){
		g.owned[i].id = host.owned[i].id;
		g.owned[i].isVeh = host.owned[i].isVeh;
	}
	g.at = CVector(remote.x, remote.y, remote.z);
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
	double t = Ms();
	CCoop::Process();
	if(count == 1) return;
	TakeKept();
	Note();
	bool hosting = isHost && (coopState == COOP_HOSTING || coopState == COOP_LINKED);
	for(int i = 1; hosting && i < count; i++){
		SwapTo(i);
		if(coopState == COOP_READY && OpenSocket(true)){
			coopState = COOP_HOSTING;
			isHost = true;
			printf("[COOP] multi: hosting guest %d on port %d\n", i + 1, COOP_PORT + i);
		}
		CCoop::Process();
		TakeKept();
		Note();
	}
	SwapTo(0);
	numHits = 0;
	workMs += Ms() - t;
	workFrames++;
	uint32 now = NowMs();
	if(CoopEveryAt(now, saidAt, 5000)){
		printf("[COOP] multi: %u frames, %.2f ms a frame in co-op (%.2f of it swapping, %.1f swaps), peds %d/%d, cars %d/%d, linked %d%d%d\n",
			workFrames, workMs/workFrames, swapMs/workFrames, (double)swaps/workFrames, CPools::GetPedPool()->GetNoOfUsedSpaces(),
			CPools::GetPedPool()->GetSize(), CPools::GetVehiclePool()->GetNoOfUsedSpaces(), CPools::GetVehiclePool()->GetSize(),
			seen[0].linked, seen[1].linked, seen[2].linked);
		for(int i = 0; i < count; i++){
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
	CCoop::PostWorld();
	for(int i = 1; count > 1 && i < count; i++){
		if(!seen[i].up) continue;
		SwapTo(i);
		CCoop::PostWorld();
		Note();
	}
	SwapTo(0);
	workMs += Ms() - t;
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

CPlayerPed *
CoopMultiSensorFor(CEntity *e, CPlayerPed *own)
{
	CPlayerPed *best = own;
	float d = (own->GetPosition() - e->GetPosition()).MagnitudeSqr();
	for(int i = 0; i < count; i++){
		if(i == cur || !seen[i].linked || !seen[i].sensor) continue;
		float o = (seen[i].sensor->GetPosition() - e->GetPosition()).MagnitudeSqr();
		if(o < d){
			d = o;
			best = seen[i].sensor;
		}
	}
	return best;
}

void
CoopMultiNearest(const CVector &pos, CVector &best)
{
	for(int i = 0; i < count; i++)
		if(i != cur && seen[i].linked && (seen[i].at - pos).Magnitude2D() < (best - pos).Magnitude2D()) best = seen[i].at;
}

void
CoopMultiPassIn(void)
{
	if(count < 2) return;
	int c = (int)(NowMs()/2000 % count);	// two seconds each: the zone's ped and car models change with the guest
	if(seen[c].linked) SwapTo(c);
}

void
CoopMultiPassOut(void)
{
	if(count > 1) SwapTo(0);
}

void
CoopMultiRelay(const CoopEvent &e)
{
	if(count < 2 || relaying || !isHost) return;
	for(int i = 0; i < count; i++)
		if(i != cur && seen[i].linked && numRelay[i] < MULTI_EVENTS) relay[i][numRelay[i]++] = e;
}
