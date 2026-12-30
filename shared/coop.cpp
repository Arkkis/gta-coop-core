// Co-op core: link state machine, the frame (CCoop::Process), menu hold, HUD, joining, the calls into the test hooks (coop_test.h).
#include "coop_internal.h"
#include "coop_multi.h"
#ifdef __linux__
#include <stdarg.h>
#endif
#include "CarAI.h"
#include "PathFind.h"
#include "GenericGameStorage.h"
#include "Bridge.h"
#include "Phones.h"
#include "Restart.h"
#include "AnimBlendAssocGroup.h"

static void LeaveHold(void);
// the HUD text the co-op screens draw: proportional, left-justified, no backdrop (the caller sets alignment and style)
void
HudFontPlain(void)
{
	CFont::SetRightJustifyOff();
	CFont::SetJustifyOff();
	CFont::SetBackgroundOff();
	CFont::SetPropOn();
}
static void GuestEnter(void);
static const char* LocalAddress(void);
static void UpdateFriendBlip(void);
static void StartJoin(const char *text, uint32 now);
CoopHost host;
static CoopHostTables *hostTables;	// this guest's
CoopGuest guest;
CoopLink coopLink;
uint32 processStartMs = NowMs();	// static initialisation: the start-up cost of a test run (log started, both players placed)

// ---- the globals this file defines, by who writes them (the rest of each subsystem's state is its own file's)
// the link: coop.cpp's state machine
int coopState = COOP_READY;
bool autoRehost, autoRejoin;
// the host hosting again after its guest left keeps its router mapping (a removal on its thread and a new mapping would race)
static bool rehostOnline;
// ... and waits until then: hosting at once would take the old guest's packets before the guest timed out itself, with only the host's
// link reset (its events restart at 1 under the guest's ack and are ignored there)
static uint32 rehostAt;
static bool userLeft;	// DISCONNECT picked: the link-loss path below runs at once, without the rejoin or rehost a lost link gets
uint32 hostSession;	// this game's start (ms), set by coop_standin.cpp
bool isHost;
bool guestWorldIsHosts;
int frames;	// CCoop::Process calls
// the menu and the join box: coop.cpp; menuPending is set by the front end (the plugin's ui.cpp)
bool coopAudit = getenv("COOP_AUDIT") != nil;
// test switches, read once (release reads none: TestEnv); the code they change stays where it runs in the frame
static const bool hitBuildingsLog = LogEnv("COOP_HITBUILDINGS") != nil;	// the host car's touches log buildings too
static const bool drawLog = LogEnv("COOP_DRAWLOG") != nil;	// how many frames had script draws, once a second
static const char *const quietEnv = TestEnv("COOP_QUIET");	// a runner's quiet mode (COOP_QUIET=0 turns it back off)
static const char *const setFps = TestEnv("COOP_SETFPS");	// the runner's frame rate, not the lock
static const bool keepWanted = TestEnv("COOP_KEEPWANTED") != nil;	// a quiet run keeps its wanted level
static const char *const typedAddress = TestEnv("COOP_TYPE");	// typed into the address box, entered by itself
static const char *const autoLink = TestEnv("COOP_AUTO");	// host|hostonline|join|joinentry by itself
char CCoop::key[32];
static bool entryHidden;		// the box holds the saved address, shown as a label until the player edits it
static char entryText[COOP_HOST_NAME];		// address being typed for F10
static char joinText[COOP_HOST_NAME];		// the address being joined (shown while connecting)
static bool codeLookup;		// joining by short code: the code server is being asked for the host's invite code
static char lookupText[COOP_HOST_NAME];	// what was typed: a short code without its dash may be a host name after all
static bool addrShown;		// the waiting screens show addresses (F7); hidden by default, for streams and screenshots
static char shownLine[160];	// the address line last drawn (LogShownLine)
// the F keys: the default actions' numbers as FJust counts them (host, join, online; CCoop::keys is indexed from the first)
#define COOP_ADDR_FILE "coop.txt"	// the address F10 joins, remembered from the last time
#define COOP_KEY_HOST 8
#define COOP_KEY_JOIN 9
#define COOP_KEY_ONLINE 10
// the waiting screens' own keys, GetFJustDown's numbers (F7 shows or hides the addresses, F8 stops a join that is still connecting): clear of
// F9-F11 and of the chat's F5
#define COOP_KEY_SHOWADDR 6
#define COOP_KEY_COPY 'C'	// with Ctrl: the host copies its invite code
#define COOP_KEY_CANCELJOIN 7
// BesideHost (a host in a car): the nearest pavement node within PAVEMENT_M of a spot BEHIND_M behind the car, taken when over MIN_M from it
#define COOP_BESIDE_PAVEMENT_M 30.0f
#define COOP_BESIDE_BEHIND_M 8.0f
#define COOP_BESIDE_MIN_M 5.0f
// main-menu co-op start: a new game that holds the story right after the player exists until the friend has linked
int menuMode;	// 1 host, 2 host online, 3 join (menuPending: coop_multi.cpp)
extern int hostLoaded;	// 1 host, 2 host online: the save picked in the menu, hosted from its first ready frame
static int menuKey;	// a pause-menu choice standing in for an F key this frame
static uint32 hudReadyAt, hudOffAt;	// the co-op panel: READY's first drawn frame (shown 15 s; 0 before it), OFF's (said for 5 s; 1 before it, 0 for none)
static uint32 hudJoiningAt, hudLinkedAt;	// and when JOINING began (its seconds counted), when LINKED began (said for 5 s)
int CCoop::frameCap;
bool holdReleased, menuTried;
CRunningScript *heldScript;
bool hostWait;	// the in-story host waits for the friend: the world paused, the waiting screen up, until linked
// the script commands' replay (coop_script.cpp and the games' script code write them)
bool CCoop::scriptHoldsPlayer;
bool CCoop::playerHidden;
bool CCoop::guestDetonates;
void *CCoop::guestLocateScript;
bool CCoop::missionByGuest;
void *CCoop::runningScript;
int CCoop::scriptCmd, CCoop::lastLaunch;
unsigned CCoop::missionLaunches;	// every mission launch, counted (a fail held for one run is not the next run's)
unsigned CCoop::scriptCmdIp;
bool CCoop::exitKeyHeldAtWarp;
bool CCoop::guestOnlyHold;
// the other player's state: written by coop_net.cpp's Receive (haveRemote also by coop.cpp's link loss)
CoopPacket remote;
uint32 remoteAtMs;
bool haveRemote;
bool remoteReady;
int otherClaim = -1;		// vehicle handle the other player sits in or approaches
bool otherClaimDriver;	// ...and whether that is the driver seat
uint32 otherClaimTime;
float rttMs;	// smoothed round trip
// the avatar: coop_avatar.cpp (avatarUndressed and proxy also by the mirror and stand-in files)
CCivilianPed *proxy;
int32 proxyRef;	// its handle, made with it: a freed slot made again holds another ped (ValidateMirrors)
bool avatarUndressed;	// out of the world while the player model reloads
int proxyWeapon = -1;
// test runs: the frame the guest entered the host world (host: linked with it); "entered" = 30 frames later
int enteredFrame = -1;

// a new link, or the guest restarted: nothing compared with the last peer's state carries over (guest.link goes at GuestEnter)
CoopHostTables &
HostTables(void)
{
	if(!hostTables) hostTables = (CoopHostTables*)calloc(1, sizeof(CoopHostTables));
	return *hostTables;
}

void
CoopTablesForget(void)
{
	hostTables = nil;
	NpcTablesForget();
}

void
ResetLink(void)
{
	CutsceneFollowerDrop();
	memset(&coopLink, 0, sizeof(coopLink));
	coopLink.linkedAt = NowMs();
	coopLink.avatarLine = -1;
	coopLink.jackHeldVeh = -1;
	coopLink.claimSent = SeatClaimSeen();
	memset(&host.link, 0, sizeof(host.link));
	free(hostTables);
	hostTables = nil;
	host.link.guestClaimSeen = SeatClaimSeen();
	ClearAvatarStates();
}

const char *
CCoop::KeyName(int which)
{
	static char b[ARRAY_SIZE(keys)][4];
	int k = keys[which];
	if(!k) return "OFF";
	if(k <= COOP_LAST_FKEY) snprintf(b[which], sizeof(b[which]), "F%d", k);
	else snprintf(b[which], sizeof(b[which]), "%c", k);
	return b[which];
}
// n: the action's default F key as GetFJustDown counts it (8 host, 9 join, 10 online), which the pause menu's choices stand in as
static bool
FJust(CPad *pad, int n)
{
	if(menuKey == n) return true;
	if(CCoop::off || FrontEndMenuManager.m_bMenuActive) return false;	// switched off or in a menu: keys are free for menus and other mods
	int k = CCoop::keys[n - COOP_KEY_HOST];
	return (k <= COOP_LAST_FKEY ? pad->GetFJustDown(k - 1) : CPad::NewKeyState.VK_KEYS[k] && !CPad::OldKeyState.VK_KEYS[k]) || menuKey == n;
}
// F9, F10 or the online key went down this frame
static bool
AnyCoopKey(CPad *pad)
{
	return FJust(pad, COOP_KEY_HOST) || FJust(pad, COOP_KEY_JOIN) || FJust(pad, COOP_KEY_ONLINE);
}
// a character of a join address: host[:port][/key] (a digit, one of . : - /, or a capital: the typed keys are upper case)
static bool
AddrChar(int c)
{
	return (c >= '0' && c <= '9') || c == '.' || c == ':' || c == '-' || c == '/' || (c >= 'A' && c <= 'Z');
}
static bool	// for each guest when there are more
LeaveLink(void)
{
	if(coopState == COOP_LINKED){
		userLeft = true;
		return true;
	}
	if(coopState == COOP_HOSTING || coopState == COOP_JOINING || coopState == COOP_ENTERING){
		bool hosting = coopState == COOP_HOSTING;
		CloseSocket();
		haveRemote = false;
		CoopUpnpStop();
		NatStop();
		RestoreKeyAfterInvite();
		autoRejoin = autoRehost = false;
		rehostAt = 0;
		coopState = COOP_READY;
		Say(hosting ? "STOPPED HOSTING." : "DISCONNECTED.");
		return true;
	}
	return false;
}
void
CCoop::Disconnect(void)
{
	printf("[COOP] menu: disconnect (state %d)\n", coopState);
	CoopMultiLeaving();
	if(!CoopMultiAll(LeaveLink)) Say("NOT CONNECTED.");
}
bool
CoopHostPlace(void)
{
	if(!OpenSocket(true)) return false;
	autoRehost = false;
	rehostAt = 0;
	coopState = COOP_HOSTING;
	isHost = true;
	return true;
}
void
CoopClosePlace(void)
{
	CloseSocket();
	haveRemote = false;
	autoRehost = false;
	rehostAt = 0;
	coopState = COOP_READY;
}
void CCoop::MenuKey(int fkey) {
	if(off) SetOff(false);	// the player picked HOST or JOIN: co-op is wanted after all
	menuKey = fkey;
	printf("[COOP] menu: as F%d\n", fkey + 1);
}
const char *
CCoop::StatusText(void)
{
	static char buf[64];
	if(coopState == COOP_READY) snprintf(buf, sizeof(buf), "NOT LINKED, VERSION " COOP_VERSION);
	else if(coopState == COOP_HOSTING) snprintf(buf, sizeof(buf), "HOSTING, WAITING");
	else if(coopState == COOP_JOINING || coopState == COOP_ENTERING) snprintf(buf, sizeof(buf), "JOINING");
	else snprintf(buf, sizeof(buf), "%s, %.0f MS, %d FPS", isHost ? "HOST" : "GUEST", rttMs, frameCap ? frameCap : RsGlobal.maxFPS);
	return buf;
}
// the friend is really in this game's world: the host has the guest's INWORLD act bit (guestActive is only ever this game's own)
static bool
FriendIn(void)
{
	return coopState == COOP_LINKED && (isHost ? haveRemote && (remote.act & COOP_ACT_INWORLD) : guest.guestActive);
}

// guest: its co-op new game's story, held at CREATE_PLAYER and left asleep while linked (the guest never runs the story) and after a lost
// link: the player stays where they are and joins again, or picks a new game or a save from the pause menu. Woken only when they host
CRunningScript *guestStoryAsleep;
static void
WakeGuestStory(void)
{
	CRunningScript *s = guestStoryAsleep;
	guestStoryAsleep = nil;
	if(!s) return;
	for(CRunningScript *a = CTheScripts::pActiveScripts; a; a = a->GetNext())
		if(a == s && a->m_nWakeTime == 0xFFFFFFFF){	// still the held one (a load since made a new list)
#ifndef COOP_GAME_MAP_GARAGES	// garages the map files make (SA) stay: the story adds none
			// the host's garages came from ApplyGarages; clear them before main wakes and adds its own, or aGarages[32] overflows
			if(CGarages::NumGarages){
				printf("[COOP] clearing %u host garages before the held story wakes\n",
					(unsigned)CGarages::NumGarages);
				CGarages::NumGarages = 0;
				memset(CGarages::aGarages, 0, sizeof(CGarages::aGarages));
			}
#endif
			printf("[COOP] hosting: the held story %s wakes\n", a->m_abScriptName);
			a->m_nWakeTime = 0;
			return;
		}
}

static void LeaveHold(void)
{
	holdReleased = true;
	if(heldScript){
		printf("[COOP] hold: waking %s at ip %d (wake was %u, game time %u)\n",
			heldScript->m_abScriptName, (int)heldScript->m_nIp, heldScript->m_nWakeTime, (uint32)CTimer::GetTimeInMilliseconds());
		heldScript->m_nWakeTime = 0;
		heldScript = nil;
	}else printf("[COOP] hold: released with no held script\n");
}


