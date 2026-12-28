// The co-op transport (coop_transport.h): socket, net thread, peer, address lookup, packing, test lag and loss, byte counts, wall clock.
#include "coop_transport.h"
#include "coop_rules.h"	// the time compares (CoopWithin, CoopEveryAt)
#include "coop_nat.h"	// what a side packet looks like
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <atomic>

static int sock = -1;
static sockaddr_in peer;
static bool havePeer;
uint32 lastRecv;
int dbgRecv, dbgBadSize, dbgBadMagic, dbgBadPeer;

static long long
MonoMs(void)
{
	timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (long long)t.tv_sec*1000 + t.tv_nsec/1000000;
}

// wall clock: CTimer stops while paused or in menus. The machine's monotonic clock less a base every game on one box shares (the `at wall`
uint32
NowMs(void)
// lines are compared across the two logs: WALLDIFF, coop-trace.sh): the clock rounded down to a multiple of 2^30 ms (12.4 days) when the
// game started, so a running game stays under 2^31 for 12 days or more. Times straight off the uptime crossed 2^31 at 24.8 days, and every
// 0 sentinel and 0-started throttle read as the far future or never due (every mission failed at once, "the guest was wasted"; ownership
// never asked). Still: compare times as (int32)(a - b), never a > b, and never return 0 (it means "never" in the sentinels)
{
	static const long long base = MonoMs() & ~((1LL << 30) - 1);
	// test: a game running for weeks (2147483648: past the half-way wrap)
	static uint32 offset = TestEnv("COOP_NOWOFFSET") ? (uint32)strtoul(TestEnv("COOP_NOWOFFSET"), NULL, 0) : 0;
	uint32 ms = (uint32)(MonoMs() - base) + offset;
	return ms ? ms : 1;
}

// ---------------------------------------------------------------- the test lag queue and the byte counts
// COOP_SIMLAG=ms[,jitter]: each packet is held that long before it really goes (a simulated internet path); COOP_NETSTATS prints the counts each second
// COOP_SIMRATE=bytes per second[,percent]: an uplink that carries no more (a packet waits for those before it); percent: the vehicle and
// ped lists count as that share of their size (what a smaller list format would gain, before writing one)
static int simRate, simNpcPercent = 100;
static const bool simRateSet = TestEnv("COOP_SIMRATE") && sscanf(TestEnv("COOP_SIMRATE"), "%d,%d", &simRate, &simNpcPercent) >= 1;
// COOP_SIMMTU=n: a path that drops every datagram over n bytes (what a VPN or tunnel does with the fragments of a bigger one)
static const int simMtu = TestEnv("COOP_SIMMTU") ? atoi(TestEnv("COOP_SIMMTU")) : 0;
static double simFreeAt;	// when the simulated uplink has sent everything before this packet (ms, NowMs's clock)
#define SIM_LIST_MAGIC 0x4E504331	// the vehicle and ped lists (COOP_NPC_MAGIC: the packets are not known here)
struct LagPacket { uint32 due; int len; uint8 data[2048]; };
static LagPacket lagQueue[512];
static int lagCount;
static uint32 netBytes, netPackets, netLast;
// per packet type, in the order first seen: bytes on the wire with the IP and UDP headers, the largest datagram (UDP payload, packed, and
// as built before packing) and how many went over the wire limit
static struct {
	uint32 magic;	// the packet's type (its first word before packing)
	uint32 bytes;	// on the wire this second, headers included
	int maxSent;	// the largest UDP payload sent (after the zero packing)
	int maxBuilt;	// the largest packet as built (before the packing)
	int over;	// datagrams over WireLimit() this second
} netByType[16];
static const bool netStatsLog = LogEnv("COOP_NETSTATS") != NULL;	// the bytes and packets out per second

