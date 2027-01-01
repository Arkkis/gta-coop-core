// What the host's script did, replayed on the guest: cutscenes, on-screen text, garages, blips, stats and saves.
#include <algorithm>
#include "coop_internal.h"
#include "coop_multi.h"
#include "Restart.h"
#include "Cranes.h"
#include "MusicManager.h"
#include "Phones.h"
#include "Credits.h"
#include "Rubbish.h"
#include "GenericGameStorage.h"
#include "PCSave.h"
#include "crossplatform.h"
// distances (metres)
#define COOP_SEES_HOST_M 40.0f	// a guest within this of the host sees the host's world (its scene loads are replayed)
#define COOP_SEES_SCENE_M 200.0f	// likewise within this of the scene's own spot
#define COOP_LOCATE_NEAR_M 15.0f	// a script's locate marker counts as the one I stand by within this

static uint32 TextId(uint32 start, const wchar *t);
static void ApplyCut(const CutEv &e);
#ifdef COOP_SCRIPTMOVE_SCENE_M
uint32 sceneFallUntil;	// guest: until then this player is stood on the ground once it has streamed in (ScriptMovesHost's scene move)
#endif
static bool ScriptBlur(int t);
static uint8 hostChecklist[32];	// the guest's copy of the host's checklist (MiscGame.checklist)
static void GuestGameState(const MiscGame &gm);

static uint32
TextId(uint32 start, const wchar *t)
{
	uint32 h = start;
	for(; *t; t++) h = h*31 + *t;
	return h | 1;
}

// A text of 128 characters or more (19 of the English script texts, twice that in French, German and Spanish; the longest 201) was cut on
// the guest. The entry keeps its size: such a text goes as bytes, two to a slot (255 characters), when every character fits one (pad 1).
#define COOP_TEXT_WIDE 256
static void
TextOut(TextEntry &e, const wchar *src)
{
	int len = CoopTextPack((uint8*)e.text, (int)sizeof(e.text), src, COOP_TEXT_LEN, COOP_TEXT_WIDE);
	if(!len){
		CMessages::WideStringCopy(e.text, (wchar*)src, COOP_TEXT_LEN);
		e.text[COOP_TEXT_LEN-1] = 0;
		return;
	}
	e.pad = 1;
	static uint32 said;
	if(coopAudit && CoopEvery(said, 5000)){
		printf("[COOP] long text (%d characters) sent packed\n", len);
	}
}

static void
TextIn(const TextEntry &e, wchar *dst)
{
	if(e.pad != 1){
		int i = 0;
		for(; i < COOP_TEXT_LEN - 1 && e.text[i]; i++) dst[i] = e.text[i];
		dst[i] = 0;
		return;
	}
	int i = CoopTextUnpack((const uint8*)e.text, (int)sizeof(e.text), dst, COOP_TEXT_WIDE);
	static uint32 said;
	// always on
	if(CoopEvery(said, 5000)){
		printf("[COOP] long text from the host: %d characters\n", i);
	}
}

// host: the message the guest is shown of a slot: the engine's when it is for the guest, or its own taxi job's (whichever came last); nil none
static tMessage *
GuestMessage(tMessage &shared, tMessage &own, uint32 now)
{
	auto live = [&](tMessage &m){
		return m.m_pText && (int32)(m.m_nTime - (now - m.m_nStartTime)) > 0;
	};
	bool a = live(shared) && CoopTextForGuest(shared.m_nCoopFor, 2 + CoopMultiCur()), b = live(own);
	if(a && b) return (int32)(own.m_nStartTime - shared.m_nStartTime) >= 0 ? &own : &shared;
	return b ? &own : a ? &shared : nil;
}

// host: the big messages meant for the guest, one entry per style still showing; returns the entries now in ent
static int
AddBigTexts(TextEntry *ent, int n, uint32 now)
{
	for(int i = 0; i < NUMBIGMESSAGES && n < COOP_TEXT_CHANNELS; i++){
		// (not the host's own: its WASTED, a cheat, its stunt)
		tMessage *shown = GuestMessage(CMessages::BIGMessages[i].m_Stack[0], host.link.guestBig[i].m_Stack[0], now);
		if(!shown) continue;
		tMessage &m = *shown;
		TextEntry &e = ent[n++];
		memset(&e, 0, sizeof(e));
		e.kind = TEXTK_BIG;
		e.style = i;
		e.flag = m.m_nFlag;
		e.remain = (int32)(m.m_nTime - (now - m.m_nStartTime));
		memcpy(e.num, m.m_nNumber, sizeof(e.num));
		TextOut(e, m.m_pText);
		e.id = TextId(m.m_nStartTime, e.text);
	}
	return n;
}

// host: the small message meant for the guest, or the guest's own line the host holds for it; returns the entries now in ent
static int
AddSmallText(TextEntry *ent, int n, uint32 now)
{
	tMessage *shown = GuestMessage(CMessages::BriefMessages[0], host.link.guestBrief[0], now);
	if(shown && n < COOP_TEXT_CHANNELS){
		tMessage &b = *shown;
		TextEntry &e = ent[n++];
		memset(&e, 0, sizeof(e));
		e.kind = TEXTK_SMALL;
		e.flag = b.m_nFlag;
		e.remain = (int32)(b.m_nTime - (now - b.m_nStartTime));
		memcpy(e.num, b.m_nNumber, sizeof(e.num));
		if(b.m_pString){
			CMessages::WideStringCopy(e.str, b.m_pString, COOP_TEXT_STR);
			e.str[COOP_TEXT_STR-1] = 0;
		}
		TextOut(e, b.m_pText);
		e.id = TextId(b.m_nStartTime, e.text);
	// the slot holds the host's own line: the guest's
	}else if(host.guestNow.text && (int32)(host.guestNow.start + host.guestNow.time - now) > 0 && n < COOP_TEXT_CHANNELS){
		TextEntry &e = ent[n++];
		memset(&e, 0, sizeof(e));
		e.kind = TEXTK_SMALL;
		e.flag = host.guestNow.flag;
		e.remain = host.guestNow.start + host.guestNow.time - now;
		memset(e.num, 0xFF, sizeof(e.num));
		TextOut(e, (wchar*)host.guestNow.text);
		e.id = TextId(host.guestNow.start, e.text);
	}
	return n;
}

// host: the help text the host shows (not its own), unexpanded; returns the entries now in ent
static int
AddHelpText(TextEntry *ent, int n)
{
	auto &own = host.link.guestHelp;
	enum { GUEST_HELP_MS = 10000 };	// the guest's screen ends it before
	if(own.at && (int32)(NowMs() - own.at) > GUEST_HELP_MS) own.at = 0;
	if(own.at && n < COOP_TEXT_CHANNELS){
		TextEntry &e = ent[n++];
		memset(&e, 0, sizeof(e));
		e.kind = TEXTK_HELP;
		e.quick = own.quick;
		TextOut(e, own.text);
		e.id = TextId(own.seq, e.text);
	}else if(CHud::m_HelpMessage[0] && CoopTextForGuest(CHud::m_HelpFor, 2 + CoopMultiCur()) && n < COOP_TEXT_CHANNELS){
		TextEntry &e = ent[n++];
		memset(&e, 0, sizeof(e));
		// flag: it stays until cleared
		e.kind = TEXTK_HELP;
		e.quick = CHud::m_HelpMessageQuick;
		e.flag = COOP_HELP_FOREVER;
		TextOut(e, CHud::m_HelpMessageRaw);	// unexpanded: the guest names its own keys or buttons
		e.id = TextId(CHud::m_HelpSeq, e.text);
	}
	return n;
}

// host: a garage's message to the guest customer (CGarages::TriggerMessage, drawn by the guest); returns the entries now in ent
static int
AddGarageText(TextEntry *ent, int n, uint32 now)
{
	if(host.garageMsg.start && (int32)(host.garageMsg.start + host.garageMsg.time - now) > 0 && n < COOP_TEXT_CHANNELS){
		TextEntry &e = ent[n++];
		memset(&e, 0, sizeof(e));
		e.kind = TEXTK_GARAGE;
		e.remain = host.garageMsg.start + host.garageMsg.time - now;
		e.num[0] = host.garageMsg.n1;
		e.num[1] = host.garageMsg.n2;
		AsciiToUnicode(host.garageMsg.key, e.text);
		e.id = TextId(host.garageMsg.start, e.text);
	}
	return n;
}

#ifndef COOP_COUNTER_LOOK	// what a counter looks like, in 16 bits: its type here; San Andreas adds its colour
#define COOP_COUNTER_LOOK(c) (c).m_nType
#define COOP_COUNTER_LOOK_SET(c, v) ((c).m_nType = (v))
#endif

// host: the text header: the mission timer and counters (the guest's taxi job's from the second side context)
static void
FillTextHeader(TextHeader &h)
{
	memset(&h, 0, sizeof(h));
	WireHead(h.head, COOP_TEXT_MAGIC);
	// the host's own taxi job's clock and fares stay here: sent, the guest's game ticked its last seconds aloud with nothing on screen
	if(CCoop::SideOwner() == 0 && CCoop::SideTimerPrivate() && !CCoop::GuestSideInBank()){
		h.timerDisabled = 1;
		return;
	}
	bool guestJob = CCoop::GuestSideInBank();	// the guest's taxi job is the second one: its timer and counter are in the second context
	if(guestJob) CCoop::SwapSideContexts();
	auto &t = COOP_ONSCN_CLOCK;	// (VC splits III's one entry into clocks and counters; the first of each)
	auto &tc = COOP_ONSCN_COUNTER;
	h.timerOff = t.COOP_CLOCK_OFF;
	h.counterOff = tc.m_nCounterOffset;
	h.timerVal = t.COOP_CLOCK_OFF ? *CTheScripts::GetPointerToScriptVariable(t.COOP_CLOCK_OFF) : 0;
	h.counterVal = tc.m_nCounterOffset
		? GameGuestCounter(tc.m_nCounterOffset, *CTheScripts::GetPointerToScriptVariable(tc.m_nCounterOffset)) : 0;
	h.counterType = COOP_COUNTER_LOOK(tc);
	h.timerDisabled = CUserDisplay::OnscnTimer.m_bDisabled;
	memcpy(h.timerText, t.COOP_CLOCK_TEXT, 10);
	memcpy(h.counterText, tc.m_aCounterText, 10);
	for(int i = 0; i < COOP_ONSCN_MORE && i < ARRAY_SIZE(h.more); i++){
		auto &c = COOP_ONSCN_COUNTER_N(i);
		h.more[i].off = c.m_nCounterOffset;
		h.more[i].val = c.m_nCounterOffset ? *CTheScripts::GetPointerToScriptVariable(c.m_nCounterOffset) : 0;
		h.more[i].type = COOP_COUNTER_LOOK(c);
		memcpy(h.more[i].text, c.m_aCounterText, 10);
	}
	if(guestJob) CCoop::SwapSideContexts();
}

static uint32
Fnv(const void *p, int n)
{
	uint32 h = 2166136261u;
	for(int i = 0; i < n; i++) h = (h ^ ((const uint8*)p)[i])*16777619u;
	return h;
}

// host: what of the header is sent on a change: the counters, which clock shows, and that clock starting, stopping or jumping (it ticks on
// the guest by itself)
static uint32
TextHeaderKey(const TextHeader &h)
{
	uint32 key = Fnv(&h.timerOff, offsetof(TextHeader, timerVal) - offsetof(TextHeader, timerOff));
	key = CoopFnv(key, Fnv(&h.counterVal, sizeof(h) - offsetof(TextHeader, counterVal)));
	return CoopFnv(key, CoopClockKey(host.link.textClock, h.timerOff ? h.timerVal : 0, CTimer::GetTimeInMilliseconds()));
}

// full false (each frame between the full sends): only when a text came or went or a counter changed, so a title shown for a moment (the contact's, cleared by
// the mission's opening cutscene within the period) still reaches the guest, and its clearing at the same time
void
SendText(bool full)
{
	if(!HavePeer()) return;
	// every channel up: four a packet (else the 5th to 9th would go nowhere and count as cleared on the guest)
	TextEntry ent[COOP_TEXT_CHANNELS];
	int n = 0;
	uint32 now = CTimer::GetTimeInMilliseconds();
	n = AddBigTexts(ent, n, now);
	n = AddSmallText(ent, n, now);
	n = AddHelpText(ent, n);
	n = AddGarageText(ent, n, now);
	uint32 key = (uint32)n;
	for(int i = 0; i < n; i++) key = key*31u + ent[i].id + ent[i].kind;
	TextHeader h;
	FillTextHeader(h);
	bool textChanged = key != host.link.textKeyOut;
	if(!CoopListGoes(host.link.textHeaderGate, TextHeaderKey(h), full || textChanged, NowMs(), COOP_LIST_GAP_MS)) return;
	host.link.textKeyOut = key;
	// four entries are 1468 bytes: a 1400-byte buffer would overrun into the statics after it
	static uint8 out[sizeof(TextHeader) + COOP_TEXT_MAX*sizeof(TextEntry)];
	// the parts: as many entries each as fit one datagram of the wire limit, at most COOP_TEXT_MAX, at least one; all counted before the first
	// goes (each part's tag names how many there are)
	int partFirst[COOP_TEXT_CHANNELS + 1];
	int parts = 0;
	for(int first = 0; first < n || !parts;){
		int most = Min(n - first, COOP_TEXT_MAX);
		h.n = most;
		memcpy(out, &h, sizeof(h));
		memcpy(out + sizeof(h), ent + first, most*sizeof(TextEntry));
		partFirst[parts++] = first;
		first += Max(Min(most, 1), WireFitCount(out, sizeof(h), sizeof(TextEntry), most));
		if(!n) break;
	}
	partFirst[parts] = n;
	uint8 round = ++host.link.textRoundOut;
	if(parts > 1){
		static uint32 said;
		// always on
		if(CoopEvery(said, 5000)){
			printf("[COOP] %d texts up: sent in %d parts\n", n, parts);
		}
	}
	for(int p = 0; p < parts; p++){
		int first = partFirst[p], k = partFirst[p + 1] - first;
		h.n = k;
		h.pad = CoopPartTag(p, parts, round);
		memcpy(out, &h, sizeof(h));
		memcpy(out + sizeof(h), ent + first, k*sizeof(TextEntry));
		Out(out, sizeof(h) + k*sizeof(TextEntry));
	}
}

// the guest's text channels: 0 the small messages, 1.. one per big-message style, then help and garage
enum {
	TEXT_CH_HELP = 7,
	TEXT_CH_GARAGE = 8
};

// guest: the host's mission timer and counters into this game's on-screen display; false = an offset outside the script globals
static bool
TakeHostCounters(const TextHeader &h)
{
#ifdef CoopOwnClock
	if(CoopOwnClock()) return true;	// a mission this player runs in its own game shows its own
#endif
	auto &t = COOP_ONSCN_CLOCK;
	auto &tc = COOP_ONSCN_COUNTER;
	int32 vars = CTheScripts::GetSizeOfVariableSpace();	// script globals only (GetPointerToScriptVariable asserts)
	if((h.timerOff && (h.timerOff < 8 || (int32)h.timerOff + 4 > vars))
		|| (h.counterOff && (h.counterOff < 8 || (int32)h.counterOff + 4 > vars)))
		return false;
	if(t.COOP_CLOCK_OFF != h.timerOff || tc.m_nCounterOffset != h.counterOff)
		printf("[COOP] mission timer %u counter %u from host\n", h.timerOff, h.counterOff);
	t.COOP_CLOCK_OFF = h.timerOff;
	tc.m_nCounterOffset = h.counterOff;
	if(h.timerOff) *CTheScripts::GetPointerToScriptVariable(h.timerOff) = h.timerVal;
	if(h.counterOff) *CTheScripts::GetPointerToScriptVariable(h.counterOff) = h.counterVal;
	COOP_COUNTER_LOOK_SET(tc, h.counterType);
	memcpy(t.COOP_CLOCK_TEXT, h.timerText, 10);
	memcpy(tc.m_aCounterText, h.counterText, 10);
	t.COOP_CLOCK_TEXT[9] = tc.m_aCounterText[9] = 0;
	// (a job that shows this player its own numbers there writes them itself)
	if(!CoopOwnCounters()) for(int i = 0; i < COOP_ONSCN_MORE && i < ARRAY_SIZE(h.more); i++){
		auto &c = COOP_ONSCN_COUNTER_N(i);
		if(h.more[i].off && (h.more[i].off < 8 || (int32)h.more[i].off + 4 > vars)) continue;
		if(c.m_nCounterOffset != h.more[i].off) printf("[COOP] mission counter %d at %u from host\n", i + 2, h.more[i].off);
		c.m_nCounterOffset = h.more[i].off;
		if(h.more[i].off) *CTheScripts::GetPointerToScriptVariable(h.more[i].off) = h.more[i].val;
		COOP_COUNTER_LOOK_SET(c, h.more[i].type);
		memcpy(c.m_aCounterText, h.more[i].text, 10);
		c.m_aCounterText[9] = 0;
	}
	CUserDisplay::OnscnTimer.m_bDisabled = h.timerDisabled != 0;
	return true;
}

// guest: shows one new text of the host's on its channel; keep and keepStr are the channel's buffers (the message tables keep pointers to them).
// A kind that is neither small, big nor garage shows as help.
static void
ShowHostText(TextEntry &e, int ch, wchar *keep, wchar *keepStr)
{
	if(e.kind == TEXTK_SMALL){
		CMessages::ClearSmallMessagesOnly();
		if(e.str[0]){
			CMessages::WideStringCopy(keepStr, e.str, COOP_TEXT_STR);
			CMessages::AddMessageWithString(keep, e.remain, e.flag, keepStr);
		}
		else CMessages::AddMessageWithNumber(keep, e.remain, e.flag, e.num[0], e.num[1], e.num[2], e.num[3], e.num[4], e.num[5]);
	}else if(e.kind == TEXTK_BIG){
		CMessages::AddBigMessageWithNumber(keep, e.remain, ch - 1, e.num[0], e.num[1], e.num[2], e.num[3], e.num[4], e.num[5]);
	}else if(e.kind == TEXTK_GARAGE){	// a garage's message to this guest, drawn as the garage would
		char key[8];
		int k = 0;
		for(; k < 7 && e.text[k]; k++) key[k] = (char)e.text[k];
		key[k] = 0;
		CGarages::TriggerMessage(key, e.num[0], Max(e.remain, 1), e.num[1]);
		printf("[COOP] garage message %s from the host\n", key);
	}else
		COOP_SET_HELP(keep, e.quick, e.flag != 0);
	if(coopAudit)
		printf("[COOP] text from host: kind %d style %d remain %d string %d\n", e.kind, e.style, e.remain, (int)(e.str[0] != 0));
}

// guest: the big message of this style held in buf taken off its stack; the one under it shows from now
static void
ClearBigFrom(int style, const wchar *buf)
{
	if(style < 0 || style >= NUMBIGMESSAGES) return;
	tMessage *st = CMessages::BIGMessages[style].m_Stack;
	const int depth = (int)ARRAY_SIZE(CMessages::BIGMessages[style].m_Stack);
	for(int i = 0; i < depth; i++){
		if(st[i].m_pText != buf) continue;
		for(int j = i; j + 1 < depth; j++) st[j] = st[j + 1];
		memset(&st[depth - 1], 0, sizeof(tMessage));
		if(i == 0 && st[0].m_pText) st[0].m_nStartTime = CTimer::GetTimeInMilliseconds();
		return;
	}
}

// guest: the texts gone on the host are cleared here too (a garage message ends by itself); keep is the channels' buffers
static void
ClearGoneTexts(const bool *present, uint32 *shownId, wchar (*keep)[COOP_TEXT_WIDE])
{
	for(int ch = 0; ch < COOP_TEXT_CHANNELS; ch++)	// gone on the host: forget it so the same text shows again next time
		if(!present[ch] && shownId[ch]){
			// a garage message ends by itself
			if(ch == TEXT_CH_GARAGE){
				shownId[ch] = 0;
				continue;
			}
			if(ch == 0) CMessages::ClearSmallMessagesOnly();
			// CLEAR_THIS_BIG_PRINT, by the channel's buffer (the exe's call left the title of a mission's opening up its full time)
			else if(ch < TEXT_CH_HELP){
				ClearBigFrom(ch - 1, keep[ch]);
				printf("[COOP] big text %d cleared on the host: cleared here too\n", ch);
			}
			// CLEAR_HELP
			else{
				CHud::SetHelpMessage(nil, false);
				printf("[COOP] help text cleared on the host: cleared here too\n");
			}
			shownId[ch] = 0;
		}
}

void
HandleTextPacket(const uint8 *buf, int n)
{
	TextHeader h;
	memcpy(&h, buf, sizeof(h));
	if(n != (int)(sizeof(h) + h.n*sizeof(TextEntry)) || h.n > COOP_TEXT_MAX || !guest.guestActive) return;
	if(!TakeHostCounters(h)) return;
	uint32 *shownId = guest.link.shownTextId;	// small, big 0-5, help, garage
	static wchar keep[COOP_TEXT_CHANNELS][COOP_TEXT_WIDE];	// the message tables keep pointers (process-wide for that)
	static wchar keepStr[COOP_TEXT_CHANNELS][COOP_TEXT_STR];
	bool present[COOP_TEXT_CHANNELS] = {0};
	// a list in several packets: what is gone is known once every part of its round came
	int part, parts;
	uint8 tagRound;
	CoopPartTagRead(h.pad, part, parts, tagRound);
	if(parts > 1){
		if(part >= parts) return;
		uint16 round = tagRound + 1;
		if(guest.link.textRound != round){
			guest.link.textRound = round;
			guest.link.textGot = 0;
			memset(guest.link.textPresent, 0, sizeof(guest.link.textPresent));
		}
	}
	for(int i = 0; i < h.n; i++){
		TextEntry e;
		memcpy(&e, buf + sizeof(h) + i*sizeof(TextEntry), sizeof(e));
		if(e.pad != 1) e.text[COOP_TEXT_LEN-1] = 0;
		int ch = e.kind == TEXTK_SMALL ? 0 : e.kind == TEXTK_BIG ? 1 + Min((int)e.style, NUMBIGMESSAGES-1) : e.kind == TEXTK_HELP ? TEXT_CH_HELP : TEXT_CH_GARAGE;
		present[ch] = true;
		if(parts > 1) guest.link.textPresent[ch] = true;
		if(shownId[ch] == e.id) continue;
		shownId[ch] = e.id;
		TextIn(e, keep[ch]);
		e.str[COOP_TEXT_STR-1] = 0;
		bool cut = CoopTextCloseCodes((uint16*)keep[ch]), cutStr = CoopTextCloseCodes((uint16*)e.str);
		if(cut || cutStr) printf("[COOP] a text from the host ended inside a ~code~: shown without it\n");
		ShowHostText(e, ch, keep[ch], keepStr[ch]);
	}
	if(parts > 1){
		if(!CoopPartsComplete(guest.link.textGot, part, parts)) return;	// (or a late copy of a part of a round already complete)
		memcpy(present, guest.link.textPresent, sizeof(present));
		if(coopAudit) printf("[COOP] text list of %d parts complete\n", parts);
	}
	ClearGoneTexts(present, shownId, keep);
}

