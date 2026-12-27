#pragma once
// The co-op network rules that need no game: the reliable event channel, the shared wallet's arithmetic, the order and life checks.
// Kept free of the engine so tools/nettest (a fake network that delays, reorders, duplicates and drops) can test them on their own.
#include <stdint.h>
#include <string.h>
#include "coop_types.h"	// the integer types

#define COOP_NAME_CHARS 16	// a player's name (COOP_BLOCK_NAME)

// ---------------------------------------------------------------- the event channel
// Every one-off event (a hit, a pickup taken, an explosion, a window, a hit on an avatar) is numbered by its sender, rides in every
// state packet until the other side acknowledges it (CoopPacket.eventAck: the highest seq applied in order) and is applied once, in
// order (a gap waits for the resend), so neither a burst in one frame nor a lost packet loses an event. QueueEvent/ApplyEvent in
// coop_net.cpp.
// WIRE BEGIN (hashed into COOP_WIRE_HASH, see coop_internal.h)
// EV_CONTENT (EvGame): hashes of data files, three a part (what = part); EV_MODS (EvGame): one loaded mod a part (what = index | count <<
// 8, i[0] its hash, i[1]..f[2] its name: 20 bytes)
enum {
	EV_HIT = 1,
	EV_TAKEN,
	EV_EXPL,
	EV_GLASS,
	EV_PLAYERHIT,
	EV_CONTACT,
	EV_PHOTO,
	EV_OBJHIT,
	EV_GAME,
	EV_SEATSHOT,
	EV_TAKEBACK,
	EV_CONTENT,
	EV_MODS
};
enum {	// MiscDraw.type (CCoop::DrawEvent's first argument)
	DRAWT_CYLINDER = 1,	// a sphere marker (ADD_SPHERE)
	DRAWT_CORONA = 2,
	DRAWT_LIGHT = 3,
	DRAWT_LOCATE = 4,	// the "locate here" circle on the ground
	DRAWT_SHADOW = 5,
	DRAWT_RECT = 6	// DRAW_RECT / DRAW_SPRITE
};
// guest: it hit a host-world entity (pool handle); the host applies the damage as the stand-in
struct EvHit { int32 target; int32 weapon; float damage; uint8 isVeh, piece, pad[2]; };
// guest: it collected this pickup; host: it did (the guest's copy goes at once). From the guest also what the take gave its player (what:
// COOP_TAKE_HEALTH/ARMOUR/WEAPON, 0 nothing the host judges; gave and before: health, armour or that weapon's ammo; oldWeapon: what that
// weapon's slot held before, VC replaces one of the same slot; life: the guest's life count): a pickup the host had already given away
// comes back as EV_TAKEBACK, the same fields, and the guest's game takes it back. 28 bytes, the union's size (EvGlass, EvGame)
struct EvTaken { int32 model; float pos[3]; float gave, before; uint8 what, weapon, oldWeapon, life; };
enum { COOP_TAKE_HEALTH = 1, COOP_TAKE_ARMOUR, COOP_TAKE_WEAPON };
struct EvExpl { int32 type; float pos[3]; };	// host: an explosion went off; guest: its player's own (grenades)
// guest: its bullet, car or explosion cracked (1) or broke (2) a window (key: its m_objectMatrix position; point: where it was hit, the
// shards fly from there)
struct EvGlass { float key[3], point[3]; int16 model; uint8 kind, pad; };
// a hit on the other player's avatar here: that player's game takes it on its own player (kind 0 other: explosion, fire, a car; 1 melee; 2
// bullet)
struct EvPlayerHit { float damage; uint8 weapon, piece, dir, kind, fromPlayer, pad[3]; };
enum {	// EvPlayerHit.kind
	HITKIND_OTHER,
	HITKIND_MELEE,
	HITKIND_GUN
};
// guest: its car hit this host ped (run over: KillPedWithCar's impulse) or car (a dent: VehicleDamage's impulse, piece and normal); the
// host applies it when its copy of the guest's car is shown at that moment (HoldContact)
struct EvContact { int32 target; float impulse; float normal[3]; uint8 piece, isPed, pad[2]; };
// guest: its camera photographed this host ped (the host's handle): the script's HAS_CHAR_BEEN_PHOTOGRAPHED reads the host's ped
struct EvPhoto { int32 ped; };
// guest: its own bullet hit this host mission object (the host's pool index): the host smashes it, so a lagged moving target is hit where
// the guest saw it
struct EvObjHit { int32 obj; };
// one game's own event (GameEvent in its coop_game.cpp; VC what 1: the guest's stunt results for GET_WHEELIE_STATS)
struct EvGame { int32 what; int32 i[3]; float f[3]; };
enum {	// EvGame.what of the events that are not EV_CONTENT/EV_MODS parts (the low byte for the typed cheats: their characters follow it)
	EVG_STUNTS = 1,	// Vice City: the guest's stunt results (GET_WHEELIE_STATS)
	EVG_CHEAT_KEYS = 2,	// a cheat typed on the keyboard
	EVG_CHEAT_PAD = 3,	// a cheat pressed on a controller
	EVG_VEHGUN = 4,	// a vehicle gun's round (a police heli's in III)
	EVG_ADRENALINE = 5,	// III: the guest's adrenaline pill began or ended
	EVG_MELEEBLOW = 6,	// Vice City: the local player's melee blow (its one-off sound: the other player heard none)
	EVG_PICKUPSOUND = 7,	// Vice City: a pickup's collect sound (the finder's own game plays it alone)
	EVG_BIKEKNOCK = 8,	// Vice City, guest: its bike threw its rider; the host, riding pillion as its avatar, falls from its copy too
	EVG_CHEAT_SWITCHES = 150	// the on/off cheats as they stand
};
// host: a ped seated in a vehicle fired (the ped list skips seated peds): its handle, weapon, shots since the last event, what it shoots at
struct EvSeatShot { int32 ped; uint8 weapon, count, pad[2]; float at[3]; };
// EV_BUG_REPORT (optional): the sender's player reported a bug; the receiver sends its own log under the same report id (16 hex digits)
struct EvBugReport {
	char id[16];	// the report's id, 16 hex digits without a terminator, as the server groups it
};
// atMs: the sender's clock; life: the guest's life it was made in (a count of its deaths and arrests)
struct CoopEvent {
	uint32 seq;
	uint8 kind, life, pad[2];
	uint32 atMs;
	union {
		EvHit hit;
		EvTaken taken;
		EvExpl expl;
		EvGlass glass;
		EvPlayerHit phit;
		EvContact contact;
		EvPhoto photo;
		EvObjHit objHit;
		EvGame game;
		EvSeatShot seatShot;
		EvBugReport bug;
	};
};
#define COOP_EVENT_QUEUE 256	// unacknowledged events the sender keeps; past it the oldest goes (always-on log line)
// ... and how many of them each state packet carries, oldest first (COOP_PACKET_SIZE of it is under COOP_MAX_PACKET, asserted in
// coop_net.cpp)
#define COOP_EVENTS_PER_PACKET 10
// WIRE END

