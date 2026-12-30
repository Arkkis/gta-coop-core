// Shared by the coop_*.cpp files: the includes every co-op file needs and the functions and variables one file defines for another, one
// block per defining file. The state structs are in coop_state.h, the game contract in coop_contract.h. Everything else in a coop_*.cpp is
// static to it. CCoop's own methods are declared in coop.h.
#pragma once

#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <sys/stat.h>
#include <time.h>
#include <stddef.h>
#include "coop_transport.h"	// the socket, its thread, the peer, packing and the wall clock (no engine; includes coop_os.h)
#include "coop_rules.h"	// decisions on plain values (no engine; tools/nettest tests them)
#include "coop.h"
// the engine's time step: move speeds are metres per 20 ms step, so x COOP_STEPS_PER_S is metres a second and an age in ms / COOP_STEP_MS is steps
#define COOP_STEP_MS 20.0f
#define COOP_CAR_DOOR_MASK 0xF	// every door of COOP_CAR_DOORS
// gunLR/gunUD (CoopPacket, NpcVeh) carry one of four things by what the vehicle is: in thousandths a gun car's turret or cannon angles, a
// bike's lean (gunLR), a plain car's bonnet and boot open ratios (gunLR bonnet, gunUD boot); in centimetres where a police heli's
// searchlight points, from the heli (gunLR x, gunUD y)
#define COOP_TURRET_LR(v) ((v).gunLR/COOP_GUN_SCALE)
#define COOP_TURRET_UD(v) ((v).gunUD/COOP_GUN_SCALE)
#define COOP_BIKE_LEAN(v) ((v).gunLR/COOP_GUN_SCALE)
#define COOP_BONNET_OPEN(v) ((v).gunLR/COOP_GUN_SCALE)
#define COOP_BOOT_OPEN(v) ((v).gunUD/COOP_GUN_SCALE)
#define COOP_SET_TURRET_LR(v, a) ((v).gunLR = (a)*COOP_GUN_SCALE)
#define COOP_SET_TURRET_UD(v, a) ((v).gunUD = (a)*COOP_GUN_SCALE)
#define COOP_SET_BIKE_LEAN(v, a) ((v).gunLR = (a)*COOP_GUN_SCALE)
#define COOP_HELI_LIGHT_SCALE 100.0f
#define COOP_HELI_LIGHT_MAX 32767.0f
// a police heli's cannonOn: a bit for each rope that hangs from it, and above them how bright its searchlight is
#define COOP_HELI_ROPES 0xF
#define COOP_HELI_BRIGHT_SHIFT 4
#define COOP_HELI_BRIGHT_MAX 15
#define COOP_DOOR_RATIO_WIRE(r) ((int)((r)*COOP_GUN_SCALE))
#define COOP_STEPS_PER_S 50.0f
#define COOP_CARBLOW_MAX 1.0e6f	// the hardest blow on a car taken from the guest (a bat on the heaviest is far below)
#define COOP_RUNOVER_MIN_MS 3.0f	// metres a second: below it a car only pushes a ped or is blocked by it, on both sides
#define COOP_AHEAD_COS 0.866f	// cos 30 degrees: a ped is "ahead" of my car inside a cone of 30 degrees either side of its heading
#include "coopupnp.h"
#include "coop_natlink.h"	// the invite code: STUN, the signal server, punching and the LAN search (no engine)
#include "Radar.h"
#include "Sprite2d.h"
#include "SpecialFX.h"
#include "Coronas.h"
#include "PointLights.h"
#include "CutsceneMgr.h"
#include "Garages.h"
#include "CarCtrl.h"
#include "EventList.h"
#include "TxdStore.h"
#include "Shadows.h"
#include "Timecycle.h"
#include "Fire.h"
#include "MusicManager.h"
#include "Pickups.h"
#include "ParticleObject.h"
#include "Particle.h"
#include "AudioScriptObject.h"
#include "Script.h"
#include "Building.h"
#include "Zones.h"
#include "Collision.h"
#include "Explosion.h"
#include "ProjectileInfo.h"
#include "Phones.h"
#include "Plane.h"
#include "ShotInfo.h"
#include "Projectile.h"
#include "Pad.h"
#include "General.h"
#include "Timer.h"
#include "World.h"
#include "Messages.h"
#include "Hud.h"
#include "Font.h"
#include "Population.h"
#include "IniFile.h"
#include "GameLogic.h"
#include "CopPed.h"
#include "User.h"
#include "Text.h"
#include "Glass.h"
#include "VisibilityPlugins.h"
#include "CivilianPed.h"
#include "PlayerPed.h"
#include "ModelIndices.h"
#include "Streaming.h"
#include "Stats.h"
#include "Darkel.h"
#include "FileMgr.h"
#include "Game.h"
#include "main.h"
#include "Frontend.h"
#include "Renderer.h"
#include "Camera.h"
#include "Clock.h"
#include "Weather.h"
#include "DMAudio.h"
#include "Pools.h"
#include "Directory.h"
#include "Wanted.h"
#include "AnimBlendAssociation.h"
#include "RpAnimBlend.h"
#include "AnimManager.h"
#include "AnimationId.h"
#include "PlayerInfo.h"
#include "WeaponInfo.h"
#include "skeleton.h"
#include "Automobile.h"
#include "Boat.h"
#include "WaterLevel.h"
#include "Heli.h"
#include "ModelInfo.h"
#include "Vehicle.h"

#include "coop_game.h"	// what only this game has (III or VC)
#include "coop_packets.h"	// every packet layout, magic, rate and size: plain structs, hashed into the version (no engine)
#include "coop_plugins.h"	// the extras' registry (no engine; tools/nettest tests it): what co-op calls of it and gives it
#include "coop_state.h"	// the mirror types and the host, guest and link structs
#include "coop_contract.h"	// what each game's own code provides for the shared files

