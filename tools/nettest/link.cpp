// tools/nettest: the link's clock and silence check (shared/coop_transport.cpp) and the UPnP mapping (shared/coopupnp.cpp) against
// tools/fake-igd.py on 127.0.0.1 (the scenario host_online's checks: mapped, the external address, the mapping removed), and PCP and
// NAT-PMP against a fake gateway in this file.
#include "nettest.h"
#include "../../shared/coop_transport.h"
#include "../../shared/coopupnp.h"
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include <pthread.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static long long
Mono(void)
{
	timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (long long)t.tv_sec*1000 + t.tv_nsec/1000000;
}


static void
Sleep(int ms)
{
	timespec t = { ms / 1000, (ms % 1000) * 1000000L };
	nanosleep(&t, NULL);
}

static bool
TestNowWrap(void)
{
	// COOP_NOWOFFSET (as the suite's run past 2^31), set before the first NowMs (it reads it once; no test before this one calls it):
	// the clock starts 300 ms short of its 32-bit wrap. NowMs is the monotonic clock less its value rounded down to 2^30 ms, plus the offset.
	char v[16]; snprintf(v, sizeof(v), "%u", (uint32)(0u - (uint32)(Mono() & ((1LL << 30) - 1)) - 300u)); setenv("COOP_NOWOFFSET", v, 1);
	uint32 first = NowMs(), prev = first;
	CHECK((int32)(0u - first) > 0 && (int32)(0u - first) < 2000, "COOP_NOWOFFSET: the clock starts at %u, not just short of the wrap", first);
	bool wrapped = false;
	for(int i = 0; i < 700; i++){
		uint32 t = NowMs();
		CHECK(t != 0, "NowMs returned 0 (\"never\")");
		CHECK((int32)(t - prev) >= 0, "the clock went back from %u to %u by (int32)(a - b)", prev, t);
		if(t < prev) wrapped = true;
		prev = t;
		Sleep(1);
	}
	CHECK(wrapped, "the clock never crossed its wrap (%u to %u)", first, prev);
	CHECK((int32)(prev - first) > 600 && (int32)(prev - first) < 5000, "across the wrap (int32)(a - b) measured %d ms", (int32)(prev - first));
	uint32 since = first;	// the sentinels: 0 is never, a time across the wrap is recent
	CHECK(since && (int32)(prev - since) < 5000, "\"recently\" across the wrap");
	uint32 zero = 0;
	CHECK(!zero || (int32)(prev - zero) > 5000, "\"long ago\" for a 0 sentinel");
	return true;
}

static bool
TestPeerSilent(void)
{
	uint32 now = NowMs();
	lastRecv = 0;
	CHECK(PeerSilent(now), "nothing ever received (0) did not read as silent");
	lastRecv = now - 4999;
	CHECK(!PeerSilent(now), "4999 ms silent read as a timeout");
	lastRecv = now - COOP_TIMEOUT_MS;
	CHECK(!PeerSilent(now), "exactly the timeout read as one");
	lastRecv = now - COOP_TIMEOUT_MS - 1;
	CHECK(PeerSilent(now), "past the timeout not silent");
	uint32 wrap = 0xFFFFFF00u;	// the last packet just before the clock's wrap, now just after it
	lastRecv = wrap;
	CHECK(!PeerSilent(wrap + 0x200u), "a packet 512 ms ago, across the wrap, read as a timeout");
	CHECK(PeerSilent(wrap + 6000u), "6 s across the wrap not silent");
	lastRecv = now + 100;	// a packet stamped by the net thread just after the frame read its time
	CHECK(!PeerSilent(now), "a packet from just after now read as a timeout");
	lastRecv = 0;
	return true;
}

