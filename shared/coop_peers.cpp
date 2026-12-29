// The other guests of a game for more than two players (coop_multi.h). A guest is linked with the host alone: another guest's avatar reaches
// it as one of the host's peds. The peers block says which peds those are and who plays them, so that they are dressed as the player, carry
// its tag and have an arrow on the radar. Shared by every guest's variables on the host (tools/asi-build.sh)
#include "coop_internal.h"
#include "coop_multi.h"

#define PEERS_MAX MULTI_MAX
#define PEERS_PER_PACKET 4	// many players: the block goes in parts, a state packet each
#define PEERS_SEND_MS 250
#define PEERS_LOST_MS 3000	// not told of for so long: gone

// ---------------------------------------------------------------- the host tells
int
FillPeersBlock(uint8 *out, int cap)
{
	static uint32 sentAt[PEERS_MAX];	// style-ok: function-static, when this round over the players began
	static int next[PEERS_MAX];	// style-ok: function-static, the player it goes on with, 0 a new round
	int me = CoopMultiCur(), n = 0, c = next[me];
	if(!isHost || !CoopMultiMany() || (!c && !CoopLongAgo(NowMs(), sentAt[me], PEERS_SEND_MS))) return 0;
	if(!c) sentAt[me] = NowMs();
	// first the guest itself: its own number, no ped
	PeerWire own;
	memset(&own, 0, sizeof(own));
	own.num = (uint8)(me + 2);
	if((int)sizeof(own) > cap) return 0;
	memcpy(out + n++*sizeof(own), &own, sizeof(own));
	for(; c < CoopMultiCount(); c++){
		PlayerLook p;
		int32 id = c == me ? 0 : CoopMultiLook(c, p);
		if(!id) continue;
		if(n > PEERS_PER_PACKET || (n + 1)*(int)sizeof(PeerWire) > cap) break;
		PeerWire w;
		memset(&w, 0, sizeof(w));
		w.id = id;
		memcpy(w.name, p.name, strlen(p.name));
		memcpy(w.outfit, p.outfit, sizeof(w.outfit));
		memcpy(w.skin, p.skin, sizeof(w.skin));
		w.vitals = p.vitals;
		w.weapon = p.weapon;
		w.revive = p.revive;
		w.downLeft = p.downLeft;
		w.stars = p.stars;
		w.num = (uint8)p.num;
		memcpy(out + n++*sizeof(w), &w, sizeof(w));
	}
	next[me] = c < CoopMultiCount() ? c : 0;
	return n*sizeof(PeerWire);
}

// ---------------------------------------------------------------- the guest shows
static struct Peer {
	int32 id;	// 0 free
	uint32 at, seenAt;	// last told of, last in sight (the tag)
	PlayerLook look;
	CBaseModelInfo *mine;	// its ped model slot, kept for the next one
	int model;
	char worn[24];
} peers[PEERS_MAX];

static int myNum;	// guest: its own player number as last told, 0 never
static uint32 myNumAt;

int
CoopGuestNum(void)
{
	if(isHost) return CoopMultiCur() + 2;
	return myNum && CoopWithin(NowMs(), myNumAt, PEERS_LOST_MS) ? myNum : 2;
}

static void
Name(char *out, const char *in, int n)	// a name off the wire: ends, and only what a file name has
{
	int i = 0;
	for(; i < n - 1 && in[i] > ' ' && in[i] < 127 && !strchr("/\\:%", in[i]); i++) out[i] = in[i];
	out[i] = '\0';
}

void
ApplyPeersBlock(const uint8 *data, int len)
{
	if(isHost) return;
	uint32 now = NowMs();
	for(int i = 0; i + (int)sizeof(PeerWire) <= len; i += sizeof(PeerWire)){
		PeerWire w;
		memcpy(&w, data + i, sizeof(w));
		int k = w.num - 2;
		if(!w.id && k >= 0 && k < PEERS_MAX){
			if(myNum != w.num) printf("[COOP] I am player %d\n", w.num);
			myNum = w.num;
			myNumAt = now;
		}
		if(!w.id || k < 0 || k >= PEERS_MAX) continue;
		Peer &p = peers[k];
		if(p.id != w.id) printf("[COOP] player %d is ped %d of the host's\n", w.num, w.id);
		p.id = w.id;
		p.at = now;
		char raw[COOP_NAME_CHARS + 1] = "";
		memcpy(raw, w.name, COOP_NAME_CHARS);
		CoopTagName(raw, p.look.name, sizeof(p.look.name));
		Name(p.look.outfit, w.outfit, sizeof(p.look.outfit));
		Name(p.look.skin, w.skin, sizeof(p.look.skin));
		p.look.vitals = w.vitals;
		p.look.weapon = w.weapon;
		p.look.revive = w.revive;
		p.look.downLeft = w.downLeft;
		p.look.stars = Min(w.stars, (uint8)COOP_TAG_STARS);
		p.look.num = w.num;
	}
}