// ---- inline helpers
// a log or send throttle on the NowMs clock: true the first time (last 0), then at most every ms (CoopEveryAt, coop_rules.h)
inline bool CoopEvery(uint32 &last, int32 ms) { return CoopEveryAt(NowMs(), last, ms); }
// floats off the wire: a NaN or a far-off value set as a position became GetSector(INT_MIN) in the world's sector lists (a crash)
inline bool
CoopFinite(const float *f, int n, float limit = 1.0e5f)
{
	for(int i = 0; i < n; i++) if(!(f[i] > -limit && f[i] < limit)) return false;
	return true;
}
// inside the sector grid with room for a car's bounds: a finite pose off the map indexed past the sector array in CPhysical::Add
inline bool
CoopOnMap(float x, float y)
{
	return x > WORLD_MIN_X + 20.0f && x < WORLD_MAX_X - 20.0f && y > WORLD_MIN_Y + 20.0f && y < WORLD_MAX_Y - 20.0f;
}
// a position from the other game pulled inside CoopOnMap's box: clamped, not refused (a player flying past the edge is real, and a dropped
// packet for each frame there would read as a lost link)
inline void
CoopToMap(float *pos)
{
	pos[0] = Clamp(pos[0], WORLD_MIN_X + 21.0f, WORLD_MAX_X - 21.0f);
	pos[1] = Clamp(pos[1], WORLD_MIN_Y + 21.0f, WORLD_MAX_Y - 21.0f);
}
// a global variable of the main script (its index as the script names it: $1276), read and written in place
inline int32 &CoopScriptVar(int index) { return *CTheScripts::GetPointerToScriptVariable(index*4); }
// a handle from the other side: the exe's GetAt does not bound the slot
inline CPed *
SafePedAt(int32 h)
{
	return CoopHandleOk(h, CPools::GetPedPool()->GetSize()) ? CPools::GetPed(h) : nil;
}
inline CVehicle *
SafeVehAt(int32 h)
{
	return CoopHandleOk(h, CPools::GetVehiclePool()->GetSize()) ? CPools::GetVehicle(h) : nil;
}
inline CObject *
SafeObjAt(int32 h)
{
	return CoopHandleOk(h, CPools::GetObjectPool()->GetSize()) ? CPools::GetObject(h) : nil;
}
// a pointer kept across frames still names a live entity: in its pool (a pointer from before a restart lies outside the new pool: the
// original exe's pools move at New Game) and its slot in use; with the handle kept beside it, still the same entity (a freed slot made
// again holds another entity at the same address, with another handle). The engine can destroy a mirrored ped or car behind our back
// (e.g. a replayed explosion flags a car's passengers for removal).
template<class T, class U> inline bool
CoopPoolAlive(CPool<T, U> *pool, T *e)
{
	int i = pool->GetJustIndex_NoFreeAssert(e);
	return CoopIndexOk(i, pool->GetSize()) && pool->GetSlot(i) == e;
}
template<class T, class U> inline bool
CoopPoolAlive(CPool<T, U> *pool, T *e, int32 ref)
{
	return CoopPoolAlive(pool, e) && pool->GetIndex(e) == ref;
}
// a car mission that goes after the player, up to the close-range handbrake block
inline bool IsChaseMission(int mission) { return mission >= MISSION_RAMPLAYER_FARAWAY && mission <= MISSION_BLOCKPLAYER_HANDBRAKESTOP; }
// a driving style from the other side, kept inside the engine's five (stop for cars ... stop for cars ignoring lights, 0-4: III's last one
// is unproven, and a style past the ones it knows only misses its checks): past them, stop for cars
inline eCarDrivingStyle CoopDrivingStyle(uint8 s) { return s <= 4 ? (eCarDrivingStyle)s : DRIVINGSTYLE_STOP_FOR_CARS; }
inline bool PedAlive(CPed *p) { return CoopPoolAlive(CPools::GetPedPool(), p); }
inline bool PedAlive(CPed *p, int32 ref) { return CoopPoolAlive(CPools::GetPedPool(), p, ref); }
inline bool VehAlive(CVehicle *v) { return CoopPoolAlive(CPools::GetVehiclePool(), v); }
inline bool VehAlive(CVehicle *v, int32 ref) { return CoopPoolAlive(CPools::GetVehiclePool(), v, ref); }
inline bool ObjAlive(CObject *o) { return CoopPoolAlive(CPools::GetObjectPool(), o); }
inline bool ObjAlive(CObject *o, int32 ref) { return CoopPoolAlive(CPools::GetObjectPool(), o, ref); }
// every ped (vehicle) in use, slot order; the pool's size is read each round, as the hand-written walks did. No early exit: a loop that stops,
// walks backwards or uses the slot number stays a for
template<class F> inline void
ForEachPed(F fn)
{
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	for(int i = 0; i < pp->GetSize(); i++)
		if(CPed *p = pp->GetSlot(i)) fn(p);
}
template<class F> inline void
ForEachVehicle(F fn)
{
	CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
	for(int i = 0; i < vp->GetSize(); i++)
		if(CVehicle *v = vp->GetSlot(i)) fn(v);
}
// a script running a mission's code (ip in the mission space): another mod's script (CLEO's) runs from its own buffer, far outside
static inline bool
CoopMissionIp(uint32 ip)
{
	return ip >= SIZE_MAIN_SCRIPT && ip < SIZE_MAIN_SCRIPT + SIZE_MISSION_SCRIPT;
}

// ---- coop.cpp: the link state machine, CCoop::Process, the menu, the other player's state
#define COOP_TYPED_KEYS 128	// the key codes scanned for typed text: the address box (ASCII)
extern uint32 processStartMs;
void ResetLink(void);
extern bool coopAudit;	// COOP_AUDIT, read once at start (a getenv per use scans the whole environment every frame)
extern int coopState;
// after a load or a dropped link: host again / join the remembered address again by itself
extern bool autoRehost, autoRejoin;
// the guest's world still holds the host's progress (story, stats, money, restart points) after a link: no solo save until a load or new game
extern bool guestWorldIsHosts;
// this game's start (ms), sent by a host
extern uint32 hostSession;
extern CoopPacket remote;
// wall time the newest state packet's positions were true (its pingMs aged like NpcHeader.sentMs): the avatar extrapolates from there
extern uint32 remoteAtMs;
extern bool haveRemote;
extern bool peerBye;	// the other side's bye came: the link drops this frame
void SendBye(void);	// both, linked: the other side drops the link at once (a disconnect, a quit, a load)
extern CCivilianPed *proxy;
extern int32 proxyRef;
extern float rttMs;
extern bool avatarUndressed;
extern int proxyWeapon;
extern bool isHost;
// this side's name and the other side's, for log lines
inline const char *MyName(void) { return isHost ? "host" : "guest"; }
inline const char *OtherName(void) { return isHost ? "guest" : "host"; }
extern int frames;
extern int enteredFrame;
extern bool remoteReady;
extern int otherClaim;
extern bool otherClaimDriver;
extern uint32 otherClaimTime;
extern int menuPending, menuMode;	// menuPending: coop_multi.cpp (one for all the guests)
extern bool hostWait;	// coop.cpp: the in-story host waits for the friend (the world paused)
extern bool holdReleased, menuTried;
extern CRunningScript *heldScript;
extern CRunningScript *guestStoryAsleep;
extern int friendBlip;
bool CopCarModel(int model);	// coop_ownership.cpp
bool IsProxyEntity(CEntity *e);
bool BothInWorld(void);	// coop.cpp: linked, and the other player is in this world too
void Say(const char *text);
extern int cutOnlyFor;	// CutEvent: for this guest alone (its context + 1), 0 as the script says
CVector GuestSpot(const CVector &at);	// host: the guest's own spot beside where a script puts the host
CVector BesideHost(void);	// a spot beside the host, clear of its model (the guest's arrival and respawn)
CVector TeleportBesideHost(CPed *p);	// the ped is set down beside the host (the ground around it loaded first); returns the spot

