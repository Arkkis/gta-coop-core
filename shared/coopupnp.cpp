#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <pthread.h>
#include <time.h>
#include <vector>
#include "coop_os.h"
#include "coop_transport.h"	// TestEnv

#include "coopupnp.h"
#include "coop_nat.h"

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static std::string status;
static bool running, mapped;
static int mappedPort;
static unsigned mapGen;	// under lock: counts the mappings made (Done), so a renewal stops once its own is gone (RenewLease)
static uint32_t externalIp;	// host order, 0 unknown; under lock
static uint16_t externalPort;	// the port outside (PCP and NAT-PMP may give another than the game's); under lock
// how the port was mapped: UPnP's SOAP, else PCP or NAT-PMP to the gateway (a router with UPnP off); pc is the latter's mapping
enum PortVia { VIA_UPNP, VIA_PCP, VIA_PMP };
struct PortCtl {
	int via;
	sockaddr_in gw;
	uint32_t me;	// this machine's address toward the gateway (host order), PCP's client address
	uint8_t nonce[COOP_PCP_NONCE];	// PCP's: the renewal and the removal name the mapping by it
};
static PortCtl pc;	// written by the worker before Done(), read under the lock after (like ep)
struct Endpoint { std::string host, path, svc; int port; };	// the router's control URL and service (Soap)
static Endpoint ep;	// written by the worker before Done(), read under the lock after
static pthread_t thread;
static void StopAtExit(void);

static void
SetStatus(const std::string &s)
{
	pthread_mutex_lock(&lock);
	status = s;
	pthread_mutex_unlock(&lock);
}

// the thread's result for the main thread (running, mapped, mappedPort are read there); the control URL strings are
static void
Done(bool isMapped, int port)
{	// written before this and only read when mapped says so, which this lock orders
	pthread_mutex_lock(&lock);
	mapped = isMapped;
	mappedPort = port;
	if(isMapped) mapGen++;
	running = false;
	pthread_mutex_unlock(&lock);
}

bool
CoopUpnpExternal(uint32_t *ip, uint16_t *port)
{
	pthread_mutex_lock(&lock);
	*ip = mapped ? externalIp : 0;
	if(port) *port = mapped ? externalPort : 0;
	pthread_mutex_unlock(&lock);
	return *ip != 0;
}

const char*
CoopUpnpStatus(void)
{
	static char copy[200];
	pthread_mutex_lock(&lock);
	snprintf(copy, sizeof(copy), "%s", status.c_str());
	pthread_mutex_unlock(&lock);
	return copy;
}

static std::string
Between(const std::string &s, const char *a, const char *b, size_t from = 0)
{
	size_t i = s.find(a, from);
	if(i == std::string::npos) return "";
	i += strlen(a);
	size_t j = s.find(b, i);
	if(j == std::string::npos) return "";
	return s.substr(i, j - i);
}

static bool
ParseUrl(const std::string &url, std::string &host, int &port, std::string &path)
{
	if(url.compare(0, 7, "http://") != 0) return false;
	size_t i = 7, slash = url.find('/', i);
	std::string hp = url.substr(i, slash == std::string::npos ? std::string::npos : slash - i);
	path = slash == std::string::npos ? "/" : url.substr(slash);
	size_t colon = hp.find(':');
	host = hp.substr(0, colon);
	port = colon == std::string::npos ? 80 : atoi(hp.c_str() + colon + 1);
	return !host.empty() && port > 0;
}

