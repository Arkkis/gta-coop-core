// The co-op wire: every packet layout, magic, rate and per-packet count, the link states and the act bits. Plain structs, no engine:
// the game's coop_game.h, included before this by coop_internal.h, supplies the three per-game sizes below. The text between a
// "WIRE BEGIN" and a "WIRE END" line (comments and whitespace stripped) is the protocol's fixed layout: the build hashes it into
// COOP_WIRE_HASH (tools/wirehash.cmake -> coop_wire.h), and coop_net.cpp refuses to compile until COOP_PROTOCOL_WIRE (coop_game.h)
// names that hash, so a changed layout, a same-size one too, raises COOP_PROTOCOL by hand. Keep every fixed wire struct, flag enum and
// size constant inside a WIRE region; data a build may go without is a tagged block (the end of this file, docs/WIRE.md).
#pragma once
#include <stddef.h>
#include "coop_limits.h"
#include "coop_channel.h"	// CoopEvent (the state packet ends with them) and the integer typedefs
#if !defined(COOP_WEAPON_SLOTS) || !defined(COOP_PED_TYPES) || !defined(COOP_MISC_TEXT_LEN)
#error "coop_packets.h needs the game's coop_game.h first (COOP_WEAPON_SLOTS, COOP_PED_TYPES, COOP_MISC_TEXT_LEN)"
#endif
typedef uint16_t wchar;	// as common.h (TextEntry)

// rates, ranges and the host's own buffers: tuning only, each side keeps its own
// every frame at 30 and 60 fps, under a 60 fps frame (16.7 ms) by a margin: at 16 a frame that reached the send a millisecond early sent
// nothing, and the next state came a whole frame later
#define COOP_SEND_MS 12
#define COOP_TEXT_MS 250
#define COOP_PICK_MS 500
#define COOP_FX_MS 1000
#define COOP_CUT_MS 100
#define COOP_CUT_RING 128
#define COOP_MISC_MS 250
#define COOP_EDIT_MS 1000
// ms: a moving script object is drawn this far behind the host's clock (its samples come 50-80 ms apart per object, plus the link's jitter)
#define COOP_WORLD_PLAYBACK 120
#define COOP_WORLD_MS 250
#define COOP_BRK_MS 500	// the full list; what changed goes in between (COOP_LIST_GAP_MS)
#define COOP_DMG_MS 500	// likewise
#define COOP_LIST_GAP_MS 50	// a list sent on change goes at most this often (breakables, car damage, pickups, effects, map edits)
#define COOP_ENTRY_MS 100	// one entry of a partial list goes for its motion alone at most this often
#define COOP_NPC_RANGE 90.0f
#define COOP_VEH_RANGE 160.0f	// beyond where the host spawns/removes traffic (120-130 m): nearer, cars popped into the guest's view
#define COOP_NPC_TIMEOUT_MS 1500
// WIRE BEGIN
// magics, per-packet counts and list sizes: the other side checks or sizes its tables by them
#define COOP_MAGIC 0x434F4F50
#define COOP_NPC_MAGIC 0x4E504331
#define COOP_PICK_MAGIC 0x50494B31
#define COOP_TEXT_MAGIC 0x54585431
#define COOP_PICK_PER_PACKET 60
#define COOP_FX_MAGIC 0x46583031
#define COOP_FX_PER_PACKET 30
#define COOP_CUT_MAGIC 0x43555431
#define COOP_CUT_PER_PACKET 26
#define COOP_MISC_MAGIC 0x4D495331
#define COOP_EDIT_MAGIC 0x45444931
#define COOP_WORLD_MAGIC 0x574F4C31
#define COOP_WORLD_OBJS_PER_PACKET 16
#define COOP_WORLD_MAX_OBJS 128
#define COOP_WORLD_MAX_FIRES 32	// the nearest to either player (NUM_FIRES is 40); 28 + 16 objects + 32 fires = 1436 bytes
#define COOP_BRK_MAGIC 0x42524B31	// breakable map objects (lamp posts, hydrants, bins, fences) the host has knocked over or smashed
#define COOP_BRK_MAX 60
#define COOP_DMG_MAGIC 0x444D4731
#define COOP_DMG_PER_PACKET 30
#define COOP_NPC_PEDS_PER_PACKET 12
#define COOP_NPC_VEHS_PER_PACKET 5
// ---------------------------------------------------------------- pedestrian animations
#define COOP_ANIM_HELD 0x8000	// NpcPed.flagsA/B: the animation is stopped on its current frame
// ---------------------------------------------------------------- on-screen text (mission titles, "MISSION FAILED", help boxes)
// The guest runs no script, so the host's small messages, big messages and help box are copied: text, numbers and time left.
// An id (the host's start time + text) tells the guest whether it already shows this one.
#define COOP_TEXT_LEN 128
#define COOP_TEXT_MAX 4	// entries a text packet carries; more channels up go in several packets (TextHeader.pad: part, parts, round)
#define COOP_TEXT_CHANNELS 9	// small, big 0-5, help, garage
// characters kept of a text's ~a~ insert; 32 would put four entries at 1492 bytes, over the 1472 an Ethernet-sized MTU carries without fragmenting
#define COOP_TEXT_STR 24
// guest: the state of the peds and cars it owns (`.claude/skills/coop-ownership`), the NPC list the other way at the list's rate
#define COOP_OWN_MAGIC 0x4F574E31
#define COOP_MAX_OWNED 12	// entities the guest may own at once (8 peds + 4 cars in the plan; one table)
#define COOP_MAX_OWNREQ 8	// ownership requests / give-backs per state packet
// guest -> host: want 1 = I simulate this (resent while I do), 0 = I gave it back (resent a second)
struct OwnReq { int32 id; uint8 isVeh, want, pad[2]; };
// the guest's own character between sessions: money, weapons, armour and stats, saved when the host saves its game
#define COOP_PROFILE "coopguest.sav"
#define COOP_PROFILE_MAGIC 0x50474F43	// "COGP"
#define COOP_MAX_DRAWS 50	// a frame's script draws (coronas, shadows, rects); 36 + 50*28 = 1436 bytes, the rest are dropped (logged)

#define COOP_MAX_PROJ 4

struct CoopProj	// guest: a grenade, molotov or rocket its player has in the air (type 0 = empty); the host shows a copy in flight
{
	uint8 type, id, pad[2];
	float pos[3], vel[3];
};

// slow-changing look of a vehicle: damage, fire, lights, wheels; 10 Hz is plenty
struct NpcDmg
{
	int32 id;
	int16 model;
	uint16 health;
	uint8 flags;	// 1 lights on, 2 siren/alarm, 4 handbrake, 8 burning, 16 scorched, 32 wrecked, 64 damaged, 128 taxi light
	uint8 brake;
	int8 steer;	// hundredths of a radian
	int8 gas;	// signed: reversing shows (reverse lights, the reverse whine)
	uint8 engine;
	uint8 wheels[4];
	uint8 doors[6];
	uint8 pad;
	uint32 lights;
	uint32 panels;
};

// script-made world objects (the broken bridge, doors...) and loose fires: the guest runs no script, so it would never see them
struct WorldObj
{
	int32 id;
	int16 model;
	// 1 no collision (SET_OBJECT_COLLISION), 2 invisible, 4 flashing blip (FLASH_OBJECT), 8 damaged model, 16 drawn last
	// (SET_OBJECT_DRAW_LAST), 32 out of both players' range (sent at 1 Hz), 64/128 carried under an RC (VC), bits 8-13 the area it shows in
	// (VC: SET_OBJECT_AREA_VISIBLE)
	int16 flags;
	float mat[9];
	float pos[3];
};

struct WorldFire
{
	float x, y, z, strength;
};

// map edits the story script made with SWAP_NEAREST_BUILDING_MODEL and SET_VISIBILITY_OF_CLOSEST_OBJECT_OF_TYPE (e.g. the broken bridge)
// script-placed fire, smoke and steam effects ("burning cars" on the bridge are fire effects, not cars)
// pickups (health, armour, weapons, money and what dead peds drop): the host decides what lies where
struct WorldPick
{
	int16 model;
	uint8 type;
	uint8 pad;
	uint16 quantity, quantityHi;	// m_nQuantity, low and high half (VC's is 32 bits: a property's price; 16 wrapped it)
	float x, y, z;
	uint32 extra;	// the game's own (GamePickupExtra / GamePickupApply): VC, an asset's revenue so far
};

