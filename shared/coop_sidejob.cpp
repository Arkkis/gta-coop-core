// The side jobs and what the scripts ask of the two players: the second taxi job running beside the first, mission starts while linked,
// the taxi's destinations, and each script command's checks run for the player they are for.
#include "coop_internal.h"
#include "coop_multi.h"
#include "CopPed.h"
#include "Wanted.h"
#include "PedType.h"
#include "EventList.h"
#include "ScriptCommands.h"
#include "User.h"
#include "OnscreenTimer.h"
#include "Radar.h"
#include "Phones.h"
#define COOP_FARE_MIN_M 250.0f	// a taxi fare's destination is at least this far (metres)

// test switch, read once (release reads none: TestEnv)
static const char *const taxiDest = TestEnv("COOP_TAXIDEST");	// each taxi draw takes the next of a list of extra destinations N,N,...



// ---------------------------------------------------------------- a second taxi job: both players take fares at once
// One side mission at a time in the engine: the taxi script keeps its job in globals and its fares in the one mission clean-up list. A second
// copy of the same script (the code is already in mission space) runs for the other player with its own copy of the taxi's globals, its own
// clean-up list, its own on-screen timer and side-mission state, all swapped in around each of its commands. With two jobs the host's runs in
// the real context (its timer is drawn there), the guest's in the second. Each job is its driver's alone, its fares, money and clock too:
// when the first ends the second goes on in the real context, when the second ends the first does not notice.
void *CCoop::sideMission2;
#ifndef COOP_TAXI_SCRIPT
#define COOP_TAXI_SCRIPT "taxi"	// the taxi mission's script name
#endif

static int
BankSlot(int16 g)
{
	for(int i = 0; i < (int)ARRAY_SIZE(taxiGlobals); i++) if(taxiGlobals[i] == g) return i;
	return -1;
}

CVehicle *
GuestDrives(void)
{
	return host.guestCurVeh >= 0 && host.guestCurSeat == 0 ? CPools::GetVehicle(host.guestCurVeh) : nil;
}

CVehicle *
HostDrives(void)
{
	CPlayerPed *me = CCoop::RealHostPed();
	return me && me->bInVehicle && me->m_pMyVehicle && me->m_pMyVehicle->pDriver == me ? me->m_pMyVehicle : nil;
}

// a shop the host visits too
bool
CCoop::HostSideCommand(void)
{
	return isHost && IsHostLinked()
		&& ((host.inSide && !host.sideAsGuest) || (runningScript && runningScript != host.link.shopVisit && ShopScript(runningScript)));
}
// Only the host's screen, sound and controls: its stunt jump, its shop visit, its save point, its outfit change, its walk through an interior
// door, its own taxi job. A mission and a job both play are never this (HostSideCommand is true in a shared job too).
bool
CCoop::HostAloneCommand(void)
{
	if(!isHost || !IsHostLinked() || !runningScript) return false;
	if(host.inSide && host.sideNum == COOP_SIDE_TAXI) return !host.sideOwnerGuest;
	return StuntJumper() == 1 || HostSaving() || ClothesFor(runningScript) == 1 || DoorScript()
		|| (runningScript != host.link.shopVisit && ShopScript(runningScript));
}

// host: this command belongs to the guest's own taxi job: a front-end sound or a pager message is not the host's
bool
CCoop::GuestTaxiCommand(void)
{
	return isHost && IsHostLinked() && host.inSide && host.sideNum == COOP_SIDE_TAXI && host.sideOwnerGuest;
}

// host: this command belongs to the host's own taxi job: the guest at the wheel of its cab is not the job's driver
bool
CCoop::HostTaxiCommand(void)
{
	return isHost && IsHostLinked() && host.inSide && host.sideNum == COOP_SIDE_TAXI && !host.sideOwnerGuest;
}

// host: a script switched the letterbox: whether the bars are the host's alone (FillActions leaves those out of the state)
void
CCoop::ScriptBars(bool on)
{
	host.link.ownBars = on && HostAloneCommand();
}

// host: IS_PLAYER_PLAYING 0 inside a side job: a job both play ends when either player is out; the taxi's (its death check is off and it ends
// on this alone) asks its own driver, the other player's death is not its business
bool
CCoop::ScriptPlayerPlaying(bool hostPlaying)
{
	if(!IsHostLinked() || !host.inSide) return hostPlaying;
	bool g = !GuestOutOfPlay() && !remote.guestDead;
	bool own = host.sideNum == COOP_SIDE_TAXI;
	bool r = !own ? hostPlaying && g : host.sideOwnerGuest ? g : hostPlaying;
	// always on, once a time
	static bool said;
	if(!r && !said)
		printf("[COOP] side mission: IS_PLAYER_PLAYING: the %s is out of play, %s\n", g ? "host" : "guest",
			own ? "its own taxi job ends" : "the job ends for both");
	if(!own || !r) said = !r;
	return r;
}

static bool cleanupGuests;	// DropSide2 runs the guest's job's cleanup
// host: the mission cleanup running now ends a guest-owned side job: the host's camera and letterbox stay, the guest's get the restore (events 41, 42)
bool
CCoop::CleanupIsGuests(void)
{
	return IsHostLinked() && ((host.inSide && host.sideAsGuest) || cleanupGuests);
}

int CCoop::SideOwner(void) { return sideMission && IsHostLinked() ? (host.sideOwnerGuest ? 1 : 0) : -1; }
// only the taxi's clock is its driver's alone (two jobs at once); vigilante, paramedic, firefighter: both players see it (the host sees the clock and kill
// count of the guest's vigilante)
bool
CCoop::SideTimerPrivate(void)
{
	return sideMission && IsHostLinked() && host.sideNum == COOP_SIDE_TAXI;
}

bool
CCoop::OnMissionFor(bool guest)
{
	if(!CTheScripts::IsPlayerOnAMission()) return false;
	if(!sideMission) if(int who = CoopMultiTaxiElsewhere()) return who == 1 && !guest;
	if(!IsHostLinked() || !sideMission || host.sideNum != COOP_SIDE_TAXI) return true;
	return host.sideOwnerGuest == guest || (sideMission2 && host.side2.ownerGuest == guest);
}
bool CCoop::HideTimer(void) { return SideOwner() == 1 && SideTimerPrivate(); }

// Mission starts while linked. A contact's trigger passes its locate, CAN_PLAYER_START_MISSION, makes the player safe and fades 1.5 s before
// LOAD_AND_LAUNCH_MISSION_INTERNAL; the on-a-mission flag the other triggers test is set by the mission itself. Solo nobody stands on two
// contacts at once; linked the other player on another contact inside that fade launched a second mission over the first's script space.
// the trigger that made the player safe for its start last (MissionStartCommitted), and when: no other one starts a mission meanwhile
static void *startClaim;
static uint32 startClaimAt;

bool
CCoop::CanStartMission(void *script, bool hostCan)
{
	CRunningScript *s = (CRunningScript*)script;
	// (a running mission asks it too, before its own cutscenes, and would wait for good)
	if(!IsHostLinked() || !host.sensor || s->m_bIsMissionScript) return hostCan;
	static uint32 said;
	const char *why = nil;
	if(CTheScripts::bAlreadyRunningAMissionScript) why = "a mission runs";
	else if(startClaim && startClaim != script && startClaimAt && (int32)(NowMs() - startClaimAt) < 5000)
		why = "another contact's start is under way";
	// the call's end makes the host unsafe and ends the letterbox: inside the mission's cutscene
	else if(CPhoneInfo::bDisplayingPhoneMessage || CPhoneInfo::bPickingUpPhone) why = "the host is on a payphone call";
	// the world runs on behind the host's menu while linked: a save made there would hold the guest's mission running (stuck on load)
	else if(FrontEndMenuManager.m_bMenuActive) why = "the host is in the menu";
	bool can = false;
	if(!why){
		// the guest reached the contact: its state, not the host's (the host walking into a car held the guest's start)
		if(s->m_coop.player == 2){
			CPed *p = host.sensor;
			can = !GuestOutOfPlay() && !remote.guestDead && (p->bInVehicle || p->IsPedInControl());
			if(!can) why = "the guest is not in control";
		}else{
			can = hostCan;
			if(!can) why = "the host is not in control";
		}
	}
	if(!can && why && CTheScripts::bAlreadyRunningAMissionScript) return false;	// (the save points ask it every frame: no line for that)
	// always on (only a trigger whose locate passed)
	if(!can && why && s->m_coop.player && CoopEvery(said, 2000)){
		printf("[COOP] %.8s: no mission start for the %s: %s\n", s->m_abScriptName, s->m_coop.player == 2 ? "guest" : "host", why);
	}
	return can;
}

bool
CCoop::MissionLaunchAllowed(void *script)
{
	if(!IsHostLinked()) return true;
	bool ok = !CTheScripts::bAlreadyRunningAMissionScript
		&& !(startClaim && startClaim != script && startClaimAt && (int32)(NowMs() - startClaimAt) < 5000);
	// always on (2: faded out, as the trigger's DO_FADE leaves it)
	if(ok){
		startClaim = nil;
		printf("[COOP] %.8s: mission launch, screen fade status %d\n",
			((CRunningScript*)script)->m_abScriptName, TheCamera.GetScreenFadeStatus());
		return true;
	}
	printf("[COOP] %.8s: mission launch refused: %s\n",
		((CRunningScript*)script)->m_abScriptName,
		CTheScripts::bAlreadyRunningAMissionScript ? "a mission script runs" : "another contact's start is under way");
	// the trigger faded out, held the player and set its camera for a mission that now never comes: nothing else would undo it (a cutscene
	// that plays has its own screen, and another contact's mission undoes both starts)
	if(CTheScripts::bAlreadyRunningAMissionScript && !CCutsceneMgr::IsRunning() && !CCutsceneMgr::HasLoaded()){
		if(startClaim == script) startClaim = nil;
		((CRunningScript*)script)->m_coop.sceneStart = false;
		UndoMissionStart();
		printf("[COOP] the refused start is undone: the screen fades in\n");
	}
	return false;
}

void
CCoop::MissionStartCommitted(void *script)
{
	CRunningScript *s = (CRunningScript*)script;
	if(!IsHostLinked() || !s || s->m_nIp >= SIZE_MAIN_SCRIPT) return;
	s->m_coop.sceneStart = true;
	// a contact's start is under way (its fade): no other one meanwhile (claimed here, not at CAN_PLAYER_START_MISSION: the save points ask
	// that every frame)
	startClaim = script;
	startClaimAt = NowMs();
}