static void
CountOut(uint32 magic, int len, int builtLen)
{
	netBytes += len + COOP_IP_UDP_HEADERS;
	netPackets++;
	for(int i = 0; i < 16; i++)
		if(netByType[i].magic == magic || !netByType[i].magic){
			netByType[i].magic = magic;
			netByType[i].bytes += len + COOP_IP_UDP_HEADERS;
			if(len > netByType[i].maxSent) netByType[i].maxSent = len;
			if(builtLen > netByType[i].maxBuilt) netByType[i].maxBuilt = builtLen;
			if(len > WireLimit()) netByType[i].over++;
			return;
		}
}

// The largest datagram sent: ini [net] mtu= (UDP payload bytes, COOP_WIRE_LIMIT_MIN up to COOP_MAX_PACKET), else COOP_WIRE_LIMIT. Some VPNs,
// tunnels and Wi-Fi paths carry less than an Ethernet frame and drop what IP split to fit; 1200 goes through nearly all of them
static int
WireLimitRead(void)
{
	int v = CoopIniInt("net", "mtu", COOP_WIRE_LIMIT);
	if(v < COOP_WIRE_LIMIT_MIN) v = COOP_WIRE_LIMIT_MIN;
	if(v > COOP_MAX_PACKET) v = COOP_MAX_PACKET;
	return v;
}

// read again at each OpenSocket (a host or join): a value changed in the menu's SETTINGS page counts from the next link
static int wireLimit;
int
WireLimit(void)
{
	if(!wireLimit) wireLimit = WireLimitRead();
	return wireLimit;
}

static void
FlushLagLocked(void)
{
	uint32 now = NowMs();
	int k = 0;
	for(int i = 0; i < lagCount; i++){
		if((!lagQueue[i].due || (int32)(now - lagQueue[i].due) >= 0))
			sendto(sock, (const char*)lagQueue[i].data, lagQueue[i].len, 0, (sockaddr*)&peer, sizeof(peer));
		else lagQueue[k++] = lagQueue[i];
	}
	lagCount = k;
}

// ---------------------------------------------------------------- the net thread
// The net thread reads the socket as packets land and stamps each arrival; Receive drains the ring. Read once a frame, a packet
// that landed just after the read would wait a whole frame, and the age estimates (AgeOf's minimum, the avatar's lateness deviation) would
// take that wait for network jitter (tools/net-bench.sh measures the shown delay). It also sends the test lag queue (COOP_SIMLAG) at its
// due time: flushed once a frame it would add the same wait on the sender, which no real link has,
// so lagged benches before this read 20-30 ms worse than a real link. COOP_NETTHREAD=0 (test) reads from the frame as before.
static pthread_t netThread;
static std::atomic<bool> netThreadOn;
static pthread_mutex_t netLock = PTHREAD_MUTEX_INITIALIZER;
struct RxPacket { uint32 at; int len; sockaddr_in from; uint8 data[COOP_MAX_DATAGRAM]; };
#define RX_RING 256
static RxPacket rxRing[RX_RING];
static int rxHead, rxTail;
static uint32 arrivedMs;	// NextPacket: when the packet it returned landed (read time without the thread)
uint32 ArrivedMs(void) { return arrivedMs; }

static void
FlushLag(void)
{
	if(netThreadOn) pthread_mutex_lock(&netLock);
	FlushLagLocked();
	if(netThreadOn) pthread_mutex_unlock(&netLock);
}

static void *
NetThreadMain(void *)
{
	while(netThreadOn){
		pollfd pf;
		pf.fd = sock;
		pf.events = POLLIN;
		pf.revents = 0;
		poll(&pf, 1, 2);
		pthread_mutex_lock(&netLock);
		FlushLagLocked();
		for(;;){
			int next = (rxHead + 1) % RX_RING;
			if(next == rxTail) break;
			RxPacket &r = rxRing[rxHead];
			socklen_t l = sizeof(r.from);
			int n = recvfrom(sock, (char*)r.data, sizeof(r.data), 0, (sockaddr*)&r.from, &l);
			if(n < 0) break;
			r.len = n;
			r.at = NowMs();
			rxHead = next;
		}
		pthread_mutex_unlock(&netLock);
	}
	return NULL;
}

