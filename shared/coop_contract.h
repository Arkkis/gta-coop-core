// The game contract: everything a game supplies for the shared files, stated once. A game is its repo's shared/<game>/ (coop_game.h,
// coop_game.cpp, the coop_*_game.cpp files, cooptest_game.cpp/.h) and its plugin directory <game>/. One that compiles and links has the
// whole contract; a missing piece fails the build naming it:
//   a key (an object-like macro of coop_game.h, COOP_GAME_KEYS)       static assertion "the game's coop_game.h must define NAME"
//   a macro helper (function-like, COOP_GAME_MACROS)                 static assertion "... must define the macro NAME(args)"
//   a test row macro of cooptest_game.h (COOP_GAME_TEST_KEYS)         the same, checked by cooptest_hooks.cpp after its include
//   a function (declared below, extern or static)                    the compiler at a wrong return type, the linker ("undefined
//                                                                     symbol") at a missing one
// Nothing is optional and nothing has a default: a game without the feature defines the key or the function anyway (an empty macro,
// false, -1, a no-op: each comment says what the shared code expects then). A new key goes into its list here in the same change that
// first uses it in a shared file; core/tools/audit/contract.py lists what the shared files use of a game and is not listed here.
//
// What each file of shared/<game>/ holds for the shared files:
//   coop_game.h            every key and macro helper below, the inline helper functions, the side state types
//                          CoopHostGame, CoopGuestGame, CoopGuestLinkGame, CoopLinkGame (host.game, guest.game, guest.link.game,
//                          coopLink.game: coop_state.h), the taxi script's table taxiGlobals (int16 global numbers)
//   coop_game.cpp          the extern functions below and the CCoop members of coop.h's last section
//   coop_anim_game.cpp     beside coop_anim.cpp: the anim group functions
//   coop_mirror_game.cpp   beside coop_mirror.cpp: CoopGuestRcAt and the RC car's CCoop members
//   coop_npclist_game.cpp  beside coop_npclist.cpp: GameMirrorPedRide
//   coop_ownership_game.cpp beside coop_ownership.cpp: GameWaitStateReady
//   coop_script_game.cpp   beside coop_script.cpp: the misc packet's game part, cutscene heads, the RC events, the checklist
//   coop_sidejob_game.cpp  beside coop_sidejob.cpp: side jobs, odd jobs, shops, the taxi's extra destinations, GameSideReset
//   cooptest_game.cpp      test builds only, beside the shared cooptest*.cpp: the CoopTest functions below and the game's step and hook
//                          functions; cooptest_game.h, included by cooptest_hooks.cpp: the rows COOP_GAME_STEPS, COOP_GAME_FRAME_HOOKS,
//                          COOP_GAME_HOSTLINKED_HOOKS, COOP_GAME_FRAMEEND_HOOKS, COOP_DROPMISSION_MOMENT and those functions' declarations
// Every shared/<game>/*.cpp is compiled on its own (core/tools/asi-build.sh) and includes coop_internal.h; what a coop_<area>_game.cpp
// uses of its shared file is declared in that file's block of coop_internal.h. No shared .cpp includes a game file. (III keeps the code
// of each in coop_<area>_game.inc, which its coop_<area>_game.cpp includes, and its test code in cooptest_game.inc, which its
// cooptest_game.h includes.) Included by coop_internal.h only, after coop_game.h, coop_packets.h and coop_state.h.
#pragma once