// the game keeps the pointer, and copies the message into a 256 character buffer on its stack when it shows it: a longer one (a long list
// of mods) smashed the stack
static wchar sayText[256];
void
Say(const char *text)
{
	char cut[ARRAY_SIZE(sayText)];
	snprintf(cut, sizeof(cut), "%s", text);
	CoopScreenSafe(cut);	// a mod or file name can carry a '~'
	AsciiToUnicode(cut, sayText);
	CMessages::AddMessageJumpQ(sayText, strlen(cut) > 120 ? 10000 : 5000, 0);
}


bool
IsProxyEntity(CEntity *e)
{
	return CCoop::IsProxy(e);
}

bool
CCoop::IsGuestCar(CVehicle *v)
{
	return isHost && v && v == GuestCar();
}

// host: the car the guest sits in (the host's copy of it), nil when it sits in none
CVehicle *
GuestCar(void)
{
	return host.guestCurVeh >= 0 ? CPools::GetVehicle(host.guestCurVeh) : nil;
}

// guest: a mirror blowing up on its own screen is a wreck the host does not have (a wreck takes no hits and the host's script never sees it
// die). A mirror's wreck comes from the host's list; one this game owns or drives is its own.
bool
CCoop::BlowUpBlocked(CVehicle *v, void *caller)
{
	// host: any blow-up of the car the guest drives (EXPLODE_CAR, a bomb, a blast): the guest owns its health, so it blows up its own copy
	if(isHost){
		ScriptBlowsUpCar(v);
		return false;
	}
	if(!IsGuest() || !guest.guestActive) return false;
	MirrorVeh *m = FindMirrorVeh(v);
	if(!m || m->owned || Predicting(v)) return false;
	static uint32 last;
	if(CoopEvery(last, 1000)){
		printf("[COOP] mirror car %d (model %d) was about to blow up HERE, the host's is %s: blocked (from +0x%lx, health %.0f, damaged by %s, can be damaged %d)\n",
			m->id, v->GetModelIndex(), v->GetStatus() == STATUS_WRECKED ? "wrecked already" : "intact",
			(unsigned long)((uintptr_t)caller - CoopCodeBase()), v->m_fHealth, v->m_pDamageEntity ? "something" : "nothing",
			(int)v->bCanBeDamaged);
	}
	return true;
}

bool
CCoop::IsMirror(CEntity *e)
{
	if(!e) return false;
	if(isHost) return FindOwnedVeh(e) != nil;	// a car the guest simulates (ownership): placed here, no AI
	MirrorVeh *m = FindMirrorVeh(e);
	return guest.guestActive && m && !m->owned;	// an owned mirror is this guest's own to simulate
}

bool
CCoop::IsMirrorPed(CEntity *e)
{
	if(!e) return false;
	if(isHost) return FindOwnedPed(e) != nil;
	MirrorPed *m = FindMirrorPed(e);
	return guest.guestActive && m && !m->owned;
}

bool
CCoop::CopyLeavesDoorOpen(CEntity *e)
{
	if(!e || isHost) return false;
	MirrorPed *m = FindMirrorPed(e);
	return guest.guestActive && m && !m->owned && m->leavesOpen;
}

bool
CCoop::IsAvatarHarmless(CEntity *attacker)
{
	// a mirrored ped only looks like it shoots; a ped the guest owns (a cop chasing it) shoots and hits for real here, or its cops could
	// not hurt the guest
	if(guest.guestActive && attacker){
		MirrorPed *m = FindMirrorPed(attacker);
		if(m && !m->owned) return true;
	}
	// the host's copy of a ped the guest owns: its shots are shown (ShowPedShots), the guest's game decides them
	if(isHost && attacker && FindOwnedPed(attacker)) return true;
	return IsProxy(attacker) && !host.applyingHit;
}

void
CCoop::HostLoadedGame(int mode)
{
	if(off) SetOff(false);
	hostLoaded = mode;
}

void
CCoop::MenuStart(int mode)
{
	// menuMode at once, not at the new game's CCoop::Init: the story's first commands run before the first frame
	// (the hold must catch the main script's CREATE_PLAYER on VC, where it is its very first command)
	if(off) SetOff(false);
	menuMode = mode;
	menuPending = mode;
	FrontEndMenuManager.DoSettingsBeforeStartingAGame();
}

void
CCoop::SetOff(bool v)
{
	if(v && coopState != COOP_READY) Disconnect();
	off = v;
	CoopIniWrite("ui", "coop", v ? "off" : "on");
	hudOffAt = v ? 1 : 0;	// counted from the first frame drawn after the menu closes
	hudReadyAt = 0;	// switched on: the READY panel shows its keys again, from its first drawn frame
	printf("[COOP] co-op switched %s by the player\n", v ? "off" : "on");
}

// a linked guest runs at the host's frame rate (FramerateLock): its row shows that one and cannot change it
static bool
FpsIsHosts(void)
{
	return !isHost && coopState == COOP_LINKED;
}

const char *
CCoop::FpsMenuText(void)
{
	int fps = FpsIsHosts() && remote.hostFps ? remote.hostFps : CoopFps();
	return fps == COOP_FPS_HIGH ? "FRAME RATE: 60" : "FRAME RATE: 30";
}

void
CCoop::FpsMenuNext(void)
{
	if(FpsIsHosts()){
		Say("THE HOST SETS THE FRAME RATE.");
		return;
	}
	fpsSetting = !fpsSetting;
	CoopIniWrite("coop", "fps", fpsSetting ? "60" : "30");
	printf("[COOP] menu: FRAME RATE %d\n", CoopFps());
}

bool CCoop::HoldMode(void) { return menuMode != 0 && !holdReleased; }

bool
CCoop::HoldScript(void *script)
{
	if(!HoldMode()) return false;
	heldScript = (CRunningScript*)script;
	return true;
}

bool
CCoop::IsQuiet(void)
{
	if(HoldMode()) return true;	// nobody spawns while we wait for the friend
	// the environment's COOP_QUIET, read once: it does not change in a process
	static int q = -1;
	if(q < 0) q = quietEnv != nil && strcmp(quietEnv, "0") != 0;
	return q != 0;
}

static bool cmpSeen, cmpRaw;

bool CCoop::IsHostLinked(void) { return isHost && coopState == COOP_LINKED && host.sensor && haveRemote; }

void CCoop::CompareBegin(void) {
	cmpSeen = false;
	cmpRaw = false;
}

void CCoop::NoteCompare(bool raw) {
	cmpSeen = true;
	cmpRaw = raw;
}

bool CCoop::GuestCheckFailed(void) { return cmpSeen && !cmpRaw; }

bool CCoop::GuestCheckPassed(void) { return cmpSeen && cmpRaw; }

bool
CCoop::SensorSwap(bool on)
{
	if(!on){
		PlayerPop();
		if(coopAudit && cmpRaw){	// every frame while a script waits on the guest: say it once a second, with the count
			static uint32 lastSaid;
			static int held;
			held++;
			if(CoopEvery(lastSaid, 1000)){
				printf("[COOP] script check satisfied by the guest (%d times)\n", held);
				held = 0;
			}
		}
		return true;
	}
	if(!IsHostLinked()) return false;
	PlayerPush(host.sensor, PS_PED);
	return true;
}

bool
CCoop::IsGuest(void)
{
	return guest.guestActive && coopState == COOP_LINKED;
}

// linked, and both players are in the world: the host has the guest's state, the guest has entered the host's world
bool
BothInWorld(void)
{
	return coopState == COOP_LINKED && (isHost ? haveRemote : guest.guestActive);
}

// a spot beside the host, clear of its model: arriving inside it makes the camera clip through the host and flash
CVector
BesideHost(void)
{
	float h = remote.heading;
	// the host sits in a car: beside it is in the car's way (a script driving it would throw the guest), so the nearest pavement 5-30 m off
	if(remote.vehModel >= 0){
		CVector car(remote.x, remote.y, remote.z);
		int n = ThePaths.FindNodeClosestToCoors(car + CVector(Cos(h), Sin(h), 0.0f)*-COOP_BESIDE_BEHIND_M, PATH_PED, COOP_BESIDE_PAVEMENT_M);
		if(n >= 0){
			CVector p = ThePaths.m_pathNodes[n].GetPosition();
			if((CVector2D(p) - CVector2D(car)).MagnitudeSqr() > COOP_BESIDE_MIN_M*COOP_BESIDE_MIN_M){
				printf("[COOP] the host sits in a car: the guest goes to the pavement %.0f m off\n",
					(CVector2D(p) - CVector2D(car)).Magnitude());
				// more guests: next to each other along the car, not in one spot
				int num = CoopGuestNum();
				if(num > 2) p += CVector(-Sin(h), Cos(h), 0.0f)*(num == 3 ? 1.3f : -1.3f);
				return p + CVector(0.0f, 0.0f, 1.0f);
			}
		}
	}
	CVector right(Cos(h), Sin(h), 0.0f), back(Sin(h), -Cos(h), 0.0f), up(0.0f, 0.0f, 0.8f), at(remote.x, remote.y, remote.z);
	CVector spot = at + right*3.0f + back*1.0f + up;
	int num = CoopGuestNum();
	if(num <= 2) return spot;
	// the third player on the host's other side, the fourth behind it; a wall between: a step from the second player's spot
	CVector to = num == 3 ? at - right*3.0f + back*1.0f + up : at + back*3.0f + up;
	if(CWorld::GetIsLineOfSightClear(at + up, to, true, false, false, true, false, false, false)) return to;
	return spot + back*(num == 3 ? 1.2f : -1.2f);
}
// the ped is set down beside the host (the ground around it loaded first); returns the spot
CVector
TeleportBesideHost(CPed *p)
{
	CVector to = BesideHost();
	CStreaming::LoadScene(to);
	p->Teleport(to);
	return to;
}

// guest, entering: the local story's blips, cutscene, intro and camera dropped, the player's controls given back
static void
DropLocalStory(void)
{
	// the guest's own story ran before it linked and left its script blips (every garage / safehouse icon): the host's list is the only truth now
	for(int i = 0; i < NUMRADARBLIPS; i++)
		if(CRadar::ms_RadarTrace[i].m_bInUse)
			CRadar::ClearBlip((CRadar::ms_RadarTrace[i].m_BlipIndex << 16) | i);
	if(CCutsceneMgr::IsRunning())
		CCutsceneMgr::FinishCutscene();
	if(CCutsceneMgr::HasLoaded())	// the local story's cutscene data would be left behind: the script that clears it no longer runs
		CCutsceneMgr::DeleteCutsceneData();
	// the local intro's clear never comes once the script stops: the camera would stay under its control (black screen)
	if(CCutsceneMgr::IsRunning()) CCutsceneMgr::ForceStop();
	// else the island/level never updates again (CCollision::Update bails out) and the new area stays empty
	CCutsceneMgr::StopCutsceneProcessing();
	TheCamera.Restore();
	TheCamera.RestoreWithJumpCut();
	if(CGame::playingIntro){	// what the script does when the intro ends
		CGame::playingIntro = false;
		DMAudio.ChangeMusicMode(MUSICMODE_GAME);
		GameIntroEnded();
	}
	TheCamera.SetWideScreenOff();
	TheCamera.SetFadeColour(0, 0, 0);
	TheCamera.Fade(0.0f, FADE_IN);
	CPad::GetPad(0)->DisablePlayerControls = PLAYERCONTROL_ENABLED;
	CWorld::Players[0].MakePlayerSafe(false);
}

// guest, entering: the script hides and freezes the player during the intro (and leaves it proof and ignored by the police): all undone
static void
UnfreezeOwnPlayer(CPed *me)
{
	me->bIsVisible = true;
	me->bUsesCollision = true;
	me->bIsStatic = false;
	((CPlayerPed*)me)->m_bCanBeDamaged = true;	// the stopped script had left the player invulnerable and proof against everything
	me->bBulletProof = me->bMeleeProof = me->bExplosionProof = me->bFireProof = me->bCollisionProof = false;
	// nor ignored by the police: the cops the guest owns arrest by its player's wanted level, and a police-ignore its own stopped
	// script had set (the intro does) leaves them blind to it for good
	if(CWanted *w = ((CPlayerPed*)me)->m_pWanted){
		w->m_bIgnoredByCops = w->m_bIgnoredByEveryone = false;
	}
}

// guest, entering: this game's own mission (it joined from inside one): its peds and cars go below, so it is dropped here, or it runs on with dead handles
static void
DropOwnMissionScript(void)
{
	int dropped = 0;
	for(CRunningScript *s = CTheScripts::pActiveScripts; s;){
		CRunningScript *nx = s->GetNext();
		if(CoopMissionIp(s->m_nIp)){
			printf("[COOP] joining: this game's own mission script %.8s dropped\n", s->m_abScriptName);
			s->RemoveScriptFromList(&CTheScripts::pActiveScripts);
			s->AddScriptToList(&CTheScripts::pIdleScripts);
			dropped++;
		}
		s = nx;
	}
	if(dropped || CTheScripts::bAlreadyRunningAMissionScript){
		CTheScripts::MissionCleanUp.Process();
		CTheScripts::bAlreadyRunningAMissionScript = false;
		if(CTheScripts::OnAMissionFlag) *(int32*)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = 0;
	}
}