// ---------------------------------------------------------------- packing: zero runs as (0, count), the state packet is mostly empty event slots and padding
int
ZipZeros(const uint8 *in, int n, uint8 *out)
{
	int o = 0;
	for(int i = 0; i < n;){
		if(in[i] == 0){
			int run = 1;
			while(i + run < n && in[i + run] == 0 && run < 255) run++;
			out[o++] = 0;
			out[o++] = run;
			i += run;
		}else
			out[o++] = in[i++];
	}
	return o;
}

int
UnzipZeros(const uint8 *in, int n, uint8 *out, int cap)
{
	int o = 0;
	for(int i = 0; i < n; i++){
		if(in[i] == 0){
			if(i + 1 >= n) return -1;
			int run = in[++i];
			if(o + run > cap) return -1;
			memset(out + o, 0, run);
			o += run;
		}else{
			if(o >= cap) return -1;
			out[o++] = in[i];
		}
	}
	return o;
}

// side packets, read on the main thread only (NextPacket sets them aside as it meets them)
struct SidePacket {
	int len;
	sockaddr_in from;
	uint8 data[COOP_SIDE_PACKET];
};
#define SIDE_QUEUE 8
static SidePacket sideQueue[SIDE_QUEUE];
static int sideCount;

static bool
IsSidePacket(const uint8 *buf, int n)
{
	uint32 magic = 0;
	if(n >= 4) memcpy(&magic, buf, 4);
	if(magic == COOP_PUNCH_MAGIC || magic == COOP_LAN_MAGIC) return true;
	// a STUN message's length field counts what follows its head: a game packet matching cookie and length by chance is not a worry
	return CoopStunLooksLike(buf, n) && (buf[2] << 8 | buf[3]) == n - COOP_STUN_HEAD;
}

static void
KeepSidePacket(const uint8 *buf, int n, const sockaddr_in &from)
{
	if(sideCount == SIDE_QUEUE) return;	// nobody is reading them: the oldest are kept, they are as good as these
	SidePacket &p = sideQueue[sideCount++];
	p.len = n < COOP_SIDE_PACKET ? n : COOP_SIDE_PACKET;
	memcpy(p.data, buf, p.len);
	p.from = from;
}

int
NextSidePacket(uint8 *buf, int cap, sockaddr_in &from)
{
	if(!sideCount) return -1;
	int n = sideQueue[0].len < cap ? sideQueue[0].len : cap;
	memcpy(buf, sideQueue[0].data, n);
	from = sideQueue[0].from;
	sideCount--;
	memmove(sideQueue, sideQueue + 1, sideCount * sizeof(sideQueue[0]));
	return n;
}

bool SocketOpen(void) { return sock >= 0; }

bool
SendTo(const void *buf, int len, const sockaddr_in &to)
{
	if(sock < 0 || len < 4) return false;
	uint32 magic;
	memcpy(&magic, buf, 4);
	CountOut(magic, len, len);
	return sendto(sock, (const char*)buf, len, 0, (const sockaddr*)&to, sizeof(to)) == len;
}

void
AllowBroadcast(void)
{
	int on = 1;
	if(sock >= 0) setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (const char*)&on, sizeof(on));
}

static int NextLinkPacket(uint8 *buf, int cap, sockaddr_in &from);

int	// the next packet for Receive, side packets set aside
NextPacket(uint8 *buf, int cap, sockaddr_in &from)
{
	for(;;){
		int n = NextLinkPacket(buf, cap, from);
		if(n < 0 || !IsSidePacket(buf, n)) return n;
		KeepSidePacket(buf, n, from);
	}
}

