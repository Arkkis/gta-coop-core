// tools/nettest: the co-op network rules (shared/coop_channel.*) over a fake network that delays (so reorders), drops and duplicates
// packets, on fixed seeds. Run: tools/nettest.sh. Each check prints PASS or FAIL; the exit status is the number of failures.
#include "nettest.h"
#include "../../shared/coop_channel.h"
#include "../../shared/coop_transport.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

// coop_multi.cpp (engine): one guest
int CoopMultiCur(void) { return 0; }
void CoopMultiSent(int) {}

int failures;

struct Rng { uint32 s; uint32 Next(void) { s = s*1103515245u + 12345u; return (s >> 8) & 0xFFFFFF; } bool Chance(int pct) { return (int)(Next() % 100) < pct; } int Range(int n) { return n ? (int)(Next() % n) : 0; } };

// one direction of the link: packets held a random number of steps, some dropped, some duplicated
struct Pkt { int due; uint32 sentAt, ack, base; int n; CoopEvent ev[COOP_EVENTS_PER_PACKET]; };
struct Link { std::vector<Pkt> inFlight; int dropPct, dupPct, maxDelay; };

static void
Send(Link &l, Rng &r, int now, const Pkt &p)
{
	if(r.Chance(l.dropPct)) return;
	Pkt q = p; q.due = now + 1 + r.Range(l.maxDelay); l.inFlight.push_back(q);
	if(r.Chance(l.dupPct)){ q.due = now + 1 + r.Range(l.maxDelay); l.inFlight.push_back(q); }
}

struct Side { EventChannel ch; uint32 made; std::vector<uint32> applied; int lost; uint32 lastSentAt; bool haveSent; };

static void
Apply(const CoopEvent &e, void *ctx)
{
	Side *s = (Side*)ctx;
	s->applied.push_back(e.seq);
	if((uint32)e.hit.target != e.seq) { failures++; printf("    FAIL: event %u carries payload %d\n", e.seq, e.hit.target); }
}

static void
MakeEvents(Side &s, Rng &r, int pct, int max, int now)
{
	if(!r.Chance(pct)) return;
	for(int k = 1 + r.Range(max); k > 0; k--){ CoopEvent e; memset(&e, 0, sizeof(e)); e.kind = EV_HIT; e.hit.target = (int32)(s.ch.seq + 1); s.ch.Queue(e, (uint32)now); s.made++; }
}

static Pkt
Packet(Side &s, int now)
{
	Pkt p; memset(&p, 0, sizeof(p));
	p.sentAt = (uint32)now; p.ack = s.ch.ackIn; p.base = s.ch.Base(); p.n = s.ch.Fill(p.ev, (uint32)now, 0);
	return p;
}

static void
Deliver(Link &l, Side &to, int now, bool orderGuard)
{
	for(size_t i = 0; i < l.inFlight.size();){
		if(l.inFlight[i].due > now){ i++; continue; }
		Pkt p = l.inFlight[i]; l.inFlight.erase(l.inFlight.begin() + i);
		if(orderGuard && to.haveSent && !CoopNewer(p.sentAt, to.lastSentAt)) continue;	// as the game's state packet: an older one is dropped whole
		to.lastSentAt = p.sentAt; to.haveSent = true;
		to.ch.Acked(p.ack);	// (the ack in this packet is the peer's: it frees my queue; the events are its)
		to.lost += to.ch.Receive(p.base, p.ev, p.n, false, Apply, &to);
	}
}

