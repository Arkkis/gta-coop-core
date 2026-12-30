// The guest as a player on the host: the hidden stand-in ped, the AI player swap, the second population pass, garages for the guest.
#include <signal.h>
#ifndef _WIN32
#include <execinfo.h>
#include <unistd.h>
#endif
#include "coop_internal.h"
#include "coop_multi.h"
#ifdef _WIN32
#include <direct.h>	// _mkdir
#else
#include <sys/stat.h>
#endif
#include "CopPed.h"
#include "Wanted.h"
#include "PedType.h"
#include "EventList.h"
#include "ScriptCommands.h"
#include "User.h"
#include "OnscreenTimer.h"
#include "Radar.h"
#include "Phones.h"
// distances (metres)
#define COOP_MARKER_JUMP_M 20.0f	// the guest moved this far in one update was teleported: script markers wait
#define COOP_MARKER_RELEASE_M 3.0f	// until it has walked this far
#define COOP_COP_GUEST_M 150.0f	// a cop within this of a guest only that guest is wanted for is the guest's (the population keeps cops so far)
#define COOP_LEADER_FAR_M 30.0f	// a leader further than this is lost (the exe's own)

char logPath[256];	// set by core/src/main.cpp

// test switches, read once (release reads none: TestEnv)
static const bool copLog = LogEnv("COOP_COPLOG") != nil;	// the police near each player and whom they chase
static const bool spawnViewLogOnly = TestEnv("COOP_SPAWNVIEW_LOGONLY") != nil;	// a spawn in another player's view is logged, made anyway

static bool GuestWorldPos(CVector *out);
static void ShareWanted(void);
static void CopAudit(void);
static void ReleaseStandinCops(void);
static bool GuestCamMatrix(CMatrix &m);
static void GuestOutOfPlayFrom(const char *why);	// host: at its death or arrest: no car or fire keeps it as the culprit

// ---------------------------------------------------------------- the guest as a player for police and pedestrians
// "Who is the player right now": a stack of scopes. PlayerPush(as, parts) saves the named parts and PlayerPop puts back exactly those, so scopes nest.
// as nil: the level is there but the ped stays (a caller's Pop stays paired). PS_LAWCLOCK and PS_CAMERA go to the other player's in the Push;
// PS_PAD, PS_TEXT and PS_GARAGECAM are saved only: the caller sets the values it wants.
struct PlayerLevel {
	uint32 parts;
	CPlayerPed *ped;	// the focus ped before this level, kept whatever the parts: RealHostPed reads the bottom one
	int16 mask;
	bool hold;
	uint8 textFor;
	CMatrix mat, camMat;
	float frontX, frontY;
	CGarage *garageCam, *garageCamHack;
	bool camOutside;
	void *from;	// the caller, for the leak check (a level left in place makes the stand-in "the player" for the rest of the frame)
};
static PlayerLevel playerStack[8];
static int playerDepth;	// may pass the array: those levels hold nothing
static bool aiPushed;	// AiBegin pushed a level for AiEnd to pop

void
PlayerPush(CPlayerPed *as, uint32 parts)
{
	if(playerDepth >= (int)ARRAY_SIZE(playerStack)){
		playerDepth++;
		printf("[COOP] player scope too deep (%d): this one changes nothing\n", playerDepth);
		return;
	}
	PlayerLevel &l = playerStack[playerDepth++];
	CPlayerPed *&focus = CWorld::Players[CWorld::PlayerInFocus].m_pPed;
	l.ped = focus;
	l.from = __builtin_return_address(0);
	if(!as) parts &= ~PS_PED;
	if(parts & PS_PED) focus = as;
	if(parts & PS_PAD){
		l.mask = CPad::GetPad(0)->DisablePlayerControls;
		l.hold = CCoop::scriptHoldsPlayer;
	}
	if(parts & PS_TEXT) l.textFor = CCoop::textFor;
	if(parts & PS_GARAGECAM){
		l.garageCam = TheCamera.pToGarageWeAreIn;
		l.garageCamHack = TheCamera.pToGarageWeAreInForHackAvoidFirstPerson;
		l.camOutside = CGarages::bCamShouldBeOutisde;
	}
	if(parts & PS_LAWCLOCK){	// each player's police cars come on its own clock
		uint32 mine = CCarCtrl::LastTimeLawEnforcerCreated;
		CCarCtrl::LastTimeLawEnforcerCreated = host.link.lawCarTime <= CTimer::GetTimeInMilliseconds() ? host.link.lawCarTime : 0;
		host.link.lawCarTime = mine;
	}
	// spawning and removal test the camera (direction, on screen): with the host's, things appeared right in front of the guest
	if(parts & PS_CAMERA){
		CMatrix m;
		if(GuestCamMatrix(m)){
			l.mat = TheCamera.GetMatrix();
			l.camMat = TheCamera.m_cameraMatrix;
			l.frontX = TheCamera.CamFrontXNorm;
			l.frontY = TheCamera.CamFrontYNorm;
			TheCamera.GetMatrix() = m;
			TheCamera.m_cameraMatrix = Invert(m);
			CVector2D f2(m.GetForward().x, m.GetForward().y);
			f2.Normalise();
			TheCamera.CamFrontXNorm = f2.x;
			TheCamera.CamFrontYNorm = f2.y;
		}else parts &= ~PS_CAMERA;
	}
	l.parts = parts;
}

void
PlayerPop(void)
{
	if(playerDepth == 0) return;
	if(playerDepth-- > (int)ARRAY_SIZE(playerStack)) return;
	PlayerLevel &l = playerStack[playerDepth];
	if(l.parts & PS_CAMERA){
		TheCamera.GetMatrix() = l.mat;
		TheCamera.m_cameraMatrix = l.camMat;
		TheCamera.CamFrontXNorm = l.frontX;
		TheCamera.CamFrontYNorm = l.frontY;
	}
	if(l.parts & PS_LAWCLOCK){
		uint32 other = CCarCtrl::LastTimeLawEnforcerCreated;
		CCarCtrl::LastTimeLawEnforcerCreated = host.link.lawCarTime;
		host.link.lawCarTime = other;
	}
	if(l.parts & PS_GARAGECAM){
		TheCamera.pToGarageWeAreIn = l.garageCam;
		TheCamera.pToGarageWeAreInForHackAvoidFirstPerson = l.garageCamHack;
		CGarages::bCamShouldBeOutisde = l.camOutside;
	}
	if(l.parts & PS_TEXT) CCoop::textFor = l.textFor;
	if(l.parts & PS_PAD){
		CPad::GetPad(0)->DisablePlayerControls = l.mask;
		CCoop::scriptHoldsPlayer = l.hold;
	}
	if(l.parts & PS_PED) CWorld::Players[CWorld::PlayerInFocus].m_pPed = l.ped;
}

// the stack's bottom ped: the local player, whoever a scope has put in its place
CPlayerPed *
CCoop::RealHostPed(void)
{
	return playerDepth > 0 ? playerStack[0].ped : CWorld::Players[CWorld::PlayerInFocus].m_pPed;
}

bool
PlayerSwapped(void)
{
	return playerDepth > 0 && CWorld::Players[CWorld::PlayerInFocus].m_pPed != playerStack[0].ped;
}

static void
PlayerUnwind(void)
{
	while(playerDepth > 0) PlayerPop();
	aiPushed = false;
}

// host, at the start of each frame: a scope nobody closed is closed here, and named (offset for addr2line -f -e <binary>)
void
SwapLeakCheck(void)
{
	if(playerDepth == 0) return;
	uintptr base = CoopCodeBase();
	printf("[COOP] player swap leaked from +0x%lx: the stand-in stayed the player past its caller; undone\n",
		(unsigned long)((uintptr)playerStack[Min(playerDepth, (int)ARRAY_SIZE(playerStack)) - 1].from - base));
	PlayerUnwind();
}

// host: a guest left standing where a mission ended or where it was teleported may be on a contact's marker (Payday for Ray ends on
// Ray's): it starts no mission there until it has moved 3 m (the solo player is moved off by the mission's ending, the guest is not)
bool
CCoop::GuestMarkerHeld(void)
{
	return host.link.markerHold;
}

static void
UpdateMarkerHold(void)
{
	bool &wasOnMission = host.link.wasOnMission;
	CVector &last = host.link.markerLast;
	bool &markerHold = host.link.markerHold;
	CVector &markerHoldAt = host.link.markerHoldAt;
	CVector g;
	if(!GuestWorldPos(&g)) return;
	// (the host's own taxi job is not the guest's: its end moves nobody)
	bool onMission = CTheScripts::bAlreadyRunningAMissionScript && (!CTheScripts::IsPlayerOnAMission() || CCoop::OnMissionFor(true));
	bool jumped = last.MagnitudeSqr() > 1.0f && (CVector2D(g) - CVector2D(last)).MagnitudeSqr() > COOP_MARKER_JUMP_M*COOP_MARKER_JUMP_M;
	if((wasOnMission && !onMission) || jumped){
		markerHold = true;
		markerHoldAt = g;
		printf("[COOP] guest marker hold at %.0f %.0f (%s)\n", g.x, g.y, jumped ? "teleported" : "mission ended");
	}else if(markerHold && (CVector2D(g) - CVector2D(markerHoldAt)).MagnitudeSqr() > COOP_MARKER_RELEASE_M*COOP_MARKER_RELEASE_M){
		markerHold = false;
		printf("[COOP] guest marker hold released\n");
	}
	wasOnMission = onMission;
	last = g;
}

// Host, no stand-in yet: makes the hidden player that stands for the guest. False while it cannot be made (pool nearly full, skin not loaded).
static bool
MakeSensor(void)
{
	if(CPools::GetPedPool()->GetNoOfUsedSpaces() > CPools::GetPedPool()->GetSize() - 20) return false;
	// the player skin is swapped out (cutscene): the ctor would crash
	if(!CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetRwObject()) return false;
	host.sensor = new CPlayerPed();
	host.sensor->m_nPedType = PEDTYPE_PLAYER2;	// still IsPlayer(), but the save code only knows PLAYER1
	host.sensor->bIsStatic = true;
	host.sensor->bIsVisible = false;
	host.sensor->bUsesCollision = false;
	host.sensor->bAffectedByGravity = false;
	host.sensor->CharCreatedBy = MISSION_CHAR;
	host.sensor->SetPosition(CVector(0.0f, 0.0f, -300.0f));
	host.sensorWeapon = -1;
	printf("[COOP] hidden guest player created\n");
	return true;
}

// Host, linked: the stand-in at the guest's newest position and heading, in the guest's car or on foot with its speed and gait.
static void
PlaceSensorAtGuest(void)
{
	CVehicle *gv = GuestCar();
	// the guest's newest position, a few metres ahead of its car's copy at speed (that copy is drawn in the past): script locates read the
	// guest's real position
	host.sensor->SetPosition(CVector(remote.x, remote.y, remote.z));
	host.sensor->m_fRotationCur = host.sensor->m_fRotationDest = remote.heading;
	host.sensor->SetHeading(remote.heading);
	if(gv){
		host.sensor->m_pMyVehicle = gv;
		// nil the moment the car is deleted, not at the next update (already registered: a no-op)
		gv->RegisterReference((CEntity**)&host.sensor->m_pMyVehicle);
		host.sensor->bInVehicle = true;
		host.sensor->m_nPedState = COOP_PED_DRIVING;
		host.sensor->m_vecMoveSpeed = gv->m_vecMoveSpeed;
	}else{
		host.sensor->m_pMyVehicle = nil;
		host.sensor->bInVehicle = false;
		if(host.sensor->m_nPedState == COOP_PED_DRIVING || host.sensor->m_nPedState == COOP_PED_DEAD)
			host.sensor->m_nPedState = COOP_PED_IDLE;
		host.sensor->m_vecMoveSpeed = CVector(-Sin(remote.heading), Cos(remote.heading), 0.0f)*(remoteSpeed/30.0f);
		// the guest's gait, as its avatar plays it: IS_PLAYER_STOPPED reads the move state (else it stays NONE: always stopped)
		float ms = remote.moveSpeed/50.0f;
		host.sensor->m_nMoveState = remote.moveState == COOP_MOVE_SPRINT ? COOP_MOVE_SPRINT : ms < 0.05f ? COOP_MOVE_STILL
			: ms < 1.0f ? COOP_MOVE_WALK : COOP_MOVE_RUN;
	}
}

// Host, linked: the guest's own player just died: the script's death check sees it for a moment, and its wanted level is cleared.
static void
WatchGuestDeath(void)
{
	bool &wasDead = host.link.guestWasDead;
	if(remote.guestDead && !wasDead){
		host.guestWastedUntil = NowMs() + 1500;
		// wasted clears the wanted level, as the host's own death does (an arrest alone would reset the guest's)
		host.sensor->m_pWanted->Reset();
		// and what it did just before is no crime any more (hits in flight would bring the stars back by the respawn)
		GuestOutOfPlayFrom("died");
		ReleaseStandinCops();	// an arrest under way ends with the death: it went through after the respawn at the hospital
		host.bustQuietUntil = NowMs() + 10000;
		printf("[COOP] guest died: its wanted level cleared\n");
	}
	wasDead = remote.guestDead;
}

// Host, linked: the stand-in holds the guest's weapon.
static void
ArmSensor(void)
{
	if(host.sensorWeapon != remote.weapon){
		host.sensorWeapon = remote.weapon;
		if(remote.weapon != COOP_WEAPON_UNARMED) GiveExactWeapon(host.sensor, remote.weapon, 500, true);
		else WeaponInHand(host.sensor, COOP_WEAPON_UNARMED);
	}
}

// Host, linked: the police arrested the stand-in: the guest is busted (once in the quiet window, never when dead), the cop freed.
static void
BustGuest(void)
{
	if((!host.bustQuietUntil || (int32)(NowMs() - host.bustQuietUntil) >= 0) && !remote.guestDead){	// a dead guest is not arrested
		host.bustSeq++;
		host.guestBustedUntil = NowMs() + 1500;
		printf("[COOP] guest busted (%u)\n", host.bustSeq);
		GuestOutOfPlayFrom("busted");
	}else printf("[COOP] stand-in arrested again within the quiet window (or the guest is dead): not busted\n");	// always on
	host.bustQuietUntil = NowMs() + 10000;	// the guest's fade and restart: no second arrest meanwhile
	ReleaseStandinCops();
	host.sensor->m_nPedState = COOP_PED_IDLE;
	host.sensor->m_bCanBeDamaged = true;
	host.sensor->m_pWanted->Reset();
}

// host: keep the hidden stand-in player where the guest is, with its health, weapon and car
void
UpdateSensor(void)
{
	if(!isHost || !FindPlayerPed()) return;
	UpdateMarkerHold();
	if(!host.sensor && !MakeSensor()) return;
	// its car was deleted since the last update (the registered reference went nil)
	if(host.sensor->bInVehicle && !host.sensor->m_pMyVehicle) host.sensor->bInVehicle = false;
	bool live = coopState == COOP_LINKED && haveRemote;
	if(!live){
		host.sensor->SetPosition(CVector(0.0f, 0.0f, -300.0f));	// parked out of everyone's way (never deleted: AI may still point at it)
		host.sensor->bInVehicle = false;
		host.sensor->m_pMyVehicle = nil;
		return;
	}
	PlaceSensorAtGuest();
	host.sensor->m_fHealth = remote.guestHealth;
	host.sensor->m_fArmour = remote.guestArmour;
	WatchGuestDeath();
	if(remote.guestDead) host.sensor->m_nPedState = COOP_PED_DEAD;
	ShareWanted();
	ArmSensor();
	host.sensor->bIsShooting = remote.firing != 0;
	CCoop::GarageLockCheck();
	CoopTest::Sensor();
	// the police arrested the stand-in: the guest goes through the engine's own BUSTED flow; free the cop, drop the wanted level
	CopAudit();
	if(host.sensor->m_nPedState == COOP_PED_ARRESTED || host.sensor->m_pArrestingCop) BustGuest();
	PlayerPush(host.sensor, PS_PED);	// its wanted level: the police react to what the guest did
	host.sensor->m_pWanted->Update();
	PlayerPop();
}

