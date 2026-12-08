// tools/nettest: the decisions of shared/coop_rules.cpp, each against the scenario it replaced (named in the test's title) and its edges.
#include <initializer_list>
#include <string>
#include <vector>
#include "nettest.h"
#include "../../shared/coop_rules.h"
#include "../../shared/coop_channel.h"	// CoopPastLife, COOP_TAKE_*
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <string>
#include <vector>

// 1. wanted_accomplice, wanted_same_car
static bool
TestWanted(void)
{
	CoopWantedShare w = CoopShareWanted(3, 1, 3, 0, false, false, false);	// the host at 3, the guest's first star: accomplice, 3
	CHECK(w.h == 3 && w.g == 3 && w.why == COOP_WANTED_ACC_GUEST, "accomplice: guest got %d (why %d)", w.g, w.why);
	w = CoopShareWanted(2, 4, 1, 4, false, false, false);	// the host's own crime while the guest is at 4
	CHECK(w.h == 4 && w.g == 4 && w.why == COOP_WANTED_ACC_HOST, "host accomplice: %d/%d why %d", w.h, w.g, w.why);
	w = CoopShareWanted(0, 3, 0, 3, true, false, false);	// the host gets into the wanted guest's car
	CHECK(w.h == 3 && w.g == 3 && w.why == COOP_WANTED_JOIN, "same car: host %d why %d", w.h, w.why);
	w = CoopShareWanted(3, 4, 3, 3, true, true, false);	// one crew already: the guest's new star carries to the host
	CHECK(w.why == COOP_WANTED_CREW_HOST && w.h == 4 && w.g == 4, "crew, guest's change carries: %d why %d", w.h, w.why);
	w = CoopShareWanted(0, 3, 3, 3, true, true, false);
	CHECK(w.h == 0 && w.g == 0 && w.why == COOP_WANTED_CREW_GUEST, "crew: the host's clear reaches the guest: %d/%d", w.h, w.g);
	w = CoopShareWanted(2, 0, 2, 0, false, false, false);	// apart, nothing new: each keeps its own
	CHECK(w.h == 2 && w.g == 0 && !w.why, "apart: %d/%d why %d", w.h, w.g, w.why);
	w = CoopShareWanted(3, 0, 3, 2, true, true, true);	// the guest died: its reset is its own, the host keeps its stars
	CHECK(w.h == 3 && w.g == 0 && !w.why, "out of play: %d/%d why %d", w.h, w.g, w.why);
	return true;
}

// 2. taxi_shift_shared, taxi_both_money_once
static bool
TestTaxi(void)
{
	int32 real = 2, bank = 0, lr = 2, lb = 0;	// the host's job has 2 fares; the guest's starts and resets its copy to 0
	bank = 0; lb = 5;	// its start wrote 0 over what was there
	CHECK(CoopShareTotal(real, bank, lr, lb) && real == 2 && bank == 2, "a job's reset joins the running shift: real %d bank %d", real, bank);
	lr = real; lb = bank; real++;	// the host's fare: 3
	CoopShareTotal(real, bank, lr, lb); lr = real; lb = bank;
	CHECK(real == 3 && bank == 3, "the shift's fares 3: %d/%d", real, bank);
	bank++;	// the guest drops a fare off: 4 for both
	CoopShareTotal(real, bank, lr, lb);
	CHECK(real == 4 && bank == 4, "the shift's fares 4: %d/%d", real, bank);
	lr = real; lb = bank;
	CHECK(!CoopShareTotal(real, bank, lr, lb), "no change reported as one");
	int32 reg = 0;
	CHECK(CoopTaxiRegister(500, reg) == 500, "the first job's end registers the shift's $500");
	CHECK(CoopTaxiRegister(500, reg) == 0, "the second job's end registers it again");
	CHECK(CoopTaxiRegister(650, reg) == 150, "a later total: only what is new");
	CHECK(CoopTaxiRegister(80, reg) == 80, "a new shift below the old total: all of it");
	return true;
}

// 3. guest_dies_late_hits, guest_dies_late_blast, guest_busted_late_hits, guest_dies_after_crimes (the crime part)
static bool
TestPastLife(void)
{
	bool give;
	CHECK(CoopEventPastLife(2, 3, 3, 0, true, 1000, &give) && !give, "a hit made before the death (life 2, now 3) is from a past life");
	CHECK(!CoopEventPastLife(3, 3, 3, 0, true, 1000, &give), "the current life's hit counts");
	uint32 bust = 50000;	// the host busts the guest at life 5: it expects 6 at once, the guest's late hits still say 5
	CHECK(CoopEventPastLife(5, 5, 6, bust, false, bust + 400, &give) && !give, "busted: a late hit of the old life is nobody's");
	CHECK(CoopEventPastLife(5, 5, 6, bust, true, bust + 2900, &give) && !give, "busted, alive under 3 s: still the expected life");
	CHECK(!CoopEventPastLife(5, 5, 6, bust, true, bust + 3100, &give) && give, "the expected life never came after 3 s alive: the guest's word");
	CHECK(CoopEventPastLife(255, 0, 0, 0, true, 1, &give), "across the count's wrap");
	CHECK(CoopEventPastLife(5, 5, 6, 0xFFFFFF00u, false, 0x00000100u, &give) && !give, "the bust's time across the clock's wrap");
	return true;
}

