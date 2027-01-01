// The head of the COOP_* test hooks: the test timing, the entry points of coop_test.h, the audit and the state the hook files share.
#include "coop_internal.h"
#include "coop_test_access.h"
#include "cooptest_internal.h"

namespace CoopTest {

// Test timing. A hook's frame is a number (that CCoop::Process call), or "+N": N ms after both players are placed -- linked,
// the guest in the host world, both past their own COOP_TELEPORT/TELEPORT2/GOTO frames (COOP_ACT_READY tells the other side).
// The frame it falls on is remembered, so "frames == EnvFrame(..)" fires once and "frames >= .." from then on.
uint32 readyMs;	// 0 = not both ready yet
uint32 gotoSince;	// COOP_GOTO: waiting for ground at the spot
CVector gotoTo;
float gotoHeading;
bool gotoFixedZ;
char gotoName[32];
// test runs: this game's own new game is past the skipped intro and its fade (Hook_OwnWorldSettled). COOP_AUTO=host|join host or join
// only then, and placements and "+N" wait for it: a guest linked during the intro would have the intro's end move the player and blank
// the HUD after the test's own actions
bool localSettled;

int
TestFrame(const char *name, const char *v)
{
	if(!v) return COOP_FRAME_NEVER;
	// "entered+N": N frames later
	if(!strncmp(v, "entered", 7)) return enteredFrame >= 0 && (localSettled || !isHost) ? enteredFrame + 30 + atoi(v + 7) : COOP_FRAME_NEVER;
	if(v[0] != '+') return atoi(v);
	static struct {
		const char *name;
		int frame;
	} seen[64];
	for(int i = 0; i < (int)ARRAY_SIZE(seen) && seen[i].name; i++) if(seen[i].name == name || !strcmp(seen[i].name, name)) return seen[i].frame;
	if(!readyMs || (int32)(NowMs() - readyMs) < atoi(v + 1)) return COOP_FRAME_NEVER;
	for(int i = 0; i < (int)ARRAY_SIZE(seen); i++) if(!seen[i].name){
		seen[i].name = name;
		seen[i].frame = frames;
		break;
	}
	return frames;
}

int
EnvFrame(const char *name)	// TestFrame of the variable, the getenv cached by name (hooks ask every frame; getenv scans the environment)
{
	static struct {
		const char *name;
		const char *v;
	} seen[192];
	static int n;
	for(int i = 0; i < n; i++) if(seen[i].name == name || !strcmp(seen[i].name, name)) return TestFrame(name, seen[i].v);
	const char *v = getenv(name);
	if(n < (int)ARRAY_SIZE(seen)){
		seen[n].name = name;
		seen[n].v = v;
		n++;
	}
	return TestFrame(name, v);
}

bool
LocalPlaced(void)	// test runs: past this side's own placement frames
{
	if(isHost && !localSettled) return false;
	const char *at[] = { "COOP_TELEPORT_AT", "COOP_TELEPORT2_AT", "COOP_GOTO_AT" };
	const char *set[] = { "COOP_TELEPORT", "COOP_TELEPORT2", "COOP_GOTO" };
	for(int i = 0; i < 3; i++){
		if(!getenv(set[i])) continue;
		const char *v = getenv(at[i]);
		int f = v ? (v[0] == '+' ? -1 : TestFrame(at[i], v)) : (i == 0 ? 450 : i == 2 ? TestFrame(at[i], "entered") : -1);
		if(f >= 0 && frames <= f) return false;
	}
	return !gotoSince;	// a COOP_GOTO still waiting for ground
}
bool
AutoReady(void)	// COOP_AUTO_AFTER=<ms>: host or join that long after this game settled (the other's world runs solo first)
{
	static uint32 settledAt;
	if(!localSettled) return false;
	if(!settledAt) settledAt = NowMs();
	const char *d = TestEnv("COOP_AUTO_AFTER");
	return !d || (int32)(NowMs() - settledAt) >= atoi(d);
}

// COOP_STEPGUEST=n (host, more than one guest): the guest the steps are played with, 1 the first; the test's time starts with it
int
StepGuest(void)
{
	static const char *e = TestEnv("COOP_STEPGUEST");
	return e ? atoi(e) - 1 : 0;
}

// both players linked, in the world and past their own placement frames: the start of "+N" timing
void
BothPlaced(void)
{
	if(isHost && CoopMultiCur() != StepGuest()) return;
	if(!readyMs && remoteReady && BothInWorld() && LocalPlaced()){
		readyMs = NowMs();
		printf("[COOP] test: both players placed at wall %u (frame %d), %u ms after the process started\n",
			readyMs, frames, readyMs - processStartMs);
	}
	// COOP_SOLO=1: a game nobody joins (the measure of what one player alone sees): its own settled world counts as entered, and its own
	// placement as both placed, so "entered" and "+N" timing run as in a linked test
	if(!readyMs && getenv("COOP_SOLO") && localSettled){
		if(enteredFrame < 0) enteredFrame = frames;
		if(LocalPlaced()){
			readyMs = NowMs();
			printf("[COOP] test: solo player placed at wall %u (frame %d), %u ms after the process started\n",
				readyMs, frames, readyMs - processStartMs);
		}
	}
}


// test only: report anything seated that doesn't look seated
static void
AuditPed(const char *who, CPed *p, CVehicle *expect)
{
	if(!p) return;
	CVehicle *v = p->m_pMyVehicle;
	bool inList = false;
	if(v){
		if(v->pDriver == p) inList = true;
		for(int i = 0; i < (int)ARRAY_SIZE(v->pPassengers); i++) if(v->pPassengers[i] == p) inList = true;
	}
	bool seated = p->bInVehicle && v && inList;
	if(expect && !seated)
		printf("[COOP] AUDIT %s: should be seated in %d but bInVehicle=%d veh=%p inSeatList=%d state=%d\n",
			who, HandleOfVehicle(expect), (int)p->bInVehicle, (void*)v, (int)inList, p->m_nPedState);
	if(seated){
		float dz = (p->GetPosition() - v->GetPosition()).Magnitude();
		if(p->bUsesCollision || (!p->bIsVisible && !CCutsceneMgr::IsRunning()) || p->m_nPedState != COOP_PED_DRIVING || !p->m_pVehicleAnim
			|| dz > 3.0f)
			printf("[COOP] AUDIT %s: seated but visible=%d collision=%d state=%d anim=%d dist=%.1f\n",
				who,
				(int)p->bIsVisible,
				(int)p->bUsesCollision,
				p->m_nPedState,
				p->m_pVehicleAnim ? (int)p->m_pVehicleAnim->animId : -1,
				dz);
	}
}

static void
Audit(void)
{
	static uint32 last;
	if(CoopWithin(NowMs(), last, 500)) return;
	last = NowMs();
	if(isHost)
		AuditPed("host-side guest avatar", proxy, GuestCar());
	else{
		if(proxy && proxy->bInVehicle) AuditPed("guest-side host avatar", proxy, nil);
		for(int i = 0; i < COOP_MIRROR_VEHS; i++)
			if(guest.mirrorVehs[i].veh)
				for(int k = 0; k < COOP_VEH_SEATS; k++)
					if(guest.mirrorVehs[i].occ[k]) AuditPed("mirror occupant", guest.mirrorVehs[i].occ[k], guest.mirrorVehs[i].veh);
	}
	CPed *me = FindPlayerPed();
	if(me && me->bInVehicle) AuditPed(isHost ? "host player" : "guest player", me, nil);
}

// test/demo: COOP_RECORD=file.mkv pipes this window into ffmpeg at a steady 30 fps from the moment the players link; the first
// frame's wall time is logged ("recording started"), so two recordings can be put side by side in step
void
RecordFrame(void)
{
	static FILE *pipe;
	static uint32 start, n;	// frame n is due at start + n*1000/30
	static unsigned char *px;
	static int w, h;
	if(!TestEnv("COOP_RECORD") || coopState != COOP_LINKED) return;
	if(!pipe){
		GLint vp[4];
		glGetIntegerv(GL_VIEWPORT, vp);
		w = vp[2];
		h = vp[3];
		px = (unsigned char*)malloc(w*h*4);
		char cmd[512];
		snprintf(cmd, sizeof(cmd),
			"ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 30 -i - -vf vflip -c:v libx264 -preset veryfast -crf 20 -pix_fmt yuv420p '%s'",
			w, h, TestEnv("COOP_RECORD"));
		pipe = popen(cmd, "w");
		if(!pipe) return;
		start = NowMs();
		n = 0;
		printf("[COOP] recording started at wall %u ms (%dx%d)\n", start, w, h);
	}
	if((int32)(NowMs() - (start + n*1000/30)) < 0) return;
	glReadBuffer(GL_BACK);
	glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
	// a slow frame is written again so the video keeps wall time
	for(int k = 0; k < 30 && (int32)(NowMs() - (start + n*1000/30)) >= 0; k++, n++)
		fwrite(px, 1, w*h*4, pipe);
	fflush(pipe);
}

void
DumpFrame(const char *path)	// debug: COOP_SHOT=file.ppm writes the back buffer after ~3 s of frames
{
	GLint vp[4];
	glGetIntegerv(GL_VIEWPORT, vp);
	int w = vp[2], h = vp[3];
	unsigned char *px = (unsigned char*)malloc(w*h*4);
	glReadBuffer(GL_BACK);
	glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
	FILE *f = fopen(path, "wb");
	if(f){
		fprintf(f, "P6\n%d %d\n255\n", w, h);
		for(int y = h-1; y >= 0; y--)
			for(int x = 0; x < w; x++)
				fwrite(px + (y*w + x)*4, 1, 3, f);
		fclose(f);
	}
	free(px);
	RwRaster *r = RwCameraGetRaster(Scene.camera);
	RwV2d vw = *RwCameraGetViewWindow(Scene.camera);
	printf("[COOP] cam raster %dx%d viewwindow %.3f,%.3f vp %d,%d,%d,%d widescreen %d screen %.0fx%.0f rs %dx%d max %dx%d fov %.1f\n",
		RwRasterGetWidth(r), RwRasterGetHeight(r), vw.x, vw.y, vp[0], vp[1], vp[2], vp[3],
		(int)COOP_WIDESCREEN, SCREEN_WIDTH, SCREEN_HEIGHT,
		RsGlobal.width, RsGlobal.height, RsGlobal.maximumWidth, RsGlobal.maximumHeight, 0.0f);
	{
		CCam &cam = TheCamera.Cams[TheCamera.ActiveCam];
		CVector pp = FindPlayerCoors();
		printf("[COOP] cam mode %d, cutscene %d, camPos %.1f %.1f %.1f, player %.1f %.1f %.1f, playingIntro %d\n",
			cam.Mode, (int)CCutsceneMgr::IsRunning(), TheCamera.GetPosition().x, TheCamera.GetPosition().y, TheCamera.GetPosition().z, pp.x,
			pp.y, pp.z, (int)CGame::playingIntro);
	}
	{
		int mp = 0, mv = 0;
		for(int i = 0; i < COOP_MIRROR_PEDS; i++) mp += guest.mirrorPeds[i].ped != nil;
		for(int i = 0; i < COOP_MIRROR_VEHS; i++) mv += guest.mirrorVehs[i].veh != nil;
		printf("[COOP] mirrors: %d peds, %d vehicles, pool peds %d vehicles %d, guest %d\n", mp, mv,
			CPools::GetPedPool()->GetNoOfUsedSpaces(), CPools::GetVehiclePool()->GetNoOfUsedSpaces(), (int)guest.guestActive);
	}
	printf("[COOP] frame dumped %dx%d\n", w, h);
}

// The COOP_* test switches of CCoop::Process: scenario placement, pad presses, spawns and the periodic audit logs
// (tools/scenarios.sh drives them; see AGENTS.md "Testing without a human"). Nothing here runs without its env var.
// The product calls in through coop_test.h only; each entry point is one place in the frame, and the order is part of a hook's
// meaning (a pad press after SendDue() reaches the local game but not the other side). A hook is a `bool Hook_COOP_X(void)` in the
// file of its subject, declared in cooptest_internal.h, and one row of `testHooks` (cooptest_hooks.cpp) naming its variable and its
// moment; `RunHooks` runs the rows of a moment in table order. BeforeReceive, PostWorld, Sending and Sensor keep their one or two
// blocks inline (below).

// A weapon a test hands out, in its slot even beside a mod that swaps what GiveWeapon gives (a weapon randomizer would give the
// test's camera, pistol and uzi away for other weapons): the product's GiveExactWeapon. Returns the slot, as GiveWeapon does.
int
TestGiveWeapon(CPed *p, int wi, int ammo)
{
	return GiveExactWeapon(p, wi, ammo, false);
}

// ... and in hand: a weapon mod's own switch logic may keep another slot current
void
TestInHand(CPlayerPed *p, int wi)
{
	WeaponInHand(p, wi);
}

int keyPressFrames;
bool enteredOnce;	// test: the enter-key press of COOP_REALENTER was taken
bool firedSpawnCar, firedSpawnPed, firedHitNpc, firedHurt, firedBreak;
// the test car, the second one and the test ped: pool handles (-1 none), so a deleted one reads as nil, never as a dangling pointer
int32 testCarRef = -1, testCar2Ref = -1, testPedRef = -1;
CAutomobile *
TestCar(void)
{
	return (CAutomobile*)SafeVehAt(testCarRef);
}
CAutomobile *
TestCar2(void)
{
	return (CAutomobile*)SafeVehAt(testCar2Ref);
}
CPed *
TestPed(void)
{
	return SafePedAt(testPedRef);
}
int32 crowdRefs[16];	// COOP_SPAWNPEDS: the crowd, by pool reference (deleted ones count as dead)
bool firedGuestWanted;
bool firedHitPed, firedPedEnter, firedPedLeave, firedPedGun, firedPickSpawn, firedPickRemove;
int32 testPickup = -1;
bool firedEnter, firedExit, firedWarp, firedHostEnter, firedHostWalk;

int TestSteerFrom(const char *e, int dflt)	// test only: n, or "sine[,amp]" for a slalom
{
	if(!e) return dflt;
	int amp;
	if(sscanf(e, "sine,%d", &amp) == 1) return (int)(amp*Sin(NowMs()/700.0f));
	if(!strcmp(e, "sine")) return (int)(80.0f*Sin(NowMs()/700.0f));
	return atoi(e);
}
int TestSteer(void) { return TestSteerFrom(getenv("COOP_DRIVESTEER"), 30); }	// COOP_DRIVESTEER
// test only: throttle, or with COOP_SHUTTLE=ms forward / brake / reverse / brake in turns of ms (a benchmark stays on its runway)
void TestDrivePedals(CPad *pad, int gas)
{
	int ms = getenv("COOP_SHUTTLE") ? atoi(getenv("COOP_SHUTTLE")) : 0;
	int phase = ms > 0 ? (NowMs()/ms) % 4 : 0;
	if(getenv("COOP_DRIVEGAS")) gas = atoi(getenv("COOP_DRIVEGAS"));	// a gentle throttle (0-255)
	if(phase == 0) pad->NewState.Cross = gas;
	else pad->NewState.Square = 255;	// brake, and held still it reverses
}
int TestPitch(void)	// test only: COOP_DRIVEPITCH=n (stick up/down, a Dodo's pitch) from COOP_DRIVEPITCHFROM
{
	return getenv("COOP_DRIVEPITCH")
		&& frames >= (getenv("COOP_DRIVEPITCHFROM") ? EnvFrame("COOP_DRIVEPITCHFROM") : 0) ? atoi(getenv("COOP_DRIVEPITCH"))
		: 0;
}

bool introSkipped;	// COOP_SKIPINTRO has finished this game's intro cutscene
// a taxi spot 3.5 m from the customer (5.5, 7.5 if none) with ground and no other ped within 3 m (one on top of a ped held them
CVector TaxiSpotBeside(CPed *c, int tryN)
// against the car and the fare never reached the door); each retry starts at the next of 8 directions. A crowded spot only
{
	// if nothing else fits: the blind fallback (3 m east, unchecked) put the taxi on two peds and ended the job
	for(int pass = 0; pass < 2; pass++)
	for(float r = 3.5f; r < 8.0f; r += 2.0f)
	for(int k = 0; k < 8; k++){
		float a = (tryN + k) % 8 * PI/4.0f;
		CVector p = c->GetPosition() + CVector(r*Cos(a), r*Sin(a), 0.0f);
		bool ground;
		float g = CWorld::FindGroundZFor3DCoord(p.x, p.y, p.z + 2.0f, &ground);
		if(!ground || Abs(g - c->GetPosition().z) > 1.5f) continue;
		// a building or object there, the ground and kerbs left below it (a taxi put into one at 1221 -1052 ground itself to a wreck)
		if(CWorld::TestSphereAgainstWorld(CVector(p.x, p.y, g + 1.5f), 1.3f, c, true, false, false, true, false, false)) continue;
		// and level: on the slope by Sweeney General's steps it rolled over, and was put into the drop-off box upside down
		bool flat = true;
		for(int j = 0; j < 4 && flat; j++){
			bool gj;
			float zj = CWorld::FindGroundZFor3DCoord(p.x + (j < 2 ? (j ? 2.5f : -2.5f) : 0.0f),
				p.y + (j >= 2 ? (j == 3 ? 2.5f : -2.5f) : 0.0f), g + 2.0f, &gj);
			flat = gj && Abs(zj - g) < 0.5f;
		}
		if(!flat) continue;
		bool crowded = false;
		CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
		for(int i = 0; i < pp->GetSize() && !crowded && pass == 0; i++){
			CPed *o = pp->GetSlot(i);
			if(o && o != c && !o->bInVehicle && (o->GetPosition() - p).Magnitude2D() < 3.0f) crowded = true;
		}
		if(!crowded) return CVector(p.x, p.y, g + 1.0f);
	}
	printf("[COOP] test: no clear taxi spot beside the customer at %.0f %.0f\n", c->GetPosition().x, c->GetPosition().y);
	return c->GetPosition() + CVector(3.0f, 0.0f, 0.5f);
}
// the test's host, before it hosts too (it waits for its own world: early-frame hooks)
bool
TestHost(void)
{
	const char *a = getenv("COOP_AUTO");
	return isHost || (a && !strncmp(a, "host", 4));
}
bool autoDriving;	// COOP_AUTODRIVE took the car over (the owner side leaves its status alone)

// test only: COOP_STEPS="when:verb[:args];..." walks a story mission through its script on this side (tools/scenarios.sh, scn_mission_*).
// when: "+ms" after both players are placed, "~ms" after the previous step, "@off" (host) while the running mission script waits
// between mission-relative offsets off and off+1500 (as tools/scmdec.py prints them: give the WAIT of the loop you mean; a script sits
// at its WAITs between frames), "@cue:n" (guest) after the host's cue:n step (cue:n rides in the state packet's spare byte; the guest
// runs no script to watch). "$n>=v" (host) as a when: script global $n has reached v (the mission's own counters; $n as
// tools/scmdec.py prints it). Any when may end in "&$n<v" (host): the step is skipped instead once script global $n has reached v, or
// in "&@off" (host): skipped once the mission script is at offset off or past it, or has ended.
// "?cut=NAME": that cutscene has been played, or none has run for 20 s.
// "?ctl": the player can play (no cutscene, fade, widescreen or script hold); "?blip": a blip other than the other player's is up.
// The verbs and their arguments are the rows of stepTable (cooptest_hooks.cpp; the game's rows are COOP_GAME_STEPS in cooptest_game.h): each
// row is {verb, function, usage}, the function's comment says what it does, and an unknown verb prints every usage.
// COOP_GOD=1: this side's player cannot be hurt and its car stays above 300 health (a test artefact must not fail a mission).
uint32 rcHoldUntil;
CVector rcHoldAt;
uint32 hornUntil, cannonUntil, lastStepMs, driveUntil, handbrakeUntil, crossUntil, heliBulletsUntil;
// key:triangle|left|right|lookleft|lookright|circle[:ms] (a shop menu's keys; the look keys, a pizza's throw; circle: a car's gun or a fire
// truck's cannon)
uint32 triangleUntil, leftUntil, rightUntil, lookLeftUntil, lookRightUntil, circleUntil, squareUntil, r3Until, l1Until, r1Until;
bool driveTo;
float driveToX, driveToY;
int driveGas;
// fire:frames:ped: the player turns to the nearest living ped while it fires; fire:frames:avatar: to the other player's avatar
bool fireAtPed, fireAtAvatar;
int fireFrames, stepsDone, stepCue, detonateFrames;
// aimlock[:ped|avatar|car|obj|blip][:m=model][:fire][:lockon][:range=m] (either side; aimlock:off ends it): every frame this player faces the target,
// the mouse camera looks at it and a ped target is the engine's lock-on (target button held); every instant-hit shot of this player or its
// car's guns flies at it (CCoop::TestAimPoint in each game's shot line): no shot misses. A target that dies or goes is replaced by the next
// of its kind (ped: living mission peds first, then any; car/obj: mission ones first), so :fire (the fire button pressed while a target is
// locked; arm first, fists do not shoot) shoots its way through a group. Picked anew every frame: no entity is kept across frames.
char aimKind[12];
int aimModel;
bool aimFire, aimLockOn;
float aimRange = 120.0f;
CEntity *aimNow;	// this frame's target (set by AimLockFrame, read by the shot lines of the same frame)
uint32 aimSaid;	// the last target logged, as a pool slot key (logging only)
// a kill/enter step with ":wait" that found nothing is tried again each frame for 8 s (a mirror that is not there yet under lag)
bool stepRetry, stepRetrying;
uint32 stepFirstMs, stepRetryMs;	// how long a retried step keeps trying (8 s; shoot:plane:wait 25 s)

// A teleport holds its target in place until there is ground under it (collision may still be loading), then sets it down just above the
// ground: a car set down into the road or across a kerb is kicked up and lands on its roof, which fails a mission.
CVector settleTo;
float settleHeading;
uint32 settleUntil;
int crewHandle[6], crewN;	// tpcrew: mission peds standing round the player (on a boat's deck) that arrive with it
CVector crewOff[6];

void
SettleTp(bool first)
{
	if(!settleUntil || !FindPlayerPed()) return;
	CPed *me = FindPlayerPed();
	CVehicle *pv = FindPlayerVehicle();
	bool found = false;
	float gz = CWorld::FindGroundZFor3DCoord(settleTo.x, settleTo.y, settleTo.z + 2.0f, &found);
	bool done = (found && Abs(gz - settleTo.z) < 4.0f) || (!settleUntil || (int32)(NowMs() - settleUntil) > 0);
	CVector to = settleTo;
	// as SET_CAR_COORDINATES sets a car down
	if(found && Abs(gz - settleTo.z) < 4.0f) to.z = gz + (pv ? pv->GetDistanceFromCentreOfMassToBaseOfModel() : 1.0f);
	else to.z += 1.0f;	// not found yet: held above the probable ground, never in it
	if(pv){
		// the engine's own warp: it resets the suspension (stale spring state kicked a moved car into the air and onto its roof)
		pv->Teleport(to);
		pv->SetHeading(settleHeading);
		// a parked car goes static with the warp's distance still in it: IS_CAR_STOPPED_IN_AREA never saw it stop
		pv->m_fDistanceTravelled = 0.0f;
		CTheScripts::ClearSpaceForMissionEntity(to, pv);
	}else{
		me->Teleport(to);
		if(settleHeading > -90.0f){
			me->m_fRotationCur = me->m_fRotationDest = settleHeading;
			me->SetHeading(settleHeading);
		}
	}
	me->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
	for(int i = 0; i < crewN; i++){
		CPed *c = CPools::GetPed(crewHandle[i]);
		if(c){
			c->Teleport((pv ? pv->GetPosition() : me->GetPosition()) + crewOff[i]);
			c->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
		}
	}
	if(first) TheCamera.SetCameraDirectlyBehindForFollowPed_CamOnAString();
	if(done){
		crewN = 0;
		printf("[COOP] test: tp settled at %.1f %.1f %.1f (ground found %d%s)\n", to.x, to.y, to.z, (int)found, pv ? ", with the car" : "");
		settleUntil = 0;
	}
}

CRunningScript *
MissionScript(void)
{
	// (VC: usj, hj, rampage... carry the flag in main space and come first in the list)
	for(CRunningScript *s = CTheScripts::pActiveScripts; s; s = s->GetNext())
		if(s->m_bIsMissionScript && s->m_nIp >= SIZE_MAIN_SCRIPT) return s;
	return nil;
}

void
LaunchMission(int n)
{
	LaunchMissionScript(n);
}

CVehicle *
NearestMissionCar(float range, bool far, int model)
{
	CVehicle *best = nil;
	float bd = far ? 1e12f : range*range;
	CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
	for(int i = 0; i < vp->GetSize(); i++){
		CVehicle *v = vp->GetSlot(i);
		// a wreck is no target (the guest's hitcar skips them too)
		if(!v || v->VehicleCreatedBy != MISSION_VEHICLE || v == FindPlayerVehicle() || CCoop::IsGuestCar(v) || CCoop::IsGuestRc(v)
			|| (model >= 0 && v->GetModelIndex() != model) || v->GetStatus() == STATUS_WRECKED || v->m_fHealth <= 0.0f)
			continue;
		float d = (v->GetPosition() - FindPlayerCoors()).MagnitudeSqr();
		if(d < bd){
			bd = d;
			best = v;
		}
	}
	return best;
}

int
ModelArg(const char *m)	// "m, or a model name ("drugs")
{
	if(!m) return -1;
	if(m[0] >= '0' && m[0] <= '9') return atoi(m);
	char nm[32];
	int id;
	return sscanf(m, "%31[^:]", nm) == 1 && CModelInfo::GetModelInfo(nm, &id) ? id : -1;
}

// the nearest visible script-made object (of that model id if >= 0, at least minDist away, with collision if needCol)
CObject *
NearestScriptObject(const CVector &from, int model, float minDist, bool needCol)
{
	CObject *best = nil;
	float bd = 1e12f;
	CObjectPool *op = CPools::GetObjectPool();
	for(int i = 0; i < op->GetSize(); i++){
		CObject *o = op->GetSlot(i);
		if(!o || o->ObjectCreatedBy != MISSION_OBJECT || !o->bIsVisible || (model >= 0 && o->GetModelIndex() != model)
			|| (needCol && !o->bUsesCollision))
			continue;
		float d = (o->GetPosition() - from).MagnitudeSqr();
		if(d < bd && d >= minDist*minDist){
			bd = d;
			best = o;
		}
	}
	return best;
}

CPed *
NearestMissionPedTo(const CVector &from, int model)	// the nearest living script-made ped (of that model, any with -1) to a point
{
	CPed *best = nil;
	float bd = 1e12f;
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	for(int i = 0; i < pp->GetSize(); i++){
		CPed *p = pp->GetSlot(i);
		if(!p || p->IsPlayer() || p == proxy || p->CharCreatedBy != MISSION_CHAR || p->DyingOrDead()
			|| (model >= 0 && p->GetModelIndex() != model))
			continue;
		float d = (p->GetPosition() - from).MagnitudeSqr();
		if(d < bd){
			bd = d;
			best = p;
		}
	}
	return best;
}

char autoModes[12];
uint32 autoPeriod, autoNext;	// auto:<modes>[:ms] (AutoPlay)
// a step that found nothing yet (a package not dropped yet) tries again every 300 ms for up to 25 s (Steps), without holding the steps
// after it
char retryVerb[16], retryArgs[64];
uint32 retryUntil, retryAt;
void
RetryStep(const char *verb, const char *args)
{
	if(!retryUntil) retryUntil = NowMs() + 25000;
	snprintf(retryVerb, sizeof(retryVerb), "%s", verb);
	snprintf(retryArgs, sizeof(retryArgs), "%s", args);
	retryAt = NowMs() + 300;
}

// a checkpoint job's current checkpoint, as "x,y,z": the largest coordinate blip (no sprite; the next one is drawn smaller), the nearest to from of those
// who: not the blips for the other player alone (a race for two)
bool
CheckpointBlip(const CVector &from, char *out, size_t n, int who, float skip)
{
	sRadarTrace *best = nil;
	float bd = 1e12f;
	for(int i = 0; i < NUMRADARBLIPS; i++){
		sRadarTrace &t = CRadar::ms_RadarTrace[i];
		// (not m_bDim: VC makes every coord blip dim, DIM_BLIP 1 brightens one)
		if(!t.m_bInUse || t.m_eBlipType != BLIP_COORD || t.m_eRadarSprite != COOP_RADAR_SPRITE_NONE || (who && BlipOwnerOf(i) == 3 - who))
			continue;
		printf("[COOP] test: checkpoint blip candidate %d at %.1f %.1f %.1f scale %d colour %u\n",
			i, t.m_vecPos.x, t.m_vecPos.y, t.m_vecPos.z, t.m_wScale, (unsigned)t.m_nColor);
		float d = (t.m_vecPos - from).MagnitudeSqr();
		// skip: not the one this player stands on (the other player's own first checkpoint of a job with a chain each)
		if(skip > 0.0f && d < skip*skip) continue;
		// the current one is drawn larger (the RC races' next one is not dimmed)
		if(!best || t.m_wScale > best->m_wScale || (t.m_wScale == best->m_wScale && d < bd)){
			bd = d;
			best = &t;
		}
	}
	if(!best) return false;
	snprintf(out, n, "%.2f,%.2f,%.2f", best->m_vecPos.x, best->m_vecPos.y, best->m_vecPos.z);
	return true;
}

bool
NearestFloatingPackage(const CVector &from, CVector *out)	// the nearest floating package pickup lying on the water to a point
{
	float bd = 1e12f;
	bool found = false;
	for(int i = 0; i < NUMPICKUPS; i++){
		CPickup &k = CPickups::aPickUps[i];
		// on the water: one still falling from the plane is out of a boat's reach
		if(k.m_bRemoved || !k.m_pObject || k.m_eType != PICKUP_FLOATINGPACKAGE_FLOATING) continue;
		float d = (k.m_pObject->GetPosition() - from).MagnitudeSqr();
		if(d < bd){
			bd = d;
			*out = k.m_pObject->GetPosition();
			found = true;
		}
	}
	return found;
}

bool pauseNewGameDue;	// COOP_PAUSENEWGAME: New Game is chosen at this frame's PostWorld


void
Frame(void)	// after the frame count and the guest fps cap, before the wanted level is zeroed and the state machine runs
{
	DebugFrame();
	RunHooks(M_FRAME);
}

void
BeforeReceive(void)	// linked or hosting, right before Receive()
{
	if(coopAudit) Audit();
}

void
HostLinked(void)	// host, linked: after UpdateSensor(), before the adrenaline and the packet senders
{
	RunHooks(M_HOSTLINKED);
}

void
GuestLinked(void)	// guest, linked: the end of the guest's own frame, after the mirrors were placed
{
	RunHooks(M_GUESTLINKED);
}

void
WorldStepped(void)	// both sides, straight after CWorld::Process
{
	// COOP_HALFTEXT=<frame>: a message with a code nothing closes, which the exe draws (the text guard, src/textguard.cpp)
	if(getenv("COOP_HALFTEXT") && frames == EnvFrame("COOP_HALFTEXT")){
		static wchar half[240];	// style-ok: function-static, the message queue keeps the pointer
		char text[ARRAY_SIZE(half)];
		for(int i = 0; i < (int)sizeof(text); i++) text[i] = i % 8 == 7 ? ' ' : 'a';	// long: nothing of an earlier message is left behind it
		snprintf(text + sizeof(text) - 21, 21, " ~k a broken code");
		AsciiToUnicode(text, half);
		CMessages::AddMessageJumpQ(half, 5000, 0);
		printf("[COOP] test: a text with an unclosed code shown\n");
		// and one that ends where its memory does, as at the end of the stack: no later '~' stops a font that looks for the closing one
		const int page = 4096, n = 16;
		char *mem = (char*)VirtualAlloc(nil, page*2, MEM_RESERVE, PAGE_NOACCESS);
		if(!mem || !VirtualAlloc(mem, page, MEM_COMMIT, PAGE_READWRITE)) return;
		wchar *edge = (wchar*)(mem + page) - n;
		memcpy(edge, half + ARRAY_SIZE(half) - n - 4, n*sizeof(wchar));
		printf("[COOP] test: a text with an unclosed code measured: %.1f wide\n", CFont::GetStringWidth(edge, false));
	}
	// COOP_NANSELF=<frame>: the local player's height goes NaN, as a bad ground hit inside the step leaves it (HealOwnPose)
	CPed *me = FindPlayerPed();
	if(!getenv("COOP_NANSELF") || frames != EnvFrame("COOP_NANSELF") || !me) return;
	me->GetMatrix().GetPosition().z = sqrtf(me->GetPosition().z*0.0f - 1.0f);
	printf("[COOP] test: my player's height made NaN\n");
}

void
PostWorld(void)	// both sides, after CWorld::Process and the placing (what this frame draws): the truth/mirror samples
{
	// (COOP_PAUSENEWGAME)
	if(pauseNewGameDue){
		pauseNewGameDue = false;
		printf("[COOP] test: new game chosen in the pause menu\n");
		FrontEndMenuManager.DoSettingsBeforeStartingAGame();
	}
	// COOP_TRUTHLOG: positions at 10 Hz with the shared wall clock -- the host's real ones, the guest's mirrors -- to measure how far
	// behind the mirrors are and the main animation of each (ANIM/MANIM: the association with the most blend), to measure how often and how
	// late the mirror plays the same one
	{
		// partial (upper body) ones ride on top of the main one
		struct L {
			static int
			MainAnim(CPed *p)
			{
				if(!p->m_rwObject) return -1;
				CAnimBlendAssociation *best = nil;
				for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(p->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
					if(!(a->flags & ASSOC_PARTIAL) && (!best || a->blendAmount > best->blendAmount)) best = a;
				return best ? best->animId : -1;
			}
		};
		static uint32 lastT;
		// COOP_TRUTHHZ: 30 to see per-frame jitter
		if(getenv("COOP_TRUTHLOG") && (!lastT || CoopElapsed(NowMs(), lastT) >= 1000/(getenv("COOP_TRUTHHZ") ? atoi(getenv("COOP_TRUTHHZ")) : 10))
			&& (isHost ? coopState == COOP_LINKED : guest.guestActive)){
			lastT = NowMs();
			CVector g = isHost ? CVector(remote.x, remote.y, remote.z) : FindPlayerCoors();
			// the players themselves: each side's own player (A, truth) and its avatar of the other (A, mirror); joined crosswise by the
			// analysis
			{
				CPed *me = FindPlayerPed();
				if(me && !me->bInVehicle)
					printf("[COOP] TRUTH %u A 0 %.2f %.2f %.2f %.3f\n[COOP] ANIM %u A 0 %d\n",
						lastT, me->GetPosition().x, me->GetPosition().y, me->GetPosition().z, me->m_vecMoveSpeed.Magnitude(), lastT,
						L::MainAnim(me));
				if(proxy && !proxy->bInVehicle)
					printf("[COOP] MIRROR %u A 0 %.2f %.2f %.2f\n[COOP] MANIM %u A 0 %d\n",
						lastT, proxy->GetPosition().x, proxy->GetPosition().y, proxy->GetPosition().z, lastT, L::MainAnim(proxy));
				if(proxy && !proxy->bInVehicle && L::MainAnim(proxy) < 0)
					printf("[COOP] avatar without a full-body anim: model %d loaded %d, move %d state %d, visible %d\n",
						proxy->GetModelIndex(), (int)(proxy->m_rwObject != nil), proxy->m_nMoveState, proxy->m_nPedState,
						(int)proxy->bIsVisible);
			}
			if(isHost){
				CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
				for(int i = 0; i < vp->GetSize(); i++){
					CVehicle *v = vp->GetSlot(i);
					if(v && (v->GetPosition() - g).Magnitude() < 160.0f)
						printf("[COOP] TRUTH %u V %d %.2f %.2f %.2f %.3f\n",
							lastT, vp->GetIndex(v), v->GetPosition().x, v->GetPosition().y, v->GetPosition().z,
							v->m_vecMoveSpeed.Magnitude());
				}
				CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
				for(int i = 0; i < pp->GetSize(); i++){
					CPed *q = pp->GetSlot(i);
					if(q && !q->IsPlayer() && !q->bInVehicle && (q->GetPosition() - g).Magnitude() < 90.0f)
						printf("[COOP] TRUTH %u P %d %.2f %.2f %.2f %.3f\n[COOP] ANIM %u P %d %d\n",
							lastT, pp->GetIndex(q), q->GetPosition().x, q->GetPosition().y, q->GetPosition().z,
							q->m_vecMoveSpeed.Magnitude(), lastT, pp->GetIndex(q), L::MainAnim(q));
				}
				// the locomotion as drawn: group, move state, and each gait anim's blend, speed, time (sliding = moving with no gait anim
				// running)
				struct PA { static void Log(uint32 t, const char *tag, int id, CPed *q){
					if(!q->m_rwObject) return;
					static const AnimationId gait[] = { COOP_ANIM_IDLE, COOP_ANIM_WALK, COOP_ANIM_RUN, COOP_ANIM_RUNFAST };
					char buf[400];
					int o = 0;
					for(int g = 0; g < 4; g++){ CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(q->GetClump(),
						gait[g]); o += snprintf(buf + o,
						sizeof(buf) - o, " %.2f/%.2f/%.2f/%d/%d", a ? a->blendAmount : 0.0f, a ? a->speed : 0.0f, a ? a->currentTime : 0.0f,
						a ? (int)!!(a->flags & ASSOC_RUNNING) : 0, a ? GameAssocGroup(a) : -1); }
					// what else is drawn over the gait (an arm-only partial anim shows as arms held differently): id/blend/group/partial
					for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(q->GetClump()); a && o < (int)sizeof(buf) - 40;
						a = RpAnimBlendGetNextAssociation(a))
						if(!CoopAnimIsGait(a->animId) && a->blendAmount > 0.05f)
							o += snprintf(buf + o, sizeof(buf) - o, " x%d/%.2f/%d/%d", a->animId, a->blendAmount, GameAssocGroup(a),
								(int)!!(a->flags & ASSOC_PARTIAL));
					printf("[COOP] %s %u %d model %d group %d move %d state %d%s onscreen %d\n",
						tag, t, id, q->GetModelIndex(), q->m_animGroup, q->m_nMoveState, q->m_nPedState, buf, (int)q->GetIsOnScreen());
				} };
				for(int i = 0; i < pp->GetSize(); i++){
					CPed *q = pp->GetSlot(i);
					if(q && !q->IsPlayer() && !q->bInVehicle && (q->GetPosition() - g).Magnitude() < 90.0f)
						PA::Log(lastT, "PEDGAIT", pp->GetIndex(q), q);
				}
			}else{
				for(int i = 0; i < COOP_MIRROR_VEHS; i++)
					if(guest.mirrorVehs[i].veh)
						printf("[COOP] MIRROR %u V %d %.2f %.2f %.2f\n",
							lastT, guest.mirrorVehs[i].id, guest.mirrorVehs[i].veh->GetPosition().x,
							guest.mirrorVehs[i].veh->GetPosition().y, guest.mirrorVehs[i].veh->GetPosition().z);
				for(int i = 0; i < COOP_MIRROR_PEDS; i++)
					if(guest.mirrorPeds[i].ped && !guest.mirrorPeds[i].ped->bInVehicle)
						printf("[COOP] MIRROR %u P %d %.2f %.2f %.2f\n[COOP] MANIM %u P %d %d\n",
							lastT, guest.mirrorPeds[i].id, guest.mirrorPeds[i].ped->GetPosition().x,
							guest.mirrorPeds[i].ped->GetPosition().y, guest.mirrorPeds[i].ped->GetPosition().z, lastT,
							guest.mirrorPeds[i].id, L::MainAnim(guest.mirrorPeds[i].ped));
				// the locomotion as drawn: group, move state, and each gait anim's blend, speed, time (sliding = moving with no gait anim
				// running)
				struct PA { static void Log(uint32 t, const char *tag, int id, CPed *q){
					if(!q->m_rwObject) return;
					static const AnimationId gait[] = { COOP_ANIM_IDLE, COOP_ANIM_WALK, COOP_ANIM_RUN, COOP_ANIM_RUNFAST };
					char buf[400];
					int o = 0;
					for(int g = 0; g < 4; g++){ CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(q->GetClump(),
						gait[g]); o += snprintf(buf + o,
						sizeof(buf) - o, " %.2f/%.2f/%.2f/%d/%d", a ? a->blendAmount : 0.0f, a ? a->speed : 0.0f, a ? a->currentTime : 0.0f,
						a ? (int)!!(a->flags & ASSOC_RUNNING) : 0, a ? GameAssocGroup(a) : -1); }
					// what else is drawn over the gait (an arm-only partial anim shows as arms held differently): id/blend/group/partial
					for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(q->GetClump()); a && o < (int)sizeof(buf) - 40;
						a = RpAnimBlendGetNextAssociation(a))
						if(!CoopAnimIsGait(a->animId) && a->blendAmount > 0.05f)
							o += snprintf(buf + o, sizeof(buf) - o, " x%d/%.2f/%d/%d", a->animId, a->blendAmount, GameAssocGroup(a),
								(int)!!(a->flags & ASSOC_PARTIAL));
					printf("[COOP] %s %u %d model %d group %d move %d state %d%s onscreen %d\n",
						tag, t, id, q->GetModelIndex(), q->m_animGroup, q->m_nMoveState, q->m_nPedState, buf, (int)q->GetIsOnScreen());
				} };
				for(int i = 0; i < COOP_MIRROR_PEDS; i++)
					if(guest.mirrorPeds[i].ped && !guest.mirrorPeds[i].ped->bInVehicle)
						PA::Log(lastT, "MPEDGAIT", guest.mirrorPeds[i].id, guest.mirrorPeds[i].ped);
			}
		}
	}
}