// ---- coop_net.cpp: the version, Send/Receive, the event channel
int32 AgeOf(PacketAge &a, uint32 now, uint32 sentMs);
extern float remoteSpeed;
#define COOP_STALL_MS 400
// coop_net.cpp: the peer is silent, or spoke again less than timeout ago: nothing it lists expires
bool ListsStalled(uint32 now, int timeout);
uint32 MyVersion(void);
void RestoreKeyAfterInvite(void);	// the host's own session key back once a link by invite code ended
// the wire (docs/WIRE.md): every packet's head as this side sends it; the features both sides have and the protocol both speak (0 until
// a state packet of the other side agreed on them)
void WireHead(CoopWireHead &head, uint32 magic);
uint32 WireCommon(void);
uint16 WireProtocol(void);
// the extras' wire rows (CoopRegisterBlock, CoopRegisterEvents, CoopRegisterFeature): coop_plugins.h, included above
void QueueEvent(CoopEvent &e);	// into the event channel (seq and atMs are set here); applied once on the other side (ApplyEvent)
// the other side's clock to this one's state time: its atMs + this = the local time its state of that moment is drawn as (remoteAtMs -
// pingMs)
extern int32 peerClockOffset;
void SendDue(uint32 now);
void PaceFrame(uint32 now);	// each frame while linked: the link's counts and the send budget (coop_net.cpp)
float PaceScale(void);	// the send budget's share of the full rate: 1 on a clear link, down to 0.25 on a congested one
int LinkSummary(char *out, int cap);	// the link's counts and the budget for the COOP_NETSTATS line
void Receive(void);
const char *NetTypeName(uint32 magic);	// NetStats: a packet magic as its name in the net out line

extern CVector lastShotAt;
extern bool haveShot;
extern uint8 localBoatShots;	// pairs of rounds this game's player fired from the Predator it drives (CoopPacket.boatShots)
// each frame: the other player's Predator rounds, drawn on this game's copy of its boat (traces and sound; the hits travel as hit events)
void ReplayBoatShots(void);
extern uint8 localVehRockets;	// rocket pairs this game's player fired from the vehicle it flies (CoopPacket.vehRockets)
// the player line block (COOP_BLOCK_PLAYER_LINE): the line this game's player last said and its count out, the other player's in
int FillPlayerLineBlock(uint8 *out, int cap);
void ApplyPlayerLineBlock(const uint8 *data, int len);
void ReplayAvatarLine(void);
// each frame: stale door flags on the local player's car cleared (it could not be left again)
void SweepPlayerCarDoors(void);
extern int32 watchVehRef;
void ApplyPlayerHit(const EvPlayerHit &h, uint32 seq);	// receiver: a hit on my avatar there, taken on this game's own player
int HandleOfVehicle(CVehicle *v);
int LocalClaim(void);
void HostGuestVehicle(void);
void EvictGuestFromVehicle(void);	// host: the guest is asked out of the vehicle it sits in (evictSeq tells its game) and kept from sitting down in it again
// coop_avatar.cpp, host: a mission ped standing on a vehicle that drops through it is named with what its contact was
void DeckWatch(void);
// the wire's three floats as a vector, and a vector as the wire's three floats
inline CVector WireVec(const float *a) { return CVector(a[0], a[1], a[2]); }
inline void
PackVec(float *a, const CVector &v)
{
	a[0] = v.x;
	a[1] = v.y;
	a[2] = v.z;
}
void RemoveProxy(void);
void UpdateProxy(void);
void UpdateSteal(void);

// ---- coop_bugreport.cpp: REPORT BUG, this game's log and the other game's to the crash server
void BugReportFrame(class CPad *pad);	// every frame: a test's note, what became of the report (and its window)
void BugReportTestNote(const char *note);	// test: report a bug with this note, no window
void ApplyBugReportEvent(const CoopEvent &e);	// EV_BUG_REPORT: the other game reported a bug, this one sends its log too

// ---- coop_content.cpp: the data files and the mods, compared between the two games
void SendContent(void);	// once a link, both players in the world: hashes of the data files, the other side names what differs (EV_CONTENT)
void ApplyContent(const EvGame &g);	// an EV_CONTENT part from the other side: one round's differences warn on the last part
void ApplyMods(const EvGame &g);	// an EV_MODS part from the other side: the mod lists compared on the last part

// ---- coop_avatar_model.cpp: the avatar's model and the player's outfit
bool ClaimAvatarModel(void);
// the model the other player's avatar wears: MI_PLAYER when both play the same skin, else MI_COOPAVATAR loaded with the other's
int AvatarModel(void);
int CutsceneFollowerModel(bool byGuest);	// the cutscene follower's model: the player who does not lead (-1: not loaded)
bool IsAvatarModel(int mi);
int WireModelOf(CPed *p);	// the model a ped goes out as: a ped wearing the avatar's slot that is not the avatar, a stock ped
void TrackPlayerModel(void);	// the outfit follows the player model whatever loaded it (a mod swapping it, not a script)
const char *LocalOutfit(void);	// the outfit the script or a mod put the player's own model in
// what CoopPacket.outfit and skin say: LocalOutfit and LocalSkin, or the other ped model a mod put the player in
const char *SentOutfit(void);
const char *SentSkin(void);
void DressAvatar(void);	// both: the avatar's model requested when it has none, put back after an undress, re-dressed when the outfit or skin changed
bool HaveSpecial(const char *name);	// a special model of that name is in the streaming's directory
struct CStreamingInfo *StreetPedModel(const char *name);	// a street ped's streaming entry by its model's name, nil: not one to wear

