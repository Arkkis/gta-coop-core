// Revive: with the host's REVIVE row on, a player killed on foot goes down instead, in a mission or in free play: it lies in the knock-out
// pose, no control and nobody after it, while its health drains away over COOP_REVIVE_BLEED_S. Any player still standing kneels beside it
// and holds sprint for COOP_REVIVE_HOLD_MS of CPR; the down one gets up (the engine's own get-up) with a quarter of its health. Both
// screens show it through the avatars' anim sync. The timer running out, the enter-car key held (giving up), every player down, the link
// lost, drowning or an explosion: the down one dies as always (the host's mission fails as it did). A mission starting or ending gets the
// down player up. The state packet carries it (REV_*), and the revive block what a game for more than two needs: who the CPR is for.
// Shared by every guest's variables on the host (tools/asi-build.sh): what belongs to one guest is in link[]
#include "coop_internal.h"
#include "coop_multi.h"
#include "Wanted.h"

#define COOP_REVIVE_BLEED_S 30
#define COOP_REVIVE_HOLD_MS 3000
#define COOP_REVIVE_GIVE_UP_MS 1500	// the enter-car key held this long: the down player dies now
#define COOP_REVIVE_DOWN_HEALTH 0.5f	// of the top health: what a player going down starts to bleed from
#define COOP_REVIVE_REACH_M 2.0f	// the reviver's distance to the down player, 2D
#define COOP_REVIVE_LEND 1000.0f	// health lent around the exe's damage handler: the killing hit leaves the player standing

static struct {
	bool down;	// the local player is down
	uint32 downAt;	// game time it went down (moved on while a cutscene runs or the other player gives CPR)
	uint32 lastMs;	// game time of the last frame
	uint8 seenSeq;	// guest: the revives done on it, as the host last told while it stood
	bool revived;	// host: a guest finished its CPR on this player
	bool mission;	// it went down in a mission or side job of its own
	bool giveUpReady;	// the enter-car key was up since it went down
	uint32 giveUpAt;	// held since, 0 not held
	uint8 seq;	// guest: revives this player has completed
	bool cpr;	// the local player is giving CPR
	uint8 cprWho;	// to the player of this number, the last one when it gives none
	uint32 cprAt;
	bool cprWaitRelease;	// a revive just ended: the key is let go before the next
	bool wasCops, wasEveryone;	// the local player's ignore flags before it went down
	uint32 sayAt;
	uint32 frame;	// the last frame the local player's part ran in
} rv;

// host: each guest as its own link last told
static struct ReviveLink {
	bool in;	// linked
	bool placed;	// and its avatar stands in this world
	uint8 bits;	// its REV_*
	bool dead;	// it lies dead, not yet back from the hospital
	uint8 who;	// the player its CPR is or was for
	uint8 seenSeq;	// the revives it completed
	uint8 given;	// the revives done on it, by anyone
	bool sensorIgnored, sensorCops, sensorEveryone;	// its stand-in while it is down
} link[MULTI_MAX];

static bool
ReviveSettingNow(void)
{
	return !isHost && coopState == COOP_LINKED && haveRemote ? (remote.revive & REV_SETTING) != 0 : CCoop::reviveSetting != 0;
}

const char *
CCoop::ReviveMenuText(void)
{
	return ReviveSettingNow() ? "REVIVE: ON" : "REVIVE: OFF";
}

void
CCoop::ReviveMenuNext(void)
{
	if(!isHost && coopState == COOP_LINKED){
		Say("THE HOST SETS REVIVE.");
		return;
	}
	reviveSetting = !reviveSetting;
	CoopIniWrite("coop", "revive", reviveSetting ? "on" : "off");
	printf("[COOP] menu: REVIVE %s\n", reviveSetting ? "ON" : "OFF");
}

static bool
GuestIn(void)
{
	return !isHost && coopState == COOP_LINKED && haveRemote && guest.guestActive;
}

// host: a guest is linked, its avatar standing here or not
static bool
AnyGuestIn(void)
{
	for(ReviveLink &l : link) if(l.in) return true;
	return false;
}

// linked, another player in this world, and the host's setting on
static bool
ReviveActive(void)
{
	if(!isHost) return GuestIn() && proxy && (remote.revive & REV_ACTIVE);
	for(ReviveLink &l : link) if(CCoop::reviveSetting && l.in && l.placed) return true;
	return false;
}

// the other end of this link lies dead: it helps nobody, as a down one does not
static bool
RemoteDead(void)
{
	return remote.pedState == COOP_PED_DIE || remote.pedState == COOP_PED_DEAD;
}