// both directions at once, events made on both sides; then quiet until both queues drain
static bool
Exchange(uint32 seed, int dropPct, int dupPct, int maxDelay, int steps, int makePct, int makeMax, bool orderGuard)
{
	Rng r = { seed };
	static Side a, b; memset(&a.ch, 0, sizeof(a.ch)); memset(&b.ch, 0, sizeof(b.ch));
	a.made = b.made = 0; a.applied.clear(); b.applied.clear(); a.lost = b.lost = 0; a.haveSent = b.haveSent = false;
	Link ab = { {}, dropPct, dupPct, maxDelay }, ba = { {}, dropPct, dupPct, maxDelay };
	int now = 0;
	for(; now < steps; now++){
		MakeEvents(a, r, makePct, makeMax, now); MakeEvents(b, r, makePct, makeMax, now);
		Send(ab, r, now, Packet(a, now)); Send(ba, r, now, Packet(b, now));
		Deliver(ab, b, now, orderGuard); Deliver(ba, a, now, orderGuard);
	}
	for(int quiet = 0; quiet < 5000 && (a.ch.count || b.ch.count || ab.inFlight.size() || ba.inFlight.size()); quiet++, now++){
		Send(ab, r, now, Packet(a, now)); Send(ba, r, now, Packet(b, now));
		Deliver(ab, b, now, orderGuard); Deliver(ba, a, now, orderGuard);
	}
	Side *sides[2] = { &b, &a }; uint32 made[2] = { a.made, b.made };
	for(int k = 0; k < 2; k++){
		Side &s = *sides[k];
		for(size_t i = 0; i < s.applied.size(); i++) CHECK(s.applied[i] == (uint32)(i + 1 + 0), "seed %u: applied #%zu is %u (out of order or twice)", seed, i, s.applied[i]);
		CHECK(s.lost == 0, "seed %u: %d events reported lost", seed, s.lost);
		CHECK(s.applied.size() == made[k], "seed %u: %zu of %u events applied", seed, s.applied.size(), made[k]);
	}
	return true;
}

static bool
TestChannelRandom(void)
{
	int ok = 0;
	for(uint32 seed = 1; seed <= 2000; seed++){
		int drop = (int)(seed % 4) * 7, dup = (int)(seed % 3) * 5, delay = 1 + (int)(seed % 9);	// 0-21 % loss, 0-10 % duplicates, 1-9 steps of delay
		if(Exchange(seed, drop, dup, delay, 400, 40, 2, seed % 2 == 0)) ok++;
	}
	CHECK(ok == 2000, "%d of 2000 seeds delivered every event exactly once, in order", ok);
	return true;
}

static bool
TestChannelOverflow(void)
{
	Side a, b; memset(&a.ch, 0, sizeof(a.ch)); memset(&b.ch, 0, sizeof(b.ch)); b.lost = 0; b.applied.clear();
	const int queued = COOP_EVENT_QUEUE + 36;	// 36 more than the queue holds
	for(int i = 0; i < queued; i++){ CoopEvent e; memset(&e, 0, sizeof(e)); e.kind = EV_HIT; e.hit.target = (int32)(a.ch.seq + 1); a.ch.Queue(e, 0); }	// the other side heard nothing meanwhile
	CHECK(a.ch.count == COOP_EVENT_QUEUE, "the queue holds %d, not %d", a.ch.count, COOP_EVENT_QUEUE);
	for(int step = 0; step < 500 && a.ch.count; step++){
		Pkt p = Packet(a, step);
		b.lost += b.ch.Receive(p.base, p.ev, p.n, false, Apply, &b);
		a.ch.Acked(b.ch.ackIn);
	}
	CHECK(b.lost == queued - COOP_EVENT_QUEUE, "%d reported lost, not %d", b.lost, queued - COOP_EVENT_QUEUE);
	CHECK(b.applied.size() == COOP_EVENT_QUEUE && b.applied.front() == queued - COOP_EVENT_QUEUE + 1 && b.applied.back() == (uint32)queued, "after the loss: %zu applied, %u..%u", b.applied.size(), b.applied.empty() ? 0 : b.applied.front(), b.applied.empty() ? 0 : b.applied.back());
	return true;
}

static bool
TestChannelReset(void)
{
	Side a, b; memset(&a.ch, 0, sizeof(a.ch)); memset(&b.ch, 0, sizeof(b.ch)); b.lost = 0; b.applied.clear();
	for(int i = 0; i < 5; i++){ CoopEvent e; memset(&e, 0, sizeof(e)); e.kind = EV_HIT; e.hit.target = (int32)(a.ch.seq + 1); a.ch.Queue(e, 0); }
	Pkt p = Packet(a, 0); b.ch.Receive(p.base, p.ev, p.n, false, Apply, &b); a.ch.Acked(b.ch.ackIn);
	CHECK(b.applied.size() == 5, "before the reset: %zu of 5", b.applied.size());
	a.ch.Reset(true); b.ch.Reset(true); b.applied.clear();	// a new link: both forget what they waited for; the sender's count goes on
	for(int i = 0; i < 3; i++){ CoopEvent e; memset(&e, 0, sizeof(e)); e.kind = EV_HIT; e.hit.target = (int32)(a.ch.seq + 1); a.ch.Queue(e, 1); }
	p = Packet(a, 1); int lost = b.ch.Receive(p.base, p.ev, p.n, false, Apply, &b);
	CHECK(b.applied.size() == 3 && b.applied[0] == 6 && b.applied[2] == 8, "after the reset: %zu applied from %u", b.applied.size(), b.applied.empty() ? 0 : b.applied[0]);
	CHECK(lost == 5, "the old link's events counted as passed: %d, not 5", lost);
	p = Packet(a, 2); b.ch.Receive(p.base, p.ev, p.n, false, Apply, &b);	// the same events again (not yet acked): none twice
	CHECK(b.applied.size() == 3, "a resend applied twice: %zu", b.applied.size());
	return true;
}

