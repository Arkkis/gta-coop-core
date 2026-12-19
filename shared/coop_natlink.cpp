// coop_natlink.cpp -- the socket side of joining by invite code (coop_natlink.h). The main thread does everything on the game socket (STUN,
// punches, the LAN search: what NextPacket sets aside comes back through NextSidePacket); two kinds of worker thread do what blocks: the
// lookup of the STUN servers' names and the HTTP to the signal server. They hand their results over under natLock, each tagged with the
// start it belongs to (gen), so a thread of an earlier start finds its work dropped and ends.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "coop_natlink.h"
#include "coopupnp.h"

#define NAT_STUN_SERVERS 2
#define NAT_STUN_RETRY_MS 1000	// a STUN request unanswered this long is sent again
#define NAT_STUN_TRIES 5	// then the server is given up until the next round
#define NAT_STUN_REFRESH_MS 15000	// the host asks again this often while it waits: a router may move the public port
#define NAT_PUNCH_EVERY_MS 250
#define NAT_PUNCH_FOR_MS 5000	// how long the host punches towards one guest address
#define NAT_PUNCH_TARGETS 4	// guest addresses punched at once, and taken in a minute (a flood on the topic opens nothing more)
#define NAT_PUNCH_WINDOW_MS 60000
#define NAT_LAN_EVERY_MS 200
#define NAT_LAN_FOR_MS 2000
#define NAT_LAN_WAIT_MS 2000	// a guest that has no STUN answer by then posts nothing and searches its own network
#define NAT_POLL_TIMEOUT_MS 30000	// the signal server holds a poll 25 s
#define NAT_POLL_RETRY_MS 2000	// after a failed poll, doubled up to the next
#define NAT_POLL_HELD_MS 15000	// a poll that failed after this long was held and cut on the way (Wine's WinHTTP at 21 s): asked again at once
#define NAT_POLL_RETRY_MAX_MS 30000
#define NAT_POLL_ANSWER 2048	// "seq N" and at most 8 lines of at most 100 bytes
#define NAT_POLL_LINES 8	// guest addresses waiting for the main thread
#define NAT_URL 256
#define NAT_SERVER_LIST 256
#define NAT_LOCAL_ADDRS 8
#define NAT_NOTICE 96
#define NAT_REGISTER_EVERY_MS 120000	// the code server forgets a short code 5 minutes after its last registration
#define NAT_REGISTER_RETRY_MS 30000	// after a failed registration (the long code is shown meanwhile)
#define NAT_CODE_SERVER_MS 10000	// one registration or lookup
#define NAT_CODE_ANSWER 64

enum NatRole {
	NAT_OFF,
	NAT_HOST,
	NAT_GUEST,
};

struct StunServer {
	sockaddr_in addr;	// sin_port 0: not looked up (yet)
	uint8 txid[COOP_STUN_TXID];	// this round's request
	bool pending;	// a round is open: asked until answered or NAT_STUN_TRIES
	int tries;
	uint32 askedAt;	// 0 never
	uint32 ip;	// what the server saw last (host order), 0 nothing yet
	uint16 port;
};

struct PunchTarget {
	sockaddr_in addr;
	uint32 until;	// 0: a free slot
	uint32 next;
};

// the main thread's
static struct {
	int role;	// NatRole
	uint64 secret;	// the host's, made once a process: a guest that rejoins after a load still holds the code
	bool haveSecret;
	char key[16];
	char topic[40];
	uint64 tag;
	bool punchAny;	// test: punch towards private addresses too (both games on one machine)
	char signalUrl[NAT_URL];
	StunServer stun[NAT_STUN_SERVERS];
	int stunCount;
	uint32 startedAt;
	uint32 refreshAt;
	uint32 codeIp;	// the host's code (host order), the guest's host
	uint16 codePort;
	bool codeSaid;
	bool symmetricSaid;
	bool lanAnswerSaid;
	bool privateSaid;
	PunchTarget punch[NAT_PUNCH_TARGETS];
	uint32 punchWindowAt;
	int punchesInWindow;
	bool posted;
	uint32 lanUntil;
	uint32 lanNext;
	bool lanStarted;
	bool adoptedLan;
	sockaddr_in adopted;	// the address the guest last took the host's packets from (sin_port 0: none)
	char notice[NAT_NOTICE];
	char owner[40];	// the host's name for its short code's registration
	char registeredFor[COOP_INVITE_LEN + 1];	// the long code the last registration carried
	uint32 registerAt;	// the next registration (0: none yet)
} nat;

