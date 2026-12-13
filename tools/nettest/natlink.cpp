// tools/nettest: joining by invite code on the game socket (shared/coop_natlink.cpp) against tools/fake-stun.py and the local crashd's
// /v1/signal (server/crashd.py), all on 127.0.0.1: the host's code from STUN, its punch towards a posted guest, its answer to a LAN search,
// the symmetric router's notice; the short code from the code server (/v1/invite), its lookup and its end, the long code without it; the
// guest's post of its public address and its LAN search finding the host.
#include "nettest.h"
#include "../../shared/coop_natlink.h"
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>

static void
Nap(int ms)
{
	timespec t = { ms / 1000, (ms % 1000) * 1000000L };
	nanosleep(&t, NULL);
}

static pid_t
Spawn(const char *const argv[])
{
	pid_t pid = fork();
	if(pid == 0){
		int null = open("/dev/null", O_WRONLY);
		dup2(null, 1);
		dup2(null, 2);
		execvp(argv[0], (char *const *)argv);
		_exit(127);
	}
	return pid;
}

static void
Stop(pid_t pid)
{
	kill(pid, SIGTERM);
	waitpid(pid, NULL, 0);
}

// one frame of the game: the link's packets read (the side ones set aside), then NatFrame
static void
Pump(bool hosting, bool joining)
{
	uint8 buf[COOP_MAX_DATAGRAM];
	sockaddr_in from;
	while(NextPacket(buf, sizeof(buf), from) >= 0){}
	NatFrame(NowMs(), hosting, joining);
	Nap(10);
}

static int
RawSocket(uint16 *port)
{
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	sockaddr_in a = {};
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(0x7F000001u);
	if(bind(s, (sockaddr*)&a, sizeof(a)) != 0) return -1;
	socklen_t len = sizeof(a);
	getsockname(s, (sockaddr*)&a, &len);
	fcntl(s, F_SETFL, O_NONBLOCK);
	*port = ntohs(a.sin_port);
	return s;
}

static int
RawReceive(int s, uint8 *buf, int cap, sockaddr_in *from)
{
	socklen_t len = sizeof(*from);
	return (int)recvfrom(s, buf, cap, 0, (sockaddr*)from, &len);
}

static void
RawSend(int s, const uint8 *buf, int n, uint16 port)
{
	sockaddr_in to = {};
	to.sin_family = AF_INET;
	to.sin_addr.s_addr = htonl(0x7F000001u);
	to.sin_port = htons(port);
	sendto(s, buf, n, 0, (sockaddr*)&to, sizeof(to));
}

struct NatServers {
	int base;
	pid_t stun, stunSymmetric, crashd;
	char dir[64];
	char signalUrl[96];
};

static bool
StartServers(NatServers &s)
{
	s.base = 30004 + getpid() % 15000 * 2;
	snprintf(s.dir, sizeof(s.dir), "/tmp/nettest-crashd-XXXXXX");
	if(!mkdtemp(s.dir)) return false;
	char stunPort[8], symPort[8], crashPort[8];
	snprintf(stunPort, sizeof(stunPort), "%d", s.base);
	snprintf(symPort, sizeof(symPort), "%d", s.base + 2);
	snprintf(crashPort, sizeof(crashPort), "%d", s.base + 4);
	const char *stun[] = { "python3", "-I", "tools/fake-stun.py", stunPort, "--map", "203.0.113.7", NULL };
	const char *sym[] = { "python3", "-I", "tools/fake-stun.py", symPort, "--map", "203.0.113.8", "--symmetric", NULL };
	const char *crashd[] = { "python3", "-I", "server/crashd.py", "serve", "--port", crashPort, "--dir", s.dir, NULL };
	s.stun = Spawn(stun);
	s.stunSymmetric = Spawn(sym);
	s.crashd = Spawn(crashd);
	snprintf(s.signalUrl, sizeof(s.signalUrl), "http://127.0.0.1:%d/v1/signal", s.base + 4);
	Nap(600);	// the servers' sockets bound
	return true;
}

static void
StopServers(NatServers &s)
{
	Stop(s.stun);
	Stop(s.stunSymmetric);
	Stop(s.crashd);
	char cmd[96];
	snprintf(cmd, sizeof(cmd), "rm -rf %s", s.dir);
	if(system(cmd)){}
}

