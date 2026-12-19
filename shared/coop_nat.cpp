// coop_nat.cpp -- STUN messages, the invite code, the signal line and address checks (coop_nat.h).
#include "coop_nat.h"
#include "coop_update.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <string>

#define STUN_BINDING_REQUEST 0x0001
#define STUN_BINDING_SUCCESS 0x0101
#define STUN_ATTR_MAPPED 0x0001
#define STUN_ATTR_XOR_MAPPED 0x0020
#define STUN_FAMILY_IPV4 0x01

static uint16_t
Get16(const uint8_t *p)
{
	return (uint16_t)(p[0] << 8 | p[1]);
}

static uint32_t
Get32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void
Put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

static void
Put32(uint8_t *p, uint32_t v)
{
	Put16(p, (uint16_t)(v >> 16));
	Put16(p + 2, (uint16_t)v);
}

void
CoopStunRequest(uint8_t out[COOP_STUN_HEAD], const uint8_t txid[COOP_STUN_TXID])
{
	Put16(out, STUN_BINDING_REQUEST);
	Put16(out + 2, 0);
	Put32(out + 4, COOP_STUN_COOKIE);
	memcpy(out + 8, txid, COOP_STUN_TXID);
}

bool
CoopStunLooksLike(const uint8_t *buf, int len)
{
	// the two top bits of every STUN message are 0, its length a multiple of 4
	return len >= COOP_STUN_HEAD && (buf[0] & 0xC0) == 0 && Get32(buf + 4) == COOP_STUN_COOKIE && Get16(buf + 2) % 4 == 0;
}

bool
CoopStunParse(const uint8_t *buf, int len, const uint8_t txid[COOP_STUN_TXID], uint32_t *ip, uint16_t *port)
{
	if(!CoopStunLooksLike(buf, len) || Get16(buf) != STUN_BINDING_SUCCESS) return false;
	if(memcmp(buf + 8, txid, COOP_STUN_TXID)) return false;
	int bodyLen = Get16(buf + 2);
	if(COOP_STUN_HEAD + bodyLen > len) return false;
	const uint8_t *p = buf + COOP_STUN_HEAD, *end = p + bodyLen;
	bool haveXor = false, havePlain = false;
	uint32_t xorIp = 0, plainIp = 0;
	uint16_t xorPort = 0, plainPort = 0;
	while(end - p >= 4){
		int type = Get16(p), attrLen = Get16(p + 2);
		const uint8_t *value = p + 4;
		if(attrLen > end - value) return false;
		if((type == STUN_ATTR_XOR_MAPPED || type == STUN_ATTR_MAPPED) && attrLen >= 8 && value[1] == STUN_FAMILY_IPV4){
			uint16_t attrPort = Get16(value + 2);
			uint32_t attrIp = Get32(value + 4);
			if(type == STUN_ATTR_XOR_MAPPED){
				xorPort = (uint16_t)(attrPort ^ (COOP_STUN_COOKIE >> 16));
				xorIp = attrIp ^ COOP_STUN_COOKIE;
				haveXor = true;
			}else{
				plainPort = attrPort;
				plainIp = attrIp;
				havePlain = true;
			}
		}
		p = value + ((attrLen + 3) & ~3);	// attributes are padded to 4 bytes
	}
	if(haveXor){
		*ip = xorIp;
		*port = xorPort;
	}else if(havePlain){
		*ip = plainIp;
		*port = plainPort;
	}else return false;
	return *ip != 0 && *port != 0;
}