int
CCoop::MissionKey(void *script, bool hostPressed)
{
	bool guestPressed = IsHostLinked() && (remote.act & COOP_ACT_MISSIONKEY) && GuestDrives();
	if(script == sideMission) return host.sideOwnerGuest ? guestPressed : hostPressed;	// the owner's key ends it
	// the host's mission: the guest's key (starting a side mission of its own) must not end it
	if(((CRunningScript*)script)->m_bIsMissionScript) return hostPressed;
	auto &pc = host.link.pairCheck;
	// the launcher's model check just before passed for one player (in the ambulance, the taxi): only that player's key starts it (the
	// other's key would give the job to a player in some other car, cancelled at once)
	if(pc.s == script && pc.frame == (uint32)frames && (pc.mask == 1 || pc.mask == 2)){
		if(pc.mask == 1 && guestPressed && !hostPressed)
			printf("[COOP] %.8s: the guest's side-mission key ignored: the host passed the launcher's check\n",
				((CRunningScript*)script)->m_abScriptName);
		if(pc.mask == 2 && hostPressed && !guestPressed)
			printf("[COOP] %.8s: the host's side-mission key ignored: the guest passed the launcher's check\n",
				((CRunningScript*)script)->m_abScriptName);
		if(pc.mask == 1) guestPressed = false; else hostPressed = false;
	}
	// a trigger in the main script: the last key seen decides whose mission it launches (and whose the start text is)
	if(hostPressed || guestPressed){
		host.sideKeyByGuest = !hostPressed;
		ScriptPlayer(script, host.sideKeyByGuest);
	}
	return hostPressed || guestPressed;
}

void
CCoop::SwapSideContexts(void)
{
	void *t = sideMission;
	sideMission = sideMission2;
	sideMission2 = t;
	int n = host.sideNum;
	host.sideNum = host.side2.num;
	host.side2.num = n;
	bool b = host.sideOwnerGuest;
	host.sideOwnerGuest = host.side2.ownerGuest;
	host.side2.ownerGuest = b;
	int32 *cv = host.sideCarVar;
	host.sideCarVar = host.side2.carVar;
	host.side2.carVar = cv;
	b = guestMissionHold;
	guestMissionHold = host.side2.hold;
	host.side2.hold = b;
	int16 m = host.sideMask;
	host.sideMask = host.side2.mask;
	host.side2.mask = m;
	for(int i = 0; i < (int)ARRAY_SIZE(taxiGlobals); i++){
		int32 *g = CTheScripts::GetPointerToScriptVariable(taxiGlobals[i]*4);
		int32 v = *g;
		*g = host.side2.vars[i];
		host.side2.vars[i] = v;
	}
	CMissionCleanup c = CTheScripts::MissionCleanUp;
	CTheScripts::MissionCleanUp = host.side2.cleanup;
	host.side2.cleanup = c;
	COnscreenTimer tm = CUserDisplay::OnscnTimer;
	CUserDisplay::OnscnTimer = host.side2.timer;
	host.side2.timer = tm;
	GameSwapStoredCar(host.side2.storedCar, host.side2.storedTraffic);
	host.sideSwapped = !host.sideSwapped;
}

// the guest's taxi job prints into its own message queues, in for each of its commands: with one queue for two jobs the guest's line held
// the host's back (or threw it out), and a line both jobs print went to one of them only
static void
SwapGuestTexts(void)
{
	auto &L = host.link;
	for(int i = 0; i < (int)ARRAY_SIZE(L.guestBrief); i++){
		tMessage m = CMessages::BriefMessages[i];
		CMessages::BriefMessages[i] = L.guestBrief[i];
		L.guestBrief[i] = m;
	}
	for(int i = 0; i < NUMBIGMESSAGES; i++){
		tBigMessage m = CMessages::BIGMessages[i];
		CMessages::BIGMessages[i] = L.guestBig[i];
		L.guestBig[i] = m;
	}
	GameTextsSwapped();
}

bool CCoop::GuestTexts(void) { return host.sideTexts; }

// the engine clears its messages as it loads a mission's text table (they point into the old one's buffer): those out of its sight too
void
CCoop::MissionTextLoaded(void)
{
	memset(host.link.guestBrief, 0, sizeof(host.link.guestBrief));
	memset(host.link.guestBig, 0, sizeof(host.link.guestBig));
}

// a help text (nil: cleared) of the guest's own taxi job: held for the guest, the one on this screen stays
bool
CCoop::GuestHelp(const wchar *msg, bool quick)
{
	if(!host.sideTexts) return false;
	auto &h = host.link.guestHelp;
	h.at = msg ? NowMs() | 1 : 0;
	h.quick = quick;
	h.seq++;
	int i = 0;
	for(; msg && i < (int)ARRAY_SIZE(h.text) - 1 && msg[i]; i++) h.text[i] = msg[i];
	h.text[i] = 0;
	return true;
}

// a queue's first message ran its time out: the next one shows from now (CMessages::Process does it for the engine's own)
static void
AdvanceMessages(tMessage *m, int n, uint32 now)
{
	if(!m[0].m_pText || (int32)(now - m[0].m_nStartTime - m[0].m_nTime) <= 0) return;
	for(int i = 1; i < n; i++) m[i - 1] = m[i];
	memset(&m[n - 1], 0, sizeof(m[0]));
	if(m[0].m_pText) m[0].m_nStartTime = now;
}
static void
GuestTextsFrame(void)
{
	uint32 now = CTimer::GetTimeInMilliseconds();
	AdvanceMessages(host.link.guestBrief, ARRAY_SIZE(host.link.guestBrief), now);
	for(auto &b : host.link.guestBig) AdvanceMessages(b.m_Stack, ARRAY_SIZE(b.m_Stack), now);
}

// the mission flag (bAlreadyRunningAMissionScript, cleared by its TERMINATE) belongs to the job in the real context
static void
SideFlags(void)
{
	if(CCoop::sideMission) ((CRunningScript*)CCoop::sideMission)->m_bMissionFlag = true;
	if(CCoop::sideMission2) ((CRunningScript*)CCoop::sideMission2)->m_bMissionFlag = false;
	if(CCoop::sideMission) CTheScripts::bAlreadyRunningAMissionScript = true;
}

// after a command of the first job (contexts not swapped): it ended and the second runs on: that one takes the real context over
void
CCoop::SideAfterCommand(void)
{
	if(host.sideSwapped || sideMission || !sideMission2) return;
	SwapSideContexts();
	host.sideSwapped = false;	// (the contexts stay as they are now: the ended job's is the empty second one)
	host.side2.num = 0;
	host.side2.hold = false;
	host.side2.timer.Init();
	SideFlags();
	printf("[COOP] taxi: the first job ended: the %s's goes on\n", host.sideOwnerGuest ? "guest" : "host");	// always on
}

// whose a side job's blips are: the fare, the destination of one driver's job are that driver's alone (two taxi jobs at once: each sees only
// where its own customer goes). Only the taxi: every other side job's blips (vigilante targets, patients, fires) show on both radars.
// Tagged with the blip's unique index, so a reused slot is not taken for the old blip
static struct { uint16 index; uint8 owner; } blipOwner[NUMRADARBLIPS];	// owner 1 host, 2 guest
void
CCoop::BlipCreated(int slot)
{
	if(slot < 0 || slot >= NUMRADARBLIPS) return;
	blipOwner[slot].index = CRadar::ms_RadarTrace[slot].m_BlipIndex;
	blipOwner[slot].owner = !isHost || !IsHostLinked() ? 0 : host.drawOwner ? host.drawOwner
		: host.inSide && host.sideNum == COOP_SIDE_TAXI ? (host.sideOwnerGuest ? 2 : 1) : 0;
	if(blipOwner[slot].owner == 2) blipOwner[slot].owner += CoopMultiCur();	// 2 the first guest, 3 the second...
	if(coopAudit && blipOwner[slot].owner)
		printf("[COOP] blip %d (type %d at %.0f %.0f) is player %d's own\n",
			slot, (int)CRadar::ms_RadarTrace[slot].m_eBlipType, CRadar::ms_RadarTrace[slot].m_vecPos.x,
			CRadar::ms_RadarTrace[slot].m_vecPos.y, blipOwner[slot].owner);
}
int
BlipOwnerOf(int slot)
{
	return slot >= 0 && slot < NUMRADARBLIPS && blipOwner[slot].owner
		&& blipOwner[slot].index == CRadar::ms_RadarTrace[slot].m_BlipIndex ? blipOwner[slot].owner
		: 0;
}
bool
CCoop::SideDrawIsGuests(void)
{
	return isHost && IsHostLinked() && (host.drawOwner ? host.drawOwner == 2 : host.inSide && host.sideNum == COOP_SIDE_TAXI && host.sideOwnerGuest);
}
bool
CCoop::SideDrawIsHosts(void)
{
	return isHost && IsHostLinked() && (host.drawOwner ? host.drawOwner == 1 : host.inSide && host.sideNum == COOP_SIDE_TAXI && !host.sideOwnerGuest);
}
// host: a dropped side job's script never reaches the end that takes its blips off the radar (the engine's mission clean-up leaves blips
// alone): the fare's or the destination's marker stayed on the driver's map for good. Every blip the driver's job made goes
static void
ClearJobBlips(uint8 owner)
{
	for(int i = 0; i < NUMRADARBLIPS; i++){
		if(!CRadar::ms_RadarTrace[i].m_bInUse || BlipOwnerOf(i) != (owner == 2 ? 2 + CoopMultiCur() : owner)) continue;
		CRadar::ClearBlip((CRadar::ms_RadarTrace[i].m_BlipIndex << 16) | i);
		printf("[COOP] taxi: the dropped job's blip %d is off the %s's map\n", i, owner == 2 ? "guest" : "host");	// always on
	}
}
bool CCoop::BlipHiddenHere(int slot){ return isHost && IsHostLinked() && BlipOwnerOf(slot) >= 2; }
bool CCoop::BlipHostOnly(int slot){ return BlipOwnerOf(slot) && BlipOwnerOf(slot) != 2 + CoopMultiCur(); }

bool CCoop::GuestSideInBank(void) { return sideMission2 && !host.sideSwapped && host.side2.ownerGuest; }
bool CCoop::GuestSideHold(void) { return GuestSideInBank() && host.side2.hold; }