static bool
HostSide(NatServers &s, int gamePort)
{
	char stunAt[48];
	snprintf(stunAt, sizeof(stunAt), "127.0.0.1:%d,127.0.0.1:%d", s.base, s.base + 1);
	setenv("COOP_STUN", stunAt, 1);
	CHECK(OpenSocket(true), "the host's socket did not open on port %d", gamePort);
	NatHostStart(NowMs());
	char shown[32] = "";
	for(int i = 0; i < 300 && !NatInviteText(shown, sizeof(shown)); i++) Pump(true, false);
	CHECK(shown[0], "no invite code within 3 s of STUN");
	// the code server gave a short code; a lookup of it answers the long one
	char plain[COOP_SHORT_CHARS + 1];
	CHECK(strlen(shown) == COOP_SHORT_LEN && CoopShortRead(shown, plain, sizeof(plain)), "the host shows no short code: %s", shown);
	CoopInvite decoded = {};
	int found = 2;
	NatLookupStart(plain);
	for(int i = 0; i < 300 && found == 2; i++){
		Nap(10);
		found = NatLookupPoll(&decoded);
	}
	CHECK(found == 1, "the short code's lookup answered %d", found);
	CHECK(decoded.ip == 0xCB007107u && decoded.port == gamePort, "the code names %08x:%u, not 203.0.113.7:%d", decoded.ip, decoded.port, gamePort);
	CHECK(decoded.secret == 0xABCDEF012345ull, "the code's secret %llx is not COOP_INVITESECRET's", (unsigned long long)decoded.secret);
	char key[16];
	CoopInviteKey(decoded.secret, key, sizeof(key));
	CHECK(strcmp(NatInviteKey(), key) == 0, "the host's key [%s] is not the code's [%s]", NatInviteKey(), key);
	char notice[96];
	CHECK(!NatTakeNotice(notice, sizeof(notice)), "a notice from a router that keeps its port: %s", notice);

	// a guest posts its address on the code's topic: the host's poll takes it and punches
	uint16 guestPort;
	int guestSocket = RawSocket(&guestPort);
	char topic[40], url[160], line[COOP_SIGNAL_LINE], answer[64];
	CoopInviteTopic(key, topic, sizeof(topic));
	snprintf(url, sizeof(url), "%s/%s", s.signalUrl, topic);
	snprintf(line, sizeof(line), "punch 127.0.0.1:%u", guestPort);
	int status = 0;
	CHECK(CoopHttpRequest("POST", url, line, 3000, &status, answer, sizeof(answer)) && status == 200, "the post was refused (status %d)", status);
	uint64 tag = CoopInviteTag(key);
	uint8 buf[64];
	sockaddr_in from;
	int kind = -1;
	for(int i = 0; i < 300 && kind < 0; i++){
		Pump(true, false);
		int n = RawReceive(guestSocket, buf, sizeof(buf), &from);
		if(n > 0) kind = CoopNatPacketKind(buf, n, COOP_PUNCH_MAGIC, tag);
	}
	CHECK(kind == LAN_PUNCH, "no punch reached the posted address in 3 s");
	CHECK(ntohs(from.sin_port) == gamePort, "the punch came from port %u, not the game socket's", ntohs(from.sin_port));

	// a LAN search with the code's tag is answered, one with another tag is not
	uint8 search[COOP_NAT_PACKET];
	CoopNatPacket(COOP_LAN_MAGIC, tag ^ 1, LAN_SEARCH, search);
	RawSend(guestSocket, search, sizeof(search), gamePort);
	CoopNatPacket(COOP_LAN_MAGIC, tag, LAN_SEARCH, search);
	RawSend(guestSocket, search, sizeof(search), gamePort);
	int answers = 0;
	for(int i = 0; i < 60; i++){
		Pump(true, false);
		int n;
		while((n = RawReceive(guestSocket, buf, sizeof(buf), &from)) > 0) if(CoopNatPacketKind(buf, n, COOP_LAN_MAGIC, tag) == LAN_HERE) answers++;
	}
	close(guestSocket);
	CHECK(answers == 1, "%d LAN answers, not one (the wrong tag answered, or the right one not)", answers);
	NatStop();
	// hosting stopped: the short code is gone from the server
	found = 2;
	for(int round = 0; round < 20 && found != 0; round++){
		NatLookupStart(plain);
		for(int i = 0; i < 300 && (found = NatLookupPoll(&decoded)) == 2; i++) Nap(10);
		if(found) Nap(50);
	}
	CHECK(found == 0, "the short code outlived the hosting (lookup %d)", found);

	// a router that maps each destination to its own port: the host is told; a code server that does not answer: the long code is shown
	snprintf(stunAt, sizeof(stunAt), "127.0.0.1:%d,127.0.0.1:%d", s.base + 2, s.base + 3);
	setenv("COOP_STUN", stunAt, 1);
	char deadUrl[64];
	snprintf(deadUrl, sizeof(deadUrl), "http://127.0.0.1:%d/v1/signal", s.base + 5);
	setenv("COOP_SIGNALURL", deadUrl, 1);
	NatHostStart(NowMs());
	bool told = false;
	for(int i = 0; i < 300 && !told; i++){
		Pump(true, false);
		told = NatTakeNotice(notice, sizeof(notice));
	}
	CHECK(told && strstr(notice, "CHANGES PORTS"), "no notice for a symmetric router");
	shown[0] = 0;
	for(int i = 0; i < 300 && !NatInviteText(shown, sizeof(shown)); i++) Pump(true, false);
	CHECK(strlen(shown) == COOP_INVITE_LEN && CoopInviteDecode(shown, &decoded), "no long code without the code server: [%s]", shown);
	setenv("COOP_SIGNALURL", s.signalUrl, 1);
	NatStop();
	CloseSocket();
	return true;
}