// always on: a cop within 12 m of the guest's car that is busting someone: whom it takes for the player (the host riding along, the stand-in,
// the avatar at the wheel) decides whether the arrest reaches the guest ("the cop stands there aiming while I drive off")
static void
CopAudit(void)
{
	CVehicle *gv = GuestCar();
	if(!gv) return;
	static uint32 lastSaid;
	static int said;
	if(CoopEvery(lastSaid, 1000)){
		said = 0;
	}
	CPed *hp = CCoop::RealHostPed();
	CPedPool *pp = CPools::GetPedPool();
	for(int i = 0; i < pp->GetSize() && said < 3; i++){
		CPed *c = pp->GetSlot(i);
		if(!c || c->m_nPedType != PEDTYPE_COP || c->bInVehicle) continue;
		float dist = (c->GetPosition() - gv->GetPosition()).Magnitude();
		if(dist > 12.0f) continue;
		bool busting = c->m_nPedState == COOP_PED_ARREST_PLAYER || c->m_nPedState == COOP_PED_CARJACK || c->m_nPedState == COOP_PED_SEEK_POS
			|| c->m_nPedState == COOP_PED_SEEK_ENTITY || c->m_objective == OBJECTIVE_ENTER_CAR_AS_DRIVER
			|| c->m_objective == OBJECTIVE_KILL_CHAR_ON_FOOT;
		if(!busting) continue;
		said++;
		CEntity *tgt = c->m_pSeekTarget, *obj = c->m_pedInObjective;
		const char *who = !tgt ? "nobody" : tgt == host.sensor ? "the stand-in" : tgt == hp ? "the host" : tgt == proxy ? "the avatar"
			: "someone else";
		const char *who2 = !obj ? "nobody" : obj == host.sensor ? "the stand-in" : obj == hp ? "the host" : obj == proxy ? "the avatar"
			: "someone else";
		printf("[COOP] cop %d %.1f m from the guest's car: state %d objective %d%s seeks %s, in objective %s, car objective %s; stand-in state %d, host state %d (speed %.1f m/s)\n",
			pp->GetJustIndex_NoFreeAssert(c), dist, c->m_nPedState, c->m_objective, ((CCopPed*)c)->m_bIsInPursuit ? " in pursuit" : "", who,
			who2, c->m_carInObjective == gv ? "the guest's car" : c->m_carInObjective ? "another car" : "none",
			host.sensor ? host.sensor->m_nPedState : -1, hp ? hp->m_nPedState : -1, gv->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S);
	}
}

void
CCoop::WantedTrace(CWanted *w, const char *what, int level, void *from)
{
	if(!isHost || !host.sensor || w != host.sensor->m_pWanted) return;
	// always on
	printf("[COOP] stand-in wanted: %s %d (was %d, chaos %d) from +0x%lx\n",
		what, level, w->GetWantedLevel(), w->m_nChaos, (unsigned long)((uintptr)from - CoopCodeBase()));
}

// The guest's death or arrest resets its wanted level; what it did just before still arrives here afterwards (hit events a round trip
// late, run-overs held to the shown moment, a grenade or rocket that goes off later, a car it set burning or rigged that blows up seconds
// later with the stand-in as its culprit) and bring the stars back by the respawn. While the guest is dead, under arrest or was within 2 s, none of that is
// its crime: damage still lands, nobody is blamed.
bool
GuestOutOfPlay(void)
{
	if(!isHost || !haveRemote) return false;
	return host.oldLifeEvent || remote.guestDead || remote.pedState == COOP_PED_ARRESTED || remote.pedState == COOP_PED_DIE
		|| remote.pedState == COOP_PED_DEAD;
}

// The guest's life count rides in every event it sends and in its state packet: an event made before its latest death or arrest is from a past
// life. The host expects the next life at once when it busts the guest itself (the guest hears of it a one-way trip later, its events of that
// moment still carry the old count); a guest that never got that bust (dead already) is taken at its word after 3 s alive.
bool
GuestEventFromPastLife(uint8 life)
{
	uint8 cur = host.link.guestLife;
	bool alive = !remote.guestDead && remote.pedState != COOP_PED_ARRESTED && remote.pedState != COOP_PED_DIE
		&& remote.pedState != COOP_PED_DEAD, giveUp;
	bool past = CoopEventPastLife(life, cur, host.link.guestLifeMin, host.link.guestLifeMinAt, alive, NowMs(), &giveUp);
	if(giveUp){
		printf("[COOP] the guest never started the life the host expected (%d): it is on %d\n", host.link.guestLifeMin, cur);
		host.link.guestLifeMin = cur;
	}
	return past;
}

static void
GuestOutOfPlayFrom(const char *why)
{
	// a rampage fails for both on either player's death or arrest (a failure fails both)
	if(CCoop::IsHostLinked() && CDarkel::FrenzyOnGoing()){
		printf("[COOP] rampage: the guest %s: it fails for both\n", why);	// always on
		CDarkel::ResetOnPlayerDeath();
	}
	// the host busted it: its next life starts now here
	if(!strcmp(why, "busted")){
		host.link.guestLifeMin = host.link.guestLife + 1;
		host.link.guestLifeMinAt = NowMs();
	}
	int cleared = 0;
	ForEachVehicle([&](CVehicle *v){
		// a bomb timer it started
		if(v->m_pBlowUpEntity && (v->m_pBlowUpEntity == host.sensor || v->m_pBlowUpEntity == proxy)){
			v->m_pBlowUpEntity = nil;
			cleared++;
		}
		// a car it set burning
		if(v->IsCar() && ((CAutomobile*)v)->m_pSetOnFireEntity
			&& (((CAutomobile*)v)->m_pSetOnFireEntity == host.sensor || ((CAutomobile*)v)->m_pSetOnFireEntity == proxy)){
			((CAutomobile*)v)->m_pSetOnFireEntity = nil;
			cleared++;
		}
	});
	for(int i = 0; i < NUM_FIRES; i++)
		if(gFireManager.m_aFires[i].m_bIsOngoing && gFireManager.m_aFires[i].m_pSource
			&& (gFireManager.m_aFires[i].m_pSource == host.sensor || gFireManager.m_aFires[i].m_pSource == proxy)){
			gFireManager.m_aFires[i].m_pSource = nil;
			cleared++;
		}
	printf("[COOP] guest %s: what it did before is no crime of its now (%d cars and fires no longer its)\n", why, cleared);	// always on
	// a rampage ends with either player's death or arrest (CPlayerInfo::KillPlayer and ArrestPlayer fail the host's own): the guest's copy
	// follows
	if(CDarkel::FrenzyOnGoing()){
		CDarkel::ResetOnPlayerDeath();	// this status (misc part 5) and does not start again
		// the host's player is alive: the sound of a rampage run out
		if(CDarkel::bStandardSoundAndMessages) DMAudio.PlayFrontEndSound(SOUND_RAMPAGE_FAILED, 0);
		printf("[COOP] the guest %s during a rampage: the rampage fails\n", !strcmp(why, "died") ? "died" : "was busted");	// always on
	}
}

bool
CCoop::GuestCrimeBlocked(CEntity *criminal)
{
	CoopPlace g;
	if(!isHost || !CoopMultiGuestOf(criminal, g) || !g.sensor || !g.outOfPlay) return false;
	static uint32 said;
	if(CoopEvery(said, 1000)){
		printf("[COOP] a crime of the guest's while it is out of play (dead or busted): not reported\n");
	}
	return true;
}

// Every cop arresting the stand-in lets go of it. ClearPursuit alone did nothing: it works on FindPlayerPed()'s list (the host's, outside
// the AI swap) and returns at once for a cop not in pursuit, so the arresting cop would stay in PED_ARREST_PLAYER, hold its arrest pose where
// the guest was busted and set the stand-in PED_ARRESTED again every frame, which keeps the 10 s arrest-free window going for good: the
// guest could not be busted again while that cop lived.
static void
ReleaseStandinCops(void)
{
	PlayerPush(host.sensor, PS_PED);	// ClearPursuit takes the stand-in's pursuit list
	CPool<CPed,CPlayerPed> *pool = CPools::GetPedPool();
	for(int i = 0; i < pool->GetSize(); i++){
		CPed *p = pool->GetSlot(i);
		if(!p || p->m_nPedType != PEDTYPE_COP || p == host.sensor) continue;
		CCopPed *cop = (CCopPed*)p;
		if(cop != host.sensor->m_pArrestingCop && !(cop->m_nPedState == COOP_PED_ARREST_PLAYER && cop->m_pSeekTarget == host.sensor))
			continue;
		cop->ClearPursuit();
		if(cop->m_nPedState == COOP_PED_ARREST_PLAYER){
			cop->m_bIsInPursuit = false;
			cop->m_objective = OBJECTIVE_NONE;
			cop->m_prevObjective = OBJECTIVE_NONE;
			cop->m_nLastPedState = COOP_PED_NONE;
			CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(cop->GetClump(), COOP_ANIM_ARREST);
			if(a) a->blendDelta = -4.0f;
			cop->SetPedState(COOP_PED_IDLE);
			cop->SetWanderPath(CGeneral::GetRandomNumberInRange(0.0f, 8.0f));
		}
		printf("[COOP] cop %d lets go of the guest's stand-in (state now %d)\n", i, cop->m_nPedState);	// always on
	}
	PlayerPop();
	host.sensor->m_pArrestingCop = nil;
}

void
GuestArrestedThere(void)
{
	host.bustQuietUntil = NowMs() + 10000;
	if(host.sensor){
		host.sensor->m_pArrestingCop = nil;
		host.sensor->m_pWanted->Reset();
	}
	host.guestBustedUntil = NowMs() + 1500;
	printf("[COOP] guest busted there (by a cop it owns): its wanted level cleared here\n");	// always on
	GuestOutOfPlayFrom("busted there");
}

bool
CCoop::IsSensor(CEntity *e)
{
	return e && (e == host.sensor || CoopMultiIsSensor(e));
}

// each ped or car closer to the guest than to the host sees the guest as the player while it thinks
// wanted both: the first slot is the host's, the second the guest's, wherever they are (by distance both would fly to one player and the other have none)
static CPlayerPed *
HeliOwner(bool second)
{
	CPlayerPed *hostPed = CCoop::RealHostPed(), *first = nil;
	if(hostPed && hostPed->m_pWanted && hostPed->m_pWanted->NumOfHelisRequired() > 0) first = hostPed;
	CoopPlace p;
	for(int i = 0; i < MULTI_MAX; i++){
		if(!CoopMultiPlace(i, p) || !p.sensor || !p.sensor->m_pWanted || p.sensor->m_pWanted->NumOfHelisRequired() <= 0) continue;
		if(first && second) return p.sensor;
		if(!first) first = p.sensor;
	}
	return first;
}

// where a ped is: its car's place when it sits in one
CVector
PedOrCarPos(CPed *ped)
{
	return ped->InVehicle() ? ped->m_pMyVehicle->GetPosition() : ped->GetPosition();
}

// a player the cops would chase (CopAI returns for an ignored one)
static bool
CopsChase(CWanted *wanted)
{
	return wanted->GetWantedLevel() > 0 && !wanted->IsIgnored();
}

static void
AiPush(CPlayerPed *sensor)
{
	PlayerPush(sensor, PS_PED);
	aiPushed = true;
}

static bool
OnCopList(CWanted *wanted, CCopPed *cop)
{
	for(int i = 0; i < (int)ARRAY_SIZE(wanted->m_pCops); i++) if(wanted->m_pCops[i] == cop) return true;
	return false;
}

// The guest who may be this one's player: the one a cop is after, else for the police the nearest wanted one, else the nearest
static CPlayerPed *
AiGuest(CEntity *e)
{
	CCopPed *cop = e->IsPed() && ((CPed*)e)->m_nPedType == PEDTYPE_COP ? (CCopPed*)e : nil;
	bool law = cop || (e->IsVehicle() && ((CVehicle*)e)->bIsLawEnforcer);
	CPlayerPed *best = nil;
	float bestD = 0.0f;
	bool bestWanted = false;
	CoopPlace p;
	for(int i = 0; i < MULTI_MAX; i++){
		if(!CoopMultiPlace(i, p) || !p.sensor) continue;
		CWanted *w = p.sensor->m_pWanted;
		if(cop && w && cop->m_bIsInPursuit && OnCopList(w, cop)) return p.sensor;
		bool wanted = law && w && CopsChase(w);
		float d = (p.sensor->GetPosition() - e->GetPosition()).MagnitudeSqr();
		if(best && (wanted != bestWanted ? bestWanted : d >= bestD)) continue;
		best = p.sensor;
		bestD = d;
		bestWanted = wanted;
	}
	return best;
}

void
CCoop::AiBegin(CEntity *e)
{
	if(PlayerSwapped() || !host.sensor || !isHost || coopState != COOP_LINKED || !haveRemote || !e) return;
	if(!(e->IsPed() || e->IsVehicle())) return;
	CPlayerPed *hostPed = CWorld::Players[CWorld::PlayerInFocus].m_pPed;
	if(!hostPed || e == hostPed || e == host.sensor || IsProxyEntity(e) || CoopMultiIsSensor(e)) return;
	CPlayerPed *sensor = AiGuest(e);
	if(!sensor) return;
	CVector ep = e->GetPosition();
	CVector hp = PedOrCarPos(hostPed);
	float dg = (sensor->GetPosition() - ep).MagnitudeSqr(), dh = (hp - ep).MagnitudeSqr();
	if(copLog && e->IsPed() && ((CPed*)e)->m_nPedType == PEDTYPE_COP){
		static uint32 said;
		if(CoopEvery(said, 500)){
			printf("[COOP] aibegin cop %d: dg %.1f dh %.1f, wanted ptrs %d %d, sensor at %.0f %.0f, cop at %.0f %.0f\n",
				CPools::GetPedPool()->GetIndex((CPed*)e), Sqrt(dg), Sqrt(dh), sensor->m_pWanted != nil, hostPed->m_pWanted != nil,
				sensor->GetPosition().x, sensor->GetPosition().y, ep.x, ep.y);
		}
	}
	// a cop: its chase is one player's (CopAI reads that player's stars and keeps its pursuit on that player's cop list); by distance alone
	// a cop chasing the guest would read the host's 0 stars whenever the host came nearer and drop the chase
	if(e->IsPed() && ((CPed*)e)->m_nPedType == PEDTYPE_COP && sensor->m_pWanted && hostPed->m_pWanted){
		CCopPed *cop = (CCopPed*)e;
		bool onGuest = OnCopList(sensor->m_pWanted, cop), onHost = OnCopList(hostPed->m_pWanted, cop);
		CWanted *gwd = sensor->m_pWanted, *hwd = hostPed->m_pWanted;
		bool gWants = CopsChase(gwd), hWants = CopsChase(hwd);
		if(copLog && dg < 30.0f*30.0f){
			static uint32 said;
			if(CoopEvery(said, 1000)){
				printf("[COOP] cop %d near the guest: pursuit %d (on guest list %d, host list %d), objective %d state %d (attack timer %d ms, disabled %d zone %d stay %d), guest wanted %d ignored %d, host wanted %d ignored %d, %s nearer\n",
					CPools::GetPedPool()->GetIndex(cop), cop->m_bIsInPursuit, onGuest, onHost, cop->m_objective, cop->m_nPedState,
					(int32)(cop->m_attackTimer - CTimer::GetTimeInMilliseconds()), cop->m_bIsDisabledCop, cop->m_bZoneDisabled,
					cop->bKindaStayInSamePlace, gwd->GetWantedLevel(), gwd->m_bIgnoredByCops, hwd->GetWantedLevel(), hwd->m_bIgnoredByCops,
					dg < dh ? "guest" : "host");
			}
		}
		if(cop->m_bIsInPursuit && (onGuest || onHost)){
			if(onGuest) AiPush(sensor);
			return;
		}
		// only the guest is one: the cop's player, as far as the population keeps cops
		if(gWants && !hWants && dg < COOP_COP_GUEST_M*COOP_COP_GUEST_M){
			AiPush(sensor);
			return;
		}
		if(hWants && !gWants) return;
	}
	// a police heli follows the player the stars are on, nearer or not
	if(e->IsVehicle() && ((CVehicle*)e)->IsHeli()){
		CPlayerPed *owner = HeliOwner(e == CHeli::pHelis[HELI_RANDOM1]);
		if(owner){
			if(owner != hostPed) AiPush(owner);
			return;
		}
	}
	// a police car thinks as the player it chases: UpdateCarAI drops a chase as soon as "the player" has no stars, so a car after the guest
	// gave up whenever the host came nearer
	if(e->IsVehicle() && sensor->m_pWanted && hostPed->m_pWanted){
		CVehicle *v = (CVehicle*)e;
		uint8 mission = v->AutoPilot.m_nCarMission;
		bool chasing = IsChaseMission(mission);
		if(v->bIsLawEnforcer){
			CWanted *gwd = sensor->m_pWanted, *hwd = hostPed->m_pWanted;
			bool gWants = CopsChase(gwd), hWants = CopsChase(hwd);
			if(gWants && !hWants && (chasing || dg < COOP_COP_GUEST_M*COOP_COP_GUEST_M)){
				if(chasing && dh < dg && copLog){
					static uint32 said;
					if(CoopEvery(said, 1000)){
						printf("[COOP] cop car %d after the guest with the host nearer: mission %d, %.0f m from the guest, %.0f m from the host\n",
							CPools::GetVehiclePool()->GetIndex(v), mission, Sqrt(dg), Sqrt(dh));
					}
				}
				AiPush(sensor);
				return;
			}
			if(hWants && !gWants) return;
		}
	}
	if(dg < dh) AiPush(sensor);
}

