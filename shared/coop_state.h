// The co-op state: the mirror types (what the guest keeps of the host's peds, cars and objects) and the host, guest and link structs.
// Included by coop_internal.h only; new state goes to the side that writes it (AGENTS.md, State).
#pragma once

// size (a power of two) of the tables indexed by pool slot: limit adjusters raise the pools far past the original's 140 peds and 450
// objects
#define COOP_POOL_SLOTS 4096
// the same for objects alone, which they raise to 20000: two slots that shared an entry sent the knocked over lamp posts again with every list
#define COOP_OBJECT_SLOTS 32768
// deadSince: an owned ped dead since (given back after 3 s). noOwnUntil: not requested again before (the host refused it; the guest's hits
// on it, applied locally while the request was open, never reached the host). listOwner 2: the host's list says it is never granted (a mission entity, a
// player's). owned: this guest simulates it; wasGranted: the host's list confirmed it once (a later 0 is a take-back, not a refusal); autoOwned: which rule
// took it (1 the police, 2 in my car's path) and gives it back; 0 a test hook (ownership); the list's pose is not applied, its state goes to the host
struct MirrorPed {
	int32 id;
	CPed *ped;
	int32 pedRef;	// its handle, made with it: ValidateMirrors drops a ped whose slot another ped took
	uint32 seen;
	uint8 seenSeq, staleSeq;
	uint32 ranOverAt;
	uint8 killer, killWeapon;	// an owned one's last damage here: whose (1 mine, 2 not), with what (eWeaponType)
	uint32 hostNearerSince;
	int16 playA, playB;
	bool entering, exiting;
	bool leavesOpen;	// the host's ped gets out without shutting the door (the last list that had it seated)
	uint32 stageStart;
	int32 enterVeh;
	bool enterDriver;	// ... for its wheel
	int8 enterDoor;
	uint32 doorUntil, seatSince;
	int weapon;
	uint32 reseat;
	uint16 lastSound;
	uint8 shotsSeen;
	bool shotsKnown;
	bool owned, wasGranted;
	uint8 autoOwned, listOwner;
	uint32 ownAt, giveBackUntil, noOwnUntil, deadSince;
	CVector listPos;
	bool taskTaken;
	uint32 taskSent;
	// walking/running on foot: followed every frame along the host's track (TrackRunningCopies), not pulled toward each list as it lands.
	// trackPos where the list had it, trackVel its ground velocity (m/ms), trackAt the local time that position holds for, trackOfs where
	// the copy was against that track when the list came (decays to nothing: no jump), trackLast the frame it was last moved
	bool tracking;
	CVector trackPos, trackVel, trackOfs;
	uint32 trackAt, trackLast;
};

// hist/histAt: where the host had it at its own clock (the list's sentMs), oldest first: a moving one (the range's targets) is played back
// along that path COOP_WORLD_PLAYBACK ms behind (PlayedPos), so it moves as smoothly as on the host and is drawn and hit at the same place;
// shotAt: my own bullet broke it here (a target), the host's "still standing" is ignored for 1.5 s; carrierRef: the vehicle it hangs under
// (host flag 64), 0 none; from/to: the pose it glides between (a door swung by the script arrives at 4 Hz: snapped, it stepped)
struct MirrorObj {
	int32 id;
	CObject *obj;
	uint32 seen;
	CVector pos;
	bool ours;
	CVector fromPos, toPos;
	float fromMat[9], toMat[9];
	uint32 moveAt, moveFor;
	int32 carrierRef;
	CVector hist[8];
	uint32 histAt[8];
	uint8 histN;
	uint32 shotAt;
	int32 objRef;
};

// a car drawn from the other side's states: where it was last drawn, so the next frame carries on from there (SteadyPlacing)
struct PlacedPath
{
	int32 veh;	// pool handle of the car, 0 none
	CVector pos;	// where it was drawn
	CVector fwd, up;	// and how it was turned
	uint32 at;	// when (NowMs), 0 never
};

// drawnLow: last said near the guest, drawn faded or hidden (bit 0) / not drawn at all (bit 1)
// lean: a bike's last lean from the host (audit: what the guest drew against it)
// lastTouch: my car last touched it (a traffic car owned by rule 3 goes back 2 s after); hist: the list's last samples by this clock
// (COOP_PASTRIDE: a passenger's world drawn in the past from them)
// localUntil: hit by the guest's own car, its own physics here until then; kine: the pose the placing gave it this frame, put back after
// the world step
// posHeld: PlaceHostCar put it where the state packet says, the glide leaves it alone until the next list
struct MirrorVeh {
	int32 id;
	CVehicle *veh;
	int32 vehRef;	// its handle, made with it: ValidateMirrors drops a car whose slot another car took
	int model;
	uint32 seen;
	uint8 seenSeq, staleSeq;
	CPed *occ[COOP_VEH_SEATS];
	uint16 occLine[COOP_VEH_SEATS];	// the line each seat's ped had in the last list, plus one (0 none): said once however many lists carry it
	CVector pos, speed, turn;
	float mat[9];
	uint32 posTime;
	bool posHeld;
	bool hornHeld;
	uint32 hornTime;
	bool cannon, guestGunner, hostDrives;
	uint32 localUntil;
	float kine[12];
	bool kineSet;
	uint32 contactMs;
	bool owned, wasGranted;
	uint8 autoOwned, listOwner, mission;
	uint32 ownAt, giveBackUntil, lastTouch, noOwnUntil;
	struct { uint32 t; float pos[3], mat[9]; } hist[16];
	int histN;
	uint32 hostNearerSince;
	float lean;
	uint8 drawnLow;
	float lightX, lightY, lightOn;	// a police heli's searchlight in the host's last list: where it points, how bright (0..1)
	uint8 ropes;	// a bit for each rope that hangs from the host's heli
};