// plain HTTP, whole response read until the server closes (we send Connection: close)
static bool
Http(const std::string &host, int port, const std::string &req, std::string &resp)
{
	addrinfo hints, *res;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	char ps[16];
	snprintf(ps, sizeof(ps), "%d", port);
	if(getaddrinfo(host.c_str(), ps, &hints, &res) != 0) return false;
	CoopNetInit();
	int fd = (int)socket(AF_INET, SOCK_STREAM, 0);
	if(fd < 0){
		freeaddrinfo(res);
		return false;
	}
	CoopNonBlock(fd);
	bool ok = false;
	connect(fd, res->ai_addr, res->ai_addrlen);
	freeaddrinfo(res);
	pollfd pf = { fd, POLLOUT, 0 };
	if(poll(&pf, 1, 3000) == 1 && (pf.revents & POLLOUT)){
		int err = 0;
		socklen_t el = sizeof(err);
		getsockopt(fd, SOL_SOCKET, SO_ERROR, (char*)&err, &el);
		if(err == 0){
			size_t sent = 0;
			while(sent < req.size()){
				int n = send(fd, req.data() + sent, (int)(req.size() - sent), MSG_NOSIGNAL);
				// a reset connection polls ready at once: it spun for good
				if(n <= 0){
					pollfd w = { fd, POLLOUT, 0 };
					if(poll(&w, 1, 2000) != 1 || (w.revents & (POLLERR | POLLHUP))) break;
					continue;
				}
				sent += n;
			}
			if(sent == req.size()){
				resp.clear();
				char buf[2048];
				for(;;){
					pollfd r = { fd, POLLIN, 0 };
					if(poll(&r, 1, 3000) != 1) break;
					int n = recv(fd, (char*)buf, sizeof(buf), 0);
					if(n <= 0){
						ok = true;
						break;
					}
					resp.append(buf, n);
					if(resp.size() > 200000) break;
				}
				ok = ok || !resp.empty();
			}
		}
	}
	CoopCloseSock(fd);
	return ok;
}

static std::string
HttpBody(const std::string &resp)
{
	size_t i = resp.find("\r\n\r\n");
	return i == std::string::npos ? resp : resp.substr(i + 4);
}

// ask the router: returns the SOAP response body, "" on a transport error
static std::string
Soap(const Endpoint &e, const char *action, const std::string &args)
{
	std::string body =
		"<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:"
		+ std::string(action) + " xmlns:u=\"" + e.svc + "\">" + args + "</u:" + action + "></s:Body></s:Envelope>\r\n";
	char head[600];
	snprintf(head, sizeof(head),
		"POST %s HTTP/1.1\r\nHost: %s:%d\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"%s#%s\"\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
		e.path.c_str(), e.host.c_str(), e.port, e.svc.c_str(), action, (int)body.size());
	std::string resp;
	if(!Http(e.host, e.port, std::string(head) + body, resp)) return "";
	return resp;
}

static bool
SoapOk(const std::string &resp)
{
	return resp.compare(0, 12, "HTTP/1.1 200") == 0 || resp.compare(0, 12, "HTTP/1.0 200") == 0;
}

// the default gateways: the M-SEARCH also goes to them by unicast, since a firewall (ufw here) drops the multicast replies (they
// come from the router's address, not the group the request went to, so they are no reply to it) while a unicast reply gets through
static void
Gateways(std::vector<std::string> &out)
{
#if defined(_WIN32)
	uint32_t gw[8];
	int n = CoopDefaultGateways(gw, 8);
	for(int i = 0; i < n; i++){
		in_addr a;
		a.s_addr = gw[i];
		out.push_back(inet_ntoa(a));
	}
#elif defined(__APPLE__)
	if(FILE *f = popen("route -n get default 2>/dev/null", "r")){
		char line[256];
		while(fgets(line, sizeof(line), f))
			if(char *g = strstr(line, "gateway:")){
				char ip[64];
				if(sscanf(g + 8, " %63s", ip) == 1) out.push_back(ip);
			}
		pclose(f);
	}
#else
	if(FILE *f = fopen("/proc/net/route", "r")){
		char line[512];
		fgets(line, sizeof(line), f);	// header
		while(fgets(line, sizeof(line), f)){
			char ifn[32];
			unsigned dest, gw, flags;
			if(sscanf(line, "%31s %x %x %x", ifn, &dest, &gw, &flags) == 4 && dest == 0 && (flags & 2)){
				in_addr a;
				a.s_addr = gw;
				out.push_back(inet_ntoa(a));
			}
		}
		fclose(f);
	}
#endif
}