// A police heli is told to come by the host's stars alone (UpdateHelis, the model request) and a heli in the air thinks as the nearer player's:
// a wanted guest beside a clean host would never get one, and one it had would fly for the host.
static bool
GuestNeedsHeli(void)
{
	return HeliOwner(false) && (HeliOwner(false) != CCoop::RealHostPed() || HeliOwner(true) != CCoop::RealHostPed());
}

int
CCoop::HelisRequired(void)
{
	int n = FindPlayerPed()->m_pWanted->NumOfHelisRequired();
	CoopPlace p;	// each player's own: two wanted players apart cannot share one
	for(int i = 0; i < MULTI_MAX; i++) if(CoopMultiPlace(i, p) && p.sensor && p.sensor->m_pWanted) n += p.sensor->m_pWanted->NumOfHelisRequired();
	return Min(n, 2);	// the two random heli slots
}

bool
CCoop::GuestKeepsHelis(void)
{
	return GuestNeedsHeli();
}

bool
CCoop::GuestLawRequired(bool (CWanted::*need)(void))
{
	CoopPlace p;
	for(int i = 0; i < MULTI_MAX; i++) if(CoopMultiPlace(i, p) && p.sensor && p.sensor->m_pWanted && (p.sensor->m_pWanted->*need)()) return true;
	return false;
}

bool
CCoop::LawRequired(bool (CWanted::*need)(void))
{
	return (FindPlayerPed()->m_pWanted->*need)() || GuestLawRequired(need);
}

static uint8 passHostArea;	// PassBegin: this game's area, back at PassEnd

// host: the players are in different places, each with a police chase of its own (within 60 m they share one: the limit, the clock and the
// traffic rules of a solo game)
bool
CCoop::LawApart(void)
{
	if(!passActive) return PlayerGroups() > 1;
	CVector g;	// a pass: its own guest
	CPlayerPed *hostPed = IsHostLinked() ? CCoop::RealHostPed() : nil;
	if(!hostPed || !host.sensor || !GuestWorldPos(&g)) return false;
	return (g - hostPed->GetPosition()).Magnitude2D() >= COOP_TOGETHER_M || remote.area != passHostArea;
}

// every player's place: the host first, then the guests
struct LawPlayer {
	CWanted *wanted;
	CVector at;
	int area;
};

static int
LawPlayers(LawPlayer *all)
{
	CPlayerPed *hostPed = CCoop::IsHostLinked() ? CCoop::RealHostPed() : nil;
	if(!hostPed) return 0;
	int n = 1;
	all[0].wanted = hostPed->m_pWanted;
	all[0].at = PedOrCarPos(hostPed);
	all[0].area = passActive ? passHostArea : CoopArea();
	CoopPlace p;
	for(int i = 0; i < MULTI_MAX; i++){
		if(!CoopMultiPlace(i, p) || !p.sensor) continue;
		all[n].wanted = p.sensor->m_pWanted;
		all[n].at = p.at;
		all[n++].area = p.area;
	}
	return n;
}

static bool
LawTogether(const LawPlayer &a, const LawPlayer &b)
{
	return a.area == b.area && (a.at - b.at).Magnitude2D() < COOP_TOGETHER_M;
}

int
CCoop::PlayerGroups(void)
{
	LawPlayer all[1 + MULTI_MAX];
	int n = LawPlayers(all), groups = 0;
	for(int i = 0; i < n; i++){
		bool first = true;
		for(int j = 0; j < i; j++) if(LawTogether(all[i], all[j])) first = false;
		if(first) groups++;
	}
	return Max(groups, 1);
}

// Story missions start with both players together: a contact's trigger refuses while the other player is over COOP_MISSION_NEAR m away or
// in another area (an interior). The trigger is one that launches a story mission: its LOAD_AND_LAUNCH_MISSION_INTERNAL comes a few commands
// after CAN_PLAYER_START_MISSION (the main.scm triggers within 240 bytes in both games), and the mission it names is one of the game's story
// missions (GameStoryMission); the save points and the phone ask it too and launch none. A side job, odd job, race, stadium event or
// property sale starts with the players apart (the stadium's events refused the host on Ocean Beach, "Both players must be together", with
// the guest 33 m off).
// Vice City's property sales (VCPTBY, SKUMBY, ...) ask it every frame wherever the player is, before HAS_PICKUP_BEEN_COLLECTED on the
// house's sale pickup: no contact, so no together rule (refused, they put "Both players must be together" on both screens every 5 s
// anywhere on the map while the players were apart)
// A trigger that asks before its locate (the stadium's evening events ask at any place, then look for the player at the entrance): the
// asking player stands nowhere near that locate's spot, the trigger would launch nothing this frame, and a refusal said "Both players
// must be together" on both screens every 5 s wherever the players were. *nearest: how far `me` is from the closest locate spot after the
// question (a player variable, then three float numbers) before the launch, *hasAt: there is one. Every locate counts, not only the first
// (a trigger that checks a car or a second marker first would have been judged by that spot).
#define COOP_MISSION_NEAR 30.0f
#define COOP_TRIGGER_NEAR 15.0f
static bool
TriggerLaunchesMission(CRunningScript *s, const CVector2D &me, float *nearest, bool *hasAt, int *mission)
{
	*hasAt = false;
	*nearest = 0.0f;
	*mission = -1;
	uint32 ip = s->m_nIp;
	if(ip >= SIZE_MAIN_SCRIPT - 3) return false;
	uint32 end = Min(ip + 320u, (uint32)SIZE_MAIN_SCRIPT - 16);
	for(uint32 i = ip; i < end; i++){
		const uint8 *b = (const uint8*)&CTheScripts::ScriptSpace[i];
		// HAS_PICKUP_BEEN_COLLECTED (0x0214, or its NOT) with a variable: a sale pickup decides, not a marker
		if(b[0] == 0x14 && (b[1] & 0x7F) == 0x02 && (b[2] == 2 || b[2] == 3)) return false;
		// a locate of the player (LOCATE_PLAYER_ANY_MEANS/ON_FOOT/IN_CAR, stopped or not, 2D 0x00EC-0x00F1 and 3D 0x00FE-0x0103, or their
		// NOT): its opcode just before the variable. Not any command with a variable and three numbers (a teleport, SET_CHAR_COORDINATES)
		uint16 op = i >= 2 ? (uint16)((b[-2] | b[-1] << 8) & 0x7FFF) : 0;
		bool locate = (op >= 0x00EC && op <= 0x00F1) || (op >= 0x00FE && op <= 0x0103);
		if(locate && (b[0] == 2 || b[0] == 3) && b[3] == 6 && b[8] == 6 && b[13] == 6){
			CVector2D at;
			memcpy(&at.x, b + 4, 4);
			memcpy(&at.y, b + 9, 4);
			float d = (me - at).Magnitude();
			if(!*hasAt || d < *nearest) *nearest = d;
			*hasAt = true;
		}
		// the opcode, then its number's type (1 int32, 2 global, 3 local, 4 int8, 5 int16): the mission it launches
		if(b[0] == 0x17 && b[1] == 0x04 && b[2] >= 1 && b[2] <= 5){
			int16 at;
			memcpy(&at, b + 3, 2);
			int32 n = 0;
			if(b[2] == 1) memcpy(&n, b + 3, 4);
			else if(b[2] == 4) n = (int8)b[3];
			else if(b[2] == 5) n = at;
			else if(b[2] == 2 && at >= 0 && (uint32)at + 4 <= SIZE_MAIN_SCRIPT) memcpy(&n, &CTheScripts::ScriptSpace[at], 4);
			else if(b[2] == 3 && at >= 0 && at < NUM_LOCAL_VARS) n = s->m_anLocalVariables[at];
			*mission = n;
			return GameStoryMission(n);
		}
	}
	return false;
}

static uint32 apartSayAt;	// a refused start's message is due (shown by MissionApartFrame, outside the script command)

bool
CCoop::MissionStartTogether(void *script, bool can)
{
	CRunningScript *s = (CRunningScript*)script;
	if(!can || !IsHostLinked() || !s || s->m_bIsMissionScript) return can;
	CVector g;
	CPlayerPed *hostPed = RealHostPed();
	if(!hostPed || !GuestWorldPos(&g)) return can;
	float nearest;
	bool hasAt;
	int mission;
	if(!TriggerLaunchesMission(s, CVector2D(s->m_coop.player == 2 ? g : hostPed->GetPosition()), &nearest, &hasAt, &mission)) return can;
	if(hasAt && nearest > COOP_TRIGGER_NEAR) return can;	// at none of its spots: no start anyway
	float d = (g - hostPed->GetPosition()).Magnitude();
	bool sameArea = remote.area == (passActive ? passHostArea : CoopArea());
	if(d <= COOP_MISSION_NEAR && sameArea && CoopMultiAllNear(hostPed->GetPosition(), passActive ? passHostArea : CoopArea(), COOP_MISSION_NEAR)) return true;
	static uint32 said;
	// always on (the trigger asks every frame while its player stands on the marker)
	if(CoopEvery(said, 5000)){
		printf("[COOP] %.8s at %u: no start of story mission %d for the %s: the players are %.0f m apart%s\n", s->m_abScriptName, s->m_nIp,
			mission, s->m_coop.player == 2 ? "guest" : "host", d, sameArea ? "" : " (different areas)");
		apartSayAt = NowMs() | 1;
	}
	return false;
}

void
MissionApartFrame(void)
{
	if(!apartSayAt) return;
	apartSayAt = 0;
	if(!CCoop::IsHostLinked()) return;
	uint8 was = CCoop::textFor;
	CCoop::textFor = 0;	// both screens: the partner learns why too
	Say("All players must be together to start a story mission.");
	CCoop::textFor = was;
}

// the players, and which of them share the street (and so the police) with the one whose wanted level it is
struct LawSides {
	LawPlayer all[1 + MULTI_MAX];
	bool with[1 + MULTI_MAX];
	int n, owner;
};

// false when they all do: the law is then counted for the world as one
static bool
LawSidesApart(CWanted *w, LawSides &sides)
{
	sides.n = LawPlayers(sides.all);
	sides.owner = 0;
	for(int i = 1; i < sides.n; i++) if(sides.all[i].wanted == w) sides.owner = i;
	bool apart = false;
	for(int i = 0; i < sides.n; i++){
		sides.with[i] = i == sides.owner || LawTogether(sides.all[i], sides.all[sides.owner]);
		if(!sides.with[i]) apart = true;
	}
	return apart;
}

// whether the player nearest `pos` is one of those
static bool
LawOnSide(const LawSides &sides, const CVector &pos)
{
	int best = 0;
	for(int i = 1; i < sides.n; i++)
		if((sides.all[i].at - pos).MagnitudeSqr() < (sides.all[best].at - pos).MagnitudeSqr()) best = i;
	return sides.with[best];
}

int
CCoop::LawCarCount(CWanted *w)
{
	LawSides sides;
	if(!LawSidesApart(w, sides)) return CCarCtrl::NumLawEnforcerCars;
	int n = 0;
	for(int i = CPools::GetVehiclePool()->GetSize() - 1; i >= 0; i--){
		CVehicle *v = CPools::GetVehiclePool()->GetSlot(i);
		if(v && v->bIsLawEnforcer && LawOnSide(sides, v->GetPosition())) n++;
	}
	return n;
}

// Street cops on foot answer to one count (CPopulation::ms_nNumCop, the cops the population made): with the players apart the host's
// chase used the guest's room as well, and a wanted guest far from a wanted host got no cops on foot while the host's were about
int
CCoop::CopCount(CWanted *w)
{
	LawSides sides;
	if(!LawSidesApart(w, sides)) return CPopulation::ms_nNumCop;
	int n = 0;
	for(int i = CPools::GetPedPool()->GetSize() - 1; i >= 0; i--){
		CPed *p = CPools::GetPedPool()->GetSlot(i);
		if(p && p->m_nPedType == PEDTYPE_COP && p->CharCreatedBy == RANDOM_CHAR && !p->IsPlayer()
			&& LawOnSide(sides, p->GetPosition()))
			n++;
	}
	static uint32 said;	// (a log throttle) always on, every 10 s while a wanted player apart asks
	if(CoopEvery(said, 10000)){
		printf("[COOP] street cops for player %d: %d of the world's %d (the players apart)\n", sides.owner + 1, n, (int)CPopulation::ms_nNumCop);
	}
	return n;
}

void
CCoop::LawCarMade(const char *what, CVehicle *v)
{
	if(!passActive && !PlayerSwapped()) return;	// the stand-in is the player in both
	// always on
	printf("[COOP] %s %d (%s) for the guest at %.0f %.0f, %.0f m from it, guest wanted %d\n",
		what, CPools::GetVehiclePool()->GetIndex(v), CModelInfo::GetModelInfo(v->GetModelIndex())->GetModelName(), v->GetPosition().x,
		v->GetPosition().y, (v->GetPosition() - FindPlayerCoors()).Magnitude2D(), FindPlayerPed()->m_pWanted->GetWantedLevel());
}

CVector
CCoop::HeliTarget(void)
{
	bool second = CHeli::pHelis[HELI_RANDOM0] != nil;	// the slot this heli is about to take
	CPlayerPed *owner = HeliOwner(second);
	if(owner && owner != CCoop::RealHostPed()){
		printf("[COOP] police heli made for the guest at %.0f %.0f (its stars)\n", owner->GetPosition().x, owner->GetPosition().y);	// always on
		return owner->GetPosition();
	}
	return FindPlayerCoors();
}

void
CCoop::HeliShot(CEntity *heli)
{
	CPlayerPed *at = FindPlayerPed();
	if(!at || (at != host.sensor && !CoopMultiIsSensor(at))) return;
	static uint32 said;
	if(CoopWithin(NowMs(), said, 2000)) return;
	said = NowMs();
	// always on
	printf("[COOP] heli %d shoots at the guest, %.0f m away\n",
		CPools::GetVehiclePool()->GetIndex((CVehicle*)heli), (at->GetPosition() - heli->GetPosition()).Magnitude());
}

void
CCoop::AiEnd(void)
{
	if(!aiPushed) return;
	aiPushed = false;
	PlayerPop();
}

void
CCoop::UnswapPlayer(void)
{
	PlayerPush(CCoop::RealHostPed(), PS_PED);
}

void
CCoop::ReswapPlayer(void)
{
	PlayerPop();
}

bool CCoop::InGuestPass(void) { return passActive; }

// host: the avatar's own flamethrower (its puppet fires the weapon here) sets host peds alight; a fire's damage is its source's, and the
// avatar's attacks are harmless (IsAvatarHarmless), so they would burn unhurt, and the guest's own flame hit would then find them burning
// already. Such a fire is the stand-in's, as the guest's hits are.
CEntity *
CCoop::FireSource(CEntity *src)
{
	CoopPlace g;
	return isHost && src && IsProxyEntity(src) && CoopMultiGuestOf(src, g) && g.sensor ? g.sensor : src;
}

// ---------------------------------------------------------------- host world around both players
bool passActive;
static CVector passPos;
// Wanted levels are each player's own, with two ways to catch the other's: a crime of one's own while the other is wanted
// (a star gained jumps straight to the other's level), and sitting in one car (one crew: the levels are equal, the latest
// change wins, so a Pay 'n' Spray clears both and a new crime raises both). COOP_WANTED_SEPARATE=1 turns it off.
static void
SetSensorWanted(int level)
{
	PlayerPush(host.sensor, PS_PED);
	host.sensor->SetWantedLevel(level);
	PlayerPop();
}