void
FrameEnd(void)	// both sides, every state: after the avatar update, before it is hidden for a cutscene
{
	RunHooks(M_FRAMEEND);
}


void
Sending(CoopPacket &p)	// right before the state packet goes out: overrides of what Send read from the game
{
	if(getenv("COOP_BREAKACK")) p.ackGuestVeh = -1;	// test only: provokes the guest's DESYNC check
	if(isHost && stepCue) p.pad5[0] = stepCue;	// test only: the step cue for the guest's "@cue:n" steps
}

void
Sensor(void)	// host, every linked frame: the stand-in player has the guest's state, its arrest is not yet handled
{
	// test only: knock over the nearest uprootable map object by the guest, smash the nearest breakable one
	if(getenv("COOP_KNOCK") && frames == EnvFrame("COOP_KNOCK")){
		CObject *up = nil, *sm = nil;
		float du = 1e9f, ds = 1e9f;
		CObjectPool *op = CPools::GetObjectPool();
		for(int i = 0; i < op->GetSize(); i++){
			CObject *o = op->GetSlot(i);
			if(!o || o->ObjectCreatedBy != GAME_OBJECT || IsGlass(o->GetModelIndex()) || !o->GetIsStatic()) continue;
			float d = (o->GetPosition() - host.sensor->GetPosition()).Magnitude();
			if(o->m_nCollisionDamageEffect){
				if(d < ds){
					ds = d;
					sm = o;
				}
			}
			else if(o->m_fUprootLimit > 0.0f && d < du){
				du = d;
				up = o;
			}
		}
		if(up){
			up->SetIsStatic(false);
			up->m_vecMoveSpeed = CVector(0.05f, 0.0f, 0.05f);
			up->m_vecTurnSpeed = CVector(0.02f, 0.0f, 0.0f);
			up->bHasBeenDamaged = true;
			up->AddToMovingList();
		}
		if(sm) sm->ObjectDamage(100000.0f);
		printf("[COOP] test: knocked %s (%.0f m), smashed %s (%.0f m)\n",
			up ? CModelInfo::GetModelInfo(up->GetModelIndex())->GetModelName() : "-", du,
			sm ? CModelInfo::GetModelInfo(sm->GetModelIndex())->GetModelName() : "-", ds);
	}
	if(getenv("COOP_ARRESTGUEST") && frames == EnvFrame("COOP_ARRESTGUEST")){	// test only: a cop beside the guest arrests it
		CStreaming::RequestModel(COOP_MODEL_COP, 0);
		CStreaming::LoadAllRequestedModels(false);
		CCopPed *cop = new CCopPed(COP_STREET);
		cop->SetPosition(host.sensor->GetPosition() + CVector(1.5f, 0.0f, 0.0f));
		CWorld::Add(cop);
		cop->SetArrestPlayer(host.sensor);
		printf("[COOP] test: cop arrests the guest\n");
	}
}

}	// namespace CoopTest