static bool
TestUpnp(void)
{
	int ssdp = 30000 + getpid() % 15000 * 2, http = ssdp + 1;
	char log[] = "/tmp/nettest-igd-XXXXXX";
	int fd = mkstemp(log);
	CHECK(fd >= 0, "no temp file for the fake router's lines");
	pid_t igd = fork();
	if(igd == 0){
		dup2(fd, 1); dup2(fd, 2);
		char a[8], b[8]; snprintf(a, sizeof(a), "%d", ssdp); snprintf(b, sizeof(b), "%d", http);
		execlp("python3", "python3", "-I", "tools/fake-igd.py", a, b, (char*)NULL);
		_exit(127);
	}
	close(fd);
	std::string out;
	auto lines = [&]{ FILE *f = fopen(log, "r"); out.clear(); if(f){ char buf[4096]; size_t n; while((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n); fclose(f); } return out; };
	auto stop = [&]{ kill(igd, SIGTERM); waitpid(igd, NULL, 0); unlink(log); };
	Sleep(400);	// the router's sockets bound
	char ssdpAt[32]; snprintf(ssdpAt, sizeof(ssdpAt), "127.0.0.1:%d", ssdp);
	setenv("COOP_SSDP", ssdpAt, 1);
	const int port = 27999;	// only a number in the mapping: nothing binds it
	CoopUpnpStart(port);
	std::string st;
	for(int i = 0; i < 100; i++){ st = CoopUpnpStatus(); if(st.find("ONLINE") != std::string::npos || st.find("ROUTER") != std::string::npos || st.find("PORT OPEN") != std::string::npos) break; Sleep(100); }
	if(st != "ONLINE: FRIEND JOINS 203.0.113.5 PORT 27999"){ lines(); stop(); CHECK(false, "the status is [%s], not the external address (router said: %s)", st.c_str(), out.c_str()); }
	CoopUpnpStopSync();
	Sleep(100);
	lines();
	stop();
	unsetenv("COOP_SSDP");
	CHECK(out.find("ssdp search") != std::string::npos && out.find("get /desc.xml") != std::string::npos, "no search or description asked: %s", out.c_str());
	CHECK(out.find("soap AddPortMapping UDP 27999 -> ") != std::string::npos, "no mapping asked: %s", out.c_str());
	CHECK(out.find("soap GetExternalIPAddress") != std::string::npos, "the external address not asked: %s", out.c_str());
	CHECK(out.find("soap DeletePortMapping UDP 27999 removed") != std::string::npos, "the mapping not removed: %s", out.c_str());
	CHECK(CoopUpnpStatus()[0] == 0, "the status after the stop: [%s]", CoopUpnpStatus());
	return true;
}

// a gateway on 127.0.0.1 that speaks NAT-PMP only (pcp false) or PCP: what it was asked, as lines
struct FakeGw {
	int fd;
	bool pcp, quit;
	std::string said;
};
static void *
FakeGwRun(void *arg)
{
	FakeGw *g = (FakeGw*)arg;
	while(!g->quit){
		pollfd pf = { g->fd, POLLIN, 0 };
		if(poll(&pf, 1, 50) != 1) continue;
		uint8_t b[1100], r[64];
		sockaddr_in from;
		socklen_t fl = sizeof(from);
		int n = recvfrom(g->fd, b, sizeof(b), 0, (sockaddr*)&from, &fl);
		if(n < 2) continue;
		char line[96];
		int rl = 0;
		memset(r, 0, sizeof(r));
		if(b[0] == 2 && n >= 60){
			unsigned life = (unsigned)b[4] << 24 | b[5] << 16 | b[6] << 8 | b[7], port = b[40] << 8 | b[41];
			snprintf(line, sizeof(line), "pcp map %u life %u\n", port, life);
			if(!g->pcp){	// NAT-PMP's "unsupported version"
				r[1] = 0x81;
				r[3] = 1;
				rl = 8;
			}else{
				memcpy(r, b, 60);
				r[1] = 0x81;
				r[3] = 0;
				static const uint8_t outside[] = { 40123 >> 8, 40123 & 255 }, ip[] = { 203, 0, 113, 7 };
				memcpy(r + 42, outside, 2);
				memcpy(r + 56, ip, 4);
				rl = 60;
			}
		}else if(b[0] == 0 && b[1] == 1 && n >= 12){
			unsigned port = b[4] << 8 | b[5], life = (unsigned)b[8] << 24 | b[9] << 16 | b[10] << 8 | b[11];
			snprintf(line, sizeof(line), "pmp map %u life %u\n", port, life);
			r[1] = 129;
			static const uint8_t outside[] = { 40124 >> 8, 40124 & 255 };
			memcpy(r + 8, b + 4, 2);
			if(life) memcpy(r + 10, outside, 2);
			memcpy(r + 12, b + 8, 4);
			rl = 16;
		}else if(b[0] == 0 && b[1] == 0){
			snprintf(line, sizeof(line), "pmp address\n");
			r[1] = 128;
			static const uint8_t ip[] = { 198, 51, 100, 9 };
			memcpy(r + 8, ip, 4);
			rl = 12;
		}else continue;
		g->said += line;
		sendto(g->fd, r, rl, 0, (sockaddr*)&from, fl);
	}
	return NULL;
}

// no UPnP router answers: the port is mapped by PCP, or by NAT-PMP after a PCP request a NAT-PMP-only router turned down, then removed
static bool
PortMapAgainst(bool pcp, const char *want, const char *asked)
{
	FakeGw g = { (int)socket(AF_INET, SOCK_DGRAM, 0), pcp, false, "" };
	sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(0x7F000001u);
	socklen_t al = sizeof(a);
	CHECK(g.fd >= 0 && bind(g.fd, (sockaddr*)&a, sizeof(a)) == 0 && getsockname(g.fd, (sockaddr*)&a, &al) == 0, "no fake gateway");
	pthread_t th;
	pthread_create(&th, NULL, FakeGwRun, &g);
	char gwAt[32], ssdpAt[32];
	snprintf(gwAt, sizeof(gwAt), "127.0.0.1:%d", ntohs(a.sin_port));
	snprintf(ssdpAt, sizeof(ssdpAt), "127.0.0.1:%d", ntohs(a.sin_port) ^ 1);	// nobody there: no UPnP router
	setenv("COOP_SSDP", ssdpAt, 1);
	setenv("COOP_PCPGW", gwAt, 1);
	CoopUpnpStart(27999);
	std::string st;
	for(int i = 0; i < 150; i++){
		st = CoopUpnpStatus();
		if(st.find("ONLINE") != std::string::npos || st.find("FORWARD") != std::string::npos || st.find("PORT OPEN") != std::string::npos)
			break;
		Sleep(100);
	}
	uint32_t ip = 0;
	uint16_t port = 0;
	bool ext = CoopUpnpExternal(&ip, &port);
	CoopUpnpStopSync();
	g.quit = true;
	pthread_join(th, NULL);
	close(g.fd);
	unsetenv("COOP_SSDP");
	unsetenv("COOP_PCPGW");
	CHECK(st == want, "the status is [%s], not [%s] (gateway was asked: %s)", st.c_str(), want, g.said.c_str());
	CHECK(ext && (ip == 0xCB007107u || ip == 0xC6336409u) && (port == 40123 || port == 40124), "external %08x:%u", ip, port);
	CHECK(g.said == asked, "the gateway was asked:\n%s", g.said.c_str());
	CHECK(CoopUpnpStatus()[0] == 0, "the status after the stop: [%s]", CoopUpnpStatus());
	return true;
}

static bool
TestPortMapPcp(void)
{
	return PortMapAgainst(true, "ONLINE (PCP): FRIEND JOINS 203.0.113.7 PORT 40123", "pcp map 27999 life 7200\npcp map 27999 life 0\n");
}

static bool
TestPortMapPmp(void)
{
	return PortMapAgainst(false, "ONLINE (NAT-PMP): FRIEND JOINS 198.51.100.9 PORT 40124",
		"pcp map 27999 life 7200\npmp map 27999 life 7200\npmp address\npmp map 27999 life 0\n");
}

const NetTest linkTests[] = {
	{ "NowMs: never 0, (int32)(a - b) right across the 32-bit wrap (COOP_NOWOFFSET)", TestNowWrap },
	{ "PeerSilent: the 5 s timeout, a 0 \"never\", across the wrap", TestPeerSilent },
	{ "host_online: UPnP map, external address, remove against tools/fake-igd.py", TestUpnp },
	{ "no UPnP router: the port mapped by PCP and removed (a fake gateway)", TestPortMapPcp },
	{ "no UPnP router, PCP turned down: NAT-PMP maps, the address asked, removed (a fake gateway)", TestPortMapPmp },
};
const int linkTestCount = sizeof(linkTests) / sizeof(linkTests[0]);