void
CCoop::DropSide2(void)
{
	if(!sideMission2) return;
	CRunningScript *s = (CRunningScript*)sideMission2;
	SwapSideContexts();
	// the guest's job: its cleanup runs with the stand-in as the player, as its own end would (SideBegin); the host's police-ignore, safety
	// and controls were reset
	bool guests = host.sideOwnerGuest && host.sensor;
	if(guests){
		PlayerPush(host.sensor, PS_PED | PS_PAD);
		cleanupGuests = true;
		printf("[COOP] taxi: the guest's dropped job cleans up as the guest's: the host's camera and controls stay\n");
	}
	CTheScripts::MissionCleanUp.Process();
	if(guests){
		cleanupGuests = false;
		PlayerPop();
	}
	ClearJobBlips(host.sideOwnerGuest ? 2 : 1);
	// (the script's end switches its cab's roof light off too)
	CVehicle *cab = host.sideCarVar ? CPools::GetVehiclePool()->GetAt(*host.sideCarVar) : nil;
	if(cab && cab->IsCar()) ((CAutomobile*)cab)->bTaxiLight = false;
	CUserDisplay::OnscnTimer.Init();
	guestMissionHold = false;
	SwapSideContexts();
	if(CoopMissionIp(s->m_nIp)){
		s->RemoveScriptFromList(&CTheScripts::pActiveScripts);
		s->AddScriptToList(&CTheScripts::pIdleScripts);
	}
	sideMission2 = nil;
	host.side2.num = 0;
	host.side2.hold = false;
	printf("[COOP] taxi: the second job is dropped\n");
}

// Host, the paramedic job on: the partner carrying a patient out of its ambulance for 1.5 s fails the job for both.
static void
FailParamedicPartnerOut(void)
{
	// cleared every frame the partner is not out: a new job starts clean
	static uint32 outSince;
	int partner = host.sideOwnerGuest ? 1 : 2;
	bool out = (GameSideCarrier() & partner) && !(partner == 2 ? GuestDrives() : HostDrives());
	if(!out) outSince = 0;
	else if(!outSince) outSince = NowMs();
	else if((int32)(NowMs() - outSince) > 1500){
		// always on
		if(CTheScripts::FailCurrentMission != 2)
			printf("[COOP] ambulance: the %s got out of its ambulance with a patient: the job fails for both\n",
				partner == 2 ? "guest" : "host");
		// as FAIL_CURRENT_MISSION: the job's script goes to its end when it is back in its main loop
		CTheScripts::FailCurrentMission = 2;
	}
}

// the first job's blip handles in a new second job's variables (they start as copies): the script takes its old fare's and destination's
// blips off without having made one, and the first job's marker went off its driver's map
static void
ForgetFirstJobsBlips(void)
{
	for(auto &v : host.side2.vars){
		int slot = v & 0xFFFF;
		if(slot < NUMRADARBLIPS && CRadar::ms_RadarTrace[slot].m_bInUse && BlipOwnerOf(slot)
			&& v == (int32)(CRadar::ms_RadarTrace[slot].m_BlipIndex << 16 | slot))
			v = -1;
	}
}

// Host: a second taxi job, for the guest when otherGuest, else for the host (the host's takes the real context, the guest's the second).
static void
StartSecondTaxiJob(bool otherGuest)
{
	CRunningScript *s = CTheScripts::StartNewScript(SIZE_MAIN_SCRIPT);
	s->m_bIsMissionScript = true;
	s->m_bMissionFlag = false;
	CCoop::sideMission2 = s;
	host.side2.num = COOP_SIDE_TAXI;
	host.side2.ownerGuest = otherGuest;
	host.side2.carVar = nil;
	host.side2.hold = false;
	host.side2.mask = 0;
	for(int i = 0; i < (int)ARRAY_SIZE(taxiGlobals); i++) host.side2.vars[i] = *CTheScripts::GetPointerToScriptVariable(taxiGlobals[i]*4);
	ForgetFirstJobsBlips();
#ifdef COOP_GAME_SIDE2_START
	GameSide2Start(s, host.side2.vars);
#endif
	host.side2.cleanup.Init();
	host.side2.timer.Init();
	host.side2.storedCar = -1;
	host.side2.storedTraffic = true;
	// the host's job takes the real context, the guest's goes to the second
	if(!otherGuest){
		CCoop::SwapSideContexts();
		host.sideSwapped = false;
		SideFlags();
	}
	printf("[COOP] taxi: a second job for the %s, beside the %s's\n", otherGuest ? "guest" : "host", otherGuest ? "host" : "guest");
}

// a main script the other player set off (an interior door's walk) ends with the on-a-mission flag off: the taxi job's key to end it asks for the
// flag, and the job could not be ended any more. The job itself takes it off only in the frame it ends
static void
KeepTaxiMissionFlag(void)
{
	if(!CCoop::sideMission || host.sideNum != COOP_SIDE_TAXI || !CTheScripts::OnAMissionFlag) return;
	int32 &flag = *(int32*)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag];
	if(flag) return;
	flag = 1;
	printf("[COOP] taxi: another script took the on-a-mission flag off: on again\n");	// always on
}

void
CCoop::Side2Frame(void)
{
	if(!isHost) return;
	// the paramedic: the partner carrying a patient got out of its ambulance: the job fails for both, as the owner's leaving ends it (a
	// failure fails both)
	if(sideMission && host.sideNum == COOP_SIDE_PARAMEDIC) FailParamedicPartnerOut();
	if(sideMission2 && !IsHostLinked()){
		DropSide2();
		return;
	}
	if(!IsHostLinked()) return;
	GuestTextsFrame();
	KeepTaxiMissionFlag();
	CPad *pad = CPad::GetPad(0);
	bool keys[2] = { (pad->Mode == 3 ? pad->NewState.Square : pad->NewState.RightShock) != 0, (remote.act & COOP_ACT_MISSIONKEY) != 0 };
	// on the key's release, as the story's trigger: held into the job, the taxi script took it as "end the job" at once
	bool released[2] = { !keys[0] && host.link.side2Key[0], !keys[1] && host.link.side2Key[1] };
	host.link.side2Key[0] = keys[0];
	host.link.side2Key[1] = keys[1];
	if(sideMission2){	// its timer ticks (its variables are in the second context)
		SwapSideContexts();
		CUserDisplay::OnscnTimer.Process();
		SwapSideContexts();
		return;
	}
	if(!sideMission || host.sideNum != COOP_SIDE_TAXI || strcmp(((CRunningScript*)sideMission)->m_abScriptName, COOP_TAXI_SCRIPT) != 0) return;
	bool otherGuest = !host.sideOwnerGuest;
	CVehicle *own = host.sideCarVar ? CPools::GetVehiclePool()->GetAt(*host.sideCarVar) : nil;
	CVehicle *v = otherGuest ? GuestDrives() : HostDrives();
	bool press = released[otherGuest ? 1 : 0];
	if(!press || !v || !v->IsTaxi() || v == own) return;
	StartSecondTaxiJob(otherGuest);
}

// One mission script at a time in the engine: a contact starts nothing while the other player's own taxi job runs. Its icon stays on this
// player's map, so the player who walks up to it is told why
void
CCoop::ContactHintFrame(void)
{
	enum { CONTACT_BLIP = 5 };	// BLIP_CONTACT_POINT
	static bool said;
	bool waits = isHost ? IsHostLinked() && CTheScripts::IsPlayerOnAMission() && !OnMissionFor(false)
		: guest.guestActive && guest.link.hostsTaxiJob;
	CPlayerPed *me = waits && !CCutsceneMgr::IsRunning() ? RealHostPed() : nil;
	bool at = false;
	for(int i = 0; me && i < NUMRADARBLIPS && !at; i++){
		sRadarTrace &t = CRadar::ms_RadarTrace[i];
		at = t.m_bInUse && (int)t.m_eBlipType == CONTACT_BLIP
			&& (CVector2D(PedOrCarPos(me)) - CVector2D(t.m_vecPos)).MagnitudeSqr() < SQR(3.0f);
	}
	if(at && !said) Say("THE MISSION CAN START WHEN YOUR FRIEND'S TAXI JOB IS OVER.");
	said = at;
}

// an odd job (VC 79-96) starts: GameOddJobCommand runs its commands for both players (also from a test's launch, which skips the launcher)
void
OddJobLaunched(void *script, int n)
{
	host.oddJob = GameOddJob(n) ? script : nil;
	host.oddJobByGuest = host.oddJob && CCoop::IsHostLinked() && CCoop::runningScript
		&& (((CRunningScript*)CCoop::runningScript)->m_coop.player == 2 || CCoop::runningScript == CCoop::guestLocateScript);
	if(host.oddJob) printf("[COOP] odd job %d started by the %s\n", n, host.oddJobByGuest ? "guest" : "host");	// always on
}

// the launcher's title ("TAXI DRIVER") for the guest's taxi job: the job's own first clear takes it off right away, but that reaches only the
// guest's queues, so it stood its six seconds on the host's screen
static void
DropLauncherTitle(void)
{
	enum { JUST_NOW = 200 };	// ms: the title is printed a command or two before the launch
	uint32 now = CTimer::GetTimeInMilliseconds();
	for(int i = 0; i < NUMBIGMESSAGES; i++){
		tMessage *m = CMessages::BIGMessages[i].m_Stack;
		if(!m[0].m_pText || CoopElapsed(now, m[0].m_nStartTime) > JUST_NOW) continue;
		memset(m, 0, sizeof(CMessages::BIGMessages[i].m_Stack));
		printf("[COOP] the launcher's title for the guest's taxi job taken off this screen\n");
	}
}

void
CCoop::SideMissionLaunched(void *script, int n)
{
	sideMission = nil;
	host.sideCarVar = nil;
	guestMissionHold = false;
	host.sideMask = 0;
	OddJobLaunched(script, n);
	n = CoopSideNum(n);
	if(!n || !IsHostLinked()) return;
	CVehicle *gv = GuestDrives();
	if(n >= COOP_SIDE_KEY_FIRST) host.sideOwnerGuest = gv && host.sideKeyByGuest;	// key-started: whoever pressed it
	// off-road, Mayhem: started by being in the model in the zone: whoever passed the launcher's IS_PLAYER_IN_MODEL (the host first);
	// comparing the two cars' models would give it to a guest in any other model than the host's
	else{
		CRunningScript *launcher = (CRunningScript*)runningScript;
		host.sideOwnerGuest = gv && launcher && launcher->m_coop.player == 2;
	}
	if(n > COOP_SIDE_TAXI && !host.sideOwnerGuest) return;	// a game's further jobs (SA: burglary, pimping): the host's own stay ordinary missions
	sideMission = script;
	host.sideNum = n;
	if(n == COOP_SIDE_TAXI && host.sideOwnerGuest) DropLauncherTitle();
	GameSideReset();
	printf("[COOP] side mission %d started by the %s\n", n, host.sideOwnerGuest ? "guest: it runs with the guest as the player" : "host");
}

void
CCoop::SideStoredCar(int32 *var)
{
	host.sideCarVar = var;
}