// WIRE BEGIN
// CutEv.type: the host's script commands and one-off world events, replayed by the guest (CCoop::CutEvent, ApplyCut)
enum CutKind {
	CUT_LOAD_CUTSCENE = 1,
	CUT_CUTSCENE_OFFSET = 2,
	CUT_CUTSCENE_OBJECT = 3,
	CUT_CUTSCENE_ANIM = 4,
	CUT_CUTSCENE_HEAD = 5,
	CUT_CUTSCENE_HEAD_ANIM = 6,
	CUT_START_CUTSCENE = 7,
	CUT_CLEAR_CUTSCENE = 8,
	CUT_SAFE_FOR_CUTSCENE = 9,
	CUT_LOAD_SPECIAL_CHARACTER = 10,
	CUT_LOAD_SPECIAL_MODEL = 11,
	CUT_UNLOAD_SPECIAL_CHARACTER = 12,
	CUT_LOAD_ALL_MODELS = 13,
	CUT_FINISH_CUTSCENE = 14,
	CUT_UNDRESS_CHAR = 15,
	CUT_DRESS_CHAR = 16,
	CUT_LOAD_COLLISION = 17,
	CUT_LOAD_SCENE = 18,
	CUT_MOVING_PARTICLE = 19,
	CUT_PARTICLE_EFFECT = 20,
	CUT_SINGLE_PARTICLE = 21,
	CUT_LOAD_MISSION_AUDIO = 22,
	CUT_PLAY_MISSION_AUDIO = 23,
	CUT_ONE_OFF_SOUND = 24,
	CUT_CONTINUOUS_SOUND = 25,
	CUT_REMOVE_SOUND = 26,
	CUT_MISSION_AUDIO_POSITION = 27,
	CUT_CLEAR_MISSION_AUDIO = 28,
	CUT_POLICE_RADIO = 29,
	CUT_LOAD_TEXTURE_DICTIONARY = 30,
	CUT_LOAD_SPRITE = 31,
	CUT_REMOVE_TEXTURE_DICTIONARY = 32,
	CUT_PAGER_MESSAGE = 33,
	CUT_PAGER_MESSAGE_NUMBER = 34,
	CUT_CAMERA_FIXED = 35,
	CUT_CAMERA_AT_POINT = 36,
	CUT_CAMERA_AT_CAR = 37,
	CUT_CAMERA_AT_CHAR = 38,
	CUT_CAMERA_AT_PLAYER = 39,
	CUT_RESTORE_CAMERA = 40,
	CUT_RESTORE_CAMERA_JUMPCUT = 41,
	CUT_WIDESCREEN = 42,
	CUT_CAMERA_BEHIND_PLAYER = 43,
	CUT_SHAKE_CAMERA = 44,
	CUT_CAMERA_INTERPOLATION = 45,
	CUT_CAMERA_ZOOM = 46,
	CUT_PLAYER_CONTROL = 47,
	CUT_SHAKE_PAD = 48,
	CUT_GIVE_WEAPON = 49,
	CUT_CURRENT_WEAPON = 50,
	CUT_PLAYER_AMMO = 51,
	CUT_START_CREDITS = 52,
	CUT_STOP_CREDITS = 53,
	CUT_LOAD_END_TUNE = 54,
	CUT_PLAY_END_TUNE = 55,
	CUT_STOP_END_TUNE = 56,
	CUT_NEAR_CLIP = 57,
	CUT_REMOVE_WEAPONS = 58,
	CUT_PLAYER_HEALTH = 59,
	CUT_PLAYER_ARMOUR = 60,
	CUT_ADD_AMMO = 61,
	CUT_CAR_PROOFS = 62,
	CUT_CAR_FLAG = 63,
	CUT_CAR_HEALTH = 64,
	CUT_CARS_DAMAGEABLE = 65,
	CUT_RADIO_CHANNEL = 66,
	CUT_MUSIC_FADE = 67,
	CUT_RUBBISH = 68,
	CUT_CAMERA_IN_FRONT = 69,
	CUT_APPLY_BRAKES = 70,
	CUT_SCRIPT_FIRE_AUDIO = 71,
	CUT_NEVER_TIRED = 72,
	CUT_GET_OUT_OF_JAIL_FREE = 73,
	CUT_FREE_HEALTH_CARE = 74,
	CUT_MISSION_PASSED_TUNE = 75,
	CUT_CAR_FIXED = 76,
	CUT_PLAYER_COORDINATES = 77,
	CUT_PLAYER_HEADING = 78,
	CUT_PLAYER_GOTO = 79,
	CUT_RC_GIVEN = 80,
	CUT_RC_ENDED = 81,
	CUT_RC_HIT = 82,
	CUT_LOAD_MISSION_TEXT = 83,
	CUT_CELLPHONE = 84,
	CUT_MISSION_CONTACT = 85,
	CUT_ATTACH_CHAR_TO_OBJECT = 86,
	CUT_DETACH_CHAR_FROM_CAR = 87,
	CUT_ARENA_CAR = 88,
	CUT_HOTRING_RESULT = 89,
	CUT_DRUNKENNESS = 90,
	CUT_DRUNK_INPUT_DELAY = 91,
	CUT_PLAYER_VISIBLE = 92,
	CUT_RADAR = 93,
	CUT_IN_STADIUM = 94,
	CUT_OVERRIDE_RESTART = 95,
	CUT_CANCEL_OVERRIDE_RESTART = 96,
	CUT_FORCE_RAIN = 97,
	CUT_CAMERA_OVERLAY = 98,
	CUT_FLASH_HUD = 99,
	CUT_ANNOUNCEMENT = 100,
	CUT_DRIVEBY_WEAPON = 101,
	CUT_FREEZE_CHAR = 102,
	CUT_CHAR_DROWNS = 103,
	CUT_SHUT_PLAYER_UP = 104,
	CUT_PLAYER_MOOD = 105,
	CUT_LOAD_UNCOMPRESSED_ANIM = 106,
	CUT_CUTSCENE_ANIM_LOOP = 107,
	CUT_CUTSCENE_SHADOWS_OFF = 108,
	CUT_CUTSCENE_BONE = 109,
	CUT_CUTSCENE_COMPONENT = 110,
	CUT_CUTSCENE_VEHICLE = 111,
	CUT_BIG_GUN_FLASH = 112,
	CUT_CUTSCENE_PROP_113 = 113,
	CUT_ATTACH_CHAR_TO_CAR = 114,
	CUT_CRIME_REPORTED = 130,
	CUT_DESTROY_PROJECTILES = 131,
	CUT_CAR_FLAGS_ALL = 140,
	CUT_ISLAND_ANNOUNCEMENT = 150,
	CUT_RESTART_CRITICAL_MISSION = 151,
	CUT_TURN_PLAYER_TO_CHAR = 152,
	CUT_PLAYER_LOOK_AT_CHAR = 153,
	CUT_STOP_PLAYER_LOOKING = 154,
	CUT_PLAYER_CONTROL_CAMERA = 155,
	CUT_CAR_POSED = 160,
	CUT_CAR_EXPLODED = 161,
	CUT_BOAT_FOAM = 162,
	CUT_OWN_PICKUP = 163,	// a pickup the host's script made for the guest alone (a, id, id2: its type, model, ammo)
	CUT_LIGHTNING = 180,
	CUT_LIGHTNING_END = 181,
	CUT_GARAGE_CAMERA_MASK = 200,
	CUT_GARAGE_CAMERA_BEHIND = 201,
	CUT_BIKE_KNOCK_RIDER = 202
};
// CarFlag: CutEv.a of CUT_CAR_FLAG, the car flag a script sets on the car the guest drives
enum CarFlag {
	CARFLAG_STRONG = 0,
	CARFLAG_WATERTIGHT = 1,
	CARFLAG_UPSIDEDOWN_NOT_DAMAGED = 2,
	CARFLAG_CRAIGS_CAR_STRONGER = 3,
	CARFLAG_NO_RESPRAY = 4,
	CARFLAG_TYRE_BURST = 5,
	CARFLAG_TYRES_DONT_BURST = 6,
	CARFLAG_FROZEN = 7,
	CARFLAG_HEAVY = 8,
	CARFLAG_ANCHORED = 9,
	CARFLAG_FORWARD_SPEED = 10,
	CARFLAG_HELI_STABILISER = 11,
	CARFLAG_DISARM_BOMB = 12,
	CARFLAG_FROZEN_NO_COLLISION = 13
};
// CutEv.a of CUT_CAR_PROOFS: bit per proof
enum { CARPROOF_BULLET = 1, CARPROOF_FIRE = 2, CARPROOF_EXPLOSION = 4, CARPROOF_COLLISION = 8, CARPROOF_MELEE = 16 };
// WIRE END