// the threads' hand-over, under natLock
static pthread_mutex_t natLock = PTHREAD_MUTEX_INITIALIZER;
static struct {
	unsigned gen;	// the start asked for last
	bool stunResolved;
	sockaddr_in stunAddr[NAT_STUN_SERVERS];
	int stunCount;
	bool pollWanted;	// the host is waiting for a guest (no poll while linked)
	int lineCount;
	uint32 lineIp[NAT_POLL_LINES];
	uint16 linePort[NAT_POLL_LINES];
	bool registering;	// a registration is on its way
	int registered;	// the short code: 1 the server gave one (shortCode), -1 the last registration failed, 0 none answered yet
	char shortCode[COOP_SHORT_CHARS + 1];
	unsigned lookupGen;	// the lookup asked for last (a new one, or NatStop, drops an older answer)
	int lookup;	// NatLookupPoll's answer
	CoopInvite lookupCode;
} shared;

static bool
LiveGen(unsigned gen)
{
	pthread_mutex_lock(&natLock);
	bool live = shared.gen == gen;
	pthread_mutex_unlock(&natLock);
	return live;
}

static void
Address(uint32 ip, uint16 port, sockaddr_in &out)
{
	memset(&out, 0, sizeof(out));
	out.sin_family = AF_INET;
	out.sin_addr.s_addr = htonl(ip);
	out.sin_port = htons(port);
}