void
CCoop::SideBegin(bool asPartner)
{
	host.inSide = true;
	host.sideAsGuest = host.sideOwnerGuest != asPartner;
	if(!host.sideAsGuest) return;
	PlayerPush(host.sensor, PS_PED | PS_PAD);
	if(coopAudit){
		static uint32 lastSaid;
		if(CoopEvery(lastSaid, 2000)){
			CRunningScript *sc = (CRunningScript*)sideMission;
			CVector sp = CWorld::Players[0].GetPos();
			CVehicle *sv = host.sensor->bInVehicle ? host.sensor->m_pMyVehicle : nil;
			printf("[COOP] guest's side mission %.8s at %d, the guest's stand-in in a car %d (%s, player 0 at %.1f %.1f %.1f, is the stand-in %d)\n",
				sc->m_abScriptName, (int)(sc->m_nIp - SIZE_MAIN_SCRIPT), host.sensor->bInVehicle,
				sv ? CModelInfo::GetModelInfo(sv->GetModelIndex())->GetModelName() : "-", sp.x, sp.y, sp.z,
				CWorld::Players[0].m_pPed == host.sensor);
		}
	}
	CPad::GetPad(0)->DisablePlayerControls = host.sideMask;
	scriptHoldsPlayer = guestMissionHold;
	host.sideTexts = host.sideNum == COOP_SIDE_TAXI;
	if(host.sideTexts) SwapGuestTexts();
}

void
CCoop::SideEnd(void)
{
	host.inSide = false;
	if(host.sideAsGuest){
		if(host.sideTexts) SwapGuestTexts();
		host.sideTexts = false;
		if(guestMissionHold != scriptHoldsPlayer)
			printf("[COOP] guest's side mission %s the guest's controls\n", scriptHoldsPlayer ? "holds" : "releases");
		guestMissionHold = scriptHoldsPlayer;
		host.sideMask = CPad::GetPad(0)->DisablePlayerControls;
		PlayerPop();
	}
	if(!sideMission && host.sideNum){	// it ended (TERMINATE_THIS_SCRIPT)
		host.sideNum = 0;
		guestMissionHold = false;
		printf("[COOP] side mission ended\n");
	}
}

// More taxi destinations: the TAXI script draws its destination with GENERATE_RANDOM_INT_IN_RANGE and walks a
// chain of IFs, each setting the drop-off area and printing its text (III: 1 11 / 11 21 / 21 27 a island into $398, the area a box
// $1461-$1466; VC: 1 16 into $372, one list for the mainland and one for the beach chosen by the player's zone, the area a point
// $6725-$6727 the taxi stops within 4 m of). COOP_TAXI_EXTRAS more a region are drawn with the vanilla ones (coop_sidejob_game.cpp):
// an extra pick sets the area here, prints its own line and stores a number no IF matches, so the script goes on with this area (blip,
// fare from the distance, drop-off locate). Boxes are in the kerb lane beside each place (the car path node moved toward the nearest
// pavement node on the place's side), probed for ground in the engine (COOP_TAXISURVEY / COOP_TAXIPROBE). A pick within 250 m of
// the taxi, or the other taxi job's current destination, is drawn again.
// extra destination i (island*20 + k): box x1 y1 z1 x2 y2 z2
bool
CCoop::TaxiDestGet(int i, float *box, const char **name, const char **where)
{
	int nx = COOP_TAXI_EXTRAS;
	if(i < 0 || i >= COOP_TAXI_REGIONS*nx) return false;
	const TaxiDest &d = GameTaxiDest(i/nx, i%nx);
	box[0] = d.x - d.hx;
	box[1] = d.y - d.hy;
	box[2] = d.zlo;
	box[3] = d.x + d.hx;
	box[4] = d.y + d.hy;
	box[5] = d.zhi;
	*name = d.name;
	*where = d.where;
	return true;
}

void
CCoop::SideFarePicked(CPed *ped)
{
	auto &r = host.link.recentFares;
	int k = 0;
	for(int i = 1; i < (int)ARRAY_SIZE(r); i++) if(r[i].at < r[k].at) k = i;	// the oldest
	r[k].ped = CPools::GetPedRef(ped);
	r[k].at = NowMs();
}

bool
CCoop::SideFareRecent(CPed *ped)
{
	int32 h = CPools::GetPedRef(ped);
	for(auto &f : host.link.recentFares)
		if(f.at && f.ped == h && (int32)(NowMs() - f.at) < 120000) return true;
	return false;
}

// Host, both taxi jobs running: the destination of the other job (its variables sit in the bank while this one runs) into ox, oy;
// true when it has one.
static bool
OtherTaxiDest(void *script, float &ox, float &oy)
{
	bool other = false;
	if(CCoop::sideMission2 && (script == CCoop::sideMission || script == CCoop::sideMission2)){
		int ix = BankSlot(COOP_TAXI_DEST_X), iy = BankSlot(COOP_TAXI_DEST_Y);
		if(ix >= 0 && iy >= 0){
			memcpy(&ox, &host.side2.vars[ix], 4);
			memcpy(&oy, &host.side2.vars[iy], 4);
			other = ox != 0.0f || oy != 0.0f;
		}
	}
	return other;
}

// Host: the on-screen line naming an extra taxi destination d (region isl, extra destination extra), made once and kept.
static wchar *
TaxiDestText(int isl, int extra, const TaxiDest &d)
{
	static wchar texts[COOP_TAXI_REGIONS][COOP_TAXI_EXTRAS][128];
	wchar *t = texts[isl][extra];
	if(!t[0]){
		char a[128];
		snprintf(a, sizeof(a), "~g~Destination ~w~'%s' ~g~%s.", d.name, d.where);
		for(int k = 0; ; k++){
			t[k] = (uint8)a[k];
			if(!a[k]) break;
		}
	}
	return t;
}

bool
CCoop::TaxiDestination(void *script, int lo, int hi, int *out)
{
	CRunningScript *sc = (CRunningScript*)script;
	if(strcmp(sc->m_abScriptName, COOP_TAXI_SCRIPT) != 0) return false;
	int isl = GameTaxiRegion(lo, hi);
	if(isl < 0) return false;
	int nv = hi - lo, nx = COOP_TAXI_EXTRAS;
	// the other taxi job's destination: its $1467/$1468 sit in the bank while this one runs
	float ox = 0.0f, oy = 0.0f;
	bool other = OtherTaxiDest(script, ox, oy);
	CVector me = FindPlayerCoors();
	// test only: each draw takes the next of a list of extra destinations N,N,... (region*COOP_TAXI_EXTRAS + k)
	const char *force = taxiDest;
	// test only: the destinations of the list used so far in this process
	static int forceUsed;
	char forceBuf[16];
	if(force){
		const char *p = force;
		for(int k = 0; k < forceUsed && p; k++){
			p = strchr(p, ',');
			if(p) p++;
		}
		if(p && *p){
			snprintf(forceBuf, sizeof(forceBuf), "%d", atoi(p));
			force = forceBuf;
		} else force = nil;
	}
	for(int tries = 0; tries < 30; tries++){
		int r = CGeneral::GetRandomNumberInRange(0, nv + nx);
		if(force && atoi(force)/nx == isl){
			r = nv + atoi(force) % nx;
			force = nil;
			tries = 29;
			forceUsed++;
		}
		if(r < nv){
			const float *c = GameTaxiVanilla(isl, lo, r);
			if(other && Abs(c[0] - ox) < 1.0f && Abs(c[1] - oy) < 1.0f && tries < 29) continue;
			*out = lo + r;
			return true;
		}
		// never a place the story still keeps shut, not on the last try either: the script then draws one of its own
		if(!GameTaxiDestOpen(isl, r - nv)) continue;
		const TaxiDest &d = GameTaxiDest(isl, r - nv);
		if(tries < 29
			&& ((CVector2D(d.x, d.y) - CVector2D(me)).Magnitude() < COOP_FARE_MIN_M || (other && Abs(d.x - ox) < 1.0f && Abs(d.y - oy) < 1.0f)))
			continue;
		GameTaxiSetArea(d);
		wchar *t = TaxiDestText(isl, r - nv, d);
		CMessages::AddMessageJumpQ(t, 5000, 1);
		*out = 100 + isl*nx + (r - nv);
		// always on
		printf("[COOP] taxi destination: extra %d '%s' %s (%.0f %.0f), %.0f m from the taxi\n",
			isl*nx + (r - nv), d.name, d.where, d.x, d.y, (CVector2D(d.x, d.y) - CVector2D(me)).Magnitude());
		return true;
	}
	return false;
}

bool
CCoop::GuestOwnsCamera(void)
{
	// before GuestScript: once the host fell off the jump bike the script's checks pass for the guest alone
	if(int jumper = StuntJumper()) return jumper == 2;
	return (host.inSide && host.sideAsGuest) || GuestScript();
}

// The unique stunt jump's scene (slow motion, a fixed camera on the car) is the jump car's alone: linked, its time scale is not touched
// (one world clock for both: slowed, the other player's game slowed too), its camera moves the screens of the players in that car only
// (the guest's through the replayed events, which a host's jump without the guest aboard does not send). 3: both ride in it.
// The engine lowercases script names (SCRIPT_NAME): a name in capitals never matches, and both players would get the slow motion and the camera.
// Who jumps is settled when the scene begins (its slow motion comes before its camera): asked again at the scene's end, a player who fell off
// the jump bike meanwhile was no jumper any more, and its screen never got its camera back.
static int stuntJumper;

int
CCoop::StuntJumper(void)
{
	if(!isHost || coopState != COOP_LINKED || !runningScript) return 0;
	return strcmp(((CRunningScript*)runningScript)->m_abScriptName, "usj") == 0 ? stuntJumper : 0;
}

void
CCoop::StuntSceneBegins(void)
{
	if(!runningScript) return;
	CRunningScript *s = (CRunningScript*)runningScript;
	if(strcmp(s->m_abScriptName, "usj") != 0) return;
	CVehicle *v = FindPlayerVehicle();
	stuntJumper = !isHost || coopState != COOP_LINKED ? 0
		: v && proxy && proxy->bInVehicle && proxy->m_pMyVehicle == v ? 3
		: s->m_coop.car == 2 ? 2 : 1;
}

// The safehouse's save script: the guest alone on the cassette passed its area check (guestLocateScript), its save menu is skipped, and
// the rest of the sequence took the host for the player: the host was locked, faded and teleported to the door while the guest stood
// on the spot, so the script would run again at once, for ever.
bool
CCoop::GuestScript(void)
{
	if(!isHost || coopState != COOP_LINKED || !runningScript) return false;
	if(runningScript == host.link.shopVisit) return true;	// the guest's shop visit (RunShopCommand)
	CRunningScript *rs = (CRunningScript*)runningScript;
	// (per script: the global guestLocateScript was overwritten by any other script's locate while the save point's script waited on its
	// door)
	if(!rs->m_coop.guestLocate) return false;
	// a contact's trigger made the player safe for a cutscene: the mission's fade and start are both players' (the guest's start skipped
	// the host's fade: the mission loaded on a visible world)
	if(rs->m_coop.sceneStart) return false;
	return ((CRunningScript*)runningScript)->m_nIp < SIZE_MAIN_SCRIPT;
}