static bool
TestHold(void)
{
	EventChannel c; memset(&c, 0, sizeof(c));
	CoopEvent e; memset(&e, 0, sizeof(e));
	c.Queue(e, 100); c.Queue(e, 200); c.Queue(e, 900);
	CoopEvent out[COOP_EVENTS_PER_PACKET];
	CHECK(c.Fill(out, 1000, 500) == 2, "held fill: the two older than 500 ms go");
	CHECK(c.Fill(out, 1000, 0) == 3, "no hold: all go");
	return true;
}

// a packet that fits fewer events than it filled puts the cursor back: the ones left out go first in the next packet, none is skipped
static bool
TestFillFewer(void)
{
	EventChannel c; memset(&c, 0, sizeof(c));
	CoopEvent e; memset(&e, 0, sizeof(e));
	for(int i = 0; i < 6; i++) c.Queue(e, 100);
	CoopEvent out[COOP_EVENTS_PER_PACKET];
	int cursor = c.cursor;
	CHECK(c.Fill(out, 1000, 0) == 6, "all six fill");
	c.cursor = cursor;
	CHECK(c.Fill(out, 1000, 0, 2) == 2 && out[0].seq == 1 && out[1].seq == 2, "at most two: the oldest two");
	CHECK(c.Fill(out, 1000, 0, 0) == 0, "at most none: none");
	CHECK(c.Fill(out, 1000, 0) == 6 && out[0].seq == 3, "the next packet starts after the two sent, not after the six filled: %u", out[0].seq);
	return true;
}

// with the round-trip gap: a new event goes in two packets running, then waits; a burst's never-sent ones go before any second send
static bool
TestFillTwice(void)
{
	EventChannel c; memset(&c, 0, sizeof(c));
	CoopEvent e; memset(&e, 0, sizeof(e));
	CoopEvent out[COOP_EVENTS_PER_PACKET];
	const int gap = 100;
	c.Queue(e, 1000);
	int sent = 0;
	for(uint32 now = 1000; now < 1096; now += 16){ int n = c.Fill(out, now, 0, COOP_EVENTS_PER_PACKET, gap); c.Sent(out, n, now); sent += n; if(now == 1016) CHECK(sent == 2, "two packets running: %d", sent); }
	CHECK(sent == 2, "then not before a round trip: %d", sent);
	CHECK(c.Fill(out, 1116, 0, COOP_EVENTS_PER_PACKET, gap) == 1, "again after it");
	c.Acked(1);
	const int burst = 3*COOP_EVENTS_PER_PACKET;
	for(int i = 0; i < burst; i++) c.Queue(e, 2000);
	for(int k = 0; k < 6; k++){	// three packets of new ones, then three of the same again
		int n = c.Fill(out, 2000 + k*16, 0, COOP_EVENTS_PER_PACKET, gap);
		CHECK(n == COOP_EVENTS_PER_PACKET, "burst packet %d is full: %d", k, n);
		CHECK(out[0].seq == (uint32)(2 + k%3*COOP_EVENTS_PER_PACKET), "burst packet %d starts at %u", k, out[0].seq);
		c.Sent(out, n, 2000 + k*16);
	}
	CHECK(c.Fill(out, 2096, 0, COOP_EVENTS_PER_PACKET, gap) == 0, "all twice: nothing until the gap");
	return true;
}