// ---- coop_cutfollow.cpp: the other player walking behind a cutscene's player
void CutsceneFollowerFrame(void);	// both, after the world step
void CutsceneFollowerDrop(void);	// a link reset: the follower out of sight
bool CutsceneInFrame(const CutPlan &p, int k, const CVector &at, float &x, float &y);	// a point on the plan's frame at sample k (-1 to 1)

// ---- coop_tag.cpp: the other player's health, armour and weapon over their head
void TagReadSettings(void);	// [coop] tag= and name=, once
void DrawPlayerTag(void);	// CCoop::DrawHud, linked
int FillVitalsBlock(uint8 *out, int cap);	// COOP_BLOCK_VITALS: this game's player's out, the other player's in
void ApplyVitalsBlock(const uint8 *data, int len);
int FillNameBlock(uint8 *out, int cap);	// COOP_BLOCK_NAME: this player's name out, the other player's in
void ApplyNameBlock(const uint8 *data, int len);
int FillReviveBlock(uint8 *out, int cap);	// coop_revive.cpp: COOP_BLOCK_REVIVE
void ApplyReviveBlock(const uint8 *data, int len);
// ---- coop_peers.cpp: the other guests of a game for more than two (coop_multi.h)
struct PlayerLook {
	CPed *ped;
	char name[COOP_NAME_CHARS + 1], outfit[8], skin[16];
	BlockVitals vitals;
	uint8 weapon, revive, downLeft, stars;
	int num;
};
void OwnRemoteLook(PlayerLook &p);	// coop_tag.cpp: the player this link is with
int FillPeersBlock(uint8 *out, int cap);	// COOP_BLOCK_PEERS
void ApplyPeersBlock(const uint8 *data, int len);
int PeerModel(int32 id, int model);	// guest: the model that ped of the host's list wears here
void PeersFrame(void);	// guest: their arrows on the radar
// a player's tag, and when it was last in sight
struct TagShown {
	PlayerLook look;
	uint32 *seenAt;
};
#define COOP_TAGS_MAX (1 + MULTI_MAX)
int PeerTags(TagShown *out, int cap);
#define COOP_TAG_STARS 6	// the games' highest wanted level
bool PeerHere(int num, char *name, size_t n);	// guest: that other guest is in the game; its name, empty when it chose none
const char *PeerSkin(CEntity *e);	// its player's skin, nil when it is no other guest
uint32 PlayerColour(int num);	// raw RGBA, the player's own colour on the radar and in its tag
int PlayerBlip(int num, int kind, int handle);	// that player's blip on this (kind 0: none), its unique index
void PlayerBlipsClear(void);
bool PlayerBlipOf(uint32 colour, CEntity *&e, bool &told);	// the player drawn in this radar colour
bool ClaimPedModel(CBaseModelInfo *&mine, int &id, int usual, bool taken);	// coop_avatar_model.cpp: a free ped model slot, once
void DressPedModel(int id, const char *want);	// that slot wears this special model

// ---- coop_chat.cpp: the text chat
#define COOP_KEY_CHAT 4	// its key in CCoop::keys (0: no chat here)
#define COOP_LAST_FKEY 12	// a key up to this is an F key, one above it a character's code
void ChatFrame(void);	// CoopMultiProcess, first, once a frame
void ChatNotices(void);	// before it, for each guest's variables: joined, left
void DrawChat(void);	// CCoop::DrawHud
void ChatCheatTyped(void);	// CCoop::CheatTyped: a cheat ran
void ApplyChatEvent(const CoopEvent &e);
// coop_guestcar.cpp: a vehicle a mod made in the guest's game
void GuestCarReport(void);
bool GuestCarAwaited(int model, const CVector &pos);
void HostGuestCarFrame(void);
void ApplyGuestCarEvent(const CoopEvent &e);
// coop_guestspawn.cpp: the objects and peds a mod made in the guest's game
void GuestSpawnReport(void);
void HostGuestSpawnFrame(void);
void DropGuestSpawns(void);
void ForgetGuestSpawns(void);
void GuestSpawnsOffForSave(bool off);
void ApplyGuestSpawnEvent(const CoopEvent &e);
bool GuestSpawnedObjListed(int32 id, int model, const CVector &pos);
bool GuestSpawnedPedListed(int32 id, int model, const CVector &pos);
bool IsGuestSpawnedObj(CObject *o);
CPed *NewPedOfModel(int model, int type);	// coop_mirror.cpp
void OwnSpawnedPed(MirrorPed *m);	// coop_ownership.cpp
void GiveBackSpawnedPed(MirrorPed *m);
// coop.cpp, for the tag and the chat
void HudFontPlain(void);
bool HudWorldShown(void);

// ---- coop_skins.cpp: the player's skin (players/<name>/), picked in the CO-OP menu and kept in coopplayer.txt
bool IsSkinModel(const char *name);	// a skin's model (a skin, or a skin in an outfit), or the picked game ped's: no outfit
const char *MyPed(void);	// the game's own ped model the player picked, nil: none
bool IsGamePed(const char *name);	// one of the peds to pick (gamePeds)
const char *SkinHere(const char *skin);	// that folder's skin model when this game has it, else nil
const char *LocalSkin(void);	// the pick, or "player"
// where a model's file is: its image's number in the top byte, its sector below, as a directory entry holds it. A game that keeps the two
// apart in its streaming entries has its own (COOP_GAME_STREAM_POSN, coop_game.h)
uint32 StreamPosn(const struct CStreamingInfo &info);
void SetStreamPosn(struct CStreamingInfo &info, uint32 posn);
void AddSpecial(const char *name, uint32 posn, uint32 sectors);	// a special model's directory entry, when one is free
const char *SkinDressed(const char *skin, const char *outfit);	// the skin's model for that outfit (its own when it has none)
const char *MyModel(void);	// the skin's or ped's model the player wears: nil for the game's own in the outfit
bool SkinPending(void);	// the player's skin is not on yet
void WearSkin(void);	// each frame: the skin put on when the player stands idle on foot

// ---- coop_remote_state.cpp: the other player's state as a timeline: kept per packet, drawn a moment in the past
struct AvState { uint32 t; CVector pos, vel; float heading; uint8 numAnims,
	pedState; CoopAnim anims[COOP_MAX_ANIMS]; int32 vehId; float vehMat[9]; CVector vehPos, vehSp,
	vehTn; CoopPushed pushed[COOP_MAX_PUSHED]; };