// the five proofs a script gave a car, as bits: bullet 1, fire 2, explosion 4, collision 8, melee 16
static void
SetCarProofs(CVehicle *v, int proofs)
{
	v->bBulletProof = (proofs & 1) != 0;
	v->bFireProof = (proofs & 2) != 0;
	v->bExplosionProof = (proofs & 4) != 0;
	v->bCollisionProof = (proofs & 8) != 0;
	v->bMeleeProof = (proofs & 16) != 0;
}

// a watchdog: true once `stuck` has held for more than `ms` (and `since` starts over); a frame without it resets `since`
static bool
StuckFor(bool stuck, uint32 &since, int32 ms)
{
	if(!stuck){
		since = 0;
		return false;
	}
	if(!since){
		since = NowMs();
		return false;
	}
	if(CoopElapsed(NowMs(), since) <= ms) return false;
	since = 0;
	return true;
}

// a hospital's or police station's restart point on the wire (x, y, z, heading) and back
static void
PackRestartPoint(float *wire, const CVector &point, float heading)
{
	PackVec(wire, point);
	wire[3] = heading;
}

static void
TakeRestartPoint(const float *wire, CVector &point, float &heading)
{
	point = WireVec(wire);
	heading = wire[3];
}

// the player's clump gone and another model of the outfit `name` asked for in a special-model slot (the avatar shows the same undress)
static void
UndressPlayer(CPed *player, int slot, const char *name)
{
	player->DeleteRwObject();
	CCoop::AvatarUndress();
	CStreaming::RequestSpecialModel(slot, name, STREAMFLAGS_DEPENDENCY | STREAMFLAGS_SCRIPTOWNED);
	CWorld::Remove(player);
}

// a script's 8-character name in lower case, as the engine's files and models are named
static void
LowerName(char *name)
{
	for(int i = 0; i < 8; i++) name[i] = tolower(name[i]);
}

// everything requested so far loaded now, with the game clock held (a long load must not run the world on)
static void
LoadModelsNow(void)
{
	CTimer::Stop();
	CStreaming::LoadAllRequestedModels(false);
	CTimer::Update();
}

// guest: the host's script undressed my player (CUT_UNDRESS_CHAR) and has not dressed it yet: a link lost between the two dresses it here
static bool guestUndressed;
// my player in the model its slot now holds, back in the world (the host's DRESS_CHAR, or a link lost before it)
static void
DressGuestPlayer(CPed *pl)
{
	guestUndressed = false;
	int mi = pl->GetModelIndex();
	// the host's script waited for it
	if(!CStreaming::HasModelLoaded(mi)) LoadModelsNow();
	if(!CModelInfo::GetModelInfo(mi)->GetRwObject()) return;
	pl->m_modelIndex = -1;
	pl->SetModelIndex(mi);
	// on foot it starts idle, as the engine's own dress leaves it: a fall or get-up under way lost its anim (and the callback that ends it)
	// with the old clump, and a player left in that state never gets its controls back
	if(!pl->bInVehicle){
		pl->m_nPedState = COOP_PED_IDLE;
		pl->m_nLastPedState = COOP_PED_NONE;
		pl->m_objective = (eObjective)0;
		pl->m_prevObjective = (eObjective)0;
		pl->m_nWaitState = (eWaitState)0;
	}
	CWorld::Add(pl);
	GiveSitAnim(pl);	// dressed again in a seat
}

// a weapon's model loaded and kept when it is not (an unloaded one crashes AddWeaponModel)
static void
LoadWeaponModel(int model)
{
	if(model <= 0 || CStreaming::HasModelLoaded(model)) return;
	CStreaming::RequestModel(model, STREAMFLAGS_DONT_REMOVE);
	CStreaming::LoadAllRequestedModels(false);
}

static CutEv cutRing[COOP_CUT_RING];
int cutOnlyFor;
static uint8 cutFor[COOP_CUT_RING];	// the one guest it is for: its context + 1, 0 every guest
static uint32 cutTime[COOP_CUT_RING], cutSeq, cutClearSeq, cutLoadSeq;
// the guest's ack last logged as fallen behind the ring (once per stall)
static uint32 cutWrapLogged;
static uint16 cutSession;
static struct {
	int32 id;
	CObject *obj;
	int32 objRef;	// obj's handle (the engine deletes cutscene objects)
} cutMap[32];
static struct { int32 id; cAudioScriptObject *obj; } soundMap[16];
static bool wroteHostMission;	// the host's on-a-mission flag was written into this game's script space
// guest: the host camera's letterbox as its last state packet had it (the camera's own state: the host's bars can go off without a
// SWITCH_WIDESCREEN, by its cutscene's end, a load). This game's own cutscene end (its clear) or an off and on in one camera step
// (SetWideScreenOff only asks CCamera::Process to switch it off) took the letterbox, and with it the hidden HUD, off in the host's scene.
// barsFromHost: the bars on here are the host's (its event or the keeping below), so they go when the host's go; the guest's own
// scenes are never switched off
static bool hostLetterbox, barsFromHost;
// the host's last SWITCH_WIDESCREEN: its packets trail it (the camera's off waits for its next step), so they are not read for a while
static uint32 letterboxEventAt;
void GuestHostLetterbox(bool on) { hostLetterbox = on; }

// the guest's held START_CUTSCENE (a start replayed before the cutscene's data had loaded, e.g. its models still streaming): the
// exe would drop the start for ever; held here, it starts once the data has loaded
static CutEv pendingCutStart;
static uint8 gameJoin[sizeof(MiscGame)];	// MiscGame's halves as they came (ApplyGameHalf); a new link waits for both again
static bool gameHalf[2];
static bool guestCamFromHost;	// the camera here is the host's scripted one, replayed (CutCameraEvent), not a shop's or garage's of mine
static uint32 pendingCutStartAt;
// guest: the host's looping sounds, mission flag and HUD timer stay behind otherwise (restart: the engine destroyed the
void
GuestScriptLinkLost(bool restart)
{	// sound objects already: only forgotten, they were deleted a second time and filled the 16 slots)
	hostLetterbox = barsFromHost = false;
	guestCamFromHost = false;
	gameHalf[0] = gameHalf[1] = false;	// the old host's half would apply with the new one's
	pendingCutStart.type = 0;
	pendingCutStartAt = 0;
	for(int i = 0; i < (int)ARRAY_SIZE(soundMap); i++){
		if(soundMap[i].obj && !restart){
			DMAudio.DestroyLoopingScriptObject(soundMap[i].obj->AudioEntity);
			delete soundMap[i].obj;
		}
		soundMap[i].obj = nil;
	}
	ClearMirrorFx(!restart);
	if(guestUndressed && FindPlayerPed()){
		printf("[COOP] link lost between the host's undress and dress: my player dressed again\n");
		DressGuestPlayer(FindPlayerPed());
	}
	guestUndressed = false;
	// the host's script hid me: nothing here would show me again
	if(CCoop::playerHidden){
		CCoop::playerHidden = false;
		if(CPlayerPed *me = FindPlayerPed()) me->bIsVisible = true;
	}
	GameScriptLinkLost();
	if(restart){
		wroteHostMission = false;
		return;
	}
	{	// what the host's script left on this game, which its own script never undoes: a scene's lock and safety (event 9: the guest stayed
		// frozen and invulnerable alone in its world), the letterbox, the replayed player flags (back to this game's own), rubbish, music, credits
		CPlayerInfo &pi = CWorld::Players[CWorld::PlayerInFocus];
		CPad::GetPad(0)->SetEnablePlayerControls(PLAYERCONTROL_CUTSCENE);
		CPad::GetPad(0)->SetEnablePlayerControls(COOP_PLAYERCONTROL_SAFE);	// (the host's hold, also taken off by the link loss after this)
		CPad::GetPad(0)->bApplyBrakes = false;	// a script's brakes (event 70) or the hold's
		if(pi.m_pPed) pi.MakePlayerSafe(false);
		TheCamera.SetWideScreenOff();
		if(TheCamera.GetScreenFadeStatus() != FADE_0) TheCamera.Fade(0.5f, FADE_IN);	// the host's fade-out: nothing here would lift it
		if(guest.ownFlagsKept){
			pi.m_bInfiniteSprint = guest.ownSprint;
			pi.m_bGetOutOfJailFree = guest.ownJailFree;
			pi.m_bGetOutOfHospitalFree = guest.ownHospitalFree;
			guest.ownFlagsKept = false;
		}
		CRubbish::SetVisibility(true);
		TheCamera.m_bIgnoreFadingStuffForMusic = false;
		CCredits::Stop();
		DMAudio.ChangeMusicMode(MUSICMODE_GAME);
		if(CDarkel::FrenzyOnGoing()) CDarkel::ResetOnPlayerDeath();
		// always on
		printf("[COOP] link lost: the host's scene lock, letterbox and script flags taken off this game (controls disabled 0x%x, safe %d)\n",
			(unsigned)CPad::GetPad(0)->DisablePlayerControls, pi.m_pPed ? (int)!pi.m_pPed->m_bCanBeDamaged : -1);
	}
	// this game's own script ran on
	if(wroteHostMission && CTheScripts::OnAMissionFlag){
		*(int32*)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = 0;
		printf("[COOP] link lost: the host's on-a-mission flag taken off\n");
	}
	wroteHostMission = false;	// with ONMISSION 1: no trigger fired, no safehouse saved
	COOP_ONSCN_CLOCK.COOP_CLOCK_OFF = COOP_ONSCN_COUNTER.m_nCounterOffset = 0;
	for(int i = 0; i < COOP_ONSCN_MORE; i++) COOP_ONSCN_COUNTER_N(i).m_nCounterOffset = 0;
	CUserDisplay::OnscnTimer.m_bDisabled = false;
}

// host: what a script does to the host's player alone: its camera, hold, scene loads, purchases and gifts. The model loads and the sounds
// with a place are the world's
static bool
HostKeepsEvent(int type, const CVector *v)
{
	if(CCoop::StuntJumper() == 1) return true;
	bool model = type >= CUT_LOAD_SPECIAL_CHARACTER && type <= CUT_UNLOAD_SPECIAL_CHARACTER;
	bool placed = type == CUT_CONTINUOUS_SOUND || type == CUT_REMOVE_SOUND
		|| (type == CUT_ONE_OFF_SOUND && v && (v->x != 0.0f || v->y != 0.0f || v->z != 0.0f));	// 0 0 0: a front-end sound
	if(CCoop::HostAloneCommand()){
		// a mission's text goes too: the guest is shown the job's counter, and its label is in there
		if(model || placed || type == CUT_LOAD_MISSION_TEXT) return false;
		// the doors' script plays a story cutscene too (the strip club's): both see it and hear that it counts
		return !(CCoop::DoorScript() && (type <= CUT_FINISH_CUTSCENE || type == CUT_MISSION_PASSED_TUNE));
	}
	// a main script's gift or price in health and weapons (VC's food stands) is the player's who set it off; a mission's, a rampage's and the
	// 100% reward (MAIN) are both players'
	bool gift = type == CUT_GIVE_WEAPON || type == CUT_PLAYER_AMMO || type == CUT_ADD_AMMO || type == CUT_REMOVE_WEAPONS
		|| type == CUT_PLAYER_HEALTH || type == CUT_PLAYER_ARMOUR || type == CUT_CURRENT_WEAPON;
	if(!gift || !CCoop::IsHostLinked() || !CCoop::runningScript || CCoop::textFor != 1) return false;
	const CRunningScript *s = (const CRunningScript*)CCoop::runningScript;
	return s->m_nIp < SIZE_MAIN_SCRIPT && CGeneral::faststricmp(s->m_abScriptName, "main") != 0;
}

static uint32 armourFullMs;	// the last full armour sent (CutEvent)

void
CCoop::CutEvent(int type, int a, int id, int id2, const CVector *v, const char *name, const CVector *v2, int col)
{
	if(guest.guestActive) return;	// recorded before hosting too: a friend who joins mid-cutscene needs its setup
	bool world = false;	// something in the world both see, whoever the script serves
#ifdef COOP_GAME_WORLD_COMMAND
	world = type == CUT_SCRIPT_COMMAND ? COOP_GAME_WORLD_COMMAND(a) : type == CUT_CAR_POSED;	// (the guest drives that car)
#endif
	if(!world && HostKeepsEvent(type, v)) return;
	// a mod's armour cheat fills it every frame: once a second is enough (each took a place in the ring and log lines on both sides)
	if(type == CUT_PLAYER_ARMOUR && a >= 100 && !CoopEvery(armourFullMs, 1000)) return;
	if(!cutSession) cutSession = (NowMs() & 0xFFFF) | 1;
	CutEv &e = cutRing[cutSeq % COOP_CUT_RING];
	memset(&e, 0, sizeof(e));
	e.seq = ++cutSeq;
	e.type = type;
	e.a = a;
	e.id = id;
	e.id2 = id2;
	if(v){
		e.x = v->x;
		e.y = v->y;
		e.z = v->z;
	}
	if(name) strncpy(e.name, name, 8);
	if(v2){
		e.tx = v2->x;
		e.ty = v2->y;
		e.tz = v2->z;
	}
	e.col = col;
	cutTime[(cutSeq - 1) % COOP_CUT_RING] = NowMs();
	cutFor[(cutSeq - 1) % COOP_CUT_RING] = cutOnlyFor ? cutOnlyFor : IsHostLinked() && GuestScript() ? CoopMultiCur() + 1 : 0;
	if(type == CUT_LOAD_CUTSCENE) cutLoadSeq = cutSeq;
	// the guest wears it once it replays this
	if(type == 15 && name && IsHostLinked()){
		strncpy(host.link.guestOutfit, name, sizeof(host.link.guestOutfit) - 1);
		host.link.guestOutfitAt = NowMs();
	}
	if(type == CUT_CLEAR_CUTSCENE) cutClearSeq = cutSeq;
	// always on: a guest crash in a replayed cutscene is read from both logs
	printf("[COOP] cutscene event %u: type %d a %d id %d name %.8s\n", e.seq, type, a, id, e.name);
}

void
DropReplayedCutscene(void)	// the guest leaves the host's world (link lost): whatever cutscene the replay left here goes, as in GuestEnter
{
	if(CCutsceneMgr::IsRunning()) CCutsceneMgr::FinishCutscene();
	if(CCutsceneMgr::HasLoaded()) CCutsceneMgr::DeleteCutsceneData();
	if(CCutsceneMgr::IsRunning()) CCutsceneMgr::ForceStop();
	CCutsceneMgr::StopCutsceneProcessing();
	TheCamera.Restore();
	// a relink starts as a joiner: the host's open cutscene is set up again from its first event
	guest.cutApplied = 0;
	guest.cutSeenSession = 0;
}

// one cut packet of the n events gathered after the head in out: as many of the oldest as fit one datagram of the wire limit (at least one);
// the rest are moved to the front for the next. h.base becomes the last one sent. Returns how many are left
static int
SendCutPart(uint8 *out, CutHeader &h, int n)
{
	CutEv *evs = (CutEv*)(out + sizeof(CutHeader));
	h.n = n;
	memcpy(out, &h, sizeof(h));
	int k = Max(1, WireFitCount(out, sizeof(h), sizeof(CutEv), n));
	h.n = k;
	memcpy(out, &h, sizeof(h));
	Out(out, sizeof(h) + k*sizeof(CutEv));
	h.base = evs[k - 1].seq;
	memmove(evs, evs + k, (n - k)*sizeof(CutEv));
	return n - k;
}

// host: the script events the guest has not applied. full (each COOP_CUT_MS): all of them again; else, each frame, only those made since the
// last send, so a camera cut or a sound goes in the frame the script made it. A lost one comes with the next full send
void
SendCut(bool full)
{
	if(!HavePeer() || !cutSeq) return;
	static uint8 out[COOP_MAX_PACKET];
	CutEv *evs = (CutEv*)(out + sizeof(CutHeader));
	uint32 now = NowMs();
	int n = 0;
	CutHeader h;
	memset(&h, 0, sizeof(h));
	WireHead(h.head, COOP_CUT_MAGIC);
	h.pad = cutSession;
	// resend until the guest says it applied it (a stalled frame or a lost packet must not lose a model request);
	// a guest that has applied nothing yet is just joining: it only gets the live cutscene and the recent effects
	bool joining = host.peerCutSession != cutSession || host.peerCutAck == 0;
	if(joining && !full) return;	// a joiner gets its setup whole
	if(joining && !host.link.joinerEventsSent){
		host.link.joinerEventsSent = true;
		GameJoinerEvents();
	}
	uint32 ack = joining ? 0 : host.peerCutAck;
	uint32 oldest = cutSeq > COOP_CUT_RING ? cutSeq - COOP_CUT_RING + 1 : 1;
	// the guest is further behind than the ring holds (a long stall): base = its ack would pass its gap check and skip what was overwritten
	// without a word; base 0 makes it take what the ring still has as a joiner does (keeping what it applied), and the loss is logged
	bool wrapped = !joining && ack + 1 < oldest;
	if(wrapped && cutWrapLogged != ack){
		cutWrapLogged = ack;
		printf("[COOP] cut events %u-%u were overwritten before the guest applied them: it takes the rest from %u\n", ack + 1, oldest - 1,
			oldest);
	}
	// between: from the last one sent on (base tells a guest that missed it to wait for the full send)
	uint32 from = !full && host.link.cutSentSeq > ack ? host.link.cutSentSeq : ack;
	if(!full && (from >= cutSeq || from + 1 < oldest)) return;	// nothing new, or more than the ring holds: the full send's
	h.base = wrapped && full ? 0 : from;
	for(uint32 q = oldest; q <= cutSeq; q++){	// oldest first
		int i = (q - 1) % COOP_CUT_RING;
		if(q <= from) continue;
		if(cutFor[i] && cutFor[i] != CoopMultiCur() + 1) continue;	// another guest's
		int ty = cutRing[i].type;
		// 130: a police scanner report, 131: projectiles destroyed, 180/181: a lightning burst
		// 30-32: script textures, kept
		// effects and sounds are not worth replaying late
		bool volatileEv = (ty >= 19 && ty <= 21) || ty == 23 || (ty >= 24 && ty != 28 && ty < 30) || ty == 130 || ty == 131 || ty == 180
			|| ty == 181;
		bool send;
		if(joining){
			bool open = cutLoadSeq > cutClearSeq && q > cutClearSeq && !volatileEv;	// a cutscene is on: a late joiner gets its whole setup
			send = open || CoopWithin(now, cutTime[i], 4000);
		}else
			send = !volatileEv || CoopWithin(now, cutTime[i], 4000);
		if(send) evs[n++] = cutRing[i];
		if(n == COOP_CUT_PER_PACKET) n = SendCutPart(out, h, n);
	}
	while(n) n = SendCutPart(out, h, n);
	if(h.base > host.link.cutSentSeq) host.link.cutSentSeq = h.base;	// SendCutPart: the last one sent
}

CObject*
CutObj(int32 id)
{
	for(int i = 0; i < (int)ARRAY_SIZE(cutMap); i++) if(cutMap[i].obj && cutMap[i].id == id && ObjAlive(cutMap[i].obj, cutMap[i].objRef))
		return cutMap[i].obj;
	return nil;
}

void
CutMapAdd(int32 id, CObject *o)
{
	for(int i = 0; i < (int)ARRAY_SIZE(cutMap); i++) if(!cutMap[i].obj){
		cutMap[i].id = id;
		cutMap[i].obj = o;
		cutMap[i].objRef = o ? CPools::GetObjectRef(o) : 0;
		return;
	}
	// always on (III's biggest scene has 10)
	printf("[COOP] cutscene object %d: all %d slots of the map taken, its anim and head events will find nothing\n",
		id, (int)ARRAY_SIZE(cutMap));
}

// a special character/model request throws the old model of that slot out of memory: nothing may still show it
void
PurgeModelUsers(int mid)
{
	for(int i = 0; i < COOP_MIRROR_PEDS; i++){
		CPed *p = guest.mirrorPeds[i].ped;
		if(!p || p->GetModelIndex() != mid) continue;
		ReleaseMirrorPed(&guest.mirrorPeds[i]);
	}
}



// a cutscene file's setup and end: load, offset, objects, anims, heads, start, clear, safe-for-cutscene, special characters and models, the
// guest: a cutscene object of the host's, made for this game's loaded cutscene
static void
AddCutsceneObject(const CutEv &e, bool loaded)
{
	if(!loaded) return;
	if(e.a < 0 || e.a >= MODELINFOSIZE || !CModelInfo::GetModelInfo(e.a)) return;
	// the player object wears the mission starter's skin (id2: the guest started it)
	int m = CCoop::CutscenePlayerModel(e.a, e.id2 != 0);
	if(!CStreaming::HasModelLoaded(m)){
		CStreaming::RequestModel(m, STREAMFLAGS_DEPENDENCY);
		LoadModelsNow();
	}
	if(!CModelInfo::GetModelInfo(m)->GetRwObject()){
		printf("[COOP] cutscene object model %d (%s) did not load\n", m, CModelInfo::GetModelInfo(m)->GetModelName());
		return;
	}
	CCutsceneObject *co = CCutsceneMgr::CreateCutsceneObject(m);
	CutMapAdd(e.id, co);
	CCoop::CutsceneLead(co, e.a, e.id2 != 0);
}

// guest: the host's script cleared its cutscene: this game's is deleted and stopped, its player given back
static void
ClearCutscene(void)
{
	CCutsceneMgr::DeleteCutsceneData();
	// still loading here (event 7): the loader would start the deleted cutscene, its camera path freed (the fly-by camera crashes)
	CCutsceneMgr::ms_cutsceneLoadStatus = 0;
	if(CCutsceneMgr::IsRunning()) CCutsceneMgr::ForceStop();	// a clear for something never loaded here leaves the cutscene "running"
	CCutsceneMgr::StopCutsceneProcessing();
	memset(cutMap, 0, sizeof(cutMap));
	// what event 9 did: DeleteCutsceneData undoes it only for a cutscene loaded here (a dropped intro,
	CPad::GetPad(0)->SetEnablePlayerControls(PLAYERCONTROL_CUTSCENE);
	// a late join: the guest would stay locked, invulnerable and ignored by everyone)
	CWorld::Players[CWorld::PlayerInFocus].MakePlayerSafe(false);
}