struct PickHeader
{
	CoopWireHead head;
	uint16 n;
	// the list is the nearest COOP_PICK_PER_PACKET of more: metres to the farthest one sent (0 = every pickup in range is in it); what the
	// guest has nearer than that and the list lacks is gone
	uint16 cutRange;
};

struct WorldFx
{
	uint8 type;	// eParticleObjectType
	uint8 remove;
	uint16 pad;
	float x, y, z;
	float tx, ty, tz;
	float size;
	uint32 color;
	uint32 life;	// ms left, 0 = permanent
};

struct FxHeader
{
	CoopWireHead head;
	uint16 n;
	uint16 cutRange;	// as PickHeader: the nearest COOP_FX_PER_PACKET of more, metres to the farthest sent (0 = uncut)
};

struct WorldEdit
{
	int16 kind;	// 1 = building model swapped, 2 = object made invisible
	int16 modelA;	// swap: the original model; invisible: the object's model
	int16 modelB;	// swap: the new model
	int16 pad;
	float x, y, z;
};

struct EditHeader
{
	CoopWireHead head;
	uint16 n;
	uint16 pad;
};

struct WorldHeader
{
	CoopWireHead head;
	uint16 nObjs;
	uint16 nFires;
	// a full round (every script object the host has, 1 Hz): how many it holds; the guest hides its own objects the host no longer has
	uint16 roundObjs;
	uint8 round, first;	// round 1 = this packet is of one; first: its first packet
	uint8 partial, pad;	// partial: only what changed since the last send (not part of a round); the 4 Hz list stays the full one
	// one counter for the world lists: a list older than the newest is dropped (a reordered one would undo a door's newer pose); every
	// packet of one list carries the same
	uint32 seq;
	uint32 sentMs;	// the host's clock when sent: a moving object's path is timed by it (the arrival times carry the jitter)
};

struct DmgHeader
{
	CoopWireHead head;
	uint16 n;
	uint16 pad;
};

struct NpcPed
{
	int32 id;
	int16 model;
	// bit 0: the host is fading it out (removal in view); bits 1-5: the interior it belongs to, 0 none (VC: CoopPedArea; one of an interior
	// the game does not show is not drawn and stops no shot); high byte: 1 + the body part it lost (VC: the bleeding neck or limb), 0 none
	int16 fade;
	float x, y, z;
	float heading;
	float speed;
	uint8 state;	// the host's ped state
	// 1 dead or dying, 2 firing its weapon, 4 on fire, 8 scorched (burnt black), 16 riding a train (this game's own copy of the nearest
	// carriage), 32 cannot be dragged out of a car
	uint8 flags;
	int16 animA;	// up to two non-locomotion animations (hit, fall, get up, death, fight...); 0 = none
	uint16 timeA;	// ms into it
	uint16 flagsA;
	int16 animB;
	uint16 timeB;
	uint16 flagsB;
	// walking to a car: bit 0 for the driver seat, bits 1-3 the door it works (doorMap index + 1, 0 = none yet): the copy's door follows
	// the host's; bit 4 the game's own ped bit (CoopPedGameBit; VC: SET_CHAR_NEVER_TARGETTED)
	uint8 entryBits;
	uint8 weapon;	// eWeaponType in hand, 0 = none
	int32 targetVeh;	// ... and which one (host vehicle handle), -1 otherwise
	float aimYaw;	// while firing: where the gun points (at its target, else its heading)
	uint16 sound;	// the line it is saying (CPed::m_queuedSound, SOUND_NO_SOUND when quiet): the mirror says it too
	// low 3 bits (NPM_STATE_MASK): its m_nMoveState (still/walk/run/sprint): the mirror's gait, instead of a speed threshold (which
	// flapped at walking speed); high 5 bits: the speed its walk/run/sprint anim plays at (NpmSpeedCode, 0 = none sent)
	uint8 moveState;
	// the walk style SetMoveAnim uses: m_animGroup (a script's SET_ANIM_GROUP_FOR_CHAR: 8-Ball, Misty), ASSOCGRP_PLAYER while it follows a
	// player
	uint8 animGroup;
	// state, not buttons: shots it has fired (CWeapon::Fire, CCoop::PlayerFired); the mirror fires once per new one (firing on every list
	// while flag 2 is set would make a cop's pistol an Uzi)
	uint8 shots;
	// who simulates it: 0 the host, 1 the guest (see `.claude/skills/coop-ownership`), 2 the host and never the guest (a mission entity, a
	// player's car: the guest does not ask); the owner's side sends its state, the other places it
	uint8 owner;
	uint8 ownerSeq;	// bumped at each transfer (a late list from before a transfer is told apart)
	// 0..255 (a guest-owned ped's health lives on the guest); dead and owned: who killed it (1 the guest or its car: the stand-in's kill;
	// else nobody's here)
	uint8 health;
};

static_assert(sizeof(NpcPed) == 60, "NpcPed grew: 12 of them no longer fit a packet");

// The NPC list sends each entry in two parts (review: what changes every list and what hardly ever does; measured on a drive through
// traffic, a ped's model, weapon, walk style, target car, health and interior changed in under 0.1 % of its listings, its position, heading
// and gait in 75-95 %). The dynamic part goes every time the entry goes; the static part only when it changed (and in the lists of the
// next NPC_STAT_HEAL_MS, for a lost packet) or NPC_STAT_FLOOR_MS since it last went (a late joiner, a loss past the healing). A dynamic
// part says whether its static part follows (NPC_STAT_FOLLOWS) and which of its entity's static parts it goes with (the low bits: bumped
// at each change), so the guest never makes or moves a mirror it has no static part for, and knows when the one it has is stale.
#define NPC_STAT_FOLLOWS 0x80
#define NPC_STAT_SEQ_MASK 0x7F
#define COOP_WIRE_ANGLE 5000.0f	// an angle in radians (heading, aim): +-6.5, 0.0002 fine
#define COOP_WIRE_PEDSPEED 1000.0f	// NpcPed.speed: +-32
struct NpcPedDyn
{
	int32 id;
	float x, y, z;
	int16 heading, aimYaw;	// x COOP_WIRE_ANGLE
	int16 speed;	// x COOP_WIRE_PEDSPEED
	uint8 state, flags, moveState, shots, owner, ownerSeq;
	uint8 stat;	// NPC_STAT_FOLLOWS | its static part's seq
	uint8 pad;
	int16 animA;
	uint16 timeA, flagsA;
	int16 animB;
	uint16 timeB, flagsB;
	uint16 sound;
};
static_assert(sizeof(NpcPedDyn) == 44, "NpcPedDyn has padding or grew");
struct NpcPedStat
{
	int16 model, fade;
	uint8 entryBits, weapon, animGroup, health;
	int32 targetVeh;
};
static_assert(sizeof(NpcPedStat) == 12, "NpcPedStat has padding or grew");

// NpcPed.moveState: the move state and its gait anim's playback speed in one byte (the struct has no room to grow). SetMoveAnim plays
// each ped's walk/run at its own speed (1.2 - its random seed * 0.4, the leader's, 1.0 for mission chars): played at 1.0 on the copy,
// its legs did not match its ground speed. Code k > 0: speed 0.5 + k*0.035 (0.535..1.585, steps of 3.5%)
#define NPM_STATE_MASK 7
#define NPM_SPEED_SHIFT 3
static inline uint8
NpmSpeedCode(float speed)
{
	int k = (int)((speed - 0.5f)/0.035f + 0.5f);
	return (uint8)(k < 1 ? 1 : k > 31 ? 31 : k);
}
static inline float NpmSpeed(int code) { return 0.5f + code*0.035f; }