// a state this old is not carried on further (at most this many ms)
#define COOP_AV_AGE_MAX_MS 300
void DropAvatarStates(void);
int32 AvatarDelay(void);
bool LinkLossy(void);	// the other side's packets are being lost now (with hysteresis): AvatarDelay adds a packet interval
// the avatar drawn at the moment AvatarDelay() behind: its place, heading and the state its animations are carried forward from
bool AvatarAt(CVector &pos, float &heading, const AvState **animState, int32 &animAge);
// guest, riding along: the host's car between two received states at the shown moment
bool HostCarShown(CMatrix &m, CVector &sp, CVector &tn);
void Orthonormalise(CMatrix &m, CVector f, CVector u);
// ---- coop_avatar.cpp: the other player's avatar, seats, steals, the placing of each side's car
void ClearAvatarStates(void);
// each state packet: kept for drawing the avatar a moment in the past (interpolated)
void PushAvatarState(const CoopPacket &p, uint32 validAt);
// host: the guest's car (0; veh: that car's id, -2 the one it drives now) or a car it pushed (handle + 1) at the moment the avatar is shown
bool CarShown(int32 id1, CMatrix &m, CVector &sp, CVector &tn, const CoopPushed **ent = nil, int32 veh = -2);
uint32 ShownMs(void);	// the moment the other player's state is drawn at (a steady clock that follows now - AvatarDelay)
// guest: it sits in the car the host drives (its car and the cars around drawn in the past, exactly; COOP_NOPASTRIDE=1 turns it off)
bool PassengerRiding(void);
void SetMatrix9(CMatrix &m, const float *mat);	// the wire's nine floats as a matrix's orientation (position untouched)
void PackMatrix9(float *mat, CMatrix &m);	// a matrix's orientation as the wire's nine floats
void TurnMatrix(CMatrix &m, const CVector &w);
void LerpMatrix(CMatrix &m, const float *ma, const float *mb, float f);
void HoldContact(const EvContact &c, uint32 atMs);	// host: a contact of the guest's car, kept until its copy is shown at that moment
void ApplyContacts(void);	// host, after PlaceGuestCar: the contacts whose moment the copy has reached
void FillProjectiles(CoopProj *out);
void ApplyProjectiles(const CoopProj *in);
// host, around a guest's shot (was[NUM_HELIS]): a heli it shoots down is the guest's crime when it blows up (HeliCulprit)
void HeliWatch(int8 *was);
enum HeliShotBy { HELISHOT_BULLET, HELISHOT_ROCKET };	// which of the guest's weapons shot the heli down (HeliWatchEnd's log)
void HeliWatchEnd(const int8 *was, HeliShotBy by);
void GuestRocketAt(CVector pos);	// host: a guest rocket at pos hits the Cesnas and police helis there (their own rocket test)
void ExpireProjectileGhosts(void);

// ---- coop_vehgun.cpp: the guns a player works in a vehicle: turret, cannon
bool FireTruckSprays(CVehicle *v);
bool CarHasGun(CVehicle *v);
int32 CannonIdOf(CVehicle *v);	// the id a car's water cannon goes by in CWaterCannons

// ---- coop_script_car.cpp: the glue between scripts and the cars the players are in
void SendScriptCarState(CVehicle *v, const char *why);
void PendingSeatFrame(void);	// host, each linked frame: a script ped waiting for a player's seat is sent in again once it is free
// host: a script's CAR_GOTO_COORDINATES drives the car the guest drives: the host's AI moves it, the guest's follows (vflags 64)
bool ScriptDrivesGuestCar(CVehicle *v);

// ---- coop_mirror.cpp: the host's peds and vehicles mirrored on the guest, ownership
extern int32 predVehRef;
MirrorPed* FindMirrorPed(CEntity *e);
MirrorVeh* FindMirrorVeh(CEntity *e);
extern uint8 pedShots[COOP_POOL_SLOTS];	// host: shots each ped (by pool index) has fired, NpcPed.shots
int PedSlot(CPed *p);	// a ped's table slot by its pool index
bool IsDoorAnim(int id);
bool EngineDriven(CPed *p);
void ReadPuppetState(CoopPacket &out);	// sender: ped position, heading, state, seat and the door it works
// guest: a seated host ped fired: its copy in the mirror car fires along the same line (visual, as every mirror ped's shot)
void ApplySeatShot(const EvSeatShot &s);
// the copy firing right now and its target (CCoop::AvatarShotTarget)
extern CPed *seatShotPed;
extern CVector seatShotAt;
bool Predicting(CVehicle *v);
void ClearMirrors(void);
void GiveSitAnim(CPed *p);	// a ped re-dressed in its seat (its new clump has no sit anim): the seat's sit anim, as WarpSeat gives it
void DeleteVehicle(CVehicle *v);
MirrorVeh *FindMirrorVehById(int id);
MirrorPed *FindMirrorPedById(int id);
void ExpireMirrors(void);
void HealOwnPose(void);	// both sides, right after the world step
void ForgetPed(CPed *p);
void ReleaseMirrorPed(MirrorPed *mp);
void EjectPedBesideCar(CVehicle *v, CPed *p);
void PutPedOutOfCar(CVehicle *v, CPed *p);	// off its seat and standing on the driver's side, no exit played
void RefitSeated(CPed *ped);
void SeatedPeds(CVehicle *v, CPed *(&seated)[COOP_VEH_SEATS], int count);
int PassengerSlotOf(CVehicle *v, CPed *ped, int count);
void HoldWeapon(CPed *ped, int weapon);
void LoadWeaponModels(int weapon);
int GiveExactWeapon(CPed *ped, int weapon, int ammo, bool inHand);	// exactly that weapon in its slot, whatever a weapon mod swaps (-1: none)
void WeaponInHand(CPed *ped, int weapon);	// a weapon it holds current, past a weapon mod's switch logic
CVector DriveByFirePos(CPed *ped, CVehicle *v, const CVector &shotAt, float &side);
int NewShots(uint8 &seen, bool &known, uint8 count);
void FireCopy(CPed *ped, CWeapon *w, CVector &firePos);
// the association fades out and frees itself; the ped's vehicle anim must not point at it
void FadeAndDelete(CPed *ped, CAnimBlendAssociation *a, float delta);
bool KinematicMirror(const MirrorVeh *m);
void KineSave(void);
void KineRestore(void);
void FillPushed(CoopPacket &p);	// guest
void ApplyPushed(void);	// host, after the world step
CVehicle *GuestCar(void);	// host: the car the guest sits in, nil when it sits in none
void PredStep(void);
void OwnCarWarpHold(void);	// guest, after the physics step: its own car held where a far warp put it until the ground is loaded
void MaintainMirrors(void);
void SeatRemove(CVehicle *v, CPed *p);
void ValidateMirrors(void);
void WarpSeat(CPed *ped, CVehicle *v, int seat);
void SetColours(CVehicle *v, int colours);
bool IsPutOutByEngine(const MirrorPed *mp, CPed *ped, uint32 now);
void StartExit(MirrorPed *mp, CVehicle *v, uint8 hostState);
void Reconcile(CVehicle *v, const float *mat, const float *pos, const float *speed, int32 ageMs, int colours, bool warped, bool scripted);
void PlaceVehicle(CVehicle *v, const float *mat, const float *pos, const float *speed, int colours);
MirrorPed* MirrorPedFor(int32 id, int model, const CVector &pos);
CVehicle* MakeVehicle(int model, int extra1 = -2, int extra2 = -2, uint8 createdBy = MISSION_VEHICLE);
void DeleteMirrorVeh(MirrorVeh *m);
void SyncOccupant(MirrorVeh *m, int seat, int model, int32 hostId, uint8 state, const int32 *occIds, uint32 now);
// guest, each frame (GuestLinkedFrame): the mirrors my own car meets are owned from the first touch, their dents sent as contact events
void GuestCarContacts(void);
void GlideMirrors(void);	// guest: mirror cars between two lists drawn in the past for a passenger, the rest glided toward the extrapolated point
void GuestOwnCar(void);	// guest: the car this guest drives is its own to simulate (predVeh); a car it stops driving is a plain mirror again
void MirrorStatus(void);	// guest: mirrors stay STATUS_ABANDONED (the host-driven car STATUS_PLAYER)