static void
ShareWanted(void)
{
	int &lastH = host.link.lastH, &lastG = host.link.lastG;
	bool &wasSame = host.link.wasSame;
	if(!FindPlayerPed()->m_pWanted || !host.sensor->m_pWanted) return;
	int h = FindPlayerPed()->m_pWanted->GetWantedLevel(), g = host.sensor->m_pWanted->GetWantedLevel();
	bool same = FindPlayerVehicle() && FindPlayerVehicle() == GuestCar();
	// (out of play: the guest's death or arrest reset is its own; in a shared car it cleared the host's stars too)
	CoopWantedShare w = CoopShareWanted(h, g, lastH, lastG, same, wasSame, GuestOutOfPlay());
	if(w.h != h) FindPlayerPed()->SetWantedLevel(w.h);
	if(w.g != g) SetSensorWanted(w.g);
	if(w.why & COOP_WANTED_JOIN)
		printf("[COOP] wanted: %s joins the other's car and takes its level %d\n", h < w.h ? "host" : "guest", w.h);
	if(w.why & COOP_WANTED_CREW_GUEST) printf("[COOP] wanted: guest %d -> %d with the host (same car)\n", g, h);
	if(w.why & COOP_WANTED_CREW_HOST) printf("[COOP] wanted: host %d -> %d with the guest (same car)\n", h, g);
	if(w.why & COOP_WANTED_ACC_HOST) printf("[COOP] wanted: host's crime at level %d while the guest is at %d: accomplice, %d\n", h, g, g);
	if(w.why & COOP_WANTED_ACC_GUEST)
		printf("[COOP] wanted: guest's crime at level %d while the host is at %d: accomplice, %d\n", g, w.h, w.h);
	h = w.h;
	g = w.g;
	lastH = h;
	lastG = g;
	wasSame = same;
}

static void
SensorWantedOne(int what, int value)
{
	if(!host.sensor || !host.sensor->m_pWanted) return;
	PlayerPush(host.sensor, PS_PED);
	CWanted *w = host.sensor->m_pWanted;
	if(what == SENSOR_WANTED_LEVEL) host.sensor->SetWantedLevel(value);
	else if(what == SENSOR_WANTED_NODROP) host.sensor->SetWantedLevelNoDrop(value);
	else if(what == SENSOR_SWAT_REQUIRED) w->m_bSwatRequired = value != 0;
	else if(what == SENSOR_CRIME_SENSITIVITY){ memcpy(&w->m_fCrimeSensitivity, &value, 4); }
	else if(what == SENSOR_FBI_REQUIRED) w->m_bFbiRequired = value != 0;
	else if(what == SENSOR_ARMY_REQUIRED) w->m_bArmyRequired = value != 0;
	else if(what == SENSOR_IGNORED_BY_COPS){
		w->m_bIgnoredByCops = value != 0;
		if(value) CWorld::StopAllLawEnforcersInTheirTracks();
	}
	else{
		w->m_bIgnoredByEveryone = value != 0;
		if(value) CWorld::StopAllLawEnforcersInTheirTracks();
	}
	PlayerPop();
	printf("[COOP] script wanted command %d (%d) for the guest: level now %d\n", what, value, w->GetWantedLevel());
}

// a story mission's wanted command is every guest's; one from the script of a single guest's visit or job (textFor 2) is that guest's
static void
EachWanted(void (*f)(const void *arg), const void *arg)
{
	if(CCoop::textFor == 2) f(arg);
	else CoopMultiEach(f, arg);
}

void
CCoop::SensorWanted(int what, int value)
{
	int a[2] = { what, value };
	EachWanted([](const void *arg){
		const int *a = (const int*)arg;
		SensorWantedOne(a[0], a[0] == SENSOR_WANTED_LEVEL ? GuestWantedRestore(a[1]) : a[1]);
	}, a);
}

// STORE_WANTED_LEVEL, CLEAR_WANTED_LEVEL for a scene, ALTER_WANTED_LEVEL back to the stored value. The clear and the alter reach the
// stand-in too, so the guest would come back with the host's old stars instead of its own
static int storedHostWanted = -1, storedGuestWanted;
static void
WantedStoredOne(int hostLevel)
{
	if(!host.sensor || !host.sensor->m_pWanted){
		storedHostWanted = -1;
		return;
	}
	storedHostWanted = hostLevel;
	storedGuestWanted = host.sensor->m_pWanted->GetWantedLevel();
	printf("[COOP] script stores the wanted level: host %d, guest %d kept\n", hostLevel, storedGuestWanted);
}

void
CCoop::GuestWantedStored(int hostLevel)
{
	EachWanted([](const void *arg){ WantedStoredOne(*(const int*)arg); }, &hostLevel);
}

int
CCoop::GuestWantedRestore(int value)
{
	if(storedHostWanted < 0 || value != storedHostWanted) return value;
	storedHostWanted = -1;
	printf("[COOP] script restores the stored wanted level %d: the guest gets its own %d back\n", value, storedGuestWanted);
	return storedGuestWanted;
}

void
CCoop::ClearGuestWanted(void)
{
	EachWanted([](const void*){
		if(!host.sensor || !host.sensor->m_pWanted || host.sensor->m_pWanted->GetWantedLevel() == 0) return;
		SetSensorWanted(0);
		printf("[COOP] script cleared the wanted level: the guest's too\n");
	}, nil);
}

// host: side missions (taxi, paramedic, firefighter, vigilante: scripts 11-14 on the side-mission key; off-road and Mayhem, 7-10, on
// entering the car in their zone) have one owner, the player who started them. Every command runs as the owner: for the guest, its
// stand-in is swapped in as "the player" (it sits in the guest's car, so fares, patients and criminals come around the guest and its
// locates and car checks are the guest's), the host keeps its pad (a SET_PLAYER_CONTROL there holds the guest: guestMissionHold rides in
// ctrlLock) and its camera (the off-road intro flyover is replayed to the guest only). The other player's locates do not count, except in
// the shared jobs (taxi, paramedic): a partner driving a taxi (or the same model as the owner's ambulance) who reaches a fare or patient
// the owner did not, while nobody rides in or walks to the owner's car, takes the job over: it becomes the owner and the script's stored
// car is the partner's car. IS_COLLISION_IN_MEMORY answers for the owner's island only (linked every island is loaded, and the taxi script
// asked island by island with the last one tried last: no fare would ever be found elsewhere).
void *CCoop::sideMission;
bool guestMissionHold;

// ---------------------------------------------------------------- who an on-screen text is for
uint8 CCoop::textFor = 1, CCoop::textForTitle = 1;

uint8
CCoop::TextFor(int bigStyle)
{
	if(runningScript && runningScript == host.clothesText) host.clothesText = nil;
	uint8 who = bigStyle == 1 ? textForTitle : textFor;
	return who == 2 ? 2 + CoopMultiCur() : who;	// 2 the first guest, 3 the second...
}

void
CCoop::TextForScript(void *s)
{
	textFor = textForTitle = 1;
	if(!s || !IsHostLinked()) return;
	CRunningScript *sc = (CRunningScript*)s;
	// a joint job (paramedic, fire truck, vigilante, III's off-road jobs): both play it, both see it; the taxi: its driver's (the partner
	// has its own)
	if(sc == sideMission){
		textFor = textForTitle = host.sideNum != COOP_SIDE_TAXI ? 0 : host.sideOwnerGuest ? 2 : 1;
		return;
	}
	// the second taxi job: its owner's
	// taxi, paramedic, firefighter, vigilante, off-road, Mayhem: the owner's
	if(sc == sideMission2){
		textFor = textForTitle = host.side2.ownerGuest ? 2 : 1;
		return;
	}
	if(sc == host.clothesText){
		textFor = textForTitle = host.clothesBy;
		return;
	}
	// a shop's menu: whoever is in it
	if(ShopScript(sc)){
		textFor = textForTitle = sc == host.link.shopVisit ? 2 : 1;
		return;
	}
	// the story mission (or odd job) is everyone's. VC LAUNCH_MISSIONs its world scripts (hj, usj, bus,
	if(sc->m_bIsMissionScript && sc->m_nIp >= SIZE_MAIN_SCRIPT){
		textFor = textForTitle = 0;
		return;
	}
	// rampage, the phone...) in the main space: they count as missions to the engine, and their stunt texts reached both screens
	// a rampage is both players' (either one's death fails it)
	if(strcmp(sc->m_abScriptName, "rampage") == 0){
		textFor = textForTitle = 0;
		return;
	}
	// the tutorials after the host's first death and arrest
	if(strcmp(sc->m_abScriptName, "HEALTH") == 0 || strcmp(sc->m_abScriptName, "WANTED") == 0) return;
	// interior doors (VC's SHIT): only the player walking through sees the interior or exterior name (the guest runs GuestDoorFrame)
	if(DoorScript()) return;
	textFor = sc->m_coop.car ? sc->m_coop.car : sc->m_coop.player;
	textForTitle = 0;	// a mission title is everyone's whoever reached the contact
}

void
CCoop::ScriptPlayer(void *s, int who)
{
	if(s && IsHostLinked()){
		((CRunningScript*)s)->m_coop.player = who + 1;
		((CRunningScript*)s)->m_coop.sceneStart = false;
	}
}
// IS_WANTED_LEVEL_GREATER asked the host's stars alone: apart, a wanted guest would deliver a "lose the cops" car unchallenged (the check sits beside the
// delivery locate, which names the player that passed it), and a wanted host far off would hold a clean guest at the garage. The script's player is the one
// its last check named; none named yet, either player's stars count.
int
CCoop::ScriptWantedLevel(void *script, int hostLevel)
{
	if(!IsHostLinked() || !host.sensor || !host.sensor->m_pWanted) return hostLevel;
	int g = GuestOutOfPlay() ? 0 : host.sensor->m_pWanted->GetWantedLevel();
	CRunningScript *s = (CRunningScript*)script;
	uint8 who = s ? s->m_coop.player : 0;
	int level = who == 2 ? g : who == 1 ? hostLevel : Max(hostLevel, g);
	uint8 key = (uint8)(who << 6 | (level & 7) << 3 | (hostLevel & 7));
	if(level != hostLevel && (host.link.wantedAsk.s != script || host.link.wantedAsk.key != key)){
		host.link.wantedAsk.s = script;
		host.link.wantedAsk.key = key;
		// always on
		printf("[COOP] %.8s: the wanted level check asks %s: %d stars (the host has %d)\n",
			s ? s->m_abScriptName : "-", who == 2 ? "the guest" : "either player", level, hostLevel);
	}
	return level;
}

// The guest's crimes are registered on its stand-in here, and ReportCrimeNow would end in this game's police scanner: the host would hear the
// guest's crimes reported and the guest none. The report goes to the guest's game instead (its scanner reads its own stars).
static bool
CrimeReportOne(CWanted *w, int type, const CVector &pos)
{
	if(!CCoop::IsHostLinked() || !host.sensor || !w || w != host.sensor->m_pWanted) return false;
	if(type <= 0 || type >= (int)ARRAY_SIZE(host.link.crimeReportAt)) return true;
	uint32 &at = host.link.crimeReportAt[type];
	uint32 now = NowMs();
	// the scanner takes one report of a kind at a time (its own wait is longer): the cut ring is not flooded
	if(at && (int32)(now - at) < 5000) return true;
	at = now;
	CVector p = pos;
	CCoop::CutEvent(CUT_CRIME_REPORTED, type, 0, 0, &p);
	printf("[COOP] the guest's crime %d goes to its police scanner, not the host's\n", type);	// always on
	return true;
}

bool
CCoop::GuestCrimeReport(CWanted *w, int type, const CVector &pos)
{
	struct Report {
		CWanted *w;
		int type;
		const CVector &pos;
		bool &taken;
	};
	bool taken = false;
	Report r = { w, type, pos, taken };
	CoopMultiEach([](const void *a){	// the guest whose crime it is
		const Report &r = *(const Report *)a;
		if(CrimeReportOne(r.w, r.type, r.pos)) r.taken = true;
	}, &r);
	return taken;
}

void CCoop::ScriptCar(void *s, int who) { if(s && IsHostLinked()) ((CRunningScript*)s)->m_coop.car = who + 1; }

void
CCoop::NoteGuestCollected(int32 id)
{
	host.guestPickups[host.guestPickupAt++ % ARRAY_SIZE(host.guestPickups)] = id;
	CoopMultiCollected(id);
}

void
CCoop::ClothesPickup(void *s, bool byGuest)
{
	host.clothesScript = IsHostLinked() ? s : nil;
	host.clothesBy = byGuest ? 2 : 1;
	if(host.clothesScript) printf("[COOP] clothes pickup taken by the %s: its outfit only\n", byGuest ? "guest" : "host");	// always on
}
// another mod's own script object (a trainer runs single commands through one): the game's scripts run from the active list
static bool
IsModScript(void *s)
{
	for(CRunningScript *a = CTheScripts::pActiveScripts; a; a = a->GetNext()) if(a == s) return false;
	return s != nil;
}
const char *
CCoop::PickedOutfit(void *s, const char *name, bool forGuest)
{
	char *picked = forGuest ? host.guestPicked : host.hostPicked;
	int by = ClothesFor(s);
	if(by && s != host.clothesScript) return name;	// a mod's pick is no clothes pickup: nothing to go back to
	if(by){
		if((by == 2) == forGuest) strncpy(picked, name, sizeof(host.guestPicked) - 1);
		return name;
	}
	if(!IsHostLinked() || CGeneral::faststricmp(name, "player") || !picked[0] || !CGeneral::faststricmp(picked, "player")) return name;
	// always on
	printf("[COOP] the mission dresses the %s in plain clothes: %s, the outfit it picked up\n", forGuest ? "guest" : "host", picked);
	return picked;
}
int
CCoop::ClothesFor(void *s)
{
	if(!s || !IsHostLinked()) return 0;
	if(s == host.clothesScript) return host.clothesBy;
	return IsModScript(s) ? 1 : 0;	// the host's own change by a mod, no mission's
}
// the pickups script is a mission script: its next text ("Clean Clothes!!") still goes to the taker alone
void
CCoop::ClothesDone(void *s)
{
	if(s == host.clothesScript){
		host.clothesScript = nil;
		host.clothesText = s;
	}
}
void
CCoop::HostOwnFade(void)
{
	if(coopAudit && !host.ownFade) printf("[COOP] fade on the host's screen only\n");
	host.ownFade = true;
}

bool
CCoop::GuestCollected(int32 id)
{
	// one collection: the pickup respawns under the same id, the host's later take would count as the guest's
	for(int i = 0; i < (int)ARRAY_SIZE(host.guestPickups); i++) if(host.guestPickups[i] == (uint32)id){
		host.guestPickups[i] = 0;
		return true;
	}
	return false;
}

// host: a garage-style line for the guest alone (the bomb it armed in its car: the host's copy carries the bomb, the host's own message
// stays here)
void
CCoop::TextToGuest(const char *key, uint16 time)
{
	strncpy(host.garageMsg.key, key, sizeof(host.garageMsg.key) - 1);
	host.garageMsg.n1 = host.garageMsg.n2 = -1;
	host.garageMsg.start = CTimer::GetTimeInMilliseconds();
	host.garageMsg.time = time;
}

bool
CCoop::GarageMessage(const char *key, int16 n1, uint16 time, int16 n2)
{
	if(!host.garageForGuest) return false;
	strncpy(host.garageMsg.key, key, sizeof(host.garageMsg.key) - 1);
	host.garageMsg.n1 = n1;
	host.garageMsg.n2 = n2;
	host.garageMsg.start = CTimer::GetTimeInMilliseconds();
	host.garageMsg.time = time;
	return true;
}