// 4. kills_survive_relink
static bool
TestKills(void)
{
	int32 base = CoopKillBase(true, 7, 0), shown = CoopKillsShown(base, 0);	// the profile had 7
	CHECK(shown == 7, "first entry: %d", shown);
	shown = CoopKillsShown(base, 1);	// a kill this link
	base = CoopKillBase(false, base, shown);	// the link drops and comes back: the host counts from 0
	CHECK(CoopKillsShown(base, 0) == 8, "after the relink the count fell back to %d", CoopKillsShown(base, 0));
	base = CoopKillBase(false, base, CoopKillsShown(base, 2));
	CHECK(CoopKillsShown(base, 0) == 10, "a second relink: %d", CoopKillsShown(base, 0));
	return true;
}

// 5. version_mismatch, join_key, join_key_wrong
static bool
TestVersion(void)
{
	long sizes[2] = { 1234, 567890 };
	uint32 layout[3] = { 1384, 24, 60 };
	uint32 b = CoopVersionBase(7, sizes, 2, 0xABCDEF, layout, 3);
	CHECK(b == CoopVersionBase(7, sizes, 2, 0xABCDEF, layout, 3), "the same build hashes alike");
	CHECK(CoopVersionMix(b, "", 0) == CoopVersionMix(b, "", 0), "two games of one build match (no key)");
	CHECK(CoopVersionMix(b, "abc", 0) == CoopVersionMix(b, "abc", 0), "join_key: the same key matches");
	CHECK(CoopVersionMix(b, "abc", 0) != CoopVersionMix(b, "xyz", 0), "join_key_wrong: another key matched");
	CHECK(CoopVersionMix(b, "abc", 0) != CoopVersionMix(b, "", 0), "a key against none matched");
	CHECK(CoopVersionMix(b, "", 1) != CoopVersionMix(b, "", 0), "version_mismatch: COOP_FAKEVERSION=1 matched");
	long other[2] = { 1234, 567891 };
	CHECK(CoopVersionBase(7, other, 2, 0xABCDEF, layout, 3) != b, "another main.scm matched");
	CHECK(CoopVersionBase(8, sizes, 2, 0xABCDEF, layout, 3) != b, "another protocol matched");
	CHECK(CoopVersionBase(7, sizes, 2, 0xABCDEE, layout, 3) != b, "another wire layout matched");
	uint32 l2[3] = { 1384, 24, 64 };
	CHECK(CoopVersionBase(7, sizes, 2, 0xABCDEF, l2, 3) != b, "another struct size matched");
	for(uint32 k = 0; k < 1000; k++){ char key[16]; snprintf(key, sizeof(key), "k%u", k); CHECK(CoopVersionMix(k * 2654435761u, key, k & 3) & 1, "a version is odd (never 0)"); }
	uint8 pkt[8] = { 0x31, 0x50, 0x4F, 0x43, 0x78, 0x56, 0x34, 0x12 };
	uint32 v = 0;
	for(int n = 4; n < 8; n++) CHECK(!CoopPacketVersion(pkt, n, &v), "a %d-byte packet read as carrying a version", n);
	CHECK(CoopPacketVersion(pkt, 8, &v) && v == 0x12345678, "an 8-byte packet's version: %08x", v);
	return true;
}

// 6. mods_differ, content_differs
static bool
TestModsContent(void)
{
	CoopNamedHash host[2] = { { "SilentPatch.asi", 11 }, { "Rainbomizer.asi", 22 } }, guest[3] = { { "silentpatch.ASI", 11 }, { "Rainbomizer.asi", 23 }, { "Test.asi", 1 } };
	char here[160], there[160], differ[160];
	CHECK(!CoopModDiff(host, 2, guest, 3, here, there, differ, sizeof(here)), "different mods read as the same");
	CHECK(!strcmp(here, "") && !strcmp(there, "Test.asi") && !strcmp(differ, "Rainbomizer.asi"), "host: only here [%s], only there [%s], not the same [%s]", here, there, differ);
	CoopModDiff(guest, 3, host, 2, here, there, differ, sizeof(here));
	CHECK(!strcmp(here, "Test.asi") && !strcmp(there, ""), "guest: only here [%s], only there [%s]", here, there);
	CHECK(CoopModDiff(host, 2, host, 2, here, there, differ, sizeof(here)), "the same mods differ");
	CHECK(CoopModDiff(host, 0, host, 0, here, there, differ, sizeof(here)), "no mods on either side differ");
	const char *paths[6] = { "data/handling.cfg", "data/default.ide", "data/weapon.dat", "data/ped.dat", "data/object.dat", "models/gta3.dir" };
	uint32 mine[6] = { 1, 2, 3, 4, 5, 6 }, theirs[6] = { 1 ^ 2, 2, 3, 4, 5, 6 };	// COOP_FAKECONTENT: handling.cfg reads as another
	char d[200] = "";
	for(int part = 0; part < 2; part++) CoopContentDiff(theirs + part*3, mine + part*3, 3, paths + part*3, d, sizeof(d));
	CHECK(!strcmp(d, "handling.cfg"), "content: [%s], not handling.cfg", d);
	theirs[5] = 0; d[0] = 0;
	for(int part = 0; part < 2; part++) CoopContentDiff(theirs + part*3, mine + part*3, 3, paths + part*3, d, sizeof(d));
	CHECK(!strcmp(d, "handling.cfg, gta3.dir"), "content: [%s]", d);
	return true;
}