// ---- coop_doors.cpp: the doors, bonnets and boots of cars
// door and lid compares: a door's open ratio (0..1) is re-asserted when it differs by more than the _EPS of its kind (the puppet's door,
// a mirror's doors, a car's bonnet and boot)
#define COOP_PUPPET_DOOR_EPS 0.02f
#define COOP_DOOR_EPS 0.04f
#define COOP_LID_EPS 0.06f
struct CoopDoorMap
{
	int comp;
	int door;
};
extern const CoopDoorMap doorMap[COOP_CAR_DOORS];
#ifdef COOP_TESTHOOKS
extern uint32 testRemoteDoorSets;	// test: the other player's door put on this game's car (COOP_DOORLOG)
#endif
#ifdef COOP_TESTHOOKS
void DoorAudit(const char *who);	// COOP_DOORAUDIT=1: the door a player works through, on every change
#endif
void ApplyRemoteDoor(void);	// receiver: that door on this game's copy of the car
float DoorRatio(CAutomobile *a, int door);
void ReadDoors(CVehicle *v, uint8 *out);
void ApplyLids(CVehicle *v, const NpcVeh &nv, int32 id);
void ClearStaleDoorFlags(MirrorVeh *m);
void ApplyListDoors(MirrorVeh *m, const NpcVeh &nv, uint32 now);
void ApplyDoors(CVehicle *v, const uint8 *door, uint32 mask);

// ---- coop_anim.cpp: the animation sets of peds: read for the wire, played on a copy
void ReadAnimSet(CPed *p, CoopPacket &out);	// sender: its player's animation set into the packet
bool ApplyAnimSet(CPed *ped, const CoopPacket &in, int32 ageMs);	// receiver: the avatar plays exactly those (false: nothing usable)
bool ApplyAnims(CPed *ped, int numAnims, const CoopAnim *anims, int32 ageMs);
bool FirstPersonAim(CPed *p);	// the local player aims in first person (sniper, rocket launcher, M16: PED_SNIPER_MODE)
// the local player holds the target key on foot with a gun under the mouse camera (the original exes: a crosshair, no raised arm)
bool CrosshairAim(CPed *p);
void ApplyPedAnims(MirrorPed *m, const NpcPed &np);
#ifdef COOP_LOOSE_ANIMS
void SeatAnimsFrame(void);	// both: the anims of the peds seated in vehicles, sent and played on the copies
void HandleSeatPacket(const uint8 *buf, int n);
#endif
void ReadPedAnims(CPed *p, NpcPed &e);
extern const AnimationId gaitAnims[];	// the four gait anims, by gait index
void KeepGaitSpeed(CPed *ped, int code);	// a copy's walk/run/sprint at the speed the other side sent (NpcPed.moveState)
void KeepGait(CPed *ped, int ms, int16 animA, int16 animB, bool changed, int id);
bool GaitBlocked(CPed *ped, int16 animA, int16 animB);	// the copy shows the other side's full-body anim: no gait, no track
void TrackRunningCopies(void);	// guest, after the world step: walking/running copies along the host's track (PlaceCopyPed)

// ---- coop_npclist.cpp: the NPC list: described and sent by the host, mirrored on the guest
extern bool cutCenterOn;
extern CVector cutCenter;
bool NearCutscene(const CVector &p);
int NearVehicles(CVehicle **out);
// cls: CoopVehClass of a vehicle
// a model off the wire: this game's own, or the stock one that stands in for a model it has not got
int LocalModel(int model, int type, int cls = 0);
void HandleNpcPacket(const uint8 *buf, int n);
extern int npcListHz;	// the NPC list's rate (30 or 60 a second): PostWorld sets it, NpcDue scales its far rates by it
void SnapPedSounds(void);	// host, before the world step: the peds' queued lines for the list sent after it
float GuestDist2(const CVector &p);	// host: how far the guest (or what it looks from) is, squared
void SendNpcs(void);
void ShowPedShots(CPed *ped, MirrorPed *m, const NpcPed &np);
void FillNpcPed(CPed *p, NpcPed &e);
void FillNpcVeh(CVehicle *v, NpcVeh &e);
void PackNpcVeh(NpcVehWire &w, const NpcVeh &e);	// a car to and from the list's compact record (the owned list's too)
void UnpackNpcVeh(NpcVeh &e, const uint8 *q);

