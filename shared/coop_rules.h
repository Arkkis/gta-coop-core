#pragma once
// Co-op decisions on plain values, pulled out of the engine-facing files so tools/nettest can test them alone (the pattern of
// CoopPastLife in coop_channel.h). No engine name here: the game code reads its engine state, calls these and acts on the answer.
// Each one's caller is named.
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "coop_types.h"	// the integer types

// ---------------------------------------------------------------- 1. wanted levels shared between the players (ShareWanted, coop_standin.cpp)
// h/g: the host's and the guest's level now, lastH/lastG: last frame's, same: both in one car (wasSame: last frame), outOfPlay: the guest is
// dead or arrested (its reset is its own). Returns the levels to set and why (one COOP_WANTED_* bit per change made).
enum {
	COOP_WANTED_JOIN = 1,
	COOP_WANTED_CREW_GUEST = 2,
	COOP_WANTED_CREW_HOST = 4,
	COOP_WANTED_ACC_HOST = 8,
	COOP_WANTED_ACC_GUEST = 16
};
struct CoopWantedShare { int h, g, why; };
CoopWantedShare CoopShareWanted(int h, int g, int lastH, int lastG, bool same, bool wasSame, bool outOfPlay);

// ---------------------------------------------------------------- 3. an event from the guest's past life (GuestEventFromPastLife)
// cur: the guest's life now, lifeMin/minAt: the life the host expects next and since when (set when the host busts it), alive: the guest
// is in play. *giveUp: the expected life never came after 3 s alive (the caller logs it and takes cur as the minimum).
bool CoopEventPastLife(uint8 life, uint8 cur, uint8 lifeMin, uint32 minAt, bool alive, uint32 now, bool *giveUp);

// ---------------------------------------------------------------- 4. the guest's kill count (LoadGuestProfile, the misc game part)
// The count shown is a base plus what the host counted this link. The base is the profile's at the first entry and the count shown at each
// later one (the host's count restarts with the link): it never falls back.
inline int32 CoopKillBase(bool firstEntry, int32 profile, int32 shown) { return firstEntry ? profile : shown; }
inline int32 CoopKillsShown(int32 base, int32 thisLink) { return base + thisLink; }

// ---------------------------------------------------------------- 5. the version hash and the session key (MyVersion, Receive)
inline uint32 CoopFnv(uint32 h, uint32 v) { return (h ^ v) * 16777619u; }
// what two games must share to link at all: the game (COOP_GAME_NAME) and the sizes of the checked data files (-1: missing); never 0.
// The protocol is not in it: the handshake agrees on one (CoopProtocolAgree, docs/WIRE.md)
uint32 CoopVersionBase(const char *game, const long *fileSizes, int nFiles);
// the session key per byte, a test's fake version above bit 0, and always odd
uint32 CoopVersionMix(uint32 base, const char *key, uint32 fake);
// why a guest was refused, for both players' screens: the files whose sizes differ, the session key; false (nothing written) when neither does
bool CoopMismatchText(char *out, size_t size, const char *const *files, const long *mine, const long *theirs, int nFiles, bool keyDiffers);

// ---------------------------------------------------------------- 6. mods and data files that differ (ApplyMods, ApplyContent)
struct CoopNamedHash { const char *name; uint32 hash; };
// names into three ", "-lists: mods only here, only there, on both but not the same (names compared without case). True when all match.
bool CoopModDiff(const CoopNamedHash *mine, int m, const CoopNamedHash *theirs, int n, char *onlyHere, char *onlyThere, char *differ,
	size_t size);