// Sender: a queue of unacknowledged events, oldest first; every state packet carries COOP_EVENTS_PER_PACKET of them, going round the
// queue (cursor) until the other side's ack passes them: sending only the oldest few every packet would deliver that many per round trip, and a
// stream of 90 a second under 120 ms lag would overflow the queue. Receiver: ackIn is the highest seq applied in order; events that arrive ahead of
// a gap wait in the window and go the moment the missing one comes round again. The counters are never reset within a game:
// the packet's base tells the receiver when the sender has dropped what it waits for.
struct EventChannel {
	CoopEvent queue[COOP_EVENT_QUEUE];
	uint32 sentAt[COOP_EVENT_QUEUE];	// when each queued one last went out (0: not yet): no resend within a round trip of it
	uint8 sends[COOP_EVENT_QUEUE];	// how often it went, up to 2: the second time is in the next packet with room, not a round trip later
	int count, cursor;	// queued; the next entry to send
	uint32 seq;	// my events numbered so far
	CoopEvent window[COOP_EVENT_QUEUE];	// received ahead of a gap, by seq % COOP_EVENT_QUEUE (seq 0 = empty)
	uint32 ackIn;	// the other side's events applied here in order

	void Reset(bool queueToo);	// a new link or a restarted peer: what was waited for is gone (queueToo: mine for its old world too)
	uint32 Queue(CoopEvent &e, uint32 now);	// numbers and keeps it; returns the seq of the oldest it dropped to make room, 0 if none
	// the next ones to send, at most `most` (and COOP_EVENTS_PER_PACKET), round the queue (holdMs: a test's in-flight delay, only older ones
	// go; gapMs: one sent less than that ago is passed over, its ack may be on the way,
	// unless it went once only and there is room); a packet that sends fewer than it filled puts cursor back and fills again
	int Fill(CoopEvent *out, uint32 now, int32 holdMs, int most = COOP_EVENTS_PER_PACKET, int32 gapMs = 0);
	void Sent(const CoopEvent *out, int n, uint32 now);	// those Fill gave went out in a packet
	uint32 Base(void) const { return seq - count; }	// what I no longer hold (dropped or acknowledged)
	void Acked(uint32 ack);	// the other side has applied up to ack: those go
	// the other side's packet: its base (it no longer holds below), its events; apply gets each new one once, in order. Returns how
	// many were given up as lost (the sender dropped them past its queue); discard: acknowledged without applying
	int Receive(uint32 peerBase, const CoopEvent *ev, int n, bool discard, void (*apply)(const CoopEvent &, void *), void *ctx);
};