// 7. text_channels_guest, long_text / vc_long_text, text_audience, blips_many, special_slots_guest, pickups_full_list
static bool
TestChunks(void)
{
	CHECK(CoopChunks(0, 4) == 1 && CoopChunks(4, 4) == 1 && CoopChunks(5, 4) == 2 && CoopChunks(8, 4) == 2 && CoopChunks(9, 4) == 3, "text parts");
	CHECK(CoopChunks(32, 32) == 1 && CoopChunks(75, 32) == 3, "blip chunks: III's 32 in one, VC's 75 in three");
	int got = 0;
	for(int c = 0; c < CoopChunks(75, 32); c++) got += CoopChunkLen(60, c, 32);	// blips_many: 60 in use
	CHECK(got == 60 && CoopChunkLen(60, 2, 32) == 0, "60 blips over three chunks: %d sent, the third empty", got);
	for(int n = 0; n <= 9; n++){
		int sum = 0, parts = CoopChunks(n, 4);
		for(int p = 0; p < parts; p++){ int k = CoopChunkLen(n, p, 4); CHECK(k >= 0 && k <= 4, "a part of %d", k); sum += k; }
		CHECK(sum == n, "%d texts sent as %d", n, sum);
	}
	for(int parts = 2; parts <= 3; parts++) for(int round = 0; round < 256; round += 51){	// text_channels_guest: 8 up, two parts; every order, a late copy
		int part; int ps; uint8 rd;
		CoopPartTagRead(CoopPartTag(parts - 1, parts, (uint8)round), part, ps, rd);
		CHECK(part == parts - 1 && ps == parts && rd == round, "part tag round trip");
		uint8 g = 0;
		for(int p = parts - 1; p >= 0; p--){ bool done = CoopPartsComplete(g, p, parts); CHECK(done == (p == 0), "parts %d: complete after part %d is %d", parts, p, (int)done); }
		CHECK(!CoopPartsComplete(g, 1, parts), "a late copy of a part completed the round again");
	}
	CHECK(CoopPartTag(0, 1, 9) == 0, "a list in one packet has no tag");
	uint8 g = 0;
	CHECK(!CoopPartsComplete(g, 0, 2) && !CoopPartsComplete(g, 0, 2) && CoopPartsComplete(g, 1, 2), "a part twice before the other");
	CHECK(!CoopTextForGuest(1) && CoopTextForGuest(0) && CoopTextForGuest(2), "text_audience: host-only not sent, guest-only and both sent");
	return true;
}

static bool
TestTextPack(void)
{
	uint8 slot[256]; uint16 src[300], dst[256];
	for(int len : { 127, 128, 149, 184, 201, 255, 256, 299 }){	// long_text: 1xx characters (LOOK_A, BET_JB); vc_long_text: 149, 184
		for(int i = 0; i < len; i++) src[i] = (uint16)(32 + (i * 7) % 220);
		src[len] = 0;
		int n = CoopTextPack(slot, sizeof(slot), src, 128, 256);
		if(len < 128){ CHECK(n == 0, "a %d-character text packed", len); continue; }
		CHECK(n == (len < 255 ? len : 255), "%d characters packed as %d", len, n);
		int m = CoopTextUnpack(slot, sizeof(slot), dst, 256);
		CHECK(m == n && !memcmp(src, dst, n*2) && dst[m] == 0, "%d characters: %d unpacked, or differ", len, m);
	}
	for(int i = 0; i < 150; i++) src[i] = 'a';
	src[150] = 0; src[70] = 0x401;	// a character over 255: wide
	CHECK(CoopTextPack(slot, sizeof(slot), src, 128, 256) == 0, "a long text with a wide character packed");
	memset(slot, 'x', sizeof(slot));	// hostile: no terminator
	CHECK(CoopTextUnpack(slot, sizeof(slot), dst, 256) == 255 && dst[255] == 0, "an unterminated slot unpacked past its room");
	return true;
}

static bool
TestSpecialSlots(void)
{
	int rot = 0, out[4], seen[21] = {0};
	for(int list = 0; list < 6; list++){	// special_slots_guest: VC's 21 slots, 4 a list, with no peds wearing one: all named within 6 lists
		CoopSpecialPick(nullptr, 0, 21, rot, out);
		for(int k = 0; k < 4; k++){ CHECK(out[k] >= 0 && out[k] < 21, "slot %d", out[k]); seen[out[k]]++; for(int j = 0; j < k; j++) CHECK(out[j] != out[k], "slot %d twice in one list", out[k]); }
	}
	for(int s = 0; s < 21; s++) CHECK(seen[s] >= 1, "slot %d never named in 6 lists", s + 1);
	int peds[5] = { 17, -1, 6, 17, 30 };	// peds wear slots 18 and 7 (and a model past the slots): those first, the rest round
	CoopSpecialPick(peds, 5, 21, rot, out);
	CHECK(out[0] == 17 && out[1] == 6 && out[2] != 17 && out[2] != 6 && out[3] != 17 && out[3] != 6 && out[2] != out[3], "worn slots first: %d %d %d %d", out[0], out[1], out[2], out[3]);
	rot = 0;
	int iii[4] = { 0, 1, 2, 3 };	// III: 4 slots, all worn
	CoopSpecialPick(iii, 4, 4, rot, out);
	CHECK(out[0] == 0 && out[3] == 3 && rot == 0, "III's four slots");
	return true;
}