void CoopListAdd(char *out, size_t size, const char *name);	// "a" -> "a, b"
// a co-op text for the exe's font: every '~' becomes '-'. The font reads '~' as the start of a token and looks for the closing one without
// stopping at the text's end, so an unpaired one (a mod name cut to its end, "~mySettingsName.ini") made it print whatever memory followed
// and the overrun wrote over the game's render lists (crash under RenderScene). Co-op's own texts use no tokens.
void CoopScreenSafe(char *text);
// the player tag (coop_tag.cpp): how full a bar is (0 to 1, also for a value over its top or a top of 0), the tag's size at a distance
// from the camera (metres), how much of it shows there (1 near, 0: gone), and a player's name with only what every game's font
// draws (letters, digits, - . ' and spaces inside; "~" would start a font code)
float CoopTagFill(int value, int top);
float CoopTagScale(float dist);
float CoopTagFade(float dist);
void CoopTagName(const char *in, char *out, int size);
// content: one part of hashes (count of them, starting at file `first`) against mine; each file that differs adds its base name
int CoopContentDiff(const uint32 *theirs, const uint32 *mine, int count, const char *const *paths, char *differ, size_t size);

// ---------------------------------------------------------------- 7. lists cut into packets, long texts, special-character slots, full pickup lists
// packets a list of total entries needs (at least one)
inline int
CoopChunks(int total, int per)
{
	return total > per ? (total + per - 1) / per : 1;
}
// entries in that packet
inline int
CoopChunkLen(int total, int chunk, int per)
{
	int k = total - chunk*per;
	return k < 0 ? 0 : k > per ? per : k;
}
// TextHeader.pad
inline uint16
CoopPartTag(int part, int parts, uint8 round)
{
	return parts > 1 ? (uint16)(part | parts << 4 | round << 8) : 0;
}
inline void
CoopPartTagRead(uint16 tag, int &part, int &parts, uint8 &round)
{
	part = tag & 15;
	parts = (tag >> 4) & 15;
	round = (uint8)(tag >> 8);
}
// a round arriving in parts: got holds a bit per part (0x80: the round is complete). True once, when the last missing part comes; a late copy
// of a part after that, or any part before the last, is false
bool CoopPartsComplete(uint8 &got, int part, int parts);
// a message tagged for the host alone (1) is not sent
inline bool
CoopTextForGuest(int coopFor, int me = 2)
{
	return coopFor == 0 || coopFor == me;
}
// a text of at least shortLen characters, every one under 256, goes one byte a character into the entry's text slot (room bytes): the packed
// length; 0 when it goes as wide characters (short, or a character over 255). At most wide - 1 characters
int CoopTextPack(uint8 *slot, int room, const uint16 *src, int shortLen, int wide);
int CoopTextUnpack(const uint8 *slot, int room, uint16 *dst, int wide);	// the characters written to dst (terminated)
// a text that ends inside a ~code~ (cut there to fit a packet) ends before that code: the games look for the closing ~ past the text's end
// and on through memory. True when it did
bool CoopTextCloseCodes(uint16 *text);
// where the '~' without a partner is, -1 for none, in the at most `room` characters of a text; length: of the text, room when it has no end there
int CoopTextOpenCode(const uint16 *text, int room, int &length);
// the 4 special-character slots one NPC list names: those its peds wear first (pedSlots: each ped's slot, -1 none), then round all nSlots
// from rot (advanced); no slot twice
void CoopSpecialPick(const int *pedSlots, int nPeds, int nSlots, int &rot, int out[4]);
// a pickup here that the host's list left out is gone there when the host lists its area and, for a cut list (full), when it is inside the
// list's reach: d2 = its squared distance to each player
bool CoopPickupGone(bool full, float reach, float d2Me, float d2Other, float listRange);

// ---------------------------------------------------------------- 8. wire fields
inline void
CoopSplit32(uint32 v, uint16 &lo, uint16 &hi)
{
	lo = (uint16)(v & 0xFFFF);
	hi = (uint16)(v >> 16);
}
inline uint32 CoopJoin32(uint16 lo, uint16 hi) { return lo | (uint32)hi << 16; }
// a parallelogram garage (VC): corner 1, its first side's direction and length, the second side's vector, floor and roof heights, into
// MiscGarage's box[6] and pad, and back to the three corners and two heights the game's AddOne takes. False: a degenerate box
void CoopGarageWire(float c1x, float c1y, float d1x, float d1y, float len1, float s2x, float s2y, float infZ, float supZ, float *box,
	uint8 *pad);
bool CoopGarageUnwire(const float *box, int pad, float out[8]);	// x1 y1 z1 x2 y2 x3 y3 z2

