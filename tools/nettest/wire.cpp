// tools/nettest: the wire's handshake, packet head and tagged blocks (shared/coop_channel.cpp, CoopStateSize in shared/coop_packets.h),
// docs/WIRE.md. The game sizes coop_packets.h needs are stand-ins (nettest.sh passes them).
#include "../../shared/coop_transport.h"
#include "../../shared/coop_packets.h"
#include "../../shared/coop_rules.h"
#include "nettest.h"
#include <stdlib.h>

// the handshake both ways: each side decides on the other's packet alone, and both must come to the same answer
static bool
Agree(uint16 a, uint16 aMin, uint16 b, uint16 bMin, uint16 *common)
{
	uint16 ca = 0, cb = 0;
	bool okA = CoopProtocolAgree(a, aMin, b, bMin, &ca);
	bool okB = CoopProtocolAgree(b, bMin, a, aMin, &cb);
	if(okA != okB || (okA && ca != cb)) return printf("    the two sides disagree: %d/%d, protocol %u/%u\n", okA, okB, ca, cb), false;
	*common = ca;
	return okA;
}

static bool
TestHandshake(void)
{
	uint16 c = 0;
	CHECK(Agree(74, 74, 74, 74, &c) && c == 74, "the same protocol: %u", c);
	// older but still spoken: the newer build reads 74 too (its minimum)
	CHECK(Agree(75, 74, 74, 74, &c) && c == 74, "an older build the newer one still speaks was refused (or talks %u)", c);
	// too old: the newer build no longer speaks 73
	CHECK(!Agree(74, 74, 73, 73, &c), "a build older than the minimum was taken");
	CHECK(!Agree(74, 74, 1, 1, &c), "protocol 1 was taken");
	// too new, with a minimum this build meets: they talk the older one
	CHECK(Agree(74, 74, 76, 74, &c) && c == 74, "a newer build that still speaks 74 was refused (or talks %u)", c);
	// too new, its minimum past this build
	CHECK(!Agree(74, 74, 76, 75, &c), "a newer build that no longer speaks 74 was taken");
	// the wrong game is the version's (rules.cpp TestVersion): a VC and a III game never get to the handshake
	long sizes[2] = { 1000, 2000 };
	CHECK(CoopVersionBase("VC", sizes, 2) != CoopVersionBase("III", sizes, 2), "the two games hash alike");
	return true;
}

// the head and the handshake are read from raw bytes at fixed places, never past the packet; the player id says which side sent it
static bool
TestHead(void)
{
	static_assert(sizeof(CoopWireHead) == 12 && sizeof(CoopHandshake) == 8, "the head and the handshake are frozen");
	static_assert(offsetof(CoopPacket, shake) == sizeof(CoopWireHead), "the handshake follows the head");
	uint8 buf[32];
	memset(buf, 0, sizeof(buf));
	CoopWireHead h = { 0x434F4F50, 0x12345679, COOP_PLAYER_GUEST, 1, 74 };
	CoopHandshake s = { 73, 0, 5 };
	memcpy(buf, &h, sizeof(h));
	memcpy(buf + sizeof(h), &s, sizeof(s));
	CoopWireHead r;
	CoopHandshake rs;
	for(int n = 0; n < (int)sizeof(h); n++) CHECK(!CoopReadHead(buf, n, &r), "a %d-byte packet read as carrying a head", n);
	CHECK(CoopReadHead(buf, sizeof(h), &r) && r.magic == h.magic && r.version == h.version && r.sender == h.sender && r.protocol == 74,
		"the head read back wrong");
	for(int n = 0; n < (int)(sizeof(h) + sizeof(s)); n++) CHECK(!CoopReadHandshake(buf, n, &rs), "a %d-byte packet read as a handshake", n);
	CHECK(CoopReadHandshake(buf, sizeof(buf), &rs) && rs.protocolMin == 73 && rs.features == 5, "the handshake read back wrong");
	// the player id: the host takes the guest's, the guest the host's; a packet from its own role (a second host, a stray guest) is not taken
	CHECK(CoopFromPeer(r, true), "the host refused its guest's packet");
	CHECK(!CoopFromPeer(r, false), "a guest took a guest's packet");
	r.sender = COOP_PLAYER_HOST;
	CHECK(CoopFromPeer(r, false) && !CoopFromPeer(r, true), "the host's packet went to the wrong side");
	r.sender = 2;
	CHECK(!CoopFromPeer(r, false) && !CoopFromPeer(r, true), "an unknown player id was taken");
	return true;
}