// host, SendWorld: what an object (by pool slot) was last sent to the guest as: the partial list carries only what differs
struct WorldSent {
	bool used;
	int16 model, flags;
	float mat[9], pos[3];
	uint32 at;
};
// a car's look (SendDamage, SendOwnedDamage) and a breakable (SendBreakables), by pool slot, as last sent: the partial lists carry only what
// differs. again: one more send is due, in case that one was lost; at 0: not sent, or out of the list since
struct DmgSent {
	NpcDmg d;
	uint32 at;
	bool again;
};
struct BrkSent {
	BrkEntry e;
	uint32 at;
	bool again;
};
// guest, HandlePickPacket: a pickup this game's player collected (not put back while the host still lists it, until then)
// host, SeatShot: a seated ped (handle) whose shots go as one event at most every 150 ms: the last one's time, the shots since
struct SeatShotHeld {
	int32 ped;
	uint32 at;
	uint8 n;
};
struct PickGone {
	CVector pos;
	int16 model;
	uint32 until;
};

struct BrkApplied { int32 ref; int16 model; CVector key; uint32 seen; };	// guest: map objects it shows in the host's state

// how old a packet's positions are: half the round trip plus this packet's delay over the quickest one of the last 5-10 s (the sender's
// clock offset cancels), at most 500 ms. The quickest is the lower of two 5 s buckets, this one's and the last one's (a reset every 10 s
// read the age of the packets just after it from a single packet). One per packet stream; reset with the link (zeroed: empty)
struct PacketAge {
	int32 minD, prevD;	// the lowest delay of this bucket and of the last
	uint32 minAt;	// when this bucket began (0: empty)
};

// a player's seat claim as last logged (the state packet's guestVeh, guestSeat, exiting, claimVeh, claimDriver; -2: none logged yet)
struct SeatClaimSeen {
	int veh = -2, seat = -2, exiting = -2, claimVeh = -2, driver = -2;
	// whether this claim differs from the last one logged; it becomes the last one
	bool
	Changed(int v, int s, int e, int c, int d)
	{
		if(v == veh && s == seat && e == exiting && c == claimVeh && d == driver) return false;
		veh = v;
		seat = s;
		exiting = e;
		claimVeh = c;
		driver = d;
		return true;
	}
};

// the NPC list's static parts (NpcPedStat, NpcVehStat) per entity: the host's as last sent, the guest's as last received
struct NpcStatSent
{
	int32 id;	// the entity it is of
	uint32 changedAt, sentAt;
	bool have;	// sent (id names it)
	uint8 seq;	// bumped at each change (NPC_STAT_SEQ_MASK)
	uint8 bytes[sizeof(NpcVehStat)];	// the part as last sent
};
struct NpcStatGot
{
	int32 id;	// the entity it is of
	bool have;	// received (id names it)
	uint8 seq;
	uint8 bytes[sizeof(NpcVehStat)];
};
static_assert(sizeof(NpcPedStat) <= sizeof(NpcVehStat), "NpcStatSent holds either part");