static int	// the next packet: from the thread's ring, else the socket; unpacked; sets arrivedMs
NextLinkPacket(uint8 *buf, int cap, sockaddr_in &from)
{
	int n = -1;
	if(!netThreadOn){
		socklen_t len = sizeof(from);
		n = recvfrom(sock, (char*)buf, cap, 0, (sockaddr*)&from, &len);
		arrivedMs = NowMs();
	}
	else{
		pthread_mutex_lock(&netLock);
		if(rxTail != rxHead){
			RxPacket &r = rxRing[rxTail];
			n = r.len < cap ? r.len : cap;
			memcpy(buf, r.data, n);
			from = r.from;
			arrivedMs = r.at;
			rxTail = (rxTail + 1) % RX_RING;
		}
		pthread_mutex_unlock(&netLock);
	}
	if(n < 0) return -1;
	uint32 magic = 0;
	if(n >= 4) memcpy(&magic, buf, 4);
	if(magic != COOP_Z_MAGIC) return n;
	static uint8 unz[COOP_MAX_DATAGRAM];
	int u = UnzipZeros(buf + 4, n - 4, unz, cap < (int)sizeof(unz) ? cap : (int)sizeof(unz));
	if(u < 0) return 0;	// a broken packet: Receive counts it as too short
	memcpy(buf, unz, u);
	return u;
}

// what goes on the wire for a packet: its zero-packed form in z (2 + 4 + 2*COOP_MAX_DATAGRAM bytes) when that is shorter; the length sent
static int
PackInto(const void *raw, int rawLen, uint8 *z)
{
	if(rawLen > COOP_MAX_DATAGRAM) return rawLen;
	uint32 zm = COOP_Z_MAGIC;
	memcpy(z, &zm, 4);
	int zl = 4 + ZipZeros((const uint8*)raw, rawLen, z + 4);
	return zl < rawLen ? zl : rawLen;
}

static uint8 measureZip[2 + 4 + 2*COOP_MAX_DATAGRAM];	// PackedLength's packing, thrown away (main thread only, as every sender)

int
PackedLength(const void *raw, int rawLen)
{
	return PackInto(raw, rawLen, measureZip);
}

// a prefix of a packet never packs longer than the whole (each byte adds to the zero-run form or not at all): the count is searched
int
WireFitCount(const uint8 *buf, int fixedLen, int entrySize, int n)
{
	int limit = WireLimit();
	if(n <= 0 || PackedLength(buf, fixedLen + n*entrySize) <= limit) return n;
	int fits = 0, over = n;	// fits: known to fit; over: known not to
	while(over - fits > 1){
		int mid = (fits + over)/2;
		if(PackedLength(buf, fixedLen + mid*entrySize) <= limit)
			fits = mid;
		else
			over = mid;
	}
	return fits;
}