// a car's doors (front left, front right, rear left, rear right); the seats a vehicle entry names (the driver and 3 passengers) and the
// crew entry's seats 4-8 (COOP_VEH_SEATS in all); CoopPacket.radio on foot (no station) and CoopPacket.ammoSlot when no weapon slot goes
#define COOP_CAR_DOORS 4
#define COOP_ENTRY_SEATS 4
#define COOP_CREW_SEATS 5
#define COOP_RADIO_NONE 0xFF
#define COOP_AMMO_SLOT_NONE 0xFF
struct NpcVeh
{
	int32 id;
	int16 model;
	int8 fade;	// bit 0: the host is fading it out; bits 1-3: CoopVehClass (a missing model's stand-in is of that kind)
	// host: bit k = occupant k is guest-owned (the ped list skips seated peds: a take-back of an owned ped seated in a car the guest does
	// not own went unseen); bit OCC_LEAVES_OPEN_SHIFT + k = occupant k gets out without shutting the door (it flees; older versions: 0)
	uint8 occOwned;
	int16 occ[COOP_ENTRY_SEATS];	// model of driver and up to 3 passengers, -1 = empty
	int32 occId[COOP_ENTRY_SEATS];	// their host ped handles, so a ped can be followed from the street into the car and out again
	// and what each is doing (leaving the car...): its ped state, bit 7 = a script made it safe from shots while seated (VC)
	uint8 occState[COOP_ENTRY_SEATS];
	uint8 door[COOP_CAR_DOORS];	// open amount 0..255 of the front-left, front-right, rear-left and rear-right doors
	int8 extras[2];	// the model's variation parts the host's car got (roof, ladder...), -1 none
	uint8 horn;	// its horn timer (traffic honks in a pattern while it counts down)
	uint8 hornHeld;	// a player holds the horn: one long blast
	uint8 radio;	// its radio station (the driver's game decides it)
	uint8 lock;		// eCarLock: a script-locked car stays shut for the guest too
	// 1 engine running, 2 alarm ringing, 4 the guest works the turret/cannon (it rides as passenger, or drives alone), 8 the host drives it
	// (the guest places this mirror from the 60 Hz state packet), 16 the host moved the guest's car (a warp: the guest takes it), 64 a
	// script drives the guest's car here (the guest places it from every list), 128 the game's own bit (CoopVehGameBit; VC: a heli a script
	// sent crashing down, smoking)
	uint8 vflags;
	uint8 cannonOn;	// a fire truck spraying; a police heli: its ropes and how bright its searchlight is (COOP_HELI_ROPES)
	// a bike: gunLR is its m_fLeanLRAngle in thousandths; Rhino turret / fire truck cannon angles, thousandths of a radian; a police
	// heli: where its searchlight points, centimetres from the heli
	int16 gunLR, gunUD;
	int32 colours;
	float mat[9];
	float x, y, z;
	float sp[3];
	float turn[3];	// m_vecTurnSpeed: the mirror turns between packets too (straight-line extrapolation cut every corner)
	int8 steer;		// m_fSteerAngle x100: the front wheels turned in 10 Hz steps from the damage packet
	uint8 owner, ownerSeq, mission;
	// style/cruise: its AutoPilot driving style and cruise speed (a rammed car's driver panics: reckless at top speed, red lights ignored;
	// it stays that way across an ownership hand-over)
	// a guest-owned car's health (/4) and fire for the host's copy (the damage packet runs the other way only)
	// owner/seq as NpcPed; mission: its AutoPilot car mission (a cop car's chase: the guest runs it when it owns the car)
	uint8 health, vfire, style, cruise;
};

// A vehicle as the NPC list carries it (the host's list is most of its upload: NpcVeh whole was 136 bytes a car). NpcVeh's fields up to
// `colours` as they are, but an empty seat's model and handle and a missing variation part go as 0 (the value plus one), so the packet's
// zero runs pack them away; forward and up at 1/32767 (right is their cross product), move and turn speed in fixed point. Position stays
// in floats. The guest unpacks it into an NpcVeh (PackNpcVeh/UnpackNpcVeh); the guest's owned-entity packet carries it too.
#define COOP_WIRE_AXIS 32767.0f	// a unit axis component
#define COOP_WIRE_SPEED 4000.0f	// move speed per step: 8 a step (400 m/s) at most, 1.3 cm/s fine
#define COOP_WIRE_TURN 16000.0f	// turn speed per step: 2 rad a step at most
struct NpcVehWire
{
	int32 id;
	int16 model;
	int8 fade;
	uint8 occOwned;
	uint16 occ[COOP_ENTRY_SEATS];	// NpcVeh.occ + 1
	uint32 occId[COOP_ENTRY_SEATS];	// NpcVeh.occId + 1
	uint8 occState[COOP_ENTRY_SEATS];
	uint8 door[COOP_CAR_DOORS];
	uint8 extras[2];	// NpcVeh.extras + 1
	uint8 horn, hornHeld, radio, lock, vflags, cannonOn;
	int16 gunLR, gunUD;
	int32 colours;
	float x, y, z;
	int16 forward[3], up[3];	// x COOP_WIRE_AXIS
	int16 sp[3];	// x COOP_WIRE_SPEED
	int16 turn[3];	// x COOP_WIRE_TURN
	int8 steer;
	uint8 owner, ownerSeq, mission;
	uint8 health, vfire, style, cruise;
};
static_assert(sizeof(NpcVehWire) == 100, "NpcVehWire has padding or grew");

// A car's two parts in the NPC list (as NpcPedDyn/NpcPedStat; measured: its seats, colours, variation, radio, lock, mission, style and
// health changed in under 0.1 % of its listings, its place and speeds in 20-80 %). Moving doors, a bike's lean or a turret, the horn and
// the flags (the host drives it, a warp) are in the dynamic part: they move with it, or must not wait for a static part. Fields as
// NpcVehWire.
struct NpcVehDyn
{
	int32 id;
	float x, y, z;
	int16 forward[3], up[3];
	int16 sp[3];
	int16 turn[3];
	int16 gunLR, gunUD;
	uint8 door[COOP_CAR_DOORS];
	int8 steer;
	uint8 horn, hornHeld, vflags, cannonOn, owner, ownerSeq;
	uint8 stat;	// NPC_STAT_FOLLOWS | its static part's seq
};
static_assert(sizeof(NpcVehDyn) == 56, "NpcVehDyn has padding or grew");
struct NpcVehStat
{
	int16 model;
	int8 fade;
	uint8 occOwned;
	uint16 occ[COOP_ENTRY_SEATS];
	uint32 occId[COOP_ENTRY_SEATS];
	uint8 occState[COOP_ENTRY_SEATS];
	int32 colours;
	uint8 extras[2];
	uint8 radio, lock, mission, health, vfire, style;
	uint8 cruise, pad[3];
};
static_assert(sizeof(NpcVehStat) == 48, "NpcVehStat has padding or grew");

// A car's seats past NpcVeh.occ's four (the Coach seats eight passengers: its back rows were never mirrored) and the lines its seated
// peds say (a seated ped is never in the ped list, so NpcPed.sound never carried them). After the vehicles of a list packet, one for each
// car of that packet that has either; a car of the packet without one has its seats 4-8 empty and nobody aboard talking. The list's
// filler gives a ped entry's room up to make space (12 peds and 5 cars are 1464 of the 1472 bytes), so a list with none costs nothing.
#define COOP_VEH_SEATS 9	// driver + pPassengers[8] (III and VC)
struct NpcCrew
{
	int32 id;	// the car (an NpcVeh.id of the same packet)
	int16 occ[COOP_CREW_SEATS];	// seats 4-8 as NpcVeh.occ (model, -1 empty)
	uint8 occState[COOP_CREW_SEATS];	// as NpcVeh.occState
	uint8 occOwned;	// bit k: seat 4 + k is guest-owned
	int32 occId[COOP_CREW_SEATS];	// as NpcVeh.occId
	uint16 sound[COOP_VEH_SEATS];	// the line each seat's ped queued (CPed::m_queuedSound, SOUND_NO_SOUND quiet), driver first
	uint16 leaveOpen;	// bit k: seat 4 + k gets out without shutting the door (older versions: 0)
};
static_assert(sizeof(NpcCrew) == 60, "NpcCrew has padding");

// Ownership: what a ped was doing when it changes hands (its simulating side's AI ends, the other's starts from idle; a ped running from a gunman
// stopped and strolled on). The host sends the record of a ped it grants (for a second), the guest the records of the peds it owns (4 a second):
// the new owner's engine takes the task up through the engine's own setters. Entities are named the same way on both sides (kind/ref).
#define COOP_TASK_MAGIC 0x54534B31
#define COOP_TASKS_PER_PACKET 8
struct TaskHeader { CoopWireHead head; uint16 n, pad; };
struct PedTask
{
	int32 id;	// the ped, by the host's handle
	uint8 objective;	// m_objective
	uint8 state;	// m_nPedState when it is one a hand-off carries (wander path, flee, chat, investigate), else PED_NONE
	uint8 waitState;	// m_nWaitState
	int8 pathDir;	// wandering: m_nPathDir
	uint8 kind[3];	// what ref[] names: [0] the objective's ped or car, [1] the state's entity (fled from, talked to), [2] its leader:
		// 0 nobody, 1 the host's player, 2 the guest's, 3 a ped, 4 a car (host handles)
	uint8 pad;
	uint16 left, waitLeft;	// of the state's and the wait's timer, 100 ms units; 0xFFFF: no limit
	uint16 event, pad2;	// investigating: m_eventType
	int32 ref[3];
	float pos[3];	// the objective's place (m_nextRoutePointPos)
	float spos[2], sdist, sangle;	// investigating: where, how near, the angle
};
static_assert(sizeof(PedTask) == 60, "PedTask has padding");