static std::string
Discover(void)
{
	const char *ssdp = TestEnv("COOP_SSDP");	// test only: a fake gateway's address (tools/nettest)
	std::string addr = ssdp ? ssdp : "239.255.255.250:1900";
	size_t c = addr.find(':');
	sockaddr_in to;
	memset(&to, 0, sizeof(to));
	to.sin_family = AF_INET;
	to.sin_port = htons(atoi(addr.c_str() + c + 1));
	inet_pton(AF_INET, addr.substr(0, c).c_str(), &to.sin_addr);
	CoopNetInit();
	int fd = (int)socket(AF_INET, SOCK_DGRAM, 0);
	if(fd < 0) return "";
	const char *msg =
		"M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
	std::vector<std::string> gws;
	if(!ssdp) Gateways(gws);
	std::string loc;
	for(int attempt = 0; attempt < 2 && loc.empty(); attempt++){
		int ifs = 0;
		uint32_t ips[16];
		// multicast out of every interface: with two routes (cable + wifi) the kernel picks one
		int nips = ssdp ? 0 : CoopLocalIPv4(ips, 16);
		for(int k = 0; k < nips; k++){
			in_addr a;
			a.s_addr = ips[k];
			if(setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, (const char*)&a, sizeof(a)) == 0){
				sendto(fd, msg, strlen(msg), 0, (sockaddr*)&to, sizeof(to));
				ifs++;
			}
		}
		if(ifs == 0) sendto(fd, msg, strlen(msg), 0, (sockaddr*)&to, sizeof(to));
		for(size_t g = 0; g < gws.size(); g++){
			sockaddr_in u = to;
			u.sin_port = htons(1900);
			if(inet_pton(AF_INET, gws[g].c_str(), &u.sin_addr) == 1) sendto(fd, msg, strlen(msg), 0, (sockaddr*)&u, sizeof(u));
		}
		if(attempt == 0){
			printf("[COOP] upnp: M-SEARCH on %d interface(s) and to %d gateway(s)", ifs, (int)gws.size());
			for(size_t g = 0; g < gws.size(); g++) printf(" %s", gws[g].c_str());
			printf("\n");
		}
		pollfd pf = { fd, POLLIN, 0 };
		while(poll(&pf, 1, 2500) == 1){
			char buf[1500];
			int n = recv(fd, (char*)buf, sizeof(buf) - 1, 0);
			if(n <= 0) break;
			buf[n] = 0;
			std::string r(buf);
			for(size_t i = 0; i < r.size(); i++) r[i] = r[i] >= 'A' && r[i] <= 'Z' ? r[i] + 32 : r[i];	// header names are case-insensitive
			size_t p = r.find("location:");
			if(p == std::string::npos) continue;
			size_t e = r.find("\r\n", p);
			// take the original-case value
			std::string orig(buf);
			std::string v = orig.substr(p + 9, e - p - 9);
			while(!v.empty() && v[0] == ' ') v.erase(0, 1);
			loc = v;
			printf("[COOP] upnp: router description at %s\n", loc.c_str());
			break;
		}
	}
	CoopCloseSock(fd);
	return loc;
}

static std::string
LocalAddressToward(const std::string &host)
{
	addrinfo hints, *res;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_DGRAM;
	if(getaddrinfo(host.c_str(), "9", &hints, &res) != 0) return "";
	CoopNetInit();
	int fd = (int)socket(AF_INET, SOCK_DGRAM, 0);
	std::string out;
	if(fd >= 0 && connect(fd, res->ai_addr, res->ai_addrlen) == 0){
		sockaddr_in me;
		socklen_t l = sizeof(me);
		char buf[64];
		if(getsockname(fd, (sockaddr*)&me, &l) == 0 && inet_ntop(AF_INET, &me.sin_addr, buf, sizeof(buf))) out = buf;
	}
	if(fd >= 0) CoopCloseSock(fd);
	freeaddrinfo(res);
	return out;
}

static bool
PrivateAddress(const std::string &ip)
{
	int a = 0, b = 0;
	if(sscanf(ip.c_str(), "%d.%d", &a, &b) != 2) return false;
	return a == 10 || (a == 192 && b == 168) || (a == 172 && b >= 16 && b <= 31) || (a == 100 && b >= 64 && b <= 127) || a == 127;
}