// Who owns what. The host runs the world and the guest's stand-ins, the guest keeps the mirrors. New state goes to the side that writes it, or stays a plain
// static when both sides do.
struct CoopHost {
	// a guest joined by the invite code: the code's key became this link's (TakesInviteKey); the host's own is given back when it ends
	char keyBeforeInvite[32];
	bool inviteKeyTaken;
	// (the engine remembers 20 collected: NUMCOLLECTEDPICKUPS; 32 divides the uint8 count's wrap)
	// pickups the guest took (HAS_PICKUP_BEEN_COLLECTED ids): their info help goes to the guest
	uint32 guestPickups[32]; uint8 guestPickupAt;
	char hostPicked[8], guestPicked[8];	// the outfit each player last took from a clothes pickup (PickedOutfit)
	// a clothes pickup's outfit change running in this script: 1 the host took it, 2 the guest (CCoop::ClothesFor)
	void *clothesScript, *clothesText; uint8 clothesBy;
	bool ownFade;	// the host's screen fades for its own outfit change: the guest's screen does not follow
	struct { char key[8]; int16 n1, n2; uint32 start, time; } garageMsg;	// a garage message for the guest customer (TextEntry kind 3)
	// a line for the guest alone while this game's own line holds the text slot (a race's place, one for each player)
	struct { const wchar *text; uint32 start, time; uint16 flag; } guestNow;
	uint32 projGhostMs;	// when the guest's projectile list last arrived
	// copies of the guest's projectiles in flight, by the guest's slot (visual only; the explosion is its own event)
	CObject *projGhost[NUM_PROJECTILES];
	int32 projGhostRef[NUM_PROJECTILES];	// their handles (Ghost: a freed slot made again holds another object)
	uint8 gunShotsSeen;	// the guest's gunShots last acted on
	int32 gunShotsVeh;	// the car gunShotsSeen was last brought up to date in (another car: a press made elsewhere is spent)
	// GuestBlastBegin: an explosion of the guest's is being applied (its avatar and car copy are left alone: the guest's own game took it)
	bool guestBlast;
	// something on the host moved the copy of the guest's car (a garage, a respawn, a script): the list says so for 2 s (vflags 16)
	uint32 guestCarWarpAt;
	CVector guestCarWarpPos, guestCarWarpGuestPos;	// PlaceGuestCar: where that warp put the copy, and where the guest's car then was
	// the script's IS_PLAYER_DEAD / HAS_PLAYER_BEEN_ARRESTED stay true this long after the guest's death or arrest
	uint32 guestWastedUntil, guestBustedUntil;
	uint32 bustSeq;	// arrests of the guest so far
	uint32 killSeq;	// deaths of the guest's avatar so far
	int32 guestMoneyGiven;	// running total of the guest's local money changes applied to the shared wallet (echoed back as the ack)
	uint32 guestMoneyEpoch;	// the guest's count this total belongs to (CoopPacket.moneyEpoch)
	// the latest count ever seen (WalletHost.newest; never reset: a newer count started at 0 and is applied whole)
	uint32 guestMoneyNewest;
	int32 guestMoneyOwed;	// spending the balance could not cover (WalletApply): taken from the next money in; kept through a lost link
	float guestCarDmg;	// running total of weapon/explosion damage to the host's copy of the guest's car (CoopPacket.dmgToGuestCar)
	int32 guestCarDmgVeh;	// the car that total is for: it restarts when the guest's car changes
	// an event from a past life of the guest is being applied (ApplyEvent; held contacts carry it): its damage, nobody's crime
	bool oldLifeEvent;
	uint8 guestPadMask;	// the guest's own CPad lock bits, swapped in while one of its garages runs
	// a hidden second player at the guest's position that police and pedestrians see; never in the world, never processed
	CPlayerPed *sensor;
	// the weapon the stand-in was last given; -1 none (per stand-in: after a load while linked the new one has no weapon until the guest
	// switches)
	int sensorWeapon = -1;
	// no second arrest of the guest while its BUSTED flow runs (10 s), whichever side arrested it (kept across a relink: a guest still in
	// its fade would be arrested twice)
	uint32 bustQuietUntil;
	// side missions (coop_standin.cpp): the job the host's script runs and whose it is. The script owns it, so a relink keeps all of it
	// (StandinLinkLost hands a guest's job to the host); CCoop::Init clears the number and the second job's at a new or loaded game
	int sideNum;
	bool sideOwnerGuest, sideKeyByGuest, inSide, sideAsGuest, garageForGuest;
	int16 sideMask;
	// a script section a game runs once for each player (III: the Turismo race): the command running now is this player's (1 host, 2 guest),
	// its markers and blips too
	int8 drawOwner;
	int32 *sideCarVar;	// the script variable STORE_CAR_PLAYER_IS_IN wrote: the owner's car
	// odd jobs (VC 79-96: races, arenas, heli checkpoints, RC toys, ice cream, pizza...): plain mission scripts on "the player" (either player's
	// locates count, RunPlayerCheck); the game runs some of their commands its own way for the second player (GameOddJobCommand)
	void *oddJob;
	bool oddJobByGuest;
	bool sideTexts;	// the guest's own taxi job's message queues are in for this command (SwapGuestTexts)
	// a second taxi job (coop_standin.cpp): its copy of the taxi's globals, clean-up list, timer and side-mission state
	struct {
		int num;
		bool ownerGuest;
		int32 *carVar;
		bool hold;
		int16 mask;
		int32 vars[ARRAY_SIZE(taxiGlobals)];
		CMissionCleanup cleanup;
		COnscreenTimer timer;
		int32 storedCar;	// GameSwapStoredCar
		bool storedTraffic;
	} side2;
	bool sideSwapped;	// the second job's context is in the real place now
	// per garage, who it serves: 0 host, 1 guest. Kept while that player's controls are under the garage lock (the garage sets
	// PLAYERCONTROL_GARAGE when it starts working and clears it when done: the same side must see both), decided afresh otherwise (a
	// mission garage idles closed, a Pay 'n' Spray open)
	int8 garageCustomer[NUM_GARAGES];
	bool applyingHit;	// a guest hit is being applied right now
	char frenzyKey[9];	// GXT key of the frenzy's start text
	int32 guestKills, guestHeadshots, guestPedKills[NUM_PEDTYPES];	// what the guest's hits killed this session
	uint32 saveSeq;	// game saves so far
	uint32 guestBustedSeen;	// the guest's own arrests (by cops it owns) handled
	int guestCurVeh = -1, guestCurSeat;	// vehicle handle and seat the guest avatar occupies
	uint32 guestEnterTime;
	int blockedVeh = -1;	// guest was just pulled out of this one, don't seat it again
	int evictVeh = -1;
	uint32 evictSeq;
	uint32 peerCutAck, peerCutSession;	// cutscene events the guest acknowledged
	uint32 guestAdrenalineUntil;	// the guest's adrenaline slows the shared world
	// an entity the guest simulates (ownership): the host places it from the guest's state at the shown moment, its own AI and physics off
	struct OwnedEnt {
		int32 id; bool isVeh; uint8 seq; uint32 since, lastState;
		MirrorPed pm;	// anim bookkeeping for a ped (pm.ped is the host's real ped)
		CVehicle *veh; uint8 savedStatus, savedMission;
		// the guest's samples, by this side's clock (validAt)
		struct { uint32 t; float pos[3], heading, mat[9], sp[3], tn[3]; } ring[8]; int ringN;
		NpcPed np; NpcVeh nv; bool haveState;
		// what the ped was doing when granted (sent to the guest), and as the guest last had it (taken up at the release)
		PedTask grantTask, task; uint32 taskSent;
		CVector grantPos;
		bool seatedHere;	// a ped the guest's state put at the wheel of a car it does not own (ApplyOwnedPed): the car starts at its release
		uint8 styleSaid;	// the driving style of this car the log last told
		uint32 styleSaidAt;	// and when (0: not yet)
	} owned[COOP_MAX_OWNED];
	int numOwned;
	CoopHostGame game;	// what only this game has (coop_game.h)
	struct { int32 id; uint8 isVeh, byHost; uint32 until; } ownCool[16];	// no transfer back and forth within 2 s (thrash)
	uint8 ownSeq;
	// the guest's car's contacts waiting for the moment its copy here is shown at (ApplyContacts; atLocal: the event's time on this clock)
	struct { EvContact c; uint32 atLocal, arrived; bool oldLife; int32 veh; } contacts[16];
	int numContacts;
	struct {	// reset at every link start and when the guest restarts (ResetLink): what was compared with the last guest's state
		bool joinerEventsSent;	// SendCut: GameJoinerEvents ran for this guest
		uint32 cutSentSeq;	// SendCut: the last script event sent to this guest (between two full sends only later ones go)
		bool listsWait;	// HostLinkedFrame: the periodic lists of the last frame have not gone (it had no world step)
		PacketAge ownAge;	// HandleOwnPacket
		// the newest owned-state packet's send time: an older one (reordered) would pair the wrong samples in the ring
		uint32 ownSentLast; bool ownSentKnown;
		CVector markerLast; bool wasOnMission;	// UpdateMarkerHold: a jump from the last guest's spot read as a teleport
		// UpdateMarkerHold: the guest stands where a mission ended or it was teleported, and where (CCoop::GuestMarkerHeld)
		bool markerHold; CVector markerHoldAt;
		bool guestWasDead;	// UpdateSensor
		// the guest's life count from its packets, and the next one expected at once when the host busts it (GuestEventFromPastLife)
		uint8 guestLife, guestLifeMin; uint32 guestLifeMinAt;
		// a mission's UNDRESS_CHAR the guest replays: its outfit until its packets say so (RemoteOutfit; the cutscene's CSPLAY is asked
		// before they do)
		char guestOutfit[8]; uint32 guestOutfitAt;
		int32 fightPed; uint32 fightAt;	// the ped the guest last hit or was hit by, and when (CCoop::LeaderTarget: its followers go for it)
		// the avatar killed outright here (per link: a new world's avatar death must not count as the old one's)
		bool avatarWasDead;
		// PassBegin: 1 + the guest's area while the pass ran in another area than this game's (its log line once per change), 0 the same
		uint8 passArea;
		int lastH, lastG; bool wasSame;	// ShareWanted
		uint32 crimeReportAt[32];	// GuestCrimeReport: when each crime type of the guest's last went to its police scanner
		struct { void *s; uint8 key; } wantedAsk;	// ScriptWantedLevel: the script and answer of its last log line (one line per change)
		uint8 heliByGuest;	// bit per CHeli::pHelis slot: shot down by the guest's rocket (HeliCulprit)
		uint32 lawCarTime;	// the guest's CCarCtrl::LastTimeLawEnforcerCreated, swapped in for the second pass
		// PlaceGuestCar: the car the guest got out of (handle, 0 none), placed from the guest's states until the shown moment passes its
		// exit
		int32 exitCarRef;
		uint32 seatDropSince;	// HostGuestVehicle: one packet without the guest's seat (a blip, not an exit)
		uint32 staleSeatSince;	// HealStaleSeat: the guest on foot, its avatar still in a vehicle since
		// HostGuestVehicle: the guest sat where the host's own ped is still being pulled out (its drag waits, 2 s at most)
		uint32 jackWaitSince;
		int guestHornLast, guestRadioLast;	// audit: the guest car's horn timer and radio, on change
		// Side2Frame: each player's side-mission key last frame (0 host, 1 guest; a second job starts on its release), kept every frame
		// (a key held when the second job ended must not start another)
		bool side2Key[2];
		void *shopVisit;	// RunShopCommand: the shop script the guest is in (stepped on its marker), nil none
		bool ownBars;	// ScriptBars: the letterbox on now is the host's alone (its shop visit, its stunt jump)
		void *saveVisit;	// SavePointCheck: the save point's script the host is in, till that script asks for its pickup again; nil none
		// RunPlayerCheck: the player checks that passed for the guest alone lately (their audit line once each)
		struct { void *s; uint32 ip; } guestCheck[16]; int guestCheckNext;
		// RunPlayerCheck: the script whose player check passed last, the frame, and whether the guest passed it (RunKindCheck asks that
		// player)
		struct { void *s; uint32 frame; bool guest; } checkSubject;
		// RunPairCheck: a mission's in-car and area checks asked of one player. only: the next check of s at ip asks that player (1 host, 2
		// guest); mask: who passed the check at ip (1 host, 2 guest, 3 both; the next check within 64 bytes asks only them), area: that
		// check was an area check; said: its log line's throttle
		struct { void *s; uint32 frame, ip; uint8 only, mask; bool area; void *focus; uint32 said; } pairCheck;
		// SubjectOnly: who passed a check (mask), in which block (ip of its check; target: where its GOTO_IF_FALSE jumps, 0 not reached
		// yet): the checks inside its then-branch ask only them
		struct { void *s, *focus; uint32 frame, ip, target; uint8 mask; } subj[6]; int subjN;
		// RunKindCheck's audit line, once for each check, player asked and answer
		struct { uint32 ip; uint8 key; } kindSaid[16]; int kindSaidNext;
		// ShopMarkerWatch: when each shop near a player last drew its marker, the last check it failed, and whether its absence was logged
		struct { void *s; uint32 markerAt, missIp; bool gone; } shopMark[8];
		bool shopsCopied;	// the shops took their copies of the shared globals on this link (GameShopCommand)
		uint32 warpOutSent;	// ScriptWarpsFromCar: the last time the guest was told to get out of its car (the script asks every frame)
		// SideFarePicked: the taxi's last fares (ped handle, when taken), not taken again for two minutes
		struct { int32 ped; uint32 at; } recentFares[8];
		// GuestCrossJustDown: the frame last asked, the guest's cross then, and this frame's answer
		uint32 crossFrame; bool crossWas, crossJust;
		// GuestAmmo: the guest's weapon slots as its packets bring them (one slot a packet)
		int32 ammo[COOP_WEAPON_SLOTS]; uint8 ammoType[COOP_WEAPON_SLOTS]; bool ammoKnown;
		uint32 weaponsTakenUntil;	// GuestWeaponsTaken: till then its slots read empty (its packets still bring what it had)
		uint8 textRoundOut;	// SendText: the round of the text list sent in several parts
		uint32 textKeyOut;	// SendText: the texts last sent (their ids), so one that comes or goes between the full sends goes at once
		// ScriptDriverSeatHeld: the car (handle, 0 none) a script's driver order sent the host's player into as passenger, the guest at its
		// wheel
		int32 scriptPassVeh;
		uint32 scriptJackSaid;	// ScriptPedJacksAvatar: its log line's throttle
		// audit, OwnRelease: a car given back (handle, when, where): its move in the 2 s after is logged (OwnFrame; a snap back onto its
		// road)
		struct { int32 ref; uint32 at; CVector pos; } released;
		// DeckWatch: mission peds standing on a vehicle (handles) and when last seen on it (they can fall through a boat's deck)
		struct { int32 ped, veh; uint32 at; } deck[8];
		uint32 deckSkipSaid;	// SkipPedHit: its "a ped on the guest car's deck" line's throttle
		// DeckWatch: mission peds walking to the guest's car, where each last moved and since when
		struct { int32 ped; CVector pos; uint32 since; bool said; } seekWatch[4];
		bool guestHornOn;	// audit: the guest's horn as last logged (HostLinkedFrame)
		SeatClaimSeen guestClaimSeen;	// HostGuestVehicle: the guest's seat claim as last logged ("guest says")
		// the guest's own taxi job's messages: one queue for both held one player's lines back or lost them while the other's showed
		// (SwapGuestTexts)
		tMessage guestBrief[ARRAY_SIZE(CMessages::BriefMessages)];
		tBigMessage guestBig[NUMBIGMESSAGES];
		struct {
			wchar text[256];
			uint32 at, seq;
			bool quick;
		} guestHelp;	// its help text, at 0 none (CCoop::GuestHelp)
		CoopListGate textHeaderGate;	// SendText: the counters and the clock
		CoopClockWatch textClock;
		uint32 dmgListAt, brkListAt;	// when either list last went, full or partial
		CoopListGate pickGate, fxGate, editGate;	// the lists that go whole on a change
		// each pickup and effect (by array entry) as last looked at, and the changes near a player so far (the gates' keys)
		uint32 pickSig[NUMPICKUPS], fxSig[MAX_PARTICLEOBJECTS];
		uint32 pickChanges, fxChanges;
		uint32 worldKeyFires, worldFiresAt;
		bool worldFiresKnown;
		SeatShotHeld seatShots[8];	// SeatShot: seated peds' shots held back (150 ms a ped), a ring
		int seatShotNext;	// the ring's next entry
		// PlaceGuestCar: where it last put the copy of the guest's car and when (a move by something else since is a host warp)
		PlacedPath guestCarPath;	// the copy of the guest's car as it was last drawn (SteadyPlacing)
		CVector guestCarPlaced;
		uint32 guestCarPlacedAt;
		// HostLinkedFrame: when each list last went to the guest (0: at the next frame); lastNpcSend: PostWorld's NPC list
		uint32 lastDmgSend, lastWorldSend, lastEditSend, lastFxSend, lastPickSend, lastMiscSend, lastCutSend, lastTextSend, lastBrkSend;
		uint32 lastNpcSend;
	} link;
};