// A save point the host reached: right after the check that passed, the script jumps past the visit if it failed (GOTO_IF_FALSE 0x004D).
// VC then calls (GOSUB 0x0050) the routine all save points share, which opens the save menu (ACTIVATE_SAVE_MENU 0x03D8) a few commands in,
// before its RETURN (0x0051); III's three scripts open it themselves (with a WAIT 0 after it) before the place that jump leads to
static bool
SaveMenuAhead(const CRunningScript *s)
{
	uint32 ip = s->m_nIp;
	if(ip + 14 > SIZE_MAIN_SCRIPT) return false;
	const uint8 *b = (const uint8*)&CTheScripts::ScriptSpace[ip];
	if(b[0] != 0x4D || b[1] != 0x00 || b[2] != 0x01) return false;	// 1: an int32 argument
	uint32 at;
	if(b[7] != 0x50 || b[8] != 0x00 || b[9] != 0x01){
		static const uint8 menu[] = { 0xD8, 0x03, 0x01, 0x00, 0x04, 0x00 };	// ACTIVATE_SAVE_MENU, WAIT 0
		memcpy(&at, b + 3, sizeof(at));
		if(at <= ip || at > ip + 600 || at >= SIZE_MAIN_SCRIPT) return false;
		for(uint32 i = 7; ip + i + sizeof(menu) <= at; i++) if(memcmp(b + i, menu, sizeof(menu)) == 0) return true;
		return false;
	}
	memcpy(&at, b + 10, sizeof(at));
	enum { SCAN_BYTES = 64 };	// how far past the jump the save menu's command is looked for
	if(at >= SIZE_MAIN_SCRIPT - (SCAN_BYTES + 1)) return false;
	b = (const uint8*)&CTheScripts::ScriptSpace[at];
	for(int i = 0; i < SCAN_BYTES; i++){
		if(b[i] == 0xD8 && b[i + 1] == 0x03) return true;
		if(b[i] == 0x51 && b[i + 1] == 0x00) return false;
	}
	return false;
}

void
CCoop::SavePointCheck(void *script, bool byHost)
{
	if(!IsHostLinked()) return;
	if(byHost && SaveMenuAhead((CRunningScript*)script)){
		if(host.link.saveVisit != script)
			printf("[COOP] %.8s: the host is at a save point, its hold, fade and camera are the host's alone\n",	// always on
				((CRunningScript*)script)->m_abScriptName);
		host.link.saveVisit = script;
	}
	else if(host.link.saveVisit == script) host.link.saveVisit = nil;
}

bool
CCoop::HostSaving(void)
{
	return isHost && IsHostLinked() && runningScript && runningScript == host.link.saveVisit;
}

bool
CCoop::GuestShopping(void)
{
	return isHost && IsHostLinked() && runningScript && runningScript == host.link.shopVisit;
}
bool CCoop::guestButtons;

bool
CCoop::GuestButton(int button)	// host, in the guest's shop visit: the guest's menu keys (IS_BUTTON_PRESSED 0 n), the host's do not count
{
	// (5, 7: in a vehicle LEFT/RIGHT are the look keys; 17: the car-gun key)
	uint16 bit = button == 10 || button == 5 ? COOP_ACT_LEFT : button == 11 || button == 7 ? COOP_ACT_RIGHT
		: button == 15 ? COOP_ACT_TRIANGLE : button == 16 ? COOP_ACT_CROSS : button == 17 ? COOP_ACT_FIRE : 0;
	return (remote.act & bit) != 0;
}

// A said-once log ring: false when an entry `same` accepts is in the ring already, else `entry` takes the oldest place and true
template<class Entry, size_t N, class Same>
static bool
NewInRing(Entry (&ring)[N], int &next, Same same, const Entry &entry)
{
	for(size_t i = 0; i < N; i++) if(same(ring[i])) return false;
	ring[next] = entry;
	next = (next + 1) % N;
	return true;
}

// ---------------------------------------------------------------- one script command: whose it is, and who it runs as
// a script back at a place: its position and the compare state a command leaves (the NOT flag stays as it is)
static void
SetScriptPlace(CRunningScript *s, uint32 ip, bool cond, uint16 andOr)
{
	s->m_nIp = ip;
	s->m_bCondResult = cond;
	s->m_nAndOrState = andOr;
}

// the command again from its start; the caller has the other player in
int8
RetryCommand(CRunningScript *s, const CommandStart &at)
{
	SetScriptPlace(s, at.ip, at.cond, at.andOr);
	CCoop::CompareBegin();
	return s->ProcessOneCommandInner();
}

// a side mission runs as its owner (GameSideCommand: the game's own rules)
static int8
RunSideCommand(CRunningScript *s, const CommandStart &at, int32 cmd)
{
	int8 r;
	if(s == CCoop::sideMission && GameSideCommand(s, at, cmd, &r)){
		CCoop::SideAfterCommand();
		return r;
	}
	CCoop::CompareBegin();
	CCoop::SideBegin(false);
	r = s->ProcessOneCommandInner();
	CCoop::SideEnd();
	if(s == CCoop::sideMission && CCoop::SideTryPartner(cmd)){
		CCoop::SideBegin(true);
		r = RetryCommand(s, at);
		CCoop::SideEnd();
		if(!CCoop::GuestCheckFailed())
			CCoop::SideSwitchOwner();
	}
	CCoop::SideAfterCommand();	// this job ended with a second taxi job running: that one takes over
	return r;
}

// A mission's locate of a player in a car at one of its peds, who rides with and follows no player yet: the ped is about to be picked up. nil: no
// such check
static CPed *
PickupLocate(CRunningScript *s, const CommandStart &at)
{
	static const int IN_CAR_CHAR_2D = 0xEB, IN_CAR_CHAR_3D = 0xFD;
	uint32 ip = at.ip;
	int32 cmd = (uint16)CTheScripts::Read2BytesFromScript(&ip);	// (negated: no match)
	if(!s->m_bIsMissionScript || !host.sensor || (cmd != IN_CAR_CHAR_2D && cmd != IN_CAR_CHAR_3D)) return nil;
	s->CollectParameters(&ip, 2);
	CPed *p = CPools::GetPedPool()->GetAt(ScriptParams[1]);
	if(!p || p->CharCreatedBy != MISSION_CHAR || p->DyingOrDead()) return nil;
	CVehicle *in = p->bInVehicle ? p->m_pMyVehicle : nil;
	if(in && (in == host.sensor->m_pMyVehicle || in == FindPlayerVehicle())) return nil;
	CPed *l = p->m_leader;
	return l && (l == CCoop::RealHostPed() || l == host.sensor || l == proxy || CoopMultiIsSensor(l) || CoopMultiIsProxy(l)) ? nil : p;
}
// the last of those that passed
static struct {
	CRunningScript *s;
	uint32 frame, ip;
	CPed *ped;
} pickedUp;

// the guest is the one in the car this command stores. STORE_CAR_PLAYER_IS_IN_NO_SAVE is the stunt scripts' poll (USJ, HJ): with both
// players in cars, each car every other call
static bool
StoresGuestsCar(CRunningScript *s, int32 cmd)
{
	// the swap stores the stand-in's car: none (the guest just respawned, its avatar still seated in the wreck) stores -1 and a script's
	// GET_CAR_SPEED crashes the host
	bool sensorIn = host.sensor && host.sensor->bInVehicle && host.sensor->m_pMyVehicle;
	if(cmd == COMMAND_STORE_CAR_PLAYER_IS_IN){
		if(!sensorIn) return false;
		if(!FindPlayerVehicle()) return true;
		// both in cars, a mission asks: the car its own peds ride in or walk to, when that is the guest's alone (three peds in the guest's car, the host's
		// empty car elsewhere: storing that one would tell the peds to leave a car they are not in, and they would never get out)
		if(s->m_bIsMissionScript){
			// a ped is being picked up: the car of the player it is about to follow, whoever the mission's other peds ride with (Luigi's girls,
			// one in each player's car: the other car stored, the script waits for good for her to sit in it)
			if(pickedUp.s == s && pickedUp.frame == (uint32)frames && (uint32)(s->m_nIp - pickedUp.ip) < 1024){
				CPed *leader = CCoop::GroupLeader(pickedUp.ped, CCoop::RealHostPed());
				if(leader == host.sensor) return true;
				if(leader == CCoop::RealHostPed()) return false;
			}
			CVehicle *gv = host.sensor->m_pMyVehicle, *hv = FindPlayerVehicle();
			int withGuest = 0, withHost = 0;
			ForEachPed([&](CPed *p){
				if(p->IsPlayer() || p == proxy || p == host.sensor || p->CharCreatedBy != MISSION_CHAR || p->DyingOrDead()) return;
				CVehicle *c = p->bInVehicle ? p->m_pMyVehicle
					: (p->m_objective == OBJECTIVE_ENTER_CAR_AS_PASSENGER
						|| p->m_objective == OBJECTIVE_ENTER_CAR_AS_DRIVER) ? p->m_carInObjective
					: nil;
				if(c && c == gv) withGuest++; else if(c && c == hv) withHost++;
			});
			if(withGuest && !withHost){
				static uint32 said;
				if(CoopEvery(said, 2000)){
					printf("[COOP] %.8s stores the guest's car: %d of the mission's peds ride in it, none in the host's\n",
						s->m_abScriptName, withGuest);
				}
				return true;
			}
			if(withHost && !withGuest) return false;
		}
		// both in cars: the guest's when the check just before it (this frame, within 1024 bytes) was the guest's alone. Storing the host's car, parked
		// elsewhere, when the guest stopped by a girl would have her board the guest's while the script waits for her in the host's for good. 1024 bytes, not
		// 256: a pickup check can sit 344 bytes before the store, and the host's car parked elsewhere would be counted for seats
		return s->m_coop.guestOnlyFrame == (uint32)frames && (uint32)(s->m_nIp - s->m_coop.guestOnlyIp) < 1024;
	}
	if(cmd != COMMAND_STORE_CAR_PLAYER_IS_IN_NO_SAVE || !sensorIn) return false;
	if(!FindPlayerVehicle()) return true;
	CVector pos;
	bool inVeh = false, stopped;
	return (s->m_coop.stuntTurn = !s->m_coop.stuntTurn) && CCoop::PlayerCandidate(1, &CWorld::Players[0], &pos, &inVeh, &stopped) && inVeh;
}

