// Revive: with the host's REVIVE row on, a player killed on foot during a mission or side job goes down instead: it lies in the knock-out
// pose with 1 health, no control and nobody after it, for COOP_REVIVE_BLEED_S. The other player kneels beside it and holds sprint
// for COOP_REVIVE_HOLD_MS of CPR; the down one gets up (the engine's own get-up) with a quarter of its health. Both screens show it
// through the avatars' anim sync. The timer running out, both players down, the link lost, drowning or an explosion: the down one dies
// as always (the host's mission fails as it did). The mission ending gets the down player up. The state packet carries it (REV_*):
// the host's setting and whether it applies now, each side's down state, seconds left and completed revives.
#include "coop_internal.h"
#include "Wanted.h"

#define COOP_REVIVE_BLEED_S 30
#define COOP_REVIVE_HOLD_MS 3000
#define COOP_REVIVE_REACH_M 2.0f	// the reviver's distance to the down player, 2D
#define COOP_REVIVE_LEND 1000.0f	// health lent around the exe's damage handler: the killing hit leaves the player standing

static struct {
	bool down;	// the local player is down
	uint32 downAt;	// game time it went down (moved on while a cutscene runs or the other player gives CPR)
	uint32 lastMs;	// game time of the last frame
	uint8 seenSeq;	// the other player's reviveSeq when this one went down
	uint8 seq;	// revives this player has completed
	bool cpr;	// the local player is giving CPR
	uint32 cprAt;
	bool cprWaitRelease;	// a revive just ended: the key is let go before the next
	bool wasCops, wasEveryone;	// the local player's ignore flags before it went down
	bool sensorIgnored, sensorCops, sensorEveryone;	// host: the guest's stand-in while the guest is down
	uint32 sayAt;
} rv;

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

// linked, the other player in this world, and the host's setting on during this player's mission or side job (the other's own taxi job is
// not: a player shot beside it dies as in free play)
static bool
ReviveActive(void)
{
	if(coopState != COOP_LINKED || !haveRemote || !proxy) return false;
	if(isHost) return CCoop::reviveSetting && CCoop::OnMissionFor(false);
	return guest.guestActive && (remote.revive & REV_ACTIVE);
}