// guest, entering: a passenger of its own world's car (the intro's, its dropped script drove it): only a car the guest drives goes to the host
// (PlaceGuestCar), so the host never saw this one: out of it, on foot beside the host
static void
EjectOwnCarPassenger(CPed *me)
{
	if(me && me->bInVehicle && me->m_pMyVehicle && me->m_pMyVehicle->pDriver != me){
		CVehicle *own = me->m_pMyVehicle;
		printf("[COOP] the guest enters the host's world as a passenger of its own game's %s: out of it, the car is gone\n",
			CModelInfo::GetModelInfo(own->GetModelIndex())->GetModelName());
		SeatRemove(own, me);
		me->bUsesCollision = true;
		me->SetPedState(COOP_PED_IDLE);
		me->SetMoveSpeed(0.0f, 0.0f, 0.0f);
		me->RemoveInCarAnims();
		if(me->m_pVehicleAnim) me->m_pVehicleAnim->blendDelta = -1000.0f;
		me->m_pVehicleAnim = nil;
		CAnimManager::BlendAnimation(me->GetClump(), me->m_animGroup, COOP_ANIM_IDLE, 100.0f);
	}
}

// guest, entering: its own world's vehicles gone (not the one it drives, trains, planes), the mirror tables and its own fires cleared
static void
ClearOwnWorld(void)
{
	ForEachVehicle([&](CVehicle *v){
		// trains and planes are this game's own copies (they run on the shared clock)
		if(v != FindPlayerVehicle() && !v->IsTrain() && !v->IsPlane()) DeleteVehicle(v);
	});
	memset((void*)guest.mirrorPeds, 0, sizeof(guest.mirrorPeds));
	memset((void*)guest.mirrorVehs, 0, sizeof(guest.mirrorVehs));
	// the guest's own script made its own fires; only the host's count (its props stay: cranes, garages and the like point at them)
	for(int i = 0; i < NUM_FIRES; i++)
		if(gFireManager.m_aFires[i].m_bIsOngoing && !gFireManager.m_aFires[i].m_pEntity) gFireManager.m_aFires[i].Extinguish();
	memset((void*)guest.mirrorObjs, 0, sizeof(guest.mirrorObjs));
	memset(guest.mirrorFires, 0, sizeof(guest.mirrorFires));
}

// guest, entering: dead, dying or busted in its own world (or mid the wasted fade): the engine would finish that death at the host's hospital once placed here
static void
ReviveIfDead(CPed *me)
{
	if(me && (me->DyingOrDead() || me->m_nPedState == COOP_PED_ARRESTED || CWorld::Players[0].m_WBState != WBSTATE_PLAYING)){
		printf("[COOP] the guest enters the host's world %s (state %d, WB %d): alive again beside the host\n",
			me->DyingOrDead() ? "dead" : me->m_nPedState == COOP_PED_ARRESTED ? "busted" : "between death and restart",
			me->m_nPedState, CWorld::Players[0].m_WBState);
		CWorld::Players[0].m_WBState = WBSTATE_PLAYING;
		CGameLogic::RestorePlayerStuffDuringResurrection((CPlayerPed*)me, haveRemote ? BesideHost() : me->GetPosition(), 0.0f);
	}
}

// guest, entering: set down beside the host, at rest
static void
PlaceBesideHost(CPed *me)
{
	if(haveRemote && me){
		CVector to = TeleportBesideHost(me);
		me->SetMoveSpeed(0.0f, 0.0f, 0.0f);	// a guest set down from a seat or a fall kept its speed and could take fall damage on arrival
		printf("[COOP] guest placed %.1f m from the host\n", (to - CVector(remote.x, remote.y, remote.z)).Magnitude2D());
	}
}

// guest, entering: the per-link state reset, the guest active from this frame, the shared wallet's count started
static void
ResetGuestLink(void)
{
	guest.lastCtrlLock = -1;
	guest.desyncSince = 0;
	guest.lastWB = WBSTATE_PLAYING;
	guest.carDmgVeh = -2;	// the host's car-damage total: the first one seen is a baseline
	memset(&guest.link, 0, sizeof(guest.link));
	GameResetGuestLink();
	guest.guestActive = true;
	guest.enteredAt = NowMs();
	enteredFrame = frames;
	// shared wallet: start counting local changes from here, the balance arrives with the next packet
	guest.moneyShown = CWorld::Players[0].m_nMoney;
	guest.moneyDelta = 0;
	guest.moneyEpoch = NowMs() | 1;	// a new count: the host adopts it instead of applying the difference to the old one
}

// guest: leave the local story behind and join the host's world
static void
GuestEnter(void)
{
	DropLocalStory();
	CPed *me = FindPlayerPed();
	if(me) UnfreezeOwnPlayer(me);	// the script hides and freezes the player during the intro
	DropOwnMissionScript();
	// the host's script replays its own never-tired, jail-free and free-health flags here: this game's go back at link loss
	if(!guest.ownFlagsKept){
		CPlayerInfo &pi = CWorld::Players[CWorld::PlayerInFocus];
		guest.ownSprint = pi.m_bInfiniteSprint;
		guest.ownJailFree = pi.m_bGetOutOfJailFree;
		guest.ownHospitalFree = pi.m_bGetOutOfHospitalFree;
		guest.ownFlagsKept = true;
	}
	ForEachPed([&](CPed *p){
		if(p != me && p != proxy) CPopulation::RemovePed(p);
	});
	EjectOwnCarPassenger(me);
	ClearOwnWorld();
	ReviveIfDead(me);
	PlaceBesideHost(me);
	LoadGuestProfile();
	ResetGuestLink();
	printf("[COOP] guest entered host world\n");
}


// first private IPv4 address of this machine: what a friend on the same network types into coop.txt
static const char*
LocalAddress(void)
{
	static char addr[64];
	if(addr[0]) return addr;
	strcpy(addr, "?");
	uint32_t ips[16];
	int n = CoopLocalIPv4(ips, 16);
	for(int i = 0; i < n; i++){
		char buf[64];
		in_addr a;
		a.s_addr = ips[i];
		inet_ntop(AF_INET, &a, buf, sizeof(buf));
		int b2 = !strncmp(buf, "172.", 4) ? atoi(buf + 4) : -1;
		// the private ranges (172.16/12, not every 172.)
		if(!strncmp(buf, "192.168.", 8) || !strncmp(buf, "10.", 3) || (b2 >= 16 && b2 <= 31)){
			strcpy(addr, buf);
			break;
		}
		if(addr[0] == '?') strcpy(addr, buf);
	}
	return addr;
}

// an address as the waiting screens show it: itself after F7, else every character but the separators starred
static const char*
ShownAddress(const char *a, char *out, size_t n)
{
	if(addrShown) return a;
	size_t i = 0;
	for(; a[i] && i < n - 1; i++) out[i] = (a[i] == '.' || a[i] == ':') ? a[i] : '*';
	out[i] = 0;
	return out;
}

// the address box's text as shown: the saved address untouched so far is a label while the addresses are hidden, itself after F7
static const char*
EntryShown(char *out, size_t n)
{
	if(entryHidden && !addrShown) return "(SAVED, HIDDEN)";
	return ShownAddress(entryText, out, n);
}

// a status line (the router's) as shown: its dotted numbers starred until F7
static const char*
ShownStatus(const char *s, char *out, size_t n)
{
	size_t i = 0;
	for(; s[i] && i < n - 1; i++){
		bool inIp = false;	// a digit of a run of digits and dots holding a dot
		if(!addrShown && s[i] >= '0' && s[i] <= '9'){
			size_t b = i, e = i;
			while(b > 0 && ((s[b-1] >= '0' && s[b-1] <= '9') || s[b-1] == '.')) b--;
			while((s[e] >= '0' && s[e] <= '9') || s[e] == '.') e++;
			for(size_t k = b; k < e; k++) if(s[k] == '.') inIp = true;
		}
		out[i] = inIp ? '*' : s[i];
	}
	out[i] = 0;
	return out;
}

// the line that shows an address on a waiting screen or in the bottom left, logged as it changes (starred until F7)
static void
LogShownLine(const char *line)
{
	if(!strcmp(shownLine, line)) return;
	snprintf(shownLine, sizeof(shownLine), "%s", line);
	char logged[sizeof(shownLine)];
	snprintf(logged, sizeof(logged), "%s", line);
	CoopInviteStar(logged);	// the code is the host's address and key: never in a log, F7 or not
	printf("[COOP] address line: %s\n", logged);
}

// the host's invite code as the waiting screens show it: itself after F7, else starred; "" while hosting on the network only
static const char*
ShownInvite(char *out, size_t n)
{
	if(!NatInviteKey()[0]) return "";
	char code[COOP_INVITE_LEN + 1];
	if(!NatInviteText(code, sizeof(code))) return "CODE: ASKING FOR THE PUBLIC ADDRESS...";
	if(!addrShown) CoopInviteStar(code);
	snprintf(out, n, "CODE %s", code);
	return out;
}

#define COOP_HUD_LINE 320	// one HUD line's text

// a line as the co-op screens draw it: a starred character (a hidden address or code) as COOP_HUD_MASK, the HUD fonts have no '*'
static void
HudWide(const char *text, wchar *out, size_t n)
{
	char masked[200];
	size_t i = 0;
	for(; text[i] && i < sizeof(masked) - 1 && i < n - 1; i++) masked[i] = text[i] == '*' ? COOP_HUD_MASK : text[i];
	masked[i] = 0;
	AsciiToUnicode(masked, out);
}

// the typing cursor after a line that ends at x (the fonts' '_' is a raised mark): a bar the height of the line's capitals
static void
DrawCursor(float x, float y, float h)
{
	CSprite2d::DrawRect(CRect(x + SCREEN_SCALE_X(1.5f), y + SCREEN_SCALE_Y(1.0f), x + SCREEN_SCALE_X(3.0f), y + SCREEN_SCALE_Y(h)),
		CRGBA(255, 255, 255, 235));
}

// the co-op panel (the radar has the bottom left): a dark box sized to its widest line, in the bottom right above COOP_PANEL_LIFT (the
// game's centre messages). Its first line: the state's tag, dark on a box of the state's colour, then the headline; then the line that
// matters (a code, an address) large, the cursor after it while typing; then up to three small lines (keys, notes). nil: no line
static void
DrawPanel(const char *tag, CRGBA colour, const char *head, const char *big, bool cursor, const char *s0, const char *s1, const char *s2)
{
	static wchar wb[6][200];	// style-ok: function-static, the font keeps the pointer until the frame is drawn
	const float pad = 7.0f, margin = 12.0f, tagPad = 3.0f, gap = 6.0f;	// in the HUD's 640x448 units
	const float hHead = 16.0f, hBig = 22.0f, hSmall = 13.0f;
	const char *small[3] = { s0, s1, s2 };
	HudFontPlain();
	CFont::SetCentreOff();
	CFont::SetFontStyle(COOP_HUD_FONT);
	// the lines measured at their own scale: the box takes the widest
	auto measure = [](const char *text, wchar *w, float sx, float sy){
		HudWide(text, w, 200);
		CFont::SetScale(SCREEN_SCALE_X(sx), SCREEN_SCALE_Y(sy));
		return CFont::GetStringWidth(w, true);
	};
	float tagW = measure(tag, wb[0], 0.4f, 0.85f);
	float width = tagW + SCREEN_SCALE_X(tagPad * 2);
	if(head) width += SCREEN_SCALE_X(gap) + measure(head, wb[1], 0.4f, 0.85f);
	float bigW = big ? measure(big, wb[2], 0.55f, 1.15f) : 0.0f;
	width = Max(width, bigW + (cursor ? SCREEN_SCALE_X(4.0f) : 0.0f));
	float h = pad * 2 + hHead + (big ? hBig : 0);
	for(int i = 0; i < 3; i++){
		if(!small[i]) continue;
		width = Max(width, measure(small[i], wb[3 + i], 0.36f, 0.75f));
		h += hSmall;
	}
	float right = SCREEN_WIDTH - SCREEN_SCALE_X(margin), bottom = SCREEN_HEIGHT - SCREEN_SCALE_Y(margin + COOP_PANEL_LIFT);
	float x = right - width - SCREEN_SCALE_X(pad * 2), y = bottom - SCREEN_SCALE_Y(h);
	CSprite2d::DrawRect(CRect(x, y, right, bottom), CRGBA(8, 9, 14, 210));
	x += SCREEN_SCALE_X(pad);
	y += SCREEN_SCALE_Y(pad);
	CSprite2d::DrawRect(CRect(x, y - SCREEN_SCALE_Y(1.0f), x + tagW + SCREEN_SCALE_X(tagPad * 2), y + SCREEN_SCALE_Y(hHead - 3.0f)), colour);
	CFont::SetScale(SCREEN_SCALE_X(0.4f), SCREEN_SCALE_Y(0.85f));
	CFont::SetColor(CRGBA(12, 12, 18, 255));
	CFont::PrintString(x + SCREEN_SCALE_X(tagPad), y, wb[0]);
	CFont::SetColor(CRGBA(255, 255, 255, 240));
	if(head) CFont::PrintString(x + tagW + SCREEN_SCALE_X(tagPad * 2 + gap), y, wb[1]);
	y += SCREEN_SCALE_Y(hHead);
	if(big){
		CFont::SetScale(SCREEN_SCALE_X(0.55f), SCREEN_SCALE_Y(1.15f));
		CFont::PrintString(x, y, wb[2]);
		if(cursor) DrawCursor(x + bigW, y, 16.0f);
		y += SCREEN_SCALE_Y(hBig);
	}
	CFont::SetScale(SCREEN_SCALE_X(0.36f), SCREEN_SCALE_Y(0.75f));
	for(int i = 0; i < 3; i++){
		if(!small[i]) continue;
		CFont::PrintString(x, y, wb[3 + i]);
		y += SCREEN_SCALE_Y(hSmall);
	}
}

// the panel's tag colours, by state
static const CRGBA tagCoop(190, 140, 245, 255), tagHost(120, 170, 250, 255), tagJoin(245, 205, 90, 255), tagLinked(120, 215, 130, 255),
	tagOff(175, 175, 180, 255);