// host: the stand-in's police-ignore and crime sensitivity a mission's SET_POLICE_IGNORE_PLAYER / SET_EVERYONE_IGNORE_PLAYER / SET_WANTED_MULTIPLIER
// gave it (SensorWanted): the mission cleanup resets the host's player only, so after a failed mission the police would ignore the guest for good
void
SensorScriptFlagsReset(void)
{
	// (a guest-owned job's cleanup runs with the stand-in as the player: done already)
	if(!host.sensor || !host.sensor->m_pWanted || CWorld::Players[0].m_pPed == host.sensor) return;
	CWanted *w = host.sensor->m_pWanted;
	// always on
	if(w->m_bIgnoredByCops || w->m_bIgnoredByEveryone || w->m_fCrimeSensitivity != 1.0f)
		printf("[COOP] mission cleanup: the guest's stand-in ignored by cops %d, everyone %d, crime sensitivity %.2f: back to normal\n",
			(int)w->m_bIgnoredByCops, (int)w->m_bIgnoredByEveryone, w->m_fCrimeSensitivity);
	w->m_bIgnoredByCops = w->m_bIgnoredByEveryone = false;
	w->m_fCrimeSensitivity = 1.0f;
}

// host, link lost: a mission ped following the guest's stand-in (parked out of the world now) follows the host (else it walks off toward the map's middle)
static void
ReleaseStandinFollowers(void)
{
	CPlayerPed *hp = FindPlayerPed();
	if(!host.sensor || !hp) return;
	CPedPool *pool = CPools::GetPedPool();
	for(int i = 0; i < pool->GetSize(); i++){
		CPed *p = pool->GetSlot(i);
		if(!p || p->m_leader != host.sensor) continue;
		p->SetLeader(hp);
		p->m_objectiveTimer = 0;
		printf("[COOP] link lost: ped %d (model %d) follows the host now, not the guest's stand-in\n", i, p->GetModelIndex());	// always on
	}
}

// host, the link dropped: the guest's taxi job and stars go with it (Side2Frame and UpdateSensor run only while linked:
void
StandinLinkLost(void)
{	// the second TAXI script ran on in the first job's variables, the next guest inherited the stars)
	CCoop::DropSide2();
	// the guest's job is the host's now: not in that car, the job's own script ends it (a relink would swap the stand-in back in as its
	// player)
	if(CCoop::sideMission && host.sideOwnerGuest){
		host.sideOwnerGuest = false;
		guestMissionHold = false;
		printf("[COOP] link lost: the guest's side mission %d is the host's now\n", host.sideNum);
	}
	if(host.sensor && host.sensor->m_pWanted && host.sensor->m_pWanted->GetWantedLevel()){
		host.sensor->m_pWanted->Reset();
		printf("[COOP] link lost: the guest's wanted level cleared\n");
	}
	// the shared paramedic's carriers and the guest's ambulance (a relinked guest would take over the old one's patients with a dead car)
	if(CCoop::sideMission) GameSideReset();
	ReleaseStandinFollowers();
	SensorScriptFlagsReset();
}

CPlayerPed *
CCoop::GuestStandIn(void)
{
	return isHost ? host.sensor : nil;
}

bool
CCoop::OtherPlayerAt(CVector *pos)
{
	if(isHost ? !host.sensor : !guest.guestActive) return false;
	*pos = isHost ? host.sensor->GetPosition() : CVector(remote.x, remote.y, remote.z);
	return true;
}

// host: a ped the script makes follow "the player" (a companion) follows whichever player it is with: the
// stand-in (it sits in the guest's car, with its position) when the ped rides with the guest or the guest is nearer than the host.
// A follower boards its leader's car; with the host as leader it would leave the guest's car to walk to the host.
// host: a script's order aimed at "the player" (a hitman's kill, a witness fleeing, a ped walking up, looking, turning) goes to whichever
// player is nearer the ped: the guest's avatar (or, without one, its stand-in) stands where the guest is, and what hits it reaches the guest
CPed *
CCoop::NearerPlayer(CEntity *from, CPed *player)
{
	if(!IsHostLinked() || !from || !player) return player;
	// a side mission's player is its owner already (SideBegin): the host's taxi fare would walk to the nearer guest and the job end
	if(SideOwned()) return player;
	CVector p = PedOrCarPos(player), g;
	CoopPlace closest, one;
	bool any = false;
	for(int i = 0; i < MULTI_MAX; i++){
		if(!CoopMultiPlace(i, one) || !one.sensor || one.dead) continue;
		if(any && (one.at - from->GetPosition()).MagnitudeSqr() >= (g - from->GetPosition()).MagnitudeSqr()) continue;
		closest = one;
		g = one.at;
		any = true;
	}
	if(!any) return player;
	// (the gates above: usable)
	if(!CoopGuestNearer(true, (from->GetPosition() - g).MagnitudeSqr(), (from->GetPosition() - p).MagnitudeSqr())) return player;
	static uint32 lastSaid;
	if(CoopEvery(lastSaid, 1000)){
		CPed *fp = from->IsPed() ? (CPed*)from : nil;
		printf("[COOP] script: ped %d (model %d) takes the guest for the player (%.0f m vs %.0f m); its objective %d prev %d state %d in car %d target %s\n",
			fp ? CPools::GetPedPool()->GetIndex(fp) : -1, from->GetModelIndex(), (from->GetPosition() - g).Magnitude(),
			(from->GetPosition() - p).Magnitude(), fp ? fp->m_objective : -1, fp ? fp->m_prevObjective : -1, fp ? fp->m_nPedState : -1,
			fp ? (int)fp->bInVehicle : -1,
			!fp || !fp->m_pedInObjective ? "none" : fp->m_pedInObjective == closest.proxy ? "avatar"
				: fp->m_pedInObjective == closest.sensor ? "stand-in" : fp->m_pedInObjective->IsPlayer() ? "host" : "other");
	}
	// the avatar: visible and solid, a ped can shoot it (the hidden stand-in is only aimed at), and its hits reach the guest
	return closest.proxy && PedAlive(closest.proxy) && !closest.proxy->DyingOrDead() ? closest.proxy : (CPed*)closest.sensor;
}

// The engine skips peds, cars and boats on an island other than the one whose collision is loaded (ProcessControl returns at once), moves
// or deletes peds and cars standing there (ManagePopulation) and a script waits for that island (IS_COLLISION_IN_MEMORY). Linked, every
// island's collision stays loaded; asked of the host's island alone, a mission's peds on the other island would never move or shoot,
// their bodies stay solid, and the script reload an island every frame (the timer stalling)
// The script's IS_COLLISION_IN_MEMORY asks "is the player on that island": each safehouse script shows its icon only then (vanilla: one
// island's at a time, never one not opened yet), and a mission script waits on it after LOAD_COLLISION_WITH_SCREEN. Linked, the guest's island counts
// too; answered for every island (as LevelInMemory), every safehouse icon would show from the start
bool
CCoop::ScriptIslandHere(int level)
{
	if(level == CCollision::ms_collisionInMemory) return true;
	CoopPlace p;
	for(int i = 0; i < MULTI_MAX; i++) if(CoopMultiPlace(i, p) && CTheZones::GetLevelFromPosition(&p.at) == level) return true;
	return false;
}

bool
CCoop::LevelInMemory(int level)
{
	return level == CCollision::ms_collisionInMemory
		|| (IsLinked() && FrontEndMenuManager.m_PrefsIslandLoading != CMenuManager::ISLAND_LOADING_LOW);
}

uint32
CCoop::ThreatFlag(CPed *p)
{
	return isHost && p && (p == proxy || p == host.sensor || CoopMultiIsProxy(p) || CoopMultiIsSensor(p))
		? (uint32)COOP_PED_FLAG_PLAYER1 : CPedType::GetFlag(p->m_nPedType);
}

CWanted *
CCoop::WantedOf(CPed *p)
{
	if(p && p->IsPlayer()) return ((CPlayerPed*)p)->m_pWanted;
	CoopPlace g;
	return isHost && CoopMultiGuestOf(p, g) && g.sensor ? g.sensor->m_pWanted : nil;
}

CPed *
CCoop::AttackTarget(CPed *p)
{
	CoopPlace g;
	if(!isHost || !p || !p->IsPlayer() || !CoopMultiGuestOf(p, g) || !g.proxy || !PedAlive(g.proxy) || g.proxy->DyingOrDead()) return p;
	return g.proxy;
}

// A follower copies its leader's fight: leader in PED_ATTACK, its look target the enemy. The guest's stand-in never attacks (the guest's
// blows arrive as hits), so the guest's followers would stand by while it fought. The host remembers the ped the guest last hit or was hit by.
CEntity *
CCoop::LeaderTarget(CPed *leader)
{
	if(leader && leader != host.sensor && CoopMultiIsSensor(leader)){	// another guest's follower: the one that guest fights
		struct Ask {
			CPed *leader;
			CEntity **t;
		};
		CEntity *t = nil;
		Ask ask = { leader, &t };
		CoopMultiEach([](const void *a){
			const Ask &ask = *(const Ask*)a;
			if(ask.leader == host.sensor) *ask.t = LeaderTarget(ask.leader);
		}, &ask);
		return t;
	}
	if(!isHost || coopState != COOP_LINKED || !leader || leader != host.sensor || !host.link.fightAt
		|| (int32)(NowMs() - host.link.fightAt) > 4000)
		return nil;
	CPed *t = CPools::GetPed(host.link.fightPed);
	if(!t || t->DyingOrDead() || t == proxy || t->m_leader == leader) return nil;
	static uint32 said;
	// always on
	if(CoopEvery(said, 2000)){
		printf("[COOP] group: the guest fights ped %d: its followers go for it\n", host.link.fightPed);
	}
	return t;
}

CPed *
CCoop::ArrestTarget(CPed *p)
{
	if(!isHost || !p || p != proxy || !host.sensor) return p;
	return host.sensor;
}

bool
CCoop::GuestTouching(CEntity *e)
{
	if(!IsHostLinked() || !e) return false;
	CVehicle *gv = GuestCar();
	if(gv && gv->GetHasCollidedWith(e)) return true;
	return proxy && !proxy->bInVehicle && proxy->GetHasCollidedWith(e);
}

bool
CCoop::GuestShooting(void)
{
	return IsHostLinked() && remote.firing;
}

CVehicle *
CCoop::GuestCarFor(CPed *p)
{
	return GuestPedFor(p) ? GuestCar() : nil;
}

CPed *
CCoop::GuestPedFor(CPed *p)
{
	return p && p == RealHostPed() && IsHostLinked() && host.sensor ? (CPed*)host.sensor : nil;
}

// both players in one car: who drives it (1 the host, 2 the guest, 0: not in one car). A follower's leader is the driver: it boards its leader's
// car only while that leader drives, so followers who would take the guest riding as passenger for their leader at equal distance never get in
static int
SharedCarDriver(void)
{
	CPed *hp = CCoop::RealHostPed();
	CVehicle *gv = GuestCar();
	if(!hp || !gv || !hp->bInVehicle || hp->m_pMyVehicle != gv) return 0;
	return gv->pDriver == hp ? 1 : host.guestCurSeat == 0 ? 2 : 0;
}

// which player a leader is: 1 the host, 2 and up the guests, 0 none of them
static int
LeaderNum(CPed *l)
{
	CoopPlace at;
	if(l && l == CCoop::RealHostPed()) return 1;
	for(int i = 0; l && i < MULTI_MAX; i++)
		if(CoopMultiPlace(i, at) && at.sensor == l) return i + 2;
	return 0;
}

// Four players: the leader of a follower on foot is the nearest player, where one who drives a car with room counts COOP_LEAD_DRIVER_M nearer:
// a follower boards only its leader's car, and with three guests round the car one on foot is nearly always the nearest. A passenger never
// leads, the driver of its car does. now: its leader today, left only for a clear 5 m (nil: chosen afresh)
#define COOP_LEAD_DRIVER_M 10.0f
static CPed *
LeaderOfMany(CPed *p, CPed *now)
{
	CPed *best = nil;
	float bestD = 0.0f;
	for(int i = -1; i < MULTI_MAX; i++){
		CPed *a = nil, *body = nil;	// the player, and the avatar that may sit in its place
		CoopPlace at;
		if(i < 0) a = CCoop::RealHostPed();
		else if(CoopMultiPlace(i, at) && !at.dead && !at.outOfPlay){
			a = at.sensor;
			body = at.proxy;
		}
		if(!a || a->DyingOrDead()) continue;
		float d = ((i < 0 ? PedOrCarPos(a) : at.at) - p->GetPosition()).Magnitude();
		CVehicle *v = a->bInVehicle ? a->m_pMyVehicle : nil;
		if(v){
			if(p->bInVehicle && p->m_pMyVehicle == v) d = 0.0f;
			if(v->pDriver == a || (body && v->pDriver == body)){
				if(v->m_nNumPassengers < v->m_nNumMaxPassengers) d -= COOP_LEAD_DRIVER_M;
			}else if(v->pDriver && (v->pDriver->IsPlayer() || CoopMultiIsProxy(v->pDriver) || CoopMultiIsSensor(v->pDriver))) continue;
		}
		if(a == now) d -= 5.0f;
		if(!best || d < bestD){
			best = a;
			bestD = d;
		}
	}
	return best;
}

CPed*
CCoop::GroupLeader(CPed *follower, CPed *player)
{
	CVector g;
	if(CoopMultiMany() && IsHostLinked() && follower && player){
		CPed *l = LeaderOfMany(follower, follower->m_leader);
		if(!l) return player;
		if(l != follower->m_leader) printf("[COOP] group: ped %d (model %d) follows player %d\n", CPools::GetPedPool()->GetIndex(follower), follower->GetModelIndex(),
			LeaderNum(l));
		return l;
	}
	if(!IsHostLinked() || !follower || !player || !GuestWorldPos(&g)) return player;
	if(int d = SharedCarDriver()){
		static int32 saidPed2 = -1;
		static uint32 saidAt2;
		if(CPools::GetPedPool()->GetIndex(follower) != saidPed2 || (int32)(NowMs() - saidAt2) > 10000){
			saidPed2 = CPools::GetPedPool()->GetIndex(follower);
			saidAt2 = NowMs();
			printf("[COOP] group: ped %d (model %d) follows the %s: it drives the car both players sit in\n",
				saidPed2, follower->GetModelIndex(), d == 2 ? "guest's stand-in" : "host");
		}
		return d == 2 ? (CPed*)GuestStandIn() : player;
	}
	CVehicle *gv = GuestCar();
	bool withGuest = gv && follower->bInVehicle && follower->m_pMyVehicle == gv;
	if(!withGuest)
		withGuest = (follower->GetPosition() - g).MagnitudeSqr() < (follower->GetPosition() - player->GetPosition()).MagnitudeSqr();
	{	// once per ped and choice (a script that names the leader every frame printed this 890 times in one session's log)
		static int32 saidPed = -1;
		static bool saidGuest;
		static uint32 saidAt;
		int32 idx = CPools::GetPedPool()->GetIndex(follower);
		if(idx != saidPed || withGuest != saidGuest || (int32)(NowMs() - saidAt) > 10000){
			saidPed = idx;
			saidGuest = withGuest;
			saidAt = NowMs();
			printf("[COOP] group: ped %d (model %d) follows the %s\n",
				idx, follower->GetModelIndex(), withGuest ? "guest's stand-in" : "host");
		}
	}
	return withGuest ? GuestStandIn() : player;
}

// a follower waits beside its leader's car for as long as another player drives it
static bool
DrivenBy(CVehicle *v, CPed *leader)
{
	CoopPlace at;
	return v && v->pDriver && (v->pDriver == leader || (CoopMultiGuestOf(v->pDriver, at) && at.sensor == leader));
}

