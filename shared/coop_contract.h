// The game contract: every function a game's own code (shared/<game>/coop_game.cpp, its *_game.inc files and the plugin directory) defines for
// the shared files (most are empty in the game that lacks the feature), and the plugin's. Included by coop_internal.h only.
#pragma once

// the other player's vehicle that is no boat fired its fixed gun n times: drawn and heard on this game's copy (VC: Hunter, Sea Sparrow)
void GameReplayVehGun(class CVehicle *v, int n);
// guest: the host's vehicle fired n rocket pairs: they fly from the copy (their blasts are the host's events)
void GameReplayVehRockets(class CVehicle *v, int n);

// ---- game hooks: the shared code calls these, each game's coop_game.cpp has them (most are empty in the game that lacks the feature)
void GameRocketAt(CVector pos);	// host: the guest's rocket, as the stand-in (GuestRocketAt)
// host: a projectile of the guest's is in the air or lies here, each state packet (VC: tear gas smokes and chokes)
void GameProjGhost(int type, const class CVector &pos);
// a vehicle that is no car: its tyres' states to (apply: from) a damage record's wheels (VC: a bike's two)
void GameBikeWheels(class CVehicle *v, uint8 *wheels, bool apply);
void GameBurstTyre(class CVehicle *v, int wheel);	// burst this tyre (0..3 as the damage record counts them) as the engine does
// event 63's flags past III's, for the car the guest drives (VC: 6 the tyres cannot burst, 7 frozen, 8 heavy, 9 anchored, 10 forward speed
// x100)
void GameCarFlag(class CVehicle *v, int flag, int value);
uint32 GamePickupExtra(const class CPickup &p);	// host: WorldPick.extra of this pickup (0: nothing of the game's own)
void GamePickupApply(class CPickup &p, uint32 extra);	// guest: the host's extra for its copy of that pickup, at every list
// the other player collected this pickup: true if it is one that stays and was emptied here (false: it goes, as pickups do)
bool GamePickupEmptied(class CPickup &p);
void GameMarkPhotographed(CPed *ped);	// host: the guest photographed this ped
void GameSideReset(void);	// a side mission started: the paramedic's carriers and the guest's ambulance forgotten (coop_sidejob_game.inc)
// a bullet smashes this object at once (VC: a smash-completely effect; III: never, its bullets only push)
bool GameBulletSmashes(class CObject *o);
// host: the guest's bullet hit this mission object, fired from about there: what a bullet of this game does to it
void GameBulletOnObject(class CObject *o, const CVector &from);
bool CoopCheatEvent(const EvGame &g);	// EV_GAME 2 in both games: the other player's typed cheat, run here (true: it was one)
// the on/off cheats of this game as bits (III: fast time, wheels only, flying cars, grip, nasty limbs), coop_game.cpp
uint32 GameCheatSwitches(void);
void GameSetCheatSwitches(uint32 bits);	// set them to the other player's (EV_GAME 150)
// EV_GAME 150: this game's on/off cheats, for the other to copy (after a cheat; the host's at each link)
void SendCheatSwitches(const char *why);
void GameEvent(const EvGame &g);	// the other side's EV_GAME (the game's own reliable event)
void GameFrameStart(void);	// CCoop::Process, first
void GameAfterPlacing(void);	// CCoop::PostWorld, after the avatar is placed
void GameIntroEnded(void);	// GuestEnter: the local intro was cut short (what its script would have done at its end)
void GameResetGuestLink(void);	// GuestEnter, after guest.link: the game's own guest per-link state that guest.link.game cannot hold
// host, linked: a script moved the host player there (VC: onto an interior's floor, the area)
void GameScriptMovesHost(const CVector &pos);
bool GameAvatarRide(void);	// UpdateProxy: the avatar rides with its player in something only this game has (III: a train); true: placed
void GameSitAnim(CPed *ped, CVehicle *car, bool driver);	// a seated avatar's sit anim
// host: the guest took v's wheel by a warp: what the engine's PedSetInCarCB does to the passengers (VC: they get out)
void GameDriverTaken(CVehicle *v);
// a jack by the guest's avatar: the game's own passengers-leave rule (VC's MakeNonDraggedPedsLeaveVehicle)
void GameJackPassengers(CVehicle *v, CPed *dragged);
bool GameRideAnimOn(CPed *ped);	// a sit anim of this game's own vehicles is on (VC: a bike's)
bool GameSeatAims(CPed *p);	// the local player aims from its seat (VC: riding pillion): sent as COOP_ACT_AIM like aiming on foot
// AvatarDriveBy: the avatar drives something that is no car or boat and its player shoots from it now (VC: a bike)
bool GameAvatarRiderDriveBy(void);
bool GameAvatarSeatAim(void);	// AvatarDriveBy: the avatar aims from a seat only this game has (VC: pillion); true: handled
bool GamePillionCam(void);	// GunnerCam: the local player rides pillion (VC): the mouse turns the camera, the gun follows it
void GameSetBikeLean(CVehicle *v, float angle);	// a bike's m_fLeanLRAngle from the wire
CVehicle *GameNewVehicle(int model);	// a mirror vehicle of a kind only this game has (VC: a bike), nil: not one
bool GameSkipContact(CEntity *a, CEntity *b);	// CCoop::SkipContact: a pair this game never lets collide (VC: the two RC toys)
bool GameCutHeroLeads(void);	// the game's own hero (Tommy) is always a cutscene's player (the host's): only the hero has the voice lines
void GameAddTrace(CVector src, CVector dst);	// a bullet trace
void GameGarageBox(const class CGarage &g, float *box);	// a garage's bounds: x1 x2 y1 y2 z1 z2 (unordered)
// a garage's shape for MiscGarage (what GameAddGarage rebuilds it from)
void GameGarageWire(const class CGarage &g, float *box, uint8 *pad);
void GameAddGarage(const float *box, int pad, int type, int target);	// the guest builds a garage of the host's (box as GameGarageBox)
bool GameSaveSlot(int slot);	// PcSaveHelper.SaveSlot, true: saved

// ---- the plugin (core/src and the game's directory)
extern const char *CoopClipboard(void);	// the plugin's core/src/coreui.cpp
// game contract: the mods this game runs (source builds: none; the plugins: the other modules and mod settings in the game folder)
int GameMods(CoopMod *out, int max);
void WarpPlayerOutOfCar(CPlayerPed *ped);	// the plugin's script code: takes a player out of its car at once