// a mission check on "the player" also passes when the guest satisfies it
// A check of what the player rides in (VC: a boat, a heli, a plane, anything flying) qualifies the check beside it ("stopped in a car at the marker,
// and not in a boat"), so "either player passes" answers for the wrong one: the host flying overhead would refuse the guest's car at the marker, the guest's
// boat end the host's stunt bonuses. It is asked of one player: the one this script's last passed check named this frame, else the host when it rides
// anything, else the guest. The main script's stunt polls with both players riding (each every other pass, StoresGuestsCar) ask the one whose pass it
// is, and a pass the answer is yes to (the script drops it there) makes the next one the other's. An interior door's script is always the
// host's: it asks for a bike once its fade is black, and the guest's, ridden elsewhere, was taken for the host's: deleted under the guest,
// the guest moved to the door, and the host left in the dark (the rest of the script ran as the guest's).
static int8
RunKindCheck(CRunningScript *s, const CommandStart &at)
{
	bool sensorIn = host.sensor && host.sensor->bInVehicle && host.sensor->m_pMyVehicle;
	bool doors = CCoop::DoorScript();
	bool poll = !doors && !s->m_bIsMissionScript && sensorIn && FindPlayerVehicle();
	bool asGuest = doors ? false
		: poll ? !s->m_coop.stuntTurn
		: host.link.checkSubject.s == s && host.link.checkSubject.frame == (uint32)frames ? host.link.checkSubject.guest
		: !FindPlayerVehicle();
	int8 r;
	CCoop::CompareBegin();
	if(asGuest && CCoop::SensorSwap(true)){
		r = s->ProcessOneCommandInner();
		CCoop::SensorSwap(false);
	}else{
		asGuest = false;
		r = s->ProcessOneCommandInner();
	}
	bool yes = CCoop::GuestCheckPassed();
	if(!yes && !doors && CCoop::GuestCheckFailed()) CoopMultiProbe(s, at.ip, at.cond, at.andOr);
	if(poll && yes) s->m_coop.stuntTurn = !s->m_coop.stuntTurn;
	if(coopAudit){
		uint8 key = 1 + asGuest*2 + yes;
		auto asked = [&](const decltype(host.link.kindSaid[0]) &said){
			return said.ip == (uint32)at.ip && said.key == key;
		};
		if(NewInRing(host.link.kindSaid, host.link.kindSaidNext, asked, { (uint32)at.ip, key }))
			printf("[COOP] %.8s: what the player rides in, asked of the %s at %d: %d\n",
				s->m_abScriptName, asGuest ? "guest" : "host", (int)at.ip, (int)yes);
	}
	return r;
}

// A mission's "seen out of the car" test is two checks of one player: not in a car (or not in the model) and inside an area. Each of them
// taking either player, the host in the car would answer the first for the guest on foot in the area, and nothing would fail. In a mission script such a pair
// is asked of one player: - NOT in-car check with an area check next in the same AND: when one player alone is out of the car, the area check asks that one;
// - an area check that passed, then a NOT in-car check this frame within 128 bytes: it asks the players inside that area.
static bool
InCarCheck(int32 cmd)
{
	return cmd == COMMAND_IS_PLAYER_IN_ANY_CAR || cmd == COMMAND_IS_PLAYER_IN_MODEL || cmd == COMMAND_IS_PLAYER_IN_CAR;
}
static bool AreaCheck(int32 cmd) { return cmd == COMMAND_IS_PLAYER_IN_AREA_2D || cmd == COMMAND_IS_PLAYER_IN_AREA_3D; }
static int32
CommandAt(uint32 ip, bool *negated)
{
	int32 w = (uint16)CTheScripts::Read2BytesFromScript(&ip);
	*negated = (w & 0x8000) != 0;
	return w & 0x7FFF;
}

struct CheckResult { uint32 ip; bool cond; uint16 andOr; CoopScriptState coop; void *locate; bool raw; };
static CheckResult
KeepCheck(CRunningScript *s)
{
	CheckResult k = { s->m_nIp, s->m_bCondResult, s->m_nAndOrState, s->m_coop, CCoop::guestLocateScript, CCoop::GuestCheckPassed() };
	return k;
}
static void
PutCheck(CRunningScript *s, const CheckResult &k)
{
	SetScriptPlace(s, k.ip, k.cond, k.andOr);
	s->m_coop = k.coop;
	CCoop::guestLocateScript = k.locate;
	CCoop::CompareBegin();
	CCoop::NoteCompare(k.raw);
}

// a mission's positive area check: who it asks (0 either player)
static uint8
AreaAsks(CRunningScript *s, const CommandStart &at, bool *area)
{
	bool negated;
	*area = s->m_bIsMissionScript && host.sensor && AreaCheck(CommandAt(at.ip, &negated)) && !negated;
	uint8 only = *area && host.link.pairCheck.s == s && host.link.pairCheck.frame == (uint32)frames
		&& host.link.pairCheck.ip == at.ip ? host.link.pairCheck.only
		: 0;
	if(*area) host.link.pairCheck.s = nil;
	return only;
}

// a check passed (the script's player is the one that passed it): did the other player pass it too. The checks right after it in the
// same script and frame ask only those players (SubjectOnly): a script's chain of checks is about one player. Asked of each player alone, a
// stopped host would pass IS_PLAYER_STOPPED after the guest's locate, a host in a car anywhere and the guest on foot in the zone would end
// a delivery loop, and a mission could start for nobody.
static void
AreaPassed(CRunningScript *s, const CommandStart &at, uint8 only, bool area)
{
	uint8 mask = only ? only : s->m_coop.player == 2 ? 2 : 1;
	if(mask == 1 && !only && !CCoop::CompanionWithHostOnly() && !CCoop::DoorScript()
		&& !(s->m_nIp < SIZE_MAIN_SCRIPT && CCoop::GuestMarkerHeld())){
		CheckResult k = KeepCheck(s);
		if(CCoop::SensorSwap(true)){
			RetryCommand(s, at);
			CCoop::SensorSwap(false);
			if(CCoop::GuestCheckPassed()) mask = 3;
		}
		PutCheck(s, k);
	}
	host.link.pairCheck.s = s;
	host.link.pairCheck.frame = frames;
	host.link.pairCheck.ip = at.ip;
	host.link.pairCheck.only = 0;
	host.link.pairCheck.mask = mask;
	host.link.pairCheck.area = area;
	host.link.pairCheck.focus = CWorld::Players[0].m_pPed;
	auto &L = host.link;
	int n = L.subjN;
	// a later check of the same block: who passed it too
	if(n > 0 && L.subj[n-1].s == s && L.subj[n-1].frame == (uint32)frames && L.subj[n-1].target == 0
		&& L.subj[n-1].focus == CWorld::Players[0].m_pPed){
		L.subj[n-1].mask = mask;
		return;
	}
	if(n == (int)ARRAY_SIZE(L.subj)){
		memmove(&L.subj[0], &L.subj[1], sizeof(L.subj[0])*(n-1));
		n--;
	}
	L.subj[n].s = s;
	L.subj[n].focus = CWorld::Players[0].m_pPed;
	L.subj[n].frame = frames;
	L.subj[n].ip = at.ip;
	L.subj[n].target = 0;
	L.subj[n].mask = mask;
	L.subjN = n + 1;
}

// GOTO_IF_FALSE of s: the block of its newest subject ends, its then-branch runs up to the jump's target (a nested IF in it asks the same players;
// an IF at the target or after it is the script's next question, about anyone)
static void
SubjectBlockEnds(CRunningScript *s, const CommandStart &at)
{
	auto &L = host.link;
	if(L.subjN == 0) return;
	auto &e = L.subj[L.subjN-1];
	if(e.s != s || e.frame != (uint32)frames || e.target) return;
	uint32 ip = at.ip + 2;
	s->CollectParameters(&ip, 1);
	e.target = ScriptParams[0] >= 0 ? ScriptParams[0] : SIZE_MAIN_SCRIPT - ScriptParams[0];
	if(e.target <= e.ip) e.target = at.ip + 1;	// a jump back (a loop's test): only its own block
}

// the players a check of this script passed this frame, when this check lies in that check's block or its then-branch (before its
// GOTO_IF_FALSE's target): this one asks only them; 0 either
static uint8
SubjectOnly(CRunningScript *s, const CommandStart &at)
{
	if(!host.sensor) return 0;
	auto &L = host.link;
	for(int i = L.subjN - 1; i >= 0; i--){
		auto &e = L.subj[i];
		// (focus: a script run twice a frame, once as each player, is two chains)
		if(e.s != s || e.frame != (uint32)frames || e.focus != CWorld::Players[0].m_pPed) continue;
		if(at.ip <= e.ip || (e.target && at.ip >= e.target) || at.ip - e.ip > 4096) continue;	// not inside that block or its then-branch
		return e.mask == 1 || e.mask == 2 ? e.mask : 0;
	}
	return 0;
}

// a mission's "not in a car" check as one of a pair; true: run here (*r its result)
static bool
RunPairCheck(CRunningScript *s, const CommandStart &at, int8 *r)
{
	bool negated, nextNegated;
	if(!s->m_bIsMissionScript || !host.sensor || !InCarCheck(CommandAt(at.ip, &negated)) || !negated || CCoop::CompanionWithHostOnly())
		return false;
	bool mine = host.link.pairCheck.s == s && host.link.pairCheck.frame == (uint32)frames;
	uint8 mask = mine && host.link.pairCheck.area && at.ip > host.link.pairCheck.ip
		&& at.ip - host.link.pairCheck.ip < 128 ? host.link.pairCheck.mask
		: 0;
	bool before = at.andOr >= 2 && at.andOr <= 8;	// ANDS_2..ANDS_8: an AND with a check still to come, which may be the area's
	if(!mask && !before) return false;
	CCoop::CompareBegin();
	*r = s->ProcessOneCommandInner();	// the host
	bool hostOut = !CCoop::GuestCheckPassed();
	before = before && AreaCheck(CommandAt(s->m_nIp, &nextNegated)) && !nextNegated;
	if(before) mask = 0;
	else if(!mask){	// no pair: the usual either-player check
		SetScriptPlace(s, at.ip, at.cond, at.andOr);
		return false;
	}
	if(mask == 1) return true;
	CheckResult k = KeepCheck(s);
	if(!CCoop::SensorSwap(true)) return true;
	int8 gr = RetryCommand(s, at);
	bool guestOut = !CCoop::GuestCheckPassed();
	CCoop::SensorSwap(false);
	if(mask == 2 || (guestOut && !hostOut)) *r = gr; else PutCheck(s, k);
	if(before){
		host.link.pairCheck.s = s;
		host.link.pairCheck.frame = frames;
		host.link.pairCheck.ip = s->m_nIp;
		host.link.pairCheck.only = hostOut == guestOut ? 0 : hostOut ? 1 : 2;
		host.link.pairCheck.mask = 0;
		host.link.pairCheck.area = false;
	}
	if(guestOut && !hostOut){
		// always on
		if(CoopEvery(host.link.pairCheck.said, 2000)){
			printf("[COOP] %.8s: the check at %d finds the guest out of the car the host is in\n",
				s->m_abScriptName, (int)(at.ip - SIZE_MAIN_SCRIPT));
		}
	}
	return true;
}