struct NpcHeader
{
	CoopWireHead head;
	uint16 nPeds, nVehs;
	// names of the story characters in 4 of the 21 special-character model slots (Vice City; III had four): the list goes round the slots,
	// 4 at a time
	struct { uint8 slot; char name[11]; } special[4];
	uint32 sentMs;	// host wall clock at send: the guest works out how old the positions are
};

// one animation of a player as it plays: group + id name the hierarchy (the player's walk is ASSOCGRP_PLAYER's, a strafe PLAYERLEFT's...)
// flags 1 running, 2 repeat; blend 0..255; speed x64
struct CoopAnim { int16 id; uint8 group; uint8 flags; uint16 timeMs; uint8 blend; uint8 speed; };
enum {	// CoopAnim.flags
	ANIMF_RUNNING = 1,
	ANIMF_REPEAT = 2
};
#define COOP_MAX_ANIMS 10

#define COOP_MAX_PUSHED 4
// guest: a host car its own car hit, as its physics has it (id1 = handle + 1; 0 = none); the dents go as EV_CONTACT events
struct CoopPushed { int32 id1; float mat[9]; float pos[3], sp[3], tn[3]; };

struct CoopPacket
{
	CoopWireHead head;	// head.hello: 1 while the sender is not linked yet (a hello: nothing in it is adopted), 0 linked
	CoopHandshake shake;	// read before the rest (Receive): a build of another protocol may lay the rest out otherwise
	float x, y, z;
	float heading;
	float speed;
	// the sender's player m_vecMoveSpeed on foot (per 20 ms step): the avatar is dead-reckoned to now from the packet's age (pingMs)
	float vel[3];
	int32 weapon;		// eWeaponType in hand
	int32 firing;		// 1 while a ranged weapon is firing
	int32 vehModel;		// -1 = on foot
	int32 vehColours;	// colour1 | colour2<<8
	float vehMat[9];	// right, forward, up
	float vehSpeed[3];
	CoopProj proj[COOP_MAX_PROJ];
	int32 clockMinutes;	// host game clock, hours*60+minutes
	int32 clockSeconds;	// ... and its seconds, so the guest's minute turns over with the host's
	int32 weatherOld, weatherNew;
	float weatherInterp;
	int32 guestVeh;		// host-world vehicle handle the guest sits in, -1 = none
	int32 guestSeat;	// 0 = driver
	// the car's m_vecTurnSpeed (with vehMat/vehSpeed/x,y,z: the guest owns the car it drives, the host's copy is placed from this state)
	float vehTurn[3];
	// its steering angle and pedals as state (for the host copy's wheels, sound and lights; the pads carried buttons before)
	float vehSteer, vehGas, vehBrake;
	// vehRockets: rocket pairs the sender's vehicle fired (VC: the Hunter; the guest's copy of the host's flies them, the guest's own go as
	// CoopProj); vehLean: a bike's m_fLeanLRAngle x100; area: the sender's CGame::currArea (the guest shows the host's during the host's
	// cutscenes and scripted cameras; the host's pass around the guest runs in the guest's)
	uint8 vehHandbrake; int8 vehLean; uint8 area, vehRockets;
	// guest, owning its car: its health (-1 when not driving one); the host's copy takes it, and blows up when it reaches 0
	float vehHealth;
	uint8 vehEngine, vehWheels[4], vehDoors[6], vehDmgPad;	// ... and its CDamageManager record (the host's copy shows the same dents)
	uint32 vehLights, vehPanels;
	// host: running total of weapon/explosion damage its copy of the guest's car took (the guest's own collisions are the guest's; this is
	// what only the host saw)
	float dmgToGuestCar;
	// state, not buttons: how many times the sender's own copy of its car gun has fired (a change = one shot for the host to make)
	uint8 gunShots;
	uint8 cannonOn;			// ... and whether its fire truck cannon sprays
	// pad5[0]: the test steps' cue for the guest (cooptest.cpp, Sending)
	// hostWanted: the host's own wanted level (the guest's police rule leaves the cops nearer to a wanted host to it)
	uint8 pad5[1], hostWanted;
	// the turret/cannon angles of the car the sender sits in, thousandths of a radian: the gunner's angle however it turned it (stick,
	// keys, or the free camera's mouse)
	int16 gunLR, gunUD;
	int32 claimVeh;		// host-world vehicle handle the sender sits in or is walking to, -1 = none
	float guestHealth, guestArmour;	// guest: its real health, for the host's hidden stand-in player
	int32 guestDead;
	// guest: its life count (one more at each death and arrest, as its own game sees them): its events carry the one they were made in
	int32 life;
	uint32 cutAck;	// guest: newest cutscene/script event it applied; the host resends until it reaches it
	uint32 cutAckSession;
	int32 ackGuestVeh;	// host: vehicle handle it has the guest seated in, -1 = none (the guest checks this against what it believes)
	int32 claimDriver;	// 1 if the claim is for the driver seat
	int32 exiting;		// the sender's player is getting out of its car (still seated until the exit ends): its avatar starts the exit now
	uint16 act;			// COOP_ACT_* below: aiming, looking, horn, riding a train
	// the sender's player burns in its own game: its avatar shows the flames (without the damage: that comes as hits / the host's own fire)
	uint8 onFire;
	uint8 radio;		// radio station of the car the sender sits in, 0xFF on foot (the driver's choice reaches the other side's copy)
	// hidden: bit 0 the script made the sender's player invisible (SET_PLAYER_VISIBLE 0): so is its avatar; bits 1-7 the power of its last
	// throw x100 (0 none yet)
	uint8 hidden;
	uint8 revive;		// REV_* below: the host's revive setting and whether it applies now, the sender down or giving CPR
	uint8 downLeft;		// the sender is down: seconds before it bleeds out
	uint8 reviveSeq;	// revives the sender has completed (a new value: the down player it worked on gets up)
	// host: when this game of its started (CCoop::Init); a new value while linked = the host loaded or restarted, the guest enters again
	uint32 session;
	// the other side's session as this side last saw it: a guest still on the host's old one sends the old world (its event queue, handles)
	uint32 peerSession;
	uint8 ctrlLock;		// host: its player controls are off (MakePlayerSafe: a scripted scene, a phone call): the guest stands still too
	uint8 letterbox;	// host: its camera's letterbox is on (TheCamera.m_WideScreenOn): the guest's bars follow it, not a script event
	// host: its frame cap (30 or 60, the co-op menu setting); the guest runs at the same rate while linked, so both simulate alike
	uint8 hostFps;
	// the sender's PEDMOVE_* on foot (still, walk, run, sprint): its avatar plays the same gait (a speed from successive positions came out
	// as a walk)
	uint8 moveState;
	// the player's m_fMoveSpeed x50 (its own walk/run blend: m_nMoveState is a turn state while it turns); the avatar's gait comes from
	// this, sprint from moveState
	uint8 moveSpeed;
	// state, not buttons: shots the sender's player has fired (CWeapon::Fire); the avatar fires once per new one (firing every frame while
	// `firing` is set would make a shotgun sound like a pistol)
	uint8 shotCount;
	uint8 boatShots;	// pairs of rounds the sender's Predator guns fired (the other game draws them)
	float aimYaw, aimPitch;	// where its gun points (heading, pitch as the IK takes them)
	float shotAt[3];	// end of its last instant-hit shot: the avatar's bullets fly there
	float lookYaw;		// where its head turns
	float trainPos[3];	// the train carriage it rides (each side runs its own copy of the train)
	int32 wanted;		// host: wanted level, shown on the guest HUD
	int32 evictVeh;		// host: guest was pulled out of this vehicle
	uint32 evictSeq;
	int32 money;		// host: the shared wallet (one balance for both; the host's CPlayerInfo holds it)
	int32 moneyGiven;	// guest: running total of what it gained or spent locally (pickups, shops); host: how much of that it has applied
	// guest: when its count started (GuestEnter); host: the epoch it has applied. A new epoch is adopted, not applied: a host that loaded a
	// game while linked subtracted the guest's whole old total from the loaded wallet
	uint32 moneyEpoch;
	int32 guestPadMask;	// host: garage control lock for the guest (PLAYERCONTROL_GARAGE while its respray/bomb fitting runs)
	float cam[6];		// camera position and forward: the host's second population pass for the guest looks through it
	uint32 pingMs;		// sender's wall clock; the other side echoes it back for a round-trip time
	uint32 echoMs, echoHold;	// the last ping received from the other side and how long ago it arrived
	uint32 killSeq;		// host: counts deaths of the guest's avatar (an exploding car: the damage alone does not reach a seated player)
	uint32 bustSeq;		// host: counts arrests of the guest's stand-in; the guest is busted when it goes up
	uint32 guestBusted;	// guest: arrests of its player by a cop it owns (ownership): the host clears the stand-in's wanted level
	char outfit[8];	// the sender's outfit (the script's UNDRESS_CHAR name, "player" plain): each player keeps the clothes it picked up
	char skin[16];	// the sender's skin (its players/<name>/ folder, "player": none): the avatar wears it where this game has that folder
	// the sender's player ped itself (x/y/z above is its car while seated): where the avatar stands through a car's entry and exit
	float pedPos[3];
	float pedHeading;
	uint8 pedState;	// its ePedState (entering/exiting a car: the avatar has no collision then, it must not push the car)
	int8 seatIdx;	// seated: 0 driver, n passenger slot n-1; -1 on foot
	int8 doorIdx;	// the door it works (0..3 as ReadDoors) of doorVeh, -1 none; doorRatio its open ratio x255
	uint8 doorRatio;
	int32 seatVeh;	// host-world handle of the vehicle it sits in, -1 on foot
	int32 doorVeh;
	// this game's engine is pulling the other player's avatar out of this vehicle (a carjack, either door), -1 none: the other player is
	// pulled out of its own seat there
	int32 dragVeh;
	// ... by this door (car node); 0x100 made to step out; 0x200 the guest's engine pulls a host ped out (not the other player), its seat
	// in bits 12-15, 0x400 quick jack
	int32 dragDoor;
	CoopPushed pushed[COOP_MAX_PUSHED];	// guest: the cars it owns for a moment (its own car hit them): the host places its cars from these
	OwnReq own[COOP_MAX_OWNREQ];	// guest: what it owns or just gave back (ownership: `.claude/skills/coop-ownership`)
	// the sender's player's whole animation state: every association, gait and partial ones included (ReadAnimSet); the avatar plays
	// exactly this
	uint8 numAnims;
	// guest: one of its weapon slots a packet, round robin (COOP_WEAPON_SLOTS: none past it), and the weapon there
	uint8 ammoSlot, ammoType, animPad;
	int32 ammoCount;	// ... and that slot's ammo (the host's GET_AMMO_IN_PLAYER_WEAPON counts it)
	CoopAnim anims[COOP_MAX_ANIMS];
	uint32 eventAck;	// the event channel: the highest event of the other side's applied here in order (it drops its copies up to it)
	uint32 eventSeq;	// the sender's event counter (informational: packets reorder under jitter, so nothing is decided by it)
	// every event up to this one is acknowledged or dropped at the sender: the receiver skips past what it will never get
	uint32 eventBase;
	uint8 numEvents, eventPad[3];	// how many of `events` follow: the packet ends after them (sent that long, not sizeof)
	CoopEvent events[COOP_EVENTS_PER_PACKET];	// the oldest unacknowledged events, oldest first
};
#define COOP_PACKET_SIZE(n) ((int)offsetof(CoopPacket, events) + (n)*(int)sizeof(CoopEvent))