void
Out(const void *raw, int rawLen)
{
	static uint8 z[2 + 4 + 2*COOP_MAX_DATAGRAM];
	const void *buf = raw;
	int len = PackInto(raw, rawLen, z);
	if(len < rawLen) buf = z;
	uint32 magic;
	memcpy(&magic, raw, 4);
	// the senders keep each packet under the limit; this catches one that did not
	if(len > WireLimit()){
		static uint32 said;
		if(CoopEveryAt(NowMs(), said, 1000)){
			printf("[COOP] packet %08x of %d bytes (%d raw, part %d) would fragment (over %d)\n", magic, len, rawLen,
				rawLen > 20 ? ((const uint8*)raw)[20] : -1, WireLimit());
		}
	}
	CountOut(magic, len, rawLen);
	// test only, read once (getenv + sscanf ran on every packet)
	static int simLoss = -1, simLag, simJitter, stallEvery, stallLen;
	static bool simLagOn;
	if(simLoss < 0){
		simLoss = TestEnv("COOP_SIMLOSS") ? atoi(TestEnv("COOP_SIMLOSS")) : 0;
		const char *sl = TestEnv("COOP_SIMLAG");
		simLagOn = sl && sscanf(sl, "%d,%d", &simLag, &simJitter) >= 1;
		// COOP_SIMSTALL=every,len: the path stalls for len ms every `every` ms; what was sent meanwhile arrives in one burst (a bad Wi-Fi
		// link)
		const char *st = TestEnv("COOP_SIMSTALL");
		if(st && sscanf(st, "%d,%d", &stallEvery, &stallLen) == 2 && stallEvery > 0) simLagOn = true; else stallEvery = 0;
		if(simRate > 0) simLagOn = true;
	}
	if(simMtu > 0 && len > simMtu){
		static uint32 said;
		if(CoopEveryAt(NowMs(), said, 1000)) printf("[COOP] simmtu: packet %08x of %d bytes dropped (over %d)\n", magic, len, simMtu);
		return;
	}
	if(simLoss > 0){	// test only: this percentage of packets is lost on the way (its own generator: the game's rand stays as it was)
		static uint32 lcg = 12345;
		lcg = lcg*1103515245u + 12345u;
		if((int)((lcg >> 16) % 100) < simLoss) return;
	}
	if(simLagOn && len <= (int)sizeof(lagQueue[0].data)){
		if(netThreadOn) pthread_mutex_lock(&netLock);
		if(lagCount < (int)(sizeof(lagQueue)/sizeof(lagQueue[0]))){
			LagPacket &q = lagQueue[lagCount++];
			q.due = NowMs() + simLag + (simJitter > 0 ? rand() % (simJitter + 1) : 0);
			if(simRate){
				uint32 now = NowMs();
				double start = simFreeAt && (int32)((uint32)simFreeAt - now) > 0 ? simFreeAt : (double)now;
				simFreeAt = start + (len + COOP_IP_UDP_HEADERS)*(magic == SIM_LIST_MAGIC ? simNpcPercent/100.0 : 1.0)*1000.0/simRate;
				q.due += (uint32)simFreeAt - now;
			}
			if(stallEvery){
				uint32 ph = NowMs() % (uint32)stallEvery;
				if(ph < (uint32)stallLen) q.due += stallLen - ph;
			}
			q.len = len;
			memcpy(q.data, buf, len);
		}
		if(netThreadOn) pthread_mutex_unlock(&netLock);
		return;
	}
	extern void CoopMultiSent(int bytes);
	CoopMultiSent(len);
	sendto(sock, (const char*)buf, len, 0, (sockaddr*)&peer, sizeof(peer));
}

void
NetStats(const char *side, float rttMs, const char *(*typeName)(uint32 magic), const char *link)
{
	FlushLag();
	uint32 now = NowMs();
	if(CoopWithin(now, netLast, 1000)) return;
	if(netStatsLog && netLast){
		char line[1200];
		static int recvLast;
		int o = snprintf(line, sizeof(line), "[COOP] net out %s: %u B/s, %u pkt/s, in %d pkt/s, rtt %.0f ms |", side, netBytes, netPackets,
			dbgRecv - recvLast, (double)rttMs);
		recvLast = dbgRecv;
		// per type: bytes, then the largest datagram sent/as built and how many went over the limit
		for(int i = 0; i < 16 && netByType[i].magic && o < (int)sizeof(line); i++)
			if(netByType[i].bytes)
				o += snprintf(line + o, sizeof(line) - o, " %s %u (%d/%d, %d over)", typeName(netByType[i].magic), netByType[i].bytes,
					netByType[i].maxSent, netByType[i].maxBuilt, netByType[i].over);
		printf("%s |%s\n", line, link);
	}
	netLast = now;
	netBytes = netPackets = 0;
	for(int i = 0; i < 16; i++){
		netByType[i].bytes = 0;
		netByType[i].maxSent = netByType[i].maxBuilt = netByType[i].over = 0;
	}
}