struct CoopGuest {
	uint32 bustSeq;	// arrests of my player by a cop I own (sent as CoopPacket.guestBusted)
	uint32 wantedZeroSince;	// ownership rules: when my wanted level went to 0 (cops given back 3 s later)
	CoopGuestGame game;	// what only this game has (coop_game.h)
	bool guestActive;	// entered the host's world: local scripts and population are off
	uint32 enteredAt;	// NowMs when GuestEnter ran: the hold's INWORLD bit waits out the landing (COOP_LAND_SETTLE_MS)
	uint32 hostSession;	// the host's session id last seen
	uint8 gunShots;		// the local gunner's shots so far (CCoop::GunFired)
	// running total of local money changes (pickups, shops) not yet seen as the host's balance; sent until the host acks it
	int32 moneyDelta;
	int32 moneyShown;	// what the wallet code last put into m_nMoney: a difference next frame is a local gain or spend
	uint32 moneyEpoch;	// when this count started (GuestEnter): the host adopts a new count instead of applying it
	float carDmgSeen;	// the host's dmgToGuestCar total already taken off my car
	int32 carDmgVeh;	// the host's car that total is for (ackGuestVeh)
	uint8 lifeEpoch; bool lifeOut;	// its life count: one more the moment its player dies or is arrested (CoopPacket.life, CoopEvent.life)
	int32 npcAgeMs;	// how old the positions in the NPC packet being handled are
	// its kills from the saved profile (the host counts this session's)
	int32 profileKills, profileHeadshots, profilePedKills[NUM_PEDTYPES];
	// the profile's weapons and armour were given in this game (CCoop::Init clears it: a new or loaded game gets them again)
	bool profileLoaded;
	int jackedVeh = -1;	// the local player pulled the host's avatar out of this mirror; it stays out while the host catches up
	uint32 jackedAt;
	int otherAck = -1;	// what the host says it has the guest seated in
	uint32 lastEvictSeq;
	bool forceExit;	// host pulled us out
	// GuestEnter: this game's own never-tired / jail-free / free-health flags, which the host's script replays over (put back at link loss)
	bool ownFlagsKept, ownSprint, ownJailFree, ownHospitalFree;
	// pulled out while the host is on foot (a script warped it out of our car: Chaperone's end): once out, to the host's side
	uint32 evictFollowUntil;
	uint32 cutApplied;	// cutscene events applied here
	int8 lastCtrlLock;	// the host's ctrlLock last applied (-1 none): logged on change
	uint32 desyncSince;	// the seat-ack DESYNC check: since when this game and the host disagree
	int lastWB;	// the player's m_WBState last frame (the respawn check)
	uint16 cutSeenSession;
	uint32 slotSetAt[COOP_SPECIAL_SLOTS];	// when the host's script last set each special-character slot here
	MirrorPed mirrorPeds[COOP_MIRROR_PEDS];
	MirrorVeh mirrorVehs[COOP_MIRROR_VEHS];
	MirrorObj mirrorObjs[COOP_WORLD_MAX_OBJS];
	int worldRoundGot;	// objects of the full round in progress received so far
	CFire *mirrorFires[COOP_WORLD_MAX_FIRES];
	BrkApplied brkApplied[COOP_BRK_MAX];	// map objects it shows in the host's state
	struct {	// reset at GuestEnter: watermarks of the host's counters and detectors from the last host's world
		PacketAge npcAge;	// HandleNpcPacket
		// the newest NPC list's send time: an older one arriving later (reordered) is dropped (a dead ped twitched up, a shot or a line
		// came twice)
		uint32 npcSentLast; bool npcSentKnown;
		// HandleNpcPacket: each host ped's and car's static part (by pool slot) as last received (NpcPedStat): a dynamic part without
		// one is not applied
		NpcStatGot pedStat[COOP_POOL_SLOTS], vehStat[COOP_POOL_SLOTS];
		// GuestDeathAndArrest: a new host's count above the old one was a death or arrest
		uint32 seenKill, seenBust; bool killInit, bustInit;
		// GuestFollowHost: a new host far from the old one was a warp (jumpNear: follow from 5 m, not 40: VC's GuestAreaFrame after a host
		// scene)
		CVector lastRemote; uint32 jumpUntil, hostDownAt; bool jumpNear;
		bool hostsTaxiJob;	// only the host's own taxi job runs (MiscGame.onMission 2)
		uint32 shownTextId[COOP_TEXT_CHANNELS];	// HandleTextPacket: a restarted host's ids start over
		// HandleTextPacket: the text list arriving in several parts (round+1, 0 none), the parts so far (bit each), the channels they hold
		uint16 textRound; uint8 textGot; bool textPresent[COOP_TEXT_CHANNELS];
		uint32 seenSave; bool saveInit;	// GuestGameState
		bool lockBrakes;	// GuestTakesHostState: the brakes went on with the host's hold (its release takes them off)
		// the host stopped holding the guest (ctrlLock 0, no cutscene here) since: after a second a leftover cutscene lock is undone
		uint32 freeSince;
		uint32 forceExitSince;	// GuestLinkedFrame: since when the host has been pulling us out (its avatar's carjack is given a moment)
		uint32 exitHoldUntil;	// GuestForcedExit: the controls are held until then, so that the exit it ordered can start
		int32 evictedVeh;	// GuestEvictedStillSeated: the car the host pulled us out of
		uint32 evictedAt;	// and when (0: out of it)
		PlacedPath hostCarPath;	// the host's car as it was last drawn for a passenger (SteadyPlacing)
		bool hostReversing;	// audit: the host's car's pedals, on change
		CoopGuestLinkGame game;	// what only this game has (coop_game.h)
		int32 seatListLast[4];	// audit: my car's seat list as the host last sent it
		bool wasArrested;	// OwnRules: my player arrested by a cop I own, on the change
		// GuestGameState: the host's rampage, failed here by my death or arrest, is not started again (its log line once)
		bool frenzyHeldDead;
		// HandlePickupPacket: which pickup slots were alive at the last list (a slot gone since was collected here)
		bool pickSnapAlive[NUMPICKUPS];
		CVector pickSnapPos[NUMPICKUPS];	// and where each stood (read where alive)
		int16 pickSnapModel[NUMPICKUPS];	// and its model
		PickGone pickGone[64];	// HandlePickPacket: pickups collected here lately, a ring
		int pickGoneHead;	// the ring's next entry
		// HandleFxPacket: this game's own lasting effects (gPObjectArray slot) the host's list does not have, since when (0: listed, not judged)
		uint32 fxMissSince[MAX_PARTICLEOBJECTS];
		// ApplyBlipChunk: the host's blip list as each of its chunks last said (a new host's world starts with none)
		// HandleMiscPacket: the host's game timer less mine (the script timers read the host's), and whether a packet has said it yet
		int32 clockOffset;
		bool clockOffsetKnown;
		MiscBlip blipStage[6][COOP_MISC_BLIPS];
		int blipStageN[6];	// and how many each holds
		// Reconcile: where my own car was at the last list and when, and when it last jumped by itself (a host warp in flight is then ignored)
		CVector ownCarSeen;
		uint32 ownCarSeenAt, ownCarJumpAt;
		// OwnCarWarpHold: my car, warped far by the host, is held at ownWarpAt until there is ground under it (until then, 0 none)
		CVector ownWarpAt;
		uint32 ownWarpUntil;
		uint32 coronaSaid;	// audit: a script corona of the host's was last named
		// WatchLocateMarker: the host's locate marker nearest me, when it was last in the host's draws, its absence logged
		CVector locateMarker; uint32 locateMarkerAt; bool locateMarkerGone;
		// ReplayBoatShots: the host's vehicle (handle, 0 none) whose replayed rockets are flying from its copy here (CCoop::HostGunship)
		int32 gunshipRef;
		// OnExplosion: my last blast here, sent to the host: its copy of the same blast (my car's copy blown up there) is not shown again
		CVector ownBlastAt; uint32 ownBlastWhen; int ownBlastType;
		// HandleWorldPacket: my clock less the host's, as the least delayed world list put it (it creeps up slowly, so a slower link wins
		// back; a new host's offset starts over)
		float worldClockOff; bool worldClockKnown;
		// HandleMiscPacket/HandleWorldPacket: the newest seq of each misc part  and of the world lists; clockAt: the last clock-offset
		// step; ownFadeUntil: the guest's own fade (VC: its walk through an interior door) runs till then, the host's fade waits
		uint32 miscSeq[COOP_MISCPART_MAX + 1], miscHdrSeq, worldSeq, clockAt;
		int fadeDirSeen;
		uint32 fadeStartAt, ownFadeUntil;
		bool miscSeqKnown[COOP_MISCPART_MAX + 1], miscHdrKnown, worldSeqKnown;
		DmgSent dmgSent[COOP_POOL_SLOTS];	// SendOwnedDamage: the cars it owns as last sent, and when a list and a full one last went
		uint32 dmgListAt, dmgFullAt;
	} link;
};