enum { COOP_LOCKED, COOP_READY, COOP_HOSTING, COOP_JOINING, COOP_LINKED, COOP_ENTERING };

// CoopPacket.act; HORN/SIREN: my own car sounds its horn / has its siren on (state, not the button); HORNKEY: the horn button held while
// driving (a Yardie or the horn cheat sounds no horn, the script's IS_PLAYER_PRESSING_HORN still counts it); READY: test runs, this side is
// on its test spot (see EnvFrame); TRAIN: III, riding a train; FIRE: VC, the car-gun button (an RC's bomb); ANSWER: VC, the answer-phone
// key on foot (a ringing cellphone); LEFT/RIGHT/TRIANGLE: a shop menu's keys (left: d-pad or stick, GuestButton)
enum {
	COOP_ACT_AIM = 1,
	COOP_ACT_LOOK = 2,
	COOP_ACT_HORN = 4,
	COOP_ACT_TRAIN = 8,
	COOP_ACT_SHOT = 16,
	COOP_ACT_READY = 32,
	COOP_ACT_SIREN = 64,
	COOP_ACT_CROSS = 128,
	COOP_ACT_MISSIONKEY = 256,
	COOP_ACT_HORNKEY = 512,
	COOP_ACT_FIRE = 1024,
	COOP_ACT_ANSWER = 2048,
	COOP_ACT_LEFT = 4096,
	COOP_ACT_RIGHT = 8192,
	COOP_ACT_TRIANGLE = 16384,
	COOP_ACT_INWORLD = 32768	// the guest is in the host's world (guest.guestActive): the host's hold releases on it
};
// Bye: the player disconnects, quits or loads a game; the other side drops the link at once instead of after COOP_TIMEOUT_MS of silence.
// The head alone, sent COOP_BYE_SENDS times (unreliable: one lost leaves the timeout). A build without it drops the magic unread
#define COOP_BYE_MAGIC 0x45594231
#define COOP_BYE_SENDS 3
struct ByeHeader {
	CoopWireHead head;
};
// WIRE END

// Why: the sizes of the files the version check hashes, so that a refused join can name the one that differs. The host answers a refused
// hello with it, the guest answers that with its own. Outside the WIRE regions: a build without it drops the magic unread
#define COOP_WHY_MAGIC 0x31594857	// "WHY1"
struct WhyPacket {
	CoopWireHead head;	// the host's version here is the one without its key: a stranger could join with the real one
	uint32 game;	// CoopVersionBase of the game's name alone
	int32 sizes[2];	// COOP_DAT_FILE, COOP_SCM_FILE; -1: missing
};
static_assert(sizeof(WhyPacket) == 24, "WhyPacket has padding");

// how much a list and the guest's copy of it hold: each game's own, not the wire's
#define COOP_NPC_MAX_OTHERS 60	// people who are no players
#define COOP_NPC_MAX_PEDS (COOP_NPC_MAX_OTHERS + MULTI_MAX)
#define COOP_NPC_MAX_VEHS 64
#define COOP_MIRROR_PEDS (128 + MULTI_MAX)	// the guest's mirror tables (CoopGuest::mirrorPeds/mirrorVehs): loops use these names, never the literal
#define COOP_MIRROR_VEHS 128

// the guest's landing runs ~3 s after entering (its anim is 2.8 s); the host's story starts only once it is over: the INWORLD bit waits it out
#define COOP_LAND_SETTLE_MS 3000

// a received state packet of n bytes: the length of its fixed part up to its last event, its blocks filling the rest exactly; -1 when it
// is shorter than that, counts more events than a packet carries (they would overrun the CoopPacket it is copied into) or its blocks do
// not fill the rest (a length past the end)
inline int
CoopStateSize(const uint8 *buf, int n)
{
	if(n < COOP_PACKET_SIZE(0)) return -1;
	uint8 numEvents = buf[offsetof(CoopPacket, numEvents)];
	if(numEvents > COOP_EVENTS_PER_PACKET || n < COOP_PACKET_SIZE(numEvents)) return -1;
	int size = COOP_PACKET_SIZE(numEvents);
	return CoopBlocksEach(buf + size, n - size, NULL, NULL) < 0 ? -1 : size;
}

// ---------------------------------------------------------------- breakable map objects
// Lamp posts, hydrants, bins, fences: real CObjects made from map dummies near a player. The host simulates them; it sends the
// ones that are not as the map placed them (moved, uprooted, damaged model, smashed), keyed by model and map position. The
// guest's own objects never move or break by themselves (bInfiniteMass, ObjectDamage off); they copy this and are put back
// when the host stops listing them.
// WIRE BEGIN
// flags below
struct BrkEntry {
	int16 model;
	uint8 flags, pad;
	float key[3];
	float mat[9];
	float pos[3];
	float speed[3];
	float turn[3];
};

// the last two: windows (CGlass)
enum { BRK_MOVING = 1, BRK_DAMAGED = 2, BRK_HIDDEN = 4, BRK_NOCOL = 8, BRK_CRACKED = 16, BRK_BROKEN = 32 };