static bool
TestPickupList(void)
{
	float d2[60];
	for(int i = 0; i < 60; i++) d2[i] = (float)(i % 30) * (float)(i % 30);	// pickups_full_list: 60 listed out to 29 m
	float reach = CoopFullListReach(d2, 60, 10.0f);
	CHECK(fabsf(reach - 19.0f) < 0.01f, "reach %.2f, not 19", reach);
	CHECK(CoopPickupGone(true, reach, 6.0f*6.0f, 90.0f*90.0f, 180.0f), "the uzi 6 m from the host, left out of a full list: not gone");
	CHECK(!CoopPickupGone(true, reach, 25.0f*25.0f, 90.0f*90.0f, 180.0f), "one past the full list's reach called gone");
	CHECK(!CoopPickupGone(true, -1.0f, 1.0f, 1.0f, 180.0f), "a full list with no reach called one gone");
	CHECK(CoopPickupGone(false, -1.0f, 100.0f*100.0f, 300.0f*300.0f, 180.0f), "a list with room: what it left out within 180 m is gone");
	CHECK(!CoopPickupGone(false, -1.0f, 200.0f*200.0f, 190.0f*190.0f, 180.0f), "outside what the host lists called gone");
	return true;
}

// 8. vc_forsale_price, vc_garagewire
static bool
TestWire(void)
{
	for(uint32 v : { 0u, 1u, 65535u, 65536u, 120000u, 0xFFFFFFFFu }){ uint16 lo, hi; CoopSplit32(v, lo, hi); CHECK(CoopJoin32(lo, hi) == v, "%u over the wire came back %u", v, CoopJoin32(lo, hi)); }
	srand(7);
	float worst = 0.0f, worstZ = 0.0f;
	for(int i = 0; i < 2000; i++){	// garages anywhere on the map, every angle, skewed up to 16 m, floors below and above 0
		float a = (rand() % 3600) * 0.1f * 3.14159265f / 180.0f, c1x = (rand() % 4000) - 2000.0f + (rand() % 100) * 0.01f, c1y = (rand() % 4000) - 2000.0f + (rand() % 100) * 0.01f;
		float d1x = cosf(a), d1y = sinf(a), len1 = 3.0f + (rand() % 3000) * 0.01f, w = 3.0f + (rand() % 2000) * 0.01f, slide = i % 3 ? 0.0f : (rand() % 3200) * 0.01f - 16.0f;
		float s2x = -d1y*w + d1x*slide, s2y = d1x*w + d1y*slide, z1 = (rand() % 6000) * 0.01f - 20.0f, z2 = z1 + 2.0f + (rand() % 1000) * 0.01f;
		float box[6]; uint8 pad;
		CoopGarageWire(c1x, c1y, d1x, d1y, len1, s2x, s2y, z1, z2, box, &pad);
		float c[8];
		CHECK(CoopGarageUnwire(box, pad, c), "garage %d off the wire", i);
		float e = fmaxf(fmaxf(fabsf(c[0] - c1x), fabsf(c[1] - c1y)), fmaxf(fmaxf(fabsf(c[3] - (c1x + d1x*len1)), fabsf(c[4] - (c1y + d1y*len1))), fmaxf(fabsf(c[5] - (c1x + s2x)), fabsf(c[6] - (c1y + s2y)))));
		worst = fmaxf(worst, e);
		worstZ = fmaxf(worstZ, fmaxf(fabsf(c[2] - z1), fabsf(c[7] - z2) - 0.13f));
	}
	CHECK(worst < 0.05f, "worst corner error %.3f m (over 5 cm)", worst);
	CHECK(worstZ < 0.05f, "worst height error %.3f m", worstZ);
	float box[6] = { 5, 5, 5, 5, 1, 0 };
	float c[8];
	CHECK(!CoopGarageUnwire(box, 8, c), "a degenerate box rebuilt");
	return true;
}

// 9. desync_ack, seat_blip
static bool
TestTimers(void)
{
	uint32 since = 0; int fired = 0, firstAt = -1;
	for(uint32 t = 1000; t < 13000; t += 16){ if(CoopHeldOver(since, true, t, 5000)){ fired++; if(firstAt < 0) firstAt = (int)(t - 1000); } }	// the host never acks the guest's seat
	CHECK(firstAt > 5000 && firstAt < 5100 && fired == 2, "desync noticed after %d ms, %d times in 12 s", firstAt, fired);
	since = 0;
	for(uint32 t = 1000; t < 13000; t += 16) CHECK(!CoopHeldOver(since, (t / 4000) % 2 == 0, t, 5000), "a mismatch that came and went under 5 s fired at %u", t);
	since = 0;
	CHECK(CoopHeldOver(since, true, 0xFFFFF000u, 5000) == false && CoopHeldOver(since, true, 0x00000300u, 5000) == false && CoopHeldOver(since, true, 0x00000800u, 5000), "across the clock's wrap");
	since = 0;
	uint32 t = 5000;
	CHECK(CoopBlip(since, true, t, 300), "a packet without the seat acted on at once");	// one packet missing
	CHECK(!CoopBlip(since, false, t + 16, 300) && since == 0, "the seat back: blip over");
	CHECK(CoopBlip(since, true, t + 32, 300) && CoopBlip(since, true, t + 300, 300) && !CoopBlip(since, true, t + 340, 300), "a real drop acted on after 300 ms");
	return true;
}