// ---------------------------------------------------------------- the packet head, the handshake and the tagged blocks (docs/WIRE.md)
// Every packet starts with CoopWireHead; the state packet follows it with CoopHandshake. Both layouts are frozen for good: a build of
// any protocol reads them from any other before it knows the rest of the packet's layout. What two builds must share to link at all is
// the version (the game, its data files, the session key); the protocol and the features are agreed (CoopProtocolAgree), and data a
// build may lack travels as tagged blocks after the state packet's events, which a receiver that does not know the tag skips.
// WIRE BEGIN
struct CoopWireHead {
	uint32 magic;
	uint32 version;	// MyVersion: the game, its data files and the session key; a packet with another is refused
	uint8 sender;	// the sending player's id (COOP_PLAYER_*): a packet that does not come from the other side's role is dropped
	uint8 hello;	// the state packet: 1 while its sender is not linked yet; 0 in every other packet
	uint16 protocol;	// the sender's protocol (COOP_PROTOCOL)
};
struct CoopHandshake {
	uint16 protocolMin;	// the oldest protocol the sender still speaks (COOP_PROTOCOL_MIN)
	uint16 pad;
	uint32 features;	// COOP_FEAT_* the sender sends and understands; both sides use what both have
};
enum {	// CoopWireHead.sender: the host is player 0, its guest player 1 (more players would take the next ids)
	COOP_PLAYER_HOST = 0,
	COOP_PLAYER_GUEST = 1
};
// a tagged block: its payload (len bytes, at most COOP_BLOCK_MAX) follows
struct CoopBlockHead {
	uint8 tag, len;
};
#define COOP_BLOCK_MAX 255
// block tags and feature bits by owner: the core's own (coop_packets.h, outside the WIRE regions) below these, other plugins' from them
#define COOP_BLOCK_TAG_PLUGIN 128	// tags 128-255
#define COOP_FEAT_PLUGIN_SHIFT 16	// feature bits 16-31
// event kinds: EV_* above are understood by every build of a protocol; optional ones go from COOP_EV_OPTIONAL (sent only when their
// feature is common), other plugins' from COOP_EV_PLUGIN; a receiver skips an optional kind it does not know
#define COOP_EV_OPTIONAL 64
#define COOP_EV_PLUGIN 128
// WIRE END