struct BrkHeader { CoopWireHead head; uint16 n, pad; };

// str: the ~a~ insert of PRINT_STRING_IN_STRING
// kind 0 small, 1 big (style = BIGMessages slot), 2 help
enum {	// TextEntry.kind
	TEXTK_SMALL,
	TEXTK_BIG,
	TEXTK_HELP,
	TEXTK_GARAGE	// a garage's message to this guest
};
struct TextEntry {
	uint8 kind, style;
	uint16 flag;
	uint32 id;
	int32 remain;
	int32 num[6];
	uint16 quick, pad;
	wchar text[COOP_TEXT_LEN];
	wchar str[COOP_TEXT_STR];
};

struct TextHeader {
	// pad: bits 0-3 this part, 4-7 the parts of the list (0 or 1: one packet), 8-15 the list's round
	CoopWireHead head;
	uint16 n, pad;
	// the mission's on-screen timer and counter: script variable offsets, their values and labels (the guest writes the values
	// into its own, idle script space at the same offsets and lets COnscreenTimer draw and tick them)
	uint32 timerOff, counterOff;
	int32 timerVal, counterVal;
	uint16 counterType;
	uint8 timerDisabled, pad2;
	char timerText[10], counterText[10];
	// the on-screen counters past the first (VC has three: DISPLAY_NTH_ONSCREEN_COUNTER_WITH_STRING; off 0 = none)
	struct { uint32 off; int32 val; uint16 type; char text[10]; } more[2];
};

// ---------------------------------------------------------------- cutscenes
// The guest runs no script, so the host reports each cutscene script command and the guest replays it on its own cutscene manager.
// Events are resent for a few seconds (UDP) and numbered; the guest applies each number once, in order.
struct CutEv {
	uint32 seq;
	uint8 type, pad;
	int16 a;
	int32 id, id2;
	float x, y, z;
	char name[8];
	float tx, ty, tz;
	int32 col;
};

// base: the last event the host counts as before this packet's first (what it skips on purpose lies between them)
struct CutHeader { CoopWireHead head; uint16 n, pad; uint32 base; };

// ---------------------------------------------------------------- garages, cranes, radar blips, clock, time scale
// The guest runs no script, so none of this exists there: the host lists it and the guest builds and animates a copy.
// box, pad: the garage's shape as the game packs it (GameGarageWire: III its extents; VC a rotated box, pad its height)
#define COOP_MISC_GARAGES 11	// garages a part: 440 bytes raw
struct MiscGarage { uint8 idx, type, state, pad; int32 target; float box[6]; float door; };

struct MiscBlip {
	uint8 type, display, dim, shortRange;
	uint32 color;
	float x, y, z, radius;
	int32 handle;
	int16 scale;
	uint16 sprite;
};

enum {	// MiscHeader.part
	MISCPART_GARAGES = 0,
	MISCPART_CRANES = 1,	// III
	MISCPART_BLIPS0 = 2,	// the script's radar blips, a chunk a part
	MISCPART_SPHERES = 3,
	MISCPART_DRAWS = 4,
	MISCPART_GAME = 5,	// frenzy, story stats, the guest's kills, saves
	MISCPART_TEXT = 6,
	MISCPART_PLANES = 7,	// III: the Cesnas
	MISCPART_BLIPS1 = 8,
	MISCPART_BLIPS2 = 9,
	MISCPART_GAME2 = 10,	// MiscGame's second half (part 5 holds the first): whole it is ~890 bytes raw, a filled one over a 576-byte [net] mtu
	MISCPART_GARAGES2 = 11,	// the garages past the first COOP_MISC_GARAGES (part 0), and past twice that: all 32 in one part
	MISCPART_GARAGES3 = 12,	// were 1196 bytes, VC's 21 in use 719 packed, over a 576-byte [net] mtu
	MISCPART_LAST = 12,
	MISCPART_HEADER = 255	// the header alone
};
// seq: one counter for every misc packet; a part older than the newest of its own part, and a header older than the newest header, is
// dropped (reordered). part 255 = the header alone (sent when its fade, tint or time scale changes)
// lodScale: the host's draw distance (CRenderer::ms_lodDistScale), the guest's while linked
struct MiscHeader {
	CoopWireHead head;
	uint32 hostMs;
	float timeScale;
	uint8 part, n, numCranes, fadeDir;
	float fade, fadeTime;
	uint8 fadeR, fadeG, fadeB, blur;
	uint32 seq;
	float lodScale;
};

struct MiscSphere { float x, y, z, radius; };
// DISPLAY_TEXT line; flags 1 justify, 2 centred, 4 background, 8 background only, 16 proportional, 32 before fade, 64 right justify
enum {	// MiscText.flags: the bit numbers, then the bits
	TXB_JUSTIFY, TXB_CENTRED, TXB_BACKGROUND, TXB_BACKGROUND_ONLY, TXB_PROPORTIONAL, TXB_BEFORE_FADE, TXB_RIGHT_JUSTIFY
};
enum {
	TXF_JUSTIFY = 1 << TXB_JUSTIFY,
	TXF_CENTRED = 1 << TXB_CENTRED,
	TXF_BACKGROUND = 1 << TXB_BACKGROUND,
	TXF_BACKGROUND_ONLY = 1 << TXB_BACKGROUND_ONLY,
	TXF_PROPORTIONAL = 1 << TXB_PROPORTIONAL,
	TXF_BEFORE_FADE = 1 << TXB_BEFORE_FADE,
	TXF_RIGHT_JUSTIFY = 1 << TXB_RIGHT_JUSTIFY
};
struct MiscText {
	float scaleX, scaleY, wrapX, centerSize, x, y;
	uint8 color[4], bgColor[4];
	int32 font;
	uint8 flags;
	uint8 pad[3];
	uint16 text[COOP_MISC_TEXT_LEN];
};

// part 5: the kill frenzy, the story's progress, what the guest's own hits achieved, and saves
struct MiscGame {
	uint16 frenzyStatus;
	int16 frenzyWeapon;
	int32 frenzyKills, frenzyTimeLimit, frenzyTimeLeft;
	int32 frenzyModels[4];
	uint8 frenzyStandard, frenzyHeadshot, pad[2];
	char frenzyKey[8];
	int32 missionsPassed, missionsGiven, totalMissions, progressMade, totalProgress, frenziesPassed, totalFrenzies, jumpsFound, totalJumps;
	int32 industrial, commercial, suburban, daysPassed; char lastMission[8];
	int32 packages, totalPackages;	// hidden packages: the host's count (the guest's own game kept its old count and the default total 3)
	// kills the guest's hits made this session (the host's stats leave them out)
	int32 guestKills, guestHeadshots, guestPedKills[COOP_PED_TYPES];
	uint32 saveSeq;	// counts the host's saves
	// each station's place in its broadcast (ms, the host's cMusicManager track clocks): the guest plays the same second of the same song
	uint32 radioPos[10];
	uint8 phoneState[50];	// CPhoneInfo states (NUMPHONES): a ringing mission phone rings on the guest too
	// the host's script is on a mission (CTheScripts::IsPlayerOnAMission): the guest's radar hides contact points and their cylinders then
	// doorGates: which interior doors the host's script has open (DOOR_* bits, GuestDoorFrame): the guest walks through them on its own
	// game
	uint8 onMission, doorGates;	// onMission 2: only the host's own taxi job runs (the guest's contact points stay)
	// ... and where that flag lives in script space (SET_ONMISSION_FLAG): a guest whose own script was held before that command has no
	// offset, so the flag could not be written and its radar would keep every contact point and mission marker during the host's missions
	uint16 onMissionOff;
	// the script's restart points (CRestart: ADD_HOSPITAL_RESTART, ...) and overridden levels:
	uint8 numHospitals, numPolice, hospitalLevel, policeLevel;
	float hospitals[8][4], police[8][4];	// x, y, z, heading. The guest runs no script and had none, so it came back beside the host
	// III: the lift bridge's place in its cycle (ms since it became operational, uint16 like CBridge; 0xFFFFFFFF = locked): the guest runs
	// its own CBridge on the same phase
	uint32 bridgeElapsed;
	uint8 checklist[32];	// the host's 100% checklist, done per row (GameChecklistRow): the guest's menu page shows the host's story
	// the host's story stats only this game has, for the guest's stats page (GameFillMiscGame / GameApplyMiscGame; III: unused; VC:
	// StatsWire in coop_script_game.inc: stores, assassinations, odd-job levels and records, properties, budgets)
	int32 gameStats[64];
	// the player state only this game's script sets, for the guest's player (GameFillMiscGame / GameApplyMiscGame; III: unused; VC: max
	// health, max armour, perk bits)
	uint8 gameState[8];
};

