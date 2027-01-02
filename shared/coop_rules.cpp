// The co-op decisions on plain values (coop_rules.h): no engine here, tools/nettest.sh compiles this file alone and tests every function.
#include "coop_rules.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <strings.h>	// strcasecmp (on Windows the prefix header maps it to _stricmp)
#endif

static inline int MaxI(int a, int b) { return a > b ? a : b; }

// ---------------------------------------------------------------- 1
CoopWantedShare
CoopShareWanted(int h, int g, int lastH, int lastG, bool same, bool wasSame, bool outOfPlay)
{
	CoopWantedShare r = { h, g, 0 };
	if(outOfPlay) return r;
	if(same && !wasSame && h != g){	// got into the wanted one's car: the same level at once
		r.h = r.g = MaxI(h, g);
		r.why = COOP_WANTED_JOIN;
	}else if(same){	// one crew: the latest change carries over, up or down
		if(h != lastH && h != g){
			r.g = h;
			r.why = COOP_WANTED_CREW_GUEST;
		}
		else if(g != lastG && g != h){
			r.h = g;
			r.why = COOP_WANTED_CREW_HOST;
		}
	}else{	// apart: a star of one's own while the other is wanted makes an accomplice
		if(r.h > lastH && r.g > r.h){
			r.h = r.g;
			r.why |= COOP_WANTED_ACC_HOST;
		}
		if(r.g > lastG && r.h > r.g){
			r.g = r.h;
			r.why |= COOP_WANTED_ACC_GUEST;
		}
	}
	return r;
}

// ---------------------------------------------------------------- 3
bool
CoopEventPastLife(uint8 life, uint8 cur, uint8 lifeMin, uint32 minAt, bool alive, uint32 now, bool *giveUp)
{
	*giveUp = false;
	if((int8)(lifeMin - cur) > 0){	// the host expects a later life than the guest's packets say
		if(alive && (!minAt || (int32)(now - minAt) > 3000)) *giveUp = true;
		else cur = lifeMin;
	}
	return (int8)(life - cur) < 0;
}

// ---------------------------------------------------------------- 5
uint32
CoopVersionBase(const char *game, const long *fileSizes, int nFiles)
{
	uint32 h = 2166136261u;
	for(const char *g = game; *g; g++) h = CoopFnv(h, (uint8)*g);
	for(int i = 0; i < nFiles; i++) h = CoopFnv(h, (uint32)fileSizes[i]);
	return h ? h : 1;
}

uint32
CoopVersionMix(uint32 base, const char *key, uint32 fake)
{
	uint32 h = base;
	for(const char *k = key; *k; k++) h = CoopFnv(h, (uint8)*k);
	h ^= fake << 8;	// above the | 1 bit: +1 on an even hash changed nothing
	return h | 1;
}

bool
CoopMismatchText(char *out, size_t size, const char *const *files, const long *mine, const long *theirs, int nFiles, bool keyDiffers)
{
	char names[128] = "";
	int differ = 0;
	for(int i = 0; i < nFiles; i++){
		if(mine[i] == theirs[i]) continue;
		size_t l = strlen(names);
		snprintf(names + l, sizeof(names) - l, "%s%s", differ++ ? " AND " : "", files[i]);
	}
	if(!differ && !keyDiffers) return false;
	if(!differ) snprintf(out, size, "CO-OP KEY MISMATCH. BOTH PLAYERS NEED THE SAME KEY.");
	else snprintf(out, size, "CO-OP GAME FILE MISMATCH: %s %s NOT THE SAME IN BOTH GAMES.%s", names, differ > 1 ? "ARE" : "IS",
		keyDiffers ? " THE KEY DIFFERS TOO." : "");
	return true;
}

// ---------------------------------------------------------------- 6
void
CoopListAdd(char *out, size_t size, const char *name)
{
	size_t l = strlen(out);
	snprintf(out + l, size - l, "%s%s", l ? ", " : "", name);
}

void
CoopScreenSafe(char *text)
{
	for(; *text; text++) if(*text == '~') *text = '-';
}

bool
CoopModDiff(const CoopNamedHash *mine, int m, const CoopNamedHash *theirs, int n, char *onlyHere, char *onlyThere, char *differ, size_t size)
{
	onlyHere[0] = onlyThere[0] = differ[0] = 0;
	for(int a = 0; a < m; a++){
		int b = 0;
		while(b < n && strcasecmp(mine[a].name, theirs[b].name)) b++;
		if(b == n) CoopListAdd(onlyHere, size, mine[a].name);
		else if(mine[a].hash != theirs[b].hash) CoopListAdd(differ, size, mine[a].name);
	}
	for(int b = 0; b < n; b++){
		int a = 0;
		while(a < m && strcasecmp(mine[a].name, theirs[b].name)) a++;
		if(a == m) CoopListAdd(onlyThere, size, theirs[b].name);
	}
	return !onlyHere[0] && !onlyThere[0] && !differ[0];
}