// 10. passenger_with_host_npc2, create_passenger_other_seat, create_passenger_guest_seat (the decision; the seating itself is the engine's)
static bool
TestSeats(void)
{
	const uint32 doors[3] = { 10, 11, 12 };	// stand-ins for RF, LR, RR
	CHECK(CoopSeatOfDoor(10, doors) == 0 && CoopSeatOfDoor(12, doors) == 2 && CoopSeatOfDoor(9, doors) == -1, "door to seat");
	CHECK(CoopDoorOfSeat(1, doors, 99) == 11 && CoopDoorOfSeat(-1, doors, 99) == 99, "seat to door");
	uint8 occ[3] = { 2, 0, 1 };	// the guest in seat 0
	CoopSeatPick p = CoopScriptSeat(0, occ, 3);
	CHECK(p.seat == 1 && p.why == 1, "create_passenger_other_seat: a player's seat asked: %d why %d", p.seat, p.why);
	p = CoopScriptSeat(2, occ, 3);
	CHECK(p.seat == 2 && p.why == 0, "a ped's seat asked: as asked");
	p = CoopScriptSeat(-1, occ, 3);
	CHECK(p.seat == -1 && p.why == 0, "any seat with one free: the engine's own pick");
	uint8 full[3] = { 1, 2, 1 };
	p = CoopScriptSeat(-1, full, 3);
	CHECK(p.seat == 1 && p.why == 2, "create_passenger_guest_seat: none free, a player in one: it is put out (%d why %d)", p.seat, p.why);
	p = CoopScriptSeat(1, full, 3);
	CHECK(p.seat == 1 && p.why == 2, "the player's seat asked, none free: put out");
	uint8 peds[3] = { 1, 1, 1 };
	p = CoopScriptSeat(-1, peds, 3);
	CHECK(p.seat == -1 && p.why == 0, "full of peds: the engine's answer");
	CHECK(CoopScriptSeat(5, occ, 3).why == 0, "a seat past the car's");
	return true;
}

// 11. follower_nearer, script_kill_guest, script_kill_far_guest, taxi_fare_guest_nearer (the decision; the ped's behaviour is the engine's)
static bool
TestNearer(void)
{
	CHECK(CoopGuestNearer(true, 10.0f*10.0f, 30.0f*30.0f), "a nearer guest is the player");
	CHECK(!CoopGuestNearer(true, 30.0f*30.0f, 30.0f*30.0f), "a tie goes to the host");
	CHECK(!CoopGuestNearer(false, 1.0f, 900.0f), "a dead guest or a side mission's owner taken");
	CHECK(CoopFollowLeader(1, 20.0f, 14.0f, 0) == 2 && CoopFollowLeader(1, 20.0f, 16.0f, 0) == 1, "from the host: a clear 5 m");
	CHECK(CoopFollowLeader(2, 14.0f, 20.0f, 0) == 1 && CoopFollowLeader(2, 16.0f, 20.0f, 0) == 2, "from the guest: a clear 5 m");
	CHECK(CoopFollowLeader(1, 1.0f, 50.0f, 2) == 2 && CoopFollowLeader(2, 50.0f, 1.0f, 1) == 1, "one car: its driver leads");
	int leader = 1, flips = 0;
	for(int i = 0; i < 200; i++){ float dh = 10.0f + 2.0f*sinf(i*0.3f), dg = 10.0f + 2.0f*cosf(i*0.3f); int n = CoopFollowLeader(leader, dh, dg, 0); if(n != leader) flips++; leader = n; }	// a pair walking together
	CHECK(flips == 0, "a pair walking together flipped the follower %d times", flips);
	return true;
}

// 12. own_cop_host_wanted, own_cop_guest_dies, own_cop_takeback (the rules; the engine's take-over is the other own_* scenarios')
static bool
TestOwnRules(void)
{
	uint32 zero = 0, t = 10000;
	CHECK(!CoopCalm(2, zero, t) && zero == 0, "wanted is not calm");
	CHECK(!CoopCalm(0, zero, t + 100) && !CoopCalm(0, zero, t + 3000) && CoopCalm(0, zero, t + 3200), "calm after 3 s without stars");
	CHECK(!CoopCalm(1, zero, t + 3300) && zero == 0, "a new star ends the calm");
	CHECK(CoopTakeCop(true, 35.0f, 40.0f, 0, 100.0f) && !CoopTakeCop(true, 45.0f, 40.0f, 0, 100.0f) && !CoopTakeCop(false, 5.0f, 40.0f, 0, 1.0f), "a cop car within 40 m of a wanted guest");
	CHECK(!CoopTakeCop(true, 20.0f, 30.0f, 2, 10.0f) && CoopTakeCop(true, 20.0f, 30.0f, 0, 10.0f), "own_cop_host_wanted: a wanted host nearer keeps it");
	CHECK(!CoopHostNearer(2, 16.0f, 20.0f) && CoopHostNearer(2, 14.0f, 20.0f) && !CoopHostNearer(0, 1.0f, 20.0f), "the host nearer by 5 m, wanted");
	uint32 since = 0;
	CHECK(!CoopHostTakes(since, true, t) && !CoopHostTakes(since, true, t + 1900) && CoopHostTakes(since, true, t + 2100), "own_cop_takeback: the host takes it after 2 s nearer");
	CHECK(!CoopHostTakes(since, false, t + 2200) && since == 0, "no longer nearer: the timer goes");
	CHECK(CoopGiveCopBack(true, 5.0f, false, false) && CoopGiveCopBack(false, 61.0f, false, false) && CoopGiveCopBack(false, 5.0f, true, false) && CoopGiveCopBack(false, 5.0f, false, true), "back when calm, past 60 m, dead 3 s or the host takes it");
	CHECK(!CoopGiveCopBack(false, 59.0f, false, false), "kept while the chase goes on");
	return true;
}