// the world is on screen as itself: no cutscene, no letterbox, not faded
bool
HudWorldShown(void)
{
	return !CCutsceneMgr::IsRunning() && !TheCamera.m_WideScreenOn && !TheCamera.m_bFading && TheCamera.m_fFLOATingFade < 1.0f;
}

// ... and no big message (a mission title) over the panel's corner (the READY panel's 15 s count from such a frame)
static bool
HudClearView(void)
{
	if(!HudWorldShown()) return false;
	uint32 now = CTimer::GetTimeInMilliseconds();
	for(int i = 0; i < NUMBIGMESSAGES; i++){
		tMessage &m = CMessages::BIGMessages[i].m_Stack[0];
		if(m.m_pText && (int32)(m.m_nTime - (now - m.m_nStartTime)) > 0) return false;
	}
	return true;
}

// the co-op panel while setting up the link
void
CCoop::DrawHud(void)
{
	// this game's coopState last frame and when it became READY (process-wide like coopState: the HUD of this game, not of a link)
	static int lastState = -1;
	if(lastState != coopState){
		if(coopState == COOP_READY) hudReadyAt = 0;	// counted from the panel's first drawn frame
		if(coopState == COOP_JOINING) hudJoiningAt = NowMs();
		if(coopState == COOP_LINKED) hudLinkedAt = NowMs();
	}
	lastState = coopState;
	if(FrontEndMenuManager.m_bMenuActive || CCutsceneMgr::IsRunning()) return;
	DrawChat();
	if((HoldMode() || hostWait) && !FriendIn()){	// waiting screen: the world behind it is not ready
		CSprite2d::DrawRect(CRect(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT), CRGBA(0, 0, 0, 255));
		char l1[160], l2[160], l3[160], l4[160], ma[COOP_HOST_NAME], mu[160], mc[80];
		l3[0] = 0;
		bool cursor = false;
		const char *toggle = addrShown ? "F7 = HIDE ADDRESS" : "F7 = SHOW ADDRESS";
		if(menuMode == 3){
			snprintf(l1, sizeof(l1), "CO-OP: JOINING A FRIEND'S NEW GAME");
			if(coopState == COOP_ENTERING){
				snprintf(l2, sizeof(l2), "HOST'S CODE OR ADDRESS: %s", EntryShown(ma, sizeof(ma)));
				cursor = true;
			}else if(coopState == COOP_JOINING) snprintf(l2, sizeof(l2), "CONNECTING TO %s...", ShownAddress(joinText, ma, sizeof(ma)));
			else snprintf(l2, sizeof(l2), "...");
			if(coopState == COOP_JOINING) snprintf(l4, sizeof(l4), "F8 = CANCEL, PLAY ALONE   %s", toggle);
			else snprintf(l4, sizeof(l4), "ENTER = CONNECT   ESC = PLAY ALONE   CTRL+V = PASTE   %s", toggle);
			LogShownLine(l2);
		}else{
			const char *up = ShownStatus(CoopUpnpStatus(), mu, sizeof(mu));
			const char *lan = ShownAddress(LocalAddress(), ma, sizeof(ma));
			const char *code = ShownInvite(mc, sizeof(mc));
			const char *keySet = CCoop::key[0] ? "   KEY SET (FRIEND ADDS /KEY)" : "";
			snprintf(l1, sizeof(l1), "CO-OP: WAITING FOR YOUR FRIEND TO JOIN");
			if(code[0]){
				snprintf(l2, sizeof(l2), "%s", code);
				snprintf(l3, sizeof(l3), "LAN %s%s", lan, keySet);
			}else{
				snprintf(l2, sizeof(l2), "%s %s", up[0] ? "LAN" : "ADDRESS", lan);
				snprintf(l3, sizeof(l3), "%s%s", up, keySet);
			}
			snprintf(l4, sizeof(l4), "%sENTER = START WITHOUT THEM   %s", code[0] ? "CTRL+C = COPY CODE   " : "", toggle);
			char logged[sizeof(l2) + sizeof(l3) + 4];
			snprintf(logged, sizeof(logged), "%s | %s", l2, l3);
			LogShownLine(logged);
		}
		static wchar wb[160];
		HudFontPlain();
		CFont::SetCentreOn();
		CFont::SetCentreSize(SCREEN_WIDTH);
		CFont::SetFontStyle(COOP_HUD_FONT);
		CFont::SetColor(CRGBA(255, 255, 255, 235));
		const char *lines[4] = { l1, l2, l3, l4 };
		float ys[4] = { 0.36f, 0.46f, 0.54f, 0.62f };
		float sc[4] = { 1.0f, 0.9f, 0.6f, 0.6f };
		for(int i = 0; i < 4; i++){
			if(!lines[i][0]) continue;
			HudWide(lines[i], wb, 160);
			// a line wider than the screen's nine tenths is drawn smaller: one line, never wrapped
			float s = sc[i];
			CFont::SetScale(SCREEN_SCALE_X(s*0.7f), SCREEN_SCALE_Y(s));
			float w = CFont::GetStringWidth(wb, true);
			if(w > SCREEN_WIDTH*0.9f){
				s *= SCREEN_WIDTH*0.9f / w;
				w = SCREEN_WIDTH*0.9f;
				CFont::SetScale(SCREEN_SCALE_X(s*0.7f), SCREEN_SCALE_Y(s));
			}
			CFont::PrintString(SCREEN_WIDTH/2, SCREEN_HEIGHT*ys[i], wb);
			if(i == 1 && cursor) DrawCursor(SCREEN_WIDTH/2 + w/2, SCREEN_HEIGHT*ys[i], 15.0f*s);
		}
		CFont::SetCentreOff();
		return;
	}
	char text[COOP_HUD_LINE], ma[COOP_HOST_NAME], mu[160];
	uint32 now = NowMs();
	if(CCoop::off){
		if(hudOffAt == 1){
			if(!HudClearView()) return;
			hudOffAt = now | 2;
		}
		if(CoopWithin(now, hudOffAt, 5000)) DrawPanel("CO-OP OFF", tagOff, nil, nil, false, "TO TURN IT ON: PAUSE MENU, CO-OP, GAME", nil, nil);
		return;
	}
	char big[COOP_HOST_NAME + 16], small[200], keys[160];
	const char *show = addrShown ? "~h~F7~w~ HIDE ADDRESS" : "~h~F7~w~ SHOW ADDRESS";
	const char *onScreen = addrShown ? "~y~THE ADDRESS IS ON SCREEN" : nil;
	switch(coopState){
	case COOP_READY:
			if(!HudClearView()) return;	// the 15 s are for a player who can see them
		if(!hudReadyAt) hudReadyAt = now | 1;
		if(CoopLongAgo(now, hudReadyAt, 15000)) return;	// a reminder after a load, not a fixture
		snprintf(keys, sizeof(keys), "~h~%s~w~ HOST   ~h~%s~w~ JOIN   ~h~%s~w~ HOST ONLINE", CCoop::KeyName(0), CCoop::KeyName(1),
			CCoop::KeyName(2));
		DrawPanel("CO-OP", tagCoop, nil, nil, false, keys, "TO HIDE CO-OP: PAUSE MENU, CO-OP, GAME", nil);
		return;
	case COOP_ENTERING:
		snprintf(big, sizeof(big), "%s", EntryShown(ma, sizeof(ma)));
		snprintf(keys, sizeof(keys), "~h~ENTER~w~ JOIN   ~h~CTRL+%s~w~ PASTE   ~h~ESC~w~ CANCEL", CCoop::KeyName(3));
		LogShownLine(big);
		DrawPanel("JOIN", tagJoin, "HOST'S CODE OR ADDRESS", big, true, keys, show, onScreen);
		return;
	case COOP_HOSTING:{
		const char *up = ShownStatus(CoopUpnpStatus(), mu, sizeof(mu));
		const char *lan = ShownAddress(LocalAddress(), ma, sizeof(ma));
		const char *keySet = CCoop::key[0] ? "KEY SET: YOUR FRIEND ADDS /KEY" : nil;
		char code[COOP_INVITE_LEN + 1];
		if(NatInviteKey()[0]){	// online: the invite code is the line that matters
			if(NatInviteText(code, sizeof(code))){
				if(!addrShown) CoopInviteStar(code);
				snprintf(big, sizeof(big), "CODE %s", code);
			}else snprintf(big, sizeof(big), "CODE: ASKING...");
			snprintf(small, sizeof(small), "LAN %s", lan);
			snprintf(keys, sizeof(keys), "~h~CTRL+C~w~ COPY CODE   %s", show);
		}else if(up[0]){
			snprintf(big, sizeof(big), "LAN %s", lan);
			snprintf(small, sizeof(small), "%s", up);
			snprintf(keys, sizeof(keys), "%s", show);
		}else{
			snprintf(big, sizeof(big), "LAN %s", lan);
			snprintf(small, sizeof(small), "A FRIEND ON YOUR NETWORK JOINS THIS");
			snprintf(keys, sizeof(keys), "~h~%s~w~ HOST ONLINE   %s", CCoop::KeyName(2), show);
		}
		char logged[sizeof(big) + sizeof(small) + 4];
		snprintf(logged, sizeof(logged), "%s | %s", big, small);
		LogShownLine(logged);
		DrawPanel("HOSTING", tagHost, "WAITING FOR YOUR FRIEND", big, false, keys, small, keySet ? keySet : onScreen);
		return;
	}
	case COOP_JOINING:{
		char head[48];
		snprintf(head, sizeof(head), "CONNECTING... %u S", hudJoiningAt ? (unsigned)(CoopElapsed(now, hudJoiningAt) / 1000) : 0u);
		snprintf(big, sizeof(big), "%s", ShownAddress(joinText, ma, sizeof(ma)));
		snprintf(keys, sizeof(keys), "~h~F8~w~ CANCEL   ~h~%s~w~ OTHER ADDRESS", CCoop::KeyName(1));
		LogShownLine(big);
		DrawPanel("JOINING", tagJoin, head, big, false, keys, show, onScreen);
		return;
	}
	case COOP_LINKED:
		DrawPlayerTag();
		if(CoopWithin(now, hudLinkedAt, 5000)) DrawPanel("LINKED", tagLinked, "PLAYING CO-OP WITH YOUR FRIEND", nil, false, nil, nil, nil);
		return;
	default:
		return;
	}
}

// the other player on the radar: their avatar on foot, the vehicle they are in otherwise
int friendBlip = -1;

// The other player on the radar: an entity blip of its own colour (PlayerColour, a raw RGBA no script uses) that the engine places and
// keeps on the radar's edge, drawn as the player arrow turned to that player's heading (CCoop::RadarTrace, from the radar's dot draw):
// a direction arrow, not a dot
static void
UpdateFriendBlip(void)
{
	int wantKind = 0, wantHandle = -1;
	if(coopState == COOP_LINKED && (!isHost ? guest.guestActive : true)){
		CVehicle *tv = nil;
		if(isHost){
			tv = GuestCar();
		}else if(haveRemote && remote.vehModel >= 0 && otherClaim >= 0){
			MirrorVeh *mv = FindMirrorVehById(otherClaim);
			if(mv) tv = mv->veh;
		}
		if(tv){
			wantKind = BLIP_CAR;
			wantHandle = CPools::GetVehicleRef(tv);
		}
		else if(proxy && !proxy->bInVehicle){
			wantKind = BLIP_CHAR;
			wantHandle = CPools::GetPedRef(proxy);
		}
	}
	friendBlip = PlayerBlip(isHost ? 2 + CoopMultiCur() : 1, wantKind, wantHandle);
	if(!isHost) PeersFrame();
}

// The friend blip is not saved: a loaded save put it on whatever ped or car reused the handle (a second arrow mid-session, a stray blip
// alone). UpdateFriendBlip makes it again on the next frame.
void
CCoop::BeforeGameSave(void)
{
	PlayerBlipsClear();
	friendBlip = -1;
}

// a radar dot about to be drawn: the other player's (its blip's colour) is drawn as an arrow turned to its heading instead (true: drawn)
bool
CCoop::RadarTrace(float x, float y, uint8 r, uint8 g, uint8 b)
{
	CEntity *e;
	bool told;
	if(!PlayerBlipOf((uint32)r << 24 | g << 16 | b << 8 | 255, e, told)) return false;
	CVector f = e->GetForward();
	float heading = atan2f(-f.x, f.y);
	CVector c = TheCamera.GetForward();
	// as the engine turns the player's own arrow
	float angle = COOP_RADAR_NORTH_UP() ? heading - PI : heading - (PI + atan2f(-c.x, c.y));
	float sx = SCREEN_SCALE_X(8.0f), sy = SCREEN_SCALE_Y(8.0f);
	float px[4], py[4];
	for(int i = 0; i < 4; i++){
		float a = i * HALFPI + angle - PI / 4.0f;
		px[i] = x + sinf(a) * sx;
		py[i] = y + cosf(a) * sy;
	}
	CRadar::CentreSprite.Draw(px[3], py[3], px[2], py[2], px[0], py[0], px[1], py[1], CRGBA(r, g, b, 255));
	if(!told){
		printf("[COOP] radar: a player drawn as an arrow at %.0f,%.0f turned %.0f degrees\n", x, y, RADTODEG(angle));
	}
	return true;
}


bool
CCoop::IsProxy(CEntity *e)
{
	return e && (e == proxy || CoopMultiIsProxy(e));
}

bool
CCoop::IsLinked(void)
{
	return coopState == COOP_LINKED;
}


