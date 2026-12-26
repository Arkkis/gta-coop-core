// tools/nettest: joining across the internet (shared/coop_nat.cpp): STUN messages, the invite code, the signal line, address checks.
#include <stdlib.h>
#include <string.h>
#include "../../shared/coop_nat.h"
#include "nettest.h"

static const uint8_t txid[COOP_STUN_TXID] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };

// a binding success answer as a server writes it: the given attributes after the head
static int
StunAnswer(uint8_t *out, const uint8_t *id, const uint8_t *attrs, int attrLen)
{
	out[0] = 0x01;
	out[1] = 0x01;
	out[2] = (uint8_t)(attrLen >> 8);
	out[3] = (uint8_t)attrLen;
	out[4] = 0x21;
	out[5] = 0x12;
	out[6] = 0xA4;
	out[7] = 0x42;
	memcpy(out + 8, id, COOP_STUN_TXID);
	memmove(out + COOP_STUN_HEAD, attrs, attrLen);	// attrs may lie inside out
	return COOP_STUN_HEAD + attrLen;
}

static bool
TestStun(void)
{
	uint8_t req[COOP_STUN_HEAD];
	CoopStunRequest(req, txid);
	CHECK(req[0] == 0 && req[1] == 1 && req[2] == 0 && req[3] == 0 && CoopStunLooksLike(req, sizeof(req)), "binding request head");
	// 198.51.100.7:40000 as XOR-MAPPED-ADDRESS: port ^ 0x2112, address ^ the cookie
	uint8_t xorAttr[] = { 0x00, 0x20, 0x00, 0x08, 0x00, 0x01, (40000 ^ 0x2112) >> 8, (40000 ^ 0x2112) & 255, 198 ^ 0x21, 51 ^ 0x12, 100 ^ 0xA4,
		7 ^ 0x42 };
	uint8_t msg[128];
	int n = StunAnswer(msg, txid, xorAttr, sizeof(xorAttr));
	uint32_t ip = 0;
	uint16_t port = 0;
	CHECK(CoopStunParse(msg, n, txid, &ip, &port) && ip == 0xC6336407u && port == 40000, "xor mapped: %08x:%u", ip, port);
	// an unknown attribute with padding first, then the old MAPPED-ADDRESS only
	uint8_t plain[] = { 0x80, 0x22, 0x00, 0x03, 'a', 'b', 'c', 0, 0x00, 0x01, 0x00, 0x08, 0x00, 0x01, 0x1F, 0x90, 203, 0, 113, 9 };
	n = StunAnswer(msg, txid, plain, sizeof(plain));
	CHECK(CoopStunParse(msg, n, txid, &ip, &port) && ip == 0xCB007109u && port == 8080, "plain mapped after padding: %08x:%u", ip, port);
	uint8_t other[COOP_STUN_TXID] = { 9 };
	n = StunAnswer(msg, other, xorAttr, sizeof(xorAttr));
	CHECK(!CoopStunParse(msg, n, txid, &ip, &port), "another transaction taken");
	n = StunAnswer(msg, txid, xorAttr, sizeof(xorAttr));
	for(int cut = 0; cut < n; cut++) CHECK(!CoopStunParse(msg, cut, txid, &ip, &port), "truncated at %d taken", cut);
	msg[1] = 0x11;	// an error answer
	CHECK(!CoopStunParse(msg, n, txid, &ip, &port), "error answer taken");
	uint8_t v6[] = { 0x00, 0x20, 0x00, 0x14, 0x00, 0x02, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
	n = StunAnswer(msg, txid, v6, sizeof(v6));
	CHECK(!CoopStunParse(msg, n, txid, &ip, &port), "IPv6 answer taken");
	uint8_t longAttr[] = { 0x00, 0x20, 0x00, 0x40, 0, 1, 0, 0 };
	n = StunAnswer(msg, txid, longAttr, sizeof(longAttr));
	CHECK(!CoopStunParse(msg, n, txid, &ip, &port), "attribute longer than the message taken");
	srand(7);
	for(int round = 0; round < 20000; round++){
		int len = rand() % (int)sizeof(msg);
		for(int i = 0; i < len; i++) msg[i] = (uint8_t)rand();
		if(round & 1) StunAnswer(msg, txid, msg + 64, len > 64 ? 0 : len / 4 * 4);
		CoopStunParse(msg, len, txid, &ip, &port);	// must not read past len (run under -fsanitize to see)
	}
	CHECK(!CoopStunLooksLike((const uint8_t *)"COOP and a game packet....", 26), "a game packet looks like STUN");
	return true;
}

static bool
TestInviteCode(void)
{
	CoopInvite in = { 0xC6336407u, 27015, 0xA1B2C3D4E5F6ull }, out = {};
	char text[COOP_INVITE_LEN + 1];
	CHECK(CoopInviteEncode(in, text, sizeof(text)) && strlen(text) == COOP_INVITE_LEN, "encode: %s", text);
	CHECK(text[5] == '-' && text[11] == '-' && text[17] == '-', "groups: %s", text);
	CHECK(CoopInviteDecode(text, &out) && out.ip == in.ip && out.port == in.port && out.secret == in.secret, "round trip %s", text);
	char loose[64];
	snprintf(loose, sizeof(loose), " %s ", text);
	for(char *c = loose; *c; c++){
		if(*c >= 'A' && *c <= 'Z') *c = (char)(*c - 'A' + 'a');
		if(*c == '0') *c = 'o';
		if(*c == '1') *c = 'l';
	}
	CHECK(CoopInviteDecode(loose, &out) && out.secret == in.secret, "lower case, O and L read: %s", loose);
	srand(3);
	for(int i = 0; i < 2000; i++){
		CoopInvite r = { (uint32_t)rand() * 2654435761u | 1, (uint16_t)(rand() % 65535 + 1),
			((uint64_t)rand() << 31 ^ (uint64_t)rand()) & COOP_INVITE_SECRET_MASK };
		CHECK(CoopInviteEncode(r, text, sizeof(text)) && CoopInviteDecode(text, &out) && out.ip == r.ip && out.port == r.port
			&& out.secret == r.secret, "round trip %08x:%u", r.ip, r.port);
	}
	CHECK(CoopInviteEncode(in, text, sizeof(text)), "encode");
	static const char *junk[] = { "", "ABCDE", "12345-12345-12345-1234", "12345-12345-12345-123456", "UUUUU-UUUUU-UUUUU-UUUUU",
		"192.168.1.10", "abcde_abcde-abcde-abcde" };
	for(const char *j : junk) CHECK(!CoopInviteDecode(j, &out), "\"%s\" taken", j);
	char found[COOP_INVITE_LEN + 1], line[128];
	snprintf(line, sizeof(line), "join me: %s (port 27015)\r\n", text);
	CHECK(CoopInviteFind(line, found, sizeof(found)) && !strcmp(found, text), "code in a chat line: %s", found);
	CHECK(CoopInviteFind(text, found, sizeof(found)) && !strcmp(found, text), "bare code: %s", found);
	snprintf(line, sizeof(line), "UUUUU-UUUUU-UUUUU-UUUUU then %s", text);
	CHECK(CoopInviteFind(line, found, sizeof(found)) && !strcmp(found, text), "after a code-shaped word: %s", found);
	CHECK(!CoopInviteFind("192.168.1.10:27015", found, sizeof(found)) && !found[0], "an address taken as a code");
	CoopInvite zero = in;
	zero.port = 0;
	CHECK(!CoopInviteEncode(zero, text, sizeof(text)), "port 0 encoded");
	zero = in;
	zero.secret = 1ull << 48;
	CHECK(!CoopInviteEncode(zero, text, sizeof(text)), "secret over 48 bits encoded");
	CHECK(!CoopInviteDecode("00000-00000-00000-00000", &out), "version 0 taken");
	char key[13], topic[33];
	CoopInviteKey(in.secret, key, sizeof(key));
	CHECK(!strcmp(key, "a1b2c3d4e5f6"), "key %s", key);
	CoopInviteTopic(key, topic, sizeof(topic));
	CHECK(strlen(topic) == 32 && strspn(topic, "0123456789abcdef") == 32, "topic %s", topic);
	char otherTopic[33];
	CoopInviteTopic("a1b2c3d4e5f7", otherTopic, sizeof(otherTopic));
	CHECK(strcmp(topic, otherTopic) && CoopInviteTag(key) != CoopInviteTag("a1b2c3d4e5f7") && CoopInviteTag(key), "topic and tag per key");
	return true;
}

static bool
TestSignalLine(void)
{
	char line[COOP_SIGNAL_LINE];
	uint32_t ip = 0;
	uint16_t port = 0;
	CHECK(CoopSignalLine(0xC6336407u, 51234, line, sizeof(line)) && !strcmp(line, "punch 198.51.100.7:51234"), "line %s", line);
	CHECK(CoopSignalParse(line, &ip, &port) && ip == 0xC6336407u && port == 51234, "parse %08x:%u", ip, port);
	static const char *bad[] = { "punch 1.2.3.4", "punch 1.2.3.4:", "punch 1.2.3.4:0", "punch 1.2.3.4:65536", "punch 1.2.3:5", "punch 0.0.0.0:5",
		"punch 1.2.3.256:5", "punch 1.2.3.4:5x", "hello 1.2.3.4:5", "punch 1111.2.3.4:5", "punch 1.2.3.4.5:6", "" };
	for(const char *b : bad) CHECK(!CoopSignalParse(b, &ip, &port), "\"%s\" taken", b);
	return true;
}

static bool
TestShortCode(void)
{
	char plain[16], shown[16], found[32], line[96];
	CHECK(CoopShortRead("K7QM-4XPA", plain, sizeof(plain)) && !strcmp(plain, "K7QM4XPA"), "dashed: %s", plain);
	CHECK(CoopShortRead("k7qm 4xpa", plain, sizeof(plain)) && !strcmp(plain, "K7QM4XPA"), "lower case, space: %s", plain);
	CHECK(CoopShortRead("o1il-0000", plain, sizeof(plain)) && !strcmp(plain, "01110000"), "O, I and L read: %s", plain);
	const char *junk[] = { "K7QM-4XP", "K7QM-4XPAB", "K7QU-4XPA", "10.0.0.1", "", "host:27015" };
	for(const char *j : junk) CHECK(!CoopShortRead(j, plain, sizeof(plain)), "\"%s\" taken", j);
	CHECK(!CoopShortRead("K7QM4XPA", plain, 8), "a buffer without room for the end taken");
	CoopShortShow("K7QM4XPA", shown, sizeof(shown));
	CHECK(!strcmp(shown, "K7QM-4XPA"), "shown as %s", shown);
	CHECK(CoopInviteFind("join me: K7QM-4XPA now", found, sizeof(found)) && !strcmp(found, "K7QM-4XPA"), "short code in a chat line: %s", found);
	CHECK(!CoopInviteFind("see you tomorrow", found, sizeof(found)), "a word taken as a short code: %s", found);
	CoopInvite in = { 0xC6336407u, 27015, 0xA1B2C3D4E5F6ull }, out = {};
	char longCode[32];
	CHECK(CoopInviteEncode(in, longCode, sizeof(longCode)), "encode");
	snprintf(line, sizeof(line), "K7QM-4XPA then %s", longCode);
	CHECK(CoopInviteFind(line, found, sizeof(found)) && !strcmp(found, longCode), "the long code first: %s", found);
	snprintf(line, sizeof(line), "code K7QM-4XPA, ab-cdef-ghij");
	CoopInviteStar(line);
	CHECK(!strcmp(line, "code ****-****, ab-cdef-ghij"), "starred: %s", line);
	char owner[40], other[40];
	CoopInviteOwner("a1b2c3d4e5f6", owner, sizeof(owner));
	CoopInviteOwner("a1b2c3d4e5f7", other, sizeof(other));
	CHECK(strlen(owner) == 32 && strcmp(owner, other) && strspn(owner, "0123456789abcdef") == 32, "owner %s", owner);
	char url[96];
	CHECK(CoopInviteServerUrl("https://crash.arkkis.com/v1/signal", url, sizeof(url)) && !strcmp(url, "https://crash.arkkis.com/v1/invite"),
		"server url %s", url);
	CHECK(!CoopInviteServerUrl("https://example.com/hook", url, sizeof(url)), "another address taken");
	CHECK(CoopShortAnswer("ok K7QM4XPA\n", plain, sizeof(plain)) && !strcmp(plain, "K7QM4XPA"), "register answer");
	CHECK(!CoopShortAnswer("too many, try later", plain, sizeof(plain)) && !CoopShortAnswer("ok", plain, sizeof(plain)), "a refusal taken");
	snprintf(line, sizeof(line), "code %s\n", longCode);
	CHECK(CoopLookupAnswer(line, &out) && out.ip == in.ip && out.port == in.port && out.secret == in.secret, "lookup answer");
	CHECK(!CoopLookupAnswer("unknown code", &out) && !CoopLookupAnswer("code 00000-00000-00000-00000", &out), "a bad lookup answer taken");
	return true;
}

static bool
TestInviteStar(void)
{
	char line[] = "joining AB3DE-FGH1J-KM4NP-QRS5T now, 1A2B3-C4D5E-F6G7H-J8K9M";
	CoopInviteStar(line);
	CHECK(strcmp(line, "joining *****-*****-*****-***** now, *****-*****-*****-*****") == 0, "not starred: %s", line);
	char other[] = "x AB3DE-FGH1J-KM4NP-QRS5TX 10.0.0.1:27015 AB3DE-FGH1J-KM4NP";
	CoopInviteStar(other);
	CHECK(strcmp(other, "x AB3DE-FGH1J-KM4NP-QRS5TX 10.0.0.1:27015 AB3DE-FGH1J-KM4NP") == 0, "not a code, starred: %s", other);
	return true;
}

static bool
TestAddresses(void)
{
	uint32_t ip;
	static const char *closed[] = { "10.1.2.3", "172.16.0.1", "172.31.255.255", "192.168.1.10", "127.0.0.1", "169.254.3.4", "100.64.0.1",
		"100.127.255.255", "224.0.0.1", "255.255.255.255", "0.0.0.0", "198.51.100.7", "240.0.0.1" };
	for(const char *c : closed) CHECK(CoopParseIPv4(c, &ip) && !CoopPublicUnicast(ip), "%s public", c);
	static const char *open[] = { "8.8.8.8", "172.32.0.1", "100.128.0.1", "93.184.216.34", "1.1.1.1" };
	for(const char *o : open) CHECK(CoopParseIPv4(o, &ip) && CoopPublicUnicast(ip), "%s not public", o);
	CHECK(CoopNatSymmetric(40000, 40002) && !CoopNatSymmetric(40000, 40000) && !CoopNatSymmetric(0, 40000), "symmetric");
	uint16_t port;
	CHECK(CoopInviteAddress(0x08080808u, true, 27015, 0x08080808u, 51000, &ip, &port) && port == 27015, "UPnP agrees: the game port");
	CHECK(CoopInviteAddress(0x0A000001u, true, 27015, 0x08080808u, 51000, &ip, &port) && ip == 0x08080808u && port == 51000,
		"UPnP behind another NAT: what STUN saw");
	CHECK(CoopInviteAddress(0x08080808u, false, 27015, 0x08080808u, 51000, &ip, &port) && port == 51000, "no mapping: STUN's port");
	CHECK(!CoopInviteAddress(0x08080808u, true, 27015, 0, 0, &ip, &port), "no STUN answer: no code");
	return true;
}

static bool
TestPortMapping(void)
{
	const uint8_t nonce[COOP_PCP_NONCE] = { 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 11, 12 };
	uint8_t req[COOP_PCP_MAP_LEN];
	CoopPcpMapRequest(req, 0xC0A80105u, 27015, 7200, nonce);
	CHECK(req[0] == 2 && req[1] == 1 && req[4] == 0 && req[5] == 0 && req[6] == 0x1C && req[7] == 0x20, "PCP head: version, MAP, lifetime");
	CHECK(req[18] == 0xFF && req[19] == 0xFF && req[20] == 192 && req[21] == 168 && req[22] == 1 && req[23] == 5 && req[17] == 0,
		"PCP client address ::ffff:192.168.1.5");
	CHECK(memcmp(req + 24, nonce, COOP_PCP_NONCE) == 0 && req[36] == 17 && req[40] == 0x69 && req[41] == 0x87 && req[42] == 0x69
		&& req[43] == 0x87, "PCP MAP: nonce, UDP, internal and suggested port 27015");
	CHECK(req[54] == 0xFF && req[55] == 0xFF && req[56] == 0 && req[59] == 0, "PCP MAP: any external address (::ffff:0.0.0.0)");
	// the router's success answer: the answer bit, result 0, 3600 s, port 40123 at 203.0.113.7
	uint8_t ans[COOP_PCP_MAP_LEN];
	memcpy(ans, req, sizeof(ans));
	ans[1] = 0x81;
	ans[3] = 0;
	static const uint8_t life[] = { 0, 0, 0x0E, 0x10 }, outside[] = { 40123 >> 8, 40123 & 255 }, ip[] = { 203, 0, 113, 7 };
	memcpy(ans + 4, life, 4);
	memcpy(ans + 42, outside, 2);
	memcpy(ans + 56, ip, 4);
	CoopPortAnswer a;
	CHECK(CoopPcpMapParse(ans, sizeof(ans), nonce, 27015, &a) && a.result == 0 && a.lifetime == 3600 && a.port == 40123
		&& a.ip == 0xCB007107u, "PCP answer: result %d, %u s, port %u, ip %08x", a.result, a.lifetime, a.port, a.ip);
	uint8_t other[COOP_PCP_NONCE] = { 0 };
	CHECK(!CoopPcpMapParse(ans, sizeof(ans), other, 27015, &a), "PCP answer to another nonce taken");
	CHECK(!CoopPcpMapParse(ans, sizeof(ans), nonce, 27016, &a), "PCP answer for another port taken");
	CHECK(!CoopPcpMapParse(ans, 40, nonce, 27015, &a), "a cut PCP answer taken");
	CHECK(!CoopPcpMapParse(req, sizeof(req), nonce, 27015, &a), "our own request taken as the answer");
	ans[3] = 2;	// NOT_AUTHORIZED
	CHECK(CoopPcpMapParse(ans, sizeof(ans), nonce, 27015, &a) && a.result == 2, "PCP refusal: result %d", a.result);
	const uint8_t oldRouter[8] = { 0, 0x81, 0, 1, 0, 0, 0, 5 };	// NAT-PMP's "unsupported version" to a PCP request
	CHECK(CoopPcpMapParse(oldRouter, sizeof(oldRouter), nonce, 27015, &a) && a.result == COOP_PCP_OLD, "NAT-PMP-only router not seen");
	const uint8_t unsupp[24] = { 2, 0x81, 0, 1 };	// PCP's own UNSUPP_VERSION, cut short
	CHECK(CoopPcpMapParse(unsupp, sizeof(unsupp), nonce, 27015, &a) && a.result == COOP_PCP_OLD, "PCP UNSUPP_VERSION not seen");
	// NAT-PMP
	uint8_t pm[COOP_PMP_MAP_LEN];
	CoopPmpMapRequest(pm, 27015, 7200);
	const uint8_t pmWant[COOP_PMP_MAP_LEN] = { 0, 1, 0, 0, 0x69, 0x87, 0x69, 0x87, 0, 0, 0x1C, 0x20 };
	CHECK(memcmp(pm, pmWant, sizeof(pm)) == 0, "NAT-PMP UDP map request");
	CoopPmpMapRequest(pm, 27015, 0);
	CHECK(pm[6] == 0 && pm[7] == 0 && pm[8] == 0 && pm[11] == 0, "NAT-PMP removal: external port and lifetime 0");
	uint8_t ar[COOP_PMP_ADDR_LEN];
	CoopPmpAddressRequest(ar);
	CHECK(ar[0] == 0 && ar[1] == 0, "NAT-PMP address request");
	const uint8_t pmAns[16] = { 0, 129, 0, 0, 0, 0, 1, 0, 0x69, 0x87, 0x9C, 0xBB, 0, 0, 0x0E, 0x10 };
	CHECK(CoopPmpMapParse(pmAns, sizeof(pmAns), 27015, &a) && a.result == 0 && a.port == 40123 && a.lifetime == 3600,
		"NAT-PMP map answer: result %d, port %u, %u s", a.result, a.port, a.lifetime);
	CHECK(!CoopPmpMapParse(pmAns, sizeof(pmAns), 27016, &a), "NAT-PMP answer for another port taken");
	CHECK(!CoopPmpMapParse(pmAns, 12, 27015, &a), "a cut NAT-PMP answer taken");
	const uint8_t pmNo[8] = { 0, 129, 0, 2, 0, 0, 1, 0 };
	CHECK(CoopPmpMapParse(pmNo, sizeof(pmNo), 27015, &a) && a.result == 2, "NAT-PMP refusal: result %d", a.result);
	const uint8_t addrAns[12] = { 0, 128, 0, 0, 0, 0, 1, 0, 198, 51, 100, 9 };
	CHECK(CoopPmpAddressParse(addrAns, sizeof(addrAns), &a) && a.result == 0 && a.ip == 0xC6336409u, "NAT-PMP address: %08x", a.ip);
	CHECK(!CoopPmpAddressParse(pmAns, sizeof(pmAns), &a), "a map answer taken as the address");
	return true;
}

const NetTest natTests[] = {
	{ "nat: PCP and NAT-PMP map requests and answers (success, refusal, other nonce or port, cut, a NAT-PMP-only router)",
		TestPortMapping },
	{ "nat: STUN request and answers (good, other txid, truncated, error, IPv6, random)", TestStun },
	{ "nat: invite code round trip, loose typing, junk, key, topic and tag", TestInviteCode },
	{ "nat: the signal line", TestSignalLine },
	{ "nat: a code in a log line starred", TestInviteStar },
	{ "nat: short code reading, showing, finding and starring; owner, server address and answers", TestShortCode },
	{ "nat: public addresses, symmetric NAT, the code's address", TestAddresses },
};
const int natTestCount = sizeof(natTests) / sizeof(natTests[0]);