// 13. pickup_first_taker, cash_both_take
static bool
TestPickupTakers(void)
{
	CHECK(CoopLateTake(COOP_TAKE_WEAPON, false, false) == COOP_LATE_TAKEBACK, "pickup_first_taker: the host was first, the guest's uzi goes back");
	CHECK(CoopLateTake(COOP_TAKE_HEALTH, true, false) == COOP_LATE_PASTLIFE, "a take of a past life is not taken back");
	CHECK(CoopLateTake(0, false, true) == COOP_LATE_CASH, "cash_both_take: the cash the guest's game paid comes off the wallet");
	CHECK(CoopLateTake(0, false, false) == COOP_LATE_NOTHING, "nothing judged: nothing");
	CHECK(CoopTakeBack(100.0f, 50.0f, 50.0f) == 50.0f, "health given back");
	CHECK(CoopTakeBack(70.0f, 50.0f, 50.0f) == 50.0f, "damage since stays, never under what it had");
	CHECK(CoopTakeBack(30.0f, 50.0f, 50.0f) == 30.0f, "hurt below what it had: kept");
	CHECK(CoopTakeBackAmmo(90, 60, 30) == 30 && CoopTakeBackAmmo(40, 60, 30) == 30 && CoopTakeBackAmmo(20, 60, 30) == 20, "ammo given back");
	int32 tb[4] = { 0, 2, 0, 0 }, ab[4] = { 0, 30, 0, 0 }, tn[4] = { 0, 2, 0, 0 }, an[4] = { 0, 30, 0, 0 }, gave = -1, before = -1;
	CHECK(CoopWeaponGave(tb, ab, tn, an, 4, 0, &gave, &before) == -1, "nothing gained");
	an[1] = 90;
	CHECK(CoopWeaponGave(tb, ab, tn, an, 4, 0, &gave, &before) == 1 && gave == 60 && before == 30, "ammo for a held weapon: %d over %d", gave, before);
	tn[3] = 5; an[3] = 120; an[1] = 30;
	CHECK(CoopWeaponGave(tb, ab, tn, an, 4, 0, &gave, &before) == 3 && gave == 120 && before == 0, "a new weapon: %d over %d", gave, before);
	tb[3] = 4; ab[3] = 7;
	CHECK(CoopWeaponGave(tb, ab, tn, an, 4, 0, &gave, &before) == 3 && gave == 120 && before == 7, "VC: another of its slot replaced: %d over %d", gave, before);
	return true;
}

// 14. link_drop (the decision after the timeout; the timeout itself is link.cpp's PeerSilent test)
static bool
TestLinkLost(void)
{
	CoopAfterLoss a = CoopLinkLost(true, false, false, false);
	CHECK(a.rehost && !a.rejoin && !a.rehostOnline, "the host hosts again");
	a = CoopLinkLost(true, false, false, true);
	CHECK(a.rehost && a.rehostOnline, "an online host hosts online again");
	a = CoopLinkLost(false, false, true, false);
	CHECK(a.rejoin && !a.rehost, "the guest joins again");
	a = CoopLinkLost(false, false, false, false);
	CHECK(!a.rejoin && !a.rehost, "a guest never in the world does not");
	a = CoopLinkLost(true, true, false, true);
	CHECK(!a.rehost && !a.rehostOnline, "disconnected by the host: no hosting again");
	a = CoopLinkLost(false, true, true, false);
	CHECK(!a.rejoin, "disconnected by the guest: no rejoin");
	return true;
}

// 15. sendlogs: three files through a lossy, reordering link, both ways; each arrives whole; late resends of a finished file change nothing
static bool
TestLogNames(void)
{
	char name[64];
	CoopLogSibling(name, sizeof(name), "C:/Games/My.Game/coop-asi.log", "prev");
	CHECK(!strcmp(name, "C:/Games/My.Game/coop-asi.prev.log"), "prev log: %s", name);
	CoopLogSibling(name, sizeof(name), "C:\\Games\\My.Game\\coop-asi.log", "prev2");
	CHECK(!strcmp(name, "C:\\Games\\My.Game\\coop-asi.prev2.log"), "prev2 log, backslashes: %s", name);
	CoopLogSibling(name, sizeof(name), "dir.d/log", "prev");
	CHECK(!strcmp(name, "dir.d/log.prev"), "a name without a dot: %s", name);
	return true;
}