// the two builds can talk: each speaks the other's protocol (theirs at least my minimum, mine at least theirs); *common is the protocol
// both use, the older of the two
bool CoopProtocolAgree(uint16 mine, uint16 mineMin, uint16 theirs, uint16 theirsMin, uint16 *common);
// the packet comes from the other side's role: a host takes only its guest's, a guest only its host's
inline bool CoopFromPeer(const CoopWireHead &head, bool isHost) { return head.sender == (isHost ? COOP_PLAYER_GUEST : COOP_PLAYER_HOST); }
// the head of a packet of n bytes (false: too short to carry one; a bad packet)
bool CoopReadHead(const uint8 *buf, int n, CoopWireHead *head);
// ... and the state packet's handshake after it (false: too short)
bool CoopReadHandshake(const uint8 *buf, int n, CoopHandshake *shake);
// a block appended at *len of a packet of cap bytes; false (nothing written) when it does not fit or is over COOP_BLOCK_MAX
bool CoopBlockAdd(uint8 *buf, int cap, int *len, uint8 tag, const void *data, int bytes);
// the blocks of n bytes: -1 when they do not exactly fill them (a block's length past the end, a head cut off), and then none is given;
// else each block in order to fn (tag, payload, its length; nil: only checked) and their count
int CoopBlocksEach(const uint8 *buf, int n, void (*fn)(uint8 tag, const uint8 *data, int len, void *ctx), void *ctx);
// a block's payload into the receiver's struct of size bytes: a shorter one (an older sender) leaves the rest 0, a longer one (a newer
// sender that added fields at its end) is cut to what this build knows
void CoopBlockCopy(void *dst, int size, const uint8 *data, int len);