// guest: a special character or model the host's script loads, into the same slot under the same name
static void
LoadSpecialModel(const CutEv &e, char *name)
{
	// the special-character slots; a model index
	if(e.type == CUT_LOAD_SPECIAL_CHARACTER ? e.a < 1 || e.a > COOP_SPECIAL_SLOTS : e.a < 0 || e.a >= MODELINFOSIZE) return;
	LowerName(name);
	if(e.type == CUT_LOAD_SPECIAL_MODEL || !CModelInfo::GetModelInfo(e.a - 1 + COOP_MODEL_SPECIAL01)
		|| strcasecmp(CModelInfo::GetModelInfo(e.a - 1 + COOP_MODEL_SPECIAL01)->GetModelName(), name) != 0)
		// a slot that keeps its character keeps its peds (a script asks again each frame until it is loaded)
		PurgeModelUsers(e.type == CUT_LOAD_SPECIAL_CHARACTER ? e.a - 1 + COOP_MODEL_SPECIAL01 : e.a);
	if(e.type == CUT_LOAD_SPECIAL_CHARACTER){
		guest.slotSetAt[e.a - 1] = NowMs();
		CStreaming::RequestSpecialChar(e.a - 1, name, STREAMFLAGS_DEPENDENCY | STREAMFLAGS_SCRIPTOWNED);
	}else CStreaming::RequestSpecialModel(e.a, name, STREAMFLAGS_DEPENDENCY | STREAMFLAGS_SCRIPTOWNED);
}

// guest: the host's script moved the loaded island
static void
LoadIsland(const CutEv &e)
{
	if(e.a < 0 || e.a >= NUM_LEVELS) return;
	CTimer::Stop();
	const eLevelName lvl = (eLevelName)e.a;
	CGame::currLevel = lvl;
	// the setting decides how much of the other islands stays in memory: low drops what the new island does not use, high keeps
	// everything, the others stream the new island's models in
	{
		const int mode = CMenuManager::m_PrefsIslandLoading;
		if(mode == CMenuManager::ISLAND_LOADING_LOW){
			CStreaming::RemoveUnusedBuildings(lvl);
			CStreaming::RemoveUnusedBigBuildings(lvl);
		}
		CCollision::SortOutCollisionAfterLoad();
		if(mode != CMenuManager::ISLAND_LOADING_HIGH){
			CStreaming::RequestIslands(lvl);
			CStreaming::LoadAllRequestedModels(true);
		}
	}
	CTimer::Update();
}

// The host's script loads its island and scene where its own story goes: on a guest far off they unloaded the guest's own surroundings
// (III: a loading screen and the host's island swapped in under the guest, then the guest's own swapped back). They are replayed where
// the guest sees the host's world: by the host (a warp of the host's takes me along), by the scene's spot, or in the host's cutscene or
// scripted camera; else held until one of those starts here (the host's script loads its scene just before), for a while.
#define COOP_SCENE_HOLD_MS 30000

static CutEv heldIsland, heldScene;
static uint32 heldIslandAt, heldSceneAt;
static bool
SeesHostWorld(const CVector *at)
{
	// a cutscene, or the host's scripted camera replayed here (not one of this game's own: a far guest's shop or garage camera saw
	// nothing of the host's world, and took the host's load anyway)
	if(CCutsceneMgr::HasLoaded() || CCutsceneMgr::IsRunning() || (!TheCamera.m_bLookingAtPlayer && guestCamFromHost)) return true;
	CVector me = FindPlayerCoors();
	if(haveRemote && (me - CVector(remote.x, remote.y, remote.z)).MagnitudeSqr() < COOP_SEES_HOST_M*COOP_SEES_HOST_M) return true;
	return at && (me - *at).MagnitudeSqr() < COOP_SEES_SCENE_M*COOP_SEES_SCENE_M;
}
static void
LoadSceneAt(const CutEv &e)
{
	CTimer::Stop();
	CStreaming::LoadScene(CVector(e.x, e.y, e.z));
	CTimer::Update();
}
// guest: the host's cutscene or scripted camera starts here: the island and scene its script loaded for it first
static void
ApplyHeldScene(void)
{
	uint32 now = NowMs();
	if(heldIslandAt && CoopWithin(now, heldIslandAt, COOP_SCENE_HOLD_MS)){
		printf("[COOP] the host's scene shows here: its island %d loaded\n", heldIsland.a);
		LoadIsland(heldIsland);
	}
	if(heldSceneAt && CoopWithin(now, heldSceneAt, COOP_SCENE_HOLD_MS)){
		printf("[COOP] the host's scene shows here: its scene at %.0f %.0f %.0f loaded\n", heldScene.x, heldScene.y, heldScene.z);
		LoadSceneAt(heldScene);
	}
	heldIslandAt = heldSceneAt = 0;
}

// loaded island and scene
static bool
CutSceneEvent(const CutEv &e, char *name, bool loaded)
{
	switch(e.type){
	case CUT_LOAD_CUTSCENE:
		memset(cutMap, 0, sizeof(cutMap));
		// only two animation blocks exist: a leftover (the guest's own intro, a missed clear) would overflow them
		if(loaded) CCutsceneMgr::DeleteCutsceneData();
		CCutsceneMgr::LoadCutsceneData(name);
		break;
	case CUT_CUTSCENE_OFFSET:
		if(loaded) CCutsceneMgr::SetCutsceneOffset(CVector(e.x, e.y, e.z));
		break;
	case CUT_CUTSCENE_OBJECT:
		AddCutsceneObject(e, loaded);
		break;
	case CUT_CUTSCENE_ANIM: {
		CObject *o = CutObj(e.id);
		if(loaded && o){
			COOP_CUT_ENSURE_ANIM(name);
			CCutsceneMgr::SetCutsceneAnim(name, o);
		}
		else printf("[COOP] cutscene anim %s: no object (loaded %d)\n", name, (int)loaded);
		break; }
	// III: cutscene heads and their talk anims (VC cutscenes have none)
	case CUT_CUTSCENE_HEAD: case CUT_CUTSCENE_HEAD_ANIM:
		GameCutsceneHead(e, name, loaded);
		break;
	case CUT_START_CUTSCENE:
		// its data still streaming (a late model): held for its load, not dropped (the guest missed whole cutscenes that way)
		if(!loaded){
			pendingCutStart = e;
			pendingCutStartAt = NowMs();
			printf("[COOP] the host's cutscene's start before its data: held\n");
			break;
		}
		CCutsceneMgr::ms_cutsceneLoadStatus = 1;
		break;
	case CUT_CLEAR_CUTSCENE:
		pendingCutStart.type = 0;
		ClearCutscene();
		break;
	case CUT_SAFE_FOR_CUTSCENE:
		{
			CPad *pad = CPad::GetPad(0);
			CPlayerInfo &who = CWorld::Players[CWorld::PlayerInFocus];
			CCutsceneMgr::StartCutsceneProcessing();
			who.MakePlayerSafe(true);
			pad->SetDisablePlayerControls(PLAYERCONTROL_CUTSCENE);
		}
		break;
	case CUT_LOAD_SPECIAL_CHARACTER: case CUT_LOAD_SPECIAL_MODEL:
		LoadSpecialModel(e, name);
		break;
	case CUT_UNLOAD_SPECIAL_CHARACTER:
		if(e.a >= 1 && e.a <= COOP_SPECIAL_SLOTS) CStreaming::SetMissionDoesntRequireSpecialChar(e.a - 1);
		break;
	case CUT_LOAD_ALL_MODELS:
		LoadModelsNow();
		break;
	case CUT_LOAD_COLLISION:	// the script moves the loaded island (cutscenes happen elsewhere than the players)
		if(SeesHostWorld(nil)){
			LoadIsland(e);
			break;
		}
		printf("[COOP] the host's script loaded island %d away from me: held for its scene\n", e.a);
		heldIsland = e;
		heldIslandAt = NowMs();
		break;
	case CUT_LOAD_SCENE: {
		CVector at(e.x, e.y, e.z);
		if(SeesHostWorld(&at)){
			LoadSceneAt(e);
			heldSceneAt = 0;
			break;
		}
		printf("[COOP] the host's script loaded a scene at %.0f %.0f %.0f away from me: held for its scene\n", e.x, e.y, e.z);
		heldScene = e;
		heldSceneAt = NowMs();
		break; }
	case CUT_FINISH_CUTSCENE:
		pendingCutStart.type = 0;
		if(CCutsceneMgr::IsRunning()) CCutsceneMgr::FinishCutscene();
		break;
	default: return false;
	}
	return true;
}

// the guest's own player: the script's undress and dress, weapons, health, armour, the side missions' perks, a warp of a script the guest's check started
static bool
CutPlayerEvent(const CutEv &e, char *name)
{
	switch(e.type){
	case CUT_UNDRESS_CHAR: {	// the script undresses the player (cutscene outfit): same for the guest's own player
		CPed *pl = FindPlayerPed();
		if(!pl) break;
		LowerName(name);
		UndressPlayer(pl, 0, name);
		guestUndressed = true;
		break; }
	case CUT_DRESS_CHAR: {
		CPed *pl = FindPlayerPed();
		if(pl) DressGuestPlayer(pl);
		break; }
	// GIVE_WEAPON_TO_PLAYER, SET_CURRENT_PLAYER_WEAPON, SET_PLAYER_AMMO: the mission's weapon for the guest too
	case CUT_GIVE_WEAPON: case CUT_CURRENT_WEAPON: case CUT_PLAYER_AMMO: {
		CPlayerPed *me = FindPlayerPed();
		if(!me || e.a <= COOP_WEAPON_UNARMED || !CoopWeaponOK(e.a)) break;
		int mi = CWeaponInfo::GetWeaponInfo((eWeaponType)e.a)->m_nModelId;
		LoadWeaponModel(mi);
		// the script's own weapon, exactly: the host's randomizer may have given the host another, but the wire carries the script's
		// argument, and the SET_CURRENT_PLAYER_WEAPON and SET_PLAYER_AMMO that follow name that one
		if(e.type == CUT_GIVE_WEAPON){
			int slot = GiveExactWeapon(me, e.a, e.id, false);
			if(slot >= 0) me->m_nSelectedWepSlot = slot;
		}
		else if(e.type == CUT_CURRENT_WEAPON){
			for(int i = 0; i < COOP_WEAPON_SLOTS; i++) if(me->m_weapons[i].m_eWeaponType == e.a) me->m_nSelectedWepSlot = i;
		}
		else me->SetAmmo((eWeaponType)e.a, e.id);
		printf("[COOP] script weapon %d for the guest: %s, ammo now %d\n",
			CoopLogWeapon(e.a), e.type == CUT_GIVE_WEAPON ? "given" : e.type == CUT_CURRENT_WEAPON ? "in hand" : "ammo set",
			me->GetWeapon(me->GetWeaponSlot((eWeaponType)e.a)).m_nAmmoTotal);
		break;
	}
	// CREATE_PICKUP_WITH_AMMO of a script that took the guest's weapons: they lie here alone
	case CUT_OWN_PICKUP: {
		LoadWeaponModel(e.id);
		GuestOwnPickup(e.id, e.a, e.id2, CVector(e.x, e.y, e.z));
		break;
	}
	// REMOVE_ALL_PLAYER_WEAPONS
	case CUT_REMOVE_WEAPONS: {
		CPlayerPed *me = FindPlayerPed();
		if(me){
			me->ClearWeapons();
			printf("[COOP] script weapons removed for the guest\n");
		}
		break;
	}
	// SET_PLAYER_HEALTH
	case CUT_PLAYER_HEALTH: {
		CPlayerPed *me = FindPlayerPed();
		if(me){
			me->m_fHealth = e.a;
			printf("[COOP] script health %d for the guest\n", e.a);
		}
		break;
	}
	// ADD_ARMOUR_TO_PLAYER
	case CUT_PLAYER_ARMOUR: {
		CPlayerPed *me = FindPlayerPed();
		if(me){
			me->m_fArmour = Clamp(me->m_fArmour + e.a, 0.0f, GameMaxArmour());	// (the guest's own cap: VC's perk raises it)
			printf("[COOP] script armour +%d for the guest: now %.0f\n", e.a, me->m_fArmour);
		}
		break;
	}
	// ADD_AMMO_TO_PLAYER
	case CUT_ADD_AMMO: {
		CPlayerPed *me = FindPlayerPed();
		if(me && e.a > COOP_WEAPON_UNARMED && CoopWeaponOK(e.a)){
			me->GrantAmmo((eWeaponType)e.a, e.id);
			printf("[COOP] script ammo +%d of weapon %d for the guest\n", e.id, CoopLogWeapon(e.a));
		}
		break;
	}
	// SET_PLAYER_NEVER_GETS_TIRED
	case CUT_NEVER_TIRED:
		CWorld::Players[CWorld::PlayerInFocus].m_bInfiniteSprint = e.a != 0;
		printf("[COOP] script infinite sprint %d for the guest\n", e.a);
		break;
	case CUT_GET_OUT_OF_JAIL_FREE:
		CWorld::Players[CWorld::PlayerInFocus].m_bGetOutOfJailFree = e.a != 0;
		printf("[COOP] script get out of jail free %d for the guest\n", e.a);
		break;
	case CUT_FREE_HEALTH_CARE:
		CWorld::Players[CWorld::PlayerInFocus].m_bGetOutOfHospitalFree = e.a != 0;
		printf("[COOP] script free health care %d for the guest\n", e.a);
		break;
	case CUT_PLAYER_COORDINATES: {	// SET_PLAYER_COORDINATES of a script the guest's own check started (the safehouse's save): the guest's player moves
		CPlayerPed *me = FindPlayerPed();
		if(!me) break;
		CVector pos(e.x, e.y, e.z);
		if(pos.z <= -99.0f) pos.z = CWorld::FindGroundZForCoord(pos.x, pos.y);
		// still in the car it delivered into a garage
		if(me->bInVehicle && me->m_pMyVehicle){
			printf("[COOP] script warp to %.0f %.0f: out of the car first\n", pos.x, pos.y);
			WarpPlayerOutOfCar(me);
		}
		pos.z += me->GetDistanceFromCentreOfMassToBaseOfModel();
#ifdef COOP_SCRIPTMOVE_SCENE_M
		if(e.a == 1){	// ScriptMovesHost's scene move: the host may be held in the air (a jump from a plane), this player falls from there
			sceneFallUntil = NowMs() + 15000;
		}
#endif
		me->Teleport(pos);
		printf("[COOP] warped by the script to %.0f %.0f %.0f\n", pos.x, pos.y, pos.z);
		break; }
	case CUT_PLAYER_HEADING: {	// SET_PLAYER_HEADING, the same
		CPed *me = FindPlayerPed();
		if(!me || me->bInVehicle) break;
		me->m_fRotationDest = me->m_fRotationCur = DEGTORAD(e.a/10.0f);
		me->SetHeading(DEGTORAD(e.a/10.0f));
		break; }
	case CUT_PLAYER_GOTO: {	// SET_CHAR_OBJ_GOTO_COORD_ON_FOOT on the player, the same: the short walk into the mission's marker
		CPed *me = FindPlayerPed();
		if(!me || me->bInVehicle) break;
		me->SetObjective(OBJECTIVE_GOTO_AREA_ON_FOOT, CVector(e.x, e.y, me->GetPosition().z));
		printf("[COOP] walked by the script to %.0f %.0f\n", e.x, e.y);
		break; }
	default: return false;
	}
	return true;
}

// guest: the host's script turned or moved the car this guest drives; a far move is left to the host's list
static void
PoseMyCar(const CutEv &e)
{
	CVehicle *v = FindPlayerVehicle();
	if(!v || !Predicting(v) || HandleOfVehicle(v) != e.id){
		printf("[COOP] script pose for car %d: I drive no such car now, dropped\n", e.id);
		return;
	}
	if(e.id2 == 0){
		v->SetHeading(DEGTORAD(e.a/10.0f));
		v->GetMatrix().UpdateRW();
		v->UpdateRwFrame();
		printf("[COOP] script turned my car to heading %.1f\n", e.a/10.0f);	// always on
		return;
	}
	CVector at(e.x, e.y, e.z);
	float d = (at - v->GetPosition()).Magnitude();
	// Reconcile's far warp: LoadScene and the hold until there is ground
	if(d > COOP_FAR_WARP_M){
		printf("[COOP] script moved my car %.0f m: left to the host's list (a far warp loads the scene there)\n", d);
		return;
	}
	v->Teleport(at);
	printf("[COOP] script moved my car %.1f m to %.1f %.1f %.1f\n", d, at.x, at.y, at.z);	// always on
}

// guest: the host's script blew up the car this guest drives
static void
BlowUpMyCar(const CutEv &e)
{
	CVehicle *v = FindPlayerVehicle();
	if(!v || !Predicting(v) || HandleOfVehicle(v) != e.id){
		printf("[COOP] script blow-up of car %d: I drive no such car now, dropped\n", e.id);
		return;
	}
	if(v->GetStatus() != STATUS_WRECKED) v->BlowUpCar(nil);
	printf("[COOP] the host's script blew up my car %d (wrecked %d)\n", e.id, (int)(v->GetStatus() == STATUS_WRECKED));	// always on
}

// guest: one script proof set, flag or health of the car this guest drives
static void
SetMyCarFlag(const CutEv &e)
{
	CVehicle *v = FindPlayerVehicle();
	if(!v) return;
	if(e.id2 && HandleOfVehicle(v) != e.id2){	// 0: an older host names no car
		printf("[COOP] script car state for car %d: I drive another one now, dropped\n", e.id2);
		return;
	}
	if(e.type == CUT_CAR_PROOFS){
		SetCarProofs(v, e.a);
	}
	else if(e.type == CUT_CAR_HEALTH) v->m_fHealth = e.id;
	else if(e.a == 0) v->bTakeLessDamage = e.id != 0;
	// a tyre burst on the host's copy of my car (CCoop::TyreBurst)
	else if(e.a == 5){
		GameBurstTyre(v, e.id & 3);
		printf("[COOP] tyre %d of my car burst on the host: burst here\n", e.id & 3);
	}
	else if(e.a >= 6) GameCarFlag(v, e.a, e.id);
	else if(v->IsCar()){
		CAutomobile *c = (CAutomobile*)v;
		if(e.a == 1) c->bWaterTight = e.id != 0;
		else if(e.a == 2) c->bNotDamagedUpsideDown = e.id != 0;
		else if(e.a == 3) c->bMoreResistantToDamage = e.id != 0;
		else if(e.a == 4) c->bFixedColour = e.id == 0;
	}
	printf("[COOP] script car %s %d for the car the guest drives (proofs %d%d%d%d%d strong %d health %.0f)\n",
		e.type == CUT_CAR_PROOFS ? "proofs" : e.type == CUT_CAR_HEALTH ? "health" : "flag",
		e.type == CUT_CAR_FLAG ? e.a * 10 + (e.id != 0) : e.type == CUT_CAR_HEALTH ? e.id : e.a,
		v->bBulletProof, v->bFireProof, v->bExplosionProof, v->bCollisionProof, v->bMeleeProof, v->bTakeLessDamage, v->m_fHealth);
}

// guest: every script flag of the car this guest drives at once, as the host's copy has them
static void
SetMyCarFlagsAll(const CutEv &e)
{
	CVehicle *v = FindPlayerVehicle();
	if(!v || v->pDriver != FindPlayerPed()){
		printf("[COOP] script car state %d for vehicle %d: I drive no car now, dropped\n", e.a, e.id);
		return;
	}
	SetCarProofs(v, e.a);
	v->bTakeLessDamage = (e.a & 32) != 0;
	v->bOnlyDamagedByPlayer = (e.a & 64) != 0;
	if((e.a & 128) && v->IsCar()){
		CAutomobile *c = (CAutomobile*)v;
		c->bWaterTight = (e.a & 256) != 0;
		c->bNotDamagedUpsideDown = (e.a & 512) != 0;
		c->bMoreResistantToDamage = (e.a & 1024) != 0;
		c->bFixedColour = (e.a & 2048) != 0;
	}
	printf("[COOP] script car state %d for the car the guest drives (proofs %d%d%d%d%d strong %d only by player %d)\n",
		e.a, v->bBulletProof, v->bFireProof, v->bExplosionProof, v->bCollisionProof, v->bMeleeProof, v->bTakeLessDamage,
		v->bOnlyDamagedByPlayer);
}

// guest: a garage repaired the host's copy of the car this guest drives: this game's own is fixed the same way
static void
FixMyCar(void)
{
	CVehicle *v = FindPlayerVehicle();
	if(v && Predicting(v) && v->IsCar()){
		v->m_fHealth = 1000.0f;
		((CAutomobile*)v)->m_fFireBlowUpTimer = 0.0f;
		((CAutomobile*)v)->Fix();
		if(v->GetUp().z < 0.0f){
			v->GetUp() = -v->GetUp();
			v->GetRight() = -v->GetRight();
		}
		printf("[COOP] my car repaired in the host's garage (colours %d %d)\n", v->m_currentColour1, v->m_currentColour2);
	}else if(v && Predicting(v) && v->IsBike()){
		v->m_fHealth = 1000.0f;
		GameFixBike(v);
		printf("[COOP] my bike repaired in the host's garage\n");
	}
}