// ---- coop_ownership.cpp: guest-owned peds and cars, the host's grants and take-backs, the task hand-off, the collision rules
// ownership timings: a taken-back or freshly given-up car or ped is not asked for again for NOOWN_MS (NOOWN_GRANTED_MS if it had been
// granted), a transfer waits OWN_COOL_MS before going back and forth, a touch counts for OWN_TOUCH_MS, a warp in flight is ignored for
// OWN_JUMP_MS after the guest's own car jumped
#define COOP_OWN_NOOWN_MS 10000
#define COOP_OWN_NOOWN_GRANTED_MS 8000
#define COOP_OWN_COOL_MS 2000
#define COOP_OWN_TOUCH_MS 2000
#define COOP_OWN_JUMP_MS 2000
bool RequestOwn(MirrorPed *m);	// guest: take a mirror ped (optimistic: simulated from now, the host confirms in its list)
bool RequestOwnVeh(MirrorVeh *m);
void GiveBackOwn(MirrorPed *m);
void GiveBackOwnVeh(MirrorVeh *m);
void FillOwnReqs(CoopPacket &p);	// guest, each state packet
void SendOwned(void);	// guest, each frame: the owned entities' state (COOP_OWN_MAGIC)
void HandleOwnPacket(const uint8 *buf, int n);	// host
void HandleTaskPacket(const uint8 *buf, int n);	// both: the tasks of peds changing hands (PedTask)
void OwnRequests(const CoopPacket &p);	// host, each state packet: grant, refuse, release
// host: OwnRelease when the host hit or touched it (its contact is the host's again: no pushed placing)
void OwnTakeBack(CoopHost::OwnedEnt *o, const char *why);
void OwnFrame(void);	// both, each frame: the guest confirms/drops from the list, the host revokes a silent one
void ApplyOwned(void);	// host, after PlaceGuestCar: owned entities at the shown moment
CoopHost::OwnedEnt *FindOwnedPed(CEntity *e);	// host: the record of a guest-owned ped
CoopHost::OwnedEnt *FindOwnedVeh(CEntity *e);
int OwnRefusal(int32 id, bool isVeh);
bool TakenBackByHost(int32 id);
bool OverFootprint(CVehicle *v, CPed *p);

// ---- coop_audit.cpp: the audits: what only logs
// both sides, once a second: a ped hanging in the air, without animation or in a car that is gone is named in the log
void StuckPedWatch(void);
int32 ColRef(CEntity *x, uint8 *kind);	// the entity's pool (kind 1 ped, 2 vehicle, 3 object, 0 other) and handle
void SeatedCopTrace(uint32 now);
void ExitTrace(MirrorPed *m, uint32 now);
void LoopSoundAudit(void);
// 3 s after a cutscene: stray player-model peds and the avatar's standing, logged
void AfterCutsceneCheck(void);
void SeatTable(CVehicle *v, char *out);
void ExitAudit(CPed *p, const char *who);
void WatchDeckFalls(uint32 now);
void ChaseJumpAudit(void);

// ---- coop_world.cpp: pickups, effects, map edits, objects, fires, breakables, damage, explosions
bool InFlight(CObject *o);	// a rocket, grenade or molotov on its way
// guest, each frame: a listed script object glides to its newest pose over the packet interval (doors, gates)
void GlideWorldObjects(void);
void ClearMirrorFx(bool remove);
void ApplyObjHit(const EvObjHit &h);	// host: the guest's bullet hit this mission object
void ApplyPhoto(const EvPhoto &p);	// host: the guest photographed this ped
void ApplyGlass(const EvGlass &g);	// host: a window the guest cracked or broke
void ApplyExpl(const EvExpl &e);	// an explosion of the other side's shown here
void ApplyCarBlow(const CoopEvent &e);	// host: the guest's fist or melee weapon struck this car
void ApplyHit(const EvHit &h);	// host: the guest's hit applied as the stand-in
void ApplyTaken(const EvTaken &t);	// host: the guest took this pickup
void ExpireFx(void);
void ExpireWorld(void);
void HandleBreakPacket(const uint8 *buf, int n);
void HandleDmgPacket(const uint8 *buf, int n);
void HandleEditPacket(const uint8 *buf, int n);
void HandleFxPacket(const uint8 *buf, int n);
void HandlePickPacket(const uint8 *buf, int n);
void GuestOwnPickup(int model, int type, int32 ammo, const CVector &pos);
void HandleWorldPacket(const uint8 *buf, int n);
extern const bool worldLog;	// COOP_WORLDLOG (test switch, read once)
extern const bool noSendChange;	// COOP_NOSENDCHANGE (test switch, read once)
void HostTookPickup(const EvTaken &t);	// guest: the host collected it (EV_TAKEN from the host)
void GuestLosesPickup(const EvTaken &t);	// guest: the host had given that pickup away first (EV_TAKEBACK): what the take gave goes back
// guest, end of PostWorld (CPickups::Update is next): its player's health, armour and weapons before any take
void GuestPickupSnapshot(void);
// why OwnRefusal says no (OWN_OK: it may be owned); OwnWhy words them
enum {
	OWN_OK,
	OWN_NO_SUCH_ENTITY,
	OWN_MISSION_ENTITY,
	OWN_PLAYER_SIDE,	// a player, its car or the avatar
	OWN_COOLING,	// transferred less than 2 s ago
	OWN_NO_ROOM,
	OWN_SEATED,	// seated or entering a car
	OWN_BURNING,
	OWN_ON_CALL,	// its destination does not travel
	OWN_POLICE_CHASE,	// a police car in the host's chase
	OWN_ON_ROPE,	// a SWAT man in the air: his rope is the host's
	OWN_REASONS
};
void RestoreMapObject(CObject *o);
void ClearBreakables(void);	// guest, from ClearMirrors: the map objects it knocked over for the host stand up again
void ClearWorldObjects(void);	// guest, from ClearMirrors: the copies of the host's objects go
void SendBreakables(bool full);
void SendDamage(bool full);
// guest, from SendOwned: the look of the cars it owns (dents, lights, siren) for the host's copies, at COOP_DMG_MS
void SendOwnedDamage(void);
void SendEdits(bool full);
void SendFx(bool full);
void SendPickups(bool full);
void SendWorld(bool floor);
// a CDamageManager record onto a car, visuals re-applied
// coop_world.cpp: a vehicle's damage record as the wire has it (a bike: only its tyres)
void ReadDamageRecord(class CVehicle *v, uint8 &engine, uint8 *wheels, uint8 *doors, uint32 &lights, uint32 &panels);
void ApplyDamageRecord(class CAutomobile *a, uint8 engine, const uint8 *wheels, const uint8 *doors, uint32 lights, uint32 panels);