void
CCoop::LogPlayerObjective(int objective, void *from)
{
	uintptr base = CoopCodeBase();
	CPed *me = FindPlayerPed();
	printf("[COOP] player %s from +0x%lx (state %d, objective %d, in vehicle %d, exit key %d) at wall %u\n",
		objective < 0 ? "SetExitCar" : objective == OBJECTIVE_LEAVE_CAR ? "objective LEAVE_CAR"
			: objective == OBJECTIVE_ENTER_CAR_AS_DRIVER ? "objective ENTER_AS_DRIVER" : "objective ENTER_AS_PASSENGER",
		(unsigned long)((uintptr)from - base), me ? me->m_nPedState : -1, me ? me->m_objective : -1, me ? (int)me->bInVehicle : -1,
		(int)CPad::GetPad(0)->GetExitVehicle(), NowMs());
}

static void
JoinFailed(const char *msg)
{
	Say(msg);
	NatStop();
	menuTried = false;
	coopState = COOP_READY;
}

// an invite code: the host's public address, its port and the session key in one; the code itself is never logged or shown
static void
StartJoinByCode(const CoopInvite &code, uint32 now)
{
	CoopInviteKey(code.secret, CCoop::key, sizeof(CCoop::key));
	char addr[COOP_HOST_NAME];
	CoopFormatIPv4(code.ip, addr, sizeof(addr));
	snprintf(addr + strlen(addr), sizeof(addr) - strlen(addr), ":%u", code.port);
	snprintf(joinText, sizeof(joinText), "%s", "INVITE CODE");
	if(ResolvePeer(addr) != 1 || !Join(now)){
		JoinFailed("COULD NOT OPEN A CONNECTION.");
		return;
	}
	coopState = COOP_JOINING;
	isHost = false;
	NatJoinStart(code, now);
	Say("JOINING CO-OP HOST BY INVITE CODE.");
	printf("[COOP] joining by invite code\n");
}

// "host[:port][/key]": the key is the host's the settings file [CoOp] Key (mixed into the version: without it nothing links)
static void
StartJoinAddress(const char *text, uint32 now)
{
	char addr[COOP_HOST_NAME];
	snprintf(addr, sizeof(addr), "%s", text);
	if(char *k = strchr(addr, '/')){
		snprintf(joinText, sizeof(joinText), "%.*s", (int)(k - addr), addr);	// the key is never shown
		*k++ = 0;
		snprintf(CCoop::key, sizeof(CCoop::key), "%s", k);
		printf("[COOP] session key taken from the address\n");
	}
	if(!strchr(text, '/')) snprintf(joinText, sizeof(joinText), "%s", addr);
	int r = ResolvePeer(addr);
	if(r == 0){
		JoinFailed("COULD NOT FIND THAT ADDRESS.");
		return;
	}
	if(r == 2){	// a name: looked up on a thread, ResolvePoll in Process joins when it is in
		coopState = COOP_JOINING;
		isHost = false;
		printf("[COOP] joining %s (looking the name up)\n", addr);
		return;
	}
	if(Join(now)){
		coopState = COOP_JOINING;
		isHost = false;
		Say("JOINING CO-OP HOST.");
		printf("[COOP] joining %s\n", addr);
	}else
		JoinFailed("COULD NOT OPEN A CONNECTION.");
}

static char ownKey[sizeof(CCoop::key)];	// the key this game had before its first join (StartJoin)
static bool ownKeyKept;

// an invite code, a short code (looked up on the code server: ResolveJoin) or an address
static void
StartJoin(const char *text, uint32 now)
{
	CoopInvite code;
	char plain[COOP_SHORT_CHARS + 1];
	codeLookup = false;
	// each join starts from this game's own key: an invite code's key (or an address's /key) from a join before would else stay and
	// every later join by a plain address is refused as a version mismatch
	if(!ownKeyKept) snprintf(ownKey, sizeof(ownKey), "%s", CCoop::key);
	ownKeyKept = true;
	snprintf(CCoop::key, sizeof(CCoop::key), "%s", ownKey);
	if(CoopInviteDecode(text, &code)){
		StartJoinByCode(code, now);
		return;
	}
	if(!CoopShortRead(text, plain, sizeof(plain))){
		StartJoinAddress(text, now);
		return;
	}
	snprintf(lookupText, sizeof(lookupText), "%s", text);
	snprintf(joinText, sizeof(joinText), "%s", "INVITE CODE");
	codeLookup = true;
	coopState = COOP_JOINING;
	isHost = false;
	NatLookupStart(plain);
	Say("LOOKING UP THE INVITE CODE.");
	printf("[COOP] joining by short invite code: asking the code server\n");
}

// guest: the code server's answer to a short code: the invite code joins; a code it does not know may still be a host name typed
// without a dot
static void
LookupFrame(uint32 now)
{
	CoopInvite code;
	int r = NatLookupPoll(&code);
	if(r == 2) return;
	codeLookup = false;
	if(r == 1){
		printf("[COOP] invite: the code server knew the short code\n");
		StartJoinByCode(code, now);
	}else if(r == 0 && !strchr(lookupText, '-')){
		printf("[COOP] invite: the code server knows no such short code: joining it as a name\n");
		StartJoinAddress(lookupText, now);
	}else{
		printf("[COOP] invite: %s\n", r == 0 ? "the code server knows no such short code" : "no answer from the code server");
		JoinFailed(r == 0 ? "UNKNOWN INVITE CODE." : "COULD NOT REACH THE CODE SERVER.");
	}
}

// aimlock (test builds): an instant-hit shot's target, from the game's shot line
bool CCoop::TestAimPoint(CEntity *shooter, CVector &from, CVector &target) {
	return CoopTest::AimPoint(shooter, from, target);
}

// host, linked, log: a script drives the host's car: where to, once a second (and once, what stands within 6 m when it starts)
static void
LogScriptDrivenHostCar(uint32 now)
{
	if(CVehicle *hv = FindPlayerVehicle()) if(hv->AutoPilot.m_nCarMission != MISSION_NONE){
		static uint32 said;
		static bool listed;
		if(!listed){	// once, the moment a script starts driving it: what stands within 6 m
			listed = true;
			CVector c = hv->GetPosition();
			ForEachVehicle([&](CVehicle *o){
				if(o != hv && (o->GetPosition() - c).Magnitude() < 6.0f)
					printf("[COOP]   near the host's car: car %s at %.1f %.1f %.1f, collision %d, status %d, mirror/guest %d\n",
						CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName(),
						o->GetPosition().x,
						o->GetPosition().y,
						o->GetPosition().z,
						(int)o->bUsesCollision,
						o->GetStatus(),
						(int)CCoop::IsGuestCar(o));
			});
			ForEachPed([&](CPed *o){
				if(!o->bInVehicle && (o->GetPosition() - c).Magnitude() < 6.0f)
					printf("[COOP]   near the host's car: ped %s at %.1f %.1f %.1f, collision %d, avatar %d, stand-in %d\n",
						CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName(),
						o->GetPosition().x,
						o->GetPosition().y,
						o->GetPosition().z,
						(int)o->bUsesCollision,
						o == proxy,
						o == host.sensor);
			});
			for(int i = 0; i < CPools::GetObjectPool()->GetSize(); i++){
				CObject *o = CPools::GetObjectPool()->GetSlot(i);
				if(o && (o->GetPosition() - c).Magnitude() < 6.0f)
					printf("[COOP]   near the host's car: object %s at %.1f %.1f %.1f, collision %d\n",
						CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName(),
						o->GetPosition().x,
						o->GetPosition().y,
						o->GetPosition().z,
						(int)o->bUsesCollision);
			}
		}
		if(CoopEveryAt(now, said, 1000)){
			printf("[COOP] the host's car (%s) driven by mission %d at %.1f %.1f z %.2f heading %.0f, speed %.1f m/s, toward %.1f %.1f, status %d\n",
				CModelInfo::GetModelInfo(hv->GetModelIndex())->GetModelName(), hv->AutoPilot.m_nCarMission, hv->GetPosition().x,
				hv->GetPosition().y, hv->GetPosition().z, RADTODEG(hv->GetForward().Heading()), hv->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S,
				hv->AutoPilot.m_vecDestinationCoors.x, hv->AutoPilot.m_vecDestinationCoors.y, hv->GetStatus());
		}
	}
}

// host, linked, log: what the host's car touches, once per thing (a script-driven car can get stuck on something the guest's side put there)
static void
LogHostCarContacts(uint32 now)
{
	if(CVehicle *hv = FindPlayerVehicle()){
		// lastHit is compared only, with its handle: a freed slot made again holds another entity at the same address
		static CEntity *lastHit;
		static int32 lastSaidRef;
		static uint32 lastAt;
		for(int i = 0; i < hv->m_nCollisionRecords; i++){
			CEntity *e = hv->m_aCollisionRecords[i];
			uint8 kind;
			int32 ref = ColRef(e, &kind);
			if(!e || (e->IsBuilding() && !hitBuildingsLog) || (e == lastHit && ref == lastSaidRef && (lastAt && (int32)(now - lastAt) < 2000)))
				continue;
			lastHit = e;
			lastSaidRef = ref;
			lastAt = now;
			const char *what = e == proxy ? "the guest's avatar" : (e->IsVehicle()
				&& CCoop::IsGuestCar((CVehicle*)e)) ? "the guest's car" : e->IsPed() ? "a ped" : e->IsVehicle() ? "a car" : e->IsObject()
					? "an object" : "something";
			printf("[COOP] the host's car (%s, mission %d, %.1f m/s) touches %s %s at %.1f %.1f %.1f\n",
				CModelInfo::GetModelInfo(hv->GetModelIndex())->GetModelName(), hv->AutoPilot.m_nCarMission,
				hv->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S, what, CModelInfo::GetModelInfo(e->GetModelIndex())->GetModelName(),
				e->GetPosition().x, e->GetPosition().y, e->GetPosition().z);
		}
	}
}

// host, linked, audit: the guest's horn going on or off
static void
AuditGuestHorn(void)
{
	bool horn = haveRemote && (remote.act & COOP_ACT_HORN);
	if(coopAudit && horn != host.link.guestHornOn){
		host.link.guestHornOn = horn;
		printf("[COOP] guest horn %s (in vehicle %d)\n", host.link.guestHornOn ? "on" : "off", host.guestCurVeh);
	}
}

// host, linked: the guest's adrenaline: the shared world slows as for the player (CPlayerPed::ProcessControl), the time scale goes out in the misc
// packet
static void
GuestAdrenalineSlow(void)
{
	// this game set the 1/3 time scale for the guest's adrenaline: kept across links like the engine's time scale it stands for (a
	// link lost while slowed puts it back at the next one)
	static bool slowed;
	bool on = host.guestAdrenalineUntil && (int32)(host.guestAdrenalineUntil - NowMs()) > 0;
	if(on) CTimer::SetTimeScale(1.0f/3);
	else if(slowed && !(FindPlayerPed() && FindPlayerPed()->m_bAdrenalineActive)) CTimer::SetTimeScale(1.0f);
	slowed = on;
}

// host: one of the periodic lists: its clock in host.link, its period and its send
struct TimedSend {
	uint32 *clock;	// host.link's time of the last full send (0: never)
	int32 periodMs;	// a full send this often
	bool between;	// also called each frame in between, with false: the parts that changed go at once
	void (*send)(bool full);
};

// host: what the script drew since the last call is what the guest is sent
static void
TakeScriptDraws(void)
{
	if(!isHost) return;
	if(drawLog){
		static int framesWith, framesAll;
		static uint32 said;
		framesAll++;
		if(numDrawNow) framesWith++;
		if(CoopEvery(said, 1000)){
			printf("[COOP] draw log: %d of %d frames had script draws (last frame %d)\n", framesWith, framesAll, numDrawNow);
			framesWith = framesAll = 0;
		}
	}
	memcpy(drawSent, drawNow, numDrawNow*sizeof(MiscDraw));
	numDrawSent = numDrawNow;
	numDrawNow = 0;
}

// host, linked: the periodic lists in this order, each a full send at its own period from its last one
static void
HostTimedSends(uint32 now)
{
	const TimedSend sends[] = {
		{&host.link.lastCutSend, COOP_CUT_MS, true, SendCut},	// in between: the events made since the last send
		{&host.link.lastMiscSend, COOP_MISC_MS, true, SendMisc},	// in between: the parts whose key changed
		{&host.link.lastTextSend, COOP_TEXT_MS, true, SendText},	// in between: a text that came or went
		{&host.link.lastPickSend, COOP_PICK_MS, true, SendPickups},
		{&host.link.lastFxSend, COOP_FX_MS, true, SendFx},
		{&host.link.lastEditSend, COOP_EDIT_MS, true, SendEdits},
		{&host.link.lastDmgSend, COOP_DMG_MS, true, SendDamage},
		{&host.link.lastWorldSend, COOP_WORLD_MS, true, SendWorld},	// in between: the objects and fires that changed
		{&host.link.lastBrkSend, COOP_BRK_MS, true, SendBreakables},
	};
	TakeScriptDraws();
	for(const TimedSend &s : sends){
		bool due = !*s.clock || CoopElapsed(now, *s.clock) >= s.periodMs;
		if(due) *s.clock = now;
		if(due || s.between) s.send(due);
	}
}

