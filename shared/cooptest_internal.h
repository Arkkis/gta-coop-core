// What the COOP_* test hook files (cooptest*.cpp, the game's cooptest_game.cpp) share among themselves: the engine headers they need
// beyond coop_internal.h, the hook table's types and moments, and the state and helpers one test file defines for another. Test builds
// only; the product's entry points are coop_test.h, what the tests reach of the product coop_test_access.h.
#pragma once
#include "Cranes.h"
#include "Garages.h"
#include "Bike.h"
#include "Heli.h"
#include "glad/glad.h"	// the screen capture's GL names (shim/glad, copied from librw; the plugins stub the capture: missing.cpp)
#ifdef __linux__
#include <malloc.h>	// mallinfo2 for the soak's heap figure
#endif

// a test frame that never comes (COOP_* hooks naming a frame the run has not reached)
#define COOP_FRAME_NEVER 0x3FFFFFFF

namespace CoopTest {
// the moments of the frame the hook table covers (BeforeReceive, PostWorld, Sending, Sensor keep their one or two blocks)
enum { M_FRAME, M_HOSTLINKED, M_GUESTLINKED, M_FRAMEEND };

// cooptest.cpp: the head: test timing, placement, the hook files' shared switches and helpers
extern uint32 readyMs;	// 0 = not both ready yet
extern uint32 gotoSince;	// COOP_GOTO: waiting for ground at the spot
extern CVector gotoTo;
extern float gotoHeading;
extern bool gotoFixedZ;
extern char gotoName[32];
int TestFrame(const char *name, const char *v);
int EnvFrame(const char *name);	// TestFrame of the variable, the getenv cached by name (hooks ask every frame; getenv scans the environment)
void DumpFrame(const char *path);
int TestGiveWeapon(CPed *p, int wi, int ammo);
void TestInHand(CPlayerPed *p, int wi);
extern int keyPressFrames;
extern bool enteredOnce;	// test: the enter-key press of COOP_REALENTER was taken
extern bool firedSpawnCar, firedSpawnPed, firedHitNpc, firedHurt, firedBreak;
extern int32 testCarRef, testCar2Ref, testPedRef;
CAutomobile *TestCar(void);
CAutomobile *TestCar2(void);
CPed *TestPed(void);
extern int32 crowdRefs[16];	// COOP_SPAWNPEDS: the crowd, by pool reference (deleted ones count as dead)
extern bool firedGuestWanted;
extern bool firedHitPed, firedPedEnter, firedPedLeave, firedPedGun, firedPickSpawn, firedPickRemove;
extern int32 testPickup;
extern bool firedEnter, firedExit, firedWarp, firedHostEnter, firedHostWalk;
int TestSteerFrom(const char *e, int dflt);
int TestSteer(void);
void TestDrivePedals(CPad *pad, int gas);
int TestPitch(void);
extern bool introSkipped;	// COOP_SKIPINTRO has finished this game's intro cutscene
CVector TaxiSpotBeside(CPed *c, int tryN);
bool TestHost(void);
extern uint32 rcHoldUntil;
extern CVector rcHoldAt;
extern uint32 hornUntil, cannonUntil, lastStepMs, driveUntil, handbrakeUntil, crossUntil, heliBulletsUntil;
extern uint32 triangleUntil, leftUntil, rightUntil, lookLeftUntil, lookRightUntil, circleUntil, squareUntil, r3Until, l1Until, r1Until;
extern bool driveTo;
extern float driveToX, driveToY;
extern int driveGas;
extern bool fireAtPed, fireAtAvatar;
extern int fireFrames, stepsDone, stepCue, detonateFrames;
extern char aimKind[12];
extern int aimModel;
extern bool aimFire, aimLockOn;
extern float aimRange;
extern CEntity *aimNow;	// this frame's target (set by AimLockFrame, read by the shot lines of the same frame)
extern uint32 aimSaid;	// the last target logged, as a pool slot key (logging only)
extern bool stepRetry, stepRetrying;
extern uint32 stepFirstMs, stepRetryMs;	// how long a retried step keeps trying (8 s; shoot:plane:wait 25 s)
extern CVector settleTo;
extern float settleHeading;
extern uint32 settleUntil;
extern int crewHandle[6], crewN;	// tpcrew: mission peds standing round the player (on a boat's deck) that arrive with it
extern CVector crewOff[6];
void SettleTp(bool first);
CRunningScript *MissionScript(void);
void LaunchMission(int n);
CVehicle *NearestMissionCar(float range, bool far, int model = -1);
int ModelArg(const char *m);	// "m=" value: a model id, or a model name ("drugs")
// the nearest visible script-made object (of that model id if >= 0, at least minDist away, with collision if needCol)
CObject *NearestScriptObject(const CVector &from, int model, float minDist = 0.0f, bool needCol = false);
CPed *NearestMissionPedTo(const CVector &from, int model);
extern char autoModes[12];
extern uint32 autoPeriod, autoNext;	// auto:<modes>[:ms] (AutoPlay)
extern char retryVerb[16], retryArgs[64];
extern uint32 retryUntil, retryAt;
void RetryStep(const char *verb, const char *args);
bool CheckpointBlip(const CVector &from, char *out, size_t n, int who = 0, float skip = 0.0f);
bool NearestFloatingPackage(const CVector &from, CVector *out);
extern bool pauseNewGameDue;	// COOP_PAUSENEWGAME: New Game is chosen at this frame's PostWorld
extern bool localSettled;	// this game's own new game is past the skipped intro and its fade (COOP_AUTO waits for it)
// cooptest_steps.cpp: the COOP_STEPS verbs
extern int scriptOrderN;
void AutoPlay(void);
int StepGuest(void);	// host: whose variables the steps run with (COOP_STEPGUEST)
void Steps(void);
struct ScriptOrder { int32 ped, veh; bool host, done; };	// style-ok: multi-statement: a four-field record
extern ScriptOrder scriptOrder[4];	// the scriptdriver/scriptpassenger steps' peds, by handle
// cooptest_script.cpp: the script
void ListBlips(void);
void HudDump(uint32 n);
// cooptest_net.cpp: the link and the world
void DebugFrame(void);
// cooptest_hooks.cpp: the tables
void RunStep(const char *verb, char *args);	// the stepTable row of the verb (the game's rows first)
void RunHooks(int moment);	// the testHooks rows of that moment, in table order

// The rows' functions, by the file that defines them: a hook (true: the rest of its moment is skipped this frame) and a step verb
typedef bool HookFn(void);
typedef void StepFnType(CPed *me, const char *verb, char *args);
// cooptest_steps.cpp
StepFnType Step_tp, Step_toother, Step_enter, Step_exit, Step_spawn, Step_spawnped, Step_tpcrew, Step_follow, Step_leader, Step_cheat,
	Step_startscript, Step_storecar, Step_policeignore, Step_followme, Step_safeforcut, Step_lastpassed, Step_diehost,
	Step_scriptfire, Step_fixedgun, Step_crashnow, Step_hangnow, Step_godped, Step_tpped, Step_pedtocar, Step_fillcar, Step_ownsay,
	Step_glass, Step_hitobj, Step_boom, Step_toped, Step_topick, Step_togv, Step_toblip, Step_tocar, Step_kill, Step_carto, Step_rcto,
	Step_siren, Step_fling, Step_specialchar, Step_hurtped, Step_guesthit, Step_hitcar, Step_horn, Step_cannon, Step_drive, Step_handbrake,
	Step_burns, Step_fire, Step_arm, Step_shootobj, Step_detonate, Step_auto, Step_launch, Step_launchguest, Step_launchmenu, Step_aimlock,
	Step_timer, Step_cutskip, Step_wake, Step_cue, Step_blips, Step_tpguest, Step_fkey, Step_clock, Step_ground, Step_loaded, Step_tophone,
	Step_lid, Step_helptext, Step_nowtext, Step_money, Step_shot, Step_wanted, Step_guestwanted, Step_listobj, Step_carsin, Step_logglobal,
	Step_setglobal, Step_toobj, Step_shoot, Step_cross, Step_scripthide, Step_fadeout, Step_esc,
	Step_engineshow, Step_key, Step_toblip_2, Step_grenade, Step_say,
	Step_where, Step_scriptdriver, Step_hide, Step_armalarm, Step_seatfire;
// cooptest_cars.cpp
HookFn Hook_COOP_LOCALCAR, Hook_Soak, Hook_COOP_HITGUESTCAR, Hook_AuditSkyJumps, Hook_AuditHostCars, Hook_COOP_PEDCARLOG,
	Hook_COOP_VEHSTATE, Hook_COOP_DOORLOG, Hook_COOP_HOSTREVERSE, Hook_COOP_HOSTCANNON, Hook_COOP_TURRETMOUSE, Hook_COOP_DRIVEGUN, Hook_COOP_DRIVEFIRE,
	Hook_COOP_AUTODRIVE, Hook_COOP_FLIPMYCAR, Hook_COOP_HOSTGAS, Hook_COOP_TESTDETONATE, Hook_COOP_HORN, Hook_COOP_RADIOKEY,
	Hook_COOP_DRIVEBY, Hook_COOP_CARGUN, Hook_COOP_GOD, Hook_HoldRcCar, Hook_HoldHandbrake, Hook_DriveTo, Hook_COOP_DELETEGUESTCAR,
	Hook_COOP_TESTDETONATOR, Hook_COOP_PROOFCAR, Hook_COOP_TESTHORNCHECK, Hook_COOP_SCRIPTCAR, Hook_COOP_BOMBTEST, Hook_COOP_ROADBLOCKS,
	Hook_COOP_PEDENTER, Hook_COOP_PEDENTER_WALK, Hook_COOP_PEDENTERPASS, Hook_COOP_PEDDRIVE, Hook_COOP_SPAWNCOPCAR, Hook_COOP_BREAKCAR,
	Hook_COOP_SPAWNCAR, Hook_COOP_DOORSWING, Hook_COOP_BLOWMIRROR, Hook_COOP_ENTERCAR, Hook_COOP_TESTLOCK, Hook_COOP_GARAGETARGET,
	Hook_COOP_SCRIPTMOVEHOST, Hook_COOP_BLIPCAR, Hook_COOP_RAMLOG, Hook_COOP_DENTMYCAR, Hook_COOP_BURNMYCAR, Hook_COOP_BOOMGUESTCAR,
	Hook_COOP_OWNCAR, Hook_COOP_HITBURST, Hook_COOP_RUNOVERSEATED, Hook_COOP_RAMNEAREST, Hook_COOP_RAMCAR, Hook_COOP_DRIVE,
	Hook_COOP_WATCHCAR, Hook_AuditOwnCarShake, Hook_AuditOtherCarShake, Hook_AuditTrafficShake, Hook_AuditOwnCar,
	 Hook_COOP_RADIO, Hook_COOP_LOCKCAR, Hook_COOP_ALARM, Hook_COOP_BLOWCAR,
	Hook_COOP_FLIPOWNED, Hook_COOP_FLIPGUESTCAR, Hook_COOP_GARAGETEST;
// cooptest_peds.cpp
HookFn Hook_COOP_PICKLISTSTOP, Hook_OwnWorldSettled, Hook_COOP_DIEBEFOREENTER, Hook_COOP_KNOCKAVATAR, Hook_COOP_AVATARLEANLOG,
	Hook_COOP_VITALS, Hook_COOP_SAYLINE, Hook_COOP_WALK, Hook_COOP_RUNABOUT, Hook_COOP_OUTFIT, Hook_COOP_PEDMODEL, Hook_COOP_REARM, Hook_COOP_PRESS,
	Hook_COOP_GIVEWEAPON, Hook_Steps, Hook_HoldCrossHeliBullets, Hook_PressFire, Hook_PressDetonate, Hook_AimLock, Hook_AimLockKeys,
	Hook_PressEnterKey, Hook_COOP_SHOT, Hook_COOP_CUTSHOTS, Hook_COOP_TELEPORT, Hook_COOP_GOTO, Hook_GotoGround, Hook_COOP_FLATPROBE, Hook_COOP_NPCJACK,
	Hook_COOP_MISSIONPEDS, Hook_COOP_TESTSWING, Hook_COOP_NODRAG, Hook_COOP_CREATEPASS, Hook_COOP_PEDGUN, Hook_COOP_PICKSPAWN,
	Hook_COOP_PICKREMOVE, Hook_COOP_PEDLEAVE, Hook_COOP_HITPED, Hook_COOP_PEDTIRED, Hook_COOP_HITPED_SHOOT, Hook_COOP_SPAWNPEDS,
	Hook_COOP_HURTAVATAR, Hook_COOP_SPAWNPED, Hook_COOP_NANPED, Hook_COOP_HOSTEXIT, Hook_COOP_HOSTWALK, Hook_COOP_HOSTWALK_LOG,
	Hook_COOP_HOSTENTER, Hook_COOP_HOSTENTER_LOG, Hook_COOP_HITNPC, Hook_COOP_REALENTER, Hook_COOP_KEY, Hook_COOP_REALEXIT, Hook_AnimSweep,
	Hook_BehaveSweep, Hook_COOP_ANIMWATCH, Hook_COOP_PLAYERANIMLOG, Hook_COOP_SPOOKOWNED, Hook_COOP_PEDFLEE, Hook_COOP_OWNPED,
	Hook_COOP_TESTGRENADE, Hook_COOP_TESTFLAME, Hook_COOP_TESTFLAME_BURNING, Hook_COOP_TESTCROSS, Hook_COOP_TESTCROSS_HELD,
	Hook_COOP_TESTUNDRESS, Hook_COOP_BURNPED, Hook_COOP_BURNME, Hook_COOP_AIM, Hook_COOP_MANUALAIM, Hook_COOP_LOOK, Hook_COOP_GLASSTEST,
	Hook_COOP_TESTFRENZY, Hook_COOP_FRENZYLOG, Hook_COOP_PUNCH;
// cooptest_script.cpp
HookFn Hook_COOP_STAGELOG, Hook_COOP_SKIPINTRO, Hook_COOP_KILLHOST, Hook_COOP_SKIPINTRO_FREECONTROL, Hook_AuditCutsceneStartEnd,
	Hook_AuditCutsceneObjects, Hook_COOP_SETWANTED, Hook_COOP_CAMAT, Hook_COOP_CAMSIDE, Hook_COOP_MISSIONKEY, Hook_COOP_TAXIFETCH,
	Hook_COOP_DAMAGEABLE, Hook_COOP_MENUMISSION, Hook_COOP_SCMVARS, Hook_COOP_CHECKLIST, Hook_COOP_MISSIONSPASSED, Hook_COOP_DROPMISSION,
	Hook_COOP_TAXISURVEY, Hook_COOP_TAXIPROBE, Hook_COOP_TAXIDELIVER, Hook_COOP_TESTWANTEDSTORE,
	Hook_COOP_TESTDESTROYPROJ, Hook_COOP_TESTWANTEDCHECK, Hook_COOP_TESTCHARSCREEN, Hook_COOP_TESTLOCATE, Hook_COOP_TESTSTOPCHECK,
	Hook_COOP_SCRIPTWARP, Hook_COOP_ONLYPLAYER, Hook_COOP_MISSIONLOG, Hook_COOP_SCRIPTGIVE, Hook_COOP_SCRIPTPLAYER, Hook_COOP_OBJFLAGS,
	Hook_COOP_TESTFADE, Hook_COOP_SCRIPTMISC, Hook_COOP_TESTSHOOTCHECK, Hook_COOP_SCRIPTKILL, Hook_COOP_SCRIPTKILLMISSION,
	Hook_COOP_SCRIPTKILL_WATCH, Hook_COOP_CLEARAREA, Hook_COOP_TESTSOUND, Hook_COOP_TESTCUT, Hook_COOP_COPLOG, Hook_COOP_GUESTWANTED,
	Hook_COOP_COPLOG_AFTERDEATH, Hook_COOP_HOSTBOOMS, Hook_COOP_TESTCUT_GUESTLOG, Hook_COOP_TESTSTRING, Hook_COOP_TESTCLEARTEXT,
	Hook_COOP_TESTLOCATE_EACH, Hook_COOP_TESTSHAKE, Hook_COOP_TESTCAMERA, Hook_COOP_TESTPHONE, Hook_COOP_LIFTOBJ, Hook_COOP_DELOBJ,
	Hook_COOP_SETGLOBAL, Hook_COOP_WIND, Hook_COOP_TESTSAFE, Hook_COOP_TESTLEAKCUT, Hook_COOP_TESTDEADCHECK, Hook_COOP_HUDEVERY,
	Hook_COOP_LISTBLIPS, Hook_COOP_TESTTUNE, Hook_COOP_TESTBOOM, Hook_COOP_TESTPHONECALL, Hook_COOP_TESTDRAW, Hook_COOP_GIVEMONEY,
	Hook_COOP_TESTTEXTFOR, Hook_COOP_TESTTIMER, Hook_COOP_TESTPAGER;
// cooptest_net.cpp
HookFn Hook_COOP_POPLOG, Hook_COOP_DROPLINK, Hook_COOP_HOSTSKIP, Hook_COOP_WORLDLOG, Hook_COOP_HOSTPOP, Hook_COOP_MIRRORLOG,
	Hook_COOP_CLOCK, Hook_COOP_SETWEATHER, Hook_COOP_WEATHERLOG, Hook_COOP_FPSSETTING, Hook_COOP_SETFPS, Hook_COOP_FPS, Hook_COOP_STALL,
	Hook_COOP_FREECONTROLS, Hook_COOP_WARPHOLD, Hook_COOP_REPORTBUG, Hook_COOP_REPORTBUGWIN, Hook_COOP_PAUSEMENU, Hook_COOP_PAUSEMENU_OPEN, Hook_COOP_LOADSLOT,
	Hook_COOP_PRESAVE, Hook_COOP_CHEATSWITCHES, Hook_COOP_DISCONNECT, Hook_COOP_PAUSENEWGAME, Hook_COOP_TESTRESTART, Hook_COOP_WORLDOFF,
	Hook_COOP_LATTEST, Hook_COOP_TESTSAVE;
}	// namespace CoopTest
// test only: a hook runs after the scripts, so the last one that ran is not who sends its events (HostKeepsEvent asks it)
struct NoTestScript
{
	void *was;
	NoTestScript(void) : was(CCoop::runningScript) { CCoop::runningScript = nil; }
	~NoTestScript(void) { CCoop::runningScript = was; }
};