// host: every guest but this one is down or dead (-1: every guest)
static bool
GuestsDown(int but)
{
	for(int c = 0; c < MULTI_MAX; c++) if(c != but && link[c].in && !(link[c].bits & REV_DOWN) && !link[c].dead) return false;
	return true;
}

// nobody is left standing to revive the local player
static bool
OthersDown(void)
{
	if(isHost) return GuestsDown(-1);
	return coopLink.reviveInHave ? (coopLink.reviveIn.flags & RVF_ALONE) != 0 : (remote.revive & REV_DOWN) || RemoteDead();
}

// host: a guest gives this player CPR
static bool
GuestHelps(int num)
{
	for(ReviveLink &l : link) if(l.in && (l.bits & REV_CPR) && l.who == num) return true;
	return false;
}

static bool
Helped(void)
{
	if(isHost) return GuestHelps(1);
	return coopLink.reviveInHave ? (coopLink.reviveIn.flags & RVF_HELPED) != 0 : (remote.revive & REV_CPR) != 0;
}

// a mission or side job of the local player's runs (the other one's own taxi job is not)
static bool
InMission(void)
{
	return isHost ? CCoop::OnMissionFor(false) : coopLink.reviveInHave && (coopLink.reviveIn.flags & RVF_MISSION);
}

static int
SecondsLeft(void)
{
	return COOP_REVIVE_BLEED_S - (int)((CTimer::GetTimeInMilliseconds() - rv.downAt)/1000);
}

static void
ReviveSay(const char *text)
{
	static wchar buf[128];	// style-ok: function-static, the message queue keeps the pointer
	uint32 now = CTimer::GetTimeInMilliseconds();
	if((int32)(now - rv.sayAt) < 500 && (int32)(now - rv.sayAt) >= 0) return;
	rv.sayAt = now;
	AsciiToUnicode(text, buf);	// no CoopScreenSafe: the ~k~ key name is meant
	CMessages::AddMessageJumpQ(buf, 1000, 0);
}

static void
SetIgnored(CPlayerPed *p, bool cops, bool everyone)
{
	if(!p || !p->m_pWanted) return;
	p->m_pWanted->m_bIgnoredByCops = cops;
	p->m_pWanted->m_bIgnoredByEveryone = everyone;
}

static void
EndDown(CPlayerPed *me)
{
	rv.down = false;
	SetIgnored(me, rv.wasCops, rv.wasEveryone);
}

// the hit or the frame that ends the down state in death
static void
DieNow(CPlayerPed *me, const char *why)
{
	EndDown(me);
	printf("[COOP] revive: down player dies (%s)\n", why);
	if(me->DyingOrDead()) return;
	me->m_fHealth = 0.0f;
	me->SetDie(COOP_ANIM_KO_FRONT, 4.0f, 0.0f);
}

// the engine's get-up from the fall: the held fall's timer runs out now, so its next step plays the get-up from where the player lies. (A
// new SetFall blended the knock-out fall in again from its start: the player rose to it, fell again and got up, on both screens.)
static void
GetUp(CPlayerPed *me, float health, const char *why)
{
	EndDown(me);
	printf("[COOP] revive: down player gets up (%s), health %.0f\n", why, health);
	if(me->DyingOrDead()) return;
	me->m_fHealth = health;
	if(me->m_nPedState == COOP_PED_FALL) me->m_nGetUpTimer = CTimer::GetTimeInMilliseconds();
	else me->SetFall(0, COOP_ANIM_KO_FRONT, 1);
}

float
CCoop::ReviveGuard(CPed *ped, int weapon)
{
	CPlayerPed *me = RealHostPed();
	if(!me || ped != me) return 0.0f;
	bool lethalAnyway = weapon == COOP_WEAPON_DROWNING || weapon == COOP_WEAPON_EXPLOSION;
	if(rv.down){
		if(lethalAnyway) me->m_fHealth = 1.0f;
		return lethalAnyway ? 0.0f : -1.0f;
	}
	if(lethalAnyway || weapon == COOP_WEAPON_FLAMETHROWER || !ReviveActive() || OthersDown()) return 0.0f;
	// in a car it dies as always; in water it would drown while down
	if(me->bInVehicle || me->bIsInWater || me->DyingOrDead() || CCutsceneMgr::IsRunning()) return 0.0f;
	return COOP_REVIVE_LEND;
}