static Peer*
PeerOf(int32 id)
{
	if(isHost || !id) return nil;
	for(Peer &p : peers) if(p.id == id && CoopWithin(NowMs(), p.at, PEERS_LOST_MS)) return &p;
	return nil;
}

bool
PeerHere(int num, char *name, size_t n)
{
	int k = num - 2;
	if(isHost || k < 0 || k >= PEERS_MAX || PeerOf(peers[k].id) != &peers[k]) return false;
	snprintf(name, n, "%s", peers[k].look.name);
	return true;
}

int
PeerModel(int32 id, int model)
{
	Peer *p = PeerOf(id);
	if(!p) return model;
	const char *skin = SkinHere(p->look.skin), *want = p->look.outfit[0] ? p->look.outfit : "player";
	if(skin) want = SkinDressed(skin, want);
	if(!HaveSpecial(want) && !StreetPedModel(want)) want = "player";
	// players dressed alike share a model
	if(CGeneral::faststricmp(p->worn, want))
		for(Peer &q : peers) if(&q != p && PeerOf(q.id) == &q && q.mine && !CGeneral::faststricmp(q.worn, want)) return q.model;
	if((!HaveSpecial(want) && !StreetPedModel(want)) || !ClaimPedModel(p->mine, p->model, COOP_AVATAR_ID, true)) return model;
	if(CGeneral::faststricmp(p->worn, want)){
		printf("[COOP] player %d wears %s (model %d)\n", p->look.num, want, p->model);
		snprintf(p->worn, sizeof(p->worn), "%s", want);
		DressPedModel(p->model, want);
	}
	return p->model;
}

static CPed*
PedOf(Peer &p)
{
	if(PeerOf(p.id) != &p) return nil;
	for(int i = 0; i < COOP_MIRROR_PEDS; i++) if(guest.mirrorPeds[i].ped && guest.mirrorPeds[i].id == p.id) return guest.mirrorPeds[i].ped;
	return nil;
}

void
CoopPeerNearer(const CVector &from, CVector *at)
{
	if(isHost) return;
	for(Peer &p : peers){
		CPed *ped = PedOf(p);
		if(ped && (ped->GetPosition() - from).MagnitudeSqr2D() < (*at - from).MagnitudeSqr2D()) *at = ped->GetPosition();
	}
}

static int wheelVeh;	// CoopPeerHasWheel's question to every guest's variables

static bool
ClaimsWheel(void)
{
	return coopState == COOP_LINKED && otherClaimDriver && otherClaim == wheelVeh && otherClaimTime
		&& (int32)(NowMs() - otherClaimTime) < 1000;
}

bool
CoopPeerHasWheel(CVehicle *v)
{
	if(!CoopMultiMany()) return false;
	wheelVeh = HandleOfVehicle(v);
	if(isHost) return CoopMultiIsProxy(v->pDriver) || (wheelVeh >= 0 && CoopMultiAll(ClaimsWheel));
	for(MirrorPed &m : guest.mirrorPeds)
		if(m.ped && PeerOf(m.id) && (v->pDriver == m.ped || (m.entering && m.enterDriver && wheelVeh >= 0 && m.enterVeh == wheelVeh))) return true;
	return false;
}

const char *
PeerSkin(CEntity *e)
{
	if(isHost){
		PlayerLook look;
		static char skin[17];	// style-ok: function-static, the caller reads it at once
		for(int c = 0; c < PEERS_MAX; c++) if(CoopMultiMany() && CoopMultiLook(c, look) && look.ped == e){
			Name(skin, look.skin, sizeof(look.skin));
			return skin;
		}
		return nil;
	}
	for(Peer &p : peers) if(p.id && PedOf(p) == e) return p.look.skin;
	return nil;
}

// the other players' tags beyond this link's own player's; how many
int
PeerTags(TagShown *out, int cap)
{
	static uint32 seenAt[PEERS_MAX];	// style-ok: function-static, this screen's
	int n = 0;
	for(int c = 0; c < PEERS_MAX && n < cap; c++){
		if(isHost){
			if(!CoopMultiMany() || c == CoopMultiCur() || !CoopMultiLook(c, out[n].look)) continue;
			out[n++].seenAt = &seenAt[c];
		}else if(CPed *ped = PedOf(peers[c])){
			peers[c].look.ped = ped;
			out[n].look = peers[c].look;
			out[n++].seenAt = &peers[c].seenAt;
		}
	}
	return n;
}