static uint8 checkOnly;	// RunPlayerCheck asks one player only (1 host, 2 guest): the locate loops do not try the other (PlayerCandidate)

// A STORE_CAR_PLAYER_IS_IN with both players in cars, decided for the host, just before a check only the guest passed (a script that stores the car
// first and asks who stopped after would otherwise keep the host's car wherever it was): stored again as the guest's
static struct { CRunningScript *s; uint32 frame, ip; } hostStore;
static void
StoredGuestsCarAfterAll(CRunningScript *s, const CommandStart &at)
{
	if(hostStore.s != s || hostStore.frame != (uint32)frames || at.ip <= hostStore.ip || at.ip - hostStore.ip > 64) return;
	hostStore.s = nil;
	if(!host.sensor || !host.sensor->bInVehicle || !host.sensor->m_pMyVehicle) return;
	uint32 ip = s->m_nIp;
	bool cond = s->m_bCondResult, notFlag = s->m_bNotFlag;
	uint16 andOr = s->m_nAndOrState;
	s->m_nIp = hostStore.ip;
	if(CCoop::SensorSwap(true)){
		s->ProcessOneCommandInner();
		CCoop::SensorSwap(false);
	}
	SetScriptPlace(s, ip, cond, andOr);
	s->m_bNotFlag = notFlag;
	s->m_coop.guestOnlyIp = at.ip;
	s->m_coop.guestOnlyFrame = frames;
	// always on
	printf("[COOP] %.8s: the car stored at %d is the guest's after all: only the guest passed the check after it\n",
		s->m_abScriptName, (int)hostStore.ip);
}

bool CCoop::CheckMayAskGuest(void) { return checkOnly != 1; }

// the script whose check asks is a mission script (RunPlayerCheck sets it): the rule is the mission's own; the world's scripts (the fish
// factory gate, garages, shops) count the guest whoever the mission's peds follow (a gate would stay shut for the guest's van)
static bool companionScope = true;

// Host, COOP_AUDIT: a check asked of one player alone (only: 1 host, 2 guest) and its raw result, on change or every 2 s.
static void
AuditOnePlayerCheck(CRunningScript *s, const CommandStart &at, uint8 only)
{
	static uint32 saidIp, saidAt;
	static bool saidRes;
	bool res = CCoop::GuestCheckPassed();
	if(saidIp != at.ip || saidRes != res || !saidAt || (int32)(NowMs() - saidAt) > 2000){
		saidIp = at.ip;
		saidRes = res;
		saidAt = NowMs();
		CVector sp = host.sensor ? PedOrCarPos(host.sensor)
			: CVector(0,0,0);
		printf("[COOP] %.8s: the check at %d asked of the %s alone: %d (raw; stand-in at %.1f %.1f %.1f in car %d, params %.1f %.1f %.1f)\n",
			s->m_abScriptName, (int)(at.ip - SIZE_MAIN_SCRIPT), only == 2 ? "guest" : "host", (int)res, sp.x, sp.y, sp.z,
			host.sensor ? (int)host.sensor->InVehicle() : -1, *(float*)&ScriptParams[1], *(float*)&ScriptParams[2],
			*(float*)&ScriptParams[3]);
	}
}

// Host: a check asked of both players (only 0) that failed for the host, asked again as the guest (the stand-in swapped in) where the
// rules let the guest count; the command's result r, or the retry's when it ran.
static int8
RetryCheckAsGuest(CRunningScript *s, const CommandStart &at, uint8 only, int8 r)
{
	if(CCoop::GuestCheckFailed() && !only && !CCoop::DoorScript() && !(s->m_nIp < SIZE_MAIN_SCRIPT && CCoop::GuestMarkerHeld())
		&& !CCoop::CompanionWithHostOnly() && CCoop::SensorSwap(true)){
		r = RetryCommand(s, at);
		CCoop::SensorSwap(false);
		if(CCoop::GuestCheckPassed()){
			CCoop::ScriptPlayer(s, 1);
			s->m_coop.guestOnlyIp = at.ip;
			s->m_coop.guestOnlyFrame = frames;
			if(coopAudit){
				auto passed = [&](const decltype(host.link.guestCheck[0]) &said){
				return said.s == s && said.ip == (uint32)at.ip;
			};
				if(NewInRing(host.link.guestCheck, host.link.guestCheckNext, passed, { s, (uint32)at.ip }))
					printf("[COOP] %s: the player check at %d passed for the guest\n", s->m_abScriptName, (int)(at.ip - SIZE_MAIN_SCRIPT));
			}
		}
	}
	return r;
}

int8
RunPlayerCheck(CRunningScript *s, const CommandStart &at)
{
	struct Scope {
		bool was;
		Scope(bool m) : was(companionScope) { companionScope = m; }
		~Scope() { companionScope = was; }
	};
	// a ped with no player yet can be picked up by either, whoever the mission's other peds ride with
	CPed *pickup = PickupLocate(s, at);
	Scope scope(s->m_bIsMissionScript && !pickup);
	if(IsPlayerKindCommand(CCoop::scriptCmd)) return RunKindCheck(s, at);
	int8 pr;
	uint8 subject = SubjectOnly(s, at);	// (before RunPairCheck and AreaAsks: they take the record over)
	if(RunPairCheck(s, at, &pr)) return pr;
	bool area;
	uint8 only = AreaAsks(s, at, &area);
	if(!only) only = subject;
	if(only && only == subject){
		static uint32 said;
		if(coopAudit && CoopEvery(said, 2000)){
			printf("[COOP] %.8s: the check at %d asks only the %s, who passed the one before it\n",
				s->m_abScriptName, (int)at.ip, only == 2 ? "guest" : "host");
		}
	}
	CCoop::CompareBegin();
	uint8 prevPlayer = s->m_coop.player;
	s->m_coop.player = 0;
	bool asGuest = only == 2 && CCoop::SensorSwap(true);	// these two commands look at the player's ped
	checkOnly = only;	// the locate loops try only that player (PlayerCandidate)
	int8 r = s->ProcessOneCommandInner();
	checkOnly = 0;
	if(asGuest) CCoop::SensorSwap(false);
	if(only == 2 && CCoop::GuestCheckPassed()) s->m_coop.player = 2;	// passed as the guest: named so
	if(only && coopAudit) AuditOnePlayerCheck(s, at, only);
	// the locate loops (Script5) try both players and name the one that passed: the guest's would be overwritten by the host here
	bool named = s->m_coop.player != 0;
	if(!named) s->m_coop.player = prevPlayer;
	else if(s->m_coop.player == 2){
		s->m_coop.guestOnlyIp = at.ip;
		s->m_coop.guestOnlyFrame = frames;
	}
	if(CCoop::GuestCheckPassed() && !named) CCoop::ScriptPlayer(s, asGuest ? 1 : 0);
	r = RetryCheckAsGuest(s, at, only, r);
	if(!only && CCoop::GuestCheckFailed() && !CCoop::DoorScript() && !CCoop::CompanionWithHostOnly()){
		checkOnly = 1;	// the ped pushed is the one asked
		CoopMultiProbe(s, at.ip, at.cond, at.andOr);
		checkOnly = 0;
	}
	if(pickup && CCoop::GuestCheckPassed()) pickedUp = { s, (uint32)frames, at.ip, pickup };
	if(CCoop::GuestCheckPassed()) host.link.checkSubject = { s, (uint32)frames, s->m_coop.player == 2 };
	if(CCoop::GuestCheckPassed() && host.sensor){
		AreaPassed(s, at, only, area);
		if(host.link.pairCheck.mask == 2) StoredGuestsCarAfterAll(s, at);
	}
	return r;
}

// A shop (VC: the Ammu-Nations and hardware stores, a keeper, a marker and a menu on a fixed camera) is a main-space script on "the player".
// The guest stepping on its marker (the stopped-on-foot locate, passed by the guest and not the host) starts the guest's visit: every
// command runs with the guest's stand-in as the player and the player's ped variable naming it (its checks are the guest's, the weapons
// and armour it buys replay to the guest alone), its hold, moves and camera are the guest's (GuestScript), its menu keys the guest's
// (GuestButton), its texts the guest's (TextForScript); it ends when the script gives the controls back. The money is the shared wallet.
bool
ShopScript(void *s)
{
	int16 v;
	return s && GameShopScript((CRunningScript*)s, &v);
}

// audit, always on: a shop that drew its marker stops drawing it for 1.5 s with no visit held (the guest's "the hardware store's marker did
// not come back"), and when it draws it again
static void
ShopMarkerWatch(CRunningScript *s, const CommandStart &at, bool marker, bool check)
{
	int i, freeSlot = -1;
	for(i = 0; i < ARRAY_SIZE(host.link.shopMark) && host.link.shopMark[i].s != s; i++)
		if(!host.link.shopMark[i].s && freeSlot < 0) freeSlot = i;
	if(i == ARRAY_SIZE(host.link.shopMark)){
		if(!marker || freeSlot < 0) return;
		i = freeSlot;
		host.link.shopMark[i].s = s;
	}
	auto &m = host.link.shopMark[i];
	uint32 now = NowMs();
	if(marker){
		if(m.gone) printf("[COOP] shop %s: its marker is drawn again\n", s->m_abScriptName);
		else if(!m.markerAt) printf("[COOP] shop %s: its marker is drawn\n", s->m_abScriptName);	// the first time since the link
		m.markerAt = now;
		m.gone = false;
	}else if(check && !s->m_bCondResult) m.missIp = at.ip;
	// a visit: counted from its end
	if(m.markerAt && (CCoop::guestOnlyHold || CCoop::scriptHoldsPlayer || host.link.shopVisit == s)) m.markerAt = now;
	if(!m.gone && m.markerAt && (int32)(now - m.markerAt) > 1500){
		m.gone = true;
		printf("[COOP] shop %s: its marker is not drawn for 1.5 s, no visit held (last failed check at ip %d, now at %d)\n",
			s->m_abScriptName, (int)m.missIp, (int)at.ip);
	}
}