struct Seen { int n, known; uint8 tags[64]; int lens[64]; };
// a receiver that knows tags 1 and 2: the rest is skipped
static void
OnBlock(uint8 tag, const uint8 *data, int len, void *ctx)
{
	Seen *s = (Seen*)ctx;
	if(s->n < 64){
		s->tags[s->n] = tag;
		s->lens[s->n] = len;
	}
	s->n++;
	s->known += tag == 1 || tag == 2;
	(void)data;
}

static bool
TestBlocks(void)
{
	uint8 buf[COOP_MAX_PACKET + 16];
	memset(buf, 0xAA, sizeof(buf));
	int len = 0;
	uint8 a[4] = { 1, 2, 3, 4 }, big[300] = { 0 };
	CHECK(CoopBlockAdd(buf, 64, &len, 1, a, 4) && len == 6, "a 4-byte block: length %d", len);
	CHECK(CoopBlockAdd(buf, 64, &len, 200, a, 3) && len == 11, "an unknown tag's block: length %d", len);	// a newer build's
	CHECK(CoopBlockAdd(buf, 64, &len, 2, a, 0) && len == 13, "an empty block: length %d", len);
	CHECK(!CoopBlockAdd(buf, 64, &len, 3, big, COOP_BLOCK_MAX + 1) && len == 13, "a block over COOP_BLOCK_MAX was taken");
	CHECK(!CoopBlockAdd(buf, 20, &len, 3, a, 6) && len == 13 && buf[13] == 0xAA, "a block past the room was written");
	CHECK(CoopBlockAdd(buf, 20, &len, 3, a, 5) && len == 20, "a block filling the room exactly was refused");
	Seen s = {};
	CHECK(CoopBlocksEach(buf, len, OnBlock, &s) == 4 && s.n == 4, "%d blocks walked", s.n);
	CHECK(s.tags[0] == 1 && s.lens[0] == 4 && s.tags[1] == 200 && s.lens[1] == 3 && s.tags[3] == 3, "the blocks came out wrong");
	CHECK(s.known == 2, "the known blocks around the unknown one: %d", s.known);
	CHECK(CoopBlocksEach(buf, 0, OnBlock, &s) == 0, "no blocks is not 0 blocks");
	// truncated: the last block's length runs past the end, or its head is cut off: nothing at all is given
	for(int n = 1; n < len; n++){
		bool boundary = n == 6 || n == 11 || n == 13;
		Seen t = {};
		int got = CoopBlocksEach(buf, n, OnBlock, &t);
		CHECK(boundary ? got > 0 : got == -1 && t.n == 0, "blocks cut at %d bytes: %d walked, %d given", n, got, t.n);
	}
	// oversized: a length byte past the datagram
	uint8 bad[3] = { 1, 200, 7 };
	Seen t = {};
	CHECK(CoopBlocksEach(bad, 3, OnBlock, &t) == -1 && t.n == 0, "a 200-byte block in 1 byte was taken");
	// hostile bytes: every block given lies inside the bytes, or none is given
	for(uint32 seed = 1; seed <= 20000; seed++){
		srand(seed);
		int n = rand() % 64;
		uint8 *h = (uint8*)malloc(n ? n : 1);
		for(int i = 0; i < n; i++) h[i] = (uint8)(rand() % 4 == 0 ? rand() % 8 : rand());
		struct Bound { const uint8 *lo, *hi; bool ok; int n; } b = { h, h + n, true, 0 };
		int got = CoopBlocksEach(h, n, [](uint8, const uint8 *d, int l, void *c){
			Bound *bb = (Bound*)c;
			bb->ok &= d >= bb->lo && d + l <= bb->hi;
			bb->n++;
		}, &b);
		free(h);
		CHECK(b.ok, "seed %u: a block outside the %d bytes", seed, n);
		CHECK(got == -1 ? b.n == 0 : got == b.n, "seed %u: %d walked, %d given", seed, got, b.n);
	}
	return true;
}