// ---- coop_script.cpp: cutscenes, text, garages, blips, stats, the guest's profile, missions
void PurgeModelUsers(int mid);
extern MiscDraw drawNow[COOP_MAX_DRAWS], drawSent[COOP_MAX_DRAWS];
extern int numDrawNow, numDrawSent;
void GuestScriptLinkLost(bool restart);
void GuestHostLetterbox(bool on);	// guest, each state packet: the host camera's letterbox
void ClearGuestBlips(void);
void DropReplayedCutscene(void);
void GuestMiscFrame(void);
void HandleCutPacket(const uint8 *buf, int n);
void HandleMiscPacket(const uint8 *buf, int n);
void HandleTextPacket(const uint8 *buf, int n);
void UndoMissionStart(void);	// host: a start that came to nothing: camera, letterbox, fade and controls back on both screens
void MissionStartFrame(void);	// each frame: a mission picked in the pause menu starts once the menu is closed
void MissionApartFrame(void);	// coop_standin.cpp, each frame outside the scripts: says why a mission start was refused (both screens)
// the guest draws at the host's draw distance (coop_script.cpp); coop.cpp gives it its own back after the link
extern bool guestLodHeld;
void SendCut(bool full);
void SendMisc(bool floor);
void SendText(bool full);
// the game's own part (shared/<game>/coop_script_game.cpp)
CObject* CutObj(int32 id);	// a cutscene object by the host's id (nil: none here)
void CutMapAdd(int32 id, CObject *o);	// the guest's object for the host's cutscene object id
// host: one part of the misc packet sent (on change, else now and then)
void SendMiscPart(MiscHeader &h, uint8 *out, int part, int n, int entrySize);	// the entries already sit in out past the header

// ---- coop_profile.cpp: the guest's profile: weapons, ammo and armour kept on disk
void LoadGuestProfile(void);
void GuestProfileFrame(void);	// guest in the host world, each frame: weapons, ammo and armour kept on disk as they change
void SaveGuestProfileNow(bool say);	// guest: write coopguest.sav (weapons, ammo, armour, stats) now
void SaveGuestProfile(bool say);	// say: print the saved line (it is printed anyway when the save failed)

// ---- coop_standin.cpp: the stand-in player, the AI swap, the second population pass, the log file
extern char logPath[256];	// this game's log file (core/src/main.cpp sets it): the previous session's log is beside it
extern bool passActive;
extern bool guestMissionHold;	// host: the guest's side mission has its controls off (SET_PLAYER_CONTROL 0)
bool GuestControlsHeld(void);	// host: the guest's controls are held (its packet's ctrlLock)
void StandinLinkLost(void);
// host: the stand-in's police-ignore and crime sensitivity a mission set, back to normal (its cleanup and link loss)
void SensorScriptFlagsReset(void);
void GuestArrestedThere(void);	// host: the guest's player was arrested on the guest by a cop it owns
// host: the guest is dead or under arrest, or the event being applied is from a past life of it (GuestEventFromPastLife): no crime of its
bool GuestOutOfPlay(void);
// host: made before the guest's latest death or arrest (an exact rule: the count travels with every event)
bool GuestEventFromPastLife(uint8 life);
void SwapLeakCheck(void);	// host, each frame: a player scope left open is closed and named
// PlayerPush: the parts of "who is the player" a scope swaps (coop_standin.cpp)
enum { PS_PED = 1, PS_PAD = 2, PS_CAMERA = 4, PS_TEXT = 8, PS_LAWCLOCK = 16, PS_GARAGECAM = 32 };
void PlayerPush(CPlayerPed *as, uint32 parts);
void PlayerPop(void);
bool PlayerSwapped(void);	// someone else stands in for the local player now
void UpdateSensor(void);
CVector PedOrCarPos(CPed *ped);	// where a ped is: its car's place when it sits in one
bool GuestWorldPos(CVector *out);	// host: the guest's position, valid while linked
void GuestDeathAndArrest(void);	// guest: its avatar died or was arrested on the host: the engine's own death or BUSTED flow here
void GuestRespawn(void);	// guest: back from the hospital or police station (before the first mission: beside the host)
void GuestFollowHost(void);	// guest: a host warped away (mission restart, script teleport) takes a guest that was with it along

// ---- coop_sidejob.cpp: the side jobs, the second taxi job, mission starts, the taxi's destinations, the script commands' checks
// the side-mission script numbers (III's: VC's scripts are translated to them, CoopSideNum): 11-14 start on the side-mission key
#define COOP_SIDE_PARAMEDIC 11
#define COOP_SIDE_KEY_FIRST 11
#define COOP_SIDE_TAXI 14
bool ShopScript(void *s);	// host: a shop's script (coop_sidejob.cpp RunShopCommand)
void OddJobLaunched(void *script, int n);
void ResetStoryState(void);	// both sides, a new or loaded game: the side jobs, mission and shop state of the last game forgotten
// the game's own part (shared/<game>/coop_sidejob_game.cpp)
struct TaxiDest { float x, y, zlo, zhi, hx, hy; const char *name, *where; };	// an extra destination: centre, floor..ceiling, half sizes
// where a script command started: its position and the compare state it began with
struct CommandStart {
	uint32 ip;
	bool cond;
	uint16 andOr;
};
CVehicle *GuestDrives(void);	// host: the car the guest drives (nil: none)
CVehicle *HostDrives(void);	// the car the host player drives (nil: none)
int8 RetryCommand(CRunningScript *s, const CommandStart &at);	// the command again from its start; the caller has the other player in
int8 RunPlayerCheck(CRunningScript *s, const CommandStart &at);	// a player check of the script, run for the player(s) it is for

#include "coop_test.h"	// the entry points into the test hooks (cooptest*.cpp, test builds only; inline no-ops in a release build)

// guest: a copy of the car the host drives further than this from the state packet's place is not placed from it: the list puts it there first
constexpr float COOP_HOST_CAR_LOST_M = 30.0f;
// guest: its own car put further than this by the host: the scene there is loaded first and the car held until there is ground
#define COOP_FAR_WARP_M 60.0f
// a player's car this far from where it was, beyond what its speed explains, was moved by its own game (both sides)
#define COOP_OWN_CAR_JUMP_M 20.0f
#include "coop_multi.h"	// EXPERIMENT: more than one guest