// ---- keys: object-like macros of coop_game.h (the engine's numbers and names by co-op name: anims, groups, ped and move states,
// weapons, models, explosions, radar sprites; wire sizes; script globals; test spots and test values)
#define COOP_GAME_KEYS(K) \
	K(COOP_PROTOCOL) K(COOP_PROTOCOL_MIN) K(COOP_PROTOCOL_WIRE) K(COOP_GAME_NAME) K(COOP_WIDESCREEN) \
	K(COOP_ANIMGRP_PLAYER) K(COOP_ANIMGRP_STD) \
	K(COOP_ANIM_ARREST) K(COOP_ANIM_BOAT_DRIVE) K(COOP_ANIM_CAR_DRIVEBY_LEFT) K(COOP_ANIM_CAR_DRIVEBY_RIGHT) \
	K(COOP_ANIM_CAR_DRIVE_LEFT) K(COOP_ANIM_CAR_DRIVE_RIGHT) K(COOP_ANIM_CAR_LOOKBEHIND) K(COOP_ANIM_CAR_SIT) K(COOP_ANIM_CAR_SIT_LO) \
	K(COOP_ANIM_CAR_SIT_P) K(COOP_ANIM_CAR_SIT_P_LO) K(COOP_ANIM_FIGHT_IDLE) K(COOP_ANIM_HIGHIMPACT_FRONT) K(COOP_ANIM_IDLE) \
	K(COOP_ANIM_ROADCROSS) K(COOP_ANIM_CHAT) K(COOP_ANIM_XPRESS_SCRATCH) K(COOP_ANIM_TRANS_SCALE) \
	K(COOP_ANIM_IDLE_TIRED) K(COOP_ANIM_KO_FRONT) K(COOP_ANIM_NUM) K(COOP_ANIM_RUN) K(COOP_ANIM_RUNFAST) K(COOP_ANIM_WALK) \
	K(COOP_AVATAR_ID) \
	K(COOP_CLOCK_OFF) K(COOP_CLOCK_TEXT) \
	K(COOP_DAT_FILE) \
	K(COOP_EVENT_LAST) \
	K(COOP_EXIT_BUDGET) \
	K(COOP_EXPLOSION_CAR) K(COOP_EXPLOSION_GRENADE) K(COOP_EXPLOSION_HELI_BOMB) K(COOP_EXPLOSION_MOLOTOV) K(COOP_EXPLOSION_ROCKET) \
	K(COOP_FRAME_LIMITER) \
	K(COOP_GAME_SCRIPT_SOUNDS) \
	K(COOP_HELP_FOREVER) \
	K(COOP_HUD_FONT) K(COOP_HUD_MASK) K(COOP_HUD_STAR) K(COOP_HUD_STAR_COLOUR) K(COOP_HUD_STAR_FONT) \
	K(COOP_INTRO_SCRIPT) \
	K(COOP_KILL_NORTH) \
	K(COOP_LAUNCH_DRESSES_PLAYER) \
	K(COOP_LOCATE_MARKER) \
	K(COOP_MAX_AREA) \
	K(COOP_WEATHER_MAX) \
	K(COOP_MELEE_WEAPON) \
	K(COOP_MISC_BLIPS) K(COOP_MISC_TEXTS) K(COOP_MISC_TEXT_LEN) \
	K(COOP_MODEL_ARMY) K(COOP_MODEL_BARRACKS) K(COOP_MODEL_COOPAVATAR) K(COOP_MODEL_COP) K(COOP_MODEL_ENFORCER) K(COOP_MODEL_FBI) \
	K(COOP_MODEL_FBICAR) K(COOP_MODEL_FIREMAN) K(COOP_MODEL_FIRETRUCK) K(COOP_MODEL_MALE01) K(COOP_MODEL_MEDIC) K(COOP_MODEL_MONEY) \
	K(COOP_MODEL_PICKUP_ADRENALINE) K(COOP_MODEL_PICKUP_BODYARMOUR) K(COOP_MODEL_PICKUP_BRIBE) K(COOP_MODEL_PICKUP_HEALTH) \
	K(COOP_MODEL_PLAYER) K(COOP_MODEL_POLICE) K(COOP_MODEL_RHINO) K(COOP_MODEL_SPECIAL01) K(COOP_MODEL_STALLION) K(COOP_MODEL_SWAT) \
	K(COOP_MOUSECAM_ALPHA_UP) \
	K(COOP_MOVE_NONE) K(COOP_MOVE_RUN) K(COOP_MOVE_SPRINT) K(COOP_MOVE_STILL) K(COOP_MOVE_WALK) \
	K(COOP_OBJ_CAR_CASES) K(COOP_OBJ_PED_CASES) K(COOP_OBJ_PLAIN_CASES) \
	K(COOP_ONSCN_CLOCK) K(COOP_ONSCN_COUNTER) K(COOP_ONSCN_MORE) \
	K(COOP_PANEL_LIFT) \
	K(COOP_PED_ARRESTED) K(COOP_PED_ARREST_PLAYER) K(COOP_PED_CARJACK) K(COOP_PED_CHAT) K(COOP_PED_DEAD) K(COOP_PED_DIE) \
	K(COOP_PED_DRAG_FROM_CAR) K(COOP_PED_DRIVING) K(COOP_PED_ENTER_CAR) K(COOP_PED_EXIT_CAR) K(COOP_PED_FALL) K(COOP_PED_FLAG_PLAYER1) \
	K(COOP_PED_FLEE_ENTITY) K(COOP_PED_FLEE_POS) K(COOP_PED_HANDR) K(COOP_PED_IDLE) K(COOP_PED_INVESTIGATE) K(COOP_PED_MID) \
	K(COOP_PED_NONE) K(COOP_PED_OPEN_DOOR) K(COOP_PED_SEEK_CAR) K(COOP_PED_SEEK_ENTITY) K(COOP_PED_SEEK_POS) K(COOP_PED_SNIPER_MODE) \
	K(COOP_PED_STEAL_CAR) K(COOP_PED_TYPES) K(COOP_PED_WANDER_PATH) \
	K(COOP_PICKUP_TYPES) \
	K(COOP_PLAYERCONTROL_SAFE) K(COOP_PLAYERCONTROL_SCRIPT) \
	K(COOP_PLAYER_OUTFIT) \
	K(COOP_RADAR_SPRITE_COUNT) K(COOP_RADAR_SPRITE_NONE) K(COOP_RADAR_TRACE_RED) \
	K(COOP_RESPAWN_AT_RESTARTS) \
	K(COOP_SOAK_MISSIONS) \
	K(COOP_SPECIAL_SLOTS) \
	K(COOP_TAXI_DEST_X) K(COOP_TAXI_DEST_Y) K(COOP_TAXI_DRAW) K(COOP_TAXI_EXTRAS) K(COOP_TAXI_FARE) K(COOP_TAXI_FARES) \
	K(COOP_TAXI_REGIONS) \
	K(COOP_TEST_OBJECT) K(COOP_TEST_PUSH) K(COOP_TEST_SPOTS) \
	K(COOP_WAITSTATE_LAST) \
	K(COOP_WEAPON_COLT45) K(COOP_WEAPON_DETONATOR) K(COOP_WEAPON_DROWNING) K(COOP_WEAPON_EXPLOSION) K(COOP_WEAPON_FALL) \
	K(COOP_WEAPON_FLAMETHROWER) K(COOP_WEAPON_GRENADE) K(COOP_WEAPON_M16) K(COOP_WEAPON_RAMMEDBYCAR) K(COOP_WEAPON_ROCKETLAUNCHER) \
	K(COOP_WEAPON_RUNOVERBYCAR) K(COOP_WEAPON_SLOTS) K(COOP_WEAPON_SNIPERRIFLE) K(COOP_WEAPON_TOTALWEAPONS) K(COOP_WEAPON_TYPES) \
	K(COOP_WEAPON_UNARMED) K(COOP_WEAPON_UNIDENTIFIED) K(COOP_WEAPON_UZI) K(COOP_WEAPON_UZI_DRIVEBY) \
	K(FIRST_STORY_MISSION)