// the link's quality (the link block, COOP_FEAT_LINK): the other side's state packets as this side receives them, its report of this side's,
// and the send budget that follows (PaceFrame)
struct LinkStats {
	uint16 seqOut;	// the next state packet's number
	// received: the highest number so far, and per window (1 s) and per 30 s line how many were due, came and came out of order
	bool haveSeq;
	uint16 topSeq;
	int due, got, late, due30, got30, late30;
	// RFC 3550's jitter: the change in delay from one packet to the next, smoothed
	float jitter;
	bool haveTransit;
	int32 transit;
	// how much later than the quickest recent one each came, summed this window
	PacketAge delay;
	int32 queueSum;
	int queueN;
	uint32 windowAt;
	uint8 window;
	BlockLink mine;	// the last closed window as this side reports it
	// the other side's packets are being lost (a window at LINK_LOSSY_PM or more; clean again after LINK_CLEAN_WINDOWS under LINK_CLEAN_PM):
	// the avatar is drawn a packet interval further back (AvatarDelay)
	bool lossy;
	int cleanWindows;
	BlockLink peer;	// the other side's report of this side's packets
	bool peerHave;
	uint8 peerWindowSeen;
	int peerLossSum, peerReports;	// its loss figures since the 30 s line
	// the controller: the budget's share of the full rate (1: no budget), when it was last judged, cut and logged
	float scale;
	uint32 judgedAt, cutAt, saidAt;
	bool cut, cutSaid;
	int cuts;
	PacketAge rttMin;
	float ownedDue;	// guest: SendOwned's share of the frames, summed (one goes at each whole one)
};