static bool
SameAddress(const sockaddr_in &a, const sockaddr_in &b)
{
	return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

// ---- the STUN servers' names, looked up on a thread
struct ResolveJob {
	unsigned gen;
	char list[NAT_SERVER_LIST];
};

static bool
LookUp(const char *host, int port, sockaddr_in &out)
{
	memset(&out, 0, sizeof(out));
	out.sin_family = AF_INET;
	out.sin_port = htons(port);
	if(inet_pton(AF_INET, host, &out.sin_addr) == 1) return true;
	addrinfo hints, *res = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_DGRAM;
	bool ok = getaddrinfo(host, NULL, &hints, &res) == 0 && res;
	if(ok) out.sin_addr = ((sockaddr_in*)res->ai_addr)->sin_addr;
	if(res) freeaddrinfo(res);
	return ok;
}

// the next item of a list cut at any of seps (the Windows runtime has no reentrant strtok); nil at the end
static char *
NextItem(char **cursor, const char *seps)
{
	char *at = *cursor + strspn(*cursor, seps);
	if(!*at) return NULL;
	char *end = at + strcspn(at, seps);
	*cursor = *end ? end + 1 : end;
	*end = 0;
	return at;
}

static void *
ResolveRun(void *arg)
{
	ResolveJob *j = (ResolveJob*)arg;
	sockaddr_in found[NAT_STUN_SERVERS];
	int n = 0;
	char *cursor = j->list;
	for(char *item = NextItem(&cursor, ", "); item && n < NAT_STUN_SERVERS; item = NextItem(&cursor, ", ")){
		char *colon = strrchr(item, ':');
		int port = colon ? atoi(colon + 1) : 3478;
		if(colon) *colon = 0;
		if(port > 0 && port < 65536 && LookUp(item, port, found[n])) n++;
	}
	pthread_mutex_lock(&natLock);
	if(shared.gen == j->gen){
		memcpy(shared.stunAddr, found, sizeof(found));
		shared.stunCount = n;
		shared.stunResolved = true;
	}
	pthread_mutex_unlock(&natLock);
	if(!n) printf("[COOP] invite: no STUN server found by name: the code cannot carry the public address\n");
	delete j;
	return NULL;
}

static void
StartThread(void *(*fn)(void*), void *job)
{
	pthread_t th;
	if(pthread_create(&th, NULL, fn, job) == 0) pthread_detach(th);
	else printf("[COOP] invite: no thread for the network work\n");
}

static void
ResolveStun(unsigned gen)
{
	ResolveJob *j = new ResolveJob;
	j->gen = gen;
	const char *list = TestEnv("COOP_STUN");
	if(list) snprintf(j->list, sizeof(j->list), "%s", list);
	else CoopIniString("net", "stun", COOP_STUN_SERVERS, j->list, sizeof(j->list));
	StartThread(ResolveRun, j);
}

// ---- the signal server: the host's long poll and the guest's post
struct SignalJob {
	unsigned gen;
	char url[NAT_URL + 48];	// the topic's
	char line[COOP_SIGNAL_LINE];	// the guest's post
};

// one poll's answer: "seq N", then "<seq> <line>" per line newer than the poll's after=; the lines go to the main thread
static unsigned
TakePollAnswer(char *answer, unsigned gen, unsigned after)
{
	char *cursor = answer;
	for(char *line = NextItem(&cursor, "\n"); line; line = NextItem(&cursor, "\n")){
		unsigned seq;
		if(sscanf(line, "seq %u", &seq) == 1){
			after = seq;
			continue;
		}
		const char *space = strchr(line, ' ');
		uint32 ip;
		uint16 port;
		if(!space || !CoopSignalParse(space + 1, &ip, &port)) continue;
		pthread_mutex_lock(&natLock);
		if(shared.gen == gen && shared.lineCount < NAT_POLL_LINES){
			shared.lineIp[shared.lineCount] = ip;
			shared.linePort[shared.lineCount] = port;
			shared.lineCount++;
		}
		pthread_mutex_unlock(&natLock);
	}
	return after;
}

static void *
PollRun(void *arg)
{
	SignalJob *j = (SignalJob*)arg;
	char *answer = new char[NAT_POLL_ANSWER];
	unsigned after = 0;
	int wait = NAT_POLL_RETRY_MS;
	bool failSaid = false;
	for(;;){
		pthread_mutex_lock(&natLock);
		bool live = shared.gen == j->gen;
		bool wanted = shared.pollWanted;
		pthread_mutex_unlock(&natLock);
		if(!live) break;
		if(!wanted){
			CoopSleepMs(500);
			continue;
		}
		char url[sizeof(j->url) + 24];
		snprintf(url, sizeof(url), "%s?after=%u", j->url, after);
		int status = 0;
		uint32 askedAt = NowMs();
		bool answered = CoopHttpRequest("GET", url, NULL, NAT_POLL_TIMEOUT_MS, &status, answer, NAT_POLL_ANSWER) && status == 200;
		if(!answered && (int32)(NowMs() - askedAt) >= NAT_POLL_HELD_MS) continue;
		if(!answered){
			if(!failSaid && LiveGen(j->gen))
				printf("[COOP] invite: the signal server did not answer (status %d): a friend behind a strict router may not get in by code\n",
					status);
			failSaid = true;
			CoopSleepMs(wait);
			wait = wait * 2 < NAT_POLL_RETRY_MAX_MS ? wait * 2 : NAT_POLL_RETRY_MAX_MS;
			continue;
		}
		if(failSaid) printf("[COOP] invite: the signal server answers again\n");
		failSaid = false;
		wait = NAT_POLL_RETRY_MS;
		after = TakePollAnswer(answer, j->gen, after);
	}
	delete[] answer;
	delete j;
	return NULL;
}

static void *
PostRun(void *arg)
{
	SignalJob *j = (SignalJob*)arg;
	char answer[64];
	int status = 0;
	bool ok = false;
	for(int attempt = 0; attempt < 2 && !ok && LiveGen(j->gen); attempt++)
		ok = CoopHttpRequest("POST", j->url, j->line, 10000, &status, answer, sizeof(answer)) && status == 200;
	if(ok) printf("[COOP] invite: this player's public address went to the signal server, for the host to punch towards\n");
	else printf("[COOP] invite: the signal server took no address (status %d): only an open router lets this join through\n", status);
	delete j;
	return NULL;
}

static void
SignalTopicUrl(SignalJob *j)
{
	snprintf(j->url, sizeof(j->url), "%s/%s", nat.signalUrl, nat.topic);
}

// ---- the code server: the host's short code and the guest's lookup of one
struct CodeJob {
	unsigned gen;
	char url[NAT_URL + 16];
	char body[80];	// a registration's "<owner> <long code>", or "<owner> -" to drop it
};

static void
SignalUrl(char *out, size_t size)
{
	const char *url = TestEnv("COOP_SIGNALURL");
	if(url) snprintf(out, size, "%s", url);
	else CoopIniString("net", "signal", COOP_SIGNAL_URL, out, (int)size);
}

static void *
DropRun(void *arg)
{
	CodeJob *j = (CodeJob*)arg;
	char answer[NAT_CODE_ANSWER];
	int status = 0;
	CoopHttpRequest("POST", j->url, j->body, NAT_CODE_SERVER_MS, &status, answer, sizeof(answer));
	delete j;
	return NULL;
}

static void *
RegisterRun(void *arg)
{
	CodeJob *j = (CodeJob*)arg;
	char answer[NAT_CODE_ANSWER];
	char plain[COOP_SHORT_CHARS + 1];
	int status = 0;
	bool ok = CoopHttpRequest("POST", j->url, j->body, NAT_CODE_SERVER_MS, &status, answer, sizeof(answer)) && status == 200
		&& CoopShortAnswer(answer, plain, sizeof(plain));
	pthread_mutex_lock(&natLock);
	bool live = shared.gen == j->gen;
	bool first = live && ok && shared.registered != 1;
	bool failNew = live && !ok && shared.registered == 0;
	if(live){
		shared.registering = false;
		if(ok) snprintf(shared.shortCode, sizeof(shared.shortCode), "%s", plain);
		if(ok || shared.registered != 1) shared.registered = ok ? 1 : -1;
	}
	pthread_mutex_unlock(&natLock);
	if(first) printf("[COOP] invite: the code server gave a short code\n");
	if(failNew) printf("[COOP] invite: the code server took no code (status %d): the long code is shown\n", status);
	if(ok && !live){	// hosting stopped while it was on its way: the code goes now, not in 5 minutes
		char *space = strchr(j->body, ' ');
		if(space) snprintf(space, sizeof(j->body) - (size_t)(space - j->body), " -");
		DropRun(j);
		return NULL;
	}
	delete j;
	return NULL;
}

static void *
LookupRun(void *arg)
{
	CodeJob *j = (CodeJob*)arg;
	char answer[NAT_CODE_ANSWER];
	int status = 0;
	CoopInvite code = {};
	bool answered = CoopHttpRequest("GET", j->url, NULL, NAT_CODE_SERVER_MS, &status, answer, sizeof(answer));
	int result = answered && status == 200 && CoopLookupAnswer(answer, &code) ? 1 : answered && status == 404 ? 0 : -1;
	pthread_mutex_lock(&natLock);
	if(shared.lookupGen == j->gen){
		shared.lookup = result;
		shared.lookupCode = code;
	}
	pthread_mutex_unlock(&natLock);
	if(result == -1) printf("[COOP] invite: the code server did not answer the lookup (status %d)\n", status);
	delete j;
	return NULL;
}

// the host, each frame it has a long code: registered again when it changed or the last registration ages
static void
RegisterFrame(uint32 now)
{
	char code[COOP_INVITE_LEN + 1];
	CoopInvite invite = { nat.codeIp, nat.codePort, nat.secret };
	if(!nat.codeIp || !CoopInviteEncode(invite, code, sizeof(code))) return;
	bool due = strcmp(code, nat.registeredFor) || !nat.registerAt || (int32)(now - nat.registerAt) >= 0;
	if(!due) return;
	CodeJob *j = new CodeJob;
	if(!CoopInviteServerUrl(nat.signalUrl, j->url, sizeof(j->url))){
		delete j;
		return;
	}
	pthread_mutex_lock(&natLock);
	bool busy = shared.registering;
	j->gen = shared.gen;
	if(!busy) shared.registering = true;
	int registered = shared.registered;
	pthread_mutex_unlock(&natLock);
	if(busy){
		delete j;
		return;
	}
	if(strcmp(code, nat.registeredFor) && nat.registeredFor[0] && registered == 1)
		printf("[COOP] invite: the short code follows the moved public address\n");
	snprintf(j->body, sizeof(j->body), "%s %s", nat.owner, code);
	snprintf(nat.registeredFor, sizeof(nat.registeredFor), "%s", code);
	nat.registerAt = now + (registered == -1 ? NAT_REGISTER_RETRY_MS : NAT_REGISTER_EVERY_MS);
	StartThread(RegisterRun, j);
}

void
NatLookupStart(const char *plain)
{
	CodeJob *j = new CodeJob;
	char signal[NAT_URL], base[NAT_URL];
	SignalUrl(signal, sizeof(signal));
	pthread_mutex_lock(&natLock);
	j->gen = ++shared.lookupGen;
	shared.lookup = 2;
	pthread_mutex_unlock(&natLock);
	if(!CoopInviteServerUrl(signal, base, sizeof(base))){
		pthread_mutex_lock(&natLock);
		shared.lookup = -1;
		pthread_mutex_unlock(&natLock);
		printf("[COOP] invite: no code server beside the signal server's address\n");
		delete j;
		return;
	}
	snprintf(j->url, sizeof(j->url), "%s/%s", base, plain);
	StartThread(LookupRun, j);
}

int
NatLookupPoll(CoopInvite *code)
{
	pthread_mutex_lock(&natLock);
	int result = shared.lookup;
	if(result == 1) *code = shared.lookupCode;
	if(result != 2) shared.lookup = 0;
	pthread_mutex_unlock(&natLock);
	return result;
}

// ---- the main thread
static void
NewRound(void)
{
	for(int i = 0; i < NAT_STUN_SERVERS; i++){
		StunServer &s = nat.stun[i];
		if(!CoopRandom(s.txid, COOP_STUN_TXID))
			for(int b = 0; b < COOP_STUN_TXID; b++) s.txid[b] = (uint8)(rand() ^ (NowMs() >> (b % 4 * 8)));
		s.pending = true;
		s.tries = 0;
		s.askedAt = 0;
	}
}

// what both starts share: the key, the tag, the topic and the configuration, a new generation for the threads
static unsigned
Begin(int role, uint64 secret, uint32 now)
{
	nat.role = role;
	CoopInviteKey(secret, nat.key, sizeof(nat.key));
	CoopInviteTopic(nat.key, nat.topic, sizeof(nat.topic));
	nat.tag = CoopInviteTag(nat.key);
	SignalUrl(nat.signalUrl, sizeof(nat.signalUrl));
	CoopInviteOwner(nat.key, nat.owner, sizeof(nat.owner));
	nat.registeredFor[0] = 0;
	nat.registerAt = 0;
	nat.punchAny = TestEnv("COOP_PUNCHANY") != NULL;
	memset(nat.stun, 0, sizeof(nat.stun));
	nat.stunCount = 0;
	nat.startedAt = now;
	nat.refreshAt = now + NAT_STUN_REFRESH_MS;
	nat.codeIp = 0;
	nat.codePort = 0;
	nat.codeSaid = nat.symmetricSaid = nat.lanAnswerSaid = nat.privateSaid = false;
	memset(nat.punch, 0, sizeof(nat.punch));
	nat.punchWindowAt = 0;
	nat.punchesInWindow = 0;
	nat.posted = false;
	nat.lanUntil = nat.lanNext = 0;
	nat.lanStarted = nat.adoptedLan = false;
	memset(&nat.adopted, 0, sizeof(nat.adopted));
	NewRound();
	pthread_mutex_lock(&natLock);
	unsigned gen = ++shared.gen;
	shared.stunResolved = false;
	shared.stunCount = 0;
	shared.lineCount = 0;
	shared.pollWanted = role == NAT_HOST;
	shared.registering = false;
	shared.registered = 0;
	shared.shortCode[0] = 0;
	pthread_mutex_unlock(&natLock);
	ResolveStun(gen);
	return gen;
}

static uint64
HostSecret(void)
{
	if(nat.haveSecret) return nat.secret;
	uint64 secret = 0;
	if(const char *fixed = TestEnv("COOP_INVITESECRET")) secret = strtoull(fixed, NULL, 16);
	else{
		uint8 bytes[6] = {};
		if(!CoopRandom(bytes, sizeof(bytes))){
			printf("[COOP] invite: no secure random numbers, the code's secret is weaker\n");
			srand(NowMs());
			for(int i = 0; i < 6; i++) bytes[i] = (uint8)rand();
		}
		for(int i = 0; i < 6; i++) secret = secret << 8 | bytes[i];
	}
	secret &= COOP_INVITE_SECRET_MASK;
	if(!secret) secret = 1;
	nat.secret = secret;
	nat.haveSecret = true;
	return secret;
}

void
NatHostStart(uint32 now)
{
	if(nat.role == NAT_HOST) return;
	unsigned gen = Begin(NAT_HOST, HostSecret(), now);
	printf("[COOP] invite: hosting online, asking STUN for the public address\n");
	if(!nat.signalUrl[0]) return;
	SignalJob *j = new SignalJob;
	j->gen = gen;
	SignalTopicUrl(j);
	j->line[0] = 0;
	StartThread(PollRun, j);
}

void
NatJoinStart(const CoopInvite &code, uint32 now)
{
	Begin(NAT_GUEST, code.secret, now);
	nat.codeIp = code.ip;
	nat.codePort = code.port;
	printf("[COOP] invite: joining by code, asking STUN for this player's public address\n");
}

void
NatStop(void)
{
	pthread_mutex_lock(&natLock);
	shared.lookupGen++;	// a lookup still on its way is dropped
	shared.lookup = 0;
	pthread_mutex_unlock(&natLock);
	if(nat.role == NAT_OFF) return;
	pthread_mutex_lock(&natLock);
	shared.gen++;
	shared.pollWanted = false;
	shared.lineCount = 0;
	bool registered = shared.registered == 1;
	shared.registered = 0;
	shared.registering = false;
	pthread_mutex_unlock(&natLock);
	CodeJob *drop = new CodeJob;
	if(nat.role == NAT_HOST && registered && CoopInviteServerUrl(nat.signalUrl, drop->url, sizeof(drop->url))){
		drop->gen = 0;
		snprintf(drop->body, sizeof(drop->body), "%s -", nat.owner);
		StartThread(DropRun, drop);
	}else
		delete drop;
	nat.role = NAT_OFF;
	nat.codeIp = 0;
	printf("[COOP] invite: stopped\n");
}

const char *NatInviteKey(void) { return nat.role == NAT_HOST ? nat.key : ""; }

bool
NatInviteText(char *out, int size)
{
	if(nat.role != NAT_HOST || !nat.codeIp) return false;
	pthread_mutex_lock(&natLock);
	int registered = shared.registered;
	char plain[COOP_SHORT_CHARS + 1];
	snprintf(plain, sizeof(plain), "%s", shared.shortCode);
	pthread_mutex_unlock(&natLock);
	if(registered == 1){
		CoopShortShow(plain, out, (size_t)size);
		return true;
	}
	CoopInvite code = { nat.codeIp, nat.codePort, nat.secret };
	char server[NAT_URL];
	bool waitForShort = registered == 0 && CoopInviteServerUrl(nat.signalUrl, server, sizeof(server));
	return !waitForShort && CoopInviteEncode(code, out, (size_t)size);
}

bool
NatTakeNotice(char *out, int size)
{
	if(!nat.notice[0]) return false;
	snprintf(out, size, "%s", nat.notice);
	nat.notice[0] = 0;
	return true;
}

static void
TakeResolved(void)
{
	if(nat.stunCount) return;
	pthread_mutex_lock(&natLock);
	bool done = shared.stunResolved;
	int n = shared.stunCount;
	for(int i = 0; i < n; i++) nat.stun[i].addr = shared.stunAddr[i];
	pthread_mutex_unlock(&natLock);
	if(done) nat.stunCount = n ? n : -1;	// -1: looked up, none found
}

static void
StunFrame(uint32 now)
{
	if(nat.role == NAT_HOST && (int32)(now - nat.refreshAt) >= 0){
		nat.refreshAt = now + NAT_STUN_REFRESH_MS;
		NewRound();
	}
	for(int i = 0; i < nat.stunCount; i++){
		StunServer &s = nat.stun[i];
		if(!s.pending) continue;
		if(s.askedAt && (int32)(now - s.askedAt) < NAT_STUN_RETRY_MS) continue;
		if(s.tries == NAT_STUN_TRIES){
			s.pending = false;
			continue;
		}
		uint8 req[COOP_STUN_HEAD];
		CoopStunRequest(req, s.txid);
		SendTo(req, sizeof(req), s.addr);
		s.askedAt = now;
		s.tries++;
	}
}

static bool
TakeStunAnswer(const uint8 *buf, int n)
{
	for(int i = 0; i < nat.stunCount; i++){
		StunServer &s = nat.stun[i];
		uint32 ip;
		uint16 port;
		if(!s.pending || !CoopStunParse(buf, n, s.txid, &ip, &port)) continue;
		s.pending = false;
		s.ip = ip;
		s.port = port;
		return true;
	}
	return false;
}

// the guest: the host's packets come from this address from now on (its LAN address, or the port its router punched from)
static void
AdoptHost(const sockaddr_in &from, bool lan)
{
	if(SameAddress(from, nat.adopted) || (nat.adoptedLan && !lan)) return;
	nat.adopted = from;
	nat.adoptedLan = lan;
	AdoptPeer(from);
	printf("[COOP] invite: %s\n", lan ? "the host answered on this network: joining it there"
		: "the host's punch came through: talking to the address it came from");
}

static void
SidePacket(const uint8 *buf, int n, const sockaddr_in &from, bool hosting, bool joining)
{
	if(CoopStunLooksLike(buf, n)){
		TakeStunAnswer(buf, n);
		return;
	}
	int lan = CoopNatPacketKind(buf, n, COOP_LAN_MAGIC, nat.tag);
	if(nat.role == NAT_HOST && hosting && lan == LAN_SEARCH){
		uint8 here[COOP_NAT_PACKET];
		CoopNatPacket(COOP_LAN_MAGIC, nat.tag, LAN_HERE, here);
		SendTo(here, sizeof(here), from);
		if(!nat.lanAnswerSaid) printf("[COOP] invite: a guest on this network searched for this code: answered\n");
		nat.lanAnswerSaid = true;
		return;
	}
	if(nat.role != NAT_GUEST || !joining) return;
	if(lan == LAN_HERE) AdoptHost(from, true);
	else if(CoopNatPacketKind(buf, n, COOP_PUNCH_MAGIC, nat.tag) == LAN_PUNCH) AdoptHost(from, false);
}

// the host: the code follows the public address (the router's mapping, else what STUN saw)
static void
HostCodeFrame(void)
{
	uint32 upnpIp = 0;
	uint16 upnpPort = 0;
	bool mapped = CoopUpnpExternal(&upnpIp, &upnpPort);
	const StunServer *seen = NULL;
	for(int i = 0; i < nat.stunCount && !seen; i++) if(nat.stun[i].ip) seen = &nat.stun[i];
	uint32 ip;
	uint16 port;
	if(!CoopInviteAddress(upnpIp, mapped, upnpPort, seen ? seen->ip : 0, seen ? seen->port : 0, &ip, &port)) return;
	bool byRouter = mapped && ip == upnpIp && port == upnpPort;
	if(!byRouter && !nat.symmetricSaid && nat.stunCount == 2 && nat.stun[0].ip && nat.stun[0].ip == nat.stun[1].ip
		&& CoopNatSymmetric(nat.stun[0].port, nat.stun[1].port)){
		nat.symmetricSaid = true;
		snprintf(nat.notice, sizeof(nat.notice), "YOUR ROUTER CHANGES PORTS: A FRIEND MAY NOT GET IN BY CODE.");
		printf("[COOP] invite: the two STUN servers saw two ports: the router maps per destination (symmetric NAT)\n");
	}
	if(ip == nat.codeIp && port == nat.codePort) return;
	printf("[COOP] invite: %s (address from %s)\n", nat.codeSaid ? "the code changed: the public address moved" : "code ready",
		byRouter ? "the router" : "STUN");
	nat.codeIp = ip;
	nat.codePort = port;
	nat.codeSaid = true;
}

static void
TakePunchLines(uint32 now)
{
	uint32 ips[NAT_POLL_LINES];
	uint16 ports[NAT_POLL_LINES];
	pthread_mutex_lock(&natLock);
	int n = shared.lineCount;
	memcpy(ips, shared.lineIp, sizeof(ips));
	memcpy(ports, shared.linePort, sizeof(ports));
	shared.lineCount = 0;
	pthread_mutex_unlock(&natLock);
	for(int i = 0; i < n; i++){
		if(!CoopPublicUnicast(ips[i]) && !nat.punchAny){
			if(!nat.privateSaid) printf("[COOP] invite: a signal line named a private address: not punched\n");
			nat.privateSaid = true;
			continue;
		}
		sockaddr_in to;
		Address(ips[i], ports[i], to);
		PunchTarget *slot = NULL;
		for(int t = 0; t < NAT_PUNCH_TARGETS; t++){
			PunchTarget &p = nat.punch[t];
			if(p.until && SameAddress(p.addr, to)) slot = &p;
		}
		if(!slot){
			if(!nat.punchWindowAt || (int32)(now - nat.punchWindowAt) > NAT_PUNCH_WINDOW_MS){
				nat.punchWindowAt = now;
				nat.punchesInWindow = 0;
			}
			if(nat.punchesInWindow == NAT_PUNCH_TARGETS) continue;
			for(int t = 0; t < NAT_PUNCH_TARGETS && !slot; t++) if(!nat.punch[t].until) slot = &nat.punch[t];
			if(!slot) continue;
			nat.punchesInWindow++;
			printf("[COOP] invite: a guest asked through the signal server: punching towards it\n");
		}
		slot->addr = to;
		slot->until = now + NAT_PUNCH_FOR_MS;
		slot->next = now;
	}
}

static void
PunchFrame(uint32 now)
{
	uint8 packet[COOP_NAT_PACKET];
	CoopNatPacket(COOP_PUNCH_MAGIC, nat.tag, LAN_PUNCH, packet);
	for(int t = 0; t < NAT_PUNCH_TARGETS; t++){
		PunchTarget &p = nat.punch[t];
		if(!p.until) continue;
		if((int32)(now - p.until) >= 0){
			p.until = 0;
			continue;
		}
		if((int32)(now - p.next) < 0) continue;
		SendTo(packet, sizeof(packet), p.addr);
		p.next = now + NAT_PUNCH_EVERY_MS;
	}
}

// the guest: its public address to the signal server once STUN has it, and the LAN search when the host looks to be on this network
static void
GuestSignalFrame(uint32 now)
{
	const StunServer *seen = NULL;
	for(int i = 0; i < nat.stunCount && !seen; i++) if(nat.stun[i].ip) seen = &nat.stun[i];
	bool waited = (int32)(now - nat.startedAt) >= NAT_LAN_WAIT_MS;
	if(!nat.lanStarted && ((seen && seen->ip == nat.codeIp) || (!seen && waited))){
		nat.lanStarted = true;
		nat.lanUntil = now + NAT_LAN_FOR_MS;
		nat.lanNext = now;
		AllowBroadcast();
		printf("[COOP] invite: %s: searching this network\n", seen ? "the host has this player's public address" : "no STUN answer");
	}
	if(nat.posted) return;
	if(!seen){
		if(waited){
			nat.posted = true;
			printf("[COOP] invite: no public address from STUN: nothing for the signal server\n");
		}
		return;
	}
	nat.posted = true;
	if(!nat.signalUrl[0]) return;
	SignalJob *j = new SignalJob;
	pthread_mutex_lock(&natLock);
	j->gen = shared.gen;
	pthread_mutex_unlock(&natLock);
	SignalTopicUrl(j);
	if(!CoopSignalLine(seen->ip, seen->port, j->line, sizeof(j->line))){
		delete j;
		return;
	}
	StartThread(PostRun, j);
}

static void
LanFrame(uint32 now)
{
	if(!nat.lanUntil) return;
	if((int32)(now - nat.lanUntil) >= 0){
		nat.lanUntil = 0;
		return;
	}
	if((int32)(now - nat.lanNext) < 0) return;
	nat.lanNext = now + NAT_LAN_EVERY_MS;
	uint8 search[COOP_NAT_PACKET];
	CoopNatPacket(COOP_LAN_MAGIC, nat.tag, LAN_SEARCH, search);
	// the limited broadcast, each local network's /24 broadcast and this machine itself (two games on one computer)
	uint32 targets[NAT_LOCAL_ADDRS + 2];
	int n = 0;
	targets[n++] = 0xFFFFFFFFu;
	targets[n++] = 0x7F000001u;
	uint32 local[NAT_LOCAL_ADDRS];
	int locals = CoopLocalIPv4(local, NAT_LOCAL_ADDRS);
	for(int i = 0; i < locals; i++) targets[n++] = ntohl(local[i]) | 0xFFu;
	uint16 ports[2] = { nat.codePort, (uint16)COOP_PORT };
	for(int i = 0; i < n; i++)
		for(int p = 0; p < (ports[0] == ports[1] ? 1 : 2); p++){
			sockaddr_in to;
			Address(targets[i], ports[p], to);
			SendTo(search, sizeof(search), to);
		}
}

void
NatFrame(uint32 now, bool hosting, bool joining)
{
	uint8 buf[COOP_SIDE_PACKET];
	sockaddr_in from;
	int n;
	while((n = NextSidePacket(buf, sizeof(buf), from)) >= 0) if(nat.role != NAT_OFF) SidePacket(buf, n, from, hosting, joining);
	if(nat.role == NAT_OFF || !SocketOpen()) return;
	pthread_mutex_lock(&natLock);
	shared.pollWanted = nat.role == NAT_HOST && hosting;
	pthread_mutex_unlock(&natLock);
	TakeResolved();
	if(nat.role == NAT_HOST){
		if(!hosting) return;
		StunFrame(now);
		HostCodeFrame();
		RegisterFrame(now);
		TakePunchLines(now);
		PunchFrame(now);
	}else if(joining){
		StunFrame(now);
		GuestSignalFrame(now);
		LanFrame(now);
	}
}