int
CoopContentDiff(const uint32 *theirs, const uint32 *mine, int count, const char *const *paths, char *differ, size_t size)
{
	int n = 0;
	for(int k = 0; k < count; k++){
		if(theirs[k] == mine[k]) continue;
		const char *base = strrchr(paths[k], '/');
		CoopListAdd(differ, size, base ? base + 1 : paths[k]);
		n++;
	}
	return n;
}

// ---------------------------------------------------------------- 7
bool
CoopPartsComplete(uint8 &got, int part, int parts)
{
	if(got & 0x80) return false;	// a late copy of a part of a round already complete
	got |= 1 << part;
	if(got != (1 << parts) - 1) return false;
	got = 0x80;
	return true;
}

int
CoopTextPack(uint8 *slot, int room, const uint16 *src, int shortLen, int wide)
{
	int len = 0;
	bool narrow = true;
	for(; src[len] && len < wide; len++) if(src[len] > 255) narrow = false;
	if(len < shortLen || !narrow) return 0;
	if(len > wide - 1) len = wide - 1;
	if(len > room - 1) len = room - 1;
	for(int i = 0; i < len; i++) slot[i] = (uint8)src[i];
	slot[len] = 0;
	return len;
}

int
CoopTextUnpack(const uint8 *slot, int room, uint16 *dst, int wide)
{
	int i = 0;
	for(; i < wide - 1 && i < room && slot[i]; i++) dst[i] = slot[i];
	dst[i] = 0;
	return i;
}

bool
CoopTextCloseCodes(uint16 *text)
{
	uint16 *open = nullptr;
	for(; *text; text++) if(*text == '~') open = open ? nullptr : text;
	if(open) *open = 0;
	return open != nullptr;
}

int
CoopTextOpenCode(const uint16 *text, int room, int &length)
{
	int open = -1;
	for(length = 0; length < room && text[length]; length++) if(text[length] == '~') open = open < 0 ? length : -1;
	return open;
}

void
CoopSpecialPick(const int *pedSlots, int nPeds, int nSlots, int &rot, int out[4])
{
	int used[4], nu = 0;
	for(int k = 0; k < nPeds && nu < 4; k++){
		int slot = pedSlots[k];
		bool had = false;
		for(int t = 0; t < nu; t++) if(used[t] == slot) had = true;
		if(slot >= 0 && slot < nSlots && !had) used[nu++] = slot;
	}
	for(int k = 0; k < 4; k++){
		if(k < nu){
			out[k] = used[k];
			continue;
		}
		int slot;
		bool again;
		do{
			slot = rot;
			rot = (rot + 1) % nSlots;
			again = false;
			for(int t = 0; t < nu; t++) if(used[t] == slot) again = true;
		}while(again);
		out[k] = slot;
	}
}

bool
CoopPickupGone(bool full, float reach, float d2Me, float d2Other, float listRange)
{
	if(d2Me > listRange*listRange && d2Other > listRange*listRange) return false;	// outside what the host lists
	if(!full) return true;
	float d2 = d2Me < d2Other ? d2Me : d2Other;
	return reach > 0.0f && d2 < reach*reach;	// past a full list's reach: unknown, kept
}

// ---------------------------------------------------------------- 8
static inline float Clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

void
CoopGarageWire(float c1x, float c1y, float d1x, float d1y, float len1, float s2x, float s2y, float infZ, float supZ, float *box, uint8 *pad)
{
	box[0] = c1x;
	box[1] = c1y;
	box[2] = c1x + d1x*len1;
	box[3] = c1y + d1y*len1;
	box[4] = s2x*-d1y + s2y*d1x;	// the second side along the left normal of side 1
	// floor in 1/32 m, slide in 1/64 m
	int16 q[2] = { (int16)Clampf(infZ*32.0f + (infZ < 0.0f ? -0.5f : 0.5f), -32767.0f, 32767.0f),
		(int16)Clampf((s2x*d1x + s2y*d1y)*64.0f, -32767.0f, 32767.0f) };
	memcpy(&box[5], q, sizeof(q));
	*pad = (uint8)Clampf((supZ - infZ)*4.0f + 0.5f, 1.0f, 255.0f);	// height in quarter metres
}

bool
CoopGarageUnwire(const float *box, int pad, float out[8])
{
	float dx = box[2] - box[0], dy = box[3] - box[1];
	float len = sqrtf(dx*dx + dy*dy);
	if(len < 0.01f) return false;	// off the wire
	float nx = -dy/len, ny = dx/len;
	int16 q[2];
	memcpy(q, &box[5], sizeof(q));
	float z = q[0]/32.0f, slide = q[1]/64.0f;
	out[0] = box[0];
	out[1] = box[1];
	out[2] = z;
	out[3] = box[2];
	out[4] = box[3];
	out[5] = box[0] + nx*box[4] + dx/len*slide;
	out[6] = box[1] + ny*box[4] + dy/len*slide;
	out[7] = z + pad*0.25f;
	return true;
}

// ---------------------------------------------------------------- 9
bool
CoopHeldOver(uint32 &since, bool cond, uint32 now, int32 ms)
{
	if(!cond){
		since = 0;
		return false;
	}
	if(!since) since = now;
	if((int32)(now - since) > ms){
		since = now;
		return true;
	}
	return false;
}