// worker: the router found by SSDP and its port-mapping service's control URL put in ep. False when not (the status says why; Run asks
// PCP and NAT-PMP next)
static bool
FindRouter(int port)
{
	char tmp[200];
	SetStatus("SEARCHING FOR ROUTER...");
	std::string loc = Discover();
	std::string host, path;
	int hport;
	if(loc.empty() || !ParseUrl(loc, host, hport, path)){
		snprintf(tmp, sizeof(tmp), "NO UPNP ROUTER FOUND. FORWARD UDP %d BY HAND.", port);
		SetStatus(tmp);
		return false;
	}
	std::string resp;
	if(!Http(host, hport, "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\n\r\n", resp)){
		SetStatus("ROUTER DID NOT ANSWER.");
		return false;
	}
	std::string desc = HttpBody(resp);
	static const char *types[] = { "urn:schemas-upnp-org:service:WANIPConnection:1",
		"urn:schemas-upnp-org:service:WANIPConnection:2", "urn:schemas-upnp-org:service:WANPPPConnection:1" };
	size_t at = std::string::npos;
	for(int i = 0; i < 3 && at == std::string::npos; i++){
		at = desc.find(types[i]);
		if(at != std::string::npos) ep.svc = types[i];
	}
	std::string ctl = at == std::string::npos ? "" : Between(desc, "<controlURL>", "</controlURL>", at);
	if(ctl.empty()){
		SetStatus("ROUTER HAS NO PORT MAPPING SERVICE.");
		return false;
	}
	std::string base = Between(desc, "<URLBase>", "</URLBase>");
	ep.host = host;
	ep.port = hport;
	if(ctl.compare(0, 7, "http://") == 0){
		std::string h2, p2;
		int pt2;
		if(ParseUrl(ctl, h2, pt2, p2)){
			ep.host = h2;
			ep.port = pt2;
			ep.path = p2;
		}
	}else if(!base.empty() && ParseUrl(base, ep.host, ep.port, ep.path)){
		ep.path = (ctl[0] == '/') ? ctl : "/" + ctl;
	}else
		ep.path = (ctl[0] == '/') ? ctl : "/" + ctl;
	return true;
}

// worker: the port mapped (a router that takes only permanent leases gets one); mine is set to the endpoint that did it. False when the
// router refused (the status says so; Run asks PCP and NAT-PMP next)
static bool
MapPort(int port, Endpoint &mine, int &lease)
{
	char tmp[200];
	std::string me = LocalAddressToward(ep.host);
	char args[700];
	lease = 7200;
	for(int attempt = 0; attempt < 2; attempt++){
		snprintf(args, sizeof(args),
			"<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>UDP</NewProtocol><NewInternalPort>%d</NewInternalPort><NewInternalClient>%s</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>GTA3 co-op</NewPortMappingDescription><NewLeaseDuration>%d</NewLeaseDuration>",
			port, port, me.c_str(), lease);
		std::string r = Soap(ep, "AddPortMapping", args);
		// ep is the next start's once Done says so: a link drop and a new F11 rewrote it while this read it
		if(SoapOk(r)){
			mine = ep;
			pthread_mutex_lock(&lock);
			pc.via = VIA_UPNP;
			externalPort = (uint16_t)port;
			pthread_mutex_unlock(&lock);
			Done(true, port);
			return true;
		}
		// router only takes permanent leases
		if(r.find("725") != std::string::npos && lease != 0){
			lease = 0;
			continue;
		}
		snprintf(tmp, sizeof(tmp), "ROUTER REFUSED THE PORT (UPNP OFF?). FORWARD UDP %d BY HAND.", port);
		SetStatus(tmp);
		return false;
	}
	return true;
}

// worker: the router's outside address asked and said on the status line (or why a friend still cannot reach it)
static void
SayExternalAddress(int port, const Endpoint &mine)
{
	char tmp[200];
	std::string r = Soap(mine, "GetExternalIPAddress", "");
	std::string ip = Between(r, "<NewExternalIPAddress>", "</NewExternalIPAddress>");
	in_addr a;
	if(!ip.empty() && inet_pton(AF_INET, ip.c_str(), &a) == 1){
		pthread_mutex_lock(&lock);
		externalIp = ntohl(a.s_addr);
		pthread_mutex_unlock(&lock);
	}
	if(ip.empty()){
		snprintf(tmp, sizeof(tmp), "PORT OPEN, BUT THE ROUTER WOULD NOT SAY ITS ADDRESS.");
	}else if(PrivateAddress(ip)){
		snprintf(tmp, sizeof(tmp), "ROUTER (%s) IS BEHIND ANOTHER NAT: FORWARD THERE TOO.", ip.c_str());
	}else{
		snprintf(tmp, sizeof(tmp), "ONLINE: FRIEND JOINS %s PORT %d", ip.c_str(), port);
	}
	SetStatus(tmp);
	printf("[COOP] upnp: mapped UDP %d via %s:%d%s, %s\n", port, mine.host.c_str(), mine.port, mine.path.c_str(), tmp);
}