// the car the guest drives: its own copy is the one that takes damage, so the script's proofs, flags, health, brakes and the garage's repair apply here
static bool
CutCarEvent(const CutEv &e)
{
	switch(e.type){
	// VC (114: the player attached to a vehicle; the rest): its own cutscene prop commands (uncompressed and looped anims, shadows off, an
	// object on a bone, a frame, a vehicle)
	case CUT_LOAD_UNCOMPRESSED_ANIM: case CUT_CUTSCENE_ANIM_LOOP: case CUT_CUTSCENE_SHADOWS_OFF: case CUT_CUTSCENE_BONE:
	case CUT_CUTSCENE_COMPONENT: case CUT_CUTSCENE_VEHICLE: case CUT_BIG_GUN_FLASH: case CUT_CUTSCENE_PROP_113: case CUT_ATTACH_CHAR_TO_CAR:
	// VC: what its script sets for the player's screen and pad (drunkenness, radar, stadium, restart override, rain, camera overlays, HUD
	// flash, announcement)
	case CUT_SHUT_PLAYER_UP: case CUT_PLAYER_MOOD: case CUT_FREEZE_CHAR: case CUT_CHAR_DROWNS: case CUT_DRIVEBY_WEAPON:
	case CUT_DRUNKENNESS: case CUT_DRUNK_INPUT_DELAY: case CUT_RADAR: case CUT_IN_STADIUM: case CUT_OVERRIDE_RESTART:
	case CUT_CANCEL_OVERRIDE_RESTART: case CUT_FORCE_RAIN: case CUT_CAMERA_OVERLAY: case CUT_FLASH_HUD:
	case CUT_ANNOUNCEMENT:
		GameRcEvent(e);
		break;
	case CUT_PLAYER_VISIBLE: {	// SET_PLAYER_VISIBLE: my player too (its avatar on the host follows CoopPacket.hidden)
		CCoop::playerHidden = e.a != 0;
		if(CPlayerPed *me = FindPlayerPed()) me->bIsVisible = !CCoop::playerHidden;
		printf("[COOP] script: the player is %s\n", e.a ? "hidden" : "visible");
		break; }
	// III: 150 INDUSTRIAL_PASSED / COMMERCIAL_PASSED's radio announcement (a = the streamed sound); 151 RESTART_CRITICAL_MISSION; 152 the
	// player turned to face a char; 153/154 PLAYER_LOOK_AT_CHAR_ALWAYS / STOP_PLAYER_LOOKING; 155 ENABLE_PLAYER_CONTROL_CAMERA
	case CUT_ISLAND_ANNOUNCEMENT: case CUT_RESTART_CRITICAL_MISSION: case CUT_TURN_PLAYER_TO_CHAR: case CUT_PLAYER_LOOK_AT_CHAR:
	case CUT_STOP_PLAYER_LOOKING: case CUT_PLAYER_CONTROL_CAMERA:
		GameRcEvent(e);
		break;
	// III: UPDATE_BOAT_FOAM_ANIMATION on a script object (id its host handle)
	case CUT_BOAT_FOAM:
		GameRcEvent(e);
		break;
	// III: 200 the host's garages that leave the camera to the player (id: the mask, NO_SPECIAL_CAMERA_FOR_THIS_GARAGE); 201 a garage the
	// guest is the customer of puts its camera behind it (id: the garage)
	case CUT_GARAGE_CAMERA_MASK: case CUT_GARAGE_CAMERA_BEHIND:
		GameRcEvent(e);
		break;
	// SET_CAR_HEADING / SET_CAR_COORDINATES of the car this guest drives (CCoop::ScriptPosedCar): its own copy turns or moves (the host's
	// copy is placed from this one)
	case CUT_CAR_POSED:
		PoseMyCar(e);
		break;
	case CUT_CAR_EXPLODED:	// EXPLODE_CAR of the car this guest drives (CCoop::ScriptBlowsUpCar): its health is this game's, so it blows up here
		BlowUpMyCar(e);
		break;
	// VC: GIVE_REMOTE_CONTROLLED_MODEL_TO_PLAYER / TAKE_REMOTE_CONTROLLED_CAR_FROM_PLAYER, BLOW_UP_RC_BUGGY; 82 a hit on the guest's RC; 83
	// LOAD_MISSION_TEXT; 84/85 the cellphone call; 86/87 ATTACH_CHAR_TO_OBJECT / DETACH_CHAR_FROM_CAR of the player; 88 an arena car to sit
	// in, 89 Hotring laps and place
	case CUT_RC_GIVEN: case CUT_RC_ENDED: case CUT_RC_HIT: case CUT_LOAD_MISSION_TEXT: case CUT_CELLPHONE: case CUT_MISSION_CONTACT:
	case CUT_ATTACH_CHAR_TO_OBJECT: case CUT_DETACH_CHAR_FROM_CAR: case CUT_ARENA_CAR: case CUT_HOTRING_RESULT:
	case CUT_SCRIPT_COMMAND:
		GameRcEvent(e);
		break;
	// the other game's bike threw its avatar rider: this game's player falls from its copy of the bike
	case CUT_BIKE_KNOCK_RIDER:
		GameBikeKnockRider(e);
		break;
	// SET_CAR_PROOFS / the car flags / SET_CAR_HEALTH of the car this guest drives: its own copy is the one that takes damage
	case CUT_CAR_PROOFS: case CUT_CAR_FLAG: case CUT_CAR_HEALTH:
		SetMyCarFlag(e);
		break;
	// every script flag of the car this guest drives, as the host's copy has them: sent when the guest takes the wheel (a mission proofs
	// its car before anybody is in) and with SET_CAR_ONLY_DAMAGED_BY_PLAYER
	case CUT_CAR_FLAGS_ALL:
		SetMyCarFlagsAll(e);
		break;
	// SET_ALL_CARS_CAN_BE_DAMAGED (mirrors stay undamageable)
	case CUT_CARS_DAMAGEABLE: {
		CVehicle *v = FindPlayerVehicle();
		if(v){
			v->bCanBeDamaged = e.a != 0;
			printf("[COOP] script: the guest's car can be damaged %d\n", e.a);
		}
		break;
	}
	// APPLY_BRAKES_TO_PLAYERS_CAR
	case CUT_APPLY_BRAKES:
		CPad::GetPad(0)->bApplyBrakes = e.a != 0;
		printf("[COOP] script brakes %d for the guest's car\n", e.a);
		break;
	// a Pay 'n' Spray (or a garage's repair) fixed the host's copy of the guest's car: the guest's own car is fixed the same way
	case CUT_CAR_FIXED:
		FixMyCar();
		break;
	default: return false;
	}
	return true;
}

// scripted cutscenes are camera commands, not a cutscene file: the host's script camera, letterbox, shake, zoom and near clip on the guest too
static bool
CutCameraEvent(const CutEv &e)
{
	switch(e.type){
	// scripted cutscenes are camera commands, not a cutscene file: the host's script camera, letterbox and control lock on the guest too
	case CUT_CAMERA_FIXED:
		guestCamFromHost = true;
		TheCamera.SetCamPositionForFixedMode(CVector(e.x, e.y, e.z), CVector(e.tx, e.ty, e.tz));
		break;
	case CUT_CAMERA_AT_POINT:
		guestCamFromHost = true;
		TheCamera.TakeControlNoEntity(CVector(e.x, e.y, e.z), e.a, CAMCONTROL_SCRIPT);
		break;
	case CUT_CAMERA_AT_CAR: {
		MirrorVeh *mv = FindMirrorVehById(e.id);
		if(CCoop::GuestRcCamera(mv ? mv->veh : nil, e.a, e.id2)) break;	// the host's RC car: the guest's camera is on its own
		guestCamFromHost = true;
		TheCamera.TakeControl(mv ? mv->veh : nil, e.a, e.id2, CAMCONTROL_SCRIPT);
		break; }
	case CUT_CAMERA_AT_CHAR: case CUT_CAMERA_AT_PLAYER: {
		CEntity *at = e.type == CUT_CAMERA_AT_PLAYER || e.id == -1 ? (CEntity*)proxy : nil;	// the host player: its avatar here
		if(!at){
			MirrorPed *mp = FindMirrorPedById(e.id);
			if(mp) at = mp->ped;
		}
		guestCamFromHost = true;
		TheCamera.TakeControl(at, e.a, e.id2, CAMCONTROL_SCRIPT);
		break; }
	case CUT_RESTORE_CAMERA:
		guestCamFromHost = false;
		TheCamera.Restore();
		break;
	case CUT_RESTORE_CAMERA_JUMPCUT:
		guestCamFromHost = false;
		TheCamera.RestoreWithJumpCut();
		break;
	case CUT_WIDESCREEN:
		hostLetterbox = barsFromHost = e.a != 0;
		letterboxEventAt = NowMs();
		if(e.a) TheCamera.SetWideScreenOn(); else TheCamera.SetWideScreenOff();
		break;
	case CUT_CAMERA_BEHIND_PLAYER:
		TheCamera.SetCameraDirectlyBehindForFollowPed_CamOnAString();
		break;
	case CUT_SHAKE_CAMERA:
		CamShakeNoPos(&TheCamera, e.id/1000.0f);
		break;
	// the host's catch-up as its game computed it (III 50 - stop, VC 100 - stop: else VC's pans run in half the time on the guest)
	case CUT_CAMERA_INTERPOLATION:
		TheCamera.SetParametersForScriptInterpolation(e.x, e.y, e.id);
		break;
	case CUT_CAMERA_ZOOM:
		if(TheCamera.Cams[TheCamera.ActiveCam].Mode == CCam::MODE_FOLLOWPED) TheCamera.SetZoomValueFollowPedScript(e.a);
		else if(TheCamera.Cams[TheCamera.ActiveCam].Mode == CCam::MODE_CAM_ON_A_STRING) TheCamera.SetZoomValueCamStringScript(e.a);
		break;
	case CUT_MUSIC_FADE:
		TheCamera.m_bIgnoreFadingStuffForMusic = e.a == 0;
		printf("[COOP] script music fade %d for the guest\n", e.a);
		break;
	case CUT_CAMERA_IN_FRONT:
		TheCamera.SetCameraDirectlyInFrontForFollowPed_CamOnAString();
		break;
	case CUT_NEAR_CLIP:
		TheCamera.SetNearClipScript(e.x);
		break;
	default: return false;
	}
	return true;
}

// guest: a one-shot moving particle effect the host's script added (a smoke trail keeps its colour)
static void
AddMovingParticle(const CutEv &e)
{
	if(e.a < 0 || e.a > POBJECT_CATALINAS_SHOTGUNFLASH) return;
	RwRGBA color;
	color.alpha = color.red = color.green = color.blue = 0;
	if(e.a == POBJECT_SMOKE_TRAIL){
		color.alpha = -1;
		color.red = e.col & 0xFF;
		color.green = e.col >> 8 & 0xFF;
		color.blue = e.col >> 16 & 0xFF;
	}
	float size;
	memcpy(&size, &e.id, 4);
	CParticleObject::AddObject((eParticleObjectType)e.a, CVector(e.x, e.y, e.z), CVector(e.tx, e.ty, e.tz), size, e.id2, color, 1);
}

// guest: a one-off script sound of the host's: a front-end sound where it is one, else a one-shot sound object at its place
static void
PlayScriptSound(const CutEv &e)
{
	static const struct { int script, sound; } front[] = {
		COOP_GAME_SCRIPT_SOUNDS
		{ SCRIPT_SOUND_PART_MISSION_COMPLETE, SOUND_PART_MISSION_COMPLETE },
		{ SCRIPT_SOUND_RACE_START_3, SOUND_RACE_START_3 },
		{ SCRIPT_SOUND_RACE_START_2, SOUND_RACE_START_2 },
		{ SCRIPT_SOUND_RACE_START_1, SOUND_RACE_START_1 },
		{ SCRIPT_SOUND_RACE_START_GO, SOUND_RACE_START_GO }
	};
	bool done = false;
	for(size_t i = 0; i < sizeof(front)/sizeof(front[0]); i++)
		if(front[i].script == e.a){
			DMAudio.PlayFrontEndSound(front[i].sound, 0);
			done = true;
		}
	if(!done && DMAudio.IsAudioInitialised()){
		cAudioScriptObject *o = new cAudioScriptObject();
		o->Posn = CVector(e.x, e.y, e.z);
		o->AudioId = e.a;
		o->AudioEntity = AEHANDLE_NONE;
		DMAudio.CreateOneShotScriptObject(o);
	}
}

// guest: a looping script sound of the host's, kept in soundMap under the host's id
static void
StartLoopingSound(const CutEv &e)
{
	int slot = -1;
	for(int i = 0; i < (int)ARRAY_SIZE(soundMap); i++) if(!soundMap[i].obj){
		slot = i;
		break;
	}
	// always on (III keeps about 8 going at once while linked, the night sounds and a mission's)
	if(slot < 0) printf("[COOP] looping sound %d of the host: all %d slots taken, not played here\n", e.id, (int)ARRAY_SIZE(soundMap));
	if(slot < 0 || !DMAudio.IsAudioInitialised()) return;
	cAudioScriptObject *o = new cAudioScriptObject();
	o->Posn = CVector(e.x, e.y, e.z);
	o->AudioId = e.a;
	o->AudioEntity = DMAudio.CreateLoopingScriptObject(o);
	soundMap[slot].id = e.id;
	soundMap[slot].obj = o;
}

// guest: the host's script removed a looping sound: every copy kept under its id stops
static void
StopLoopingSound(const CutEv &e)
{
	for(int i = 0; i < (int)ARRAY_SIZE(soundMap); i++)
		if(soundMap[i].obj && soundMap[i].id == e.id){
			DMAudio.DestroyLoopingScriptObject(soundMap[i].obj->AudioEntity);
			delete soundMap[i].obj;
			soundMap[i].obj = nil;
		}
}

// guest: lightning struck on the host: this game's burst starts with it (CWeather::Update starts none here; its flicker is this game's own)
static void
StartLightning(void)
{
	if(CWeather::LightningBurst) return;
	CWeather::LightningBurst = true;
	CWeather::LightningStart = CTimer::GetFrameCounter();
	CWeather::LightningFlashLastChange = CTimer::GetTimeInMilliseconds();
	CWeather::LightningFlash = true;
	if(coopAudit)
		printf("[COOP] lightning: the host's strike, here too (weather %d->%d)\n",
			(int)CWeather::OldWeatherType, (int)CWeather::NewWeatherType);
}

// guest: the host's lightning burst ended: so does this one, its thunder as late as the host's
static void
EndLightning(const CutEv &e)
{
	if(!CWeather::LightningBurst) return;
	CWeather::LightningBurst = false;
	CWeather::LightningFlash = false;
	CWeather::LightningDuration = Clamp(e.a, 0, 20);
	CWeather::WhenToPlayLightningSound = CTimer::GetTimeInMilliseconds() + 150 * (20 - CWeather::LightningDuration);
	if(coopAudit) printf("[COOP] lightning: the host's burst ended, %d frames\n", e.a);
}

// guest: the exe drops a play of a mission audio slot whose stream is not loaded yet (cAudioManager::PlayLoadedMissionAudio), and the
// host's LOAD_MISSION_AUDIO and PLAY_MISSION_AUDIO arrive in one frame: lines of a phone call or a mission talk were lost. The play is
// asked again each frame for 3 s (a no-op once it took: playing, or done and the slot emptied) unless the slot is loaded anew or cleared.
static uint32 missionAudioPlayAt[2];	// when the host played the slot (0 none)
static void
MissionAudioPlayAgain(void)
{
	for(int i = 0; i < ARRAY_SIZE(missionAudioPlayAt); i++){
		if(!missionAudioPlayAt[i]) continue;
		if(CoopWithin(NowMs(), missionAudioPlayAt[i], 3000)) DMAudio.PlayLoadedMissionAudio(COOP_AUDIO_SLOT(i));
		else missionAudioPlayAt[i] = 0;
	}
}
static void
MissionAudioSlotPlayed(int slot, bool played)
{
	if(slot >= 0 && slot < ARRAY_SIZE(missionAudioPlayAt)) missionAudioPlayAt[slot] = played ? NowMs() | 1 : 0;
}

// one-shot particle effects, mission audio, script sounds, the radio channel, fire audio, the passed tune and the end music
static bool
CutAudioFxEvent(const CutEv &e, char *name)
{
	switch(e.type){
	case CUT_MOVING_PARTICLE:	// one-shot particle effects the script adds (muzzle flashes, sparks, smoke)
		AddMovingParticle(e);
		break;
	case CUT_PARTICLE_EFFECT:
		if(e.a >= 0 && e.a <= POBJECT_CATALINAS_SHOTGUNFLASH) CParticleObject::AddObject(e.a, CVector(e.x, e.y, e.z), e.id != 0);
		break;
	case CUT_SINGLE_PARTICLE: {
		if(e.a < 0 || e.a >= MAX_PARTICLES) break;
		float size;
		memcpy(&size, &e.id, 4);
		CParticle::AddParticle((tParticleType)e.a, CVector(e.x, e.y, e.z), CVector(e.tx, e.ty, e.tz), nil, size, 0, 0, 0, 0);
		break; }
	case CUT_LOAD_MISSION_AUDIO:
		LowerName(name);
		DMAudio.PreloadMissionAudio(COOP_AUDIO_SLOT_(e.a) name);
		MissionAudioSlotPlayed(e.a, false);
		break;
	case CUT_PLAY_MISSION_AUDIO:
		DMAudio.PlayLoadedMissionAudio(COOP_AUDIO_SLOT(e.a));
		MissionAudioSlotPlayed(e.a, true);
		break;
	case CUT_ONE_OFF_SOUND:	// script sounds: the guest runs no script, so it hears nothing the host's script plays
		PlayScriptSound(e);
		break;
	case CUT_CONTINUOUS_SOUND:
		StartLoopingSound(e);
		break;
	case CUT_REMOVE_SOUND:
		StopLoopingSound(e);
		break;
	case CUT_MISSION_AUDIO_POSITION:
		DMAudio.SetMissionAudioLocation(COOP_AUDIO_SLOT_(e.a) e.x, e.y, e.z);
		break;
	case CUT_CLEAR_MISSION_AUDIO:
		DMAudio.ClearMissionAudio(COOP_AUDIO_SLOT(e.a));
		MissionAudioSlotPlayed(e.a, false);
		break;
	case CUT_POLICE_RADIO:
		DMAudio.PlaySuspectLastSeen(e.x, e.y, e.z);
		break;
	// DESTROY_PROJECTILES_IN_AREA: the script destroyed the projectiles in a box on the host: mine there too (its copy of my grenade went,
	// mine would fly on and its blast come back)
	case CUT_DESTROY_PROJECTILES: {
		bool any = CProjectileInfo::IsProjectileInRange(e.x, e.tx, e.y, e.ty, e.z, e.tz, true);
		printf("[COOP] script destroys the projectiles in %.0f %.0f %.0f - %.0f %.0f %.0f: %s here\n",
			e.x, e.y, e.z, e.tx, e.ty, e.tz, any ? "mine destroyed" : "none");
		break; }
	// the host registered this crime of mine on my stand-in: my police scanner reports it (it reads my stars; the host's would play it)
	case CUT_CRIME_REPORTED:
		if(e.a > CRIME_NONE && e.a < NUM_CRIME_TYPES){
			DMAudio.ReportCrime((eCrimeType)e.a, CVector(e.x, e.y, e.z));
			printf("[COOP] police scanner: my crime %d reported (wanted %d)\n",
				e.a, FindPlayerPed() ? FindPlayerPed()->m_pWanted->GetWantedLevel() : -1);
		}
		break;
	case CUT_RADIO_CHANNEL:
		DMAudio.SetRadioChannel(e.a, e.id);
		printf("[COOP] script radio channel %d for the guest\n", e.a);
		break;
	case CUT_SCRIPT_FIRE_AUDIO:
		gFireManager.SetScriptFireAudio(e.a, e.id != 0);
		break;
	// PLAY_MISSION_PASSED_TUNE
	case CUT_MISSION_PASSED_TUNE:
		DMAudio.ChangeMusicMode(MUSICMODE_FRONTEND);
		DMAudio.PlayFrontEndTrack(e.a + STREAMED_SOUND_MISSION_COMPLETED - 1, FALSE);
		printf("[COOP] mission passed tune %d\n", e.a);
		break;
	case CUT_LOAD_END_TUNE:
		DMAudio.ChangeMusicMode(MUSICMODE_CUTSCENE);
		COOP_CREDITS_MUSIC();
		break;
	case CUT_PLAY_END_TUNE:
		DMAudio.PlayPreloadedCutSceneMusic();
		break;
	case CUT_STOP_END_TUNE:
		DMAudio.StopCutSceneMusic();
		DMAudio.ChangeMusicMode(MUSICMODE_GAME);
		break;
	case CUT_LIGHTNING:
		StartLightning();
		break;
	case CUT_LIGHTNING_END:	// the host's burst ended: so does this one, its thunder as late as the host's
		EndLightning(e);
		break;
	default: return false;
	}
	return true;
}

// script sprites and texture dictionaries, the pager, pad shake, the credits, rubbish (47 SET_PLAYER_CONTROL: the lock rides in every state packet)
static bool
CutHudEvent(const CutEv &e, char *name)
{
	switch(e.type){
	case CUT_LOAD_TEXTURE_DICTIONARY: {	// LOAD_TEXTURE_DICTIONARY: models\<name>.txd, the name at most 8 characters as the script's
		char str[52];
		snprintf(str, sizeof(str), "models\\%.8s.txd", name);
		int slot = CTxdStore::FindTxdSlot("script");
		if(slot == -1) slot = CTxdStore::AddTxdSlot("script");
		CTxdStore::LoadTxd(slot, str);
		CTxdStore::AddRef(slot);
		break; }
	case CUT_LOAD_SPRITE: {	// LOAD_SPRITE
		LowerName(name);
		int slot = CTxdStore::FindTxdSlot("script");
		if(slot == -1 || e.a < 1 || e.a > (int)ARRAY_SIZE(CTheScripts::ScriptSprites)) break;
		CTxdStore::PushCurrentTxd();
		CTxdStore::SetCurrentTxd(slot);
		CTheScripts::ScriptSprites[e.a - 1].SetTexture(name);
		CTxdStore::PopCurrentTxd();
		break; }
	case CUT_REMOVE_TEXTURE_DICTIONARY: {	// REMOVE_TEXTURE_DICTIONARY
		for(int i = 0; i < (int)ARRAY_SIZE(CTheScripts::ScriptSprites); i++)
			CTheScripts::ScriptSprites[i].Delete();
		int slot = CTxdStore::FindTxdSlot("script");
		if(slot != -1) CTxdStore::RemoveTxd(slot);
		break; }
	case CUT_PAGER_MESSAGE: case CUT_PAGER_MESSAGE_NUMBER: {	// ADD_PAGER_MESSAGE(_WITH_NUMBER): the guest's pager beeps with the same text
		char key[9];
		memcpy(key, e.name, 8);
		key[8] = '\0';
		wchar *text = TheText.Get(key);
		if(e.type == CUT_PAGER_MESSAGE) CUserDisplay::Pager.AddMessage(text, e.a, e.id, e.id2);
		else CUserDisplay::Pager.AddMessageWithNumber(text, e.col, -1, -1, -1, -1, -1, e.a, e.id, e.id2);
		printf("[COOP] pager message %s from the host\n", key);
		break;
	}
	// SHAKE_PAD
	case CUT_SHAKE_PAD:
		CPad::GetPad(0)->StartShake(e.id, e.a);
		break;
	case CUT_RUBBISH:
		CRubbish::SetVisibility(e.a != 0);
		printf("[COOP] script rubbish %d for the guest\n", e.a);
		break;
	case CUT_START_CREDITS:
		CCredits::Start();
		break;
	case CUT_STOP_CREDITS:
		CCredits::Stop();
		break;
	// SET_PLAYER_CONTROL: the lock itself rides in every state packet (CoopPacket.ctrlLock), nothing to replay
	case CUT_PLAYER_CONTROL:
		break;
	default: return false;
	}
	return true;
}