static bool
TestLogs(void)
{
	const uint32 chunk = 1200;
	for(uint32 seed = 1; seed <= 300; seed++){
		srand(seed);
		uint32 sizes[3] = { (uint32)(rand() % 300000), (uint32)(1 + rand() % 5000), seed % 5 ? (uint32)(rand() % 200000) : 0 };
		std::string files[3];
		for(int f = 0; f < 3; f++){ files[f].resize(sizes[f]); for(uint32 i = 0; i < sizes[f]; i++) files[f][i] = (char)rand(); }
		struct Piece { int due; uint32 id; int file; uint32 total, offset; uint16 len; bool ack; };
		std::vector<Piece> fly;
		CoopLogOut o = { sizes[0], 0, 0, 0 };
		int cur = 0;
		CoopLogIn in = { 0, 0, 0, 0, false };
		std::string got[3]; int saved = 0;
		std::string data;
		const int drop = (int)(seed % 4) * 8;
		bool done = false;
		for(int step = 0; step < 200000 && !done; step++){
			uint32 now = 1000 + step * 16u;
			CoopLogRewind(o, now);
			for(int k = 0; k < 16; k++){ uint32 off; uint16 len = CoopLogNext(o, chunk, off); if(!len) break; if(rand() % 100 >= drop) fly.push_back({ step + 1 + rand() % 6, 77, cur, sizes[cur], off, len, false }); }
			if(sizes[cur] == 0 && o.next == 0 && rand() % 100 >= drop) fly.push_back({ step + 1, 77, cur, 0, 0, 0, false });	// (an empty file: the game sends nothing either; see below)
			for(size_t i = 0; i < fly.size();){
				if(fly[i].due > step){ i++; continue; }
				Piece p = fly[i]; fly.erase(fly.begin() + i);
				if(p.ack){
					if(p.file != cur) continue;
					if(CoopLogAck(o, p.offset, now) == 2){ if(++cur == 3){ done = true; break; } o.size = sizes[cur]; o.acked = o.next = 0; }
					continue;
				}
				int st = CoopLogStart(in, p.id, p.file, p.total, p.offset, 64u*1024*1024);
				if(st < 0) continue;
				if(st == 1) data.assign(p.total, 0);
				uint32 at = in.have;
				int g = CoopLogTake(in, p.offset, p.len);
				if(g & 1) memcpy(&data[at], files[p.file].data() + p.offset, p.len);
				if(g & 2){ got[p.file] = data; saved++; }
				if(rand() % 100 >= drop) fly.push_back({ step + 1 + rand() % 6, p.id, p.file, 0, in.have, 0, true });
			}
		}
		if(sizes[2] == 0) continue;	// the game's sender never sends an empty file's piece (CoopLogNext has none): such a file stalls, as before the extraction
		CHECK(done, "seed %u: the logs never finished (file %d, acked %u of %u)", seed, cur, o.acked, o.size);
		for(int f = 0; f < 3; f++) CHECK(got[f] == files[f], "seed %u: file %d arrived %zu bytes of %u, or differs", seed, f, got[f].size(), sizes[f]);
		CHECK(saved == 3, "seed %u: %d saves", seed, saved);
	}
	CoopLogIn in = { 5, 1, 100, 100, true };
	CHECK(CoopLogStart(in, 5, 0, 100, 0, 1000) == -1, "a late resend of a finished file restarted it");
	CHECK(CoopLogStart(in, 6, 0, 5000, 0, 1000) == -1, "a file over the limit was taken");
	CHECK(CoopLogStart(in, 6, 0, 500, 1200, 1000) == -1, "a new file that does not start at 0 was taken");
	CHECK(CoopLogStart(in, 6, 0, 500, 0, 1000) == 1 && in.have == 0, "a new file");
	CHECK(CoopLogTake(in, 100, 100) == 0 && in.have == 0, "a piece ahead of a gap was taken");
	CHECK(CoopLogFrom(5000, 1000) == 4000 && CoopLogFrom(1000, 1000) == 0 && CoopLogFrom(10, 1000) == 0, "a log over the limit is sent from its last limit's worth, a smaller one whole");
	CoopLogIn big = { 0, 0, 0, 0, false };
	long huge = (long)COOP_LOG_MAX + 12345;
	CHECK(CoopLogStart(big, 7, 0, (uint32)(huge - CoopLogFrom(huge, COOP_LOG_MAX)), 0, COOP_LOG_MAX) == 1, "the tail of a log over the limit is refused by the host");
	return true;
}

// 16. no scenario: the log buffers (M1, M2) and the other side's indexes and handles (M3-M5)
static bool
TestBounds(void)
{
	char buf[32]; int n = 0;
	for(int i = 0; i < 10 && n < 20; i++) n = CoopAppended(n, snprintf(buf + n, sizeof(buf) - n, " piece%d", i), sizeof(buf));
	n = CoopAppended(n, snprintf(buf + n, sizeof(buf) - n, " a tail longer than what is left of the buffer"), sizeof(buf));
	buf[n] = 0;
	CHECK(n == (int)sizeof(buf) - 1 && strlen(buf) == sizeof(buf) - 1, "a full buffer: n %d", n);
	CHECK(CoopAppended(5, 3, 32) == 8, "a piece that fits");
	CHECK(CoopAppended(5, -1, 32) == 5, "an snprintf error adds nothing");
	CHECK(CoopIndexOk(0, 5) && CoopIndexOk(4, 5) && !CoopIndexOk(5, 5) && !CoopIndexOk(-1, 5) && !CoopIndexOk(-2, 5), "an index's bounds");
	CHECK(CoopHandleOk(0x0001, 140) && CoopHandleOk(139 << 8 | 0x7F, 140), "handles inside the pool");
	CHECK(!CoopHandleOk(140 << 8, 140) && !CoopHandleOk(-1, 140) && !CoopHandleOk((int32)0x80000000, 140) && !CoopHandleOk(0x7FFFFFFF, 140), "handles outside the pool");
	for(int seat = 0; seat <= 8; seat++){
		int32 door = 3 | 0x100 | 0x200 | CoopDragSeatBits(seat) | 0x400;
		CHECK(CoopDragSeat(door) == seat && (door & 0xff) == 3 && (door & 0x700) == 0x700, "a drag seat up to a bus's last passenger slot comes back as sent, the door and flags untouched");
	}
	return true;
}