// worker: a 2 h lease is asked again every hour while this mapping stands (a guest that dropped after 2 h of play could not get back in);
// it ends when the mapping is removed or a newer one made
static pthread_cond_t renewCond = PTHREAD_COND_INITIALIZER;	// never signalled: a timed wait that holds no lock
static void
RenewLease(int port, const Endpoint &mine, int lease)
{
	pthread_mutex_lock(&lock);
	unsigned gen = mapGen;
	pthread_mutex_unlock(&lock);
	std::string me = LocalAddressToward(mine.host);
	char args[700];
	snprintf(args, sizeof(args),
		"<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>UDP</NewProtocol><NewInternalPort>%d</NewInternalPort><NewInternalClient>%s</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>GTA3 co-op</NewPortMappingDescription><NewLeaseDuration>%d</NewLeaseDuration>",
		port, port, me.c_str(), lease);
	for(time_t asked = time(NULL);;){
		timespec until;
		clock_gettime(CLOCK_REALTIME, &until);
		until.tv_sec += 30;
		pthread_mutex_lock(&lock);
		pthread_cond_timedwait(&renewCond, &lock, &until);
		bool mine2 = mapped && mapGen == gen;
		pthread_mutex_unlock(&lock);
		if(!mine2) return;
		if(time(NULL) - asked < lease / 2) continue;
		asked = time(NULL);
		bool ok = SoapOk(Soap(mine, "AddPortMapping", args));
		printf("[COOP] upnp: lease of UDP %d %s\n", port, ok ? "renewed" : "not renewed: the router refused (the port closes when it ends)");
		// the hosting stopped while the renewal was on its way: the stop's removal may have gone first, and this put the port back open
		// for a whole lease. Taken out again here
		pthread_mutex_lock(&lock);
		bool gone = !mapped || mappedPort != port;	// (a newer mapping of the same port is left alone: it is the new hosting's)
		pthread_mutex_unlock(&lock);
		if(ok && gone){
			char del[200];
			snprintf(del, sizeof(del), "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>UDP</NewProtocol>", port);
			Soap(mine, "DeletePortMapping", del);
			printf("[COOP] upnp: hosting stopped during the renewal: mapping for UDP %d removed again\n", port);
			return;
		}
	}
}

// ---- PCP and NAT-PMP (coop_nat.cpp writes and reads the packets): a router with UPnP off may still map the port by these

// worker: one request to the gateway and its first answer, the request sent again after 250, 500 and 1000 ms without one (RFC 6886's
// schedule, cut to 1.75 s). The answer's length; 0: none, or the gateway refused the port (no PCP or NAT-PMP there at all)
static int
PortAsk(const sockaddr_in &gw, const uint8_t *req, int len, uint8_t *ans, int size)
{
	CoopNetInit();
	int fd = (int)socket(AF_INET, SOCK_DGRAM, 0);
	if(fd < 0) return 0;
	int got = 0;
	// connected: only the gateway's answers come in, and an ICMP "port unreachable" ends it at once
	if(connect(fd, (const sockaddr*)&gw, sizeof(gw)) == 0)
		for(int wait = 250; wait <= 1000 && !got; wait *= 2){
			if(send(fd, (const char*)req, len, 0) != len) break;
			pollfd pf = { fd, POLLIN, 0 };
			if(poll(&pf, 1, wait) != 1) continue;
			int n = recv(fd, (char*)ans, size, 0);
			if(n <= 0) break;
			got = n;
		}
	CoopCloseSock(fd);
	return got;
}