static int8
RunShopCommand(CRunningScript *s, const CommandStart &at, int32 cmd, int16 charVar)
{
	int8 r;
	// each link: the copies from the globals as solo play left them
	if(!host.link.shopsCopied){
		host.link.shopsCopied = true;
		GameShopReset();
	}
	GameShopCommand(s, true);
	bool marker = GameShopEntry(s, cmd);
	// back at the marker with no visit begun (the guest stayed on it after leaving): the check decides again
	if(host.link.shopVisit == s && marker && !GameShopVisitOn(s)) host.link.shopVisit = nil;
	if(host.link.shopVisit == s && host.sensor){
		bool held = GameShopVisitOn(s);
		// III's shops name the player only by its index
		int32 *pv = charVar >= 0 ? CTheScripts::GetPointerToScriptVariable(charVar*4) : nil;
		int32 was = pv ? *pv : 0;
		if(pv) *pv = CPools::GetPedRef(host.sensor);
		PlayerPush(host.sensor, PS_PED);
		r = s->ProcessOneCommandInner();
		PlayerPop();
		if(pv) *pv = was;
		bool on = GameShopVisitOn(s);
		// always on
		if(on && !held) printf("[COOP] shop %s: the guest stepped on its marker, the visit is the guest's\n", s->m_abScriptName);
		if(!on && held){
			host.link.shopVisit = nil;
			printf("[COOP] shop %s: the guest's visit ended\n", s->m_abScriptName);	// always on
		}
	}else if(IsPlayerCheckCommand(cmd)){
		void *prev = CCoop::guestLocateScript;
		CCoop::guestLocateScript = nil;
		r = RunPlayerCheck(s, at);
		if(marker && coopAudit){
			static uint32 said;
			if(CoopEvery(said, 2000)){
				CVector g;
				bool have = GuestWorldPos(&g);
				printf("[COOP] shop %s: its entry check %d, named player %d, the guest at %.1f %.1f %.1f (%d)\n",
					s->m_abScriptName, (int)s->m_bCondResult, (int)s->m_coop.player, g.x, g.y, g.z, (int)have);
			}
		}
		// the guest passed it (named by the locate or by the stand-in's retry); the visit begins when the script takes the controls
		if(marker && s->m_bCondResult && s->m_coop.player == 2 && host.sensor) host.link.shopVisit = s;
		CCoop::guestLocateScript = prev;
	}else
		r = s->ProcessOneCommandInner();
	if(isHost && coopState == COOP_LINKED) ShopMarkerWatch(s, at, marker, IsPlayerCheckCommand(cmd));
	GameShopCommand(s, false);
	return r;
}

int8
CCoop::RunScriptCommand(CRunningScript *s)
{
	CommandStart at = { s->m_nIp, s->m_bCondResult, s->m_nAndOrState };
	uint32 ip = at.ip;
	int32 cmd = (uint16)CTheScripts::Read2BytesFromScript(&ip) & 0x7FFF;
	CCoop::scriptCmd = cmd;
	CCoop::scriptCmdIp = at.ip;
	// co-op new game: stop the story right after the player exists and its variables are set, until the friend is here
	if(HoldMode() && cmd == COMMAND_CREATE_PLAYER){
		int8 r = s->ProcessOneCommandInner();
		// the player's heading and its char's handle come next: without the handle another mod's script (CLEO) that waits for the player and
		// then asks about its char got no ped, and the exe read through nil
		static const int SET_PLAYER_HEADING = 0x171, GET_PLAYER_CHAR = 0x1F5;
		for(int n = 0; n < 2 && !r; n++){
			uint32 next = s->m_nIp;
			int32 follows = (uint16)CTheScripts::Read2BytesFromScript(&next) & 0x7FFF;
			if(follows != SET_PLAYER_HEADING && follows != GET_PLAYER_CHAR) break;
			r = s->ProcessOneCommandInner();
		}
		if(HoldScript(s)){
			s->m_nWakeTime = 0xFFFFFFFF;
			printf("[COOP] hold: the story stops at CREATE_PLAYER until the friend is in\n");
			return 1;
		}
		return r;
	}
	if(!IsHostLinked()) return s->ProcessOneCommandInner();
	if(cmd == COMMAND_GOTO_IF_FALSE) SubjectBlockEnds(s, at);	// (every script: a shop's or a side job's block ends too)
	if(s == sideMission2){	// the second taxi job: its own context in, its command as a side mission, the first's back
		SwapSideContexts();
		int8 r = s->ProcessOneCommand();
		SwapSideContexts();
		// always on
		if(cmd == COMMAND_TERMINATE_THIS_SCRIPT)
			printf("[COOP] taxi: the second job ended%s\n", sideMission ? ": the first goes on" : "");
		return r;
	}
	if(s == sideMission) return RunSideCommand(s, at, cmd);
	if(s == host.oddJob && s->m_bIsMissionScript){
		int8 r;
		if(GameOddJobCommand(s, at, cmd, &r)) return r;
	}
	int16 charVar;
	if(s->m_nIp < SIZE_MAIN_SCRIPT && GameShopScript(s, &charVar)) return RunShopCommand(s, at, cmd, charVar);
	if(StoresGuestsCar(s, cmd) && SensorSwap(true)){
		if(cmd == COMMAND_STORE_CAR_PLAYER_IS_IN_NO_SAVE) ScriptCar(s, 1);	// the stunt texts are the guest's
		int8 r = s->ProcessOneCommandInner();
		SensorSwap(false);
		return r;
	}
	if(s->m_nIp < SIZE_MAIN_SCRIPT){
		int8 r;
		if(GameOnePlayerCommand(s, at, cmd, &r)) return r;
	}
	if(cmd == COMMAND_STORE_CAR_PLAYER_IS_IN_NO_SAVE && FindPlayerVehicle()) ScriptCar(s, 0);
	// both in cars, the host's stored: a check only the guest passes right after takes it back (StoredGuestsCarAfterAll)
	if(cmd == COMMAND_STORE_CAR_PLAYER_IS_IN && FindPlayerVehicle() && host.sensor && host.sensor->bInVehicle && host.sensor->m_pMyVehicle){
		hostStore.s = s;
		hostStore.frame = frames;
		hostStore.ip = at.ip;
		return s->ProcessOneCommandInner();
	}
	if(IsPlayerCheckCommand(cmd)) return RunPlayerCheck(s, at);
	return s->ProcessOneCommandInner();
}

bool
CCoop::SideOwned(void)
{
	return host.inSide || host.drawOwner;	// (a two-turn section's command is one player's: the locate loops do not try the other)
}

// "either player counts" for the script's LOCATE_PLAYER_* / IS_PLAYER_IN_AREA_*: the guest's stand-in is the second candidate
// A mission's companion (a mission ped seated in a player's car or following a player) decides whose locate counts:
// with the host and not the guest, the guest passes no script locate or area check (its car would take the markers while the companion sits in
// the host's car elsewhere); with the guest, or with nobody, either player counts as before.
bool
CCoop::CompanionWithHostOnly(void)
{
	if(!companionScope) return false;
	// this frame's answer (asked many times a frame)
	static int atFrame = -1, atCtx;	// style-ok: function-static, this frame's answer, for all guests
	static bool result;
	static bool said;
	if(atFrame == frames && atCtx == CoopMultiCur()) return result;
	atFrame = frames;
	atCtx = CoopMultiCur();
	result = false;
	if(!isHost || coopState != COOP_LINKED || !host.sensor) return false;
	CPed *hp = CCoop::RealHostPed();
	CVehicle *hostCar = hp && hp->bInVehicle ? hp->m_pMyVehicle : nil;
	CVehicle *guestCar = GuestCar();
	CPed *withHost = nil;
	bool withGuest = false;
	ForEachPed([&](CPed *p){
		if(p->CharCreatedBy != MISSION_CHAR || p == hp || p == host.sensor || p == proxy || p->DyingOrDead()) return;
		CVehicle *in = p->bInVehicle ? p->m_pMyVehicle : nil;
		if((in && in == guestCar) || p->m_leader == host.sensor || p->m_leader == proxy || CoopMultiWithGuest(p, in)) withGuest = true;
		else if((in && in == hostCar) || (hp && p->m_leader == hp)) withHost = p;
	});
	result = withHost && !withGuest;
	if(result != said){
		said = result;
		if(result)
			printf("[COOP] locates: the guest does not count while %s rides with the host\n",
				CModelInfo::GetModelInfo(withHost->GetModelIndex())->GetModelName());
		else printf("[COOP] locates: the guest counts again\n");
	}
	return result;
}

bool
CCoop::PlayerCandidate(int who, CPlayerInfo *pi, CVector *pos, bool *inVeh, bool *stopped)
{
	// the check asks one player (the one its chain is about): candidate 0, the focus, which RunPlayerCheck made the guest's stand-in for
	// the guest (as the guest's retry: its car is the host's copy, where the script's objects are; the guest's own position would miss them)
	if(checkOnly && who == 1) return false;
	if(who == 1 && CompanionWithHostOnly()) return false;
	if(who == 0){
		*pos = pi->GetPos();
		*inVeh = pi->m_pPed && pi->m_pPed->InVehicle();
		// undressed for a cutscene: no clump to look at
		*stopped = pi->m_pPed && pi->m_pPed->m_rwObject ? CTheScripts::IsPlayerStopped(pi) : true;
		return true;
	}
	if(!isHost || coopState != COOP_LINKED || !haveRemote) return false;
	CVector g;
	if(!GuestWorldPos(&g)) return false;
	*pos = g;
	*inVeh = host.guestCurVeh >= 0;
	CVehicle *gv = *inVeh ? CPools::GetVehicle(host.guestCurVeh) : nil;
	*stopped = gv ? gv->m_vecMoveSpeed.MagnitudeSqr() < 0.0001f : remoteSpeed < 0.5f;
	return true;
}

// Both sides, a new or loaded game: the side jobs, mission and shop state of the last game forgotten (the scripts start over).
void
ResetStoryState(void)
{
	CCoop::sideMission = nil;	// a new or loaded game: the scripts start over
	CCoop::sideMission2 = nil;
	host.side2.num = 0;
	host.side2.hold = false;
	host.sideSwapped = false;
	CCoop::missionByGuest = false;
	guest.profileLoaded = false;	// a new or loaded game: the guest's profile is given again at its next entry
	startClaim = nil;
	hostStore.s = nil;
	pickedUp.s = nil;
	CCoop::guestOnlyHold = false;
	host.link.shopVisit = nil;
	host.link.saveVisit = nil;
	memset(host.link.shopMark, 0, sizeof(host.link.shopMark));
	GameShopReset();
	host.sideNum = 0;
	guestMissionHold = false;
}