// host, linked, each frame: the guest's car and stand-in (the periodic lists, the state packet and the NPC list go out in PostWorld)
static void
HostLinkedFrame(uint32 now)
{
	// the script hid the player for a cutscene and something other than the scene's end showed it again: both stay hidden from each other
	if(CCoop::playerHidden && !CCutsceneMgr::IsRunning() && FindPlayerPed() && FindPlayerPed()->bIsVisible){
		printf("[COOP] the host's player is shown again (not by the script: a cutscene's end): both players visible\n");
		CCoop::ScriptHidPlayer(false);
	}
	CCoop::RcFrame();
	PendingSeatFrame();
	CCoop::Side2Frame();
	CCoop::ContactHintFrame();
	LogScriptDrivenHostCar(now);
	LogHostCarContacts(now);
	AuditGuestHorn();
	HostGuestCarFrame();
	HostGuestSpawnFrame();
	HostGuestVehicle();
	DeckWatch();
	UpdateSensor();
	CoopTest::HostLinked();
	GuestAdrenalineSlow();
	// the last frame had no world step (paused, a scene loading): its lists go now, the link lives on them
	if(host.link.listsWait) HostTimedSends(now);
	host.link.listsWait = true;
}

// guest, linked, each frame: enter the host world, its locks, then the blocks above in the order they ran inside Process
static void
GuestLinkedFrame(void)
{
	if(!guest.guestActive && haveRemote && FindPlayerPed() && !CCutsceneMgr::IsRunning() && !CGame::playingIntro) GuestEnter();
	if(guest.guestActive){
		GuestMiscFrame();
		GuestProfileFrame();
		CCoop::ContactHintFrame();
	}
	// its garage visits on the host: the control lock while the door is shut (the price comes out of the shared wallet there)
	if(guest.guestActive && haveRemote){
		CPad *pad = CPad::GetPad(0);
		if(remote.guestPadMask & PLAYERCONTROL_GARAGE) pad->SetDisablePlayerControls(PLAYERCONTROL_GARAGE);
		else pad->SetEnablePlayerControls(PLAYERCONTROL_GARAGE);
	}
	GuestDeathAndArrest();
	GuestRespawn();
	GuestFollowHost();
	GuestCarContacts();
	GlideMirrors();
	if(guest.guestActive){
		GlideWorldObjects();
		ExpireMirrors();
	}
	if(guest.guestActive) KineSave();
	if(guest.guestActive) ExpireWorld();
	if(guest.guestActive) ExpireFx();
	GuestCarReport();
	GuestSpawnReport();
	GuestOwnCar();
	CCoop::RcFrame();
	MirrorStatus();
	CoopTest::GuestLinked();
}

// guest: a new game or a loaded save is not the guest's to start while linked: the pause menu's confirm pages for
// both send it back to the pause menu, with a word to disconnect first. The pages before them (the slot list) take another key press,
// so a page opened this frame is caught before it can be confirmed
static void
GuestMenuGuard(void)
{
	if(isHost || !CCoop::IsLinked() || !FrontEndMenuManager.m_bMenuActive) return;
	int page = FrontEndMenuManager.m_nCurrScreen;
	if(page != MENUPAGE_NEW_GAME_RELOAD && page != MENUPAGE_CHOOSE_LOAD_SLOT && page != MENUPAGE_LOAD_SLOT_CONFIRM) return;
	FrontEndMenuManager.m_nCurrScreen = MENUPAGE_PAUSE_MENU;
	FrontEndMenuManager.m_nCurrOption = 0;
	printf("[COOP] guest menu: %s refused while linked, back to the pause menu\n",
		page == MENUPAGE_NEW_GAME_RELOAD ? "new game" : "load game");
	Say("DISCONNECT FROM THE HOST BEFORE STARTING A NEW GAME OR LOADING A SAVE.");
}

// guest: the world it runs is the host's copy, so a game save of it is no save of the story, and a load would end the link from under
// both players. The pause menu's load pages are GuestMenuGuard's; a save point's menu stays shut on the host (OP_ACTIVATE_SAVE_MENU);
// the plugin asks here at the exe's save function and where the menu's load flags are acted on, which other mods reach too
enum { COOP_SAVE_REFUSED_SAY_MS = 3000 };
bool
CCoop::GuestRefusesSave(const char *what, const char *who, bool save)
{
	if(!IsLinked() && save && guestWorldIsHosts){
		if(CoopEvery(coopLink.saveRefusedAt, COOP_SAVE_REFUSED_SAY_MS)){
			printf("[COOP] %s refused: this game still holds the host's world from the co-op link (asked by %s)\n", what, who && who[0] ? who : "unknown");
			Say("CO-OP: THIS GAME STILL HOLDS THE HOST'S WORLD. LOAD A SAVE OR START A NEW GAME BEFORE SAVING.");
		}
		return true;
	}
	if(isHost || !IsLinked()) return false;
	if(CoopEvery(coopLink.saveRefusedAt, COOP_SAVE_REFUSED_SAY_MS)){
		printf("[COOP] guest: %s refused while linked (asked by %s)\n", what, who && who[0] ? who : "unknown");
		Say("CO-OP: THE JOINED PLAYER CANNOT SAVE OR LOAD A GAME. DISCONNECT FROM THE HOST FIRST.");
	}
	return true;
}

// both: the frame's bookkeeping before the link states: menu guard, the guest's draw distance put back, the frame-gap line, counters,
// the host's cutscene centre and the script draws of the last frame
static void
FramePrelude(void)
{
	GuestMenuGuard();
	GameFrameStart();
	// the draw distance is the host's while linked (ApplyMisc): the guest gets its own back after the link
	if(guestLodHeld && !CCoop::IsGuest()){
		CRenderer::ms_lodDistScale = FrontEndMenuManager.m_PrefsLOD;
		guestLodHeld = false;
		printf("[COOP] draw distance back to my own %.2f\n", CRenderer::ms_lodDistScale);
	}
	if(isHost) SwapLeakCheck();
	if(!CoopMultiCur()){
	MissionStartFrame();
	MissionApartFrame();
	}
	// this process's last frame (the frame-gap line spans links and games
	static uint32 lastCall;
	{
		uint32 t = NowMs();
		if(lastCall && CoopElapsed(t, lastCall) > 500) printf("[COOP] frame gap %u ms\n", t - lastCall);
		lastCall = t;
	}
	++frames;
	if(!CoopMultiCur()) CoopTest::RecordFrame();
	{
		char link[256];
		LinkSummary(link, sizeof(link));
		NetStats(MyName(), rttMs, NetTypeName, link);
	}
	// a scripted scene (the script's camera, which the guest copies) counts too: Four Iron's golfers 330 m off were never sent
	cutCenterOn = isHost && (CCutsceneMgr::IsRunning() || !TheCamera.m_bLookingAtPlayer);
	if(cutCenterOn) cutCenter = TheCamera.GetPosition();
	if(coopState != COOP_LINKED) TakeScriptDraws();	// linked: with the lists, after the scripts ran
}

// the .ini's co-op settings, once: at the main menu's first frame where the plugin calls FramerateLock there, else at the first game frame
static void
ReadSettings(void)
{
	static bool once;
	if(once) return;
	once = true;
	char v[8];
	CoopIniString("ui", "coop", "on", v, sizeof(v));
	CCoop::off = !strcmp(v, "off") || !strcmp(v, "OFF") || !strcmp(v, "0");
	CoopIniString("coop", "fps", "30", v, sizeof(v));
	CCoop::fpsSetting = !strcmp(v, "60");
	CoopIniString("coop", "revive", "on", v, sizeof(v));
	CCoop::reviveSetting = !strcmp(v, "on") || !strcmp(v, "ON") || !strcmp(v, "1");
	TagReadSettings();
}

// both: the FRAME RATE setting (30 or 60) holds from the first frame, linked or not; a linked guest runs at the host's instead (the engine's
// physics and animation differ between rates). Co-op switched off leaves an unlinked game its own rate
void
CCoop::FramerateLock(void)
{
	ReadSettings();
	bool linked = coopState == COOP_LINKED;
	int want = 0;
	if(!setFps){
		if(FpsIsHosts() && guest.guestActive && remote.hostFps >= COOP_FPS_LOW) want = remote.hostFps;
		else if(linked || !CCoop::off) want = CCoop::CoopFps();
	}
	static int saidFps;
	static bool saidLinked;
	if(want != saidFps || (want && linked != saidLinked)){
		if(want) printf("[COOP] framerate %d fps%s\n", want, linked ? " while linked" : "");
		else printf("[COOP] framerate back to this game's own setting\n");
	}
	saidFps = want;
	saidLinked = linked;
	CCoop::frameCap = want;
}

// the exe's own limiter (WinMain: a frame when 1000/maxFPS ms have passed) set to the co-op framerate. What was there before (the
// player's setting, or another mod's frame limiter's) is put back when the cap ends or hold is false, so the menu shows, changes and saves
// the player's own limiter setting, not ours. The limiter flag is the game's (a static of the menu manager in one
// game, a member of its instance in the other)
void
CCoop::ApplyFrameCap(int8 &limiter, bool hold)
{
	static int ownFps, ownLimiter = -1;
	int cap = hold ? CCoop::FrameCap() : 0;
	if(cap){
		if(ownLimiter < 0){
			ownLimiter = limiter;
			ownFps = RsGlobal.maxFPS;
		}
		limiter = CoopLimiterFlag(cap);	// beside the widescreen fix the flag is a rate too
		RsGlobal.maxFPS = cap;
	}else if(ownLimiter >= 0){
		limiter = ownLimiter;
		RsGlobal.maxFPS = ownFps;
		ownLimiter = -1;
	}
}

// both: still waiting for a host, the join key opens the address box again for another address. True when it did
static bool
ReopenAddressBox(CPad *pad)
{
	if(coopState == COOP_JOINING && FJust(pad, COOP_KEY_JOIN)){	// still waiting for a host: let the player type another address
		CloseSocket();
		haveRemote = false;
		NatStop();
		snprintf(entryText, sizeof(entryText), "%s", "");
		entryHidden = false;
		coopState = COOP_ENTERING;
		printf("[COOP] address box opened\n");
		return true;
	}
	return false;
}

// guest: no join after all (Esc in the address box, F8 while connecting): back to READY; the co-op new game's held story starts alone
static void
PlayAlone(bool wasConnecting)
{
	if(wasConnecting){
		CloseSocket();
		haveRemote = false;
		autoRejoin = false;
		NatStop();
		printf("[COOP] joining cancelled by the player\n");
	}
	coopState = COOP_READY;
	menuTried = false;
	char t[48];
	if(CCoop::HoldMode()){
		menuMode = 0;
		LeaveHold();
		snprintf(t, sizeof(t), "PLAYING ALONE. %s TO JOIN LATER.", CCoop::KeyName(1));
		Say(t);
	}else if(wasConnecting){
		snprintf(t, sizeof(t), "JOIN CANCELLED. %s TO JOIN AGAIN.", CCoop::KeyName(1));
		Say(t);
	}
}

// both, not linked: F7 shows or hides the waiting screens' addresses; the guest's F8 stops a join still connecting. True when it stopped one
static bool
WaitingKeys(CPad *pad)
{
	if(coopState != COOP_LINKED && pad->GetFJustDown(COOP_KEY_SHOWADDR)){
		addrShown = !addrShown;
		printf("[COOP] addresses %s\n", addrShown ? "shown" : "hidden");
	}
	if(coopState == COOP_JOINING && pad->GetFJustDown(COOP_KEY_CANCELJOIN)){
		PlayAlone(true);
		return true;
	}
	return false;
}

// guest: typing the host's address in the box; Enter joins it (and remembers it), Esc or an empty box plays alone
static void
AddressEntryFrame(CPad *pad, uint32 now)
{
	pad->DisablePlayerControls |= PLAYERCONTROL_PLAYERINFO;
	CKeyboardState &k = CPad::NewKeyState, &o = CPad::OldKeyState;
	if(entryHidden){	// the first edit replaces the hidden saved address
		bool edit = k.BACKSP && !o.BACKSP;
		for(int c = 0; c < COOP_TYPED_KEYS; c++) if(k.VK_KEYS[c] && !o.VK_KEYS[c]) edit = true;
		if(edit){
			entryText[0] = 0;
			entryHidden = false;
		}
	}
	size_t len = strlen(entryText);
	for(int c = 0; c < 128; c++){
		// host[:port][/key]
		if(AddrChar(c) && k.VK_KEYS[c] && !o.VK_KEYS[c] && len < sizeof(entryText) - 1){
			bool shift = k.LSHIFT || k.RSHIFT;
			entryText[len++] = (c >= 'A' && c <= 'Z' && !shift) ? c + 32 : c;
			entryText[len] = 0;
		}
	}
	if((k.LCTRL || k.RCTRL) && k.VK_KEYS[CCoop::keys[3]] && !o.VK_KEYS[CCoop::keys[3]]){	// paste
		const char *clip = CoopClipboard();
		len = 0;
		if(CoopInviteFind(clip, entryText, sizeof(entryText))) clip = nullptr;	// a code inside a chat line pastes alone
		else{
			for(; clip && *clip && len < sizeof(entryText) - 1; clip++)
				if(AddrChar(*clip) || (*clip >= 'a' && *clip <= 'z'))
					entryText[len++] = *clip;
			entryText[len] = 0;
		}
		len = strlen(entryText);
	}
	if(k.BACKSP && !o.BACKSP && len > 0) entryText[len-1] = 0;
	bool enter = (k.ENTER && !o.ENTER) || (k.EXTENTER && !o.EXTENTER)
		|| (typedAddress && strlen(entryText) >= strlen(typedAddress) && frames % 30 == 0);
	bool esc = k.ESC && !o.ESC;
	if(enter || esc){
		pad->DisablePlayerControls &= ~PLAYERCONTROL_PLAYERINFO;
		if(esc || !entryText[0]){
			PlayAlone(false);
			return;
		}
		FILE *f = fopen(COOP_ADDR_FILE, "w");	// remembered for next time
		if(f){
			fprintf(f, "%s\n", entryText);
			fclose(f);
		}
		StartJoin(entryText, now);
	}
}