struct ProfileHeader {
	uint32 magic, version;
	int32 money;
	float armour;
	int32 weapon[COOP_WEAPON_SLOTS], ammo[COOP_WEAPON_SLOTS];
	uint32 statsSize;
};

// type 5 shadow (c shadow type), 6 2D rect/sprite (x, y, z, size = left, top, right, bottom; c sprite slot, 0 none)
struct MiscDraw { uint8 type, r, g, b, a, c; uint16 pad; float x, y, z, size, angle; };
// WIRE END

// (outside the WIRE regions: optional data a peer without it ignores) SA's 175 radar blips take six chunks, III's and VC's at most the
// three above, so they never send these
enum { COOP_MISCPART_BLIPS3 = 13, COOP_MISCPART_BLIPS4, COOP_MISCPART_BLIPS5, COOP_MISCPART_MAX = COOP_MISCPART_BLIPS5 };

// ---------------------------------------------------------------- bit fields of the structs above
// One enum per field, a member named for the struct field it belongs to (NPF_ NpcPed.flags, NVF_ NpcVeh.vflags, ...): the sender builds the
// byte from these and the receiver tests it with these, never a bare number.
// WIRE BEGIN
#define COOP_GUN_SCALE 1000.0f	// gunLR/gunUD, lean and door ratios travel in thousandths
// NpcPed.flags
enum {
	NPF_DEAD = 1,	// dead or dying
	NPF_FIRING = 2,	// firing its weapon
	NPF_BURNING = 4,	// on fire
	NPF_SCORCHED = 8,	// burnt black
	NPF_RIDER = 16,	// riding a train (this game's own copy of the nearest carriage)
	NPF_NODRAG = 32,	// cannot be dragged out of a car
	NPF_BLEEDING = 64,	// SET_CHAR_BLEEDING
	NPF_SEATED = 128	// in a vehicle (an owned ped's seat on the guest)
};
// NpcPed.fade: bit 0 fading out, bits 1-5 the interior, the high byte 1 + the body part lost
enum {
	NPFADE_OUT = 1,
	NPFADE_AREA_SHIFT = 1,
	NPFADE_AREA_MASK = 31,
	NPFADE_PART_SHIFT = 8,
	NPFADE_PART_MASK = 0xFF
};
// NpcPed.entryBits: bit 0 the driver seat, bits 1-3 the door (doorMap index + 1), bit 4 the game's own ped bit
enum {
	ENTRY_DRIVER = 1,
	ENTRY_DOOR_SHIFT = 1,
	ENTRY_DOOR_MASK = 7,
	ENTRY_GAME = 16
};
// NpcVeh.vflags
enum {
	NVF_ENGINE = 1,	// engine running
	NVF_ALARM = 2,	// alarm ringing
	NVF_GUNNER = 4,	// the guest works the turret/cannon
	NVF_HOSTDRIVES = 8,	// the host drives it (placed from the state packet)
	NVF_WARPED = 16,	// the host moved the guest's car (a warp: the guest takes it)
	NVF_WRECKED = 32,	// STATUS_WRECKED
	NVF_SCRIPT = 64,	// a script drives the guest's car here
	NVF_GAME = 128	// the game's own bit (CoopVehGameBit)
};
// NpcVeh.fade: bit 0 fading out, bits 1-3 CoopVehClass
enum {
	NVFADE_OUT = 1,
	NVFADE_CLASS_SHIFT = 1,
	NVFADE_CLASS_MASK = 7
};
// NpcVeh.occState / NpcCrew.occState: the occupant's ped state and a shield bit
enum {
	OCC_STATE_MASK = 0x7F,
	OCC_SHIELD = 0x80,	// a script made it safe from shots while seated (VC)
	OCC_LEAVES_OPEN_SHIFT = 4	// NpcVeh.occOwned: the first of the "leaves its door open" bits
};
// NpcDmg.flags
enum {
	NDF_LIGHTS = 1,	// lights on
	NDF_SIREN = 2,	// siren or alarm
	NDF_HANDBRAKE = 4,
	NDF_BURNING = 8,
	NDF_SCORCHED = 16,
	NDF_WRECKED = 32,
	NDF_DAMAGED = 64,
	NDF_TAXILIGHT = 128
};
// WorldObj.flags
enum {
	WOF_NOCOLLISION = 1,	// SET_OBJECT_COLLISION off
	WOF_INVISIBLE = 2,
	WOF_BLIP = 4,	// FLASH_OBJECT
	WOF_DAMAGED = 8,	// the damaged model
	WOF_DRAWLAST = 16,	// SET_OBJECT_DRAW_LAST
	WOF_FAR = 32,	// out of both players' range (sent at 1 Hz)
	WOF_CARRIED_GUEST = 64,	// carried under the guest's RC car (VC)
	WOF_CARRIED_HOST = 128,	// carried under the host's RC car (VC)
	WOF_AREA_SHIFT = 8,	// bits 8-13 the area it shows in (VC: SET_OBJECT_AREA_VISIBLE)
	WOF_AREA_MASK = 63
};
// CoopPacket.hidden: bit 0 the script hid the player, bits 1-7 the power of its last throw x100
enum {
	HID_SCRIPT = 1,
	HID_THROW_SHIFT = 1
};
// CoopPacket.revive (coop_revive.cpp)
enum {
	REV_SETTING = 1,	// host: its REVIVE row is on
	REV_ACTIVE = 2,	// host: revive applies now (the setting, a mission or side job running)
	REV_DOWN = 4,	// the sender's player is down
	REV_CPR = 8	// the sender's player is giving the other one CPR
};
// CoopPacket.vehHandbrake
enum {
	VHB_ON = 1,	// the handbrake is on
	VHB_AIRBORNE = 2	// the car touches nothing (no collision records)
};
// CoopPacket.dragDoor: the car node in bits 0-7, then the flags, the host ped's seat in bits 12-15 (CoopDragSeatBits)
enum {
	DRAG_DOOR_MASK = 0xFF,
	DRAG_STEP_OUT = 0x100,	// the dragged player steps out (an exit, not a pull)
	DRAG_HOST_PED = 0x200,	// the guest's engine pulls a host ped out (not the other player)
	DRAG_QUICK = 0x400	// a quick jack
};
// EvHit.piece when isVeh: a tyre burst on the guest's copy of the car
enum {
	HITPIECE_TYRE = 0x80,
	HITPIECE_WHEEL_MASK = 3
};
// what the guest may own at once, per state packet (SendOwned): 8 peds and 4 cars, COOP_MAX_OWNED of them
#define COOP_OWN_MAX_PEDS 8
#define COOP_OWN_MAX_VEHS 4
// PedTask.kind[]: what ref[] names (0 nobody, 1 the host's player, 2 the guest's, 3 a ped, 4 a car, both by the host's handle)
enum {
	TASKKIND_NOBODY,
	TASKKIND_HOST_PLAYER,
	TASKKIND_GUEST_PLAYER,
	TASKKIND_PED,
	TASKKIND_CAR
};
#define COOP_TASK_NO_LIMIT 0xFFFF	// PedTask.left/waitLeft: no timer
// WIRE END

#ifdef COOP_LOOSE_ANIMS
// what the peds seated in vehicles play (they are in no NpcPed entry): each when it changed, else twice a second; up: the guest's owned ones'
// (San Andreas alone: outside the hashed regions, the other games' wire is unchanged; a change here raises its COOP_PROTOCOL by hand)
#define COOP_SEAT_MAGIC 0x53454131
#define COOP_SEAT_ANIMS 4
#define COOP_SEATS_PER_PACKET 32
struct SeatHeader {
	CoopWireHead head;
	uint16 n, pad;
	uint32 sentMs;
};
struct SeatAnims {
	int32 id;	// the ped, by the host's handle
	uint8 n, pad[3];
	CoopAnim a[COOP_SEAT_ANIMS];
};
static_assert(sizeof(SeatAnims) == 8 + COOP_SEAT_ANIMS*sizeof(CoopAnim), "SeatAnims has padding");
#endif