static void
ApplyCut(const CutEv &e)
{
	char name[9];
	memcpy(name, e.name, 8);
	name[8] = 0;
	bool loaded = CCutsceneMgr::HasLoaded();
	printf("[COOP] cutscene replay %u: type %d %s\n", e.seq, e.type, name);
	if((heldIslandAt || heldSceneAt) && (e.type == CUT_LOAD_CUTSCENE || (e.type >= CUT_CAMERA_FIXED && e.type <= CUT_CAMERA_AT_PLAYER)))
		ApplyHeldScene();
	// each takes its own types; an unknown type is ignored
	(void)(CutSceneEvent(e, name,
		loaded) || CutPlayerEvent(e, name) || CutCarEvent(e) || CutCameraEvent(e) || CutAudioFxEvent(e, name) || CutHudEvent(e, name));
}

void
HandleCutPacket(const uint8 *buf, int n)
{
	CutHeader h;
	if(n < (int)sizeof(h) || !guest.guestActive) return;
	memcpy(&h, buf, sizeof(h));
	if(n != (int)(sizeof(h) + h.n*sizeof(CutEv)) || h.n > COOP_CUT_PER_PACKET || !h.n) return;
	const CutEv *es = (const CutEv*)(buf + sizeof(h));
	CutEv last;
	memcpy(&last, &es[h.n - 1], sizeof(last));
	// the host started over
	if(h.pad != guest.cutSeenSession){
		guest.cutSeenSession = h.pad;
		guest.cutApplied = 0;
	}
	// a burst's later packet came first (jitter): applied now, the events before it would be skipped for good and a whole cutscene's setup lost
	// (the resend brings it in order)
	if(h.base > guest.cutApplied) return;
	for(int i = 0; i < h.n; i++){
		CutEv e;
		memcpy(&e, &es[i], sizeof(e));
		if(e.seq <= guest.cutApplied) continue;
		guest.cutApplied = e.seq;
		ApplyCut(e);
	}
}

static bool
ScriptBlur(int t)
{
	return t == MOTION_BLUR_SECURITY_CAM || t == MOTION_BLUR_CUT_SCENE || t == MOTION_BLUR_INTRO || t == MOTION_BLUR_INTRO2
		|| t == MOTION_BLUR_INTRO3 || t == MOTION_BLUR_INTRO4;
}

void
CCoop::FrenzyKey(const char *key)
{
	strncpy(host.frenzyKey, key, 8);
	host.frenzyKey[8] = '\0';
}

bool CCoop::ApplyingGuestHit(void) { return isHost && host.applyingHit; }

bool
CCoop::CreditGuestKill(CPed *victim, bool headshot)
{
	if(!isHost || !host.applyingHit) return false;
	host.guestKills++;
	if(headshot) host.guestHeadshots++;
	host.guestPedKills[victim->bChrisCriminal ? (int)PEDTYPE_CRIMINAL : (int)victim->m_nPedType]++;
	printf("[COOP] guest's kill %d (headshot %d)\n", host.guestKills, (int)headshot);
	return true;
}

void
CCoop::OnGameSaved(void)
{
	if(!isHost) return;
	host.saveSeq++;
	printf("[COOP] game saved (%u): the guest saves its profile\n", host.saveSeq);
}

// ---------------------------------------------------------------- mission select (pause menu CO-OP page), for testing
// Story missions are mission scripts FIRST_STORY_MISSION on (coop_game.h; their keys CCoop::missionKeys, coop_game.cpp). Starting one drops the running
// mission script and its cleanup runs, as a failed mission would; earlier story progress is not set up (a later mission may expect
// it: an island still locked, a contact not yet met). On the host the guest gets the mission's cutscenes and texts as usual.
int8 CCoop::missionPick;
static int missionToStart = -1;
static bool menuMissionPending;	// a mission started from the menu: its first car placed far from the host moves the host there

// The pause menu's mission select starts a mission wherever the host stands, but a mission script assumes the player is at its contact
// (it walked into the marker): it places its cars by fixed coordinates, and around a far-away player that area is not simulated. A car created at
// its spot with the host far off would be shoved sideways out of it, into the wall, when the host came.
// host: the mission cleanup ran (a mission or side job ended, passed or failed): the stand-in's police flags go back (only the host's player was
// reset: after a failed mission the police would ignore the guest), and the guest drops the mission audio and special characters the cleanup releases here
// (its replayed loads would never be released: the slots stay pinned as script-owned)
void
CCoop::MissionCleanupDone(void)
{
	if(!isHost || coopState != COOP_LINKED) return;
	SensorScriptFlagsReset();
	for(int i = 0; i < ARRAY_SIZE(missionAudioPlayAt); i++) CutEvent(CUT_CLEAR_MISSION_AUDIO, i);	// every slot, as the cleanup does
	for(int i = 1; i <= COOP_SPECIAL_SLOTS; i++) CutEvent(CUT_UNLOAD_SPECIAL_CHARACTER, i);
}

void
CCoop::MissionPlacesAt(const CVector &pos)
{
	if(!menuMissionPending) return;
	menuMissionPending = false;
	CPed *me = FindPlayerPed();
	if(!me || (CVector2D(pos) - CVector2D(me->GetPosition())).MagnitudeSqr() < SQR(50.0f)) return;
	int n = ThePaths.FindNodeClosestToCoors(pos, PATH_PED, 40.0f);
	CVector to = n >= 0 ? ThePaths.m_pathNodes[n].GetPosition() : pos;
	CTimer::Stop();
	CStreaming::LoadScene(to);
	CTimer::Update();
	if(me->bInVehicle && me->m_pMyVehicle) me->m_pMyVehicle->Teleport(to + CVector(0.0f, 0.0f, 1.5f));
	else me->Teleport(to + CVector(0.0f, 0.0f, 1.0f));
	printf("[COOP] mission select: the mission places its first car at %.0f %.0f, the host goes there first (%.0f %.0f)\n",
		pos.x, pos.y, to.x, to.y);
}

// host: the running mission script and every thread it started are dropped (the threads in main space stay)
static void
DropMissionScripts(void)
{
	for(CRunningScript *s = CTheScripts::pActiveScripts; s;){
		CRunningScript *nx = s->GetNext();
		// the mission and every thread it started (START_NEW_SCRIPT gives no mission flag: a helper would keep running over the next mission's
		// code); the threads in main space (usj, rampage, import, hj, camera) carry the flag too and stay
		if(CoopMissionIp(s->m_nIp)){
			printf("[COOP] mission script %.8s dropped at %d\n", s->m_abScriptName, (int)(s->m_nIp - SIZE_MAIN_SCRIPT));
			s->RemoveScriptFromList(&CTheScripts::pActiveScripts);
			s->AddScriptToList(&CTheScripts::pIdleScripts);
		}
		s = nx;
	}
}

// host: what a mission's start did to both screens is undone: camera, letterbox, fade, controls
void
UndoMissionStart(void)
{
	TheCamera.SetWideScreenOff();
	TheCamera.RestoreWithJumpCut();
	TheCamera.Fade(0.5f, FADE_IN);
	CCoop::CutEvent(CUT_WIDESCREEN, 0);
	CCoop::CutEvent(CUT_RESTORE_CAMERA_JUMPCUT);
	CPlayerInfo &local = CWorld::Players[CWorld::PlayerInFocus];
	local.MakePlayerSafe(false);
	CCoop::CutEvent(CUT_CLEAR_CUTSCENE);	// the guest's replayed "safe for cutscene" (event 9) is undone by the clear: the start never sent one
	CCoop::scriptHoldsPlayer = false;
}

// host: what the dropped mission's ending would have undone: its cutscene, camera, letterbox, fade, controls, the on-a-mission flag
static void
UndoDroppedMission(void)
{
	// a mission dropped inside its cutscene (the intro) never clears it: the screen would stay black
	if(CCutsceneMgr::IsRunning() || CCutsceneMgr::HasLoaded()){
		if(CCutsceneMgr::IsRunning()) CCutsceneMgr::FinishCutscene();
		CCutsceneMgr::DeleteCutsceneData();
		CCoop::CutEvent(CUT_CLEAR_CUTSCENE);
		if(CCutsceneMgr::IsRunning()) CCutsceneMgr::ForceStop();
		printf("[COOP] the dropped mission's cutscene cleared\n");
	}
	UndoMissionStart();
	if(CTheScripts::OnAMissionFlag) *(int32*)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = 0;
}

// host: the player wears "player" for the mission (on both sides), as its cutscenes animate it
static void
DressPlayerForMission(void)
{
	// the prologue's player wears "playerp": later missions' cutscenes animate "player"
	if(COOP_LAUNCH_DRESSES_PLAYER && CGeneral::faststrcmp(CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName(), "player")
		&& !CCoop::PlayerWearsOtherModel()){
		CPed *me = FindPlayerPed();
		UndressPlayer(me, COOP_MODEL_PLAYER, "player");
		CCoop::CutEvent(CUT_UNDRESS_CHAR, 0, 0, 0, nil, "player");
		CStreaming::LoadAllRequestedModels(false);
		me->m_modelIndex = -1;
		me->SetModelIndex(COOP_MODEL_PLAYER);
		CWorld::Add(me);
		GiveSitAnim(me);	// seated: the new clump has no sit anim (the old one went with the old clump)
		CCoop::CutEvent(CUT_DRESS_CHAR);
		printf("[COOP] player dressed as \"player\" for the mission\n");
	// another model stays on, but the outfit the mission's cutscenes animate is "player"
	}else if(COOP_LAUNCH_DRESSES_PLAYER && !TestEnv("COOP_OUTFIT") && CCoop::PlayerWearsOtherModel() && CCoop::SetPlayerOutfit("player")){
		// (with the prologue's "playerp" left on, every cutscene's player has no model and the next load crashes)
		CCoop::CutEvent(CUT_UNDRESS_CHAR, 0, 0, 0, nil, "player");
		CCoop::CutEvent(CUT_DRESS_CHAR);
		printf("[COOP] player's outfit is \"player\" for the mission (model %s kept)\n",
			CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName());
	}
}

#ifndef COOP_SCM_FILE_BS
#define COOP_SCM_FILE_BS "data\\main.scm"	// the main script for CFileMgr (SA: data\\script\\main.scm, its coop_game.h says so)
#endif
// host: mission n's code read from main.scm into the mission space and started
static CRunningScript *
StartMissionScript(int n)
{
#ifdef COOP_GAME_START_MISSION
	return GameStartMission(n);	// the game's own command: its mission scripts have more to set up
#else
	CTimer::Suspend();
	CFileMgr::ChangeDir("\\");
	int h = CFileMgr::OpenFile(COOP_SCM_FILE_BS, "rb");
	CFileMgr::Seek(h, CTheScripts::MultiScriptArray[n], 0);
	CFileMgr::Read(h, (const char*)&CTheScripts::ScriptSpace[SIZE_MAIN_SCRIPT], SIZE_MISSION_SCRIPT);
	CFileMgr::CloseFile(h);
	CRunningScript *m = CTheScripts::StartNewScript(SIZE_MAIN_SCRIPT);
	CTimer::Resume();
	return m;
#endif
}

void
LaunchMissionScript(int n, bool byGuest, bool fromMenu)
{
	CCoop::lastLaunch = n;
	CCoop::missionLaunches++;
	CCoop::DropSide2();
	CCoop::missionByGuest = byGuest;
	menuMissionPending = fromMenu && n >= 0;
	DropMissionScripts();
	CCoop::sideMission = nil;	// a side mission is gone with it
	guestMissionHold = false;
	CTheScripts::MissionCleanUp.Process();
	CTheScripts::bAlreadyRunningAMissionScript = false;
	UndoDroppedMission();
	// test step launch:-1: free for a side mission
	if(n < 0){
		printf("[COOP] mission script dropped, none launched\n");
		return;
	}
	if(n >= (int)ARRAY_SIZE(CTheScripts::MultiScriptArray)){
		printf("[COOP] mission %d: main.scm has no such mission, none launched\n", n);
		return;
	}
	DressPlayerForMission();
	CRunningScript *m = StartMissionScript(n);
	m->m_bIsMissionScript = true;
	m->m_bMissionFlag = true;
	CTheScripts::bAlreadyRunningAMissionScript = true;
	printf("[COOP] mission %d launched\n", n);
	OddJobLaunched(m, n);
	if(menuMissionPending && PlaceAtContact(n)) menuMissionPending = false;
}

void
CCoop::StartMission(int script)
{
	if(guest.guestActive){
		Say("ONLY THE HOST STARTS MISSIONS.");
		return;
	}
	missionToStart = script;
}

void
MissionStartFrame(void)
{
	if(missionToStart < 0 || FrontEndMenuManager.m_bMenuActive || gGameState != GS_PLAYING_GAME || !FindPlayerPed()) return;
	int n = missionToStart;
	missionToStart = -1;
	CPlayerPed *me = FindPlayerPed();
	// missions start on foot at their contact
	if(me->bInVehicle && me->m_pMyVehicle) me->SetObjective(OBJECTIVE_LEAVE_CAR, me->m_pMyVehicle);
	LaunchMissionScript(n, false, true);
	static char msg[64];
	snprintf(msg, sizeof(msg), "MISSION %d STARTED.", n);
	Say(msg);
}

MiscDraw drawNow[COOP_MAX_DRAWS], drawSent[COOP_MAX_DRAWS], drawGuest[COOP_MAX_DRAWS];
int numDrawNow, numDrawSent, numDrawGuest;
static uint32 drawGuestTime;
// guest: how long a list of the script's draws or lines stands without a newer one: two floors (4 Hz) lost and it is still there. One that
// went is told at once (MiscPartKey)
enum { SCRIPT_DRAW_FRESH_MS = 700 };
static MiscText textGuest[COOP_MISC_TEXTS];
static int numTextGuest;
static uint32 textGuestTime;
static int32 guestSpheres[MAX_NUM_SCRIPT_SPHERES];
static int numGuestSpheres;
static float garageDoorGoal[NUM_GARAGES];
static uint32 garageDoorGoalAt[NUM_GARAGES];	// when the goal came: the host's door has moved on since, at its state's speed
static int32 guestBlips[NUMRADARBLIPS];
static int numGuestBlips;
bool guestLodHeld;
// the debug dump (cooptest_script.cpp)
bool
GuestBlipFromHost(int32 h)
{
	for(int i = 0; i < numGuestBlips; i++) if(guestBlips[i] == h) return true;
	return false;
}

void
CCoop::DrawEvent(int type, const CVector &pos, float size, int r, int g, int b, int a, int c, float angle)
{
	if(!isHost || SideDrawIsHosts()) return;	// the host's own side job's markers stay here (each driver sees its own drop-off)
	int slot = numDrawNow;
	// a frame's draws past the misc part's room: the ones farthest from the guest go (a race can draw a corona on each of 32 checkpoints
	// and more: the one beside the players would be lost)
	if(numDrawNow >= COOP_MAX_DRAWS){
		CVector gp = haveRemote ? CVector(remote.x, remote.y, remote.z) : pos;	// (g is the colour)
		float worst = (pos - gp).MagnitudeSqr();
		slot = -1;
		for(int i = 0; i < numDrawNow; i++){
			float d = (CVector(drawNow[i].x, drawNow[i].y, drawNow[i].z) - gp).MagnitudeSqr();
			if(d > worst){
				worst = d;
				slot = i;
			}
		}
		static uint32 said;
		// always on, at most every 10 s
		if(CoopEvery(said, 10000)){
			printf("[COOP] script draws: more than %d this frame: the guest gets the %d nearest it\n", COOP_MAX_DRAWS, COOP_MAX_DRAWS);
		}
		if(slot < 0) return;
	}else numDrawNow++;
	MiscDraw &d = drawNow[slot];
	d.type = type;
	d.r = r;
	d.g = g;
	d.b = b;
	d.a = a;
	d.c = c;
	d.pad = 0;
	d.x = pos.x;
	d.y = pos.y;
	d.z = pos.z;
	d.size = size;
	d.angle = angle;
}

uint32
CCoop::SyncedMs(void)
{
	return CTimer::GetTimeInMilliseconds() + (IsGuest() ? (uint32)guest.link.clockOffset : 0);
}

// Send on change: every part still goes out at the 4 Hz floor (loss healing, the continuous fields: garage door, crane hook, frenzy clock, radio
// position, entity blips), and in between a part goes at once when its KEY changes. The key covers only what the guest acts on discretely;
// the continuous fields are zeroed in a copy before hashing, so a swinging door or a moving blip does not make the part run every frame.
static bool miscFloor;	// this call is the 4 Hz one: every part goes
// the misc lists' number: kept across links, the guest keeps its watermarks (guest.link.miscSeq) while it stays in this world through a
// relink, and a restarted count would be dropped there as old
static uint32 miscSeqOut;
#define MISC_GAME_A ((int)sizeof(MiscGame)/2)	// MiscGame's first half, part 5's bytes
static uint32 miscKey[COOP_MISCPART_MAX + 1], miscSentAt[COOP_MISCPART_MAX + 1], hdrKey;
static bool miscKeyKnown[COOP_MISCPART_MAX + 1];
// the chunks of the host's radar blips (COOP_MISC_BLIPS each: III's 32 go in one, VC's 75 in three, SA's 175 in six)
static const uint8 blipParts[6] = { MISCPART_BLIPS0, MISCPART_BLIPS1, MISCPART_BLIPS2, COOP_MISCPART_BLIPS3, COOP_MISCPART_BLIPS4, COOP_MISCPART_BLIPS5 };
static_assert(NUMRADARBLIPS <= ARRAY_SIZE(blipParts)*COOP_MISC_BLIPS, "the blip chunks cannot carry every radar blip");
// the guest writes the host's lines into its own IntroTextLines, one per slot
static_assert(COOP_MISC_TEXTS <= MAX_NUM_INTRO_TEXT_LINES, "more DISPLAY_TEXT lines on the wire than the game has slots");
#define COOP_MISC_MINGAP 50	// ms between on-change sends of one part

// the key of a part's entries with the continuous fields zeroed; false = the part is never sent on change (the 4 Hz floor alone)
static bool
MiscPartKey(int part, const uint8 *body, int n, int entrySize, uint32 &key)
{
	static uint8 tmp[COOP_MAX_PACKET];
	if(part == MISCPART_CRANES) return false;	// they move every frame
	// the script's draws: one more, one less or one at another place; not a colour that pulses or a drift
	if(part == MISCPART_DRAWS){
		key = 2166136261u;
		for(int i = 0; i < n; i++){
			const MiscDraw &d = ((const MiscDraw*)body)[i];
			key = CoopFnv(CoopFnv(CoopFnv(key, d.type), (uint32)(int32)(d.x*0.25f)), (uint32)(int32)(d.y*0.25f));
		}
		return true;
	}
	memcpy(tmp, body, n*entrySize);
	if(part == MISCPART_GARAGES || part == MISCPART_GARAGES2 || part == MISCPART_GARAGES3){
		// the door's position runs at 4 Hz; its state is the change
		for(int i = 0; i < n; i++) ((MiscGarage*)tmp)[i].door = 0.0f;
	}
	if(std::find(std::begin(blipParts), std::end(blipParts), part) != std::end(blipParts)){
		for(int i = 0; i < n; i++){	// an entity blip's position is no change
			MiscBlip &e = ((MiscBlip*)tmp)[i];
			if(e.type == BLIP_CAR || e.type == BLIP_CHAR || e.type == BLIP_OBJECT) e.x = e.y = e.z = 0.0f;
		}
	}
	if(part == MISCPART_GAME){
		MiscGame &g = *(MiscGame*)tmp;
		g.frenzyTimeLeft = 0;
		g.bridgeElapsed = 0;
		memset(g.radioPos, 0, sizeof(g.radioPos));
	}
	key = Fnv(tmp, n*entrySize) ^ (uint32)n*40503u;
	return true;
}

void
SendMiscPart(MiscHeader &h, uint8 *out, int part, int n, int entrySize)	// the entries already sit in out past the header
{
	uint32 now = NowMs(), key = 0;
	bool onChange = !noSendChange && MiscPartKey(part, out + sizeof(h), n, entrySize, key);
	bool changed = onChange && (!miscKeyKnown[part] || key != miscKey[part]);
	if(!miscFloor && !(changed && (!miscSentAt[part] || CoopElapsed(now, miscSentAt[part]) >= COOP_MISC_MINGAP))) return;
	if(onChange){
		miscKey[part] = key;
		miscKeyKnown[part] = true;
	}
	miscSentAt[part] = now;
	if(part == MISCPART_GAME){	// in two halves (MISCPART_GAME2 the second): whole it did not fit a 576-byte [net] mtu and never arrived
		static uint8 half[sizeof(MiscHeader) + sizeof(MiscGame)];	// style-ok: function-static, scratch, written before each send
		const int a = MISC_GAME_A, b = (int)sizeof(MiscGame) - MISC_GAME_A;
		h.n = 1;
		h.part = MISCPART_GAME;
		h.seq = ++miscSeqOut;
		memcpy(half, &h, sizeof(h));
		memcpy(half + sizeof(h), out + sizeof(h), a);
		Out(half, sizeof(h) + a);
		h.part = MISCPART_GAME2;
		h.seq = ++miscSeqOut;
		memcpy(half, &h, sizeof(h));
		memcpy(half + sizeof(h), out + sizeof(h) + a, b);
		Out(half, sizeof(h) + b);
		return;
	}
	h.part = part;
	h.n = n;
	h.seq = ++miscSeqOut;
	memcpy(out, &h, sizeof(h));
	Out(out, sizeof(h) + n*entrySize);
}

// host: the misc header of this frame: clock, time scale, the host's screen fade (not its own death or outfit fade) and the script's tint
static void
FillMiscHeader(MiscHeader &h)
{
	memset(&h, 0, sizeof(h));
	WireHead(h.head, COOP_MISC_MAGIC);
	h.hostMs = CTimer::GetTimeInMilliseconds();
	h.timeScale = CTimer::GetTimeScale();
	h.lodScale = CRenderer::ms_lodDistScale;
	h.fade = TheCamera.m_fFLOATingFade;	// the host's screen fade: the script fades in and out, the guest runs no script
	h.fadeTime = TheCamera.m_fTimeToFadeOut;
	h.fadeDir = TheCamera.m_bFading ? (TheCamera.m_iFadingDirection == FADE_IN ? 1 : 2) : 0;
	h.fadeR = CDraw::FadeRed;
	h.fadeG = CDraw::FadeGreen;
	h.fadeB = CDraw::FadeBlue;
	// the host wasted or busted: its fade out and back in is its own, the guest plays on
	if(CWorld::Players[0].m_WBState != WBSTATE_PLAYING) CCoop::HostOwnFade();
	if(host.ownFade){	// the host's own (HostAloneCommand at the script's DO_FADE): out and back in on the host's screen only
		if(!TheCamera.m_bFading && TheCamera.m_fFLOATingFade <= 0.0f && CWorld::Players[0].m_WBState == WBSTATE_PLAYING){
			host.ownFade = false;
			if(coopAudit) printf("[COOP] the host's own fade is over\n");
		}
		else{
			h.fade = 0.0f;
			h.fadeTime = 0.0f;
			h.fadeDir = 0;
		}
	}
	// the intro's tints and the security camera's green come from SET_MOTION_BLUR, which only the host script runs
	h.blur = ScriptBlur(TheCamera.m_BlurType) ? TheCamera.m_BlurType : 0;
}