static bool
PartnerDown(void)
{
	return coopState == COOP_LINKED && haveRemote && proxy && (isHost || guest.guestActive) && (remote.revive & REV_DOWN);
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
	if(rv.down) return lethalAnyway ? 0.0f : -1.0f;
	if(lethalAnyway || weapon == COOP_WEAPON_FLAMETHROWER || !ReviveActive() || PartnerDown()) return 0.0f;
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
	me->m_fHealth = 1.0f;
	rv.down = true;
	rv.downAt = CTimer::GetTimeInMilliseconds();
	rv.seenSeq = remote.reviveSeq;
	rv.wasCops = me->m_pWanted && me->m_pWanted->m_bIgnoredByCops;
	rv.wasEveryone = me->m_pWanted && me->m_pWanted->m_bIgnoredByEveryone;
	SetIgnored(me, true, true);
	me->SetFall(-1, COOP_ANIM_KO_FRONT, 1);
	printf("[COOP] revive: local player down, %d s to bleed out\n", COOP_REVIVE_BLEED_S);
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

// the down player's frame: health held, the fall kept, the timer, the ways out
static void
DownFrame(CPlayerPed *me, uint32 now, uint32 step)
{
	if(me->m_fHealth <= 0.0f || me->DyingOrDead()){	// drowned or blown up: dead as always
		EndDown(me);
		printf("[COOP] revive: down player died (health %.0f)\n", me->m_fHealth);
		return;
	}
	if(coopState != COOP_LINKED){
		DieNow(me, "link lost");
		return;
	}
	if(!ReviveActive()){
		GetUp(me, me->m_fHealth < 25.0f ? 25.0f : me->m_fHealth, "the mission ended");
		return;
	}
	if(remote.reviveSeq != rv.seenSeq){
		GetUp(me, COOP_PLAYER_MAX_HEALTH*0.25f, "revived");
		Say("REVIVED.");
		return;
	}
	if(remote.revive & REV_DOWN){
		DieNow(me, "both players down");
		return;
	}
	bool helped = (remote.revive & REV_CPR) != 0;
	if(CCutsceneMgr::IsRunning() || helped) rv.downAt += step;	// the timer waits for a cutscene and for the other one's CPR
	int left = COOP_REVIVE_BLEED_S - (int)((now - rv.downAt)/1000);
	if(left <= 0){
		DieNow(me, "bled out");
		return;
	}
	me->m_fHealth = 1.0f;
	if(me->m_nPedState != COOP_PED_FALL && !me->bInVehicle) me->SetFall(-1, COOP_ANIM_KO_FRONT, 1);
	char t[96];
	if(helped) snprintf(t, sizeof(t), "YOUR FRIEND IS REVIVING YOU.");
	else snprintf(t, sizeof(t), "YOU ARE DOWN: %d S. WAIT FOR YOUR FRIEND.", left);
	if(!CCutsceneMgr::IsRunning()) ReviveSay(t);
}

// the other player's frame while this one is down: the prompt, and CPR while the key is held beside it
static void
ReviverFrame(CPlayerPed *me, uint32 now)
{
	CPad *pad = CPad::GetPad(0);
	bool held = pad->NewState.Cross != 0;
	if(!held) rv.cprWaitRelease = false;
	bool partner = PartnerDown() && !rv.down;
	if(partner) GameGroupHasAnim(COOP_REVIVE_CPR_GROUP, COOP_REVIVE_CPR_ANIM);	// streams the CPR anim's block in before it is needed
	CVector d = partner ? proxy->GetPosition() - me->GetPosition() : CVector(0.0f, 0.0f, 0.0f);
	bool moving = pad->NewState.LeftStickX > 32 || pad->NewState.LeftStickX < -32 || pad->NewState.LeftStickY > 32
		|| pad->NewState.LeftStickY < -32;
	bool can = partner && !me->bInVehicle && !me->DyingOrDead() && !moving && d.Magnitude2D() < COOP_REVIVE_REACH_M && fabsf(d.z) < 2.0f;
	if(!can || !held || rv.cprWaitRelease){
		StopCpr(me);
		if(partner && !CCutsceneMgr::IsRunning()){
			char t[96];
			snprintf(t, sizeof(t), "FRIEND DOWN: %d S. HOLD ~k~~PED_SPRINT~ BESIDE THEM.", remote.downLeft);
			ReviveSay(t);
		}
		return;
	}
	float heading = atan2f(-d.x, d.y);
	me->m_fRotationCur = me->m_fRotationDest = heading;
	me->SetHeading(heading);
	if(!rv.cpr){
		rv.cpr = true;
		rv.cprAt = now;
		printf("[COOP] revive: CPR started\n");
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
		rv.seq++;
		rv.cprWaitRelease = true;
		StopCpr(me);
		printf("[COOP] revive: CPR done (revive %d)\n", rv.seq);
	}
}

// host: the guest's stand-in is left alone by cops and peds while the guest is down
static void
SensorFrame(void)
{
	if(!isHost) return;
	bool want = PartnerDown() && host.sensor;
	if(want && !rv.sensorIgnored){
		rv.sensorIgnored = true;
		rv.sensorCops = host.sensor->m_pWanted && host.sensor->m_pWanted->m_bIgnoredByCops;
		rv.sensorEveryone = host.sensor->m_pWanted && host.sensor->m_pWanted->m_bIgnoredByEveryone;
		SetIgnored(host.sensor, true, true);
	}else if(!want && rv.sensorIgnored){
		rv.sensorIgnored = false;
		SetIgnored(host.sensor, rv.sensorCops, rv.sensorEveryone);
	}
}

void
CCoop::ReviveFrame(void)
{
	uint32 now = CTimer::GetTimeInMilliseconds();
	uint32 step = rv.lastMs && (int32)(now - rv.lastMs) > 0 && now - rv.lastMs < 1000 ? now - rv.lastMs : 0;
	rv.lastMs = now;
	CPlayerPed *me = RealHostPed();
	SensorFrame();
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
	bits = 0;
	if(isHost && reviveSetting) bits |= REV_SETTING;
	if(isHost && coopState == COOP_LINKED && haveRemote && proxy && reviveSetting && OnMissionFor(true)) bits |= REV_ACTIVE;	// for the guest
	if(rv.down) bits |= REV_DOWN;
	if(rv.cpr) bits |= REV_CPR;
	int left = rv.down ? COOP_REVIVE_BLEED_S - (int)((CTimer::GetTimeInMilliseconds() - rv.downAt)/1000) : 0;
	downLeft = (uint8)(left < 0 ? 0 : left);
	seq = rv.seq;
}