bool
CoopBlip(uint32 &since, bool cond, uint32 now, int32 ms)
{
	if(cond){ if(!since) since = now; }
	else since = 0;
	return since && (int32)(now - since) < ms;
}

// ---------------------------------------------------------------- 10
int
CoopSeatOfDoor(uint32 door, const uint32 doors[3])
{
	for(int i = 0; i < 3; i++) if(door == doors[i]) return i;
	return -1;
}

uint32
CoopDoorOfSeat(int seat, const uint32 doors[3], uint32 keep)
{
	return seat >= 0 && seat < 3 ? doors[seat] : keep;
}

CoopSeatPick
CoopScriptSeat(int seat, const uint8 *occ, int n)
{
	CoopSeatPick r = { seat, 0 };
	int want = seat;
	if(want < 0){	// any seat: the first free one, as the engine takes; none free with a player in one: that player's
		for(int i = 0; i < n; i++) if(!occ[i]) return r;
		for(int i = 0; i < n; i++) if(occ[i] == 2){
			want = i;
			break;
		}
		if(want < 0) return r;
	}
	if(want >= n || occ[want] != 2) return r;
	for(int i = 0; i < n; i++) if(!occ[i]){
		r.seat = i;
		r.why = 1;
		return r;
	}
	r.seat = want;
	r.why = 2;
	return r;
}

// ---------------------------------------------------------------- 11
int
CoopFollowLeader(int leader, float dHost, float dGuest, int sharedDriver)
{
	if(sharedDriver) return sharedDriver;	// one car for both players: its driver leads
	if(leader == 1) return dGuest + 5.0f < dHost ? 2 : 1;
	return dHost + 5.0f < dGuest ? 1 : 2;
}

// ---------------------------------------------------------------- 12
bool
CoopCalm(int wanted, uint32 &zeroSince, uint32 now)
{
	if(wanted) zeroSince = 0; else if(!zeroSince) zeroSince = now;
	return !wanted && (!zeroSince || (int32)(now - zeroSince) > 3000);
}

bool
CoopHostTakes(uint32 &since, bool hostNearer, uint32 now)
{
	if(hostNearer){
		if(!since) since = now;
	} else since = 0;
	return since && (int32)(now - since) > 2000;
}

// ---------------------------------------------------------------- 13
int
CoopWeaponGave(const int32 *typeBefore, const int32 *ammoBefore, const int32 *typeNow, const int32 *ammoNow, int slots, int32 unarmed,
	int32 *gave, int32 *before)
{
	for(int i = 0; i < slots; i++){
		if(typeNow[i] == unarmed || (typeNow[i] == typeBefore[i] && ammoNow[i] <= ammoBefore[i])) continue;
		bool held = typeNow[i] == typeBefore[i];
		*before = typeBefore[i] != unarmed ? ammoBefore[i] : 0;
		*gave = held ? ammoNow[i] - ammoBefore[i] : ammoNow[i];
		return i;
	}
	return -1;
}

// ---------------------------------------------------------------- 14
CoopAfterLoss
CoopLinkLost(bool isHost, bool left, bool wasGuest, bool wasOnline)
{
	CoopAfterLoss r;
	r.rejoin = !left && wasGuest;
	r.rehost = isHost && !left;
	r.rehostOnline = r.rehost && wasOnline;
	return r;
}

// ---------------------------------------------------------------- the player tag
float
CoopTagFill(int value, int top)
{
	if(value <= 0 || top <= 0) return 0.0f;
	return value >= top ? 1.0f : (float)value / top;
}

float
CoopTagScale(float dist)
{
	const float nearM = 6.0f, farM = 35.0f, smallest = 0.35f;	// smallest where CoopTagFade has it gone
	if(dist <= nearM) return 1.0f;
	if(dist >= farM) return smallest;
	return 1.0f - (1.0f - smallest)*(dist - nearM)/(farM - nearM);
}

float
CoopTagFade(float dist)
{
	const float fullM = 20.0f, goneM = 35.0f;
	if(dist <= fullM) return 1.0f;
	return dist >= goneM ? 0.0f : (goneM - dist)/(goneM - fullM);
}

void
CoopTagName(const char *in, char *out, int size)
{
	int n = 0;
	for(; *in && n < size - 1; in++){
		char c = *in;
		bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
		if(letter || c == '-' || c == '.' || c == '\'' || (c == ' ' && n > 0)) out[n++] = c;
	}
	while(n > 0 && out[n - 1] == ' ') n--;
	out[n] = 0;
}

int
CoopMendNaNs(uint32 *words, uint32 *good, int n)
{
	int mended = 0;
	for(int i = 0; i < n; i++){
		if((words[i] & 0x7FFFFFFF) != 0x7FC00000) continue;
		words[i] = good[i];
		mended++;
	}
	if(!mended) memcpy(good, words, n*sizeof(uint32));
	return mended;
}

bool
CoopHeightOnLine(float z, float from, float to)
{
	const float spareM = 0.05f;
	float low = from < to ? from : to, high = from < to ? to : from;
	return z >= low - spareM && z <= high + spareM;
}