// ---------------------------------------------------------------- 9. timers on a condition
// true once the condition has held over ms (then it starts again: a repeated warning); a false condition resets it (the guest's seat check)
bool CoopHeldOver(uint32 &since, bool cond, uint32 now, int32 ms);
// true while the condition has held under ms: a one-packet blip that is not acted on yet (the guest's seat missing from a packet)
bool CoopBlip(uint32 &since, bool cond, uint32 now, int32 ms);

// ---------------------------------------------------------------- 10. seats
// door <-> passenger slot (doors: the engine's RF, LR, RR door ids): -1 / keep when none matches
int CoopSeatOfDoor(uint32 door, const uint32 doors[3]);
uint32 CoopDoorOfSeat(int seat, const uint32 doors[3], uint32 keep);
// a script ped created as a passenger in seat (-1 any); occ per passenger seat: 0 free, 1 a ped, 2 a player. Returns the seat to use and
// why: 0 as asked, 1 another free seat (the asked one is a player's), 2 that player is put out (no seat free)
struct CoopSeatPick { int seat, why; };
CoopSeatPick CoopScriptSeat(int seat, const uint8 *occ, int n);

// ---------------------------------------------------------------- 11. the nearer player
// a mission ped's "the player" is the guest when it is nearer (squared distances); never with the guest dead or a side mission's owner set
inline bool CoopGuestNearer(bool usable, float d2Guest, float d2Host) { return usable && d2Guest < d2Host; }
// a follower's leader: 1 host, 2 guest. It changes only for a clear 5 m; one car for both players: its driver (sharedDriver 1 host, 2 guest)
int CoopFollowLeader(int leader, float dHost, float dGuest, int sharedDriver);

// ---------------------------------------------------------------- 12. the guest's police (OwnRules)
bool CoopCalm(int wanted, uint32 &zeroSince, uint32 now);	// no wanted level for over 3 s
#define COOP_HOST_NEARER_M 5.0f	// metres the wanted host must be nearer by
#define COOP_GIVE_BACK_FAR_M 60.0f	// metres: whatever the guest took by itself goes back past this
// by 5 m: no ping-pong
inline bool
CoopHostNearer(int hostWanted, float dHost, float dMe)
{
	return hostWanted && dHost + COOP_HOST_NEARER_M < dMe;
}
// the wanted host nearer for over 2 s (since: when it began; reset when not)
bool CoopHostTakes(uint32 &since, bool hostNearer, uint32 now);
inline bool
CoopTakeCop(bool wanted, float d, float reach, int hostWanted, float dHost)
{
	return wanted && d < reach && !(hostWanted && dHost < d);
}
inline bool
CoopGiveCopBack(bool calm, float d, bool goneOrDead, bool hostTakes)
{
	return calm || d > COOP_GIVE_BACK_FAR_M || goneOrDead || hostTakes;
}
// host: a car the guest gives back is left standing: the engine drove it when the guest took it, and no living driver is in it now
inline bool
CoopReleasedUnmanned(bool drivenNow, bool engineDrove)
{
	return engineDrove && !drivenNow;
}

// ---------------------------------------------------------------- 13. a pickup both players took
enum { COOP_LATE_NOTHING, COOP_LATE_TAKEBACK, COOP_LATE_PASTLIFE, COOP_LATE_CASH };
// host: the guest's take of a pickup already gone here. what: what it gave (COOP_TAKE_*, 0 nothing judged)
inline int
CoopLateTake(int what, bool pastLife, bool cash)
{
	return what ? (pastLife ? COOP_LATE_PASTLIFE : COOP_LATE_TAKEBACK) : cash ? COOP_LATE_CASH : COOP_LATE_NOTHING;
}
// guest: what remains when a take is given back: at most what it gave goes, never under what it had before
inline float
CoopTakeBack(float now, float gave, float before)
{
	float a = now - gave, b = now < before ? now : before;
	return a > b ? a : b;
}
inline int32
CoopTakeBackAmmo(int32 now, int32 gave, int32 before)
{
	int32 a = now - gave, b = now < before ? now : before;
	return a > b ? a : b;
}
// guest: what a take gave in weapons, from the slots before and after (the first slot that gained): its slot, -1 none
int CoopWeaponGave(const int32 *typeBefore, const int32 *ammoBefore, const int32 *typeNow, const int32 *ammoNow, int slots, int32 unarmed,
	int32 *gave, int32 *before);