// ---------------------------------------------------------------- the radar: an arrow for each player, in its colour
// by player number - 1
static struct {
	int blip = -1, kind, handle;
	bool told;
} blips[PEERS_MAX + 1];
#define PEERS_BLIPS_LEFT 25	// of the radar's blips, for the game's missions (it writes past the table when none is free)

uint32
PlayerColour(int num)
{
	static const uint32 colour[] = { 0x38C8FFFFu, 0xE07BFFFFu, 0xFFB43CFFu, 0x78E66EFFu };	// style-ok: function-static, a constant table
	if(!CoopMultiMany() || num < 1) return colour[0];
	if(num <= (int)ARRAY_SIZE(colour)) return colour[num - 1];
	// further players: hues a golden angle apart, no two the same (PlayerBlipOf tells them apart by it)
	int hue = num*137 % 360, up = 90 + (hue % 60)*165/60, down = 345 - up;
	// style-ok: function-static, a constant table
	static const uint8 at[6][3] = { { 0, 1, 2 }, { 3, 0, 2 }, { 2, 0, 1 }, { 2, 3, 0 }, { 1, 2, 0 }, { 0, 2, 3 } };	// style-ok: function-static
	int part[] = { 255, up, 90, down };
	const uint8 *rgb = at[hue/60];
	return (uint32)part[rgb[0]] << 24 | part[rgb[1]] << 16 | part[rgb[2]] << 8 | 0xFF;
}

int
PlayerBlip(int num, int kind, int handle)
{
	auto &b = blips[num - 1];
	if(kind == b.kind && handle == b.handle) return b.blip;
	if(b.blip >= 0){
		CRadar::ClearBlip(b.blip);
		if(coopAudit) printf("[COOP] friend blip %d cleared\n", b.blip);
		b.blip = -1;
	}
	b.kind = kind;
	b.handle = handle;
	int room = 0;
	for(int i = 0; kind && i < NUMRADARBLIPS; i++) room += !CRadar::ms_RadarTrace[i].m_bInUse;
	if(kind && room <= PEERS_BLIPS_LEFT) b.kind = 0;	// asked again while there is none
	else if(kind){
		b.blip = CRadar::SetEntityBlip((eBlipType)kind, handle, 0, BLIP_DISPLAY_BLIP_ONLY);
		b.told = false;
		if(b.blip >= 0){
			CRadar::ChangeBlipColour(b.blip, PlayerColour(num));
			CRadar::ChangeBlipBrightness(b.blip, 1);
		}
		if(coopAudit) printf("[COOP] friend blip %d: %s %d\n", b.blip, kind == BLIP_CAR ? "car" : "person", handle);
	}
	return b.blip;
}

void
PlayerBlipsClear(void)
{
	for(auto &b : blips){
		if(b.blip >= 0){
			CRadar::ClearBlip(b.blip);
			printf("[COOP] friend blip %d cleared for the save\n", b.blip);
		}
		b.blip = b.handle = -1;
		b.kind = 0;
	}
}

bool
CoopMultiPlayerBlip(int slot)
{
	for(auto &b : blips) if(b.blip >= 0 && CRadar::GetActualBlipArrayIndex(b.blip) == slot) return true;
	return false;
}

bool
PlayerBlipOf(uint32 colour, CEntity *&e, bool &told)
{
	for(int i = 0; i < (int)ARRAY_SIZE(blips); i++){
		auto &b = blips[i];
		if(b.blip < 0 || PlayerColour(i + 1) != colour) continue;
		e = b.kind == BLIP_CAR ? (CEntity*)CPools::GetVehicle(b.handle) : (CEntity*)CPools::GetPed(b.handle);
		told = b.told;
		b.told = true;
		if(e) return true;
	}
	return false;
}

void
PeersFrame(void)
{
	for(int c = 0; c < PEERS_MAX; c++){
		CPed *ped = coopState == COOP_LINKED && guest.guestActive ? PedOf(peers[c]) : nil;
		CVehicle *v = ped && ped->bInVehicle ? ped->m_pMyVehicle : nil;
		PlayerBlip(c + 2, v ? BLIP_CAR : ped ? BLIP_CHAR : 0, v ? CPools::GetVehicleRef(v) : ped ? CPools::GetPedRef(ped) : -1);
	}
}

// more than two play: on the host by its setting, on a guest once it was told of another
bool
CoopMultiMany(void)
{
	if(isHost) return CoopMultiCount() > 1;
	for(Peer &p : peers) if(PeerOf(p.id)) return true;
	return false;
}