// a chat line on its way in (coop_chat.cpp)
struct CoopChatIn {
	uint8 line, len, next;	// the author's count of it, its length (0: none under way), the part that comes next
	uint8 inSecond;	// lines taken in the second from secondAt
	uint32 secondAt;
	char text[COOP_CHAT_CHARS];
};

// coop_cutfollow.cpp: the other player walking behind a cutscene's player, a cutscene object of this game's own (never sent, never a
// script's). Objects as pool handles; the engine frees both with the scene's data
#define COOP_CUT_KNOWN 512
#define COOP_CUT_SAMPLES 3700	// 6 minutes at 10 a second (a longer scene's end goes unplanned: the last shot holds)
#define COOP_CUT_TRACKS 24	// actors (The Party's yacht has 20): one left out is walked into
#define COOP_CUT_SHOTS 64
struct CutShot {
	float t0, t1;	// seconds into the scene
	int k0, k1;	// its first and last sample
	CVector middle;	// the lead's middle in it
	bool closeUp;	// the frame holds a face: it is not looked for there
	char mode;	// 's' stands at its mark, 'w' walks beside the lead (side), 'a' is out of the scene
	CVector mark;	// standing: its floor
	bool walkIn;	// it was at `from` in the shot before: it goes to its place on foot
	CVector from;
	float heading;
	float side;	// walking: 1 the lead's left, -1 its right, 0 right behind it
	int walkEnd;	// walking: the last sample it can keep up; it stops there for the rest of the shot
	const char *why;	// out of it: why
};
struct CutPlan {	// the whole scene, read once at its start: both games read the same data and plan alike
	int samples, tracks, shots;	// sample k is k*COOP_CUT_RATE s into the scene; track 0 is the lead
	CVector at[COOP_CUT_TRACKS][COOP_CUT_SAMPLES];	// each actor's floor under its root (the height of its feet)
	bool seated[COOP_CUT_TRACKS][COOP_CUT_SAMPLES];
	CObject *actor[COOP_CUT_TRACKS];	// whose track it is
	int32 actorRef[COOP_CUT_TRACKS];
	CVector cam[COOP_CUT_SAMPLES], look[COOP_CUT_SAMPLES];	// the camera and the point it looks at
	float fov[COOP_CUT_SAMPLES];	// its lens, degrees across
	bool haveCam;
	CutShot shot[COOP_CUT_SHOTS];
};
struct CutFollow {
	CObject *lead;	// the scene's player (CCoop::CutsceneLead)
	int32 leadRef;
	bool leadByGuest, leadAttached, leadGone;	// gone: driven off from where the plan has it, this shot
	CObject *follow;	// the follower, made once a scene
	int32 followRef;
	bool tried, planned;
	CVector known[COOP_CUT_KNOWN];	// where the scene's actors stand at some time (their floors): ground a body is sure to stand on
	int knownN;
	CVector pos;	// where it is put (the step adds the anim's root motion)
	CVector join;	// on its way to its place: what is left to go, from the place to it
	float heading, faceHeading;	// standing, it turns to faceHeading, smoothly
	float aimOff, aimNext;	// s what it attends to has been well round it; the clock from which it may turn again
	CVector jaw[COOP_CUT_TRACKS][2];	// each actor's jaw in its head's frame, the frame before
	bool jawKnown[COOP_CUT_TRACKS];
	float talk[COOP_CUT_TRACKS];	// how fast it moves, smoothed
	int speaker;	// whoever speaks, its track + 1 (0 nobody), attended to until speakTill
	float speakTill;
	int gait;	// 0 stand, 1 walk, 2 run
	float footOffset;	// the feet below its origin
	int frames, shotNow;
	bool calibrated, hidden, saidMade;
	CVector leadSeen;	// the lead's bones' root, last seen (the collision loads there)
	bool haveLeadSeen;
	float clock, idleAt, idleTill;	// seconds into the scene; the next idle variation, the end of the one playing
	int idles, idleAnim;	// variations played; the one playing, its anim + 1 (0 none)
	float headDeg, headWant, headTill;	// standing, the head turned (left positive), where it is going, until when it holds there
	int heads;	// looks chosen this scene
	bool headSaid;
	const char *hideWhy;	// hidden, and why (logged once per hide)
};
extern CutPlan cutPlan;	// the scene's plan: over a megabyte, so not in the link's state (reset through the stack)
struct CoopLink {	// both sides, reset at every link start (ResetLink)
	PacketAge stateAge;	// the state packet
	uint8 shotsSeen; bool shotsKnown;	// AvatarShots: a new peer's count above the old one fired phantom shots
	uint32 linkedAt;	// when this link started (test runs: frame rates measured once linked)
	uint32 saveRefusedAt;	// CCoop::GuestRefusesSave: its line and on-screen word, at most every COOP_SAVE_REFUSED_SAY_MS
	bool contentSent;	// SendContent
	bool avatarElsewhere;	// UpdateProxy: the avatar is not drawn, its player being in another area (interior) than this game shows
	// the newest state packet's send time: an older one arriving after it (reordered) is dropped whole (its counters re-fired an eviction,
	// an arrest, the death clean-up, a wallet flip)
	uint32 lastPingIn; bool havePingIn;
	CoopLinkGame game;	// what only this game has (coop_game.h)
	struct { bool in, door, go; int state; } meSeen, avSeen;	// UpdateProxy's enter/exit log: the local player and the avatar last frame
	int remoteStateSeen;	// the other player's ped state last logged
	uint32 draggedAt;	// the avatar pulled out of a car by a carjack: the engine plays it out before it follows its player again
	uint32 stallEndedAt;	// ListsStalled: when packets came again after COOP_STALL_MS of silence
	uint32 aimSaidAt; uint8 aimActSeen;	// audit: the avatar's aim/look line
	// UpdateSteal audit: the steal under way should end with this player at the wheel of that car (handle; stoleAt 0 = none)
	int32 stoleVeh; uint32 stoleAt;
	// HoldJackedCar: the host car the guest carjacks, held still (handle, -1 none) and its driver's cruise speed before
	int32 jackHeldVeh = -1;
	uint8 jackHeldCruise;
	bool driveByHeld;	// DriveByShooter: the driver shoots out of the left only while the other player sits beside it, on change
	// SeatedCopTrace: a cop sitting in a stopped car near a wanted player (ped handle, since)
	struct { int32 ped; uint32 since, saidAt; } stuckCop[8];
	uint32 doorSweepSince; int32 doorSweepVeh;	// SweepPlayerCarDoors: stale door flags seen on that car since (handle)
	uint8 vehRocketsSeen; bool vehRocketsKnown;	// and its vehicle's rocket pairs (CoopPacket.vehRockets)
	uint8 boatShotsSeen; bool boatShotsKnown;	// ReplayBoatShots: the other player's Predator rounds counted so far
	// ReplayAvatarLine: the other player's lines counted so far, and the new one its avatar is to say (-1 none), since
	uint8 lineSeen; bool lineKnown; int32 avatarLine = -1; uint32 avatarLineAt;
	// ApplyPlayerLineBlock: the other player's last line and its count as its block has them (lineInHave: a block came this link; none
	// without the feature on both sides, or before the other player first spoke)
	uint16 lineIn;
	uint8 lineSeqIn;
	bool lineInHave;
	// coop_tag.cpp: this player's vitals as last sent, when they changed and went; the other player's as its block has them (vitalsInHave: a
	// block came this link; none without the feature on both sides)
	BlockVitals vitalsOut;
	uint32 vitalsChangedAt, vitalsSentAt;
	BlockVitals vitalsIn;
	bool vitalsInHave;
	// coop_revive.cpp: the other side's revive block (reviveInHave: a build without it sends none)
	BlockRevive reviveIn;
	bool reviveInHave;
	uint32 nameSentAt;	// FillNameBlock: when this player's name went
	uint8 chatOut;	// my chat lines sent
	CoopChatIn chatIn;	// the other player's chat line as its parts come
	char nameIn[COOP_NAME_CHARS + 1];	// the other player's name ("": none came this link)
	bool avatarHiddenForCutscene; uint32 afterCutsceneAt;	// the avatar hidden for a cutscene, and AfterCutsceneCheck due
	uint8 ammoSlotOut;	// FillGuestVitals: the weapon slot the next state packet carries (CoopPacket.ammoSlot)
	uint32 lastSend;	// SendDue: when the last state packet went
	uint32 peerPing, peerPingAt;	// the other side's last ping and when it arrived (echoed back: a new link echoes none until it has one)
	// TrackRoundTrip: raw round-trip samples (one per 100 ms, the last at rttSampleAt) since the last 30 s line
	int16 rttSamples[320];
	int numRtt;
	uint32 rttSampleAt;
	SeatClaimSeen claimSent;	// FillSeatClaim: my own seat claim as last logged ("I send")
	uint32 leaveSince;	// FillSeatClaim: when my wish to leave the car (LEAVE_CAR, the car still) began, 0 none
	uint32 avatarStraySince;	// HealStrayAvatar: the avatar on foot away from its player since
	uint32 avatarAdriftSince;	// HealAdriftAvatar: the seated avatar out of its seat since
	LinkStats stats;	// the link block's counts and the send budget (scale 0 until the first PaceFrame: read as 1)
	CutFollow cutFollow;
};
extern CoopLink coopLink;
extern CoopHost host;
// host: the link's tables by pool slot, zeros at each new link. On their own behind a pointer: a game of many swaps each guest's variables
// (coop_multi.cpp), and these are a megabyte of them
struct CoopHostTables {
	// SendWorld: each object as last sent to this guest (its partial lists send what differs)
	WorldSent worldSent[COOP_OBJECT_SLOTS];
	DmgSent dmgSent[COOP_POOL_SLOTS];
	BrkSent brkSent[COOP_OBJECT_SLOTS];
	uint32 pedSig[COOP_POOL_SLOTS];	// SendNpcs: each ped (by pool slot) as last sent (anims, state, gait): a change goes out at once
	// SendNpcs: each ped's and car's static part (by pool slot) as last sent, its seq and when it changed and last went (NpcPedStat)
	NpcStatSent pedStat[COOP_POOL_SLOTS], vehStat[COOP_POOL_SLOTS];
#ifdef COOP_LOOSE_ANIMS
	uint32 seatSig[COOP_POOL_SLOTS], seatAt[COOP_POOL_SLOTS];	// SendSeatAnims: each seated ped's anims as last sent, and when
#endif
};
CoopHostTables &HostTables(void);	// coop.cpp: made at the first use
void CoopTablesForget(void);	// coop.cpp: the variables in are a copy of another guest's: its tables are not theirs
void NpcTablesForget(void);	// coop_npclist.cpp
extern CoopGuest guest;