// ---- the invite code
static const char crockford[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
#define INVITE_CHARS 20
#define INVITE_GROUP 5

static int
CrockfordValue(char c)
{
	if(c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
	if(c == 'O') return 0;
	if(c == 'I' || c == 'L') return 1;
	for(int i = 0; i < 32; i++) if(crockford[i] == c) return i;
	return -1;
}

// the code's 100 bits as two words: hi holds the top 36 (version, address), lo the last 64 (port, secret)
bool
CoopInviteEncode(const CoopInvite &code, char *out, size_t outSize)
{
	if(outSize < COOP_INVITE_LEN + 1 || !code.ip || !code.port || code.secret > COOP_INVITE_SECRET_MASK) return false;
	uint64_t hi = (uint64_t)COOP_INVITE_VERSION << 32 | code.ip;
	uint64_t lo = (uint64_t)code.port << 48 | code.secret;
	size_t at = 0;
	for(int i = 0; i < INVITE_CHARS; i++){
		int bit = 99 - 5 * i - 4;	// the lowest bit of this character's five, counted from the code's last bit
		int v;
		if(bit >= 64) v = (int)(hi >> (bit - 64)) & 31;
		else if(bit + 5 <= 64) v = (int)(lo >> bit) & 31;
		else v = (int)((hi << (64 - bit)) | (lo >> bit)) & 31;
		if(i && i % INVITE_GROUP == 0) out[at++] = '-';
		out[at++] = crockford[v];
	}
	out[at] = 0;
	return true;
}

bool
CoopInviteDecode(const char *text, CoopInvite *code)
{
	if(!text) return false;
	uint64_t hi = 0, lo = 0;
	int n = 0;
	for(const char *c = text; *c; c++){
		if(*c == '-' || *c == ' ') continue;
		int v = CrockfordValue(*c);
		if(v < 0 || n == INVITE_CHARS) return false;
		hi = hi << 5 | lo >> 59;
		lo = lo << 5 | (uint64_t)v;
		n++;
	}
	if(n != INVITE_CHARS) return false;
	if((hi >> 32) != COOP_INVITE_VERSION) return false;
	code->ip = (uint32_t)hi;
	code->port = (uint16_t)(lo >> 48);
	code->secret = lo & COOP_INVITE_SECRET_MASK;
	return code->ip && code->port;
}

// a code's shape at t: groups of letters and digits joined by single dashes (len characters in all, a dash every group + 1), standing alone
static bool
CodeShapeAt(const char *text, const char *t, int len, int group)
{
	if(t != text && (isalnum((unsigned char)t[-1]) || t[-1] == '-')) return false;
	for(int i = 0; i < len; i++){
		bool dash = i % (group + 1) == group;
		if(dash ? t[i] != '-' : !isalnum((unsigned char)t[i])) return false;
	}
	return !isalnum((unsigned char)t[len]) && t[len] != '-';
}

static bool InviteAt(const char *text, const char *t) { return CodeShapeAt(text, t, COOP_INVITE_LEN, INVITE_GROUP); }
static bool ShortAt(const char *text, const char *t) { return CodeShapeAt(text, t, COOP_SHORT_LEN, COOP_SHORT_CHARS / 2); }

void
CoopInviteStar(char *text)
{
	for(char *t = text; *t; t++){
		int len = InviteAt(text, t) ? COOP_INVITE_LEN : ShortAt(text, t) ? COOP_SHORT_LEN : 0;
		if(!len) continue;
		for(int i = 0; i < len; i++) if(t[i] != '-') t[i] = '*';
		t += len - 1;
	}
}

bool
CoopInviteFind(const char *text, char *out, size_t outSize)
{
	if(!text || outSize < COOP_INVITE_LEN + 1) return false;
	for(const char *t = text; *t; t++){
		if(!InviteAt(text, t)) continue;
		CoopInvite code;
		snprintf(out, outSize, "%.*s", COOP_INVITE_LEN, t);
		if(CoopInviteDecode(out, &code)) return true;
		t += COOP_INVITE_LEN - 1;
	}
	for(const char *t = text; *t; t++){
		char plain[COOP_SHORT_CHARS + 1];
		if(!ShortAt(text, t)) continue;
		snprintf(out, outSize, "%.*s", COOP_SHORT_LEN, t);
		if(CoopShortRead(out, plain, sizeof(plain))) return true;
		t += COOP_SHORT_LEN - 1;
	}
	out[0] = 0;
	return false;
}

bool
CoopShortRead(const char *text, char *out, size_t outSize)
{
	if(!text || outSize < COOP_SHORT_CHARS + 1) return false;
	int n = 0;
	for(const char *c = text; *c; c++){
		if(*c == '-' || *c == ' ') continue;
		int v = CrockfordValue(*c);
		if(v < 0 || n == COOP_SHORT_CHARS) return false;
		out[n++] = crockford[v];
	}
	out[n] = 0;
	return n == COOP_SHORT_CHARS;
}

void
CoopShortShow(const char *plain, char *out, size_t outSize)
{
	snprintf(out, outSize, "%.4s-%.4s", plain, plain + strnlen(plain, 4));
}

void
CoopInviteOwner(const char *key, char *out, size_t outSize)
{
	std::string text = std::string("coop invite owner 1 ") + key;
	std::string hash = CoopSha256Hex(text.data(), text.size());
	snprintf(out, outSize, "%.32s", hash.c_str());
}

bool
CoopInviteServerUrl(const char *signalUrl, char *out, size_t outSize)
{
	static const char tail[] = "/signal";
	size_t len = signalUrl ? strlen(signalUrl) : 0;
	if(len < sizeof(tail) - 1 || strcmp(signalUrl + len - (sizeof(tail) - 1), tail)) return false;
	int n = snprintf(out, outSize, "%.*s/invite", (int)(len - (sizeof(tail) - 1)), signalUrl);
	return n > 0 && (size_t)n < outSize;
}

bool
CoopShortAnswer(const char *answer, char *plain, size_t plainSize)
{
	if(!answer || strncmp(answer, "ok ", 3)) return false;
	char code[COOP_SHORT_CHARS + 2];
	snprintf(code, sizeof(code), "%s", answer + 3);
	size_t len = strlen(code);
	while(len && (code[len - 1] == '\n' || code[len - 1] == '\r')) code[--len] = 0;
	return len == COOP_SHORT_CHARS && CoopShortRead(code, plain, plainSize);
}

bool
CoopLookupAnswer(const char *answer, CoopInvite *code)
{
	if(!answer || strncmp(answer, "code ", 5)) return false;
	char text[COOP_INVITE_LEN + 2];
	snprintf(text, sizeof(text), "%s", answer + 5);
	size_t len = strlen(text);
	while(len && (text[len - 1] == '\n' || text[len - 1] == '\r')) text[--len] = 0;
	return len == COOP_INVITE_LEN && CoopInviteDecode(text, code);
}

void
CoopInviteKey(uint64_t secret, char *out, size_t outSize)
{
	snprintf(out, outSize, "%012llx", (unsigned long long)(secret & COOP_INVITE_SECRET_MASK));
}

void
CoopInviteTopic(const char *key, char *out, size_t outSize)
{
	std::string text = std::string("coop signal 1 ") + key;
	std::string hash = CoopSha256Hex(text.data(), text.size());
	snprintf(out, outSize, "%.32s", hash.c_str());
}

uint64_t
CoopInviteTag(const char *key)
{
	std::string text = std::string("coop punch 1 ") + key;
	std::string hash = CoopSha256Hex(text.data(), text.size());
	uint64_t tag = 0;
	for(int i = 0; i < 16; i++){
		char c = hash[i];
		tag = tag << 4 | (uint64_t)(c <= '9' ? c - '0' : c - 'a' + 10);
	}
	return tag;
}

// ---- punch and LAN packets (the magic as the link's packets lay it: little-endian, as memcpy reads it on the x86)
void
CoopNatPacket(uint32_t magic, uint64_t tag, int kind, uint8_t out[COOP_NAT_PACKET])
{
	for(int i = 0; i < 4; i++) out[i] = (uint8_t)(magic >> (8 * i));
	for(int i = 0; i < 8; i++) out[4 + i] = (uint8_t)(tag >> (56 - 8 * i));
	out[12] = (uint8_t)kind;
}

int
CoopNatPacketKind(const uint8_t *buf, int len, uint32_t magic, uint64_t tag)
{
	if(len < COOP_NAT_PACKET) return -1;
	uint8_t want[COOP_NAT_PACKET];
	CoopNatPacket(magic, tag, 0, want);
	if(memcmp(buf, want, COOP_NAT_PACKET - 1)) return -1;
	return buf[12];
}

// ---- the signal line
bool
CoopSignalLine(uint32_t ip, uint16_t port, char *out, size_t outSize)
{
	if(!ip || !port) return false;
	char a[16];
	CoopFormatIPv4(ip, a, sizeof(a));
	int n = snprintf(out, outSize, "punch %s:%u", a, port);
	return n > 0 && (size_t)n < outSize;
}

bool
CoopSignalParse(const char *line, uint32_t *ip, uint16_t *port)
{
	if(!line || strncmp(line, "punch ", 6)) return false;
	char a[16];
	const char *colon = strchr(line + 6, ':');
	if(!colon || colon - (line + 6) >= (int)sizeof(a)) return false;
	memcpy(a, line + 6, colon - (line + 6));
	a[colon - (line + 6)] = 0;
	unsigned long p = 0;
	const char *d = colon + 1;
	if(!*d) return false;
	for(; *d; d++){
		if(*d < '0' || *d > '9' || p > 65535) return false;
		p = p * 10 + (unsigned long)(*d - '0');
	}
	if(!p || p > 65535 || !CoopParseIPv4(a, ip) || !*ip) return false;
	*port = (uint16_t)p;
	return true;
}

// ---- addresses
bool
CoopParseIPv4(const char *text, uint32_t *ip)
{
	uint32_t v = 0;
	const char *c = text;
	for(int part = 0; part < 4; part++){
		if(*c < '0' || *c > '9') return false;
		unsigned n = 0;
		int digits = 0;
		while(*c >= '0' && *c <= '9'){
			n = n * 10 + (unsigned)(*c++ - '0');
			if(++digits > 3 || n > 255) return false;
		}
		v = v << 8 | n;
		if(part < 3 && *c++ != '.') return false;
	}
	if(*c) return false;
	*ip = v;
	return true;
}

void
CoopFormatIPv4(uint32_t ip, char *out, size_t outSize)
{
	snprintf(out, outSize, "%u.%u.%u.%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
}

bool
CoopPublicUnicast(uint32_t ip)
{
	struct Range {
		uint32_t net;
		int bits;
	};
	static const Range closed[] = {
		{ 0x00000000u, 8 },	// "this network"
		{ 0x0A000000u, 8 },	// private
		{ 0x64400000u, 10 },	// shared, the carrier's NAT
		{ 0x7F000000u, 8 },	// loopback
		{ 0xA9FE0000u, 16 },	// link-local
		{ 0xAC100000u, 12 },	// private
		{ 0xC0000000u, 24 },	// protocol assignments
		{ 0xC0000200u, 24 },	// documentation
		{ 0xC0A80000u, 16 },	// private
		{ 0xC6120000u, 15 },	// benchmarking
		{ 0xC6336400u, 24 },	// documentation
		{ 0xCB007100u, 24 },	// documentation
		{ 0xE0000000u, 4 },	// multicast
		{ 0xF0000000u, 4 },	// reserved and broadcast
	};
	for(const Range &r : closed){
		uint32_t mask = 0xFFFFFFFFu << (32 - r.bits);
		if((ip & mask) == r.net) return false;
	}
	return true;
}

bool
CoopNatSymmetric(uint16_t portA, uint16_t portB)
{
	return portA && portB && portA != portB;
}

bool
CoopInviteAddress(uint32_t upnpIp, bool upnpMapped, uint16_t gamePort, uint32_t stunIp, uint16_t stunPort, uint32_t *ip, uint16_t *port)
{
	if(upnpMapped && upnpIp && upnpIp == stunIp && gamePort){
		*ip = upnpIp;
		*port = gamePort;
		return true;
	}
	if(stunIp && stunPort){
		*ip = stunIp;
		*port = stunPort;
		return true;
	}
	return false;
}

// ---- PCP and NAT-PMP
#define PCP_VERSION 2
#define PCP_OP_MAP 1
#define PCP_ANSWER 0x80
#define PCP_UNSUPP_VERSION 1
#define PCP_UDP 17
#define PMP_OP_ADDR 0
#define PMP_OP_UDP 1
#define PMP_ANSWER 128

// an IPv4 address as PCP's 16-byte IPv4-mapped IPv6 (::ffff:a.b.c.d)
static void
PutMapped(uint8_t *p, uint32_t ip)
{
	memset(p, 0, 10);
	p[10] = p[11] = 0xFF;
	Put32(p + 12, ip);
}

void
CoopPcpMapRequest(uint8_t out[COOP_PCP_MAP_LEN], uint32_t clientIp, uint16_t port, uint32_t lifetime,
	const uint8_t nonce[COOP_PCP_NONCE])
{
	memset(out, 0, COOP_PCP_MAP_LEN);
	out[0] = PCP_VERSION;
	out[1] = PCP_OP_MAP;
	Put32(out + 4, lifetime);
	PutMapped(out + 8, clientIp);
	memcpy(out + 24, nonce, COOP_PCP_NONCE);
	out[36] = PCP_UDP;
	Put16(out + 40, port);
	Put16(out + 42, port);	// the same port outside, when the router can
	PutMapped(out + 44, 0);	// any external address
}

bool
CoopPcpMapParse(const uint8_t *buf, int len, const uint8_t nonce[COOP_PCP_NONCE], uint16_t port, CoopPortAnswer *a)
{
	memset(a, 0, sizeof(*a));
	// a NAT-PMP router answers a version it does not know in its own head: version 0, the opcode with the answer bit, result 1
	if(len >= 4 && buf[0] == 0 && (buf[1] & PCP_ANSWER)){
		a->result = COOP_PCP_OLD;
		return true;
	}
	if(len < 4 || buf[0] != PCP_VERSION || buf[1] != (PCP_ANSWER | PCP_OP_MAP)) return false;
	if(buf[3] == PCP_UNSUPP_VERSION){	// a short error answer may carry no opcode part
		a->result = COOP_PCP_OLD;
		return true;
	}
	if(len < COOP_PCP_MAP_LEN || memcmp(buf + 24, nonce, COOP_PCP_NONCE) != 0 || buf[36] != PCP_UDP || Get16(buf + 40) != port)
		return false;
	a->result = buf[3];
	a->lifetime = Get32(buf + 4);
	a->port = Get16(buf + 42);
	static const uint8_t v4[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF };
	if(memcmp(buf + 44, v4, sizeof(v4)) == 0) a->ip = Get32(buf + 56);
	return true;
}

void
CoopPmpMapRequest(uint8_t out[COOP_PMP_MAP_LEN], uint16_t port, uint32_t lifetime)
{
	memset(out, 0, COOP_PMP_MAP_LEN);
	out[1] = PMP_OP_UDP;
	Put16(out + 4, port);
	Put16(out + 6, lifetime ? port : 0);	// a removal names no external port
	Put32(out + 8, lifetime);
}

void
CoopPmpAddressRequest(uint8_t out[COOP_PMP_ADDR_LEN])
{
	out[0] = 0;
	out[1] = PMP_OP_ADDR;
}

bool
CoopPmpMapParse(const uint8_t *buf, int len, uint16_t port, CoopPortAnswer *a)
{
	memset(a, 0, sizeof(*a));
	if(len < 4 || buf[0] != 0 || buf[1] != (PMP_ANSWER | PMP_OP_UDP)) return false;
	a->result = Get16(buf + 2);
	if(a->result) return true;	// an error answer may be cut short
	if(len < 16 || Get16(buf + 8) != port) return false;
	a->port = Get16(buf + 10);
	a->lifetime = Get32(buf + 12);
	return true;
}

bool
CoopPmpAddressParse(const uint8_t *buf, int len, CoopPortAnswer *a)
{
	memset(a, 0, sizeof(*a));
	if(len < 4 || buf[0] != 0 || buf[1] != (PMP_ANSWER | PMP_OP_ADDR)) return false;
	a->result = Get16(buf + 2);
	if(a->result) return true;
	if(len < 12) return false;
	a->ip = Get32(buf + 8);
	return true;
}