void
CCoop::ReviveAfterHit(CPed *ped, float lent)
{
	CPlayerPed *me = (CPlayerPed *)ped;
	me->m_fHealth -= lent;
	if(me->m_fHealth > 0.0f) return;
	if(me->DyingOrDead()){	// the exe killed it outright (a head shot): dead as always
		me->m_fHealth = 0.0f;
		return;
	}
	me->m_fHealth = COOP_PLAYER_MAX_HEALTH*COOP_REVIVE_DOWN_HEALTH;
	rv.down = true;
	rv.revived = rv.giveUpReady = false;
	rv.giveUpAt = 0;
	rv.mission = InMission();
	rv.downAt = CTimer::GetTimeInMilliseconds();
	rv.seenSeq = remote.reviveSeq;
	rv.wasCops = me->m_pWanted && me->m_pWanted->m_bIgnoredByCops;
	rv.wasEveryone = me->m_pWanted && me->m_pWanted->m_bIgnoredByEveryone;
	SetIgnored(me, true, true);
	me->SetFall(-1, COOP_ANIM_KO_FRONT, 1);
	printf("[COOP] revive: local player down, %d s to bleed out\n", COOP_REVIVE_BLEED_S);
}

// the enter-car key held: the down player need not wait for the end. True while it is held
static bool
GiveUpHeld(uint32 now, bool &done)
{
	done = false;
	if(!CPad::GetPad(0)->NewState.Triangle){
		rv.giveUpReady = true;
		rv.giveUpAt = 0;
		return false;
	}
	if(!rv.giveUpReady) return false;	// still down from before the fall
	if(!rv.giveUpAt) rv.giveUpAt = now;
	done = (int32)(now - rv.giveUpAt) >= COOP_REVIVE_GIVE_UP_MS;
	return true;
}

static void
StopCpr(CPlayerPed *me)
{
	if(!rv.cpr) return;
	rv.cpr = false;
	for(int i = 0; i < 2; i++){
		CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(me->GetClump(), i ? COOP_REVIVE_KNEEL_ANIM : COOP_REVIVE_CPR_ANIM);
		if(!a) continue;
		a->flags &= ~(ASSOC_BLOCK | ASSOC_REPEAT);
		a->flags |= ASSOC_DELETEFADEDOUT;
		a->blendDelta = -4.0f;
	}
}

// the down player's frame: health draining, the fall kept, the timer, the ways out
static void
DownFrame(CPlayerPed *me, uint32 now, uint32 step)
{
	if(me->m_fHealth <= 0.0f || me->DyingOrDead()){	// drowned or blown up: dead as always
		EndDown(me);
		printf("[COOP] revive: down player died (health %.0f)\n", me->m_fHealth);
		return;
	}
	if(isHost ? !AnyGuestIn() : coopState != COOP_LINKED){
		DieNow(me, "link lost");
		return;
	}
	if(!ReviveActive() || InMission() != rv.mission){
		GetUp(me, me->m_fHealth < 25.0f ? 25.0f : me->m_fHealth, "a mission began or ended, or revive went off");
		return;
	}
	if(isHost ? rv.revived : remote.reviveSeq != rv.seenSeq){
		GetUp(me, COOP_PLAYER_MAX_HEALTH*0.25f, "revived");
		Say("REVIVED.");
		return;
	}
	if(OthersDown()){
		DieNow(me, "every player down");
		return;
	}
	bool helped = Helped(), cutscene = CCutsceneMgr::IsRunning();
	if(cutscene || helped) rv.downAt += step;	// the timer waits for a cutscene and for another player's CPR
	int left = SecondsLeft();
	if(left <= 0){
		DieNow(me, "bled out");
		return;
	}
	bool gaveUp, givingUp = GiveUpHeld(now, gaveUp) && !cutscene;
	if(gaveUp && !cutscene){
		DieNow(me, "gave up");
		return;
	}
	float gone = (now - rv.downAt)/(COOP_REVIVE_BLEED_S*1000.0f);
	me->m_fHealth = Max(1.0f, COOP_PLAYER_MAX_HEALTH*COOP_REVIVE_DOWN_HEALTH*(1.0f - gone));
	if(me->m_nPedState != COOP_PED_FALL && !me->bInVehicle) me->SetFall(-1, COOP_ANIM_KO_FRONT, 1);
	char t[96];
	if(givingUp) snprintf(t, sizeof(t), "GIVING UP...");
	else if(helped) snprintf(t, sizeof(t), "YOUR FRIEND IS REVIVING YOU.");
	else snprintf(t, sizeof(t), "BLEEDING OUT: %d S. HOLD ~k~~VEHICLE_ENTER_EXIT~ TO GIVE UP.", left);
	if(!cutscene) ReviveSay(t);
}