// host: the header's key: the time scale, the fade's direction and colour (its duration while it runs, its level when it does not), the tint
static uint32
MiscHeaderKey(const MiscHeader &h)
{
	uint32 hk;
	MiscHeader k = h;
	k.hostMs = 0;
	k.part = k.n = k.numCranes = 0;
	k.seq = 0;
	if(k.fadeDir) k.fade = 0.0f; else k.fadeTime = 0.0f;
	hk = Fnv(&k, sizeof(k));
	return hk;
}

// host: part 0, the garages' types, states and doors
static void
SendMiscGarages(MiscHeader &h, uint8 *out)
{
	// (all of them may be more than one packet holds: built aside, sent a part at a time)
	static MiscGarage all[NUM_GARAGES];	// style-ok: function-static, scratch, rebuilt every call
	MiscGarage *g = all;
	int n = 0;
	for(int i = 0; i < (int)CGarages::NumGarages && i < NUM_GARAGES; i++){
		CGarage &o = CGarages::aGarages[i];
		if(!o.IsUsed()) continue;
#ifdef COOP_GAME_MAP_GARAGES	// more garages than the three parts hold: those near either player
		if(!GameGarageSent(o) || n >= 3*COOP_MISC_GARAGES) continue;
#endif
		MiscGarage &e = g[n++];
		e.idx = i;
		e.type = o.m_eGarageType;
		e.state = o.m_eGarageState;
		e.pad = 0;
		e.target = o.m_nTargetModelIndex;
		GameGarageWire(o, e.box, &e.pad);
		e.door = o.m_fDoorPos;
	}
	// in chunks of COOP_MISC_GARAGES, each its own part (a chunk with none is not sent: the guest applies each garage by its index)
	static const int parts[] = { MISCPART_GARAGES, MISCPART_GARAGES2, MISCPART_GARAGES3 };
#ifndef COOP_GAME_MAP_GARAGES
	static_assert(3*COOP_MISC_GARAGES >= NUM_GARAGES, "three garage parts hold them all");
#endif
	g = (MiscGarage*)(out + sizeof(h));
	for(int c = 0; c < 3 && (c == 0 || c*COOP_MISC_GARAGES < n); c++){
		int k = Min(n - c*COOP_MISC_GARAGES, COOP_MISC_GARAGES);
		if(k < 0) k = 0;
		memcpy(g, all + c*COOP_MISC_GARAGES, k*sizeof(MiscGarage));
		SendMiscPart(h, out, parts[c], k, sizeof(MiscGarage));
	}
}

// host: parts 2, 8 and 9, the script's radar blips (not the one that marks the guest)
static void
SendMiscBlips(MiscHeader &h, uint8 *out)
{
	// chunks of COOP_MISC_BLIPS go as parts 2, 8 and 9 (VC has 75 slots, too many for one packet). A chunk holds the blips of its own
	// slots (chunk c: slots c*COOP_MISC_BLIPS on), not a share of one packed list: the guest joins each chunk's last copy, and a packed list
	// that shifted between two sends showed a blip twice or not at all, and rebuilt every blip (their arrows restarting)
	static MiscBlip b[NUMRADARBLIPS];	// style-ok: function-static, scratch, rebuilt every call
	int chunkN[(NUMRADARBLIPS + COOP_MISC_BLIPS - 1) / COOP_MISC_BLIPS] = {};
	for(int i = 0; i < NUMRADARBLIPS; i++){
		sRadarTrace &t = CRadar::ms_RadarTrace[i];
		// not the host's own side job's blips either (its fare, its destination). friendBlip is the unique index, not the slot: compared to
		// the slot it would never match, and the host's marker of the guest would reach the guest (a blue blip on whatever its stale handle names)
		if(!t.m_bInUse || t.m_eBlipType == BLIP_NONE || (friendBlip >= 0 && CRadar::GetActualBlipArrayIndex(friendBlip) == i) || CoopMultiPlayerBlip(i)
			|| CCoop::BlipHostOnly(i))
			continue;
		int c = i / COOP_MISC_BLIPS;
		MiscBlip &e = b[c*COOP_MISC_BLIPS + chunkN[c]];
		memset(&e, 0, sizeof(e));
		e.type = t.m_eBlipType;
		e.display = t.m_eBlipDisplay;
		e.dim = t.m_bDim;
		e.shortRange = COOP_BLIP_SHORT(t);
		e.color = t.m_nColor;
		e.radius = t.m_Radius;
		e.scale = t.m_wScale;
		e.sprite = t.m_eRadarSprite;
		e.handle = t.m_nEntityHandle;
		CVector pos = t.m_vecPos;
		if(t.m_eBlipType == BLIP_CAR || t.m_eBlipType == BLIP_CHAR || t.m_eBlipType == BLIP_OBJECT){
			CEntity *en = t.m_eBlipType == BLIP_CAR ? (CEntity*)CPools::GetVehicle(t.m_nEntityHandle)
				: t.m_eBlipType == BLIP_CHAR ? (CEntity*)CPools::GetPed(t.m_nEntityHandle) : (CEntity*)CPools::GetObject(t.m_nEntityHandle);
			if(!en || IsProxyEntity(en) || (en->IsVehicle() && CCoop::IsGuestCar((CVehicle*)en))) continue;	// nothing that marks the guest
			pos = en->GetPosition();
		}
		e.x = pos.x;
		e.y = pos.y;
		e.z = pos.z;
		chunkN[c]++;
	}
	for(int c = 0; c < CoopChunks(NUMRADARBLIPS, COOP_MISC_BLIPS); c++){
		int cn = chunkN[c];
		memcpy(out + sizeof(h), b + c*COOP_MISC_BLIPS, cn*sizeof(MiscBlip));
		SendMiscPart(h, out, blipParts[c], cn, sizeof(MiscBlip));	// an empty chunk still goes: the guest drops what it held there
	}
}

// host: part 3, the mission spheres
static void
SendMiscSpheres(MiscHeader &h, uint8 *out)
{
	MiscSphere *sp = (MiscSphere*)(out + sizeof(h));
	int n = 0;
	for(int i = 0; i < MAX_NUM_SCRIPT_SPHERES; i++){
		script_sphere_struct &t = CTheScripts::ScriptSphereArray[i];
		if(!t.m_bInUse) continue;
		sp[n].x = t.m_vecCenter.x;
		sp[n].y = t.m_vecCenter.y;
		sp[n].z = t.m_vecCenter.z;
		sp[n].radius = t.m_fRadius;
		n++;
	}
	SendMiscPart(h, out, MISCPART_SPHERES, n, sizeof(MiscSphere));
}

// host: part 6, the DISPLAY_TEXT lines the script is showing
static void
SendMiscTexts(MiscHeader &h, uint8 *out)
{
	MiscText *tx = (MiscText*)(out + sizeof(h));
	int n = 0;
#ifdef CoopHostOnlyTexts
	if(CoopHostOnlyTexts()){	// a menu the host alone uses: its lines mean nothing without the picture under them
		SendMiscPart(h, out, MISCPART_TEXT, 0, sizeof(MiscText));
		return;
	}
#endif
	for(int i = 0; i < MAX_NUM_INTRO_TEXT_LINES && n < COOP_MISC_TEXTS; i++){
		intro_text_line &t = CTheScripts::IntroTextLines[i];
		if(!t.m_Text[0]) continue;
		MiscText &e = tx[n++];
		memset(&e, 0, sizeof(e));
		e.scaleX = t.m_fScaleX;
		e.scaleY = t.m_fScaleY;
		e.wrapX = t.m_fWrapX;
		e.centerSize = t.m_fCenterSize;
		e.x = t.m_fAtX;
		e.y = t.m_fAtY;
		e.color[0] = t.m_sColor.r;
		e.color[1] = t.m_sColor.g;
		e.color[2] = t.m_sColor.b;
		e.color[3] = t.m_sColor.a;
		e.bgColor[0] = t.m_sBackgroundColor.r;
		e.bgColor[1] = t.m_sBackgroundColor.g;
		e.bgColor[2] = t.m_sBackgroundColor.b;
		e.bgColor[3] = t.m_sBackgroundColor.a;
		e.font = t.m_nFont;
		e.flags = t.m_bJustify<<TXB_JUSTIFY | t.m_bCentered<<TXB_CENTRED | t.m_bBackground<<TXB_BACKGROUND | t.m_bBackgroundOnly<<TXB_BACKGROUND_ONLY
			| t.m_bTextProportional<<TXB_PROPORTIONAL | t.m_bTextBeforeFade<<TXB_BEFORE_FADE | t.m_bRightJustify<<TXB_RIGHT_JUSTIFY;
		for(int j = 0; j < ARRAY_SIZE(e.text)-1 && j < SCRIPT_TEXT_MAX_LENGTH && t.m_Text[j]; j++) e.text[j] = t.m_Text[j];
	}
	SendMiscPart(h, out, MISCPART_TEXT, n, sizeof(MiscText));
}

// host: part 5, frenzy, story stats, the guest's kills, saves, radio, phones, the checklist and the restart points
static void
FillMiscGame(MiscGame &gm)
{
	memset(&gm, 0, sizeof(gm));
	gm.frenzyStatus = CDarkel::Status;
	gm.frenzyWeapon = CDarkel::WeaponType;
	gm.frenzyKills = CDarkel::KillsNeeded;
	gm.frenzyTimeLimit = CDarkel::TimeLimit;
	gm.frenzyTimeLeft = CDarkel::TimeLimit < 0 ? -1 : CDarkel::TimeLimit
		- (int32)(CTimer::GetTimeInMilliseconds() - CDarkel::TimeOfFrenzyStart);
	gm.frenzyModels[0] = CDarkel::ModelToKill;
	gm.frenzyModels[1] = CDarkel::ModelToKill2;
	gm.frenzyModels[2] = CDarkel::ModelToKill3;
	gm.frenzyModels[3] = CDarkel::ModelToKill4;
	gm.frenzyStandard = CDarkel::bStandardSoundAndMessages;
	gm.frenzyHeadshot = CDarkel::bNeedHeadShot;
	// a proper rampage's text is PAGE_00 (the engine then shows none)
	memcpy(gm.frenzyKey, CDarkel::bProperKillFrenzy ? "PAGE_00" : host.frenzyKey, 8);
	gm.missionsPassed = CStats::MissionsPassed;
	gm.missionsGiven = CStats::MissionsGiven;
	gm.totalMissions = CStats::TotalNumberMissions;
	gm.progressMade = CStats::ProgressMade;
	gm.totalProgress = CStats::TotalProgressInGame;
	gm.frenziesPassed = CStats::NumberKillFrenziesPassed;
	gm.totalFrenzies = CStats::TotalNumberKillFrenzies;
	gm.jumpsFound = CStats::NumberOfUniqueJumpsFound;
	gm.totalJumps = CStats::TotalNumberOfUniqueJumps;
	gm.industrial = CStats::IndustrialPassed;
	gm.commercial = CStats::CommercialPassed;
	gm.suburban = CStats::SuburbanPassed;
	gm.daysPassed = CStats::DaysPassed;
	memcpy(gm.lastMission, CStats::LastMissionPassedName, 8);
	gm.packages = CWorld::Players[0].m_nCollectedPackages;
	gm.totalPackages = CWorld::Players[0].m_nTotalPackages;
	gm.guestKills = host.guestKills;
	gm.guestHeadshots = host.guestHeadshots;
	memcpy(gm.guestPedKills, host.guestPedKills, sizeof(host.guestPedKills));
	gm.saveSeq = host.saveSeq;
	for(int i = 0; i < 10; i++) gm.radioPos[i] = i < NUM_RADIOS ? MusicManager.RadioPosNow(i) : 0;
	for(int i = 0; i < 50 && i < NUMPHONES; i++) gm.phoneState[i] = gPhoneInfo.m_aPhones[i].m_nState;
	gm.onMission = CCoop::OnMissionFor(true) ? 1 : CTheScripts::IsPlayerOnAMission() ? 2 : 0;	// 2: the host's own taxi job
	gm.onMissionOff = (uint16)CTheScripts::OnAMissionFlag;
	GameFillMiscGame(gm);	// III: the bridge; VC: the open interior doors
	const char *w;
	for(int i = 0, d, t; i < ARRAY_SIZE(gm.checklist) && GameChecklistRow(i, &d, &t, &w); i++) gm.checklist[i] = (uint8)Clamp(d, 0, 255);
	gm.numHospitals = Min((int)CRestart::NumberOfHospitalRestarts, 8);
	gm.numPolice = Min((int)CRestart::NumberOfPoliceRestarts, 8);
	gm.hospitalLevel = CRestart::OverrideHospitalLevel;
	gm.policeLevel = CRestart::OverridePoliceStationLevel;
	for(int i = 0; i < gm.numHospitals; i++) PackRestartPoint(gm.hospitals[i], CRestart::HospitalRestartPoints[i], CRestart::HospitalRestartHeadings[i]);
	for(int i = 0; i < gm.numPolice; i++) PackRestartPoint(gm.police[i], CRestart::PoliceRestartPoints[i], CRestart::PoliceRestartHeadings[i]);
}

static void HostRampageAmmo(void);

void
SendMisc(bool floor)
{
	if(!HavePeer()) return;
	HostRampageAmmo();
	miscFloor = floor;
	static uint8 out[COOP_MAX_PACKET];
	MiscHeader h;
	FillMiscHeader(h);
	uint32 hk = MiscHeaderKey(h);
	bool hdrChanged = !noSendChange && hk != hdrKey;
	uint32 seqBefore = miscSeqOut;

	SendMiscGarages(h, out);

	GameSendMisc(h, out);	// III: the cranes (part 1) and the Cesnas (part 7)

	SendMiscBlips(h, out);
	SendMiscSpheres(h, out);

	// part 4: what the script drew last frame (markers, coronas, lights)
	int n = numDrawSent;
	memcpy(out + sizeof(h), drawSent, n*sizeof(MiscDraw));
	SendMiscPart(h, out, MISCPART_DRAWS, n, sizeof(MiscDraw));

	SendMiscTexts(h, out);

	MiscGame gm;
	FillMiscGame(gm);
	memcpy(out + sizeof(h), &gm, sizeof(gm));
	SendMiscPart(h, out, MISCPART_GAME, 1, sizeof(gm));
	// a header change (a fade starting, a tint) goes at once, alone when no part went with it
	if(hdrChanged && !miscFloor && miscSeqOut == seqBefore){
		h.part = MISCPART_HEADER;
		h.n = 0;
		h.seq = ++miscSeqOut;
		memcpy(out, &h, sizeof(h));
		Out(out, sizeof(h));
	}
	if(miscSeqOut != seqBefore) hdrKey = hk;	// whatever went carried this header
}

void
ClearGuestBlips(void)
{
	for(int i = 0; i < numGuestBlips; i++) CRadar::ClearBlip(guestBlips[i]);
	numGuestBlips = 0;
	for(int i = 0; i < numGuestSpheres; i++) CTheScripts::RemoveScriptSphere(guestSpheres[i]);
	numGuestSpheres = 0;
	numDrawGuest = 0;
}

// guest: the host's on-a-mission flag, in this game's script space (the radar and the contact points read it)
static void
TakeHostMissionFlag(const MiscGame &gm)
{
	// this game's script was held before SET_ONMISSION_FLAG (a menu co-op start): the host's offset
	if(!CTheScripts::OnAMissionFlag && gm.onMissionOff && gm.onMissionOff + 4 <= (int)sizeof(CTheScripts::ScriptSpace)){
		CTheScripts::OnAMissionFlag = gm.onMissionOff;
		printf("[COOP] on-a-mission flag at %u from the host (this game's script never set it): contact points hide during its missions now\n",
			gm.onMissionOff);
	}
	// its own script does not run: the flag the radar reads is the host's
	bool on = gm.onMission == 1;
#ifdef CoopOwnJob
	on |= CoopOwnJob();
#endif
	guest.link.hostsTaxiJob = gm.onMission == 2;
	if(CTheScripts::OnAMissionFlag && CTheScripts::IsPlayerOnAMission() != on){
		*(int32*)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = on;
		wroteHostMission = true;
		printf("[COOP] host %s a mission\n", on ? "is on" : "is off");
	}
}

// guest: the host's hospitals and police stations are this game's restart points
static void
TakeRestartPoints(const MiscGame &gm)
{
	if(CRestart::NumberOfHospitalRestarts != gm.numHospitals || CRestart::NumberOfPoliceRestarts != gm.numPolice)
		printf("[COOP] restart points from the host: %d hospitals, %d police stations\n", gm.numHospitals, gm.numPolice);
	// the guest dies or is busted into the host's story: its hospitals and police stations
	CRestart::NumberOfHospitalRestarts = Min((int)gm.numHospitals, NUM_RESTART_POINTS);
	CRestart::NumberOfPoliceRestarts = Min((int)gm.numPolice, NUM_RESTART_POINTS);
	CRestart::OverrideHospitalLevel = gm.hospitalLevel;
	CRestart::OverridePoliceStationLevel = gm.policeLevel;
	for(int i = 0; i < CRestart::NumberOfHospitalRestarts; i++)
		TakeRestartPoint(gm.hospitals[i], CRestart::HospitalRestartPoints[i], CRestart::HospitalRestartHeadings[i]);
	for(int i = 0; i < CRestart::NumberOfPoliceRestarts; i++)
		TakeRestartPoint(gm.police[i], CRestart::PoliceRestartPoints[i], CRestart::PoliceRestartHeadings[i]);
}

// StartFrenzy caps the ammo to one clip for a player in a vehicle (a single molotov) and lets a randomizer swap the gun: the rampage's
// weapon with 30000 rounds. Returns the rounds, -1 when the weapon could not be given
static int
GiveRampageAmmo(CPlayerPed *me, int giveWep, bool holdNow)
{
	int slot = me->GetWeaponSlot((eWeaponType)giveWep);
	if(slot < 0 || slot >= COOP_WEAPON_SLOTS || me->m_weapons[slot].m_eWeaponType != (eWeaponType)giveWep)
		slot = GiveExactWeapon(me, giveWep, 30000, holdNow);
	if(slot < 0 || slot >= COOP_WEAPON_SLOTS) return -1;
	if(holdNow && me->m_nSelectedWepSlot != slot) WeaponInHand(me, giveWep);
	if(me->m_weapons[slot].m_nAmmoTotal < 25000){
		me->SetAmmo((eWeaponType)giveWep, 30000);
		me->m_weapons[slot].m_nAmmoInClip = CWeaponInfo::GetWeaponInfo((eWeaponType)giveWep)->m_nAmountofAmmunition;
	}
	return me->m_weapons[slot].m_nAmmoTotal;
}

// host: the guest can take a rampage's skull while the host sits in a vehicle, which single player never sees: StartFrenzy left the host
// one clip for the whole rampage. Topped up once, as the rampage starts; a gun a randomizer swapped in stays the host's
static int32 toppedUp;	// the start time of the rampage already seen to
static void
HostRampageAmmo(void)
{
	if(CDarkel::Status != KILLFRENZY_ONGOING){
		toppedUp = 0;
		return;
	}
	if(toppedUp == CDarkel::TimeOfFrenzyStart) return;
	toppedUp = CDarkel::TimeOfFrenzyStart;
	CPlayerPed *me = FindPlayerPed();
	int wep = (int)CDarkel::WeaponType == (int)COOP_WEAPON_UZI_DRIVEBY ? (int)COOP_WEAPON_UZI : (int)CDarkel::WeaponType;
	if(!me || !me->bInVehicle || wep <= 0 || wep >= COOP_WEAPON_TOTALWEAPONS || !CoopWeaponOK(wep)) return;
	int slot = me->GetWeaponSlot((eWeaponType)wep);
	if(slot < 0 || slot >= COOP_WEAPON_SLOTS || me->m_weapons[slot].m_eWeaponType != (eWeaponType)wep) return;
	int before = me->m_weapons[slot].m_nAmmoTotal;
	if(before >= 25000) return;
	printf("[COOP] rampage started while the host was in a vehicle: weapon %d had %d rounds, now %d\n", wep, before,
		GiveRampageAmmo(me, wep, false));
}

// guest: the host's frenzy runs in this game's own CDarkel (its HUD, sounds, the weapon it hands out), driven by the host's numbers
static void
FollowHostFrenzy(const MiscGame &gm, uint32 now)
{
	// my own death or arrest failed my copy (KillPlayer/ArrestPlayer): the host fails its own when it hears of it,
	if(gm.frenzyStatus == KILLFRENZY_ONGOING && CDarkel::Status != KILLFRENZY_ONGOING && CWorld::Players[0].m_WBState != WBSTATE_PLAYING){
		// a packet sent before that must not start it again
		if(!guest.link.frenzyHeldDead) printf("[COOP] rampage on the host while I am dead or busted: not started again here\n");
		guest.link.frenzyHeldDead = true;
	}else if(gm.frenzyStatus == KILLFRENZY_ONGOING){
		guest.link.frenzyHeldDead = false;
		if(CDarkel::Status != KILLFRENZY_ONGOING){
			char key[9];
			memcpy(key, gm.frenzyKey, 8);
			key[8] = '\0';
			int giveWep = gm.frenzyWeapon == (int)COOP_WEAPON_UZI_DRIVEBY ? (int)COOP_WEAPON_UZI : gm.frenzyWeapon;
			// the host's script loaded the weapon's model; this game runs none (an unloaded model crashes AddWeaponModel)
			if(giveWep > 0 && giveWep < COOP_WEAPON_TYPES) LoadWeaponModels(giveWep);
			eWeaponType startWep = (gm.frenzyWeapon > 0 && gm.frenzyWeapon < COOP_WEAPON_TOTALWEAPONS)
				|| gm.frenzyWeapon == (int)COOP_WEAPON_UZI_DRIVEBY || gm.frenzyWeapon == (int)COOP_WEAPON_RUNOVERBYCAR
				? (eWeaponType)gm.frenzyWeapon : COOP_WEAPON_UNARMED;
			CDarkel::StartFrenzy(startWep,
				gm.frenzyTimeLimit, gm.frenzyKills, gm.frenzyModels[0], key[0] ? TheText.Get(key) : nil, gm.frenzyModels[1],
				gm.frenzyModels[2], gm.frenzyModels[3], gm.frenzyStandard != 0, gm.frenzyHeadshot != 0);
			int ammo = -1;
			CPlayerPed *me = FindPlayerPed();
			if(me && giveWep > 0 && giveWep < COOP_WEAPON_TOTALWEAPONS && CoopWeaponOK(giveWep)){
				ammo = GiveRampageAmmo(me, giveWep, !me->bInVehicle || gm.frenzyWeapon == (int)COOP_WEAPON_UZI_DRIVEBY);
			}
			printf("[COOP] rampage from the host: weapon %d, %d kills, %d ms left, text %s (ammo %d)\n",
				gm.frenzyWeapon, gm.frenzyKills, gm.frenzyTimeLeft, key, ammo);
		}
		// at least 1 while the host's is on: the host's last kill lands after its CDarkel::Update, so one packet says "on, 0 left"; with 0
		// here this game passed the rampage itself and the host's pass below found it over
		CDarkel::KillsNeeded = Max((int)gm.frenzyKills, 1);
		if(gm.frenzyTimeLimit >= 0){	// the host's time left (the host decides when time is up: CDarkel::Update never fails it here)
			CDarkel::TimeLimit = gm.frenzyTimeLimit;
			int32 start = (int32)now - (gm.frenzyTimeLimit - gm.frenzyTimeLeft);
			if(Abs(start - CDarkel::TimeOfFrenzyStart) > 300) CDarkel::TimeOfFrenzyStart = start;
		}
	}else if(CDarkel::Status == KILLFRENZY_ONGOING){
		if(gm.frenzyStatus == KILLFRENZY_PASSED) CDarkel::KillsNeeded = 0;	// CDarkel::Update passes it here: sound, text, the weapon back
		else{
			CDarkel::ResetOnPlayerDeath();	// failed or called off: the weapon back
			if(CDarkel::bStandardSoundAndMessages) DMAudio.PlayFrontEndSound(SOUND_RAMPAGE_FAILED, 0);
		}
		printf("[COOP] rampage %s on the host\n", gm.frenzyStatus == KILLFRENZY_PASSED ? "passed" : "failed");
	}
}