// ---------------------------------------------------------------- order and lives
// a later than b on a wrapping clock or counter (never a > b: the uint32 wraps)
inline bool
CoopNewer(uint32 a, uint32 b)
{
	return (int32)(a - b) > 0;
}
// made in an earlier life than current (the count wraps at 256)
inline bool
CoopPastLife(uint8 life, uint8 current)
{
	return (int8)(life - current) < 0;
}

// ---------------------------------------------------------------- the shared wallet
// The host's balance is the one wallet. The guest's game changes its own money locally (pickups, shops); it sends a running total of those
// changes (moneyGiven) in a count started at GuestEnter (moneyEpoch: the guest's clock then, so a later count has a later id). The host
// applies the difference and echoes what it has applied. A count newer than any it has seen started at 0 there: its whole total is applied
// (adopted without it, a pickup the guest took before the host saw the new count was lost: tools/nettest); a count the host has seen
// before, met again after the host forgot it (a load, a lost link), is only adopted (a host that loaded took the whole old total off its
// wallet). The guest shows the host's balance plus what the host has not applied of its count yet: a pickup counts at once, nothing twice.
struct WalletHost { uint32 epoch; int32 given; uint32 newest; };	// newest: the latest count ever seen (kept through the host's resets)
int32 WalletHostTake(WalletHost &w, uint32 epoch, int32 given);	// host: the guest's packet; returns what to add to the balance
// host: the balance after the guest's change d. Both games check a purchase against their own view of the one balance, so both players can
// spend the same money inside one round trip: what the balance cannot cover is owed and taken from the next money it gets, never let off
int32 WalletApply(int32 balance, int32 d, int32 &owed);
// guest: what its HUD shows
inline int32 WalletGuestShow(int32 hostBalance, uint32 ackEpoch, int32 ackGiven, uint32 myEpoch, int32 myDelta) {
	return hostBalance + (ackEpoch == myEpoch ? myDelta - ackGiven : myDelta);	// the host's ack counts only for this count
}