// ---------------------------------------------------------------- the socket and the peer
void
CloseSocket(void)
{
	if(netThreadOn){
		netThreadOn = false;
		pthread_join(netThread, NULL);
	}
	if(sock >= 0) CoopCloseSock(sock);
	sock = -1;
	havePeer = false;
	sideCount = 0;
	lagCount = 0;	// the test lag queue's packets were the old link's: a relink sent them to the new peer
}

bool HavePeer(void) { return havePeer; }

int
PeerMatch(const sockaddr_in &from)
{
	if(!havePeer || from.sin_port != peer.sin_port) return 0;
	return from.sin_addr.s_addr == peer.sin_addr.s_addr ? 1 : 2;
}

// the peer is written under the lock while the net thread runs: the thread sends the test lag queue to it
static void
PeerSet(const sockaddr_in &a)
{
	if(netThreadOn) pthread_mutex_lock(&netLock);
	peer = a;
	if(netThreadOn) pthread_mutex_unlock(&netLock);
}

void
AdoptPeer(const sockaddr_in &from)
{
	PeerSet(from);
	havePeer = true;
}
const char *PeerAddr(void) { return inet_ntoa(peer.sin_addr); }

// "host", "host:port" or "a.b.c.d[:port]": where Join() will send. A numeric address is set at once; a name is looked up on a thread
// (getaddrinfo blocked the frame for as long as the DNS answer took) and ResolvePoll says when it is in
static pthread_mutex_t resolveLock = PTHREAD_MUTEX_INITIALIZER;
// state 0 idle, 1 looking up, 2 found, 3 failed; gen: the lookup asked for last (an older thread's answer is dropped)
static struct { char host[COOP_HOST_NAME]; int port; int state; unsigned gen; sockaddr_in addr; } resolve;
struct ResolveJob { char host[COOP_HOST_NAME]; int port; unsigned gen; };

static void *
ResolveRun(void *arg)
{
	ResolveJob *j = (ResolveJob*)arg;
	addrinfo hints, *res = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_DGRAM;
	int err = getaddrinfo(j->host, NULL, &hints, &res);
	bool ok = err == 0 && res;
	sockaddr_in a;
	memset(&a, 0, sizeof(a));
	if(ok) a = *(sockaddr_in*)res->ai_addr;
	if(res) freeaddrinfo(res);
	pthread_mutex_lock(&resolveLock);
	if(j->gen == resolve.gen){
		resolve.addr = a;
		resolve.port = j->port;
		resolve.state = ok ? 2 : 3;
	}
	pthread_mutex_unlock(&resolveLock);
	delete j;
	return NULL;
}

static void
SetPeer(const sockaddr_in &a, int port)
{
	sockaddr_in p = a;
	p.sin_family = AF_INET;
	p.sin_port = htons(port > 0 ? port : COOP_PORT);
	PeerSet(p);
}

int
ResolvePeer(const char *text)
{
	char host[COOP_HOST_NAME];
	snprintf(host, sizeof(host), "%s", text);
	int port = 0;
	if(char *c = strchr(host, ':')){
		*c = 0;
		port = atoi(c + 1);
	}
	sockaddr_in none;
	memset(&none, 0, sizeof(none));
	PeerSet(none);
	// Windows: getaddrinfo fails before WSAStartup, and a typed address is looked up before any socket opens (every join from the box said
	// "could not find that address")
	CoopNetInit();
	if(!host[0]){
		printf("[COOP] no address to join\n");
		return 0;
	}
	sockaddr_in a;
	memset(&a, 0, sizeof(a));
	if(inet_pton(AF_INET, host, &a.sin_addr) == 1){
		SetPeer(a, port);
		return 1;
	}
	ResolveJob *j = new ResolveJob;
	snprintf(j->host, sizeof(j->host), "%s", host);
	j->port = port;
	pthread_mutex_lock(&resolveLock);
	j->gen = ++resolve.gen;
	snprintf(resolve.host, sizeof(resolve.host), "%s", host);
	resolve.state = 1;
	pthread_mutex_unlock(&resolveLock);
	pthread_t th;
	if(pthread_create(&th, NULL, ResolveRun, j) != 0){
		pthread_mutex_lock(&resolveLock);
		resolve.state = 0;
		pthread_mutex_unlock(&resolveLock);
		delete j;
		printf("[COOP] address \"%s\": no thread for the lookup\n", host);
		return 0;
	}
	pthread_detach(th);
	printf("[COOP] looking up address \"%s\"...\n", host);	// "address": the reports' scrub takes the name out
	return 2;
}