static bool
GuestSide(NatServers &s)
{
	char stunAt[48];
	snprintf(stunAt, sizeof(stunAt), "127.0.0.1:%d,127.0.0.1:%d", s.base, s.base + 1);
	setenv("COOP_STUN", stunAt, 1);
	// the host's code names the same public address STUN gives this player: the guest searches its own network too
	uint16 hostPort;
	int fakeHost = RawSocket(&hostPort);
	CoopInvite code = { 0xCB007107u, hostPort, 0x123456789ABCull };
	char target[32];
	snprintf(target, sizeof(target), "127.0.0.2:%u", hostPort);	// the code's address does not reach this machine: only the search does
	CHECK(ResolvePeer(target) == 1, "the peer did not resolve");
	CHECK(Join(NowMs()), "the guest's socket did not open");
	NatJoinStart(code, NowMs());
	char key[16];
	CoopInviteKey(code.secret, key, sizeof(key));
	uint64 tag = CoopInviteTag(key);
	uint8 buf[64];
	sockaddr_in from;
	bool searched = false;
	for(int i = 0; i < 300 && !searched; i++){
		Pump(false, true);
		int n = RawReceive(fakeHost, buf, sizeof(buf), &from);
		if(n > 0 && CoopNatPacketKind(buf, n, COOP_LAN_MAGIC, tag) == LAN_SEARCH){
			searched = true;
			uint8 here[COOP_NAT_PACKET];
			CoopNatPacket(COOP_LAN_MAGIC, tag, LAN_HERE, here);
			RawSend(fakeHost, here, sizeof(here), ntohs(from.sin_port));
		}
	}
	CHECK(searched, "no LAN search reached the host's port in 3 s");
	for(int i = 0; i < 30; i++) Pump(false, true);
	char want[32];
	snprintf(want, sizeof(want), "127.0.0.1");
	CHECK(strcmp(PeerAddr(), want) == 0, "the guest did not take the host's LAN answer: peer %s", PeerAddr());
	close(fakeHost);

	// its public address is on the code's topic
	char topic[40], url[160], answer[512];
	CoopInviteTopic(key, topic, sizeof(topic));
	snprintf(url, sizeof(url), "%s/%s?after=0", s.signalUrl, topic);
	int status = 0;
	CHECK(CoopHttpRequest("GET", url, NULL, 30000, &status, answer, sizeof(answer)) && status == 200, "the poll failed (status %d)", status);
	CHECK(strstr(answer, "punch 203.0.113.7:"), "the guest's public address is not on the topic: [%s]", answer);
	NatStop();
	CloseSocket();
	return true;
}

static bool
TestNatLink(void)
{
	NatServers s;
	CHECK(StartServers(s), "no temp folder for the crash server");
	char port[8];
	snprintf(port, sizeof(port), "%d", s.base + 6);
	setenv("COOP_PORT", port, 1);
	setenv("COOP_SIGNALURL", s.signalUrl, 1);
	setenv("COOP_INVITESECRET", "abcdef012345", 1);
	setenv("COOP_PUNCHANY", "1", 1);
	bool ok = COOP_PORT == s.base + 6;
	if(!ok) printf("    FAIL: COOP_PORT was read (%d) before this test set it\n", COOP_PORT);	// style-ok: log-prefix, a test result line
	ok = ok && HostSide(s, s.base + 6) && GuestSide(s);
	StopServers(s);
	unsetenv("COOP_STUN");
	unsetenv("COOP_SIGNALURL");
	unsetenv("COOP_PUNCHANY");
	if(!ok && !failures) failures++;
	return ok;
}

const NetTest natlinkTests[] = {
	{ "invite code on the socket: STUN, short code, signal post and punch, LAN search, symmetric notice (fake-stun.py, crashd)", TestNatLink },
};
const int natlinkTestCount = sizeof(natlinkTests) / sizeof(natlinkTests[0]);