// a block grows only at its end: an older sender's shorter one reads 0 in the new fields, a newer sender's longer one is cut
static bool
TestBlockCopy(void)
{
	struct V2 { uint16 line; uint8 seq, pad; uint32 added; } v;
	uint8 old4[4] = { 0x34, 0x12, 7, 0 };
	memset(&v, 0xAA, sizeof(v));
	CoopBlockCopy(&v, sizeof(v), old4, 4);
	CHECK(v.line == 0x1234 && v.seq == 7 && v.added == 0, "a shorter block: line %x seq %d added %x", v.line, v.seq, v.added);
	BlockPlayerLine p;
	uint8 newer[12] = { 0x21, 0x43, 9, 0, 1, 2, 3, 4, 5, 6, 7, 8 };
	CoopBlockCopy(&p, sizeof(p), newer, 12);
	CHECK(p.line == 0x4321 && p.seq == 9, "a longer block: line %x seq %d", p.line, p.seq);
	return true;
}

// the state packet as Receive takes it: the fixed part up to its events, its blocks filling the rest exactly
static bool
TestStateSize(void)
{
	static uint8 buf[COOP_MAX_DATAGRAM];
	memset(buf, 0, sizeof(buf));
	CHECK(CoopStateSize(buf, COOP_PACKET_SIZE(0) - 1) == -1, "a packet short of its fixed part was taken");
	CHECK(CoopStateSize(buf, COOP_PACKET_SIZE(0)) == COOP_PACKET_SIZE(0), "an empty state packet was refused");
	buf[offsetof(CoopPacket, numEvents)] = 2;
	CHECK(CoopStateSize(buf, COOP_PACKET_SIZE(1)) == -1, "2 events in the room of 1 were taken");
	CHECK(CoopStateSize(buf, COOP_PACKET_SIZE(2)) == COOP_PACKET_SIZE(2), "2 events refused");
	buf[offsetof(CoopPacket, numEvents)] = COOP_EVENTS_PER_PACKET + 1;
	CHECK(CoopStateSize(buf, sizeof(buf)) == -1, "more events than a packet carries were taken");
	buf[offsetof(CoopPacket, numEvents)] = 1;
	int len = COOP_PACKET_SIZE(1);
	uint8 line[4] = { 1, 0, 1, 0 };
	CHECK(CoopBlockAdd(buf, sizeof(buf), &len, COOP_BLOCK_PLAYER_LINE, line, 4)
		&& CoopBlockAdd(buf, sizeof(buf), &len, 250, line, 2), "blocks did not fit");
	CHECK(CoopStateSize(buf, len) == COOP_PACKET_SIZE(1), "a state packet with a known and an unknown block was refused");
	CHECK(CoopStateSize(buf, len - 1) == -1, "a state packet with its last block cut was taken");
	CHECK(CoopStateSize(buf, len + 1) == -1, "a state packet with a stray byte after its blocks was taken");
	return true;
}

const NetTest wireTests[] = {
	{ "wire handshake: same, older but spoken, too old, too new with a compatible minimum, too new, the wrong game", TestHandshake },
	{ "wire head: read at fixed places, never past the packet; the player id (host 0, guest 1) checked by role", TestHead },
	{ "wire blocks: unknown tags skipped, truncated or oversized ones refused whole, hostile bytes (20000 seeds) never read past", TestBlocks },
	{ "wire blocks: a shorter block reads 0 in its new fields, a longer one is cut", TestBlockCopy },
	{ "wire state packet: fixed part, event count and blocks against the datagram's length", TestStateSize },
};
const int wireTestCount = (int)(sizeof(wireTests)/sizeof(wireTests[0]));