// host: a follower in a player's group keeps following whichever player is nearer: SET_PLAYER_AS_LEADER picks
// one once (GroupLeader) and she would walk after the host for the rest of the mission while the guest stands beside her. Re-picked every
// half second while she is on foot and not boarding a car, and only for a clear 5 m: a pair walking together does not flip her; at once when her
// leader is past the 30 m at which UpdateFromLeader lets go of it
void
CCoop::FollowNearerPlayer(CPed *p)
{
	CVector g;
	CPed *hp = RealHostPed();
	CPed *si = GuestStandIn();
	if(CoopMultiMany()){
		if(!IsHostLinked() || !LeaderNum(p->m_leader) || p->bInVehicle
			|| (p->m_objective == OBJECTIVE_ENTER_CAR_AS_PASSENGER && DrivenBy(p->m_carInObjective, p->m_leader))
			|| p->m_objective == OBJECTIVE_ENTER_CAR_AS_DRIVER || !p->IsPedInControl() || SideOwned())
			return;
		if((PedOrCarPos(p->m_leader) - p->GetPosition()).MagnitudeSqr() <= COOP_LEADER_FAR_M*COOP_LEADER_FAR_M
			&& (frames + CPools::GetPedPool()->GetJustIndex_NoFreeAssert(p)) % 30)
			return;
		CPed *l = LeaderOfMany(p, p->m_leader);
		if(!l || l == p->m_leader) return;
		printf("[COOP] group: ped %d (model %d) now follows player %d, not %d\n", CPools::GetPedPool()->GetIndex(p), p->GetModelIndex(),
			LeaderNum(l), LeaderNum(p->m_leader));
		p->SetLeader(l);
		p->m_objectiveTimer = 0;
		return;
	}
	if(!p->m_leader || !hp || !si || (p->m_leader != hp && p->m_leader != si)) return;
	if(!IsHostLinked() || !GuestWorldPos(&g) || remote.guestDead || SideOwned()) return;
	CPed *ld = p->m_leader;
	bool leaderGoing = (PedOrCarPos(ld) - p->GetPosition()).MagnitudeSqr() > COOP_LEADER_FAR_M*COOP_LEADER_FAR_M;
	// a leader past 30 m is dropped by this frame's UpdateFromLeader (vanilla): the nearer player is asked now, not at the half-second turn
	// (the host driving off would leave her with no leader beside the guest)
	if(!leaderGoing && (frames + CPools::GetPedPool()->GetJustIndex_NoFreeAssert(p)) % 30) return;
	if(p->bInVehicle || p->m_objective == OBJECTIVE_ENTER_CAR_AS_PASSENGER || p->m_objective == OBJECTIVE_ENTER_CAR_AS_DRIVER
		|| !p->IsPedInControl()){
		// always on
		if(leaderGoing)
			printf("[COOP] group: ped %d's leader is past 30 m and it cannot change leader: in a car %d, objective %d, state %d\n",
				CPools::GetPedPool()->GetIndex(p), (int)p->bInVehicle, (int)p->m_objective, (int)p->m_nPedState);
		return;
	}
	CVector h = PedOrCarPos(hp);
	float dh = (p->GetPosition() - h).Magnitude(), dg = (p->GetPosition() - g).Magnitude();
	// a clear 5 m; one car for both players: its driver leads
	CPed *want = CoopFollowLeader(p->m_leader == hp ? 1 : 2, dh, dg, SharedCarDriver()) == 2 ? si : hp;
	if(want == p->m_leader){
		// always on
		if(leaderGoing)
			printf("[COOP] group: ped %d's leader is past 30 m and stays: host %.0f m, guest %.0f m, leader at %.0f %.0f, it at %.0f %.0f, host at %.0f %.0f\n",
				CPools::GetPedPool()->GetIndex(p), dh, dg, ld->GetPosition().x, ld->GetPosition().y, p->GetPosition().x, p->GetPosition().y,
				h.x, h.y);
		return;
	}
	printf("[COOP] group: ped %d (model %d) now follows the %s (host %.0f m, guest %.0f m)\n",
		CPools::GetPedPool()->GetIndex(p), p->GetModelIndex(), want == si ? "guest's stand-in" : "host", dh, dg);
	p->SetLeader(want);
	p->m_objectiveTimer = 0;	// UpdateFromLeader re-aims her this frame
}

// host: the guest's position, valid while linked
bool
GuestWorldPos(CVector *out)
{
	if(!isHost || coopState != COOP_LINKED || !haveRemote) return false;
	*out = CVector(remote.x, remote.y, remote.z);
	return true;
}

// host: the guest's camera as a world matrix (right, forward, up, position)
static bool
GuestCamMatrix(CMatrix &m)
{
	CVector g;
	if(!GuestWorldPos(&g)) return false;
	CVector f(remote.cam[3], remote.cam[4], remote.cam[5]);
	CVector r = CrossProduct(f, CVector(0.0f, 0.0f, 1.0f));
	if(f.MagnitudeSqr() < 0.5f || r.MagnitudeSqr() < 0.0001f) return false;
	r.Normalise();
	m.SetUnity();
	m.GetRight() = r;
	m.GetForward() = f;
	m.GetUp() = CrossProduct(r, f);
	m.GetPosition() = WireVec(remote.cam);
	return true;
}

bool
CoopGuestPlace(CoopPlace &p)
{
	if(!GuestWorldPos(&p.at)) return false;
	CVehicle *car = GuestCar();
	p.sensor = host.sensor;
	p.proxy = proxy;
	p.area = remote.area;
	p.dead = remote.guestDead;
	p.outOfPlay = GuestOutOfPlay();
	p.carSpeed = car ? car->m_vecMoveSpeed.Magnitude2D() : -1.0f;
	p.hasCam = GuestCamMatrix(p.cam);
	return true;
}

// host: would the guest see this? (removal keeps cars the guest looks at, as it does for the host's own view)
// host: the garage nearest the guest serves the guest: the stand-in is the player (car, wanted level), its money is the guest's,
// and the control lock it sets is the guest's. The host's own camera, controls and money stay as they were.

#define COOP_SCRIPTMOVE_WITH_M 20.0f	// ScriptMovesHost: a guest this near the host, both on foot, goes along with a script's move of it
#define COOP_SCRIPTMOVE_MIN_M 10.0f	// a move this long or more (a nearer one sets the host down about where it stands)
#define COOP_SCRIPTMOVE_DOOR_M 60.0f	// a guest that went to a door marker without the host goes through it, this far at most
#define COOP_SCRIPTMOVE_DOOR_FRAMES 120	// and this soon after the marker's check (the script fades out first)
#define COOP_SCRIPTMOVE_UP_M 4.0f	// or this far up or down (a stair door: Guardian Angels' car park roof is 7 m up, 8 m off)
// ScriptMovesHost: where and when the last move that took the guest along sent it
static CVector sentTo;
static uint32 sentAt;

// host: a script moves the player (SET_PLAYER_COORDINATES, WARP_PLAYER_FROM_CAR_TO_COORD). A mission that ends with the car delivered into a
// garage moves its player out of it, and the one who delivered it may be the guest: the guest could be shut in the garage with the car
// while the script takes the host, across town, to the door. A guest inside a garage that is not open goes too, beside it
void
CCoop::ScriptMovesHost(const CVector &pos, const CRunningScript *s)
{
	// door: the guest that alone passed the script's check just now
	struct Move {
		const CVector &pos;
		int door;
	} m = { pos, -1 };
	if(s && s->m_coop.guestOnlyIp && frames - s->m_coop.guestOnlyFrame < COOP_SCRIPTMOVE_DOOR_FRAMES) m.door = s->m_coop.guestNo;
	CoopMultiEach([](const void *a){
		const Move &m = *(const Move*)a;
		ScriptMovesHostFor(m.pos, CoopMultiCur() == m.door);
	}, &m);
}

// the guests stand round the host, not in one spot: the second player where the only guest always went, the third on the host's other side,
// the fourth behind; one whose own side has a wall goes where the second player does
CVector
GuestSpot(const CVector &at)
{
	CVector first = at + CVector(1.5f, 0.0f, 0.0f);
	int num = CoopGuestNum();
	if(num <= 2) return first;
	if(num > 4){	// rings round the host, 6 more places in each: the nearest are the first four's
		int ring = 2, k = num - 5;
		for(; k >= 6*ring; ring++) k -= 6*ring;
		float a = 2.0f*PI*(float)k/(float)(6*ring), r = 1.5f*(float)ring;
		CVector there = at + CVector(r*cosf(a), r*sinf(a), 0.0f), high(0.0f, 0.0f, 0.8f);
		bool ground = false;
		float z = CWorld::FindGroundZFor3DCoord(there.x, there.y, there.z + 1.0f, &ground);
		// not behind a wall, not over an edge
		if(ground && Abs(z + 1.0f - at.z) < 1.0f
			&& CWorld::GetIsLineOfSightClear(at + high, there + high, true, false, false, true, false, false, false)) return there;
		return at + CVector(0.8f*cosf(a), 0.8f*sinf(a), 0.0f);
	}
	CVector to = at + (num == 3 ? CVector(-1.5f, 0.0f, 0.0f) : CVector(0.0f, -1.5f, 0.0f));
	CVector up(0.0f, 0.0f, 0.8f);
	if(CWorld::GetIsLineOfSightClear(at + up, to + up, true, false, false, true, false, false, false)) return to;
	return CVector(first.x, first.y + (num == 3 ? 0.8f : -0.8f), first.z);
}

void
CCoop::ScriptMovesHostFor(const CVector &pos, bool atDoor)
{
	if(isHost && coopState == COOP_LINKED) GameScriptMovesHost(pos);
	CVector g;
	if(!isHost || !host.sensor || !GuestWorldPos(&g)) return;
	for(int i = 0; i < (int)CGarages::NumGarages; i++){
		CGarage &gr = CGarages::aGarages[i];
		if(!gr.IsUsed() || gr.m_eGarageState == GS_OPENED || gr.m_eGarageState == GS_OPENEDCONTAINSCAR) continue;
		float b[6];
		GameGarageBox(gr, b);
		if(g.x < Min(b[0], b[1]) || g.x > Max(b[0], b[1]) || g.y < Min(b[2], b[3]) || g.y > Max(b[2], b[3]) || g.z < b[4] - 1.0f
			|| g.z > b[5] + 1.0f)
			continue;
		CVector to = GuestSpot(pos);
		printf("[COOP] script moves the host to %.0f %.0f %.0f; the guest, shut in garage %d (state %d), goes along\n",
			pos.x, pos.y, pos.z, i, gr.m_eGarageState);
		cutOnlyFor = CoopMultiCur() + 1;
		CutEvent(CUT_PLAYER_COORDINATES, 0, 0, 0, &to);
		cutOnlyFor = 0;
		return;
	}
	// a door marker's move (VC's Treacherous Swine: the hotel's door to its roof, 32 m off): a guest on foot beside a host on foot goes
	// along. GuestFollowHost takes only a jump over 60 m, and brings a guest only from 40 m off: the roof was in neither
	CPlayerPed *me = FindPlayerPed();
	if(!me) return;
	// a second move right after one that took the guest along: the guest's reported spot is still the old one, it is on its way
#ifdef COOP_SCRIPTMOVE_CHAIN_MS
	if(CoopWithin(NowMs(), sentAt, COOP_SCRIPTMOVE_CHAIN_MS)) g = sentTo;
#endif
#ifdef COOP_SCRIPTMOVE_SCENE_M
	// a mission takes its player to another part of the map (102 flies it from Las Venturas to Los Santos): the guest comes wherever it is
	if(CTheScripts::IsPlayerOnAMission() && (pos - FindPlayerCoors()).Magnitude() > COOP_SCRIPTMOVE_SCENE_M
		&& (g - pos).Magnitude() > COOP_SCRIPTMOVE_SCENE_M){
		CVector to = GuestSpot(pos);
		printf("[COOP] mission moves the host %.0f m to %.0f %.0f %.0f: the guest, %.0f m away, comes too\n",
			(pos - FindPlayerCoors()).Magnitude(), pos.x, pos.y, pos.z, (g - FindPlayerCoors()).Magnitude());
		cutOnlyFor = CoopMultiCur() + 1;
		CutEvent(CUT_PLAYER_COORDINATES, 1, 0, 0, &to);	// 1: stood on the ground there, the host's height may be a jump's
		cutOnlyFor = 0;
		sentTo = to;
		sentAt = NowMs();
		return;
	}
#endif
	if(host.sensor->InVehicle()) return;
	CVector from = me->GetPosition();
	float own = (pos - g).Magnitude();	// its own way through the door
	// the host is on the other side already: the guest at the marker would keep the script at its door for good
	atDoor = atDoor && own < COOP_SCRIPTMOVE_DOOR_M && (own >= COOP_SCRIPTMOVE_MIN_M || Abs(pos.z - g.z) >= COOP_SCRIPTMOVE_UP_M);
	if(!atDoor && (me->InVehicle() || (g - from).Magnitude() > COOP_SCRIPTMOVE_WITH_M
		|| ((pos - from).Magnitude() < COOP_SCRIPTMOVE_MIN_M && Abs(pos.z - from.z) < COOP_SCRIPTMOVE_UP_M)))
		return;
	CVector to = GuestSpot(pos);
	printf("[COOP] script moves the host %.0f m to %.0f %.0f %.0f; the guest %.0f m beside it on foot goes along\n",
		(pos - from).Magnitude(), pos.x, pos.y, pos.z, (g - from).Magnitude());
	cutOnlyFor = CoopMultiCur() + 1;
	CutEvent(CUT_PLAYER_COORDINATES, 0, 0, 0, &to);
	cutOnlyFor = 0;
	sentTo = to;
	sentAt = NowMs();
}

// host: WARP_PLAYER_FROM_CAR_TO_COORD while the host is on foot and the guest sits in a car: the player the script means is the guest. A script
// may loop IS_PLAYER_IN_ANY_CAR / the warp until the player is out; with the guest riding in with its controls held, only the host
// would be warped (on foot already) and the mission would stand still for good
void
CCoop::ScriptWarpsFromCar(const CVector &pos)
{
	if(!isHost || !host.sensor || !host.sensor->InVehicle() || !FindPlayerPed() || FindPlayerPed()->InVehicle()) return;
	uint32 now = NowMs();
	// the stand-in leaves the car with the guest's next state
	if(host.link.warpOutSent && (int32)(now - host.link.warpOutSent) < 1000) return;
	host.link.warpOutSent = now;
	CVector to = GuestSpot(pos);
	printf("[COOP] script warps the player out of its car to %.0f %.0f %.0f: the guest is the one in a car, it gets out there\n",
		pos.x, pos.y, pos.z);
	cutOnlyFor = CoopMultiCur() + 1;
	CutEvent(CUT_PLAYER_COORDINATES, 0, 0, 0, &to);
	cutOnlyFor = 0;
}

static int garageRun;	// the garage between GarageBegin and GarageEnd
bool
CCoop::GarageBegin(int garage, float x, float y)
{
	CoopMultiGarageIn(garage, CVector2D(x, y));
	garageRun = garage;
	CVector g;
	if(!host.sensor || !FindPlayerPed() || !GuestWorldPos(&g) || garage < 0 || garage >= NUM_GARAGES){
		CoopMultiGarageOut(garage, false);
		return false;
	}
	bool guestLocked = (host.guestPadMask & PLAYERCONTROL_GARAGE) != 0,
		hostLocked = (CPad::GetPad(0)->DisablePlayerControls & PLAYERCONTROL_GARAGE) != 0;
	// nobody's controls are held by a garage: whose is this one. Both in one car: the driver's (by distance the two would flip frame by frame,
	// the host's pad take the unlock and the guest stay locked after its respray)
	if(!(host.garageCustomer[garage] == 1 && guestLocked) && !(host.garageCustomer[garage] == 0 && hostLocked)){
		CVehicle *hv = FindPlayerVehicle();
		CVector2D c(x, y);
		bool guest;
		CVehicle *target = CGarages::aGarages[garage].m_pTarget, *gv = host.sensor->InVehicle() ? host.sensor->m_pMyVehicle : nil;
		if(hv && IsGuestCar(hv)) guest = host.guestCurSeat == 0;
		// the one bringing the garage's car: the garage opens only for it, and a host standing by the door as near as the guest's car at the
		// gate would stay the customer and the door never open for the guest
		else if(target && (gv == target) != (hv == target)) guest = gv == target;
		else guest = (CVector2D(g) - c).MagnitudeSqr() < (CVector2D(FindPlayerCoors()) - c).MagnitudeSqr();
		if(host.garageCustomer[garage] != (int8)guest && (CVector2D(g) - c).MagnitudeSqr() < 40.0f*40.0f)
			printf("[COOP] garage %d: the %s is its customer\n", garage, guest ? "guest" : "host");
		host.garageCustomer[garage] = guest;
	}
	if(host.garageCustomer[garage] != 1){
		CoopMultiGarageOut(garage, false);
		return false;
	}
	host.garageForGuest = true;
	PlayerPush(host.sensor, PS_PED | PS_PAD | PS_TEXT | PS_GARAGECAM);
	textFor = 2;	// the garage's texts are its customer's
	CPad::GetPad(0)->DisablePlayerControls = host.guestPadMask;
	return true;
}