// one packet in ten lost, 80 ms round trip: nearly every event is there without waiting for a round trip, and all are, once, in order
static bool
TestTwiceUnderLoss(void)
{
	Rng r = { 7 };
	static Side a, b; memset(&a.ch, 0, sizeof(a.ch)); memset(&b.ch, 0, sizeof(b.ch));
	a.made = b.made = 0; a.applied.clear(); b.applied.clear(); a.lost = b.lost = 0;
	const int oneWay = 40, frame = 16, gap = 2*oneWay + frame, events = 2000;
	struct Fly { int due; Pkt p; };
	std::vector<Fly> to, back;
	std::vector<int> madeAt;
	size_t seen = 0;
	int late = 0;
	for(int now = frame; now < 400000 && b.applied.size() < (size_t)events; now += frame){
		if(now % (10*frame) == 0 && madeAt.size() < (size_t)events){ MakeEvents(a, r, 100, 1, now); madeAt.push_back(now); }
		Pkt p; memset(&p, 0, sizeof(p));
		p.base = a.ch.Base(); p.n = a.ch.Fill(p.ev, (uint32)now, 0, COOP_EVENTS_PER_PACKET, gap);
		a.ch.Sent(p.ev, p.n, (uint32)now);
		if(!r.Chance(10)) to.push_back({ now + oneWay, p });
		for(; to.size() && to[0].due <= now; to.erase(to.begin())) b.lost += b.ch.Receive(to[0].p.base, to[0].p.ev, to[0].p.n, false, Apply, &b);
		for(; seen < b.applied.size(); seen++) if(now - madeAt[seen] > oneWay + 2*frame) late++;
		Pkt q; memset(&q, 0, sizeof(q)); q.ack = b.ch.ackIn;
		if(!r.Chance(10)) back.push_back({ now + oneWay, q });
		for(; back.size() && back[0].due <= now; back.erase(back.begin())) a.ch.Acked(back[0].p.ack);
	}
	CHECK(b.applied.size() == (size_t)events && b.lost == 0, "%zu of %d arrived, %d lost", b.applied.size(), events, b.lost);
	for(size_t i = 0; i < b.applied.size(); i++) CHECK(b.applied[i] == (uint32)(i + 1), "applied #%zu is %u", i, b.applied[i]);
	CHECK(late < events/40, "%d of %d waited for a round trip (sent once they would be one in ten)", late, events);
	return true;
}

// the senders' cut: the most entries whose packet packs within the wire limit, never one more
static bool
TestWireFit(void)
{
	static uint8 buf[COOP_MAX_PACKET];
	for(uint32 seed = 1; seed <= 2000; seed++){
		Rng r = { seed };
		int fixedLen = 8 + r.Range(200), entry = 8 + r.Range(120), zeroPct = r.Range(101);
		int n = (COOP_MAX_PACKET - fixedLen)/entry;
		for(int i = 0; i < COOP_MAX_PACKET; i++) buf[i] = r.Chance(zeroPct) ? 0 : 1 + r.Range(255);
		int k = WireFitCount(buf, fixedLen, entry, n);
		CHECK(k >= 0 && k <= n, "seed %u: %d of %d", seed, k, n);
		CHECK(PackedLength(buf, fixedLen + k*entry) <= WireLimit() || k == 0, "seed %u: %d entries pack over the limit", seed, k);
		CHECK(k == n || PackedLength(buf, fixedLen + (k + 1)*entry) > WireLimit(), "seed %u: %d fit but %d reported", seed, k + 1, k);
	}
	return true;
}

// the guest's local money changes as a running total in a count (epoch); the host applies differences through the same guarded,
// reordering, lossy link; at the end the host has every change once and the guest shows the host's balance
static bool
TestWallet(void)
{
	for(uint32 seed = 1; seed <= 1000; seed++){
		Rng r = { seed };
		int32 balance = 1000;
		WalletHost w = { 0, 0, 0 };
		uint32 epoch = 7; int32 delta = 0;
		struct WPkt { int due; uint32 sentAt, epoch; int32 given; };
		std::vector<WPkt> fly;
		uint32 lastSent = 0; bool have = false;
		int32 sinceRestart = 0, balanceAtRestart = 0; bool restarted = false, adopted2 = false;
		for(int now = 0; now < 600; now++){
			if(now < 500 && r.Chance(20)){ int32 d = (int32)r.Range(200) - 80; delta += d; sinceRestart += d; }
			if(now == 250){ epoch = 8; delta = 0; restarted = true; sinceRestart = 0; }	// the guest entered again: a new count from 0
			if(!r.Chance(10)){ WPkt p = { now + 1 + r.Range(6), (uint32)now, epoch, delta }; fly.push_back(p); }
			for(size_t i = 0; i < fly.size();){
				if(fly[i].due > now){ i++; continue; }
				WPkt p = fly[i]; fly.erase(fly.begin() + i);
				if(have && !CoopNewer(p.sentAt, lastSent)) continue;	// the order guard
				lastSent = p.sentAt; have = true;
				bool restart = p.epoch != w.epoch;
				if(restart && p.epoch == 8 && !adopted2){ adopted2 = true; balanceAtRestart = balance; }	// before the new count's first packet: all of it must follow
				balance += WalletHostTake(w, p.epoch, p.given);
			}
		}
		(void)restarted;
		CHECK(adopted2, "seed %u: the new count never reached the host", seed);
		CHECK(balance - balanceAtRestart == sinceRestart, "seed %u: the new count's changes applied %d, made %d (a change counted twice or lost)", seed, balance - balanceAtRestart, sinceRestart);
		CHECK(WalletGuestShow(balance, w.epoch, w.given, epoch, delta) == balance, "seed %u: the guest shows %d, the host has %d", seed, WalletGuestShow(balance, w.epoch, w.given, epoch, delta), balance);
	}
	return true;
}