// ---------------------------------------------------------------- 14. the link
// after a lost link (left: this player disconnected): the guest joins again by itself, the host hosts again in 2 s (online when it was)
struct CoopAfterLoss { bool rejoin, rehost, rehostOnline; };
CoopAfterLoss CoopLinkLost(bool isHost, bool left, bool wasGuest, bool wasOnline);

// ---------------------------------------------------------------- 15. log files
// The name of an earlier session's log beside the current one: "dir/coop-asi.log" and "prev" give "dir/coop-asi.prev.log"
// (core/src/main.cpp renames the logs at the start; the previous-session report and the crash watcher read them).
inline void
CoopLogSibling(char *out, size_t size, const char *log, const char *tag)
{
	const char *slash = strrchr(log, '/'), *back = strrchr(log, '\\');
	const char *name = slash > back ? slash : back;
	const char *dot = strrchr(name ? name : log, '.');
	int stem = dot ? (int)(dot - log) : (int)strlen(log);
	snprintf(out, size, "%.*s.%s%s", stem, log, tag, dot ? dot : "");
}

// ---------------------------------------------------------------- 16. log buffers and wire indexes
// a log line built in pieces: n after a piece snprintf said it wrote (its would-be length, or < 0 on error) into a buffer of size bytes; never
// past the buffer's last byte, so buf[n] = 0 and the next snprintf(buf + n, size - n) stay inside it (the mirror seat log, the stuck landing)
inline int
CoopAppended(int n, int wrote, size_t size)
{
	if(wrote > 0) n += wrote;
	return n < (int)size ? n : (int)size - 1;
}
// an index from the other side's word: inside a table of n entries
inline bool CoopIndexOk(int32 i, int32 n) { return (uint32)i < (uint32)n; }
// a pool handle is slot << 8 | its generation
inline int32 CoopHandleSlot(int32 handle) { return handle >> 8; }
// from the other side's word: its slot inside a pool of size slots (the exe's pool lookup does not check)
inline bool CoopHandleOk(int32 handle, int32 size) { return CoopIndexOk(CoopHandleSlot(handle), size); }
// CoopPacket.dragDoor's seat of the host ped the guest's engine pulls out: 0 the driver, 1-8 a passenger slot (a coach's, a bus's), bits 12-15
enum { COOP_DRAG_SEAT_SHIFT = 12, COOP_DRAG_SEAT_MASK = 15 };
inline int32 CoopDragSeatBits(int seat) { return (seat & COOP_DRAG_SEAT_MASK) << COOP_DRAG_SEAT_SHIFT; }
inline int CoopDragSeat(int32 dragDoor) { return (dragDoor >> COOP_DRAG_SEAT_SHIFT) & COOP_DRAG_SEAT_MASK; }

// ---------------------------------------------------------------- 17. times on the NowMs clock (every file; never CTimer's)
// A time is a NowMs value, 0 meaning "never" (NowMs never returns 0). Times are compared as (int32)(a - b): right across the clock's 32-bit
// wrap for spans under 2^31 ms (24.8 days). since 0 is never recent and always long ago.
inline int32 CoopElapsed(uint32 now, uint32 since) { return (int32)(now - since); }
// since is set and less than ms before now
inline bool CoopWithin(uint32 now, uint32 since, int32 ms) { return since && CoopElapsed(now, since) < ms; }
// since is never, or more than ms before now
inline bool CoopLongAgo(uint32 now, uint32 since, int32 ms) { return !since || CoopElapsed(now, since) > ms; }
// a throttle: true the first time (last 0) and then when more than ms passed since the last true, which sets last to now
inline bool
CoopEveryAt(uint32 now, uint32 &last, int32 ms)
{
	if(!CoopLongAgo(now, last, ms)) return false;
	last = now;
	return true;
}