// guest: the story is shared: its progress is the host's
static void
TakeStoryStats(const MiscGame &gm)
{
	CStats::MissionsPassed = gm.missionsPassed;
	CStats::MissionsGiven = gm.missionsGiven;
	CStats::TotalNumberMissions = gm.totalMissions;
	CStats::ProgressMade = gm.progressMade;
	CStats::TotalProgressInGame = gm.totalProgress;
	CStats::NumberKillFrenziesPassed = gm.frenziesPassed;
	CStats::TotalNumberKillFrenzies = gm.totalFrenzies;
	CStats::NumberOfUniqueJumpsFound = gm.jumpsFound;
	CStats::TotalNumberOfUniqueJumps = gm.totalJumps;
	CStats::IndustrialPassed = gm.industrial;
	CStats::CommercialPassed = gm.commercial;
	CStats::SuburbanPassed = gm.suburban;
	CStats::DaysPassed = gm.daysPassed;
}

// guest: the host's phones' states (the same phones ring here)
static void
TakePhoneStates(const MiscGame &gm)
{
	for(int i = 0; i < 50 && i < NUMPHONES && i < gPhoneInfo.m_nMax; i++){
		if(gPhoneInfo.m_aPhones[i].m_nState != (PhoneState)gm.phoneState[i] && coopAudit)
			printf("[COOP] phone %d state %d\n", i, gm.phoneState[i]);
		gPhoneInfo.m_aPhones[i].m_nState = (PhoneState)gm.phoneState[i];
	}	// the same phones ring here (the pickup is the host's: CPhoneInfo::Update skips it for a guest)
}

// guest: its kills, its profile's plus what its hits killed on the host this session
static void
TakeGuestKills(const MiscGame &gm)
{
	int32 kills = CoopKillsShown(guest.profileKills, gm.guestKills);
	if(CStats::PeopleKilledByPlayer != kills) printf("[COOP] guest kills now %d (was %d)\n", kills, (int)CStats::PeopleKilledByPlayer);
	CStats::PeopleKilledByPlayer = kills;
	CStats::HeadsPopped = CoopKillsShown(guest.profileHeadshots, gm.guestHeadshots);
	for(int i = 0; i < NUM_PEDTYPES; i++) CStats::PedsKilledOfThisType[i] = CoopKillsShown(guest.profilePedKills[i], gm.guestPedKills[i]);
}

// guest: its profile is saved each time the host saves (not for the save it already had when linking)
static void
SaveWithHost(const MiscGame &gm)
{
	uint32 &seenSave = guest.link.seenSave;
	if(!guest.link.saveInit){
		guest.link.saveInit = true;
		seenSave = gm.saveSeq;
	}
	if(gm.saveSeq != seenSave){
		seenSave = gm.saveSeq;
		SaveGuestProfile(true);
	}
}

// guest: the host's story state (misc part 5): mission flag, restart points, rampage, stats, phones, radio, packages, kills, saves
static void
GuestGameState(const MiscGame &gm)
{
	GameApplyMiscGame(gm);
	uint32 now = CTimer::GetTimeInMilliseconds();
	TakeHostMissionFlag(gm);
	TakeRestartPoints(gm);
	FollowHostFrenzy(gm, now);
	TakeStoryStats(gm);
	TakePhoneStates(gm);
	// in separate cars each hears its own radio: nothing is aligned (a re-seek every 15 s would restart the guest's song)
	bool sharedCar = FindPlayerVehicle() && proxy && proxy->bInVehicle && proxy->m_pMyVehicle == FindPlayerVehicle();
	// the host's station clocks, aged by the way here
	for(int i = 0; sharedCar && i < NUM_RADIOS && i < 10; i++) MusicManager.SyncRadioPosition(i, gm.radioPos[i] + (uint32)(rttMs/2));
	memcpy(CStats::LastMissionPassedName, gm.lastMission, 8);
	memcpy(hostChecklist, gm.checklist, sizeof(hostChecklist));
	// the guest's pickup message and the all-found bonus go by these
	CWorld::Players[0].m_nCollectedPackages = gm.packages;
	CWorld::Players[0].m_nTotalPackages = gm.totalPackages;
	TakeGuestKills(gm);
	SaveWithHost(gm);
}

// rides along with every misc packet: the host clock (a step at most every 200 ms: the smoothing was tuned for 4 Hz), time scale, screen
// fade and blur
static void
ApplyMiscHeader(const MiscHeader &h)
{
	uint32 nowMs = NowMs();
	if(!guest.link.clockAt || (int32)(nowMs - guest.link.clockAt) >= 200){
		guest.link.clockAt = nowMs;
		int32 off = (int32)(h.hostMs - CTimer::GetTimeInMilliseconds());
		int32 d = off - guest.link.clockOffset;
		guest.link.clockOffset = (d > 500 || d < -500 || !guest.link.clockOffsetKnown) ? off : guest.link.clockOffset + d/8;
		guest.link.clockOffsetKnown = true;
	}
	if(CTimer::GetTimeScale() != h.timeScale) CTimer::SetTimeScale(h.timeScale);
	// the host's draw distance (both players see the same world as far): the guest's own comes back when the link ends (CCoop::Process)
	if(CoopFinite(&h.lodScale, 1) && h.lodScale >= 0.5f && h.lodScale <= 4.0f && CRenderer::ms_lodDistScale != h.lodScale){
		if(coopAudit) printf("[COOP] draw distance %.2f from the host (mine %.2f)\n", h.lodScale, CRenderer::ms_lodDistScale);
		CRenderer::ms_lodDistScale = h.lodScale;
		guestLodHeld = true;
	}
	// follow the host's screen fade (otherwise a fade-out stays black forever: the fade-in belongs to the script)
	if(h.blur){
		if(TheCamera.m_BlurType != h.blur){
			TheCamera.SetMotionBlur(0, 0, 0, 0, h.blur);
			if(coopAudit) printf("[COOP] blur type %d from host\n", h.blur);
		}
	}
	else if(ScriptBlur(TheCamera.m_BlurType)) TheCamera.SetMotionBlur(0, 0, 0, 0, MOTION_BLUR_NONE);
	if(guest.link.ownFadeUntil && (int32)(nowMs - guest.link.ownFadeUntil) < 0) return;	// this game's own fade
	TheCamera.SetFadeColour(h.fadeR, h.fadeG, h.fadeB);	// (after the own-fade check: the wasted fade is white)
	if(h.fadeDir == 0){
		if(Abs(TheCamera.m_fFLOATingFade - h.fade) > 2.0f || TheCamera.m_bFading){
			TheCamera.m_bFading = false;
			TheCamera.m_fFLOATingFade = h.fade;
			CDraw::FadeValue = (uint8)h.fade;
		}
		// the sound went out with a fade whose fade-in never ran here (snapped above, or the script's music-fade switch came between): the
		// guest played on mute until a save's own fade
		if(h.fade <= 0.0f && !TheCamera.m_bMusicFading && TheCamera.m_fFLOATingFadeMusic > 0.0f){
			TheCamera.m_fFLOATingFadeMusic = 0.0f;
			DMAudio.SetEffectsFadeVol(127);
			DMAudio.SetMusicFadeVol(127);
			printf("[COOP] sound was still faded out on a clear screen: back on\n");
		}
	}else{
		int dir = h.fadeDir == 1 ? FADE_IN : FADE_OUT;
		// the host's fade is still running after this game's (shorter, started later) one ended: not a new fade (headers now arrive between
		// the 4 Hz ones)
		bool again = dir == guest.link.fadeDirSeen && CoopWithin(nowMs, guest.link.fadeStartAt, (int32)(h.fadeTime*1000.0f) + 200);
		if((!TheCamera.m_bFading || TheCamera.m_iFadingDirection != dir) && !again){
			guest.link.fadeDirSeen = dir;
			guest.link.fadeStartAt = nowMs;
			float left = dir == FADE_IN ? h.fade/255.0f : (255.0f - h.fade)/255.0f;	// what is left of the host's fade
			TheCamera.m_fFLOATingFade = h.fade;
			if(coopAudit) printf("[COOP] fade %s from the host at wall %u\n", dir == FADE_IN ? "in" : "out", nowMs);
			TheCamera.Fade(Max(0.05f, h.fadeTime*left), dir);
			TheCamera.m_fTimeToFadeOut = Max(0.05f, h.fadeTime*left);
		}
	}
}

static void
ApplyGarages(const uint8 *body, int n)	// part 0
{
	for(int i = 0; i < n; i++){
		MiscGarage e;
		memcpy(&e, body + i*sizeof(e), sizeof(e));
		if(e.idx >= NUM_GARAGES) continue;
		if(e.idx == CGarages::NumGarages){
			GameAddGarage(e.box, e.pad, e.type, e.target);
			printf("[COOP] garage %d built (type %d)\n", e.idx, e.type);
		}
		if(e.idx >= CGarages::NumGarages) continue;
		CGarage &o = CGarages::aGarages[e.idx];
		if(o.m_eGarageType != e.type) CGarages::ChangeGarageType(e.idx, e.type, e.target);
		if(o.m_eGarageState != e.state && coopAudit) printf("[COOP] garage %d state %d -> %d\n", e.idx, o.m_eGarageState, e.state);
		o.m_eGarageState = e.state;
		garageDoorGoal[e.idx] = e.door;
		garageDoorGoalAt[e.idx] = NowMs();
	}
}

static void ApplyBlips(const uint8 *body, int n);


template<int c>
static void
ApplyBlipChunk(const uint8 *body, int n)	// chunk c of the host's blips; the whole list is applied from what each chunk last said
{
	MiscBlip (*stage)[COOP_MISC_BLIPS] = guest.link.blipStage;
	int *stageN = guest.link.blipStageN;
	memcpy(stage[c], body, n*sizeof(MiscBlip));
	stageN[c] = n;
	static MiscBlip all[ARRAY_SIZE(blipParts)*COOP_MISC_BLIPS];	// style-ok: function-static, scratch, rebuilt every call
	int total = 0;
	for(int k = 0; k < (int)ARRAY_SIZE(blipParts); k++){
		memcpy(all + total, stage[k], stageN[k]*sizeof(MiscBlip));
		total += stageN[k];
	}
	ApplyBlips((const uint8*)all, total);
}

// guest, by slot: an entity blip shown as a spot (no copy of the entity here)
static struct { uint16 index; uint8 type; } blipStandsFor[NUMRADARBLIPS];
int
CCoop::BlipStandsFor(int slot)
{
	return !isHost && blipStandsFor[slot].type
		&& blipStandsFor[slot].index == CRadar::ms_RadarTrace[slot].m_BlipIndex ? blipStandsFor[slot].type
		: 0;
}

// Keep the guest's blips while nothing about them changed: a rebuilt blip gets a new id, and its 3D arrow/cylinder restarts
// its bobbing and pulsing from zero every time (four times a second it would look far faster than on the host).
struct BlipKey {
	int type, handle, resolved;	// the blip's kind, the host's id of its entity, that entity's handle here (0: not here)
	uint32 color;
	uint8 display, dim, shortRange;
	int16 scale;
	uint16 sprite;
	int radius, px, py, pz;	// radius in tenths of a metre; a fixed marker's place in whole metres (0 for an entity's)
};

// guest: the key of each host blip, its entity resolved to this game's mirror; coordFallback[i] set where it is shown at its coordinates
static void
MakeBlipKeys(const uint8 *body, int nn, BlipKey *nk, bool *coordFallback)
{
	for(int i = 0; i < nn; i++){
		MiscBlip e;
		memcpy(&e, body + i*sizeof(e), sizeof(e));
		if(e.sprite >= COOP_RADAR_SPRITE_COUNT) e.sprite = 0;	// indexes CRadar::RadarSprites when drawn
		int handle = 0;
		if(e.type == BLIP_CAR){
			MirrorVeh *mv = FindMirrorVehById(e.handle);
			if(mv) handle = CPools::GetVehicleRef(mv->veh);
		}else if(e.type == BLIP_CHAR){
			MirrorPed *mp = FindMirrorPedById(e.handle);
			if(mp) handle = CPools::GetPedRef(mp->ped);
		}
		bool entity = e.type == BLIP_CAR || e.type == BLIP_CHAR;
		coordFallback[i] = (entity && !handle) || e.type == BLIP_OBJECT;
		BlipKey &k = nk[i];
		memset(&k, 0, sizeof(k));
		k.type = e.type;
		k.handle = e.handle;
		k.resolved = handle;
		k.color = e.color;
		k.display = e.display;
		k.dim = e.dim;
		k.shortRange = e.shortRange;
		k.scale = e.scale;
		k.sprite = e.sprite;
		k.radius = (int)(e.radius*10.0f);
		// fixed marker: moving it is a new marker
		if(!coordFallback[i] && !entity){
			k.px = (int)e.x;
			k.py = (int)e.y;
			k.pz = (int)e.z;
		}
	}
}

// guest: nothing about the blips changed: only those standing in for a missing entity follow its coordinates (keyIdx: their blip ids)
static void
FollowStandInBlips(const uint8 *body, int nn, const bool *coordFallback, const int *keyIdx)
{
	for(int i = 0; i < nn; i++){
		if(!coordFallback[i] || keyIdx[i] < 0) continue;
		MiscBlip e;
		memcpy(&e, body + i*sizeof(e), sizeof(e));
		int slot = CRadar::GetActualBlipArrayIndex(keyIdx[i]);
		if(slot < 0) continue;
		sRadarTrace &t = CRadar::ms_RadarTrace[slot];
		t.m_vecPos = CVector(e.x, e.y, e.z);
		t.m_vec2DPos = COOP_BLIP_POS(e.x, e.y);
	}
}

static void
ApplyBlips(const uint8 *body, int n)	// parts 2, 8, 9: the script's radar blips
{
	typedef BlipKey Key;
	static Key keys[NUMRADARBLIPS];
	static int keyIdx[NUMRADARBLIPS], keyCount;
	Key nk[NUMRADARBLIPS];
	bool coordFallback[NUMRADARBLIPS];
	int nn = Min((int)n, (int)NUMRADARBLIPS);
	MakeBlipKeys(body, nn, nk, coordFallback);
	int created = 0;
	for(int i = 0; i < keyCount; i++) created += keyIdx[i] >= 0;
	bool same = keyCount == nn && numGuestBlips == created;	// numGuestBlips drops to 0 when something else cleared them
	for(int i = 0; same && i < nn; i++) if(memcmp(&keys[i], &nk[i], sizeof(Key))) same = false;
	if(same){	// only blips that stand in for a missing entity follow it
		FollowStandInBlips(body, nn, coordFallback, keyIdx);
		return;
	}
	if(coopAudit) printf("[COOP] guest blips rebuilt (%d from the host)\n", nn);
	ClearGuestBlips();
	keyCount = 0;
	for(int i = 0; i < nn; i++){
		MiscBlip e;
		memcpy(&e, body + i*sizeof(e), sizeof(e));
		if(e.sprite >= COOP_RADAR_SPRITE_COUNT) e.sprite = 0;
		int type = e.type;
		int idx;
		if((type == BLIP_CAR || type == BLIP_CHAR) && nk[i].resolved)
			idx = CRadar::SetEntityBlip((eBlipType)type, nk[i].resolved, e.color, (eBlipDisplay)e.display);
		else{	// coordinates, or an entity this game doesn't have: where it was last seen
			if(type == BLIP_CAR || type == BLIP_CHAR || type == BLIP_OBJECT) type = BLIP_COORD;
			idx = CRadar::SetCoordBlip((eBlipType)type, CVector(e.x, e.y, e.z), e.color, (eBlipDisplay)e.display);
		}
		keys[keyCount] = nk[i];
		keyIdx[keyCount] = -1;
		if(idx >= 0){
			int slot = CRadar::GetActualBlipArrayIndex(idx);
			if(slot >= 0){
				sRadarTrace &t = CRadar::ms_RadarTrace[slot];
				t.m_nColor = e.color;
				t.m_bDim = e.dim;
				COOP_BLIP_SET_SHORT(t, e.shortRange);
				t.m_Radius = e.radius;
				t.m_wScale = e.scale;
				t.m_eRadarSprite = e.sprite;
				guestBlips[numGuestBlips++] = idx;
				blipStandsFor[slot].index = t.m_BlipIndex;
				blipStandsFor[slot].type = type != e.type ? e.type : 0;
				keyIdx[keyCount] = idx;
			}
		}
		keyCount++;
	}
}

static void
ApplySpheres(const uint8 *body, int n)	// part 3: mission spheres
{
	for(int i = 0; i < numGuestSpheres; i++) CTheScripts::RemoveScriptSphere(guestSpheres[i]);
	numGuestSpheres = 0;
	for(int i = 0; i < n && numGuestSpheres < MAX_NUM_SCRIPT_SPHERES; i++){
		MiscSphere e;
		memcpy(&e, body + i*sizeof(e), sizeof(e));
		int32 idx = CTheScripts::AddScriptSphere(0xC0000000u + i, CVector(e.x, e.y, e.z), e.radius);
		if(idx >= 0) guestSpheres[numGuestSpheres++] = idx;
	}
}

static void
ApplyDraws(const uint8 *body, int n)	// part 4: what the script drew last frame
{
	memcpy(drawGuest, body, n*sizeof(MiscDraw));
	numDrawGuest = n;
	drawGuestTime = NowMs();
}

// audit, always on: the host's locate marker (a shop's, a mission's) within 15 m of me leaves the host's draws for 1.5 s, and comes back
static void
WatchLocateMarker(void)
{
	CVector me = FindPlayerCoors();
	uint32 now = NowMs();
	bool fresh = CoopWithin(now, drawGuestTime, SCRIPT_DRAW_FRESH_MS);
	for(int i = 0; fresh && i < numDrawGuest; i++){
		MiscDraw &d = drawGuest[i];
		CVector pos(d.x, d.y, d.z);
		if(d.type != DRAWT_LOCATE || (pos - me).Magnitude() > COOP_LOCATE_NEAR_M) continue;
		if(guest.link.locateMarkerGone) printf("[COOP] locate marker at %.0f %.0f %.0f back in the host's draws\n", d.x, d.y, d.z);
		else if((pos - guest.link.locateMarker).Magnitude() > 1.0f)
			printf("[COOP] locate marker at %.0f %.0f %.0f in the host's draws (draw %d of %d, %.0f m away, %d markers active)\n",
				d.x, d.y, d.z, i, numDrawGuest, (pos - me).Magnitude(), C3dMarkers::NumActiveMarkers);
		guest.link.locateMarker = pos;
		guest.link.locateMarkerAt = now;
		guest.link.locateMarkerGone = false;
		return;
	}
	if(guest.link.locateMarkerAt && !guest.link.locateMarkerGone && (int32)(now - guest.link.locateMarkerAt) > 1500
		&& (guest.link.locateMarker - me).Magnitude() < COOP_LOCATE_NEAR_M){
		guest.link.locateMarkerGone = true;
		printf("[COOP] locate marker at %.0f %.0f %.0f: not in the host's draws for 1.5 s (%d draws, %d ms old, controls held %d)\n",
			guest.link.locateMarker.x, guest.link.locateMarker.y, guest.link.locateMarker.z, numDrawGuest, (int)(now - drawGuestTime),
			(int)remote.ctrlLock);
	}
}

static void
ApplyText(const uint8 *body, int n)	// part 6: DISPLAY_TEXT lines
{
	if(n && !numTextGuest) printf("[COOP] script text from the host (%d line(s))\n", n);
	memcpy(textGuest, body, n*sizeof(MiscText));
	numTextGuest = n;
	textGuestTime = NowMs();
}


// parts 5 and 10: MiscGame's halves, applied once both came (each half then applies with the other's last copy; gameJoin, gameHalf)
static void
ApplyGameHalf(int k, const uint8 *body)
{
	if(k == 0) memcpy(gameJoin, body, MISC_GAME_A);
	else memcpy(gameJoin + MISC_GAME_A, body, sizeof(MiscGame) - MISC_GAME_A);
	gameHalf[k] = true;
	if(!gameHalf[0] || !gameHalf[1]) return;
	MiscGame gm;
	memcpy(&gm, gameJoin, sizeof(gm));
	static bool said;
	if(!said){
		said = true;
		printf("[COOP] game state from the host (missions passed %d, saves %u)\n", gm.missionsPassed, gm.saveSeq);
	}
	GuestGameState(gm);
}
static void ApplyGameA(const uint8 *body, int) { ApplyGameHalf(0, body); }
static void ApplyGameB(const uint8 *body, int) { ApplyGameHalf(1, body); }

