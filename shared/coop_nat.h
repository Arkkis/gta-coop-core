// coop_nat.h -- the plain parts of joining across the internet without a router port (engine-free, tools/nettest/nat.cpp):
// the STUN binding request and its answer, the invite code, the line the signal server relays and the choice of the address a code carries.
// Addresses here are host order: a.b.c.d is a<<24 | b<<16 | c<<8 | d, the port a plain number. The socket side is coop_natlink.cpp.
#pragma once
#include <stddef.h>
#include <stdint.h>

// ---- STUN (RFC 5389): a binding request asks a server which address and port it saw this socket's packet come from
#define COOP_STUN_COOKIE 0x2112A442u
#define COOP_STUN_HEAD 20	// type, length, cookie, transaction id
#define COOP_STUN_TXID 12

void CoopStunRequest(uint8_t out[COOP_STUN_HEAD], const uint8_t txid[COOP_STUN_TXID]);
// a datagram that is a STUN message at all (the cookie in its place): the socket sets those aside from the game's own packets
bool CoopStunLooksLike(const uint8_t *buf, int len);
// a binding success answer to our request txid: the mapped address (XOR-MAPPED-ADDRESS, else the old MAPPED-ADDRESS). False for anything
// else: another txid, an error answer, a truncated or malformed message, an IPv6 address
bool CoopStunParse(const uint8_t *buf, int len, const uint8_t txid[COOP_STUN_TXID], uint32_t *ip, uint16_t *port);

// ---- the invite code: the host's public address and port and a 48-bit secret, 20 Crockford base32 characters in four groups of five
// (100 bits: a 4-bit version, the address, the port, the secret). The secret is the session key of the link it starts and names the
// signal topic; the code is the only place the address is shown.
#define COOP_INVITE_VERSION 1
#define COOP_INVITE_LEN 23	// 20 characters and three dashes
#define COOP_INVITE_SECRET_MASK 0xFFFFFFFFFFFFull
struct CoopInvite {
	uint32_t ip;	// host order
	uint16_t port;
	uint64_t secret;	// 48 bits
};
// out holds COOP_INVITE_LEN + 1; false when the address, port or secret cannot be in a code (0, or a secret over 48 bits)
bool CoopInviteEncode(const CoopInvite &code, char *out, size_t outSize);
// the dashes, spaces and case do not count, O reads as 0, I and L as 1; false for another length, U or any other character, another
// version, address 0 or port 0
bool CoopInviteDecode(const char *text, CoopInvite *code);
// every invite code in a line of text starred (XXXXX-XXXXX-XXXXX-XXXXX of letters and digits, and the short XXXX-XXXX): a log never
// holds one
void CoopInviteStar(char *text);
// the first invite code that decodes in a text (a pasted chat line: "join me: abcde-..."), else the first short code in its XXXX-XXXX
// shape, copied to out (COOP_INVITE_LEN + 1); false when there is none
bool CoopInviteFind(const char *text, char *out, size_t outSize);
// the session key of a code's link: the secret's 12 lower-case hex characters (out holds 13)
void CoopInviteKey(uint64_t secret, char *out, size_t outSize);
// the signal topic: 32 hex characters of SHA-256 over "coop signal 1 <key>" (out holds 33). The server sees only this
void CoopInviteTopic(const char *key, char *out, size_t outSize);
// the tag a punch or LAN packet carries: 8 bytes of SHA-256 over "coop punch 1 <key>", so a stray packet is not taken as the host
uint64_t CoopInviteTag(const char *key);

// ---- the short code: 8 Crockford characters the code server (the crash server's /v1/invite) maps to the host's invite code while the
// host keeps it registered; shown and typed as XXXX-XXXX
#define COOP_SHORT_CHARS 8
#define COOP_SHORT_LEN 9	// with its dash
// typed text as a short code: case, dashes and spaces ignored, O read as 0 and I or L as 1; out gets the 8 characters, no dash
bool CoopShortRead(const char *text, char *out, size_t outSize);
void CoopShortShow(const char *plain, char *out, size_t outSize);	// the 8 characters as XXXX-XXXX
// the host's name for its registration (32 hex digits from the code's key: only the host that holds the key refreshes or drops it)
void CoopInviteOwner(const char *key, char *out, size_t outSize);
// the code server's address beside the signal server's: ".../signal" -> ".../invite"; false for any other address
bool CoopInviteServerUrl(const char *signalUrl, char *out, size_t outSize);
bool CoopShortAnswer(const char *answer, char *plain, size_t plainSize);	// the server's "ok XXXXXXXX" to a registration
bool CoopLookupAnswer(const char *answer, CoopInvite *code);	// its "code <invite code>" to a lookup