// worker: the gateway PCP and NAT-PMP are asked at (COOP_PCPGW a.b.c.d:port: a test's stand-in); false with none
static bool
PortGateway(sockaddr_in &gw)
{
	memset(&gw, 0, sizeof(gw));
	gw.sin_family = AF_INET;
	gw.sin_port = htons(COOP_PCP_PORT);
	if(const char *t = TestEnv("COOP_PCPGW")){
		std::string a = t;
		size_t c = a.find(':');
		if(c != std::string::npos) gw.sin_port = htons((uint16_t)atoi(a.c_str() + c + 1));
		return inet_pton(AF_INET, a.substr(0, c).c_str(), &gw.sin_addr) == 1;
	}
	std::vector<std::string> gws;
	Gateways(gws);
	return !gws.empty() && inet_pton(AF_INET, gws[0].c_str(), &gw.sin_addr) == 1;
}

// worker: one PCP MAP (lifetime 0 removes) and its answer; false with none
static bool
PcpMap(const PortCtl &c, int port, uint32_t lifetime, CoopPortAnswer &a)
{
	uint8_t req[COOP_PCP_MAP_LEN], ans[1100];
	CoopPcpMapRequest(req, c.me, (uint16_t)port, lifetime, c.nonce);
	int n = PortAsk(c.gw, req, sizeof(req), ans, sizeof(ans));
	return n > 0 && CoopPcpMapParse(ans, n, c.nonce, (uint16_t)port, &a);
}

// worker: one NAT-PMP map of the UDP port (lifetime 0 removes) and its answer; false with none
static bool
PmpMap(const PortCtl &c, int port, uint32_t lifetime, CoopPortAnswer &a)
{
	uint8_t req[COOP_PMP_MAP_LEN], ans[64];
	CoopPmpMapRequest(req, (uint16_t)port, lifetime);
	int n = PortAsk(c.gw, req, sizeof(req), ans, sizeof(ans));
	return n > 0 && CoopPmpMapParse(ans, n, (uint16_t)port, &a);
}

// worker, after UPnP found no router or was refused: the port mapped by PCP, else NAT-PMP; c and the answer are the mapping (a.ip the
// router's outside address, 0 when it named none). Each step logged once
static bool
PortMap(int port, PortCtl &c, CoopPortAnswer &a)
{
	char gwText[32];
	if(!PortGateway(c.gw)){
		printf("[COOP] pcp: no default gateway to ask\n");
		return false;
	}
	inet_ntop(AF_INET, &c.gw.sin_addr, gwText, sizeof(gwText));
	in_addr me;
	std::string meText = LocalAddressToward(gwText);
	c.me = inet_pton(AF_INET, meText.c_str(), &me) == 1 ? ntohl(me.s_addr) : 0;
	if(!CoopRandom(c.nonce, sizeof(c.nonce)))
		for(int i = 0; i < COOP_PCP_NONCE; i++) c.nonce[i] = (uint8_t)(rand() ^ (time(NULL) >> (i % 4 * 8)));
	c.via = VIA_PCP;
	bool answered = PcpMap(c, port, 7200, a);
	if(answered && a.result == 0){
		printf("[COOP] pcp: %s mapped UDP %d to outside port %u for %u s\n", gwText, port, a.port, a.lifetime);
		return true;
	}
	if(answered && a.result != COOP_PCP_OLD){
		printf("[COOP] pcp: %s refused UDP %d (result %d)\n", gwText, port, a.result);
		return false;
	}
	printf("[COOP] pcp: %s %s: asking by NAT-PMP\n", gwText, answered ? "speaks NAT-PMP only" : "did not answer");
	c.via = VIA_PMP;
	if(!PmpMap(c, port, 7200, a)){
		printf("[COOP] nat-pmp: %s did not answer\n", gwText);
		return false;
	}
	if(a.result != 0){
		printf("[COOP] nat-pmp: %s refused UDP %d (result %d)\n", gwText, port, a.result);
		return false;
	}
	uint8_t req[COOP_PMP_ADDR_LEN], ans[64];
	CoopPmpAddressRequest(req);
	int n = PortAsk(c.gw, req, sizeof(req), ans, sizeof(ans));
	CoopPortAnswer addr;
	if(n > 0 && CoopPmpAddressParse(ans, n, &addr) && addr.result == 0) a.ip = addr.ip;
	printf("[COOP] nat-pmp: %s mapped UDP %d to outside port %u for %u s\n", gwText, port, a.port, a.lifetime);
	return true;
}