// ---- macro helpers: function-like macros of coop_game.h, with the arguments the shared files pass (an engine field or call whose form
// differs between the games)
#define COOP_GAME_MACROS(M) \
	M(COOP_ADD_CLOCK, (t)) M(COOP_ADD_COUNTER, (c)) M(COOP_ANIM_FIRST, (g)) M(COOP_AUDIO_SLOT, (a)) M(COOP_AUDIO_SLOT_, (a)) \
	M(COOP_BLIP_POS, (x,y)) M(COOP_BLIP_SET_SHORT, (t,v)) M(COOP_BLIP_SHORT, (t)) M(COOP_BODYCAST, (o)) M(COOP_CREDITS_MUSIC, ()) \
	M(COOP_CUT_ENSURE_ANIM, (name)) M(COOP_CAM_PATH, (i)) M(COOP_CAM_DROP, ()) M(COOP_GARAGE_MAXX, (g)) M(COOP_GARAGE_MAXY, (g)) M(COOP_GARAGE_MINX, (g)) \
	M(COOP_GARAGE_MINY, (g)) M(COOP_GARAGE_MINZ, (g)) M(COOP_LINKUP_STATE, ()) M(COOP_MELEE_PROOF, (v)) \
	M(COOP_MOUSECAM_BETA_BEHIND, (h)) M(COOP_ONSCN_COUNTER_N, (i)) M(COOP_PACMAN_CARRIED, (v)) M(COOP_RADAR_NORTH_UP, ()) \
	M(COOP_SET_HELP, (text,quick,forever)) M(COOP_STATIC_WAITING, (e)) M(COOP_STAY_ON_JACK, (p,on)) M(COOP_ZONE_AT, (p)) \
	M(CoopAnimHighImpact, (dir)) M(CoopAnimHitByGun, (dir)) M(CoopAnimIsCarDoor, (id)) M(CoopAnimIsDeathPose, (id)) \
	M(CoopAnimIsFight, (id)) M(CoopAnimIsGait, (id)) M(CoopAnimIsStd, (id)) M(CoopCopCarToo, (m)) M(CoopLeavesDoorOpen, (p)) M(CoopMoveOK, (ms)) \
	M(CoopMoveOfGait, (g)) M(CoopObjAreaBits, (o)) M(CoopObjSetArea, (o,flags)) M(CoopObjectiveNeedsAttractor, (o)) \
	M(CoopOccShield, (p,on)) M(CoopOccShielded, (p)) M(CoopOwnCounters, ()) M(CoopPedArea, (p)) M(CoopPedGameBit, (p)) \
	M(CoopPedGameBitApply, (p,on)) M(CoopPedLosePart, (p,part)) M(CoopPedLostPart, (p)) M(CoopProjModel, (t)) M(CoopProjSent, (t)) \
	M(CoopSetPedArea, (p,a)) M(CoopVehGameBit, (v)) M(CoopVehGameBitApply, (v,on)) M(CoopWeaponIsGun, (w)) M(CoopWeaponIsMelee, (w)) \
	M(CoopWorldObjToo, (o))