// both, not linked: the host, online and join keys (and the menu start, the automatic re-host and rejoin): host on the port or join the
// remembered address, through the address box when by hand
static void
ReadyFrame(CPad *pad, uint32 now)
{
	const char *autoMode = autoLink;
	{
		static uint32 lastSaid;
		if(CoopEveryAt(now, lastSaid, 5000)){
			printf("[COOP] ready: F9 host, F10 join%s%s%s\n", autoMode ? " (auto " : "", autoMode ? autoMode : "", autoMode ? ")" : "");
		}
	}
	int mm = CCoop::HoldMode() ? menuMode : 0;
	int loaded = hostLoaded;
	hostLoaded = 0;
	bool wantOnline = FJust(pad, COOP_KEY_ONLINE) || mm == 2 || loaded == 2 || (autoMode && !strcmp(autoMode, "hostonline"));
	bool rehostWait = rehostAt && (int32)(now - rehostAt) < 0;
	if(rehostAt && !rehostWait){
		rehostAt = 0;
		autoRehost = true;
	}
	bool wantHost = FJust(pad, COOP_KEY_HOST) || wantOnline || mm == 1 || loaded == 1 || autoRehost
		|| (autoMode && !strcmp(autoMode, "host") && CoopTest::AutoReady() && !rehostWait);
	bool wantJoin = FJust(pad, COOP_KEY_JOIN) || (mm == 3 && !menuTried)
		|| (autoMode && (!strcmp(autoMode, "join") || !strcmp(autoMode, "joinentry")) && CoopTest::AutoReady()) || autoRejoin;
	// an automatic rejoin goes to the remembered address, no box
	bool afterLoss = autoRejoin && guestWorldIsHosts;
	if(autoRejoin){
		autoMode = "join";
		autoRejoin = false;
	}
	autoRehost = false;
	if(mm == 3 && wantJoin) menuTried = true;
	bool hosted = wantHost && OpenSocket(true);
	// the port is taken (another game or program has it): said, or an automatic re-host would be lost without a word
	if(wantHost && !hosted){
		char t[80];
		snprintf(t, sizeof(t), "CANNOT HOST: PORT %d IS IN USE. %s TO TRY AGAIN.", COOP_PORT, CCoop::KeyName(0));
		Say(t);
		printf("[COOP] cannot host: port %d could not be opened\n", COOP_PORT);
	}
	if(hosted){
		coopState = COOP_HOSTING;
		isHost = true;
		WakeGuestStory();	// a host's world needs its story
		if((FJust(pad, COOP_KEY_HOST) || FJust(pad, COOP_KEY_ONLINE) || loaded) && !CCoop::HoldMode())
			hostWait = true;	// the in-story host waits for the friend; the co-op new game holds on its own
		Say("HOSTING CO-OP. WAITING FOR FRIEND.");
		printf("[COOP] hosting\n");
		if(wantOnline){
			CoopUpnpStart(COOP_PORT);
			NatHostStart(now);
		}
	}else if(wantJoin){
		char savedAddress[COOP_HOST_NAME] = "";
		FILE *f = fopen(COOP_ADDR_FILE, "r");
		if(f){
			if(fscanf(f, "%63s", savedAddress) != 1) savedAddress[0] = 0;
			fclose(f);
		}
		bool manual = !autoMode || !strcmp(autoMode, "joinentry");	// F10 by hand, or the entry-box test
		if(manual){
			// the test hook just fills it in
			snprintf(entryText, sizeof(entryText), "%s", typedAddress ? typedAddress : savedAddress);
			entryHidden = !typedAddress && savedAddress[0];
			coopState = COOP_ENTERING;
			printf("[COOP] address box opened\n");
		}else{
			StartJoin(savedAddress[0] ? savedAddress : "127.0.0.1", now);
			// in place of its own word: what happens now, and the way out
			if(afterLoss && coopState == COOP_JOINING)
				Say("CO-OP PLAYER LEFT. JOINING AGAIN WHEN THEY ARE BACK. TO PLAY ALONE, LOAD A SAVE OR START A NEW GAME FROM THE PAUSE MENU.");
		}
	}
}

// guest: a name typed as the address: its lookup runs on a thread (getaddrinfo on the frame would hang the game as long as the DNS answer
// takes). True while it is not settled, or when it failed
static bool
ResolveJoin(uint32 now)
{
	if(codeLookup){
		if(coopState == COOP_JOINING) LookupFrame(now);
		else codeLookup = false;
		return true;
	}
	if(coopState == COOP_JOINING && !HavePeer()){
		int r = ResolvePoll();
		if(r == 2) return true;
		if(r == 1 && Join(now)){
			Say("JOINING CO-OP HOST.");
			printf("[COOP] joining the resolved address\n");
		}
		else{
			JoinFailed(r == 1 ? "COULD NOT OPEN A CONNECTION." : "COULD NOT FIND THAT ADDRESS.");
			return true;
		}
	}
	return false;
}

// both: the co-op new game's hold: released when linked (the host) or by Enter while hosting; the linked guest never runs the story
static void
HoldFrame(void)
{
	if(hostWait){	// the in-story host waits for the friend: the world paused until the friend is in, or the host starts without them
		if(isHost && (coopState == COOP_HOSTING || coopState == COOP_LINKED) && !FriendIn()){
			// paused only until the link: the paused exe skips CWorld::Process, and with it PostWorld's state sends, so the guest
			// never heard the host, never entered and never set INWORLD (both waited for ever). Linked, the world runs behind the
			// waiting screen for the guest's landing. Every frame: the exe lifts its pause when the player closes the pause menu
			// A loaded save starts faded out: paused, the fade in never ran and the waiting screen was plain black
			GameUserPause(coopState == COOP_HOSTING && TheCamera.GetScreenFadeStatus() == FADE_0);
			if(!FrontEndMenuManager.m_bMenuActive && CPad::NewKeyState.ENTER && !CPad::OldKeyState.ENTER){
				hostWait = false;
				GameUserPause(false);
				printf("[COOP] hold released by Enter\n");
				if(coopState == COOP_HOSTING) Say("STARTED WITHOUT A FRIEND. THEY CAN STILL JOIN.");
			}
		}else{	// the friend is in (or the wait lost its ground: hosting stopped, this game is not the host)
			hostWait = false;
			GameUserPause(false);
		}
	}
	if(CCoop::HoldMode()){	// the co-op new game starts when the friend is here (or the host gives up waiting)
		// released only once the friend is really in: a cutscene of this game must not start before it (the guest cannot
		// enter while one runs, and the held story has not started one). The guest's word is its INWORLD act bit (guestActive
		// is only ever this game's own)
		if(FriendIn()){
			printf("[COOP] hold released: the friend is in the world\n");
			if(isHost) LeaveHold();
			// the guest never runs the story
			else{
				holdReleased = true;
				guestStoryAsleep = heldScript;
				heldScript = nil;
			}
		}else if(isHost && coopState == COOP_HOSTING && CPad::NewKeyState.ENTER && !CPad::OldKeyState.ENTER){
			printf("[COOP] hold released by Enter\n");
			LeaveHold();
			Say("STARTED WITHOUT A FRIEND. THEY CAN STILL JOIN.");
		}
	}
}

// guest: the host and this game must agree on the car the guest sits in; 5 s apart (and not on the way in or out), the guest leaves it
static void
GuestSeatAgreement(uint32 now)
{
	if(!isHost && guest.guestActive && haveRemote){	// do the host and this game agree on which car the guest sits in?
		CVehicle *gv = FindPlayerVehicle();
		int mine = gv ? HandleOfVehicle(gv) : -1;
		// on the way in or out (a carjack drags for ~4 s)
		bool entering = (mine < 0 && LocalClaim() >= 0) || FindPlayerPed()->m_nPedState == COOP_PED_DRAG_FROM_CAR
			|| FindPlayerPed()->m_nPedState == COOP_PED_EXIT_CAR;
		if(CoopHeldOver(guest.desyncSince, !entering && mine != guest.otherAck, now, 5000)){	// (and again every 5 s while it lasts)
			printf("[COOP] DESYNC: I sit in vehicle %d but the host has me in %d; %s\n",
				mine, guest.otherAck, mine >= 0 ? "leaving the car" : "waiting");
			if(mine >= 0) guest.forceExit = true;
		}
	}
}

#define COOP_EVICT_EXIT_MS 1500	// an evicted guest's own exit starts within this, else it is put out

// guest: the host has this player out of the car already (evicted), and the exit asked for did not start within COOP_EVICT_EXIT_MS (the engine drops
// the order, or the car moves): out at once. Waiting for it, the guest rode on by itself for 15 s on a bike the host had taken
static void
GuestEvictedStillSeated(uint32 now)
{
	CPed *me = FindPlayerPed();
	CVehicle *v = guest.link.evictedAt ? FindPlayerVehicle() : nil;
	if(!v || HandleOfVehicle(v) != guest.link.evictedVeh || me->m_nPedState == COOP_PED_EXIT_CAR || me->m_nPedState == COOP_PED_DRAG_FROM_CAR
		|| me->DyingOrDead()){
		guest.link.evictedAt = 0;
		return;
	}
	if((int32)(now - guest.link.evictedAt) < COOP_EVICT_EXIT_MS) return;
	guest.link.evictedAt = 0;
	guest.forceExit = false;
	printf("[COOP] still in vehicle %d though the host pulled me out (state %d, objective %d, can get out %d): put out beside it\n",
		HandleOfVehicle(v), me->m_nPedState, me->m_objective, (int)CoopCanExitCar(v));
	bool drove = v->pDriver == me;
	PutPedOutOfCar(v, me);
	if(drove && v->GetStatus() == STATUS_PLAYER) v->SetStatus(STATUS_ABANDONED);
	me->SetObjective(OBJECTIVE_NONE);
}

// guest: the host pulled us out: leave the car, or wait up to 3 s while the host's avatar here does the same carjack
static void
GuestForcedExit(uint32 now)
{
	uint32 &holdUntil = guest.link.exitHoldUntil;
	CPed *me = FindPlayerPed();
	if(holdUntil && (!FindPlayerVehicle() || me->m_nPedState == COOP_PED_DRAG_FROM_CAR || me->m_nPedState == COOP_PED_EXIT_CAR
		|| me->DyingOrDead() || (int32)(now - holdUntil) >= 0)){
		holdUntil = 0;
		// let go here too: with no packets coming (a link going down) the host's word that clears the bit came 5 s later
		if(guest.lastCtrlLock <= 0) CPad::GetPad(0)->SetEnablePlayerControls(COOP_PLAYERCONTROL_SAFE);
	}
	uint32 &forceSince = guest.link.forceExitSince;
	bool beingJacked = guest.forceExit && proxy && FindPlayerVehicle() && proxy->m_carInObjective == FindPlayerVehicle()
		&& proxy->m_objective == OBJECTIVE_ENTER_CAR_AS_DRIVER &&
	                   (proxy->m_nPedState == COOP_PED_SEEK_CAR || proxy->EnteringCar());
	if(!guest.forceExit) forceSince = 0;
	else if(!forceSince) forceSince = now;
	if(guest.forceExit && FindPlayerVehicle() && !(beingJacked && (forceSince && (int32)(now - forceSince) < 3000))){
		guest.forceExit = false;
		forceSince = 0;
		// the host's avatar is already pulling us out here
		if(FindPlayerPed()->m_nPedState == COOP_PED_DRAG_FROM_CAR || FindPlayerPed()->m_nPedState == COOP_PED_EXIT_CAR)
			printf("[COOP] pulled out of the vehicle by the host (already on the way out)\n");
		else{
			FindPlayerPed()->SetObjective(OBJECTIVE_LEAVE_CAR, FindPlayerVehicle());
			holdUntil = (now + COOP_EVICT_EXIT_MS) | 1;
			printf("[COOP] pulled out of the vehicle by the host (throttle %d)\n", (int)CPad::GetPad(0)->GetAccelerate());
		}
	}
	// the engine drops the player's order to leave a car while the throttle is down (it reads as none with the controls disabled). Set afresh
	// each frame: the host's packets write the same bit
	if(holdUntil) CPad::GetPad(0)->SetDisablePlayerControls(COOP_PLAYERCONTROL_SAFE);
}

// host: Ctrl+C copies the invite code (hidden or shown) for a chat message. True when it took the key
static bool
InviteCopyFrame(CPad *pad)
{
	CKeyboardState &k = CPad::NewKeyState, &o = CPad::OldKeyState;
	if(coopState != COOP_HOSTING || !(k.LCTRL || k.RCTRL) || !k.VK_KEYS[COOP_KEY_COPY] || o.VK_KEYS[COOP_KEY_COPY]) return false;
	char code[COOP_INVITE_LEN + 1];
	if(!NatInviteText(code, sizeof(code))) Say(NatInviteKey()[0] ? "NO CODE YET: ASKING FOR THE PUBLIC ADDRESS." : "HOST ONLINE FOR A CODE.");
	else if(CoopClipboardSet(code)){
		Say("INVITE CODE COPIED.");
		printf("[COOP] invite code copied to the clipboard\n");
	}else
		Say("COULD NOT COPY THE CODE.");
	return true;
}

// both, setting up: the invite code's side packets, STUN, punches and LAN search; its notices go on screen
static void
InviteFrame(uint32 now)
{
	if(isHost && CoopMultiCur()) return;	// one invite code for all the guests
	NatFrame(now, coopState == COOP_HOSTING || CoopMultiPlaceFree(), coopState == COOP_JOINING);
	char notice[160];
	if(NatTakeNotice(notice, sizeof(notice))) Say(notice);
}