// host: a player's CPR on another one is done
static void
RevivedBy(int by, int num)
{
	printf("[COOP] revive: player %d revived player %d\n", by, num);
	if(num == 1) rv.revived = true;
	else if(num >= 2 && num < MULTI_MAX + 2) link[num - 2].given++;
}

static bool
InReach(CPlayerPed *me, CPed *ped)
{
	CVector d = ped->GetPosition() - me->GetPosition();
	return d.Magnitude2D() < COOP_REVIVE_REACH_M && fabsf(d.z) < 2.0f;
}

// the down player the local one would help: the one it gives CPR already, else the nearest
static bool
FindDown(CPlayerPed *me, PlayerLook &out)
{
	TagShown all[COOP_TAGS_MAX];
	int n = 0;
	if(coopState == COOP_LINKED && haveRemote && (isHost || guest.guestActive)) OwnRemoteLook(all[n++].look);
	n += PeerTags(all + n, COOP_TAGS_MAX - n);
	int best = -1;
	float bestDist = 0.0f;
	for(int i = 0; i < n; i++){
		const PlayerLook &p = all[i].look;
		if(!p.ped || !(p.revive & REV_DOWN)) continue;
		float dist = (p.ped->GetPosition() - me->GetPosition()).Magnitude();
		if(rv.cpr && p.num == rv.cprWho && InReach(me, p.ped)) dist = -1.0f;
		if(best >= 0 && dist >= bestDist) continue;
		best = i;
		bestDist = dist;
	}
	if(best >= 0) out = all[best].look;
	return best >= 0;
}

// a standing player's frame while another is down: the prompt, and CPR while the key is held beside it
static void
ReviverFrame(CPlayerPed *me, uint32 now)
{
	CPad *pad = CPad::GetPad(0);
	bool held = pad->NewState.Cross != 0;
	if(!held) rv.cprWaitRelease = false;
	PlayerLook friendLook;
	bool partner = !rv.down && FindDown(me, friendLook);
	if(partner) GameGroupHasAnim(COOP_REVIVE_CPR_GROUP, COOP_REVIVE_CPR_ANIM);	// streams the CPR anim's block in before it is needed
	CVector d = partner ? friendLook.ped->GetPosition() - me->GetPosition() : CVector(0.0f, 0.0f, 0.0f);
	bool moving = pad->NewState.LeftStickX > 32 || pad->NewState.LeftStickX < -32 || pad->NewState.LeftStickY > 32
		|| pad->NewState.LeftStickY < -32;
	bool can = partner && !me->bInVehicle && !me->DyingOrDead() && !moving && InReach(me, friendLook.ped);
	if(!can || !held || rv.cprWaitRelease){
		StopCpr(me);
		if(partner && !CCutsceneMgr::IsRunning()){
			char t[96];
			snprintf(t, sizeof(t), "FRIEND DOWN: %d S. HOLD ~k~~PED_SPRINT~ BESIDE THEM.", friendLook.downLeft);
			ReviveSay(t);
		}
		return;
	}
	float heading = atan2f(-d.x, d.y);
	me->m_fRotationCur = me->m_fRotationDest = heading;
	me->SetHeading(heading);
	if(!rv.cpr || rv.cprWho != friendLook.num){
		rv.cpr = true;
		rv.cprWho = (uint8)friendLook.num;
		rv.cprAt = now;
		printf("[COOP] revive: CPR started on player %d\n", rv.cprWho);
	}
	bool cprAnim = GameGroupHasAnim(COOP_REVIVE_CPR_GROUP, COOP_REVIVE_CPR_ANIM);
	int id = cprAnim ? COOP_REVIVE_CPR_ANIM : COOP_REVIVE_KNEEL_ANIM;
	CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(me->GetClump(), id);
	if(!a || a->blendDelta < 0.0f){
		a = CAnimManager::BlendAnimation(me->GetClump(), cprAnim ? COOP_REVIVE_CPR_GROUP : COOP_ANIMGRP_STD,
			cprAnim ? COOP_REVIVE_CPR_ANIM : COOP_REVIVE_KNEEL_ANIM, 4.0f);
		if(a) a->flags |= ASSOC_BLOCK | (cprAnim ? ASSOC_REPEAT : 0);
	}
	ReviveSay("REVIVING...");
	if((int32)(now - rv.cprAt) >= COOP_REVIVE_HOLD_MS){
		if(isHost) RevivedBy(1, rv.cprWho);
		else rv.seq++;	// the host passes it on
		rv.cprWaitRelease = true;
		StopCpr(me);
	}
}