// ---- test rows: macros of cooptest_game.h (rows of stepTable and testHooks, the drop-mission hook's moment)
#define COOP_GAME_TEST_KEYS(K) \
	K(COOP_GAME_STEPS) K(COOP_GAME_FRAME_HOOKS) K(COOP_GAME_HOSTLINKED_HOOKS) K(COOP_GAME_FRAMEEND_HOOKS) K(COOP_DROPMISSION_MOMENT)

// The checks: a macro that is not defined stringizes to its own name (with its arguments); one that is, to its expansion
#define COOP_CONTRACT_TEXT_(...) #__VA_ARGS__
#define COOP_CONTRACT_TEXT(...) COOP_CONTRACT_TEXT_(__VA_ARGS__)
// the same text but for spaces (the stringized call carries one between the name and its arguments)
constexpr bool
CoopContractSameText(const char *a, const char *b)
{
	return *a == ' ' ? CoopContractSameText(a + 1, b) : *b == ' ' ? CoopContractSameText(a, b + 1)
		: *a == *b && (!*a || CoopContractSameText(a + 1, b + 1));
}
#define COOP_REQUIRE_KEY(name) \
	static_assert(!CoopContractSameText(#name, COOP_CONTRACT_TEXT(name)), "the game's coop_game.h must define " #name);
#define COOP_REQUIRE_MACRO(name, args) \
	static_assert(!CoopContractSameText(#name #args, COOP_CONTRACT_TEXT(name args)), "the game's coop_game.h must define the macro " #name #args);
#define COOP_REQUIRE_TEST_KEY(name) \
	static_assert(!CoopContractSameText(#name, COOP_CONTRACT_TEXT(name)), "the game's cooptest_game.h must define " #name);
COOP_GAME_KEYS(COOP_REQUIRE_KEY)
COOP_GAME_MACROS(COOP_REQUIRE_MACRO)
static_assert(COOP_MISC_TEXT_LEN > 0 && COOP_MISC_TEXTS > 0 && COOP_MISC_BLIPS > 0 && COOP_WEAPON_SLOTS > 0 && COOP_PED_TYPES > 0,
	"the game's wire sizes (coop_game.h) must be positive counts");
// the side state types (coop_state.h holds them in host, guest, guest.link and coopLink)
static_assert(sizeof(CoopHostGame) && sizeof(CoopGuestGame) && sizeof(CoopGuestLinkGame) && sizeof(CoopLinkGame), "the game's side state");
static_assert(sizeof(taxiGlobals) > 0, "the game's coop_game.h must define taxiGlobals");

// ---- helper functions: inline in coop_game.h, or defined in the game's code and declared only here (a declaration here checks the return
// type of an inline one; a missing one fails at the link)
uint8 CoopArea(void);	// the interior (or outdoors) the game shows (0 where the game has none)
float CoopBikeLeanAngle(class CVehicle *v);	// a bike's lean (0 for anything else)
int8 CoopBikeLean(class CVehicle *v);	// the same x100, clamped to int8
bool CoopCanExitCar(class CVehicle *v);	// a ped may leave this vehicle now
// first-person weapon w held up on the avatar: the anim id, group and time to hold (false: none)
bool CoopFirstPersonAimAnim(int w, int &id, int &group, int &ms);
int CoopGait(int ms);	// a move state's gait: 0 idle, 1 walk, 2 run, 3 sprint, -1 none
bool CoopHeliModel(int m);	// a model made as a helicopter
// host: a police heli's searchlight (where it points in the world, how bright 0..1) and a bit for each rope that hangs from it
void GameHeliState(class CVehicle *heli, float &x, float &y, float &bright, uint8 &ropes);
bool GameOnRope(class CPed *p);	// a SWAT man still coming down a rope
bool CoopIsCraneHook(class CEntity *e);	// a crane's hook (it moves with its crane)
eLevelName CoopLevelAt(const class CVector &pos);	// the level a point lies in
int CoopLogState(int s);	// a ped state as the logs print it (III's numbers)
int CoopLogWeapon(int w);	// a weapon type as the logs print it (III's ids)
int CoopTestWeapon(int iii);	// the weapon type of a test switch's III id
int CoopObjCarried(class CObject *o);	// host: WorldObj.flags bits of an object carried under an RC car (0: none)
bool CoopPillClockSent(void);	// the guest's adrenaline goes to the host as an event (false: the host's world just slows)
bool CoopPlaneModel(int m);	// a model made as the engine's own plane kind (no wheels)
float CoopRunOverScale(class CVehicle *car);	// a car's slowdown from a ped it knocks down, 0..1
int CoopSideNum(int n);	// mission script n as the shared code numbers side missions (taxi 14, paramedic 11, firefighter 12, vigilante 13), 0
int CoopStockVehicle(int cls);	// the stand-in model of a vehicle class (CoopVehClass) the other game's model lacks here
int CoopVehClass(class CVehicle *v);	// a vehicle's kind for that stand-in: 0 car, 1 boat, 2 heli, 3 bike
int CoopWeaponModel2(int t);	// a weapon's second model (-1 none)
bool CoopWeaponOK(int t);	// a weapon type the engine can give (it has a slot)
// the area the population pass around the guest runs in, with that area's ped paths (outdoors while the host is inside; a no-op where
// the game has no interiors)
void SetCoopArea(uint8 a);
bool CoopGuestRcAt(class CVector *at);	// host: where the guest's RC car is (false: it has none); coop_mirror_game.cpp
// the engine's RC ending still holds this car and removes it itself (a mirror deleted under it is left to the engine; false: none such)
bool CoopRcEndHolds(class CVehicle *v);

// ---- the game's own code: coop_game.cpp (and the plugin directory where it says so)
// the other player's vehicle that is no boat fired its fixed gun n times: drawn and heard on this game's copy (VC: Hunter, Sea Sparrow)
void GameReplayVehGun(class CVehicle *v, int n);
// guest: the host's vehicle fired n rocket pairs: they fly from the copy (their blasts are the host's events)
void GameReplayVehRockets(class CVehicle *v, int n);

void GameRocketAt(CVector pos);	// host: the guest's rocket, as the stand-in (GuestRocketAt)
// host: a projectile of the guest's is in the air or lies here, each state packet (VC: tear gas smokes and chokes)
void GameProjGhost(int type, const class CVector &pos);
// a vehicle that is no car: its tyres' states to (apply: from) a damage record's wheels (VC: a bike's two)
void GameBikeWheels(class CVehicle *v, uint8 *wheels, bool apply);
float GameMaxArmour(void);	// the local player's armour cap (VC: 150 with the perk)
bool GameDrawWeaponIcon(int weapon, const class CRect &to, uint8 alpha);	// the HUD's own icon of a weapon, drawn there; false: it has none, or not loaded
// the chat's line so far (letters only), typed on after the chat's key and the letters before it (still in the exe's cheat buffer): true,
// and the cheat ran, when they end in a cheat that began at the key or before it
bool GameLineCheat(const char *line);
void GameFontNoShadow(void);	// the font without the drop shadow (SA: nor the edge) that the last text left on
bool GameWorldToScreen(const class CVector &at, float &x, float &y);	// a place in the world as pixels of the screen; false: behind the camera
void GameFixBike(class CVehicle *v);	// guest: the host's garage repaired the bike this guest rides: fix this game's copy (III has no bikes)
// host: a fist or melee weapon of `by` (nil: nobody's) strikes this car there: the dent and the crime as the engine gives them (III has none)
void GameMeleeCar(class CVehicle *v, class CPed *by, int weapon, float impulse, int piece, const class CVector &at, const class CVector &normal);
void GameBurstTyre(class CVehicle *v, int wheel);	// burst this tyre (0..3 as the damage record counts them) as the engine does
// event 63's flags past III's, for the car the guest drives (VC: 6 the tyres cannot burst, 7 frozen, 8 heavy, 9 anchored, 10 forward speed
// x100)
void GameCarFlag(class CVehicle *v, int flag, int value);
uint32 GamePickupExtra(const class CPickup &p);	// host: WorldPick.extra of this pickup (0: nothing of the game's own)
void GamePickupApply(class CPickup &p, uint32 extra);	// guest: the host's extra for its copy of that pickup, at every list
// the other player collected this pickup: true if it is one that stays and was emptied here (false: it goes, as pickups do)
bool GamePickupEmptied(class CPickup &p);
void GameMarkPhotographed(CPed *ped);	// host: the guest photographed this ped
void GameSideReset(void);	// a side mission started: the paramedic's carriers and the guest's ambulance forgotten (coop_sidejob_game.cpp)
// a bullet smashes this object at once (VC: a smash-completely effect; III: never, its bullets only push)
bool GameBulletSmashes(class CObject *o);
// host: the guest's bullet hit this mission object, fired from about there: what a bullet of this game does to it
void GameBulletOnObject(class CObject *o, const CVector &from);
bool CoopCheatEvent(const EvGame &g);	// EV_GAME 2 in both games: the other player's typed cheat, run here (true: it was one)
// a typed cheat (newest letter first) is one of this game's wanted cheats: the host runs the guest's on the guest's stand-in
bool GameCheatIsWanted(const char *typed);
// free entries left in this game's ped model info store (CModelInfo::ms_pedModelStore): AddPedModel past its end writes over what follows it
int GamePedModelRoom(void);
// the on/off cheats of this game as bits (III: fast time, wheels only, flying cars, grip, nasty limbs), coop_game.cpp
uint32 GameCheatSwitches(void);
void GameSetCheatSwitches(uint32 bits);	// set them to the other player's (EV_GAME 150)
// EV_GAME 150: this game's on/off cheats, for the other to copy (after a cheat; the host's at each link)
void SendCheatSwitches(const char *why);
void GameEvent(const EvGame &g);	// the other side's EV_GAME (the game's own reliable event)
void GameFrameStart(void);	// CCoop::Process, first
void GameAfterPlacing(void);	// CCoop::PostWorld, after the avatar is placed
extern float coopFootTurn;	// set in GameAfterPlacing: how far this player's legs are turned off its body, radians (0: as in III), sent on foot
void GameIntroEnded(void);	// GuestEnter: the local intro was cut short (what its script would have done at its end)
void GameResetGuestLink(void);	// GuestEnter, after guest.link: the game's own guest per-link state that guest.link.game cannot hold
// the in-story host's wait: the exe's user pause, on while the friend has not linked, off when the wait ends
void GameUserPause(bool on);
// host, linked: a script moved the host player there (VC: onto an interior's floor, the area)
void GameScriptMovesHost(const CVector &pos);
bool GameAvatarRide(void);	// UpdateProxy: the avatar rides with its player in something only this game has (III: a train); true: placed
void GameSitAnim(CPed *ped, CVehicle *car, bool driver);	// a seated avatar's sit anim
// host: the guest took v's wheel by a warp: what the engine's PedSetInCarCB does to the passengers (VC: they get out)
void GameDriverTaken(CVehicle *v);
// a jack by the guest's avatar: the game's own passengers-leave rule (VC's MakeNonDraggedPedsLeaveVehicle)
void GameJackPassengers(CVehicle *v, CPed *dragged);
bool GameRideAnimOn(CPed *ped);	// a sit anim of this game's own vehicles is on (VC: a bike's)
bool GameSeatAims(CPed *p);	// the local player aims from its seat (VC: riding pillion or in a car's passenger seat): sent as COOP_ACT_AIM like aiming on foot
// AvatarDriveBy: the avatar drives something that is no car or boat and its player shoots from it now (VC: a bike)
bool GameAvatarRiderDriveBy(void);
// a passenger in a right seat whose drive-by lean (DRIVEBY_R) just started: this game's own pose for it (III: the left lean mirrored)
void GameSeatDriveByPose(CPed *p);
CAnimBlendHierarchy *GameAnimSource(CAnimBlendHierarchy *h);	// the group's hierarchy for a stand-in (the mirrored lean)
bool GameAvatarSeatAim(void);	// AvatarDriveBy: the avatar aims from a seat only this game has (VC: pillion); true: handled
bool GamePillionCam(void);	// GunnerCam: the local player rides pillion (VC): the mouse turns the camera, the gun follows it
bool GameStoryMission(int index);	// mission script `index` of main.scm is a story mission (both players start it together)
void GameSetBikeLean(CVehicle *v, float angle);	// a bike's m_fLeanLRAngle from the wire
CVehicle *GameOwnKindVehicle(int model, uint8 createdBy);	// a vehicle of a kind only this game has (VC: a bike), nil: not one
bool GameSkipContact(CEntity *a, CEntity *b);	// CCoop::SkipContact: a pair this game never lets collide (VC: the two RC toys)
bool GameCutHeroLeads(void);	// the game's own hero (Tommy) is always a cutscene's player (the host's): only the hero has the voice lines
// the game's own ped models the player can pick, in the menu's order: the model (lower case, its textures under the same name) and its label
struct PedChoice {
	const char *model, *label;
};
extern const PedChoice gamePeds[];
extern const int numGamePeds;
bool GameIsHeroOutfit(const char *name);	// a model name that is the game's hero in one of its outfits (VC: player, playN, csplay*)
// a cutscene actor's body in world space after the world step: the root bone, the lowest and highest bone; false: no bones read
struct CoopBodyPose {
	CVector pos, right, fwd, up;
	float feetZ, topZ;
};
bool GameBodyPose(CEntity *e, CoopBodyPose *p);
// a cutscene follower's head turned deg (left positive) about the world's up, over the pose its anim gave it this frame; false: not here
bool GameTurnHead(CEntity *e, float deg);
// a cutscene actor's jaw as its head has it (two of its axes in the head's frame): it moves when the actor speaks; false: no jaw to read
bool GameJaw(CEntity *e, CVector axes[2]);
void GameNeedCollision(const CVector &at);	// the floors and walls at a place in memory now, nothing let go for it
// a cutscene's follower planned by hand for one shot (coop_cutfollow.cpp): mode 's' stands at x y z turned to heading, 'a' is absent;
// the list ends with a nil scene. Empty to start: a shot the planner gets wrong is put right here
struct CoopCutOverride {
	const char *scene;
	int shot;
	char mode;
	float x, y, z, heading;
};
extern const CoopCutOverride gameCutOverrides[];
void GameAddTrace(CVector src, CVector dst);	// a bullet trace
void GameGarageBox(const class CGarage &g, float *box);	// a garage's bounds: x1 x2 y1 y2 z1 z2 (unordered)
// a garage's shape for MiscGarage (what GameAddGarage rebuilds it from)
void GameGarageWire(const class CGarage &g, float *box, uint8 *pad);
void GameAddGarage(const float *box, int pad, int type, int target);	// the guest builds a garage of the host's (box as GameGarageBox)
bool GameSaveSlot(int slot);	// PcSaveHelper.SaveSlot, true: saved

// ---- the plugin (core/src and the game's directory)
extern const char *CoopClipboard(void);	// the plugin's core/src/coreui.cpp
// typed text (core/src/core.cpp): the characters and the wheel's turns the window got since CoopTyping(true)
void CoopTyping(bool on);
unsigned char CoopTypedChar(void);	// the next one (Windows-1252; Enter, Esc, Backspace and Ctrl+V as their control characters), 0: no more
int CoopTypedWheel(void);	// notches since the last call, up positive
bool CoopKeyHeld(int vk);	// a Windows virtual key, never while another window has the focus
bool CoopClipboardSet(const char *text);	// core/src/coreui.cpp: the text onto the clipboard, true: it is there
// core/src/win.cpp: one HTTP request for coop_natlink.cpp (declared in coop_natlink.h; tools/nettest/http.cpp in the unit tests)
bool CoopHttpRequest(const char *method, const char *url, const char *body, int timeoutMs, int *status, char *answer, int answerSize);
// the plugin's core/src/crashwatch.cpp: this game's bug report (its log, scrubbed) sent on a thread of its own; an empty id gets a new
// one written back; false while a report is still being sent
bool CoopBugReportStart(char *id, size_t idSize, const char *side, const char *note);
bool CoopBugReportAsks(void);	// [crash] report=ask: the other game's report waits for this player's own REPORT BUG
// REPORT BUG's window (the crash handler's, a process of its own: the report word for word, the player's note, Send or not) while the
// game runs on: 1 opened, 0 a report is still under way, -1 the window did not start; an empty id gets a new one written back
int CoopBugReportOpen(char *id, size_t idSize, const char *side, bool joins);
int CoopBugReportResult(char *said, size_t size);	// 1 sent, 2 the window closed unsent, -1 not sent (said: why), 0 nothing new
#ifdef COOP_TESTHOOKS
// test only: the open report window's note typed and Send (or Don't send) pressed; false: no window yet
bool CoopBugReportTestPress(bool send, const char *note);
#endif
// game contract: the mods this game runs (the other modules and mod settings in the game folder)
int GameMods(CoopMod *out, int max);
void WarpPlayerOutOfCar(CPlayerPed *ped);	// the plugin's script code: takes a player out of its car at once

// ---- the game's part of a shared file: extern, defined in shared/<game>/coop_<area>_game.cpp beside the shared coop_<area>.cpp
struct CommandStart;
struct TaxiDest;
// coop_anim_game.cpp: the anim group a weapon's own anims (past the standard group) are in, -1 if it has none (VC: a hammer's swing;
// III's are standard anims)
int GameWeaponAnimGroup(int weapon);
int GameAssocGroup(CAnimBlendAssociation *a);	// the group an association was made from
// the non-weapon group of its own an anim id past the standard ones belongs to (VC: a dancer's, a sunbather's), -1 none
int GameSceneAnimGroup(int id);
bool GameGroupHasAnim(int group, int id);	// that group is loaded and holds the id
// coop_npclist_game.cpp: this game's own ride for a mirror ped (III: a train); true: placed
bool GameMirrorPedRide(MirrorPed *m, const NpcPed &np, CPed *ped, const CVector &pos);
// coop_ownership_game.cpp: a wait state's anims are loaded here (VC: a sunbather's come with the beach models)
bool GameWaitStateReady(int ws);
// coop_script_game.cpp
void GameCutsceneHead(const CutEv &e, char *name, bool loaded);	// a cutscene head's model and anims (the player's own head)
void GameRcEvent(const CutEv &e);	// the RC car events of the cutscene channel
void GameBikeKnockRider(const CutEv &e);	// the other game's bike threw its rider (the avatar was spared: its own game decides): this game's player falls too
void GameMeleeBlow(const EvGame &g);	// hooks.cpp: the other game's blow sound, played at its position
void GamePickupSound(const EvGame &g);	// hooks.cpp: the other game's pickup's collect sound
bool PlaceAtContact(int n);	// the guest placed at contact point n (a mission launched while linked); false: none
void GameSendMisc(MiscHeader &h, uint8 *out);	// host: the game's parts of the misc packet
bool GameMiscPart(int part, const uint8 *body, int n);	// guest: a misc packet part of the game's own; true: taken
void GameFillMiscGame(MiscGame &gm);	// host: the game's fields of MiscGame
void GameScriptLinkLost(void);	// guest: what the host's script set on this screen and pad and only it would unset
void GameJoinerEvents(void);	// host, once a link as the guest joins: the game's cut events that may be older than the cut ring keeps
// a 100% checklist row: its name, done and total, where a one-off starts (the island); nil past the last row
const char *GameChecklistRow(int row, int *done, int *total, const char **where);
void GameApplyMiscGame(const MiscGame &gm);	// guest: the host's game fields of MiscGame
void GameGuestMiscFrame(void);	// guest, each frame: what the misc packet set and must be held
// coop_sidejob_game.cpp
int GameSideCarrier(void);	// the paramedic: who carries a patient now (bit 1 host, 2 guest)
// host: the number the guest is shown for the on-screen counter at this script offset (value: the script's, which the host's screen shows)
int32 GameGuestCounter(uint32 off, int32 value);
// host: the engine's message queues were changed for the guest's taxi job's or back (SwapGuestTexts): who the texts are for is asked of
// the texts a command adds, so the slots now in are taken as they are
void GameTextsSwapped(void);
// host: the engine's note of the car the mission script stored last (STORE_CAR_PLAYER_IS_IN: its handle, and whether it was traffic) and
// the one given change places: with one note for two taxi jobs the second's store made the first's cab traffic again
void GameSwapStoredCar(int32 &handle, bool &wasTraffic);
bool GameOddJob(int n);	// mission script n is an odd job
const TaxiDest &GameTaxiDest(int region, int k);	// extra destination k (< COOP_TAXI_EXTRAS) of a region
bool GameTaxiDestOpen(int region, int k);	// whether a car can get to extra destination k yet: false while the story keeps its island shut
int GameTaxiRegion(int lo, int hi);	// the region the script's draw lo..hi is the destination draw of; -1: not that draw
const float *GameTaxiVanilla(int region, int lo, int r);	// vanilla destination lo + r of that draw: its centre x, y
void GameTaxiSetArea(const TaxiDest &d);	// an extra destination's drop-off area into the script's globals
// a side mission's command this game runs its own way (III: the paramedic's patients as whoever carries them; VC: in a taxi or
// paramedic job the partner may take a fare or patient over); true: run, *r its result
bool GameSideCommand(CRunningScript *s, const CommandStart &at, int32 cmd, int8 *r);
// an odd job's command this game runs its own way; true: run, *r its result
bool GameOddJobCommand(CRunningScript *s, const CommandStart &at, int32 cmd, int8 *r);
// a main-space script whose checks ask one player, the one at its place (III: the car park); true: run, *r its result
bool GameOnePlayerCommand(CRunningScript *s, const CommandStart &at, int32 cmd, int8 *r);
bool GameShopScript(CRunningScript *s, int16 *charVar);	// a shop's script; *charVar the global holding the player's ped
// around each of its commands (VC: each shop on its own copy of their shared globals; the mall's shops run while the guest is in the mall)
void GameShopCommand(CRunningScript *s, bool begin);
void GameShopReset(void);	// a game start: the shops' copies are taken again
// the check a visit starts from (VC: the marker's stopped-on-foot locate; III: the shop's area with no visit running)
bool GameShopEntry(CRunningScript *s, int32 cmd);
// a visit lasts (VC: while the script holds the controls; III: also while its visit variable is set, the player walks the shop free)
bool GameShopVisitOn(CRunningScript *s);
// cooptest_game.cpp (test builds only: core/tools/asi-build.sh compiles the test files with COOP_TESTHOOKS alone)
namespace CoopTest {
bool GameShootPlane(CPed *me, char *args, CVector &at, float &dist);	// shoot:plane's target; false: the step ends here
bool GamePlaneRocketTest(CVector *at);	// a plane's rocket test target
void GameShotFired(bool heli, char *args);	// a test shot from a heli or plane
void GameTestWatch(void);	// each frame from Steps
void GameLoadCollisionAt(float x, float y);	// the world's collision around x,y in memory now (a probe far from the player)
bool GameSpotFix(const char *name, CVector &to);	// a named spot from game data; true: keep its height
void GameDropMissionCleanup(void);	// COOP_DROPMISSION: what the game's mission cleanup leaves
int GameTestCivModel(void);	// a plain civilian model for test peds, requested
// a garage's middle, its longer side's direction, its sides
void GameGarageShape(CGarage &g, CVector2D &mid, CVector2D &along, float &l1, float &l2);
CVehicle *GameNewVehicle(int model, uint8 createdBy);	// a land vehicle of the model's class (not a boat)
bool GameFlyableHeli(int model);	// a helicopter a player can enter
}

// ---- CCoop members a game defines (coop.h, its last section: a class member cannot be declared here): the RC car (coop_mirror_game.cpp),
// the side jobs' partner, fare and drop-off area and the doors script (coop_sidejob_game.cpp), VehGunFired, missionKeys and
// numMissionKeys (coop_game.cpp)