// 17. no scenario: times on the NowMs clock, 0 as never and across the 2^31 and 2^32 wraps
static bool
TestTimes(void)
{
	CHECK(CoopElapsed(1500, 1000) == 500 && CoopElapsed(1000, 1500) == -500, "elapsed both ways");
	CHECK(CoopElapsed(5, 0xFFFFFFFBu) == 10, "elapsed across the 2^32 wrap");
	CHECK(CoopElapsed(0x80000005u, 0x7FFFFFFBu) == 10, "elapsed across 2^31");
	CHECK(!CoopWithin(1000, 0, 5000) && !CoopWithin(0x80000000u, 0, 5000), "0 is never recent");
	CHECK(CoopLongAgo(1000, 0, 5000) && CoopLongAgo(0x80000000u, 0, 5000) && CoopLongAgo(5, 0, 0x7FFFFFFF), "0 is always long ago");
	CHECK(CoopWithin(1100, 1000, 200) && !CoopWithin(1200, 1000, 200) && !CoopWithin(1300, 1000, 200), "within: strictly less than ms");
	CHECK(!CoopLongAgo(1100, 1000, 200) && !CoopLongAgo(1200, 1000, 200) && CoopLongAgo(1201, 1000, 200), "long ago: strictly more than ms");
	CHECK(CoopWithin(50, 0xFFFFFFF0u, 100) && !CoopLongAgo(50, 0xFFFFFFF0u, 100), "recent across the 2^32 wrap");
	CHECK(CoopWithin(0x80000010u, 0x7FFFFFF0u, 100) && CoopLongAgo(0x80000100u, 0x7FFFFFF0u, 100), "across 2^31");
	CHECK(CoopWithin(1000, 2000, 5000) && !CoopLongAgo(1000, 2000, 5000), "a time ahead of now is recent, never long ago");
	uint32 last = 0;
	CHECK(CoopEveryAt(0x80000000u, last, 1000) && last == 0x80000000u, "a throttle fires the first time, even past 2^31");
	CHECK(!CoopEveryAt(0x80000000u + 1000, last, 1000) && last == 0x80000000u, "not again within ms");
	CHECK(CoopEveryAt(0x80000000u + 1001, last, 1000) && last == 0x80000000u + 1001, "again after ms");
	last = 0xFFFFFF00u;
	CHECK(!CoopEveryAt(0x100, last, 1000) && CoopEveryAt(0x400, last, 1000) && last == 0x400, "a throttle across the 2^32 wrap");
	return true;
}

const NetTest rulesTests[] = {
	{ "wanted_accomplice, wanted_same_car: the shared wanted level (CoopShareWanted)", TestWanted },
	{ "taxi_shift_shared, taxi_both_money_once: the shift's total and its registration", TestTaxi },
	{ "guest_dies/busted_late_*: an event from the guest's past life (CoopEventPastLife)", TestPastLife },
	{ "kills_survive_relink: the guest's kill count never falls back", TestKills },
	{ "version_mismatch, join_key, join_key_wrong: the version and the session key", TestVersion },
	{ "mods_differ, content_differs: what differs, named", TestModsContent },
	{ "text_channels_guest, blips_many, text_audience: lists in parts", TestChunks },
	{ "long_text, vc_long_text: long texts one byte a character", TestTextPack },
	{ "special_slots_guest: every special-character slot named in turn", TestSpecialSlots },
	{ "pickups_full_list: a full list's reach", TestPickupList },
	{ "vc_forsale_price, vc_garagewire: 32-bit quantities, garages within 5 cm", TestWire },
	{ "desync_ack, seat_blip: the seat timers", TestTimers },
	{ "create_passenger_*, passenger_with_host_npc2: the seat a passenger gets", TestSeats },
	{ "follower_nearer, script_kill_*, taxi_fare_guest_nearer: the nearer player", TestNearer },
	{ "own_cop_*: the guest's police take and give-back rules", TestOwnRules },
	{ "pickup_first_taker, cash_both_take: a pickup both took", TestPickupTakers },
	{ "link_drop: hosting and joining again after a lost link", TestLinkLost },
	{ "sendlogs: three logs whole through a lossy link (300 seeds)", TestLogs },
	{ "log rotation: the earlier sessions' log names", TestLogNames },
	{ "log buffers, wire indexes and pool handles: never past their end", TestBounds },
	{ "times on the NowMs clock: 0 as never, the 2^31 and 2^32 wraps, the throttle", TestTimes },
};
const int rulesTestCount = sizeof(rulesTests) / sizeof(rulesTests[0]);