// host: this guest's stand-in is left alone by cops and peds while the guest is down
static void
SensorFrame(ReviveLink &l)
{
	bool want = l.placed && (l.bits & REV_DOWN) && host.sensor;
	if(want && !l.sensorIgnored){
		l.sensorIgnored = true;
		l.sensorCops = host.sensor->m_pWanted && host.sensor->m_pWanted->m_bIgnoredByCops;
		l.sensorEveryone = host.sensor->m_pWanted && host.sensor->m_pWanted->m_bIgnoredByEveryone;
		SetIgnored(host.sensor, true, true);
	}else if(!want && l.sensorIgnored){
		l.sensorIgnored = false;
		SetIgnored(host.sensor, l.sensorCops, l.sensorEveryone);
	}
}

// host: what the guest whose variables are in tells of itself, and the revives it completed since
static void
LinkFrame(ReviveLink &l)
{
	bool was = l.in, blocks = coopLink.reviveInHave;
	l.in = isHost && coopState == COOP_LINKED && haveRemote;
	l.placed = l.in && proxy;
	l.bits = l.in ? remote.revive : 0;
	l.dead = l.in && RemoteDead();
	SensorFrame(l);
	if(!l.in){
		memset(&l, 0, sizeof(l));
		return;
	}
	l.who = blocks ? coopLink.reviveIn.who : 1;	// a build without the block knows only the host
	uint8 seq = blocks ? coopLink.reviveIn.seq : remote.reviveSeq;
	if(was && seq != l.seenSeq) RevivedBy(CoopMultiCur() + 2, l.who);
	l.seenSeq = seq;
}

// for each guest's variables; the local player's part once a frame, with whichever guest's come first
void
CCoop::ReviveFrame(void)
{
	LinkFrame(link[CoopMultiCur()]);
	if(rv.frame == CTimer::GetFrameCounter()) return;
	rv.frame = CTimer::GetFrameCounter();
	uint32 now = CTimer::GetTimeInMilliseconds();
	uint32 step = rv.lastMs && (int32)(now - rv.lastMs) > 0 && now - rv.lastMs < 1000 ? now - rv.lastMs : 0;
	rv.lastMs = now;
	CPlayerPed *me = RealHostPed();
	if(!me){
		rv.down = rv.cpr = false;
		return;
	}
	if(rv.down) DownFrame(me, now, step);
	else rv.seenSeq = remote.reviveSeq;
	ReviverFrame(me, now);
}

void
CCoop::ReviveFill(uint8 &bits, uint8 &downLeft, uint8 &seq)
{
	ReviveLink &l = link[CoopMultiCur()];
	bits = 0;
	if(isHost && reviveSetting) bits |= REV_SETTING;
	if(isHost && coopState == COOP_LINKED && haveRemote && proxy && reviveSetting) bits |= REV_ACTIVE;
	if(rv.down) bits |= REV_DOWN;
	if(rv.cpr && (!isHost || rv.cprWho == CoopMultiCur() + 2)) bits |= REV_CPR;	// a guest hears only of the CPR it gets
	downLeft = (uint8)(rv.down ? Max(SecondsLeft(), 0) : 0);
	seq = isHost ? l.given : rv.seq;
}

int
FillReviveBlock(uint8 *out, int cap)
{
	BlockRevive b;
	if(cap < (int)sizeof(b)) return 0;
	memset(&b, 0, sizeof(b));
	int c = CoopMultiCur();
	b.who = rv.cprWho;
	b.seq = isHost ? link[c].given : rv.seq;
	if(isHost){
		if(CCoop::OnMissionFor(true)) b.flags |= RVF_MISSION;
		if((rv.cpr && rv.cprWho == c + 2) || GuestHelps(c + 2)) b.flags |= RVF_HELPED;
		CPlayerPed *me = CCoop::RealHostPed();
		if((rv.down || (me && me->DyingOrDead())) && GuestsDown(c)) b.flags |= RVF_ALONE;
	}
	memcpy(out, &b, sizeof(b));
	return sizeof(b);
}

void
ApplyReviveBlock(const uint8 *data, int len)
{
	CoopBlockCopy(&coopLink.reviveIn, sizeof(coopLink.reviveIn), data, len);
	coopLink.reviveInHave = true;
}