// a PLAYERCONTROL_GARAGE bit in the guest's mask with no garage working for the guest would hold its controls for good
void
CCoop::GarageLockCheck(void)
{
	if(!(host.guestPadMask & PLAYERCONTROL_GARAGE)) return;
	// a respray or bomb fitting under way
	for(int i = 0; i < NUM_GARAGES && i < (int)CGarages::NumGarages; i++)
		if(host.garageCustomer[i] == 1
			&& (CGarages::aGarages[i].m_eGarageState == GS_CLOSING || CGarages::aGarages[i].m_eGarageState == GS_OPENING
				|| CGarages::aGarages[i].m_eGarageState == GS_FULLYCLOSED))
			return;
	host.guestPadMask &= ~PLAYERCONTROL_GARAGE;
	printf("[COOP] guest garage lock cleared: no garage is working for the guest\n");	// always on
}

void
CCoop::GarageEnd(void)
{
	if(!host.garageForGuest) return;
	host.garageForGuest = false;
	host.guestPadMask = CPad::GetPad(0)->DisablePlayerControls;
	PlayerPop();
	textFor = 1;	// what comes after the garage is this game's own, whatever the last script command left
	CoopMultiGarageOut(garageRun, (host.guestPadMask & PLAYERCONTROL_GARAGE) != 0);
}

// host: the guest took the wheel of a car nobody owned yet: car theft, on the guest's own wanted level (PedSetInCarCB does
// this for the real player only)
void
CCoop::AvatarTookCar(CVehicle *v)
{
	if(!isHost || !host.sensor || v->bHasBeenOwnedByPlayer || v->VehicleCreatedBy == MISSION_VEHICLE) return;
	v->bHasBeenOwnedByPlayer = true;
	CCarCtrl::RegisterVehicleOfInterest(v);
	PlayerPush(host.sensor, PS_PED);
	CEventList::ReportCrimeForEvent(EVENT_STEAL_CAR, (intptr)v, false);
	PlayerPop();
	printf("[COOP] guest stole a car: wanted %d\n", host.sensor->m_pWanted->GetWantedLevel());
}

bool
CCoop::GuestCrime(CPed *criminal, int eventType, intptr crimeId, bool copsDontCare)
{
	if(!isHost || !criminal || !IsProxy(criminal)) return false;
	CoopPlace g;
	if(!CoopMultiGuestOf(criminal, g) || !g.sensor) return false;
	if(GuestCrimeBlocked(criminal)) return true;	// dead or busted: no crime (taken, not reported)
	PlayerPush(g.sensor, PS_PED);
	CEventList::ReportCrimeForEvent((eEventType)eventType, crimeId, copsDontCare);
	PlayerPop();
	int queued = 0;
	if(g.sensor->m_pWanted) for(int i = 0; i < 16; i++) if(g.sensor->m_pWanted->m_aCrimes[i].m_nType != CRIME_NONE) queued++;
	// no police nearby: the crime waits in the queue until someone reports it, as for the host
	printf("[COOP] guest crime (event %d): wanted %d chaos %d, %d crimes queued\n",
		eventType, g.sensor->m_pWanted ? g.sensor->m_pWanted->GetWantedLevel() : -1,
		g.sensor->m_pWanted ? g.sensor->m_pWanted->m_nChaos : -1, queued);
	return true;
}

// ---- every player's view of the world, by player id (0 the host, then each guest). The engine tests what it makes and removes against one
// camera, the player's it works for; these ask the other players'
enum { COOP_VIEW_HOST, COOP_VIEW_GUEST, COOP_VIEWS = COOP_VIEW_GUEST + MULTI_MAX };
#define COOP_VIEW_DELAY_WIDEN 0.3f	// a guest's camera is 100-200 ms old: a turning guest already looks ~15 degrees further, per metre of distance
#define COOP_CAR_FADE_IN_M 90.0f	// the exe makes a car in view only this far out (times the generation distance), where it fades in
struct PlayerView {
	int player;
	CMatrix cam;	// its camera as a world matrix
	uint8 area;
	bool delayed;	// it came over the network
};

// the host's own camera: during a pass the engine's holds the guest's, and the scope that swapped it keeps the host's
static CMatrix
HostCamMatrix(void)
{
	for(int i = 0; i < playerDepth && i < (int)ARRAY_SIZE(playerStack); i++)
		if(playerStack[i].parts & PS_CAMERA) return playerStack[i].mat;
	return TheCamera.GetMatrix();
}

static int
PlayerViews(PlayerView *views)
{
	int n = 0;
	if(!isHost || !FindPlayerPed()) return 0;
	views[n].player = COOP_VIEW_HOST;
	views[n].cam = HostCamMatrix();
	views[n].area = passActive ? passHostArea : CoopArea();
	views[n++].delayed = false;
	CoopPlace p;
	for(int i = 0; i < MULTI_MAX; i++){
		if(!CoopMultiPlace(i, p) || !p.hasCam) continue;
		views[n].player = COOP_VIEW_GUEST + i;
		views[n].cam = p.cam;
		views[n].area = p.area;
		views[n++].delayed = true;
	}
	return n;
}

static bool
ViewSees(const PlayerView &view, const CVector &centre, float radius, bool widen)
{
	CMatrix inv = Invert(view.cam);
	if(widen && view.delayed) radius += COOP_VIEW_DELAY_WIDEN * (centre - view.cam.GetPosition()).Magnitude();
	return TheCamera.IsSphereVisible(centre, radius, &inv);
}

// the player the engine works for right now: its own camera test already answers for that one
static int
ViewOfEngine(void)
{
	return passActive ? COOP_VIEW_GUEST + CoopMultiCur() : COOP_VIEW_HOST;
}

static bool
GuestViewSees(const CVector &centre, float radius, bool widen)
{
	PlayerView views[COOP_VIEWS];
	int n = PlayerViews(views);
	for(int i = 0; i < n; i++)
		if(views[i].player != COOP_VIEW_HOST && views[i].player != ViewOfEngine() && ViewSees(views[i], centre, radius, widen)) return true;
	return false;
}

bool
CCoop::OnGuestScreen(CEntity *e, bool removal)
{
	return GuestViewSees(e->GetBoundCentre(), e->GetBoundRadius(), removal);
}

// The engine makes a thing in view only far out, where it fades in, and anything nearer out of view: of the camera of the player it works
// for. The host's own pass made cars 40-50 m from the host wherever the host did not look, in front of the guest; the pass around a guest
// following the host made its far ones on the road right ahead of the host. So a spot is refused when a player other than the pass's own,
// in the same area, has it in view nearer than `fadeInDist` (metres)
bool
CCoop::SpawnInOtherView(const CVector &centre, float radius, float fadeInDist)
{
	PlayerView views[COOP_VIEWS];
	if(!IsHostLinked()) return false;
	int n = PlayerViews(views);
	for(int i = 0; i < n; i++){
		if(views[i].player == ViewOfEngine() || views[i].area != CoopArea()) continue;
		float d = (centre - views[i].cam.GetPosition()).Magnitude2D();
		if(d >= fadeInDist || !ViewSees(views[i], centre, radius, true)) continue;
		static uint32 lastSaid;
		if(coopAudit && CoopEvery(lastSaid, 1000)){
			printf("[COOP] spawn %s %.0f m from player %d's camera, in its view\n", spawnViewLogOnly ? "made" : "not made", d,
				views[i].player + 1);
		}
		return !spawnViewLogOnly;	// test only: log, make it anyway
	}
	return false;
}

bool
CCoop::CarSpawnInOtherView(CEntity *e)
{
	return SpawnInOtherView(e->GetBoundCentre(), e->GetBoundRadius(), COOP_CAR_FADE_IN_M * TheCamera.GenerationDistMultiplier);
}

bool
CCoop::PointOnGuestScreen(const CVector &pos, float radius)
{
	return GuestViewSees(pos, radius, false);
}

// run the host's population, traffic and streaming a second time as if the guest were the player, when it is far away
static bool PassBeginOne(bool forPolice);

bool
CCoop::PassBegin(bool forPolice)
{
	if(passActive || PlayerSwapped()) return false;
	CoopMultiPassIn(forPolice);
	if(PassBeginOne(forPolice)) return true;
	CoopMultiPassOut();
	return false;
}

static bool
PassBeginOne(bool forPolice)
{
	CVector g;
	if(passActive || CCoop::IsQuiet() || !GuestWorldPos(&g) || !FindPlayerPed()) return false;
	CVector h = FindPlayerCoors();
	// the normal pass already covers the place, but it brings police for the host's stars: a wanted guest beside an unwanted host would get no
	// police car at all
	if((g - h).Magnitude2D() < COOP_TOGETHER_M && remote.area == CoopArea()){
		if(!forPolice || !host.sensor || host.sensor->m_pWanted->GetWantedLevel() <= FindPlayerPed()->m_pWanted->GetWantedLevel())
			return false;
	}
	passActive = true;
	passPos = g;
	passHostArea = CoopArea();
	// always on
	if(remote.area != passHostArea && host.link.passArea != remote.area + 1)
		printf("[COOP] pass around the guest in its area %d, the host's is %d\n", remote.area, passHostArea);
	host.link.passArea = remote.area != passHostArea ? remote.area + 1 : 0;
	// the guest's area: a host inside (VC) would load no car models and make no traffic around a guest outside
	SetCoopArea(remote.area);
	// beside the host the police cars of both come on one clock
	// the police and pedestrians generated there answer to the guest's wanted level
	PlayerPush(host.sensor, PS_PED | (CCoop::LawApart() ? PS_LAWCLOCK : 0) | PS_CAMERA);
	return true;
}

void
CCoop::PassEnd(void)
{
	passActive = false;
	SetCoopArea(passHostArea);
	PlayerPop();
	CoopMultiPassOut();
}

// host: the pass around the guest runs in another area than this game's (VC: the guest outside, the host inside)
bool
CCoop::PassOtherArea(void)
{
	return passActive && passHostArea != CoopArea();
}

// host: the guest stands on the main map while this game shows an interior (its streaming keeps car models for the guest's traffic)
bool
CCoop::GuestOutdoorsOnly(void)
{
	CoopPlace p;
	for(int i = 0; CoopArea() != 0 && i < MULTI_MAX; i++) if(CoopMultiPlace(i, p) && p.area == 0) return true;
	return false;
}

bool
CCoop::PassPos(CVector *out)
{
	if(!passActive) return false;
	*out = passPos;
	return true;
}

// the player (host or guest) closest to pos: things near the guest must not be cleaned up just because the host is far away
static CVector
NearestPlace(const CVector &pos, const CVector &hostPos, float *carSpeed)
{
	CoopPlace p;
	CVector best = hostPos;
	bool any = false;
	for(int i = 0; FindPlayerPed() && i < MULTI_MAX; i++){
		if(!CoopMultiPlace(i, p)) continue;
		if(!any) best = PedOrCarPos(FindPlayerPed());
		any = true;
		if((p.at - pos).Magnitude2D() >= (best - pos).Magnitude2D()) continue;
		best = p.at;
		*carSpeed = p.carSpeed;
	}
	return best;
}

CVector
CCoop::NearestPlayer(const CVector &pos, const CVector &hostPos)
{
	float speed;
	return NearestPlace(pos, hostPos, &speed);
}

// peds made around a fast guest's car reach 75 m out: removing them by the host's (on foot) 51 m would fade them in front of the guest
float
CCoop::PedDistMultiplier(const CVector &pos, float hostMult)
{
	float speed = -2.0f;	// the host's
	NearestPlace(pos, FindPlayerCoors(), &speed);
	if(speed < -1.5f) return hostMult;
	return speed >= 0.0f ? Clamp(speed - 0.1f + 1.0f, 1.0f, 1.5f) : 1.0f;	// as CPopulation::PedCreationDistMultiplier
}

#ifndef _WIN32
// Async-signal-safe: write(2) and hand-made hex only. fprintf and fflush took stdio's lock, and a crash inside malloc or printf (both common)
// deadlocked the handler instead of leaving a core. backtrace() allocates on its first call, so Init calls it once; CoopCodeBase (dladdr) is
// read at Init too. stderr is unbuffered and shares the log file with stdout (dup2 in Init), so the line lands in logs/last.log
static uintptr crashBase;
static void
CrashWrite(const char *s)
{
	size_t n = strlen(s);
	while(n){
		ssize_t w = write(2, s, n);
		if(w <= 0) break;
		s += w;
		n -= w;
	}
}
static void
CrashHex(uintptr v)
{
	char b[2 + 2*sizeof(v) + 1];
	int i = sizeof(b) - 1;
	b[i] = 0;
	do {
		b[--i] = "0123456789abcdef"[v & 15];
		v >>= 4;
	} while(v);
	b[--i] = 'x';
	b[--i] = '0';
	CrashWrite(b + i);
}
static void
CrashDec(int v)
{
	char b[12];
	int i = sizeof(b) - 1;
	b[i] = 0;
	unsigned u = v < 0 ? -v : v;
	do {
		b[--i] = '0' + u % 10;
		u /= 10;
	} while(u);
	if(v < 0) b[--i] = '-';
	CrashWrite(b + i);
}
static void
CrashHandler(int sig)
{
	void *frames[32];
	int n = backtrace(frames, 32);
	CrashWrite("[COOP] CRASH signal ");
	CrashDec(sig);
	CrashWrite(", ");
	CrashDec(n);
	CrashWrite(" frames (offsets for addr2line -f -e <binary>):");
	for(int i = 0; i < n; i++){
		CrashWrite(" +");
		CrashHex((uintptr)frames[i] - crashBase);
	}
	CrashWrite("\n");
	signal(sig, SIG_DFL);
	raise(sig);
}
#endif

// Both sides: island loading low becomes medium, so every island's collision stays loaded (the host's world holds both players).
static void
KeepAllIslandsLoaded(void)
{
	// every island's collision in memory: the host's world
	if(FrontEndMenuManager.m_PrefsIslandLoading == CMenuManager::ISLAND_LOADING_LOW){
		// has to hold the guest's car and peds up wherever it is (with one island loaded, a guest on another would fall through)
		FrontEndMenuManager.m_PrefsIslandLoading = CMenuManager::ISLAND_LOADING_MEDIUM;
		printf("[COOP] island loading low -> medium: all islands' collision stays loaded, so the players can be on different islands\n");
	}
}

// Both sides, every game start: the crash handler, the log's start line, how the session before ended (once a process), crash reports.
static void
StartLogAndCrashReports(void)
{
#ifndef _WIN32
	crashBase = CoopCodeBase();
	// libgcc's unwinder sets itself up (allocating) on the first call: not inside the handler
	{
		void *warm[2];
		backtrace(warm, 2);
	}
	// a crash leaves its frames in the log (both games write stdout and stderr to the same file). On a stack of its own: a stack overflow
	// had none left to report on
	{
		static char altStack[64*1024];
		stack_t ss;
		memset(&ss, 0, sizeof(ss));
		ss.ss_sp = altStack;
		ss.ss_size = sizeof(altStack);
		sigaltstack(&ss, nil);
		struct sigaction sa;
		memset(&sa, 0, sizeof(sa));
		sa.sa_handler = CrashHandler;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_ONSTACK;
		static const int sigs[] = { SIGSEGV, SIGABRT, SIGFPE, SIGBUS, SIGILL };
		for(int i = 0; i < (int)ARRAY_SIZE(sigs); i++) sigaction(sigs[i], &sa, nil);
	}
#endif
	// no log of its own: stdout is the plugin's log (core/src/main.cpp opens it beside the exe, buffered, and sets logPath)
	// the build time tells which installer a friend runs
	printf("[COOP] log started, version " COOP_VERSION ", build %s %s, %u ms after the process started\n",
		__DATE__, __TIME__, NowMs() - processStartMs);
	static bool prevEndSaid;	// once a process: Init runs again at every new or loaded game
	if(!prevEndSaid){	// how the session before this one ended (its log was renamed when this one's was opened)
		prevEndSaid = true;
		char prev[280];
		CoopLogSibling(prev, sizeof(prev), logPath, "prev");
		CoopCrashPrevEnd(prev);
	}
	// crash, abort and hang reports (coop_os.cpp); after the log is open: its start line marks a log whose end can be judged
	CoopCrashInit();
}

// Both sides, test runs: the same random choices every run (COOP_SEED).
static void
ApplyTestSeed(void)
{
	// test runs: the same random choices every run (peds, glass, jacks), so a failure repeats
	if(const char *seed = TestEnv("COOP_SEED")){
		mysrand(atoi(seed));
		srand(atoi(seed));
		printf("[COOP] random seed %d\n", atoi(seed));
	}
}