// ---- the packets beside the link's: magic, then the code's tag (CoopInviteTag), then for a LAN packet its kind
#define COOP_PUNCH_MAGIC 0x314E5550u	// "PUN1": the host towards the guest's public address, opening its router for the guest's packets
#define COOP_LAN_MAGIC 0x314E414Cu	// "LAN1": the guest's broadcast on its own network, and the host's answer
#define COOP_NAT_PACKET 13	// magic, tag, kind
enum CoopLanKind {
	LAN_SEARCH = 0,	// the guest asks who hosts this code
	LAN_HERE = 1,	// the host answers from its own address
	LAN_PUNCH = 2,	// the kind of a punch packet
};
void CoopNatPacket(uint32_t magic, uint64_t tag, int kind, uint8_t out[COOP_NAT_PACKET]);
// a punch or LAN packet carrying this tag: its kind, else -1
int CoopNatPacketKind(const uint8_t *buf, int len, uint32_t magic, uint64_t tag);

// ---- the signal server's line: "punch a.b.c.d:port", the guest's public address for the host to punch towards
#define COOP_SIGNAL_LINE 40
bool CoopSignalLine(uint32_t ip, uint16_t port, char *out, size_t outSize);
bool CoopSignalParse(const char *line, uint32_t *ip, uint16_t *port);

// ---- addresses
// an address on the public internet: not private, loopback, link-local, shared (100.64/10), multicast, broadcast, reserved or 0
bool CoopPublicUnicast(uint32_t ip);
bool CoopParseIPv4(const char *text, uint32_t *ip);	// dotted quad only
void CoopFormatIPv4(uint32_t ip, char *out, size_t outSize);
// two servers saw this socket from other ports: the router picks a new port per destination, and the code's port is not the one a
// guest's packet will meet
bool CoopNatSymmetric(uint16_t portA, uint16_t portB);
// the address a code carries: the router's own (UPnP) with the game's port, when it maps that port and STUN sees the same address;
// else what STUN saw (address and port); false with neither
bool CoopInviteAddress(uint32_t upnpIp, bool upnpMapped, uint16_t gamePort, uint32_t stunIp, uint16_t stunPort, uint32_t *ip,
	uint16_t *port);

// ---- PCP (RFC 6887) and NAT-PMP (RFC 6886): the router (UDP 5351 on the default gateway) asked to map a UDP port, for a router with
// UPnP off. The external port it gives may differ from the one asked; a lifetime of 0 removes the mapping
#define COOP_PCP_PORT 5351
#define COOP_PCP_MAP_LEN 60	// the 24-byte head and the MAP opcode's 36
#define COOP_PCP_NONCE 12
#define COOP_PMP_MAP_LEN 12
#define COOP_PMP_ADDR_LEN 2
#define COOP_PCP_OLD -1	// a result: the router speaks NAT-PMP only (it answered the PCP request in version 0, or with UNSUPP_VERSION)
struct CoopPortAnswer {
	int result;	// 0 success, else the protocol's result code (COOP_PCP_OLD: ask by NAT-PMP)
	uint32_t lifetime;	// seconds the mapping stands
	uint32_t ip;	// external address (host order; NAT-PMP's map answer has none: 0)
	uint16_t port;	// external port
};
// clientIp: this machine's address toward the router (host order), which the router checks against the packet's source
void CoopPcpMapRequest(uint8_t out[COOP_PCP_MAP_LEN], uint32_t clientIp, uint16_t port, uint32_t lifetime,
	const uint8_t nonce[COOP_PCP_NONCE]);
// the answer to our MAP of this UDP port with this nonce; false for anything else (another nonce or port, a request, short)
bool CoopPcpMapParse(const uint8_t *buf, int len, const uint8_t nonce[COOP_PCP_NONCE], uint16_t port, CoopPortAnswer *a);
void CoopPmpMapRequest(uint8_t out[COOP_PMP_MAP_LEN], uint16_t port, uint32_t lifetime);
void CoopPmpAddressRequest(uint8_t out[COOP_PMP_ADDR_LEN]);
// NAT-PMP's answer to the map of this UDP port (a.ip stays 0), or to the address request; false for anything else
bool CoopPmpMapParse(const uint8_t *buf, int len, uint16_t port, CoopPortAnswer *a);
bool CoopPmpAddressParse(const uint8_t *buf, int len, CoopPortAnswer *a);