// worker: a PCP or NAT-PMP mapping told and said on the status line, as SayExternalAddress does UPnP's
static void
SayPortMapped(int port, const PortCtl &c, const CoopPortAnswer &a)
{
	char tmp[200], ip[32];
	in_addr x;
	x.s_addr = htonl(a.ip);
	inet_ntop(AF_INET, &x, ip, sizeof(ip));
	const char *by = c.via == VIA_PCP ? "PCP" : "NAT-PMP";
	pthread_mutex_lock(&lock);
	pc = c;
	externalIp = a.ip;
	externalPort = a.port;
	pthread_mutex_unlock(&lock);
	Done(true, port);
	if(!a.ip) snprintf(tmp, sizeof(tmp), "PORT OPEN (%s), BUT THE ROUTER WOULD NOT SAY ITS ADDRESS.", by);
	else if(PrivateAddress(ip)) snprintf(tmp, sizeof(tmp), "ROUTER (%s) IS BEHIND ANOTHER NAT: FORWARD THERE TOO.", ip);
	else snprintf(tmp, sizeof(tmp), "ONLINE (%s): FRIEND JOINS %s PORT %u", by, ip, a.port);
	SetStatus(tmp);
	printf("[COOP] %s: %s\n", c.via == VIA_PCP ? "pcp" : "nat-pmp", tmp);
}

// worker: a PCP or NAT-PMP mapping asked again at half its lifetime while it stands, as RenewLease does UPnP's
static void
RenewPort(int port, const PortCtl &c, uint32_t lifetime)
{
	pthread_mutex_lock(&lock);
	unsigned gen = mapGen;
	pthread_mutex_unlock(&lock);
	const char *by = c.via == VIA_PCP ? "pcp" : "nat-pmp";
	for(time_t asked = time(NULL);;){
		timespec until;
		clock_gettime(CLOCK_REALTIME, &until);
		until.tv_sec += 30;
		pthread_mutex_lock(&lock);
		pthread_cond_timedwait(&renewCond, &lock, &until);
		bool still = mapped && mapGen == gen;
		pthread_mutex_unlock(&lock);
		if(!still) return;
		if(time(NULL) - asked < (time_t)lifetime / 2) continue;
		asked = time(NULL);
		CoopPortAnswer a;
		bool ok = (c.via == VIA_PCP ? PcpMap(c, port, 7200, a) : PmpMap(c, port, 7200, a)) && a.result == 0;
		if(ok && a.lifetime) lifetime = a.lifetime;
		printf("[COOP] %s: lease of UDP %d %s\n", by, port, ok ? "renewed" : "not renewed: the router refused or did not answer");
		pthread_mutex_lock(&lock);
		bool gone = !mapped || mappedPort != port;
		pthread_mutex_unlock(&lock);
		if(ok && gone){	// the hosting stopped while the renewal was on its way (RenewLease)
			if(c.via == VIA_PCP) PcpMap(c, port, 0, a);
			else PmpMap(c, port, 0, a);
			printf("[COOP] %s: hosting stopped during the renewal: mapping for UDP %d removed again\n", by, port);
			return;
		}
	}
}

static void*
Run(void *arg)
{
	int port = (int)(intptr_t)arg;
	Endpoint mine;
	int lease;
	if(FindRouter(port) && MapPort(port, mine, lease)){
		SayExternalAddress(port, mine);
		if(lease) RenewLease(port, mine, lease);
		return NULL;
	}
	// UPnP found no router or was refused: its status stands again if these fail too (shown meanwhile, the HUD told the player to forward
	// the port by hand while PCP was still asked)
	std::string upnpSaid = CoopUpnpStatus();
	SetStatus("NO UPNP: ASKING THE ROUTER BY PCP...");
	PortCtl c;
	CoopPortAnswer a;
	if(!PortMap(port, c, a)){
		SetStatus(upnpSaid);
		Done(false, 0);
		return NULL;
	}
	SayPortMapped(port, c, a);
	if(a.lifetime) RenewPort(port, c, a.lifetime);
	return NULL;
}