// ---------------------------------------------------------------- 18. lists sent on change (coop_world.cpp)
// a list that goes whole when something in it changed and at its own period (full): when it last went, what it was then (a hash or a count of
// changes), and whether it goes once more, so that one lost packet costs one gap and not a period
struct CoopListGate {
	uint32 at, key;
	bool again;
};
inline bool
CoopListGoes(CoopListGate &g, uint32 key, bool full, uint32 now, int32 gapMs)
{
	bool changed = key != g.key;
	if(!full && (CoopWithin(now, g.at, gapMs) || (!changed && !g.again))) return false;
	g.again = changed;
	g.key = key;
	g.at = now;
	return true;
}
// one entry of a list whose partial form carries only what changed: never sent (at 0) or another look: now; moved, or due its second
// send: entryMs after its last
inline bool
CoopEntryGoes(uint32 now, uint32 at, bool look, bool motion, bool again, int32 entryMs)
{
	return !at || look || ((motion || again) && CoopElapsed(now, at) >= entryMs);
}
// a mission clock as the text packet's sender watches it, each frame: the key changes when it starts, stops (CLOCK_STILL_MS of game time without
// a tick) or jumps (further than twice the time passed), not as it ticks
struct CoopClockWatch {
	int32 val;
	uint32 at, tickAt, turns;
	bool runs;
};
enum { CLOCK_STILL_MS = 150, CLOCK_JUMP_MS = 100 };
inline uint32
CoopClockKey(CoopClockWatch &w, int32 val, uint32 now)
{
	int32 moved = val - w.val, passed = CoopElapsed(now, w.at);
	if(moved){
		if(!w.runs || moved > 2*passed + CLOCK_JUMP_MS || moved < -2*passed - CLOCK_JUMP_MS) w.turns++;
		w.runs = true;
		w.tickAt = now;
	}else if(w.runs && CoopElapsed(now, w.tickAt) >= CLOCK_STILL_MS){
		w.runs = false;
		w.turns++;
	}
	w.val = val;
	w.at = now;
	return w.turns;
}
// ---------------------------------------------------------------- 19. the frame limiter's flag (coop.cpp ApplyFrameCap)
// The exe reads its flag as on or off. ThirteenAG's widescreen fix (its 2026 versions) does the limiting in the exe's place and keeps its
// own rate in the same byte, as a place in its menu's list: 1 is 30 fps, 4 is 60. A plain 1 held a 60 fps game at 30 beside it
enum { LIMITER_30 = 1, LIMITER_60 = 4 };
inline int8
CoopLimiterFlag(int fps)
{
	return fps >= 60 ? LIMITER_60 : LIMITER_30;
}
// ---------------------------------------------------------------- 20. an engine struct kept free of NaN (the game's camera)
// The struct as n 32-bit words: each word that is the FPU's own NaN (either sign) takes its value from good, the struct as it last was
// without one; returns how many did. None: good becomes this one. Only those two bit patterns count, so pointers, handles and
// small negative integers among the floats are left alone.
int CoopMendNaNs(uint32 *words, uint32 *good, int n);
// ---------------------------------------------------------------- 21. a ground height off its line
// z found by a vertical line from one height to another lies between them (5 cm to spare for the FPU's rounding): not when it is NaN,
// endless or metres off
bool CoopHeightOnLine(float z, float from, float to);
// ---------------------------------------------------------------- 22. the chat's key when the ini names none (CCoop::ReadKeys)
// The keys as CCoop::keys holds them. F5 (ZMenu has F6 and F7): a letter would open the chat in the middle of a cheat. When the player's host, join or online
// key is the one the chat has, the chat takes T, and none (0) when T is one of them too: one key never does two things
#define COOP_CHAT_FKEY 5
#define COOP_CHAT_SPARE_KEY 'T'
inline uint8
CoopFreeChatKey(uint8 chat, uint8 host, uint8 join, uint8 online)
{
	if(chat != host && chat != join && chat != online) return chat;
	return COOP_CHAT_SPARE_KEY != host && COOP_CHAT_SPARE_KEY != join && COOP_CHAT_SPARE_KEY != online ? COOP_CHAT_SPARE_KEY : 0;
}