// the host forgets the count (a load, a lost link) while the guest still sends its old one: adopted, not applied again; a newer count is applied whole
static bool
TestWalletForget(void)
{
	WalletHost w = { 0, 0, 0 };
	int32 balance = 0;
	balance += WalletHostTake(w, 100, 0); balance += WalletHostTake(w, 100, 500);	// the guest's first count: +500
	CHECK(balance == 500, "first count: %d", balance);
	w.epoch = 0; w.given = 0;	// the host's reset (newest is kept)
	balance += WalletHostTake(w, 100, 500);	// the old count again
	CHECK(balance == 500, "the old count after a reset was applied again: %d", balance);
	balance += WalletHostTake(w, 200, 40);	// the guest entered again, took $40 before the host saw it
	CHECK(balance == 540, "the new count's first $40: %d", balance);
	return true;
}

static bool
TestOrderAndLives(void)
{
	CHECK(CoopNewer(5u, 0xFFFFFFF0u) && !CoopNewer(0xFFFFFFF0u, 5u), "the order check across the clock's wrap");
	CHECK(!CoopNewer(42u, 42u), "the same time is not newer");
	CHECK(CoopPastLife(255, 0) && !CoopPastLife(0, 255), "the life count across its wrap");
	CHECK(!CoopPastLife(3, 3) && CoopPastLife(2, 3) && !CoopPastLife(4, 3), "past, current and next life");
	return true;
}

// The scenarios event_burst_booms (6 in one frame), event_burst_hits (8) and event_stream_hits (3 a frame for 30 frames, under loss
// and lag), as their checks: every event queued arrives, is applied once and in order, none is reported lost, the sender drops none.
// One sender, one receiver acking in its own packets; a packet every step (a frame), held 1..maxDelay steps, dropPct lost each way.
static bool
Burst(const char *what, int perFrame, int frames, int dropPct, int maxDelay, int seeds)
{
	for(uint32 seed = 1; seed <= (uint32)seeds; seed++){
		Rng r = { seed * 7919u };
		static Side a, b; memset(&a.ch, 0, sizeof(a.ch)); memset(&b.ch, 0, sizeof(b.ch));
		a.applied.clear(); b.applied.clear(); a.lost = b.lost = 0; a.haveSent = b.haveSent = false;
		Link ab = { {}, dropPct, 0, maxDelay }, ba = { {}, dropPct, 0, maxDelay };
		uint32 made = 0, dropped = 0;
		for(int now = 0; now < 3000 && (now < frames || a.ch.count || ab.inFlight.size()); now++){
			for(int k = 0; now < frames && k < perFrame; k++){ CoopEvent e; memset(&e, 0, sizeof(e)); e.kind = EV_EXPL; e.hit.target = (int32)(a.ch.seq + 1); if(a.ch.Queue(e, (uint32)now)) dropped++; made++; }
			Send(ab, r, now, Packet(a, now)); Send(ba, r, now, Packet(b, now));
			Deliver(ab, b, now, true); Deliver(ba, a, now, true);
		}
		CHECK(dropped == 0, "%s, seed %u: the sender dropped %u events (event dropped)", what, seed, dropped);
		CHECK(b.lost == 0, "%s, seed %u: %d events reported lost (event lost)", what, seed, b.lost);
		CHECK(b.applied.size() == made, "%s, seed %u: %zu of %u events applied", what, seed, b.applied.size(), made);
		for(size_t i = 0; i < b.applied.size(); i++) CHECK(b.applied[i] == (uint32)(i + 1), "%s, seed %u: applied #%zu is %u", what, seed, i, b.applied[i]);
	}
	return true;
}
static bool TestBurstBooms(void) { return Burst("6 in one frame", 6, 1, 0, 1, 1) && Burst("6 in one frame, 10 % loss", 6, 1, 10, 4, 200); }
static bool TestBurstHits(void) { return Burst("8 in one frame", 8, 1, 0, 1, 1) && Burst("8 in one frame, 10 % loss", 8, 1, 10, 4, 200); }
static bool TestStreamHits(void) { return Burst("3 a frame for 30 frames", 3, 30, 0, 1, 1) && Burst("90 under 5 % loss and up to 4 frames of lag each way", 3, 30, 5, 4, 300) && Burst("90 under 20 % loss", 3, 30, 20, 2, 300); }