// from CGame::ShutDownForRestart before CWorld::ClearForRestart: the stand-in is never in the world, so the clear left it in the
static bool
DropStandin(void)
{	// pool (debug builds assert the pool empty) with its seat pointing at a deleted car; a new one is made when hosting again
	PlayerUnwind();
	if(host.sensor && PedAlive(host.sensor)){
		delete host.sensor;
		printf("[COOP] hidden guest player deleted with the old world\n");
	}
	host.sensor = nil;
	return true;
}

void
CCoop::BeforeRestart(void)
{
	CoopMultiAll(DropStandin);
}

// Both sides, a new or loaded game (the world already torn down): the link starts over, rehosting or rejoining by itself when it was up.
static void
RestartLinkWithGame(void)
{
	// a load or new game while linked: carry on by itself (the other side drops the link at once, not after the timeout)
	SendBye();
	bool wasHost = isHost && coopState >= COOP_HOSTING, wasGuest = !isHost && coopState >= COOP_JOINING;
	// the host is gone and the player picked a game of their own: not pulled out of it when the host is back
	if(coopState == COOP_JOINING && guestWorldIsHosts) wasGuest = false;
	menuMode = menuPending;
	holdReleased = false;
	menuTried = false;
	if(hostWait){	// a load or new game ends the in-story host's wait: the new world is not held
		hostWait = false;
		GameUserPause(false);
	}
	// the co-op new game's story held already: its first commands ran before this init (VC's first frame runs the scripts
	// before the co-op hook), and the first frame's init must not erase that hold
	if(!menuMode) heldScript = nil;
	guestStoryAsleep = nil;	// the old game's
	coopState = COOP_READY;
	autoRehost = wasHost;
	autoRejoin = wasGuest;
	hostSession = NowMs() | 1;
	if(wasHost || wasGuest) printf("[COOP] game restarted while linked: %s again by itself\n", wasHost ? "hosting" : "joining");
	CloseSocket();
	// the world is already torn down when this runs
	proxy = nil;
	avatarUndressed = false;
	GuestScriptLinkLost(true);
	guestWorldIsHosts = false;	// a load or new game: this game's own world again
	guest.guestActive = false;
	isHost = false;
	haveRemote = false;
	memset(&remote, 0, sizeof(remote));
	memset((void*)guest.mirrorPeds, 0, sizeof(guest.mirrorPeds));
	memset((void*)guest.mirrorVehs, 0, sizeof(guest.mirrorVehs));
	// cars of the old world
	predVehRef = -1;
	watchVehRef = -1;
	host.guestCurVeh = -1;
	host.blockedVeh = -1;
	host.evictVeh = -1;
	// a loaded game's wallet: the guest's old count must not be applied to it (it would subtract the whole total)
	host.guestMoneyGiven = 0;
	host.guestMoneyEpoch = 0;
	host.guestMoneyOwed = 0;
	DropStandin();	// (a test restart, COOP_TESTRESTART, comes here without the engine's)
}

static bool
RestartGuest(void)
{
	ResetStoryState();
	RestartLinkWithGame();
	ForgetGuestSpawns();
	return true;
}

void
CCoop::Init(void)
{
	ClaimAvatarModel();
	KeepAllIslandsLoaded();
	StartLogAndCrashReports();
	ApplyTestSeed();
	// over the settings file [CoOp] Key (tests, a shortcut's environment)
	if(const char *k = getenv("COOP_SESSIONKEY")) snprintf(key, sizeof(key), "%s", k);
	CoopMultiAll(RestartGuest);
	CoopMultiRestarted();
	menuPending = 0;
}

static void
StandinLosesCar(CPlayerPed *p, CVehicle *v)
{
	if(!p || p->m_pMyVehicle != v) return;
	p->m_pMyVehicle = nil;
	p->bInVehicle = false;
	p->m_nPedState = COOP_PED_IDLE;
}

void
CCoop::VehicleDeleted(CVehicle *v)	// from CVehicle::~CVehicle, before anything else runs in that frame
{
	StandinLosesCar(host.sensor, v);
	for(int i = 0; i < CoopMultiCount(); i++) StandinLosesCar(CoopMultiOtherSensor(i), v);
	if(watchVehRef == CPools::GetVehicleRef(v)) watchVehRef = -1;
	if(predVehRef == CPools::GetVehicleRef(v)) predVehRef = -1;
}

// from CCopPed::~CCopPed: its ClearPursuit looks only in the host's list, so a cop chasing the guest would stay in the stand-in's
static void
StandinLosesCop(CPlayerPed *p, CCopPed *cop)
{	// (its pointer reused by the next ped: the guest's death or arrest set that ped wandering, CWanted::ResetPolicePursuit)
	// CWorld::ShutDown deletes the pool in order: the stand-in may already be gone (ASan use-after-free on quit)
	if(!p || !PedAlive(p) || !p->m_pWanted) return;
	CWanted *w = p->m_pWanted;
	for(int i = 0; i < (int)ARRAY_SIZE(w->m_pCops); i++) if(w->m_pCops[i] == cop){
		w->m_pCops[i] = nil;
		w->m_CurrentCops--;
	}
}

void
CCoop::CopDeleted(CCopPed *cop)
{
	StandinLosesCop(host.sensor, cop);
	for(int i = 0; i < CoopMultiCount(); i++) StandinLosesCop(CoopMultiOtherSensor(i), cop);
}

// a mission passed: the exe's REGISTER_MISSION_PASSED only counts; the count is watched here (co-op calls from the command itself)
void
CCoop::MissionPassedWatch(void)
{
	static int seen = -1;
	int n = CStats::MissionsPassed;
	if(seen >= 0 && n > seen){
		printf("[COOP] mission passed: %.8s (%d so far)\n", CStats::LastMissionPassedName, n);
	}
	seen = n;
}

void
CCoop::ScriptDecodeFault(CRunningScript *s, unsigned ip, int argType)
{
	char nm[9];
	memcpy(nm, s->m_abScriptName, 8);
	nm[8] = 0;
	// the command's number, without its NOT bit
	int cmd = s->m_nIp + 2 <= sizeof(CTheScripts::ScriptSpace) ? *(uint16*)&CTheScripts::ScriptSpace[s->m_nIp] & 0x7FFF : -1;
	printf("[COOP] SCRIPT DECODE FAULT: script %s ip %u (command %d began at ip %u, last RunScriptCommand command %d at %u), argument type byte %d, role %s, last launched mission %d, player swapped %d, side mission %d, at wall %u\n",
		nm, ip, cmd, (int)s->m_nIp, scriptCmd, scriptCmdIp, argType, MyName(), lastLaunch,
		(int)(FindPlayerPed() != RealHostPed()), (int)(s == sideMission), (unsigned)NowMs());
	fflush(stdout);
}

static const bool noFollow = TestEnv("COOP_NOFOLLOW") != nil;	// a guest left behind does not follow the host's warps
// guest follows a host that was warped (GuestFollowHost): a jump of the host's spot over WARP_M in one update, taken along when the guest
// was within WITH_M of the spot the host left; the follow stays armed for WINDOW_MS and is dropped when the host was down (hospital,
// station) in the last DOWN_MS; the guest is brought over when it is more than FAR_M (NEAR_M after a near jump) from the host, and a script
// warp that pulled it out of the host's car brings it when more than EVICT_M away
#define COOP_FOLLOW_WARP_M 60.0f
#define COOP_FOLLOW_WITH_M 40.0f
#define COOP_FOLLOW_WINDOW_MS 8000
#define COOP_FOLLOW_DOWN_MS 30000
#define COOP_FOLLOW_FAR_M 40.0f
#define COOP_FOLLOW_NEAR_M 5.0f
#define COOP_FOLLOW_EVICT_M 3.0f

// a counter the host raises (a kill, an arrest): true once for each rise. A first look or a lower value (a new link) only takes the number
static bool
SeqWatch(bool &started, uint32 &seen, uint32 now)
{
	if(!started || now < seen){
		started = true;
		seen = now;
	}
	if(now > seen){
		seen = now;
		return true;
	}
	return false;
}

// guest: its avatar died or was arrested on the host: the engine's own death or BUSTED flow here
void
GuestDeathAndArrest(void)
{
	if(guest.guestActive && haveRemote && FindPlayerPed()){	// its avatar died on the host (an exploding car): the engine's own death here
		if(SeqWatch(guest.link.killInit, guest.link.seenKill, remote.killSeq)){
			CPed *me = FindPlayerPed();
			if(!me->DyingOrDead() && CWorld::Players[0].m_WBState == WBSTATE_PLAYING){
				me->m_fHealth = 0.0f;
				if(me->bInVehicle) me->SetDead();	// what BlowUpCar does to a seated player
				else me->SetDie(COOP_ANIM_KO_FRONT, 4.0f, 0.0f);
				printf("[COOP] killed in the host's world\n");
			}
		}
	}
	if(guest.guestActive && haveRemote && FindPlayerPed()){	// the host's police arrested this guest
		if(SeqWatch(guest.link.bustInit, guest.link.seenBust, remote.bustSeq)){
			if(!FindPlayerPed()->DyingOrDead() && CWorld::Players[0].m_WBState == WBSTATE_PLAYING){
				FindPlayerPed()->SetPedState(COOP_PED_ARRESTED);
				printf("[COOP] busted by the host's police\n");
			}
		}
	}
}

// guest: back from the hospital or police station (before the first mission: beside the host)
void
GuestRespawn(void)
{
	// the guest stays at the host's hospital or police station, as in single player (CRestart, misc part 5), or comes back to the host
	// while COOP_RESPAWN_AT_RESTARTS says no (III: before the first mission, a co-op start from the menu)
	if(guest.guestActive){
		int wb = CWorld::Players[0].m_WBState;
		// the engine's wasted/busted fade is this screen's own: the host's (none) would wipe it every packet
		if(wb != WBSTATE_PLAYING) guest.link.ownFadeUntil = NowMs() + 100;
		else if(guest.lastWB != WBSTATE_PLAYING) guest.link.ownFadeUntil = NowMs() + 4200;	// and its 4 s fade-in after the restart
		if(guest.lastWB != WBSTATE_PLAYING && wb == WBSTATE_PLAYING && haveRemote && FindPlayerPed() && COOP_RESPAWN_AT_RESTARTS)
			printf("[COOP] guest respawned at %.0f %.0f %.0f (hospital or police station; %d hospitals and %d police stations known), screen fade %.0f\n",
				FindPlayerCoors().x,
				FindPlayerCoors().y,
				FindPlayerCoors().z,
				CRestart::NumberOfHospitalRestarts,
				CRestart::NumberOfPoliceRestarts,
				TheCamera.m_fFLOATingFade);
		else if(guest.lastWB != WBSTATE_PLAYING && wb == WBSTATE_PLAYING && haveRemote && FindPlayerPed()){
			TeleportBesideHost(FindPlayerPed());
			printf("[COOP] guest respawned, back next to the host\n");
		}
		guest.lastWB = wb;
	}
}

#ifdef COOP_SCRIPTMOVE_SCENE_M
extern uint32 sceneFallUntil;
#endif
// guest: a host warped away (mission restart, script teleport) takes a guest that was with it along
void
GuestFollowHost(void)
{
#ifdef COOP_SCRIPTMOVE_SCENE_M
	if(sceneFallUntil && (int32)(NowMs() - sceneFallUntil) < 0 && FindPlayerPed() && !FindPlayerPed()->bInVehicle){
		CPed *me = FindPlayerPed();
		CVector at = me->GetPosition();
		bool ground = false;
		float z = CWorld::FindGroundZFor3DCoord(at.x, at.y, at.z, &ground);
		if(ground && at.z - z > 5.0f){
			printf("[COOP] moved into the air, %.0f m up: standing under the spot\n", at.z - z);
			at.z = z + me->GetDistanceFromCentreOfMassToBaseOfModel();
			me->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
			me->Teleport(at);
			sceneFallUntil = 0;
		}
		// put down before the place had streamed in, it ended on the roof or behind the wall of the room the scene is in: to the host's own spot
		CVector hp(remote.x, remote.y, remote.z), off = hp - at;
		if(sceneFallUntil && haveRemote && remote.vehModel < 0 && CTimer::GetFrameCounter() % 30 == 0 && (float)Abs(off.z) > 2.0f && (float)Abs(off.z) < 8.0f
			&& off.x*off.x + off.y*off.y < 8.0f*8.0f && !CWorld::GetIsLineOfSightClear(at, hp, true, false, false, false, false, false, false)){
			printf("[COOP] moved to the scene, but %.0f m above the host with a floor between: beside it\n", -off.z);
			static const float side[4][2] = { {1.3f, 0.0f}, {-1.3f, 0.0f}, {0.0f, 1.3f}, {0.0f, -1.3f} };
			CVector to = hp;
			for(int i = 0; i < 4; i++){	// not through a wall
				CVector there = hp + CVector(side[i][0], side[i][1], 0.0f), past = hp + CVector(side[i][0]*1.4f, side[i][1]*1.4f, 0.0f);
				if(!CWorld::GetIsLineOfSightClear(hp, past, true, false, false, true, false, false, false)) continue;
				to = there;
				break;
			}
			me->Teleport(to);
			sceneFallUntil = 0;
		}
	}
#endif
	// the host was warped (mission failed, restart, script teleport): a guest left on foot behind comes along (COOP_NOFOLLOW: tests whose
	// host teleports step by step)
	if(guest.guestActive && haveRemote && FindPlayerPed() && !noFollow){
		CVector &lastRemote = guest.link.lastRemote;
		uint32 &jumpUntil = guest.link.jumpUntil;
		CVector hp(remote.x, remote.y, remote.z);
		if(remote.pedState == COOP_PED_DIE || remote.pedState == COOP_PED_DEAD || remote.pedState == COOP_PED_ARRESTED)
			guest.link.hostDownAt = NowMs();
		// only a guest that was with the host comes along
		if(lastRemote.MagnitudeSqr() > 1.0f && (hp - lastRemote).Magnitude() > COOP_FOLLOW_WARP_M
			&& (FindPlayerCoors() - lastRemote).Magnitude() < COOP_FOLLOW_WITH_M){
			jumpUntil = NowMs() + COOP_FOLLOW_WINDOW_MS;
			guest.link.jumpNear = false;
			// at its own wheel (its own taxi job when the host died and respawned): it was pulled out and the job ended
			if(FindPlayerVehicle() && FindPlayerVehicle()->pDriver == FindPlayerPed()){
				jumpUntil = 0;
				printf("[COOP] host was warped: the guest drives a car of its own and stays\n");
			}
			// the host's hospital or police station is the host's: the guest does not wake there too
			else if(guest.link.hostDownAt && (int32)(NowMs() - guest.link.hostDownAt) < COOP_FOLLOW_DOWN_MS){
				jumpUntil = 0;
				printf("[COOP] host was warped: back from its death or arrest, the guest stays\n");
			}
			// riding in the car the host still drives: the teleport (or a stall at speed) moved the car, the guest comes along in its seat
			else if(remote.vehModel >= 0 && FindPlayerVehicle() && FindMirrorVeh(FindPlayerVehicle()) && FindMirrorVeh(FindPlayerVehicle())->hostDrives){
				jumpUntil = 0;
				printf("[COOP] host was warped in the car the guest rides in: the guest keeps its seat\n");
			}
			// seated (in the host's car, left behind by a script teleport): out first, then along
			else if(FindPlayerVehicle() && !guest.forceExit){
				guest.forceExit = true;
				printf("[COOP] host was warped: getting out to follow\n");
			}
		}
		lastRemote = hp;
		if(guest.evictFollowUntil && (int32)(guest.evictFollowUntil - NowMs()) > 0 && !FindPlayerVehicle() && remote.vehModel < 0){
			guest.evictFollowUntil = 0;
			if((FindPlayerPed()->GetPosition() - hp).Magnitude() > COOP_FOLLOW_EVICT_M){
				FindPlayerPed()->Teleport(BesideHost());
				printf("[COOP] pulled out by a script warp of the host: to the host's side\n");
			}
		}
		if(jumpUntil && (int32)(jumpUntil - NowMs()) > 0 && !FindPlayerVehicle()
			&& (FindPlayerPed()->GetPosition() - hp).Magnitude() > (guest.link.jumpNear ? COOP_FOLLOW_NEAR_M : COOP_FOLLOW_FAR_M)){
			TeleportBesideHost(FindPlayerPed());
			jumpUntil = 0;
			printf("[COOP] host was warped, guest follows\n");
		}
	}
}