int
ResolvePoll(void)
{
	pthread_mutex_lock(&resolveLock);
	int st = resolve.state;
	sockaddr_in a = resolve.addr;
	int port = resolve.port;
	if(st >= 2) resolve.state = 0;
	pthread_mutex_unlock(&resolveLock);
	if(st == 1) return 2;
	if(st != 2){
		printf("[COOP] address \"%s\" not resolved\n", resolve.host);
		return 0;
	}
	SetPeer(a, port);
	printf("[COOP] address \"%s\" resolved\n", resolve.host);
	return 1;
}

bool
Join(uint32 now)
{
	if(!OpenSocket(false)) return false;
	havePeer = true;
	lastRecv = now;
	return true;
}

bool
PeerSilent(uint32 now)
{
	if((lastRecv && (int32)(now - lastRecv) <= COOP_TIMEOUT_MS)) return false;
	printf("[COOP] timeout, silent for %u ms (ok %d, badsize %d, badmagic %d, badpeer %d)\n",
		now - lastRecv, dbgRecv, dbgBadSize, dbgBadMagic, dbgBadPeer);
	return true;
}

int CoopMultiCur(void);	// coop_multi.cpp
void
CoopTransportScratch(char *&lag, int &lagLen, char *&rx, int &rxLen)
{
	lag = (char*)lagQueue;
	lagLen = sizeof(lagQueue);
	rx = (char*)rxRing;
	rxLen = sizeof(rxRing);
}

bool
OpenSocket(bool bindPort)
{
	CoopNetInit();
	// one socket at a time: a second open left the first bound (a host's port) and its thread reading the new one
	if(sock >= 0) CloseSocket();
	sock = (int)socket(AF_INET, SOCK_DGRAM, 0);
	if(sock < 0) return false;
	CoopNonBlock(sock);
	if(bindPort){
		sockaddr_in a;
		memset(&a, 0, sizeof(a));
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_ANY);
		a.sin_port = htons(COOP_PORT + CoopMultiCur());
		if(bind(sock, (sockaddr*)&a, sizeof(a)) < 0){
			CloseSocket();
			return false;
		}
	}
	// 1 MB of receive buffer: a frame stall of 600 ms at 90 packets/s lost about 30 packets with 16 KB (Windows' default is 64 KB with no
	// headroom); COOP_RCVBUF=n (test) sets another
	{
		int v = TestEnv("COOP_RCVBUF") ? atoi(TestEnv("COOP_RCVBUF")) : 1 << 20;
		setsockopt(sock, SOL_SOCKET, SO_RCVBUF, (const char*)&v, sizeof(v));
		socklen_t l = sizeof(v);
		v = 0;
		getsockopt(sock, SOL_SOCKET, SO_RCVBUF, (char*)&v, &l);
		printf("[COOP] socket receive buffer %d bytes\n", v);
	}
	wireLimit = WireLimitRead();
	printf("[COOP] wire limit %d bytes a datagram\n", WireLimit());
	if(!(TestEnv("COOP_NETTHREAD") && atoi(TestEnv("COOP_NETTHREAD")) == 0) && !netThreadOn){
		rxHead = rxTail = 0;
		netThreadOn = true;
		if(pthread_create(&netThread, NULL, NetThreadMain, NULL) != 0) netThreadOn = false;
		printf("[COOP] net thread %s\n", netThreadOn ? "on" : "failed");
	}
	return true;
}