// ---------------------------------------------------------------- tagged blocks: optional data after the state packet's events
// Outside the WIRE regions on purpose: a block, its tag and its feature bit come and go without a new protocol, because a receiver
// skips a tag it does not know and a sender puts a block in only when both sides have its feature (WireCommon). The rules that keep
// that true (docs/WIRE.md): a tag and a feature bit are never reused for other data; a block's struct only grows at its end, its new
// fields reading 0 from an older sender (CoopBlockCopy); a block is at most COOP_BLOCK_MAX bytes. Tags below COOP_BLOCK_TAG_PLUGIN and
// feature bits below COOP_FEAT_PLUGIN_SHIFT are the core's, the rest other plugins' (CoopRegisterBlock).
enum {	// the core's block tags
	COOP_BLOCK_PLAYER_LINE = 1,
	COOP_BLOCK_LINK = 2,
	COOP_BLOCK_VITALS = 3,
	COOP_BLOCK_NAME = 4,
	COOP_BLOCK_PEERS = 5,
	COOP_BLOCK_REVIVE = 6
};
enum {	// the core's feature bits (CoopHandshake.features)
	COOP_FEAT_PLAYER_LINE = 1,	// the player line block: the other player's avatar says the lines its player says
	COOP_FEAT_BUG_REPORT = 2,	// EV_BUG_REPORT: a bug report asks the other game for its log
	COOP_FEAT_LINK = 4,	// the link block: each side numbers its state packets and reports back what it received of the other's
	COOP_FEAT_LINES_AGAIN = 8,	// a seated or guest-owned ped's line repeated in the next lists is one line (a game without it says it each time)
	COOP_FEAT_VITALS = 16,	// the vitals block: the other player's tag shows health and armour
	COOP_FEAT_NAME = 32,	// the name block: the other player's tag shows the name they chose
	COOP_FEAT_CHAT = 64,	// EV_CHAT: the text chat
	COOP_FEAT_PEERS = 128,	// the peers block: the other guests of a game for more than two
	COOP_FEAT_REVIVE = 256,	// the revive block: who a CPR is for, and what the host knows about a down guest
	COOP_FEAT_GUEST_CAR = 512,	// EV_GUEST_CAR: a vehicle a mod made in the guest's game
	COOP_FEAT_CAR_BLOW = 2048,	// EV_CAR_BLOW: the guest's fists and melee weapons on a car
	COOP_FEAT_GUEST_SPAWN = 1024	// EV_GUEST_OBJ, EV_GUEST_PED, EV_GUEST_GONE: an object or a ped a mod made in the guest's game
};
enum {	// the core's optional event kinds (from COOP_EV_OPTIONAL)
	EV_BUG_REPORT = COOP_EV_OPTIONAL,	// EvBugReport, behind COOP_FEAT_BUG_REPORT
	EV_CHAT,	// EvChat, behind COOP_FEAT_CHAT
	EV_GUEST_CAR,	// EvGuestCar, behind COOP_FEAT_GUEST_CAR
	EV_GUEST_OBJ,	// EvGuestObj, behind COOP_FEAT_GUEST_SPAWN
	EV_GUEST_PED,	// EvGuestPed, behind COOP_FEAT_GUEST_SPAWN
	EV_GUEST_GONE,	// EvGuestGone, behind COOP_FEAT_GUEST_SPAWN
	EV_CAR_BLOW	// EvCarBlow, behind COOP_FEAT_CAR_BLOW
};
// EV_CAR_BLOW, in the event's 28 bytes: from the guest, its fist or melee weapon struck the copy of a host car: the engine's own numbers
// for the blow, which the host gives its real car (dents, doors, glass, health)
struct EvCarBlow {
	int32 target;	// the host's handle of the car
	float impulse;
	uint8 weapon, piece;	// the game's weapon, and the part of the collision model
	int16 at[3];	// where, in the car's own axes, in cm
	int16 normal[3];	// the struck surface's direction in the car's own axes, times 32767
};
// EV_CHAT: a part of a chat line, in the event's 28 bytes. A line's parts come in order, and it is shown once whole (coop_chat.cpp)
#define COOP_CHAT_CHARS 120	// a line's length
#define COOP_CHAT_PART 24
struct EvChat {
	uint8 from;	// the author, COOP_PLAYER_* (2 and 3: the guests after the first)
	uint8 line;	// the author's count of lines
	uint8 part, len;	// which part, and the whole line's length
	char text[COOP_CHAT_PART];	// Windows-1252
};
// EV_GUEST_CAR, in the event's 28 bytes: from the guest, a vehicle a mod made in its game; from the host, the same back with the handle of
// the real one it made there (coop_guestcar.cpp)
struct EvGuestCar {
	int32 token;	// the guest's handle of it
	int32 made;	// the host's handle, -1 in the guest's report and when the host could not make it
	float pos[3];
	int16 model;
	uint8 colours[2];
	int8 extras[2];
	int16 heading;	// radians * 10000
};
// EV_GUEST_OBJ, in the event's 28 bytes: from the guest, an object a mod made in its game (made -1), or the new pose of one the host has
// (made); from the host, the report back with the handle of the real one it made there (coop_guestspawn.cpp)
struct EvGuestObj {
	int32 token;	// the guest's handle of it
	int32 made;	// the host's handle, -1 in the first report and when the host could not make it
	float pos[3];
	int16 model;
	int16 turn[3];	// its rotation as a quaternion's x, y and z, times 32767, w not negative
};
// EV_GUEST_PED, in the event's 28 bytes: as EvGuestObj, for a ped a mod made. It has no later poses: the guest owns it (coop_ownership.cpp)
struct EvGuestPed {
	int32 token;
	int32 made;
	float pos[3];
	int16 model;
	int16 heading;	// radians * 10000
	int16 health;
	uint8 weapon, type;	// the weapon in its hand, its ped type
};
// EV_GUEST_GONE: from the guest, the mod removed what the host made as `made`
struct EvGuestGone {
	int32 made;
	int32 model;
	uint8 isPed, pad[3];
};
// COOP_BLOCK_PLAYER_LINE: the player line (its sample) the sender's player last said, and how many it has said; the avatar says each new
// one where it stands. In every state packet for 2 s after a new line (COOP_LINE_RESEND_MS), while both have the feature: a lost packet
// loses no line, and a quiet player costs nothing
struct BlockPlayerLine {
	uint16 line;
	uint8 seq, pad;
};
// COOP_BLOCK_VITALS: the sender's player's health and armour with their tops, for the tag over its head. For a moment after a change and
// twice a second otherwise (coop_tag.cpp)
struct BlockVitals {
	uint16 health, maxHealth;
	uint16 armour, maxArmour;
};
// COOP_BLOCK_NAME: the name the sender's player chose ([coop] name=), COOP_NAME_CHARS bytes with zeros after it. Every 2 s; all zeros: none set
// COOP_BLOCK_PEERS: host only, with more than one guest: one entry for each other guest, whose avatar is a ped of the host's list. A few times
// a second (coop_peers.cpp): the guest dresses that ped as the player and hangs its tag over it
struct PeerWire {
	int32 id;	// the avatar in the ped list
	char name[COOP_NAME_CHARS];
	char outfit[8], skin[16];	// as in CoopPacket
	BlockVitals vitals;	// maxHealth 0: not known
	uint8 weapon, revive, downLeft;	// as in CoopPacket
	uint8 stars;	// its wanted level
	uint8 num;	// the player's number: the first guest is 2
};
// COOP_BLOCK_REVIVE: beside CoopPacket.revive, in every state packet while both have the feature (coop_revive.cpp)
struct BlockRevive {
	uint8 who;	// the number of the player the sender gives CPR, or gave it last (the host is 1)
	uint8 seq;	// as CoopPacket.reviveSeq: a guest's completed revives; the host's: the revives done on this guest, by anyone
	uint8 flags;	// RVF_*, the host's
	uint8 pad;
};
enum {
	RVF_MISSION = 1,	// a mission or side job of this guest's runs
	RVF_HELPED = 2,	// a player gives this guest CPR
	RVF_ALONE = 4	// every other player is down or dead
};
// COOP_BLOCK_LINK: in every state packet while both have the feature. seq numbers the sender's state packets that carry it; the rest is the
// sender's count of the other side's packets over its last closed second (window counts those seconds): per mille lost and come out of
// order, the jitter, and how much later than the quickest of the last 5-10 s they came on average (queueing on the way). The other side's
// send budget follows that report (PaceScale)
struct BlockLink {
	uint16 seq;
	uint16 lossPm, latePm;
	uint16 jitterMs, queueMs;
	uint8 window, pad;
};