// Both players spend the same $1000 inside one round trip (each game checked its own view): the second purchase is owed and taken from the
// next money in, not let off by a balance that stops at 0
static bool
TestWalletDoubleSpend(void)
{
	int32 owed = 0;
	int32 balance = 1000 - 1000;	// the host's own purchase
	balance = WalletApply(balance, -1000, owed);	// the guest's, arriving after it
	CHECK(balance == 0 && owed == 1000, "double spend: balance %d, owed %d (0, 1000)", balance, owed);
	balance = WalletApply(balance + 600, 0, owed);	// the host earns $600
	CHECK(balance == 0 && owed == 400, "the first $600 in: balance %d, owed %d (0, 400)", balance, owed);
	balance = WalletApply(balance, 900, owed);	// the guest picks up $900
	CHECK(balance == 500 && owed == 0, "the guest's $900: balance %d, owed %d (500, 0)", balance, owed);
	balance = WalletApply(balance, -200, owed);	// an ordinary purchase
	CHECK(balance == 300 && owed == 0, "a covered purchase: balance %d, owed %d (300, 0)", balance, owed);
	return true;
}

// The scenarios wallet and wallet_restart: the guest's local +5000 is one change through the count: pending on the guest until the host's ack, added once on
// the host however often the packet comes; after the host's restart (a load) the old count is adopted, never taken off ("wallet: guest -5000")
static bool
TestWalletScenarios(void)
{
	WalletHost w = { 0, 0, 0 };
	int32 balance = 0;
	uint32 epoch = 1234; int32 delta = 0;
	balance += WalletHostTake(w, epoch, delta);
	delta += 5000;	// COOP_GIVEMONEY=5000
	CHECK(WalletGuestShow(balance, w.epoch, w.given, epoch, delta) == 5000, "wallet: the guest shows %d before the host's ack, not 5000 (local +5000, pending 5000)", WalletGuestShow(balance, w.epoch, w.given, epoch, delta));
	for(int k = 0; k < 5; k++) balance += WalletHostTake(w, epoch, delta);	// the same state packet, again and again
	CHECK(balance == 5000, "wallet: the host's balance %d after the guest's +5000 (once)", balance);
	CHECK(WalletGuestShow(balance, w.epoch, w.given, epoch, delta) == 5000, "wallet: the guest shows %d after the ack", WalletGuestShow(balance, w.epoch, w.given, epoch, delta));
	int32 loaded = 0;	// COOP_TESTRESTART: the host's game restarts with its saved balance; its count of the guest starts at 0
	w.epoch = 0; w.given = 0; balance = loaded;
	int32 add = WalletHostTake(w, epoch, delta);
	CHECK(add == 0, "wallet_restart: the old count after the host's restart changed the balance by %d (wallet: guest -5000 / +5000)", add);
	balance += add;
	CHECK(WalletGuestShow(balance, w.epoch, w.given, epoch, delta) == balance, "wallet_restart: the guest shows %d, the host has %d", WalletGuestShow(balance, w.epoch, w.given, epoch, delta), balance);
	uint32 epoch2 = epoch + 5000; int32 delta2 = 0;	// the guest enters again: a new count from 0
	balance += WalletHostTake(w, epoch2, delta2); delta2 += 250; balance += WalletHostTake(w, epoch2, delta2);
	CHECK(balance == loaded + 250, "wallet_restart: the new count's +250 gave %d", balance - loaded);
	return true;
}