// The misc packet's parts, each sent as its own packet under the shared header: the entry struct (a packet must hold exactly
// h.n of them), the most entries a part may carry, and what applies it on the guest.
static const struct { int part; int entrySize; int maxN; void (*apply)(const uint8 *body, int n); } miscParts[] = {
	{ MISCPART_GARAGES, sizeof(MiscGarage), COOP_MISC_GARAGES, ApplyGarages },
	{ MISCPART_GARAGES2, sizeof(MiscGarage), COOP_MISC_GARAGES, ApplyGarages },
	{ MISCPART_GARAGES3, sizeof(MiscGarage), COOP_MISC_GARAGES, ApplyGarages },
	{ MISCPART_BLIPS0, sizeof(MiscBlip), COOP_MISC_BLIPS, ApplyBlipChunk<0> },
	{ MISCPART_BLIPS1, sizeof(MiscBlip), COOP_MISC_BLIPS, ApplyBlipChunk<1> },
	{ MISCPART_BLIPS2, sizeof(MiscBlip), COOP_MISC_BLIPS, ApplyBlipChunk<2> },
	{ COOP_MISCPART_BLIPS3, sizeof(MiscBlip), COOP_MISC_BLIPS, ApplyBlipChunk<3> },
	{ COOP_MISCPART_BLIPS4, sizeof(MiscBlip), COOP_MISC_BLIPS, ApplyBlipChunk<4> },
	{ COOP_MISCPART_BLIPS5, sizeof(MiscBlip), COOP_MISC_BLIPS, ApplyBlipChunk<5> },
	{ MISCPART_SPHERES, sizeof(MiscSphere), MAX_NUM_SCRIPT_SPHERES, ApplySpheres },
	{ MISCPART_DRAWS, sizeof(MiscDraw), COOP_MAX_DRAWS, ApplyDraws },
	{ MISCPART_GAME, MISC_GAME_A, 1, ApplyGameA },
	{ MISCPART_GAME2, (int)sizeof(MiscGame) - MISC_GAME_A, 1, ApplyGameB },
	{ MISCPART_TEXT, sizeof(MiscText), COOP_MISC_TEXTS, ApplyText },
};

void
HandleMiscPacket(const uint8 *buf, int n)
{
	MiscHeader h;
	if(n < (int)sizeof(h) || !guest.guestActive) return;
	memcpy(&h, buf, sizeof(h));
	const uint8 *body = buf + sizeof(h);
	if(coopAudit){
		static uint32 lastM;
		if(CoopEvery(lastM, 3000)){
			printf("[COOP] misc part %d n %d (garages here %d, cranes %d, blips %d, spheres %d, draws %d, offset %d, timescale %.2f)\n",
				h.part, h.n, (int)CGarages::NumGarages, (int)CCranes::NumCranes, numGuestBlips, numGuestSpheres, numDrawGuest,
				(int)guest.link.clockOffset, h.timeScale);
		}
	}
	// a reordered older packet would undo a newer fade or door
	auto fresh = [&](uint32 &last,
		bool &known){ if(known && !CoopNewer(h.seq, last)) return false; last = h.seq; known = true; return true; };
	if(h.part != MISCPART_HEADER && h.part > COOP_MISCPART_MAX) return;
	// every packet carries the host's current header (fade, tint, time scale): it applies as it comes, not at part 0's 4 Hz
	if(fresh(guest.link.miscHdrSeq, guest.link.miscHdrKnown)) ApplyMiscHeader(h);
	if(h.part == MISCPART_HEADER) return;
	if(!fresh(guest.link.miscSeq[h.part], guest.link.miscSeqKnown[h.part])) return;
	for(int i = 0; i < (int)ARRAY_SIZE(miscParts); i++)
		if(miscParts[i].part == h.part){
			if(h.n <= miscParts[i].maxN && n == (int)(sizeof(h) + h.n*miscParts[i].entrySize)) miscParts[i].apply(body, h.n);
			return;
		}
	GameMiscPart(h.part, body, n - (int)sizeof(h));	// a part only this game has (it checks the size)
}

// guest, audit: what the guest sees every 3 s (mirrors near it, its player's and car's state, its level and pools)
static void
AuditGuestView(void)
{
	static uint32 lastLv;
	if(CoopEvery(lastLv, 3000)){
		int mv = 0, mp = 0;
		for(int i = 0; i < COOP_MIRROR_VEHS; i++) if(guest.mirrorVehs[i].veh) mv++;
		for(int i = 0; i < COOP_MIRROR_PEDS; i++) if(guest.mirrorPeds[i].ped) mp++;
		for(int i = 0; i < COOP_MIRROR_PEDS; i++){	// test: the mirrored people close to me
			CPed *mp = guest.mirrorPeds[i].ped;
			if(mp && (mp->GetPosition() - FindPlayerCoors()).Magnitude() < 20.0f)
				printf("[COOP] mirror ped %d %s: state %d, in car %d, entering %d, exiting %d, dist %.1f, rw %d\n",
					guest.mirrorPeds[i].id, CModelInfo::GetModelInfo(mp->GetModelIndex())->GetModelName(), mp->m_nPedState,
					(int)mp->bInVehicle, (int)guest.mirrorPeds[i].entering, (int)guest.mirrorPeds[i].exiting,
					(mp->GetPosition() - FindPlayerCoors()).Magnitude(), mp->m_rwObject != nil);
		}
		{
			ForEachVehicle([&](CVehicle *q){
				if((q->GetPosition() - FindPlayerCoors()).Magnitude() < 30.0f)
					printf("[COOP] guest sees car %s at %.0f %.0f %.0f: mirror %d, collision %d, status %d, locked %d lock %d, driver %s, passengers %d, rw %d\n",
						CModelInfo::GetModelInfo(q->GetModelIndex())->GetModelName(), q->GetPosition().x, q->GetPosition().y,
						q->GetPosition().z, FindMirrorVeh(q) != nil, (int)q->bUsesCollision, (int)q->GetStatus(), (int)q->bIsLocked,
						(int)q->m_nDoorLock, q->pDriver ? CModelInfo::GetModelInfo(q->pDriver->GetModelIndex())->GetModelName() : "-",
						(int)q->m_nNumPassengers, q->m_rwObject != nil);
			});
		}
		if(FindPlayerPed())
			printf("[COOP] guest player: controls disabled mask %x, ignoredByEveryone %d, ignoredByCops %d, wanted %d, collision %d, state %d, playingIntro %d, cutscene running %d processing %d, mission %d, objective %d, wants car %d, door %d, fade %.0f fading %d\n",
				(unsigned)CPad::GetPad(0)->DisablePlayerControls, (int)FindPlayerPed()->m_pWanted->m_bIgnoredByEveryone,
				(int)FindPlayerPed()->m_pWanted->m_bIgnoredByCops, FindPlayerPed()->m_pWanted->GetWantedLevel(),
				(int)FindPlayerPed()->bUsesCollision, (int)FindPlayerPed()->m_nPedState, (int)CGame::playingIntro,
				(int)CCutsceneMgr::IsRunning(), (int)CCutsceneMgr::IsCutsceneProcessing(), (int)CTheScripts::IsPlayerOnAMission(),
				(int)FindPlayerPed()->m_objective, FindPlayerPed()->m_carInObjective != nil, (int)FindPlayerPed()->m_vehDoor,
				TheCamera.m_fFLOATingFade, (int)TheCamera.m_bFading);
		if(FindPlayerVehicle())
			printf("[COOP] guest drives: car has %d passengers, driver %d; host avatar: %s, in car %d, visible %d, model %d, in this car %d\n",
				(int)FindPlayerVehicle()->m_nNumPassengers, FindPlayerVehicle()->pDriver != nil, proxy ? "exists" : "none",
				proxy && proxy->bInVehicle, proxy && proxy->bIsVisible, proxy && proxy->m_rwObject != nil,
				proxy && proxy->m_pMyVehicle == FindPlayerVehicle());
		printf("[COOP] guest level %d collision %d (zone %d), mirrors: %d cars %d peds, sector nodes %d/%d, cutscene processing %d, at %.0f %.0f\n",
			(int)CGame::currLevel, (int)CCollision::ms_collisionInMemory, (int)CTheZones::m_CurrLevel, mv, mp,
			CPools::GetEntryInfoNodePool()->GetNoOfUsedSpaces(), CPools::GetEntryInfoNodePool()->GetSize(),
			(int)CCutsceneMgr::IsCutsceneProcessing(), FindPlayerCoors().x, FindPlayerCoors().y);
	}
}

// guest: heals the stuck states nothing else would clear (a lost landing, a cutscene running or processing without one loaded)
static void
HealStuckStates(void)
{
	// the held start of the host's cutscene: started once its data has loaded
	// (the heals below go on meanwhile: a lost landing flag waited out the whole hold)
	if(pendingCutStart.type){
		if(!CCutsceneMgr::HasLoaded()){
			if((int32)(NowMs() - pendingCutStartAt) > 10000) pendingCutStart.type = 0;
		}else{
			pendingCutStart.type = 0;
			CCutsceneMgr::ms_cutsceneLoadStatus = 1;
			printf("[COOP] the host's cutscene's start held %u ms for its data: started\n", NowMs() - pendingCutStartAt);
		}
	}
	// the landing animation's finish callback can be lost (anims reset on entry); bIsLanding then blocks every objective, so the guest can
	// never enter a car
	{
		// this game's own player: cleared whenever it is not landing
		static uint32 landSince;
		CPed *me = FindPlayerPed();
		// a cutscene pauses the player: its landing finishes after (a landing begun as one starts would be healed)
		if(StuckFor(me && me->bIsLanding && !CCutsceneMgr::IsRunning(), landSince, 2000)){
			char buf[256];
			int n = 0;
			if(me->m_rwObject)
				for(CAnimBlendAssociation *as = RpAnimBlendClumpGetFirstAssociation(me->GetClump()); as
					&& n < 220; as = RpAnimBlendGetNextAssociation(as))
				n = CoopAppended(n,
					snprintf(buf + n, sizeof(buf) - n, " %d@%.2f(t %.2f/%.2f%s)", as->animId, as->blendAmount, as->currentTime,
						as->hierarchy->totalLength, as->IsRunning() ? "" : " stopped"),
					sizeof(buf));
			buf[n] = 0;
			// the anims name what lost the landing's end
			printf("[COOP] guest stuck landing, cleared (state %d, move state %d, speed %.2f, in air %d, anims%s)\n",
				me->m_nPedState, me->m_nMoveState, me->m_vecMoveSpeed.Magnitude(), (int)me->bIsInTheAir, n ? buf : " none");
			me->bIsLanding = false;
		}
	}
	// a cutscene that is "running" without anything loaded: nothing will ever clear it, and the camera stays under its control (black
	// screen)
	{
		// this game's cutscene manager: cleared whenever the state ends
		static uint32 runStuck;
		if(StuckFor(CCutsceneMgr::IsRunning() && !CCutsceneMgr::HasLoaded(), runStuck, 3000)){
			CCutsceneMgr::ForceStop();
			printf("[COOP] cutscene was running with nothing loaded, stopped\n");
		}
	}
	{	// "cutscene processing" without a cutscene (a missed clear) stops island changes and everything keyed to them
		// this game's cutscene manager: cleared whenever the state ends
		static uint32 stuckSince;
		if(StuckFor(CCutsceneMgr::IsCutsceneProcessing() && !CCutsceneMgr::HasLoaded() && !CCutsceneMgr::IsRunning(), stuckSince, 6000)){
			CCutsceneMgr::StopCutsceneProcessing();
			printf("[COOP] cutscene processing was stuck, reset\n");
		}
	}
}

// guest: the host's DISPLAY_TEXT lines into this game's own (the script that fills them runs on the host only)
static void
ApplyHostTexts(void)
{
	for(int i = 0; i < MAX_NUM_INTRO_TEXT_LINES; i++)
		CTheScripts::IntroTextLines[i].Reset();
	if(CoopWithin(NowMs(), textGuestTime, SCRIPT_DRAW_FRESH_MS))
		for(int i = 0; i < numTextGuest; i++){
			MiscText &e = textGuest[i];
			intro_text_line &t = CTheScripts::IntroTextLines[i];
			t.m_fScaleX = e.scaleX;
			t.m_fScaleY = e.scaleY;
			t.m_fWrapX = e.wrapX;
			t.m_fCenterSize = e.centerSize;
			t.m_fAtX = e.x;
			t.m_fAtY = e.y;
			t.m_sColor = CRGBA(e.color[0], e.color[1], e.color[2], e.color[3]);
			t.m_sBackgroundColor = CRGBA(e.bgColor[0], e.bgColor[1], e.bgColor[2], e.bgColor[3]);
			t.m_nFont = e.font;
			t.m_bJustify = e.flags & TXF_JUSTIFY;
			t.m_bCentered = e.flags & TXF_CENTRED;
			t.m_bBackground = e.flags & TXF_BACKGROUND;
			t.m_bBackgroundOnly = e.flags & TXF_BACKGROUND_ONLY;
			t.m_bTextProportional = e.flags & TXF_PROPORTIONAL;
			t.m_bTextBeforeFade = e.flags & TXF_BEFORE_FADE;
			t.m_bRightJustify = e.flags & TXF_RIGHT_JUSTIFY;
			e.text[ARRAY_SIZE(e.text)-1] = 0;
			// m_Text is 100 long in VC: 128 wrote past it
			for(int j = 0; j < ARRAY_SIZE(e.text) && j < SCRIPT_TEXT_MAX_LENGTH; j++) t.m_Text[j] = e.text[j];
		}
}

// guest, always on: a locate marker drawn away from its place, once per marker id
static void
AuditLocateMarker(uint32 id, const CVector &pos)
{
	for(C3dMarker &m : C3dMarkers::m_aMarkerArray)	// audit, always on: once per id
		if(m.m_bIsUsed && m.m_nIdentifier == id
			&& ((CVector2D)m.m_Matrix.GetPosition() - (CVector2D)pos).MagnitudeSqr() > 1.0f){
			static uint32 said[8];
			static int nSaid;
			bool known = false;
			for(uint32 s : said) known |= s == id;
			if(!known){
				said[nSaid++ % ARRAY_SIZE(said)] = id;
				printf("[COOP] locate marker for %.0f %.0f %.0f drawn at %.0f %.0f %.0f\n",
					pos.x, pos.y, pos.z, m.m_Matrix.GetPosition().x, m.m_Matrix.GetPosition().y, m.m_Matrix.GetPosition().z);
			}
			break;
		}
}

// guest: what the host's script drew last frame (markers, coronas, lights, shadows, rectangles), fresh for SCRIPT_DRAW_FRESH_MS
static void
DrawHostScriptDraws(void)
{
	if(CoopWithin(NowMs(), drawGuestTime, SCRIPT_DRAW_FRESH_MS))
		for(int i = 0; i < numDrawGuest; i++){
			MiscDraw &d = drawGuest[i];
			CVector pos(d.x, d.y, d.z);
			// a cylinder keeps the place its id first had (C3dMarkers::PlaceMarker moves only arrows):
			// (process-wide: the generation makes the marker id, and the markers outlive a link)
			static CVector placedAt[COOP_MAX_DRAWS];
			static uint8 placedGen[COOP_MAX_DRAWS];
			// the slot's draw moved (the list changed: the mall's shops after the beach's), so a new id
			if((pos - placedAt[i]).MagnitudeSqr() > 0.25f){
				placedAt[i] = pos;
				placedGen[i]++;
			}
			// (a visit's empty list clears them: else no shop marker would show until one)
			uint32 id = 0xC1000000u + i + (placedGen[i] << 16);
			if(d.type == DRAWT_CORONA && coopAudit && CoopEvery(guest.link.coronaSaid, 3000)){
				printf("[COOP] script corona from the host at %.0f %.0f %.0f, size %.1f (%d draws)\n", d.x, d.y, d.z, d.size, numDrawGuest);
			}
			if(d.type == DRAWT_CYLINDER)
				C3dMarkers::PlaceMarkerSet(id, MARKERTYPE_CYLINDER, pos, d.size, SPHERE_MARKER_R, SPHERE_MARKER_G, SPHERE_MARKER_B,
					SPHERE_MARKER_A, SPHERE_MARKER_PULSE_PERIOD, SPHERE_MARKER_PULSE_FRACTION, 0);
			else if(d.type == DRAWT_CORONA) CCoronas::RegisterCorona(id, d.r, d.g, d.b, 255, pos, d.size, 150.0f, d.a, d.c, 1, 0, 0, 0.0f);
			else if(d.type == DRAWT_LOCATE){
				// the "locate here" circle on the ground
				C3dMarkers::PlaceMarkerSet(id, MARKERTYPE_CYLINDER, pos, d.size, COOP_LOCATE_MARKER, 0.2f, 0);
				AuditLocateMarker(id, pos);
			}
			else if(d.type == DRAWT_LIGHT)
				CPointLights::AddLight(0, pos, CVector(0.0f, 0.0f, 0.0f), 12.0f, d.r/255.0f, d.g/255.0f, d.b/255.0f, 0, true);
			else if(d.type == DRAWT_SHADOW){	// DRAW_SHADOW, the script's own arithmetic
				float x = d.angle != 0.0f ? Sin(d.angle)*d.size : 0.0f, y = d.angle != 0.0f ? Cos(d.angle)*d.size : d.size;
				CShadows::StoreShadowToBeRendered(d.c, &pos, -x, y, y, x, d.a, d.r, d.g, d.b);
			// DRAW_RECT / DRAW_SPRITE (c - 1 indexes ScriptSprites)
			}else if(d.type == DRAWT_RECT && d.c <= MAX_NUM_SCRIPT_SRPITES
				&& CTheScripts::NumberOfIntroRectanglesThisFrame < MAX_NUM_INTRO_RECTANGLES){
				intro_script_rectangle &r = CTheScripts::IntroRectangles[CTheScripts::NumberOfIntroRectanglesThisFrame++];
				r.m_bIsUsed = true;
				r.m_bBeforeFade = false;
				r.m_nTextureId = d.c - 1;
				r.m_sRect = CRect(d.x, d.y, d.z, d.size);
				r.m_sColor = CRGBA(d.r, d.g, d.b, d.a);
			}
		}
}

// guest: the garage doors run at the engine's speed toward the host's goal
static void
MoveGarageDoors(void)
{
	// the host's door moves at the engine's speed (CGarage::Update); its position comes at 4 Hz, so the guest's door runs at that speed
	// from the state (opening, closing) with the goal, advanced by the packet's age, as its correction: eased toward each goal it moved in
	// four strides a second
	for(int i = 0; i < (int)CGarages::NumGarages && i < NUM_GARAGES; i++){
		CGarage &o = CGarages::aGarages[i];
		if(!o.IsUsed()) continue;
		// CGarage::Update's door speeds per time step
#ifdef COOP_GAME_DOOR_SPEEDS
		float openSp, closeSp;
		GameGarageDoorSpeeds(o, openSp, closeSp);
#else
		float openSp = o.m_bRotatedDoor ? 0.015f : 0.035f, closeSp = o.m_bRotatedDoor ? 0.02f : 0.04f;
#endif
		float dir = o.m_eGarageState == GS_OPENING ? 1.0f : o.m_eGarageState == GS_CLOSING ? -1.0f : 0.0f;
		float age = garageDoorGoalAt[i] ? Min(600.0f, (float)(int32)(NowMs() - garageDoorGoalAt[i])) : 0.0f;
		float top = Max(o.m_fDoorHeight, garageDoorGoal[i]);
		float target = Clamp(garageDoorGoal[i] + dir*(dir > 0.0f ? openSp : closeSp)*age/COOP_STEP_MS, 0.0f, top);	// a time step is 20 ms
		float d = target - o.m_fDoorPos;
		// its own speed, half again to catch up
		float step = (dir != 0.0f ? (dir > 0.0f ? openSp : closeSp) : Max(openSp, closeSp))*1.5f*CTimer::GetTimeStep();
		if(Abs(d) > 0.001f){
			o.m_fDoorPos += Abs(d) > step ? (d > 0.0f ? step : -step) : d;
			if(o.m_eGarageType == GARAGE_CRUSHER) o.UpdateCrusherAngle();
			else o.UpdateDoorsHeight();
		}else if((int)(CTimer::GetFrameCounter() & 0x1F) == i){
			if(o.m_eGarageType == GARAGE_CRUSHER) o.UpdateCrusherAngle();
			else o.UpdateDoorsHeight();	// also re-finds the door objects after they streamed in
		}
	}
}

void
GuestMiscFrame(void)
{
	MaintainMirrors();
	GameGuestMiscFrame();	// III: the cranes' easing; VC: interior doors and areas
	if(coopAudit) AuditGuestView();
	HealStuckStates();
	for(int i = 0; i < MAX_NUM_INTRO_RECTANGLES; i++)	// the script that fills these each frame runs on the host only
		CTheScripts::IntroRectangles[i].m_bIsUsed = false;
	CTheScripts::NumberOfIntroRectanglesThisFrame = 0;
	ApplyHostTexts();
	WatchLocateMarker();
	bool settled = !CoopWithin(NowMs(), letterboxEventAt, 500);
	if(settled && hostLetterbox && !TheCamera.m_WideScreenOn){
		TheCamera.SetWideScreenOn();
		barsFromHost = true;
		printf("[COOP] letterbox back on: the host's camera still has it\n");
	}else if(settled && !hostLetterbox && barsFromHost && TheCamera.m_WideScreenOn && !CCutsceneMgr::IsRunning()){
		TheCamera.SetWideScreenOff();
		barsFromHost = false;
		printf("[COOP] letterbox off: the host's camera has none\n");
	}
	// the host's ADD_SPHERE cylinders (a race's checkpoint): the engine draws them in CTheScripts::Process, which the guest skips
	if(numGuestSpheres) CTheScripts::DrawScriptSpheres();
	DrawHostScriptDraws();
	MoveGarageDoors();
	MissionAudioPlayAgain();
}

int
CCoop::ChecklistRows(void)
{
	int n = 0, d, t;
	const char *w;
	while(n < ARRAY_SIZE(hostChecklist) && GameChecklistRow(n, &d, &t, &w)) n++;
	return n;
}

// pos: unfinished rows first, in the game's order, then the finished ones
const char *
CCoop::ChecklistRow(int pos, int *done, int *total, const char **where)
{
	int n = ChecklistRows();
	for(int pass = 0, k = 0; pass < 2; pass++)
		for(int r = 0; r < n; r++){
			int d, t;
			const char *w, *name = GameChecklistRow(r, &d, &t, &w);
			if(IsGuest()) d = hostChecklist[r];	// the guest runs no script: its own flags are its old save's
			if((d >= t) != (pass == 1) || k++ != pos) continue;
			*done = d;
			*total = t;
			if(where) *where = w;
			return name;
		}
	return nil;
}

void
CCoop::CutsceneSkipKey(void)
{
	if(!IsGuest()){
		CCutsceneMgr::FinishCutscene();
		return;
	}
	static uint32 told;
	if(CoopEvery(told, 2000)){
		printf("[COOP] cutscene skip refused: the host's scene\n");
	}
}