// both: the other player went silent or this player disconnected: everything of the link dropped, re-host or rejoin set up. True then
static bool
LinkLostFrame(uint32 now)
{
	if(coopState == COOP_LINKED && (PeerSilent(now) || userLeft || peerBye)){
		bool left = userLeft;
		userLeft = false;
		peerBye = false;
		if(left) SendBye();
		bool wasGuest = !isHost && guest.guestActive;
		if(wasGuest) SaveGuestProfileNow(true);	// the link dropped: weapons and ammo as they are now
		if(wasGuest) guestWorldIsHosts = true;
		// the host's cutscene replayed here would be left loaded: the own story's next load would overflow the two animation blocks
		if(guest.guestActive) DropReplayedCutscene();
		if(!isHost) GuestScriptLinkLost(false);
		if(!isHost && guestStoryAsleep) printf("[COOP] link lost: the own new game stays asleep\n");
		RemoveProxy();
		ClearMirrors();
		guest.guestActive = false;
		guest.enteredAt = 0;
		host.guestCurVeh = -1;
		// what the dropped guest started stays its own: a shop's hold would freeze the next guest, its eviction or its mission's cutscene
		// model would apply to them
		host.evictVeh = -1;
		CCoop::guestOnlyHold = false;
		CCoop::missionByGuest = false;
		// the next guest's count is adopted as it comes
		host.guestMoneyGiven = 0;
		host.guestMoneyEpoch = 0;
		// a host lock (and the guest's own door fade or garage cycle) never outlives the link
		CPad::GetPad(0)->SetEnablePlayerControls(COOP_PLAYERCONTROL_SAFE);
		CPad::GetPad(0)->SetEnablePlayerControls(COOP_PLAYERCONTROL_SCRIPT);
		// the guest's garage lock came from the host's mask; the host's own is its own garage's (a host in its own Pay 'n' Spray when the
		// guest dropped got its controls back mid-respray and could drive out half done)
		if(!isHost) CPad::GetPad(0)->SetEnablePlayerControls(PLAYERCONTROL_GARAGE);
		host.guestPadMask = 0;
		memset(host.garageCustomer, 0, sizeof(host.garageCustomer));
		if(isHost){
			StandinLinkLost();
			DropGuestSpawns();
		}
		// the guest's adrenaline (host) or the host's time scale (guest) must not stay: the world would run at a third of its speed until the
		// next link
		if((isHost ? host.guestAdrenalineUntil != 0 : CTimer::GetTimeScale() != 1.0f)
			&& !(FindPlayerPed() && FindPlayerPed()->m_bAdrenalineActive))
			CTimer::SetTimeScale(1.0f);
		host.guestAdrenalineUntil = 0;
		CoopAfterLoss after = CoopLinkLost(isHost, left, wasGuest, CoopUpnpStatus()[0] != 0);
		if(left) printf("[COOP] disconnected by this player: no rejoin, no hosting again\n");
		else if(after.rejoin){
			autoRejoin = true;
			printf("[COOP] host gone (a load, a restart or the network): joining again by itself\n");
		}
		// a guest that loads a game or times out comes back from a new port (dropped here as a stranger): the host hosts again, or the guest
		// never gets back in
		rehostOnline = after.rehostOnline;
		if(after.rehost){
			rehostAt = NowMs() + 2000;
			printf("[COOP] guest gone: hosting again by itself in 2 s\n");
		}
		CloseSocket();
		haveRemote = false;
		RestoreKeyAfterInvite();
		if(!rehostOnline && (left || !CoopMultiOthersHosted())){
			CoopUpnpStop();
			if(isHost) NatStop();	// a guest's rejoin starts its own again from the remembered code
		}
		coopState = COOP_READY;
		UpdateFriendBlip();
		if(left && wasGuest) Say("DISCONNECTED. TO PLAY ALONE, LOAD A SAVE OR START A NEW GAME FROM THE PAUSE MENU.");
		else Say(left ? "DISCONNECTED." : "CO-OP PLAYER LEFT.");
		return true;
	}
	return false;
}

// both: the avatar hidden in a cutscene (the engine hides only the local player) and a seated one shown again after it, then the check
static void
AvatarCutsceneVisibility(void)
{
	bool &hiddenForCutscene = coopLink.avatarHiddenForCutscene;
	uint32 &afterCutsceneAt = coopLink.afterCutsceneAt;
	if(proxy && CCutsceneMgr::IsRunning()){	// the engine hides only the local player in a cutscene; the avatar would stand in the shot
		proxy->bIsVisible = false;
		hiddenForCutscene = true;
	}
	// shown again after: a seated avatar's visibility is set only when it sits down, so it would stay invisible for the rest of the ride
	else if(hiddenForCutscene){
		hiddenForCutscene = false;
		afterCutsceneAt = NowMs() + 3000;
		if(proxy && proxy->bInVehicle){
			proxy->bIsVisible = true;
			printf("[COOP] seated avatar shown again after the cutscene\n");
		}
	}
	if(afterCutsceneAt && (int32)(NowMs() - afterCutsceneAt) >= 0 && coopState == COOP_LINKED){
		afterCutsceneAt = 0;
		AfterCutsceneCheck();
	}
}

// ---------------------------------------------------------------- what the extras' registry asks of co-op (coop_plugins.h)
int
PluginRole(void)
{
	if(coopState == COOP_HOSTING) return COOP_ROLE_HOST;
	if(coopState == COOP_JOINING) return COOP_ROLE_GUEST;
	if(coopState == COOP_LINKED) return isHost ? COOP_ROLE_HOST : COOP_ROLE_GUEST;
	return COOP_ROLE_NONE;
}
bool PluginLinked(void) { return coopState == COOP_LINKED; }
int32 PluginLocalPed(void) { return FindPlayerPed() ? CPools::GetPedRef(FindPlayerPed()) : -1; }
int32 PluginOtherPed(void) { return proxy ? proxyRef : -1; }

// the extras' first frame point, when co-op's own frame ends (whichever return it takes)
struct AfterReceivePoint {
	~AfterReceivePoint() { CoopPluginsFrame(COOP_POINT_AFTER_RECEIVE); }
};

#define COOP_DARK_KEY_MS 1500	// black this long, the pause key brings the picture back
#define COOP_DARK_MAX_MS 12000	// black this long with nothing going on, it comes back by itself

// host: a black screen that nothing ends. A script fades out, and what should fade back in may never come (its other half ran as the
// guest's, its mission never started); the exe opens no pause menu until the screen is back, so the player could only kill the game.
// A cutscene, a death and an arrest have their own fades.
static struct {
	uint32 last;	// the last frame's time
	int32 ms;	// black for this long
	bool shared;	// a friend was linked at some time in this dark
} dark;
static void
StuckBlackScreen(uint32 now)
{
	int32 step = dark.last ? Min(CoopElapsed(now, dark.last), 100) : 0;	// (a load counts as one short frame)
	dark.last = now;
	if(CCoop::off || !FindPlayerPed() || FrontEndMenuManager.m_bMenuActive || CCutsceneMgr::IsRunning()
		|| CWorld::Players[0].m_WBState != WBSTATE_PLAYING || TheCamera.GetScreenFadeStatus() != FADE_2){
		dark.ms = 0;
		dark.shared = false;
		return;
	}
	if(CCoop::IsHostLinked()) dark.shared = true;
	if(!dark.shared) return;
	dark.ms += step;
	bool key = CPad::NewKeyState.ESC && !CPad::OldKeyState.ESC;
	if(!(key && dark.ms >= COOP_DARK_KEY_MS) && dark.ms < COOP_DARK_MAX_MS) return;
	printf("[COOP] the screen was black for %d ms with nothing to end it: it fades in%s\n", dark.ms, key ? " and the pause menu opens" : "");
	TheCamera.Fade(key ? 0.0f : 0.5f, FADE_IN);
	if(key) FrontEndMenuManager.RequestFrontEndStartUp();
	dark.ms = 0;
}

void
CCoop::Process(void)
{
	// the exe skips its HUD pass while the screen is faded out, and the held story is what would fade it in: lift the fade
	// while waiting, so the waiting screen and the address box show (the screen's own black rect covers the quiet world)
	if((CCoop::HoldMode() || hostWait) && TheCamera.GetScreenFadeStatus() != FADE_0) TheCamera.Fade(1.0f, FADE_IN);
	CoopPluginsStart();	// the extras register before co-op's first frame can host or join
	AfterReceivePoint point;
	FramePrelude();
	if(!CoopMultiCur()){
		CoopTest::Frame();
		StuckBlackScreen(NowMs());
		BugReportFrame(CPad::GetPad(0));
	}
	if(IsQuiet() && !keepWanted && FindPlayerPed() && FindPlayerPed()->m_pWanted && FindPlayerPed()->m_pWanted->GetWantedLevel() > 0)
		FindPlayerPed()->SetWantedLevel(0);
	static bool once;
	if(!once){
		once = true;
		ReadSettings();
		printf("[COOP] process running, state %d%s\n", coopState, off ? ", co-op switched off ([ui] coop=off)" : "");
	}
	FramerateLock();	// after the setting is read: it holds from the first frame
	WearSkin();	// solo too (while the menu's waits return early)
	CCoop::ReviveFrame();	// before the early returns below: a link lost while down ends in death
	CPad *pad = CPad::GetPad(0);
	uint32 now = NowMs();
	if(WaitingKeys(pad)) return;
	if(ReopenAddressBox(pad)) return;
	if(coopState == COOP_LINKED && AnyCoopKey(pad)){
		static uint32 lastTell2;
		if(CoopEveryAt(now, lastTell2, 3000)){
			Say("ALREADY CONNECTED.");
		}
	}

	if(coopState == COOP_ENTERING){	// typing the host's address
		AddressEntryFrame(pad, now);
		return;
	}
	if(coopState == COOP_READY){
		ReadyFrame(pad, now);
		return;
	}
	if(coopState == COOP_HOSTING && (FJust(pad, COOP_KEY_ONLINE)) && !CoopUpnpStatus()[0]){
		CoopUpnpStart(COOP_PORT);
		NatHostStart(now);
	}
	if(InviteCopyFrame(pad)) return;
	if(ResolveJoin(now)) return;
	CoopTest::BeforeReceive();
	Receive();
	InviteFrame(now);
	HoldFrame();
	GuestSeatAgreement(now);
	UpdateSteal();
	// both in the world (at LinkUp the other side's reset dropped them)
	if(!coopLink.contentSent && remoteReady && BothInWorld()){
		coopLink.contentSent = true;
		SendContent();
	}
	CoopTest::BothPlaced();
	GuestForcedExit(now);
	GuestEvictedStillSeated(now);
	// the state packet and the 30 Hz list go out after the world step (PostWorld): positions fresh from this frame's physics, not last frame's
	if(LinkLostFrame(now)) return;
	if(coopState == COOP_LINKED){
		if(isHost) HostLinkedFrame(now);
		else GuestLinkedFrame();
	}
	UpdateProxy();
	DressAvatar();
	ReplayBoatShots();
	ReplayAvatarLine();
	SweepPlayerCarDoors();
	CoopTest::FrameEnd();
	// last thing before the world step (the guest: for the peds it owns): a line a ped queued this frame (also by a test hook) is still
	// there; the step plays and clears a death cry at once
	if((isHost || guest.guestActive) && coopState == COOP_LINKED) SnapPedSounds();
	menuKey = 0;
	AvatarCutsceneVisibility();
	UpdateFriendBlip();
}

// after CWorld::Process, before the render (CGame::Process): placing from the other side's state, then this frame's positions out.
// Sending before the step would ship positions a frame old (33 ms on a 30 fps host).
void
CCoop::PostWorld(void)
{
	CoopTest::WorldStepped();
	HealOwnPose();
	// the world step can delete mirrors (a blown-up owned car's crew): they are checked on packet arrival only, so they would be read freed
	if(!isHost && guest.guestActive) ValidateMirrors();
	if(!isHost) OwnCarWarpHold();
	if(!isHost) KineRestore();
	CoopPluginsFrame(COOP_POINT_POST_WORLD);
	PlaceGuestCar();
	ApplyOwned();
	ApplyContacts();
	ApplyPushed();
	PlaceAvatar();
#ifdef COOP_LOOSE_ANIMS
	SeatAnimsFrame();
#endif
	if(!isHost && guest.guestActive) TrackRunningCopies();	// mirror peds walking/running on foot, along the host's track
	GameAfterPlacing();
	CutsceneFollowerFrame();
	ChaseJumpAudit();
	StuckPedWatch();
	if(isHost) ExpireProjectileGhosts();
	CoopTest::PostWorld();
	CoopPluginsFrame(COOP_POINT_BEFORE_SEND);
	uint32 now = NowMs();
	if(coopState == COOP_LINKED) PaceFrame(now);
	// after the scripts and the world step, like the positions: sent at the frame's start, what a script did waited a whole frame
	if(isHost && coopState == COOP_LINKED){
		host.link.listsWait = false;
		HostTimedSends(now);
	}
	SendDue(now);
	OwnFrame();
	SendOwned();
	if(!isHost) GuestPickupSnapshot();	// last before CPickups::Update: what a pickup gives is measured against it
	if(isHost && coopState == COOP_LINKED){
		uint32 &lastNpcSend2 = host.link.lastNpcSend;
		// the list every frame at the 60 fps setting: things near the guest at 60 Hz (else they wait up to 33 ms for the next list), the far
		// rates unchanged (NpcDue scales)
		npcListHz = CCoop::CoopFps() >= COOP_FPS_HIGH ? COOP_FPS_HIGH : COOP_FPS_LOW;
		if(!lastNpcSend2 || CoopElapsed(now, lastNpcSend2) >= (npcListHz == COOP_FPS_HIGH ? COOP_LIST_MS_HIGH : COOP_LIST_MS_LOW)){
			lastNpcSend2 = now;
			SendNpcs();
		}
	}
}