// the zero-run packing every packet goes through (coop_transport.cpp): what comes out is what went in, whatever the mix of zeros
static bool
TestZipRoundTrip(void)
{
	static uint8 in[1500], z[2*1500], out[1500 + 8];
	for(uint32 seed = 1; seed <= 5000; seed++){
		Rng r = { seed };
		int n = seed <= 8 ? (int)seed - 1 : r.Range(1501), zeroPct = r.Range(101), o = 0;
		while(o < n){	// runs of zeros of every length (255 is the longest one pair holds) between other bytes
			int run = 1 + r.Range(seed % 3 ? 12 : 600);
			bool zero = r.Chance(zeroPct);
			for(int k = 0; k < run && o < n; k++) in[o++] = zero ? 0 : 1 + r.Range(255);
		}
		int zl = ZipZeros(in, n, z);
		CHECK(zl <= 2*n, "seed %u: %d bytes packed into %d, over twice the size", seed, n, zl);
		memset(out, 0xAA, sizeof(out));
		int u = UnzipZeros(z, zl, out, 1500);
		CHECK(u == n, "seed %u: %d bytes in, %d out", seed, n, u);
		CHECK(!memcmp(in, out, n), "seed %u: the bytes differ after the round trip", seed);
		CHECK(out[n] == 0xAA, "seed %u: written past the end", seed);
	}
	return true;
}

// ... and what arrives can be any bytes at all: the unpacker never writes past the room it was given, and refuses what does not fit
static bool
TestUnzipHostile(void)
{
	static uint8 in[1500], out[1500 + 64];
	for(uint32 seed = 1; seed <= 20000; seed++){
		Rng r = { seed };
		int n = r.Range(1501), cap = seed % 4 ? r.Range(1501) : 1500;
		for(int i = 0; i < n; i++) in[i] = r.Chance(30) ? 0 : r.Chance(50) ? 255 : r.Range(256);
		memset(out, 0xAA, sizeof(out));
		int u = UnzipZeros(in, n, out, cap);
		CHECK(u >= -1 && u <= cap, "seed %u: %d bytes unpacked into room for %d", seed, u, cap);
		for(int k = 0; k < 64; k++) CHECK(out[cap + k] == 0xAA, "seed %u: byte %d past the room of %d written (returned %d)", seed, k, cap, u);
	}
	uint8 cut[1] = { 0 };	// a zero marker with its count cut off
	CHECK(UnzipZeros(cut, 1, out, 1500) == -1, "a cut-off zero run was taken");
	return true;
}

// the packet writer (coop_transport.h PacketOut): the bytes are the header then the entries, a full buffer takes the last entry that fits
// exactly, one byte over writes nothing, and an empty list is a header alone
static bool
TestPacketOut(void)
{
	struct Head { uint32 magic; uint16 n, pad; };
	struct Entry { uint16 a, b; };
	static uint8 buf[COOP_MAX_PACKET + 16];
	memset(buf, 0xAA, sizeof(buf));
	Head h = { 0x11223344, 3, 0 };
	Entry e[3] = { { 1, 2 }, { 3, 4 }, { 5, 6 } };
	PacketOut w(buf, COOP_MAX_PACKET);
	CHECK(w.Add(&h, sizeof(h)) && w.AddList(e, 3, sizeof(Entry)), "a small packet did not fit");
	CHECK(w.len == (int)(sizeof(Head) + 3*sizeof(Entry)), "length %d", w.len);
	CHECK(!memcmp(buf, &h, sizeof(h)) && !memcmp(buf + sizeof(h), e, sizeof(e)), "the bytes are not the header and the entries in order");
	CHECK(buf[w.len] == 0xAA, "written past the end");
	// the buffer filled to its last byte, then one more
	PacketOut f(buf, COOP_MAX_PACKET);
	memset(buf, 0xAA, sizeof(buf));
	int fit = (COOP_MAX_PACKET - (int)sizeof(Head))/(int)sizeof(Entry);
	static Entry many[COOP_MAX_PACKET];
	for(int i = 0; i < fit; i++) many[i].a = i, many[i].b = ~i;
	CHECK(f.Add(&h, sizeof(h)) && f.AddList(many, fit, sizeof(Entry)), "%d entries after the header did not fit", fit);
	int left = COOP_MAX_PACKET - f.len;
	CHECK(left == (COOP_MAX_PACKET - (int)sizeof(Head)) % (int)sizeof(Entry), "room left %d", left);
	CHECK(!f.Add(many, left + 1) && f.len == COOP_MAX_PACKET - left, "one byte over was taken");
	CHECK(!f.AddList(many, 1 + left/(int)sizeof(Entry), sizeof(Entry)) || left >= (int)sizeof(Entry), "an entry over the room was taken");
	CHECK(f.Add(many, left) && f.len == COOP_MAX_PACKET, "the last bytes did not fit exactly");
	CHECK(!f.Add(many, 1) && f.len == COOP_MAX_PACKET && buf[COOP_MAX_PACKET] == 0xAA, "a byte past a full buffer");
	// an empty list
	PacketOut z(buf, COOP_MAX_PACKET);
	CHECK(z.Add(&h, sizeof(h)) && z.AddList(e, 0, sizeof(Entry)) && z.len == (int)sizeof(Head), "an empty list changed the length");
	CHECK(!z.AddList(e, -1, sizeof(Entry)) && !z.Add(e, -1), "a negative count was taken");
	return true;
}

