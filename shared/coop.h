#pragma once

extern bool coopCopsOwned;	// the guest takes the police that are after it (coop_ownership.cpp); a game may switch it off
#include "coop_channel.h"	// CutKind, for the inline calls of CutEvent below

// Co-op link: unlocked after the first story mission, then one player hosts (F9)
// and the other joins (F10, address read from coop.txt). UDP, a state packet about every frame.
class CWanted;
// the two frame rates the link runs at (the host's setting, CoopFps) and the ms between NPC lists at each
#define COOP_FPS_LOW 30
#define COOP_FPS_HIGH 60
// the NPC list goes every frame: three quarters of a frame at either rate (a whole one skipped the list of a frame that came a little early)
#define COOP_LIST_MS_LOW 25u
#define COOP_LIST_MS_HIGH 12u
// distances the games' own files use (metres)
#define COOP_OBJ_REAL_M 80.0f	// a street object within this of a player is a real one, further off a dummy (the exe's own)
#define COOP_POP_COUNT_M 120.0f	// the population caps count the peds and cars within this of the pass's player
#define COOP_CLEAR_KEEP_M 160.0f	// what stands within this of the guest stays when the host's restart clears the world
#define COOP_FLAME_SPARE_M 15.0f	// peds within this of the guest's own flame are spared here: the host burns them
#define COOP_PHONE_NEAR_M 30.0f	// a phone within this of the guest counts as seen
#define COOP_HOST_CAR_AWAY_M 5.0f	// the host's car further than this from the spot a script checks is not at it
#define COOP_FARE_NEAR_M 90.0f	// a side job's fare is looked for within this of its driver
// CCoop::SensorWanted(what, value): the wanted-level command a script gave the guest's stand-in. Anything not listed (4) sets
// IgnoredByEveryone, the final branch.
enum {
	SENSOR_WANTED_LEVEL = 0,
	SENSOR_WANTED_NODROP = 1,
	SENSOR_SWAT_REQUIRED = 2,
	SENSOR_IGNORED_BY_COPS = 3,
	SENSOR_IGNORED_BY_EVERYONE = 4,
	SENSOR_CRIME_SENSITIVITY = 5,
	SENSOR_FBI_REQUIRED = 6,
	SENSOR_ARMY_REQUIRED = 7
};
// a CutType number kept out of coop_channel.h's wire region (CutEv is unchanged; only San Andreas sends it): one of the host's script
// commands run again on the guest (GameRcEvent)
static const int CUT_SCRIPT_COMMAND = 203;
class CCoop
{
public:
	// ---- coop.cpp: the link, the frame, the menu
	// CRadar::ShowRadarTrace(WithHeight): the other player's dot drawn as an arrow (true: drawn, skip the dot)
	static bool RadarTrace(float x, float y, uint8 r, uint8 g, uint8 b);
	static void Process(void);
	static bool IsLinked(void);
	// host: UseDetonator runs for the guest's press (the script's car bombs are the host player's; remote grenades are each player's own)
	static bool guestDetonates;
	// the script hid this game's player (SET_PLAYER_VISIBLE 0; the guest's by event 92): its avatar on the other screen is hidden too
	// (CoopPacket.hidden)
	static bool playerHidden;
	static void ScriptHidPlayer(bool hidden) { playerHidden = hidden; CutEvent(CUT_PLAYER_VISIBLE, hidden); }	// host, from SET_PLAYER_VISIBLE of player 0
	static bool IsMirror(class CEntity *e);	// guest: a copy of a host-world vehicle
	static bool IsMirrorPed(class CEntity *e);	// guest: a copy of a host-world ped
	static bool CopyLeavesDoorOpen(class CEntity *e);	// guest: a copy whose ped on the host gets out without shutting the door
	// guest: the searchlight of a mirrored police heli as the host has it, written over what this game's own step made of it
	static void MirrorHeliLight(class CVehicle *heli, float &x, float &y, float &bright);
	static uint8 MirrorHeliRopes(class CVehicle *heli);	// guest: a bit for each rope that hangs from the host's heli
	// the other player's avatar only looks like it shoots; the damage comes from hit events
	static bool IsAvatarHarmless(class CEntity *attacker);
	// a hit from such an attacker was dropped: a copy it struck does not flinch from it either (coop_anim.cpp)
	static void HarmlessHit(class CPed *ped);
	static void PedBumped(class CPed *ped, class CPed *by);	// the engine has run by into ped
	static bool CopyStaysGrounded(class CPed *ped);	// a copy whose original neither falls nor lands: the engine's own fall is not for it
	static bool IsQuiet(void);	// test runs: no pedestrian or traffic spawning, no police
	static void DrawHud(void);	// setup hint text, called from the 2D render pass
	static void HostLoadedGame(int mode);	// the save being loaded is to be hosted: 1 host, 2 host online
	static void MenuStart(int mode);	// main menu: 1 host, 2 host online, 3 join; starts a new game that waits for the link
	// host, join, host online, paste (with Ctrl): 1-12 an F key, else the character of a letter or digit key. The ASI reads them from its
	// ini
	static uint8 keys[5];
	static const char *KeyName(int which);	// "F9", "V": for the HUD lines
	static void Disconnect(void);	// pause menu > CO-OP > DISCONNECT: the link ends here and nothing rejoins or hosts again by itself
	static void MenuKey(int fkey);	// pause menu: as if F9 (8), F10 (9) or F11 (10) were pressed in the running game
	// co-op switched off by the player (the CO-OP: ON/OFF row, the ini's [ui] coop=off): no co-op HUD, the co-op keys do
	// nothing. A menu choice to host or join switches it on again
	static bool off;	// style-ok: function-static, a class member
	static void SetOff(bool off);	// saved in the ini; switching off ends a link or a host/join in progress first
	// session key: the settings file [CoOp] Key, COOP_SESSIONKEY, or "/key" after the join address. Mixed into MyVersion(): a peer without
	// the same key is dropped as a version mismatch (the host linked with the first packet whose version matched, so anyone who found the
	// port was the guest)
	static char key[32];
	// the FRAME RATE row: 0 = 30 fps (the default), 1 = 60 fps (the host's choice; the guest follows while linked). Saved in
	// the plugin's .ini as [coop] fps=30|60, read at the first frame
	static int8 fpsSetting;
	static int CoopFps(void) { return fpsSetting ? COOP_FPS_HIGH : COOP_FPS_LOW; }
	static const char *FpsMenuText(void);	// the row's text: this side's pick, a linked guest's the host's rate
	static void FpsMenuNext(void);	// the row picked: 30 <-> 60, saved; a linked guest is refused (the host sets it)
	// REVIVE row (coop_revive.cpp): 1 = a player killed on foot goes down and another one can revive them. The host's choice,
	// saved as [coop] revive=on|off (on by default), read at the first frame
	static int8 reviveSetting;	// style-ok: function-static (a CCoop member, not a function static)
	static const char *ReviveMenuText(void);	// the row's text: this side's pick, a linked guest's the host's
	static void ReviveMenuNext(void);	// the row picked: on <-> off, saved; a linked guest is refused
	// the local player's damage handler, before the exe's: -1 = drop the hit (already down), 0 = as always, else the health to lend
	// around the exe's handler (the hit that would kill it), handed back to ReviveAfterHit
	static float ReviveGuard(class CPed *ped, int weapon);
	static void ReviveAfterHit(class CPed *ped, float lent);	// the lent health back; the player at 0 goes down
	static void ReviveFrame(void);	// each frame, both sides: the down player's timer, the other one's CPR
	static void ReviveFill(uint8 &bits, uint8 &downLeft, uint8 &seq);	// the state packet's revive fields
	// PLAYER TAG row (coop_tag.cpp): 1 = the other player's name, health, armour and weapon are drawn over their head. Each player's own, saved as
	// [coop] tag=on|off (on by default), read at the first frame
	static int8 tagSetting;	// style-ok: function-static (a CCoop member, not a function static)
	static char playerName[COOP_NAME_CHARS + 1];	// [coop] name=, "" for none; style-ok: function-static (a CCoop member, not a function static)
	static const char *TagMenuText(void);	// the row's text
	static void TagMenuNext(void);	// the row picked: on <-> off, saved
	// PLAYER NAME row (coop_tag.cpp): picked, the name is typed into the row; Enter saves it as [coop] name=, Esc keeps the old one
	static const char *NameMenuText(void);	// the row's text, while typing with what is typed so far
	static void NameMenuPick(void);
	static bool NameTyping(void);	// the keys are the name's: the menu and the cheats take none
	static void NameMenuFrame(bool rowShown);	// every menu frame, after the menu's own; false: its page is gone, the typing stops
	// PLAYERS row (coop_tag.cpp, coop_multi.cpp): how many this game hosts for, itself too, saved as [coop] players=. Picked, the number is
	// typed as the name is (or DPad left and right, Cross); NameTyping and NameMenuFrame are for both rows
	static int PlayersSetting(void);
	static void PlayersSet(int players);
	static const char *PlayersMenuText(void);
	static void PlayersMenuPick(void);	// a linked guest is refused
	static bool PlayersTyping(void);
	// the CO-OP page's sub-menus (coop_settings.cpp): PLAYER, GAME, KEYS, NETWORK AND UPDATES, their rows by their names in the menu table
	static const char *SettingsPage(int i);	// the i-th sub-menu's name; nil: no more
	static const char *SettingsPageRow(const char *page, int i);	// its i-th row; nil: no more
	static void ReadKeys(void);	// the ini's [keys]
	static void SettingsMenuLoad(void);	// the page was entered: the values as the ini has them
	static const char *SettingsMenuText(const char *row);	// nil: not one of its rows
	static void SettingsMenuPick(const char *row);
	static bool SettingsTyping(void);	// a key row waits for its key: the menu takes none
	static void SettingsMenuFrame(bool rowShown);	// every menu frame, after the menu's own; false: the page is gone, nothing waits
	static int frameCap;	// the framerate co-op holds this game at (the setting; a linked guest: the host's), 0 = this game's own limiter and cap
	static int FrameCap(void) { return frameCap; }
	static void FramerateLock(void);	// each frame: FrameCap() from the setting (Process does it; a plugin that caps the main menu calls it there)
	// the plugin: FrameCap() into the exe's limiter flag and cap; hold false puts the player's own back. Called once a frame (the default:
	// an unlinked game's menu has the player's own), or with true after the exe's frame and false before it: only the limiter sees ours
	static void ApplyFrameCap(int8 &limiter) { ApplyFrameCap(limiter, IsLinked() || !FrontEndMenuManager.m_bMenuActive); }
	static void ApplyFrameCap(int8 &limiter, bool hold);
	static const char *StatusText(void);	// pause menu status line
	static bool HoldMode(void);	// a co-op new game is waiting for the other player (story script paused after the player exists)
	static bool HoldScript(void *script);
	static bool IsHostLinked(void);	// host with a guest: script checks on the player also ask the guest
	static void CompareBegin(void);
	static void NoteCompare(bool raw);
	static bool GuestCheckFailed(void);
	static bool GuestCheckPassed(void);	// the check just run passed (as whoever was the player)
	static bool SensorSwap(bool on);
	static bool IsGuest(void);	// joined player: the host runs scripts, population and traffic
	static bool IsProxy(class CEntity *e);	// the remote player's stand-in ped or vehicle
	// guest: a mirror car that is not this game's own may not blow up here (logged): the wreck comes from the host
	static bool BlowUpBlocked(class CVehicle *v, void *caller);
	static bool IsGuestCar(class CVehicle *v);	// host: the vehicle the guest sits in (its seat is the host's copy of a car)
	// a script warped the local player into a car: its exit key does nothing until let go (the key that skipped the cutscene would take the host
	// out of the car the same frame), or the held key just stole the driver's seat
	static bool exitKeyHeldAtWarp;
	// host: the script has the player's controls off (SET_PLAYER_CONTROL 0); sent every packet, the guest is held with it
	static bool scriptHoldsPlayer;
	// host: the running story mission was started by the guest (its locate at the contact, LOAD_AND_LAUNCH_MISSION_INTERNAL); guest: told
	// per cutscene object (CutEv.id2)
	static bool missionByGuest;
	// the script whose last locate/area check was satisfied by the guest alone: its ACTIVATE_SAVE_MENU is skipped (the guest at the
	// cassette must not save the host's game)
	static void *guestLocateScript;
	// after CWorld::Process: placing from the other side's state, then this frame's state and list go out
	static void PostWorld(void);
	// test only (the aimlock step): this player's shot goes at the locked target (false: no lock, or a shipped build)
	static bool TestAimPoint(class CEntity *shooter, class CVector &from, class CVector &target);
	// always-on log: the player is sent into/out of a car (objective; -1 = SetExitCar) with the caller's offset for addr2line -f -e <binary>
	static void LogPlayerObjective(int objective, void *from);
	// the command RunScriptCommand runs now (opcode, ip) and the last mission script launched (a decode fault names them)
	static int scriptCmd, lastLaunch;	// style-ok: function-static, class members
	static unsigned missionLaunches, scriptCmdIp;	// style-ok: function-static, class members
	static void *runningScript;	// host: the script whose command runs now (CRunningScript::ProcessOneCommand)
	// host: a main-space script the guest's own check started (the safehouse's save) holds the guest's controls, not the host's
	static bool guestOnlyHold;
	// ---- coop_net.cpp: packets and events
	static void PlayerFired(void);	// the local player fired a shot (CWeapon::Fire): counted in CoopPacket.shotCount
	static void ReportBug(bool inGame);	// CO-OP page REPORT BUG: the crash handler's report window opens beside the game (coop_bugreport.cpp)
	// ---- coop_avatar.cpp: the other player's avatar, seats, car placing, shots
	static bool PrepareGuestPad(class CVehicle *v);	// host: true if the guest is driving v; pad 1 then holds the guest input
	static void EnterObjective(class CPed *ped, class CVehicle *v);	// the enter-vehicle key was pressed near v
	static void AvatarUndress(int model = 0);	// model (MI_PLAYER) is about to be unloaded: an avatar wearing it loses it too
	// host: a script command changed a flag of v that has no event of its own; the guest's copy of the car it drives gets the whole set
	// (event 140)
	static void ScriptCarState(class CVehicle *v);
	// host: SET_CAR_STATUS of the car the guest drives: true = not set (its copy here stays STATUS_PLAYER: the guest's game drives it)
	static bool ScriptCarStatus(class CVehicle *v, int status);
	// host: SET_CAR_HEADING (moved false) / SET_CAR_COORDINATES (from: where it was) of the car the guest drives: the guest's own copy
	// turns or moves (event 160)
	static void ScriptPosedCar(class CVehicle *v, bool moved, const class CVector &from);
	// host: EXPLODE_CAR of the car the guest drives: the guest's own copy blows up too (event 161)
	static void ScriptBlowsUpCar(class CVehicle *v);
	// host: a script's CLEAR_AREA_OF_CARS / ClearSpaceForMissionEntity leaves v alone: the guest sits in it, walks to it or works its door
	static bool GuestKeepsCar(class CVehicle *v);
	// host: IS_POINT_OBSCURED_BY_A_MISSION_ENTITY found these n: a log line when the guest's avatar or car is one (log only)
	static void PointObscured(const class CVector &at, int n, class CEntity **found);
	// host: IS_CAR_IN_AIR_PROPER asked of the copy of the guest's car: the answer (a log line per change)
	static bool ScriptCarInAir(class CVehicle *v, bool inAir);
	static uint8 throwPower;	// this game's player's last throw, power x100 (CoopPacket.hidden bits 1-7)
	static void Threw(float power);	// CWeapon::Fire: the local player threw a grenade, molotov or the like
	static float AvatarThrowPower(void);	// the power of the other player's last throw (0.3 when unknown)
	static bool cheatRemote;	// the cheat running now is the other player's, replayed (CPad::CoopReplayCheat)
	// this game's player completed a cheat (CPad::AddToPCCheatString's buffer, newest letter first): the other game runs it too (EV_GAME 2)
	static bool ChatOpen(void);	// a chat line is being typed: the keys are its own
	static void ChatSay(const char *text);	// a line of this player's, sent and shown
	static void CheatTyped(const char *typed, bool buttons = false);
	// host: where a cheat's car appears: beside the joined player when that player typed it
	static class CVector CheatSpot(const class CVector &mine);
	static bool PlayerWearsOtherModel(void);	// MI_PLAYER is not the outfit the script asked for (another mod loaded another model)
	static void PlayerSaid(class CEntity *e, int32 sample);	// the audio queued a player line: the local player's goes to the other game
	static int32 AvatarLine(void);	// the line the other player just said, for its avatar to say now (once): -1 none
	// host: the copy of the guest's car does not touch it here (SkipCarCrash, SkipPedHit)
	static bool SkipContact(class CEntity *a, class CEntity *b);
	// host: a cop car ramming or blocking the guest: this side's physics decides its contacts with the copy of the guest's car
	static bool ChasingCar(class CVehicle *v);
	// host: the guest's car and another car (not the host's own): the guest's game decides that crash (CoopPacket.pushed)
	static bool SkipCarCrash(class CVehicle *a, class CVehicle *b);
	// host: the guest's car and a ped: the guest's game runs it over (GuestRanOver)
	static bool SkipPedHit(class CVehicle *v, class CPed *p);
	// host: the blow-up-cars cheat leaves this car to the guest's game (its car, a car it owns, its RC car): that game runs the cheat too
	// and its wreck comes from there
	static bool CheatSparesCar(class CVehicle *v);
	static bool AvatarPuppet(class CPed *p);	// the avatar plays the other player's animation set: the engine starts no gait on it
	// a hit on the other player's avatar: sent to that player's game instead of applied here
	static bool AvatarHit(class CPed *victim, class CEntity *by, int weapon, float damage, int piece, int dir);
	static bool ApplyingRemoteHit(void);	// this game is taking a hit the other game sent (its avatar's attacks count then)
	// the outfit the script's cutscenes expect while another model is worn; false if it already was
	static bool SetPlayerOutfit(const char *name);
	// IS_PLAYER_WEARING with a skin on: 1 the outfit is that one, 0 another, -1 no skin worn (the game's own check answers)
	static int SkinWornIn(const char *outfitName);
	// the skins of players/ loaded into the streaming (the game's hook in CStreaming::Init, after its directory is read)
	static void LoadSkins(void);
	// CStreaming::RequestSpecialModel(MI_PLAYER, name): the outfit the script asked for kept, and the model the player wears in it
	static const char *PlayerModelName(const char *name);
	static const unsigned short *SkinMenuText(void);	// the CO-OP menu's PLAYER row: "PLAYER: <SKIN>"
	static void PlayerModelAsked(void);	// after that request: the street ped's directory entry it needed is out again
	static void SkinMenuPick(void);	// that row picked: the next skin or ped (kept in coopplayer.txt)
	static void SkinMenuFrame(bool onRow);	// every menu frame; onRow: it is the highlighted row, left and right change the player
	static int VoiceOf(class CEntity *e);	// the skin whose voice that speaker's player lines use: 0 the game's own
	// that skin's line for the sample into *buf (grown to *cap): its bytes, -1 when the skin has no such line
	static int32 VoiceRead(int voice, uint32 sample, void **buf, uint32 *cap);
	// host: WARP_PLAYER_INTO_CAR into the car the guest drives: the guest is told to get out first
	static void ScriptTakesDriverSeat(class CVehicle *v);
	// a vehicle's rocket pair left (VC: the Hunter): counted when this game's player flies it (CoopPacket.vehRockets)
	static void VehRocketFired(class CVehicle *v);
	// guest: the copy of the vehicle the host flies (its replayed rockets end without a blast of their own)
	static bool HostGunship(class CEntity *e);
	// CVehicle::DoFixedMachineGuns, around each round: on the guest, when its own player drives, the round's hits are that vehicle's
	// (FixedGunShooter; nil otherwise, as the engine has it)
	static void FixedGunBegin(class CVehicle *v);
	static void FixedGunEnd(void);
	static class CEntity *FixedGunShooter(void);
	// CVehicle::DoFixedMachineGuns fired a pair: counted when this game's player drives (CoopPacket.boatShots)
	static void BoatGunFired(class CVehicle *v);
	// this game's own player is v's driver (whatever the AI player swap says), or not linked
	static bool LocalPlayerDrives(class CVehicle *v);
	// linked and this game's player does not drive v: its horn key does nothing to v here (logged when pressed)
	static bool KeysNotMine(class CVehicle *v, const char *what);
	// the pad v's stick and pedals are read from: 0 when this game's own player drives it (or not linked), else pad 1, held blank (this
	// game's copy of the other player's vehicle: its motion is the driver's game's)
	static int DriverPad(class CVehicle *v);
	// linked: the local player presses enter on or beside a boat someone drives: into its free passenger seat (vanilla only ever boards a
	// boat as driver)
	static bool BoardBoatAsPassenger(class CPed *ped, class CVehicle *boat);
	// host: CREATE_CHAR_AS_PASSENGER into seat (-1 any): a player in it: another free seat, else that player is put out at once; returns
	// the seat to use
	static int ScriptPassengerSeat(class CVehicle *v, int seat);
	// host: SET_CHAR_OBJ_LEAVE_CAR on the host's player for the car the guest sits in: the guest gets out too (Back Alley Brawl's hotel
	// drop-off)
	static void ScriptPlayerLeavesCar(class CPed *ped, class CVehicle *v);
	// host: SET_CHAR_OBJ_ENTER_CAR_AS_PASSENGER into a car with no free seat: the player riding as passenger is asked out (Misty into a
	// two-seater with both players in it softlocked the mission)
	static void ScriptPedWantsSeat(class CPed *ped, class CVehicle *v);
	// host: a player passenger of v is on its way out: a ped seeking a seat waits instead of giving up
	static bool SeatBeingFreed(class CVehicle *v);
	// host: SET_CHAR_OBJ_ENTER_CAR_AS_DRIVER into a car whose wheel the guest holds (seated or walking to it): true = the host's player
	// takes a free passenger seat instead; none free, or a script ped: false, and the order pulls the guest out
	static bool ScriptDriverSeatHeld(class CPed *ped, class CVehicle *v);
	// host: CPed::SetCarJack: a script ped ordered to drive v jacks the guest's avatar from its wheel (the engine jacks nobody out of a
	// mission car for a script ped)
	static bool ScriptPedJacksAvatar(class CPed *jacker, class CVehicle *v, class CPed *inSeat);
	// a cutscene's player object wears the lead's outfit on both sides (CutsceneLeadIsGuest): MI_PLAYER for the lead's own game, the
	// avatar's model on the other's
	static int CutscenePlayerModel(int modelId, bool byGuest);
	// the outfit a scene's own model of the hero is picked for (VC: csplayN): nil the game's pick, "" none (the guest loads what the host has)
	static const char *CutsceneLeadOutfit(void);
	static bool CutsceneLeadIsGuest(bool byGuest);	// the guest is the cutscene's player (VC: Tommy's clothes; III: the starter)
	// a cutscene object made for the script (model: the script's): the scene's player, the follower's lead, when it is one
	static void CutsceneLead(class CObject *o, int model, bool byGuest);
	static bool CutsceneLeadAt(class CVector *pos);	// a cutscene's lead and where it stands: the collision to load there
	static void CutsceneObjectAttached(class CObject *o);	// a cutscene object put on a vehicle: the lead rides, the follower hides
	// the pad of whoever works v's turret / cannon: the passenger when the other player rides along, else the driver; nil when it is not
	// this game's to run
	static class CPad *GunnerPad(class CVehicle *v);
	// host: the guest works v's gun: its angles (sent from its own copy), true when they apply
	static bool GuestGunAngles(class CVehicle *v, float *lr, float *ud);
	// this game's player turns v's turret/cannon (alone, or not linked); false when the other player works it
	static bool LocalWorksGun(class CVehicle *v);
	static bool GuestCarPedals(class CVehicle *v);	// host: the guest car's steering/pedals from the guest's state (after the pad read)
	static void PlaceGuestCar(void);	// host, after CWorld::Process: the guest's car where the guest has it (guest: the host's car)
	// after CWorld::Process: the on-foot avatar at the other player's dead-reckoned position
	static void PlaceAvatar(void);
	// host: weapon/explosion damage to its copy of the guest's car, forwarded to the guest
	static void GuestCarHit(class CVehicle *v, float damage);
	// a burning car blows up (and pays) on this side: the host's own cars on the host, the guest's own car on the guest
	static bool OwnsCarFire(class CVehicle *v);
	// the local player works the gun of the car it sits in: the camera turns with the mouse and the gun follows it (free cam's car camera)
	static bool GunnerCam(void);
	static bool GuestGunShot(class CVehicle *v);	// host: the guest's gun fired once more (its shot counter moved): make the shot
	static bool GuestCannonOn(class CVehicle *v);	// host: the guest's fire truck cannon sprays
	// guest: my copy's gun would fire now (the host makes the real shot)
	static void GunFired(void);
	static float AvatarAimPitch(void);	// pitch of the avatar's gun while the other player aims
	// the avatar's bullet goes where the other player's went
	static bool AvatarShotTarget(class CEntity *shooter, const class CVector &from, class CVector &target, float range);
	static void PlayerShot(const class CVector &target);	// the local player fired an instant-hit shot ending there
	// the local player seated in v (seat -1 driver, else passenger slot); mayFire false for a driver with the other player aboard
	static class CPed *DriveByShooter(class CVehicle *v, int &seat, bool &mayFire);
	// PedSetInCarCB, passenger branch: a linked player whose door's seat is taken sits in the first free seat and that seat's door becomes
	// its door
	static void PassengerSeated(CPed *ped, CVehicle *v);
	static bool HornHeld(class CVehicle *v);	// guest: a player on the host holds this mirrored car's horn
	static bool GuestHornState(class CVehicle *v);	// host: the guest drives v; set its horn and siren from the guest's state
	// host: the guest stands in front of that payphone, on foot
	static bool GuestAtPhone(const class CVector &phonePos, const class CVector &phoneForward);
	static bool GuestNear(const class CVector &pos, float radius);	// host, linked: the guest is within radius of pos (2D)
	static bool GuestWasted(void);	// host: the guest was just killed (IS_PLAYER_DEAD)
	static bool GuestBusted(void);	// host: the guest was just arrested (HAS_PLAYER_BEEN_ARRESTED)
	static bool GuestCross(void);	// host: the guest holds the cross button
	static bool GuestCrossPressed(void);	// host: the guest's cross as the script's IS_BUTTON_PRESSED 0 16 (held guest only)
	// host: the guest pressed cross this frame (MESSAGE_WAIT's skip, as the host's GetCrossJustDown)
	static bool GuestCrossJustDown(void);
	// host: the guest's ammo of that weapon (CoopPacket.ammoSlot round robin), -1 not linked or not known
	static int32 GuestAmmo(int weaponType);
	static void GuestWeaponSlot(int slot, int32 *type, int32 *ammo);	// host: the guest's weapon slot (empty when not known)
	static void GuestWeaponsTaken(void);	// host: a script took the guest's weapons (not the host's)
	static void HostOwnPickup(int32 handle);	// host: a pickup the script made for the host's player alone: not listed to the guest
	static bool GuestHonking(void);	// host: the guest drives a car and holds its horn (the script's IS_PLAYER_PRESSING_HORN)
	// host: the car the guest drives counts as the player's vehicle (only-damaged-by-player cars and peds)
	static bool IsPlayersCar(class CEntity *e);
	// host: the guest driving v pressed its car gun while v carries a bomb to arm (arrives as a counter)
	static bool GuestCarGun(class CVehicle *v);
	static void CarGunPressed(void);	// guest: my car gun button went down in the car I drive (the host's copy may carry the bomb)
	// ---- coop_mirror.cpp: the host's peds and vehicles mirrored on the guest, ownership
	// guest: a copy of a host ped waits for (or wears) this ped model: the streaming of the law's models keeps it
	static bool MirrorWantsModel(int model);
	// guest: an owned ped steps or dives away (logged with the distance to my car: the reaction happens on my engine)
	static void OwnedPedEvades(class CPed *p, class CPhysical *from, const char *how);
	// guest: my car ran over a ped I own (the engine's own KillPedWithCar here)
	static void OwnedPedRunOver(class CPed *p, class CVehicle *car, float impulse);
	// guest: a mirror ped's own health ran out here (logged once per ped); the caller gives it its health back
	static void MirrorPedDiesHere(class CPed *p);
	// COOP_AUDIT: every collision the audio hears, counted per pair over 5 s
	static void CollisionReported(class CEntity *a, class CEntity *b);
	// COOP_AUDIT: every sound request, counted per sample over 5 s (a sound that never stops)
	static void SoundRequested(uint32 sample, int32 entity, uint32 loopCount, uint8 volume, const class CVector &pos);
	static void PedFired(class CPed *p);	// host: a ped fired a shot (CWeapon::Fire): counted in NpcPed.shots
	// the local player's jack goes on when its victim's copy was put out by the host first (the host drags its ped at the start of the
	// jack, the copy starts a round trip later, before the jacker's door anim ends: the engine then quit the jack and left the player idle
	// outside)
	static bool CopyAlreadyLeaving(class CPed *jacker, class CPed *victim);
	// guest: the local player takes v's driver seat through the passenger door: its mirrored driver gets out here (the host puts its own
	// out when the guest sits)
	static void JackMirrorDriver(class CVehicle *v);
	// guest: this map object is beside the car this guest drives: it may break and topple here (the host's copy hits it too and sends the
	// result)
	static bool OwnCarMayBreak(class CEntity *o);
	// before ProcessCollision files it by sector: a guest mirror vehicle with a non-finite pose goes back to the host's last pose; any
	// other entity non-finite or off the map is logged and set beside its vehicle or the nearest player
	static void HealNaNMirrorEntity(class CEntity *e);
	// ---- coop_world.cpp: pickups, effects, objects, damage, explosions
	// a tyre (0..3) of this vehicle burst here: told to the game that owns its wheels
	static void TyreBurst(class CVehicle *v, int wheel);
	// a fist or melee weapon of `by` strikes this car (the engine is about to dent it): true when the dent is the other game's to make
	static bool MeleeCar(class CVehicle *v, class CEntity *by, int weapon, float impulse, int piece, const class CVector &at,
		const class CVector &normal);
	static void PickupTaken(int model, const class CVector &pos);	// guest: its player collected this pickup
	static bool ApplyingObjects(void);	// guest: a host object state is being applied (ObjectDamage allowed)
	static void GuestRanOver(class CPed *p, class CVehicle *car, float impulse);	// guest: its own car hit this copy of a host ped
	// host: an explosion was added, the guest should see it; guest: its player's explosions (grenades) go to the host
	static void OnExplosion(int type, const class CVector &pos, class CEntity *culprit);
	static class CPlayerPed *HeliCulprit(int slot);	// whose crime a shot-down heli is: the guest's stand-in when its rocket did it
	// host: an explosion of the guest's (its stand-in the culprit) starts hurting things: the stand-in is the player meanwhile
	static bool GuestBlastBegin(class CEntity *creator);
	static void GuestBlastEnd(void);
	// host: damage of the guest's whose culprit is the stand-in but that lands outside a blast or hit event (a ped burning from the
	// guest's molotov or flame dies seconds later, the fire's source the culprit): the stand-in is the player for the call, so the
	// exe's InflictDamage registers the death as the player's (a rampage missed every one of the guest's burns)
	static bool GuestDamageBegin(class CEntity *culprit);
	static void GuestDamageEnd(void);
	// a bullet hit this object: the guest's own on a mirrored mission object goes to the host as its hit; true on the host for the avatar's
	// on a mission object (its player decides those hits)
	static bool GuestShotObject(class CEntity *shooter, class CObject *obj);
	// the camera weapon photographed this ped here: a guest tells the host (HAS_CHAR_BEEN_PHOTOGRAPHED reads the host's ped)
	static void PedPhotographed(class CEntity *ped);
	static void GlassChanged(class CEntity *window, int kind, const class CVector &point);	// a window cracked (1) or broke (2) here
	// host: a projectile of the guest's is in that box (IS_PROJECTILE_IN_AREA)
	static bool GuestProjectileIn(float x1, float x2, float y1, float y2, float z1, float z2);
	// ---- coop_script.cpp: cutscenes, text, garages, blips, stats, saves
	static uint32 SyncedMs(void);	// game clock, on the guest shifted to the host's: trains and planes run off it
	static void ApplyCrane(class CCrane *c, float angle, float offset, float height);
	// host: a cutscene script command ran, replay it on the guest
	static void CutEvent(int type, int a = 0, int id = 0, int id2 = 0, const class CVector *v = nil, const char *name = nil,
		const class CVector *v2 = nil, int col = 0);
	// host: the script drew a marker/corona/light this frame, the guest draws it too
	static void DrawEvent(int type, const class CVector &pos, float size, int r = 0, int g = 0, int b = 0, int a = 0, int c = 0, float angle = 0.0f);
	static void CutsceneSkipKey(void);	// a skip key in a cutscene: FinishCutscene, but never for a linked guest
	// pause menu CO-OP page: the story mission to start (index into CCoop::missionKeys: script FIRST_STORY_MISSION + n)
	static int8 missionPick;
	// host or solo: drop the running mission script, start mission script n (as LOAD_AND_LAUNCH_MISSION), once the menu is closed
	static void StartMission(int script);
	static int ChecklistRows(void);	// pause menu CO-OP page, 100% CHECKLIST: its rows (0: the game has none)
	// the row shown at pos (unfinished first): its name, done and total (the host's while a guest), where a one-off starts
	static const char *ChecklistRow(int pos, int *done, int *total, const char **where = nil);
	// host: CMissionCleanup::Process ran: what it did to the host's player and audio, for the guest too
	static void MissionCleanupDone(void);
	// a mission script creates a car: started from the pause menu's mission select far from there, the host is moved to that spot first
	// (the script assumes the player stands at its contact)
	static void MissionPlacesAt(const class CVector &pos);
	static void FrenzyKey(const char *key);	// host: the GXT key of the kill frenzy the script starts
	// host: a kill by the guest's hit counts for the guest's stats (true = not the host's)
	static bool CreditGuestKill(class CPed *victim, bool headshot);
	static bool ApplyingGuestHit(void);	// host: the damage being done right now is the guest's
	static void OnGameSaved(void);	// host: the game was saved; the guest saves its own profile
	static void BeforeGameSave(void);	// a save is about to be written: co-op's own radar blip stays out of it
	static void SkinOffForSave(bool off);	// the player's model name around a save (the outfit's, not a skin's); a guest's objects stay out of it
	// a linked guest writes no game save and loads no saved game, whoever asks (what: "a game save", who: the caller when known):
	// true = refused (logged, rate-limited, and said on screen). The guest's co-op profile is no game save
	// (save: a game save, also refused after a link while the world is still the host's copy)
	static bool GuestRefusesSave(const char *what, const char *who, bool save = false);
	static int BlipStandsFor(int slot);	// guest: the blip type (car, ped, object) a coordinate blip stands in for, 0 if none
	// ---- coop_standin.cpp: the stand-in player, the AI swap, the population pass, scripts' player checks
	static void Init(void);
	static void CopDeleted(class CCopPed *cop);	// CCopPed::~CCopPed: out of the stand-in's pursuit list too
	// CVehicle::~CVehicle: the stand-in is not in the seat list, so the engine does not take it out of a deleted car (its pointer went nil,
	// bInVehicle stayed: script checks crashed)
	static void VehicleDeleted(class CVehicle *v);
	// CGame::ShutDownForRestart, before the world is cleared: the stand-in (never in the world) goes with it
	static void BeforeRestart(void);
	static void MissionPassedWatch(void);	// each frame, the plugin: logs when CStats::MissionsPassed rose
	// host: something made at this spot would appear in the view of a player other than the one the engine makes it for, nearer than the
	// distance (metres) at which the engine lets things fade in; the car form takes the exe's distance for traffic
	static bool SpawnInOtherView(const class CVector &centre, float radius, float fadeInDist);
	static bool CarSpawnInOtherView(class CEntity *e);
	// host: inside the guest's camera view (removal: widened for the camera's network delay)
	static bool OnGuestScreen(class CEntity *e, bool removal = false);
	// host: run this garage for the guest (stand-in player, its money and controls); the customer stays while the garage works (it flipped
	// between the two players sitting in one car, and the unlock landed on the wrong pad: the guest stayed locked after a respray)
	static bool GarageBegin(int garage, float x, float y);
	static void GarageLockCheck(void);	// host, each frame: a guest garage lock with no garage working for the guest is cleared
	static void GarageEnd(void);
	static void AvatarTookCar(class CVehicle *v);	// host: the guest's avatar is now driving this car
	// host: a follower asks whom its leader fights; the guest's stand-in fights nobody itself, so: the ped the guest last hit or was hit by
	// (4 s), else nil
	static class CEntity *LeaderTarget(class CPed *leader);
	// host: a fire the guest's avatar starts burns as the guest's (the stand-in), not as the harmless avatar
	static class CEntity *FireSource(class CEntity *src);
	static bool InGuestPass(void);	// host: the population pass around the guest is running (traffic made now is the guest's)
	// host: start a second population/traffic/streaming pass as if the far-away guest were the player; forPolice: the car pass also runs
	// near the host while the guest is more wanted (its police cars answer to the guest's stars)
	static bool PassBegin(bool forPolice = false);
	static void PassEnd(void);
	static bool PassOtherArea(void);	// host: the pass around the guest runs in its area, not this game's (VC)
	static bool GuestOutdoorsOnly(void);	// host: the guest is on the main map while this game shows an interior (VC)
	// position the player functions return during that pass
	static bool PassPos(class CVector *out);
	// the ped creation distance multiplier of the player nearest pos (its car's speed)
	static float PedDistMultiplier(const class CVector &pos, float hostMult);
	static class CVector NearestPlayer(const class CVector &pos, const class CVector &hostPos);
	static bool IsSensor(class CEntity *e);	// host: the hidden stand-in player for the guest
	static void AiBegin(class CEntity *e);	// around each entity's ProcessControl: it sees the nearer player as "the player"
	static void AiEnd(void);
	static int HelisRequired(void);	// police helis wanted: the host's stars or the guest stand-in's, whichever needs more
	static void HeliShot(class CEntity *heli);	// a heli fires: logged when the target is the guest
	static bool GuestKeepsHelis(void);	// host: the guest's helis stay when the host goes into a tunnel
	static bool LawRequired(bool (CWanted::*need)(void));	// SWAT, FBI, army: either player's stars load their models
	// police cars this player's limit counts: the players apart, the ones nearer to it; together or solo the whole world's
	static int LawCarCount(class CWanted *w);
	// street cops this player's limit (m_MaxCops) counts, as LawCarCount: apart the ones nearer to it, else CPopulation::ms_nNumCop
	static int CopCount(class CWanted *w);
	static bool GuestLawRequired(bool (CWanted::*need)(void));	// the same, the guests only
	static bool LawApart(void);	// host: players over 60 m apart, each with its own police limit and clock (in a pass: its guest and the host)
	static int PlayerGroups(void);	// host: how many streets the players are on, those within 60 m on one
	static void LawCarMade(const char *what, class CVehicle *v);	// host: log a police car or road block made for the guest
	static class CVector HeliTarget(void);	// where a new police heli is sent: the stand-in when only it needs one, else the host
	static bool RedirectSensorDamage(class CPed *victim, class CEntity *by, int weapon, float damage, int piece, int dir);
	// host: a script changed the host player's wanted state (0 alter, 1 alter no drop, 2 swat required, 3 police ignore, 4 everyone
	// ignore), the guest's stand-in gets the same
	static void SensorWanted(int what, int value);
	// host: a script cleared the wanted level, the guest's stand-in too
	static void ClearGuestWanted(void);
	// host: a crime registered on w; the guest's stand-in's goes to the guest's police scanner (cut event 130) and not to the host's (true)
	static bool GuestCrimeReport(class CWanted *w, int type, const class CVector &pos);
	static void GuestWantedStored(int hostLevel);	// host: STORE_WANTED_LEVEL read the host's level: the guest's is kept beside it
	// host: ALTER_WANTED_LEVEL to the stored level is a restore: the guest gets its own kept level back, not the host's
	static int GuestWantedRestore(int value);
	// On-screen texts have an audience: 0 both players, 1 this game only, 2 the guest only. CMessages and CHud::SetHelpMessage tag each text
	// with TextFor() as it is added; the host shows no text tagged 2 and sends no text tagged 1 (SendText). Engine texts are this game's own
	// (default 1); a script's PRINT takes TextForScript's verdict (a side mission's owner, a story mission's both, a main-space script's last
	// player: the stunt car, the pickup taker, the side-mission key, a check passed as either player); a garage's and a payphone's the customer/caller.
	static uint8 textFor, textForTitle;
	static uint8 TextFor(int bigStyle = -1);	// bigStyle: the BIGMessages slot (1 = a mission title, everyone's)
	static void TextForScript(void *script);	// host: before each script command (nil: back to engine texts)
	static bool CheckMayAskGuest(void);	// host: the player check running now may be passed by the guest (not one asked of the host alone)
	static void ScriptPlayer(void *script, int who);	// a check this script passed as player who (0 host, 1 guest)
	// host: IS_WANTED_LEVEL_GREATER of player 0: the stars of the player the script's last check named (guest: its stand-in's), the higher
	// of the two when none did
	static int ScriptWantedLevel(void *script, int hostLevel);
	static void ScriptCar(void *script, int who);	// STORE_CAR_PLAYER_IS_IN_NO_SAVE gave the script player who's car (USJ, HJ)
	static void NoteGuestCollected(int32 pickupId);	// host: the guest took this pickup (HAS_PICKUP_BEEN_COLLECTED's id)
	static bool GuestCollected(int32 pickupId);
	// host: this script found its clothes pickup collected: the outfit change that follows is the taker's alone
	static void ClothesPickup(void *script, bool byGuest);
	// host: a mission's UNDRESS_CHAR "player" (plain clothes again) is the outfit that player last picked up
	static const char *PickedOutfit(void *script, const char *name, bool forGuest);
	// host: whose outfit this script's UNDRESS/DRESS_CHAR changes: 0 both (a mission), 1 the host's, 2 the guest's
	static int ClothesFor(void *script);
	static void ClothesDone(void *script);	// host: the change is over (DRESS_CHAR)
	static void HostOwnFade(void);	// host: this fade is the host's screen alone
	// host: a garage message while the guest is the customer: kept for the text packet, not drawn (true)
	static bool GarageMessage(const char *key, int16 n1, uint16 time, int16 n2);
	static bool HideTimer(void);	// host: the mission clock belongs to the guest's side mission (the taxi only: SideTimerPrivate)
	static bool SideTimerPrivate(void);	// host: the side mission running is one whose clock and counters only its owner sees (the taxi)
	// host: this script command is the host's own side job's or shop visit's (its holds are the host's alone)
	static bool HostSideCommand(void);
	// host: whether the host (guest false) or the guest is on a mission as its map shows it: a taxi job is its driver's alone, and the
	// other's contact icons stay (one flag in the script for both)
	static bool OnMissionFor(bool guest);
	static void ContactHintFrame(void);	// says why a contact starts nothing while the other player drives its own taxi job
	static bool GuestHelp(const wchar *msg, bool quick);	// host: true when the help text is the guest's own taxi job's: taken
	static void MissionTextLoaded(void);	// host: a script loaded its text table over the last one: the message queues not in go too
	static bool GuestTexts(void);	// host: the guest's own taxi job's message queues are in (SideBegin)
	static bool HostAloneCommand(void);	// host: this script command shows, sounds and holds on the host's side only
	static bool GuestTaxiCommand(void);	// host: this script command is the guest's own taxi job's
	static bool HostTaxiCommand(void);	// host: this script command belongs to the host's own taxi job
	static void ScriptBars(bool on);	// host: SWITCH_WIDESCREEN ran: whose letterbox it is
	static bool CleanupIsGuests(void);	// host: the mission cleanup running now ends the guest's side job: the host's camera is not touched
	static bool ScriptPlayerPlaying(bool hostPlaying);	// host: IS_PLAYER_PLAYING 0: in a side job both players, in a taxi job its driver
	static int SideOwner(void);	// -1 no side mission, 0 the host's, 1 the guest's
	static bool OnDamage(class CEntity *victim, class CEntity *attacker, int weapon, float damage, int piece);	// true = swallowed
	// host: a crime of the guest's stand-in or avatar while it is out of play (dead, busted): not reported
	static bool GuestCrimeBlocked(class CEntity *criminal);
	// host: the host player hit or its car touched an entity the guest owns: taken back (ownership)
	static bool HostTakesBack(class CEntity *victim, class CEntity *by, const char *how);
	// host: the stand-in's wanted level set or reset, with the caller (addr2line -f -e <binary>)
	static void WantedTrace(class CWanted *w, const char *what, int level, void *from);
	// host: a mission ped rides in the host's car or follows the host, and none the guest: the guest counts for no locate (Cipriani's
	// Chauffeur: the guest's car took the markers while Toni sat in the host's car elsewhere)
	static bool CompanionWithHostOnly(void);
	// script locate/area checks: who 0 = the host player, 1 = the guest (its stand-in), false if there is none
	static bool PlayerCandidate(int who, class CPlayerInfo *pi, class CVector *pos, bool *inVeh, bool *stopped);
	static class CPlayerPed *GuestStandIn(void);	// host: the hidden player ped that stands for the guest (nil when none)
	// linked, both sides: where the other player is (VC streams collision there: the host's world around a far host on the guest)
	static bool OtherPlayerAt(class CVector *pos);
	// SET_PLAYER_AS_LEADER: the guest's stand-in when the follower rides with the guest or the guest is the nearer player
	static class CPed *GroupLeader(class CPed *follower, class CPed *player);
	// host, every follower's objective update: its leader is the nearer player (host or the guest's stand-in)
	static void FollowNearerPlayer(class CPed *follower);
	// a ped's threat flag; host: the guest's avatar and stand-in are PLAYER1 (a civilian/PLAYER2 to the engine, so threat searches for the
	// player never saw the guest)
	static uint32 ThreatFlag(class CPed *p);
	static bool ScriptIslandHere(int level);	// the script's IS_COLLISION_IN_MEMORY: the host's island, or (linked) the guest's
	// that island's collision is loaded: linked, every island's is (MEDIUM island loading), not only the host's
	static bool LevelInMemory(int level);
	// a player's wanted level; host: the guest's avatar has its stand-in's (nil for other peds)
	static class CWanted *WantedOf(class CPed *p);
	// host: an attack aimed at the hidden stand-in goes to the guest's avatar (the stand-in was only aimed at)
	static class CPed *AttackTarget(class CPed *p);
	// host: an arrest of the guest's avatar is the stand-in's (the avatar is a puppet; UpdateSensor busts the guest from the stand-in)
	static class CPed *ArrestTarget(class CPed *p);
	// host: a mission ped's "the player" (kill, flee, go to, look at, face): the guest's stand-in when the guest is nearer
	static class CPed *NearerPlayer(class CEntity *from, class CPed *player);
	// host: the guest fires a ranged weapon (the script's IS_PLAYER_SHOOTING)
	static bool GuestShooting(void);
	// host: the guest's avatar, or the car it drives here, collided with e this frame (IS_PLAYER_TOUCHING_OBJECT)
	static bool GuestTouching(class CEntity *e);
	// host: an event whose criminal is the guest's avatar is reported on the guest's wanted level
	static bool GuestCrime(class CPed *criminal, int eventType, intptr crimeId, bool copsDontCare);
	// host: asked of the host player's ped, which sits in no car: the car the guest sits in (a script that passed "is the player in a car"
	// for the guest then stores that car), else nil
	static class CVehicle *GuestCarFor(class CPed *p);
	// VC scripts name the player by its ped ($3): the host player's ped asked about, the guest's stand-in as the second candidate (else
	// nil)
	static class CPed *GuestPedFor(class CPed *p);
	static class CPlayerPed *RealHostPed(void);	// the local player, seen through any player scope
	static void UnswapPlayer(void);	// host: the local player is the player again for a moment, until ReswapPlayer
	static void ReswapPlayer(void);
	// host: the running side-mission script (taxi, paramedic, firefighter, vigilante, off-road, Mayhem): it runs as its owner, the player
	// who started it
	static void *sideMission;
	// host: LOAD_AND_LAUNCH_MISSION_INTERNAL n: decides whose side mission it is
	static void SideMissionLaunched(void *script, int n);
	// host: CAN_PLAYER_START_MISSION linked: none while a mission runs or another trigger is starting one (two contacts within one fade
	// launched two missions), asked of the player the trigger's locate named
	static bool CanStartMission(void *script, bool hostCan);
	// host: CAN_PLAYER_START_MISSION linked, after the checks above: a trigger that launches a mission (not a save point or the phone) only with
	// both players within COOP_MISSION_NEAR m and in the same area; refused, both screens are told (MissionApartFrame)
	static bool MissionStartTogether(void *script, bool can);
	// host: LOAD_AND_LAUNCH_MISSION_INTERNAL linked: refused while a mission script runs (the mission space would be read over it)
	static bool MissionLaunchAllowed(void *script);
	// host: MAKE_PLAYER_SAFE_FOR_CUTSCENE in a main-space script: its scene is both players' (a guest's trigger fades for both)
	static void MissionStartCommitted(void *script);
	static void BlipCreated(int slot);	// host: a radar blip was set; made by a side job's command, it is that job's driver's own
	// host: a blip of the guest's side job (not drawn here; the host's own job's are not sent)
	static bool BlipHiddenHere(int slot);
	static bool SideDrawIsGuests(void);	// host: the command running now is the guest's side job's (its drawn markers are the guest's only)
	// host: the command running now is the host's side job's (its drawn markers are not sent)
	static bool SideDrawIsHosts(void);
	static bool BlipHostOnly(int slot);	// host: a blip of the host's side job (not sent to the guest)
	// host: a second taxi job running beside the first, the other player's (both take fares at once): its own taxi variables, clean-up
	// list, timer and side-mission state, swapped in around each of its commands
	static void *sideMission2;
	// host: the second job's context and the first's trade places (around its commands; at a hand-over the one left takes the real context)
	static void SwapSideContexts(void);
	// host: after a side-mission command: the first job ended with a second one running: the second takes the real context
	static void SideAfterCommand(void);
	// host, each frame: the other player in a taxi presses the side-mission key during a taxi job: its own job starts; the second job's
	// timer ticks
	static void Side2Frame(void);
	static void DropSide2(void);	// host: the second job ends now (its clean-up runs): link lost, a mission started from the menu
	// host: the guest's taxi job is the second one (its timer is read with the contexts swapped)
	static bool GuestSideInBank(void);
	// host: the guest's second taxi job holds its controls
	static bool GuestSideHold(void);
	static void SideBegin(bool asPartner);	// host: around each command of the side mission, as its owner (or the other player)
	static void SideEnd(void);
	static bool TaxiDestination(void *script, int lo, int hi, int *out);
	// the TAXI script's destination draw: the vanilla ones and COOP_TAXI_EXTRAS more a region (an extra one sets the drop-off area itself)
	static bool TaxiDestGet(int i, float *box, const char **name, const char **where);
	static void SideFarePicked(class CPed *ped);	// host: the taxi's fare search took this ped
	// host: the taxi took this ped as a fare in the last two minutes (dropped off, it stood beside the taxi and was nearly always the next
	// fare)
	static bool SideFareRecent(class CPed *ped);
	static void SideStoredCar(int *var);	// host: the side mission's STORE_CAR_PLAYER_IS_IN wrote this variable
	static bool SideOwned(void);	// host: a side-mission command runs: only its owner counts for locates
	static int8 RunScriptCommand(class CRunningScript *s);	// one script command linked or held: whose it is, and who it runs as
	// CollectParameters met an argument type it does not know: one line naming the script, ip, opcode, side and swap before its assert
	static void ScriptDecodeFault(class CRunningScript *s, unsigned ip, int argType);
	// host: WARP_PLAYER_FROM_CAR_TO_COORD with the host on foot: the guest in a car (its stand-in passed IS_PLAYER_IN_ANY_CAR) is the one
	// taken out
	static void ScriptWarpsFromCar(const class CVector &pos);
	// host: a script moves the host there: a guest shut in a garage (it delivered the car) comes along
	static void ScriptMovesHost(const class CVector &pos, const class CRunningScript *s = nullptr);
	static void ScriptMovesHostFor(const class CVector &pos, bool atDoor);	// the same for the guest whose variables are in
	// host: the running command is the guest's shop visit's (RunShopCommand): the menu keys are the guest's
	static bool GuestShopping(void);
	// host: the guest holds that IS_BUTTON_PRESSED key (a shop menu's: 10, 11, 15, 16; in a vehicle 5, 7, 17)
	static bool GuestButton(int button);
	// host: the running command is the guest's turn in an odd job (a pizza throw): IS_BUTTON_PRESSED 0 n reads the guest's keys
	static bool guestButtons;
	// host: the running command belongs to a main-space script whose last player check the guest alone passed: its player is the guest
	// (moves, holds, camera, fade)
	static bool GuestScript(void);
	// host: script s asked for its pickup or place; passed by the host (not the guest) at a save point, the sequence is the host's alone
	static void SavePointCheck(void *script, bool byHost);
	static bool HostSaving(void);	// host: the running command belongs to the save point the host is in
	// host, linked, a command of the unique stunt jump script (USJ): 1 the host jumps, 2 the guest, 3 both ride the jump car, 0 not that
	// script
	static int StuntJumper(void);
	static void StuntSceneBegins(void);
	static bool GuestOwnsCamera(void);	// host: a command of the guest's side mission is running: its camera commands are the guest's only
	static int MissionKey(void *script, bool hostPressed);	// host: IS_BUTTON_PRESSED 0 19/14 (the side-mission key) with the guest's key
	// host: the guest has not moved 3 m since a mission ended or it was teleported: main-script locates (contact markers) leave it out
	static bool GuestMarkerHeld(void);
	// guest: its flamethrower reaches a mirrored host ped; the host ignites it (true = handled)
	static bool GuestFlame(class CPed *ped, class CEntity *shooter, bool inReach);
	static bool PointOnGuestScreen(const class CVector &pos, float radius);	// host: inside the guest's camera view
	static void TextToGuest(const char *key, uint16 time);	// host: a garage-style text line shown on the guest only (TextEntry kind 3)
	// ---- the game contract's CCoop members (coop_contract.h): defined by each game's own code
	// the RC car (coop_mirror_game.cpp). host: the script gave the host an RC car: the guest gets one of its own
	static void RcGive(class CAutomobile *hostRc);
	static void RcTake(bool blowUp);	// host: the script took the RC car from the host: the guest's goes too
	// guest: the host's script put its camera on the host's RC car: the camera goes to the guest's own RC instead (true: handled)
	static bool GuestRcCamera(class CVehicle *target, int16 mode, int16 sw);
	// host: the RC car made for the guest (it is granted to it whatever the rules say)
	static bool IsGuestRc(class CVehicle *v);
	// host: a hit on its copy of the guest's RC car goes to the guest, which owns its health (VC)
	static void GuestRcHit(class CVehicle *v, class CEntity *by, float damage);
	// v is the host player's RC car and the guest's is wrecked (IS_CAR_DEAD: a mission fails on either)
	static bool GuestRcDead(class CVehicle *v);
	static void RcFrame(void);	// both sides, each frame
	// the side jobs (coop_sidejob_game.cpp)
	static bool SideTryPartner(int cmd);	// host: the owner failed this fare/patient locate of a shared job, the partner may try it
	static void SideSwitchOwner(void);	// host: the partner passed it: the job and the script's stored car are the partner's now
	static void TaxiDropArea(float *box);	// the taxi job's current drop-off area: x1 y1 z1 x2 y2 z2
	// host: the taxi's fare search: around whom (owner, or every other time the partner); true: only within 90 m
	static bool SideFareCentre(class CVector *pos);
	// host: the running script is the interior doors' (SHIT): the guest walks through doors on its own game, never through the host's
	// script
	static bool DoorScript(void);
	// coop_game.cpp
	// host: UPDATE_BOAT_FOAM_ANIMATION on o: the guest draws the foam round its copy too (event 162; III)
	static void BoatFoam(class CObject *o);
	// VC, host: a vehicle nobody plays fired its gun (0 a script's Hunter gun, 1 an AI boat's pair, 2 a police heli's round at `to`):
	// EV_GAME 4, drawn on the guest's copy
	static void VehGunFired(class CVehicle *v, int kind, const class CVector *to);
	// VC: the local player's blow landed (the exe's one-off blow sound at a position): EV_GAME 6, played on the other game's copy
	static void MeleeBlow(const class CVector &at, float radius);
	// VC: a pickup's collect sound (the hidden package's and the rest): EV_GAME 7, played on the other game's copy
	static void PickupSound(int sound, int param);
	static void BlowSound(int sound, float volume);	// III: a blow of the local player landed (EVG_MELEEBLOW)
	static const char *missionKeys[];	// their GXT names (REGISTER_MISSION_PASSED keys: LM1 = Luigi's Girls ...)
	static int numMissionKeys;
};
// CRunningScript::DoDeatharrestCheck (the plugin's stub at the exe's first IsRestartingAfterDeath call, the script in ebx): the guest
// wasted or busted fails the mission too (coop_script_car.cpp)
bool __cdecl GuestFailsMission(class CRunningScript *s);
// a model the game has no collision for is given an empty one: each game's hook of CObject's constructor asks (coop_guestspawn.cpp)
void GiveCollision(int model);