void
CoopUpnpStart(int port)
{
	pthread_mutex_lock(&lock);
	bool busy = running;
	if(!busy) running = true;
	pthread_mutex_unlock(&lock);
	if(busy) return;
	CoopUpnpStopSync();	// a mapping of an earlier session goes first (the worker is not running: nothing writes ep meanwhile)
	pthread_create(&thread, NULL, Run, (void*)(intptr_t)port);
	pthread_detach(thread);
	static bool hooked;
	if(!hooked){
		hooked = true;
		atexit(StopAtExit);
	}
}

// what the stop needs, copied under the lock: a new Run may write ep while a stop thread still talks to the router
struct StopJob {
	Endpoint ep;
	PortCtl pc;
	int port;
};

static void *
StopRun(void *arg)
{
	StopJob *j = (StopJob*)arg;
	CoopPortAnswer a;
	if(j->pc.via == VIA_PCP){
		bool ok = PcpMap(j->pc, j->port, 0, a) && a.result == 0;
		printf("[COOP] pcp: mapping for UDP %d %s\n", j->port, ok ? "removed" : "not removed: no answer (its lease ends it)");
	}else if(j->pc.via == VIA_PMP){
		bool ok = PmpMap(j->pc, j->port, 0, a) && a.result == 0;
		printf("[COOP] nat-pmp: mapping for UDP %d %s\n", j->port, ok ? "removed" : "not removed: no answer (its lease ends it)");
	}else{
		char args[200];
		snprintf(args, sizeof(args), "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>UDP</NewProtocol>",
			j->port);
		Soap(j->ep, "DeletePortMapping", args);
		printf("[COOP] upnp: mapping for UDP %d removed\n", j->port);
	}
	delete j;
	return NULL;
}

static StopJob *
TakeMapping(void)	// nil: nothing mapped
{
	pthread_mutex_lock(&lock);
	StopJob *j = mapped ? new StopJob{ ep, pc, mappedPort } : NULL;
	mapped = false;
	externalIp = 0;
	externalPort = 0;
	pthread_mutex_unlock(&lock);
	if(j) SetStatus("");
	return j;
}

void
CoopUpnpStop(void)	// link loss: the SOAP round trip (three 3 s polls at worst) ran on the main thread and froze the game meanwhile
{
	StopJob *j = TakeMapping();
	if(!j) return;
	pthread_t th;
	if(pthread_create(&th, NULL, StopRun, j) == 0) pthread_detach(th);
	else StopRun(j);
}

void
CoopUpnpStopSync(void)	// at exit, and before a new mapping: waits for the router
{
	StopJob *j = TakeMapping();
	if(j) StopRun(j);
}

static pthread_cond_t exitStopCond = PTHREAD_COND_INITIALIZER;
static bool exitStopDone;	// under lock

static void *
ExitStopRun(void *arg)
{
	StopRun(arg);
	pthread_mutex_lock(&lock);
	exitStopDone = true;
	pthread_cond_signal(&exitStopCond);
	pthread_mutex_unlock(&lock);
	return NULL;
}

// atexit: the router gets 1.5 s to remove the mapping (a router that did not answer held the exit for up to 8 s: connect, send and read
// waits)
static void
StopAtExit(void)
{
	StopJob *j = TakeMapping();
	if(!j) return;
	int port = j->port;
	pthread_mutex_lock(&lock);
	exitStopDone = false;
	pthread_mutex_unlock(&lock);
	pthread_t th;
	if(pthread_create(&th, NULL, ExitStopRun, j) != 0){
		StopRun(j);
		return;
	}
	pthread_detach(th);
	timespec until;
	clock_gettime(CLOCK_REALTIME, &until);
	until.tv_nsec += 500000000;
	until.tv_sec += 1 + until.tv_nsec / 1000000000;
	until.tv_nsec %= 1000000000;
	pthread_mutex_lock(&lock);
	while(!exitStopDone && pthread_cond_timedwait(&exitStopCond, &lock, &until) == 0);
	bool done = exitStopDone;
	pthread_mutex_unlock(&lock);
	if(!done)
		printf("[COOP] upnp: the router did not answer the removal of UDP %d within 1.5 s: exiting without it (its lease ends it)\n", port);
}