int
main(void)
{
	struct { const char *name; bool (*fn)(void); } tests[] = {
		{ "event channel: exactly once, in order (2000 seeds, delay/reorder, loss, duplicates)", TestChannelRandom },
		{ "event channel: a queue overflow is reported lost, the rest goes on", TestChannelOverflow },
		{ "event channel: a new link (reset) and resends", TestChannelReset },
		{ "event channel: held events (COOP_EVDELAY)", TestHold },
		{ "event channel: a packet sending fewer than it filled skips none", TestFillFewer },
		{ "event channel: a new event goes in two packets running, a burst first", TestFillTwice },
		{ "event channel: at one packet in ten lost few events wait a round trip", TestTwiceUnderLoss },
		{ "wire limit: the senders' cut fits the limit and no more (2000 seeds)", TestWireFit },
		{ "wallet: every change once through a reordering, lossy link and a new count (1000 seeds)", TestWallet },
		{ "wallet: a count met again after the host forgot it is not applied twice", TestWalletForget },
		{ "wallet: both players spending the same money in one round trip both pay", TestWalletDoubleSpend },
		{ "order and life checks across wraps", TestOrderAndLives },
		{ "packing: zero runs survive the round trip (5000 seeds, every length and mix)", TestZipRoundTrip },
		{ "packing: hostile bytes never unpack past the buffer (20000 seeds)", TestUnzipHostile },
		{ "event_burst_booms: 6 events in one frame, all applied once, in order", TestBurstBooms },
		{ "event_burst_hits: 8 events in one frame, all applied once, in order", TestBurstHits },
		{ "event_stream_hits: 90 events at 3 a frame, under loss and lag", TestStreamHits },
		{ "packet writer: header then entries in order, the full-buffer boundary, an empty list", TestPacketOut },
		{ "wallet, wallet_restart: one +5000 once; the old count after the host's restart adopted", TestWalletScenarios },
	};
	int n = 0;
	auto run = [&](const char *name, bool (*fn)(void)){
		int before = failures;
		bool ok = fn() && failures == before;
		printf("%s %s\n", ok ? "PASS" : "FAIL", name);
		n++;
	};
	for(auto &t : tests) run(t.name, t.fn);
	for(int i = 0; i < rulesTestCount; i++) run(rulesTests[i].name, rulesTests[i].fn);
	for(int i = 0; i < linkTestCount; i++) run(linkTests[i].name, linkTests[i].fn);
	for(int i = 0; i < wireTestCount; i++) run(wireTests[i].name, wireTests[i].fn);
	for(int i = 0; i < pluginTestCount; i++) run(pluginTests[i].name, pluginTests[i].fn);
	for(int i = 0; i < crashTestCount; i++) run(crashTests[i].name, crashTests[i].fn);
	for(int i = 0; i < updateTestCount; i++) run(updateTests[i].name, updateTests[i].fn);
	for(int i = 0; i < natTestCount; i++) run(natTests[i].name, natTests[i].fn);
	for(int i = 0; i < natlinkTestCount; i++) run(natlinkTests[i].name, natlinkTests[i].fn);
	printf("%d tests, %d failed checks\n", n, failures);
	return failures;
}
