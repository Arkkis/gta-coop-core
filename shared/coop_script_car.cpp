// The glue between the scripts and the cars the players are in: a script that puts a ped or the player in a seat, takes the wheel, sends a car
// about or asks what the guest does (its stick, horn, phone, wanted state), and the car states a script is told.
#include "coop_internal.h"

// test switch, read once (release reads none: TestEnv)
static const bool guestDeathNoFail = TestEnv("COOP_GUESTDEATHNOFAIL") != nil;	// the script never sees the guest dead or arrested

static int ScriptSeatsLeft(CVehicle *v, CPed *except);

// host: a script warps the host player into the driver's seat of the car the guest drives (a script putting the player in
// the guest's car): the avatar leaves the seat (its on-foot self comes back from the guest's state) and the guest is told it was pulled out
void
CCoop::ScriptTakesDriverSeat(CVehicle *v)
{
	if(!isHost || !proxy || !v || v->pDriver != proxy || host.guestCurVeh < 0 || CPools::GetVehicle(host.guestCurVeh) != v) return;
	printf("[COOP] script warps the host into the guest's driver seat of %d: the guest gets out\n", host.guestCurVeh);
	SeatRemove(v, proxy);
	RemoveProxy();
	EvictGuestFromVehicle();
	host.guestCurVeh = -1;
}

// host: a script sends a ped into a car as passenger (a companion) and every seat is taken: a player riding as passenger steps
// out so the ped can board. The engine drops the objective when the car is full (SeekCar), and the script waits for the ped for ever.
// the ped waiting for a player's seat (handles): its order is given again once the seat is free (the engine drops it on a full car)
static bool pendingSeat;
static int32 pendingSeatPed, pendingSeatVeh;
static uint32 pendingSeatUntil;

void
PendingSeatFrame(void)
{
	if(!pendingSeat) return;
	CPed *ped = SafePedAt(pendingSeatPed);
	CVehicle *v = SafeVehAt(pendingSeatVeh);
	if((!pendingSeatUntil || (int32)(NowMs() - pendingSeatUntil) > 0) || !ped || !v){
		pendingSeat = false;
		return;
	}
	if(ped->bInVehicle){
		pendingSeat = false;
		return;
	}
	if(v->m_nNumPassengers >= v->m_nNumMaxPassengers) return;
	// still on its way
	if(ped->m_objective == OBJECTIVE_ENTER_CAR_AS_PASSENGER && ped->m_carInObjective == v && ped->m_nPedState != COOP_PED_IDLE) return;
	printf("[COOP] script ped %d: the seat in car %d is free now, sent in again\n",
		CPools::GetPedPool()->GetJustIndex_NoFreeAssert(ped), HandleOfVehicle(v));
	ped->bScriptObjectiveCompleted = false;
	ped->SetObjective(OBJECTIVE_ENTER_CAR_AS_PASSENGER, v);
	pendingSeat = false;
}

// host: the script creates a ped straight in a passenger seat: with the other player riding along that seat can be a player's.
// AddPassenger refuses a taken seat and the script still marks the ped as in the car: it would sit in no seat. A free seat instead, else
// the player in the seat is put out at once (the guest through its eviction, the host as WARP_PLAYER_FROM_CAR_TO_COORD would)
int
CCoop::ScriptPassengerSeat(CVehicle *v, int seat)
{
	if(!isHost || coopState != COOP_LINKED || !v) return seat;
	CPed *me = CCoop::RealHostPed();
	auto isPlayer = [&](CPed *p){ return p && (p == proxy || p == me); };
	uint8 occ[COOP_VEH_SEATS - 1];	// each passenger seat: free, a ped, a player
	int n = Min((int)v->m_nNumMaxPassengers, (int)ARRAY_SIZE(occ));
	for(int i = 0; i < n; i++) occ[i] = !v->pPassengers[i] ? 0 : isPlayer(v->pPassengers[i]) ? 2 : 1;
	// any seat (-1): the first free one, as AddPassenger takes; none free with a player in one: that player's
	CoopSeatPick pick = CoopScriptSeat(seat, occ, n);
	if(pick.why == 0) return seat;
	int want = pick.seat;
	if(pick.why == 1){
		// (a seat was asked: any seat with one free is no change)
		printf("[COOP] script ped created in car %d seat %d, a player's: seat %d instead\n", HandleOfVehicle(v), seat + 1, want + 1);
		return want;
	}
	CPed *p = v->pPassengers[want];
	if(p == proxy){
		printf("[COOP] script ped created in car %d seat %d: the guest sat there, it is put out\n", HandleOfVehicle(v), want + 1);
		SeatRemove(v, proxy);
		RemoveProxy();
		EvictGuestFromVehicle();
		host.guestCurVeh = -1;
		Say("A PASSENGER TAKES THE GUEST'S SEAT");
	}else{
		printf("[COOP] script ped created in car %d seat %d: the host sat there, it is put out\n", HandleOfVehicle(v), want + 1);
		CPlayerPed *hp = (CPlayerPed*)p;
		WarpPlayerOutOfCar(hp);
		hp->Teleport(v->GetPosition() + v->GetRight()*(want == 0 || want == 2 ? 2.2f : -2.2f));
		Say("A PASSENGER TAKES YOUR SEAT");
	}
	return want;
}

// host: a script drives the car the guest sits at the wheel of (SET_CAR_COORDINATES far off, then CAR_GOTO_COORDINATES). The host's AI
// drives its copy, and the guest's car takes that pose from every list; placed from the guest, the copy would sit where the warp left it
bool
ScriptDrivesGuestCar(CVehicle *v)
{
	return isHost && v && host.guestCurVeh >= 0 && host.guestCurSeat == 0 && v == CPools::GetVehicle(host.guestCurVeh) &&
	       v->GetStatus() == STATUS_PHYSICS && v->AutoPilot.m_nCarMission != MISSION_NONE;
}

void
CCoop::ScriptPlayerLeavesCar(CPed *ped, CVehicle *v)
{
	if(!isHost || coopState != COOP_LINKED || !ped || ped != CCoop::RealHostPed() || !v || !IsGuestCar(v)
		|| host.evictVeh == host.guestCurVeh)
		return;
	printf("[COOP] script sends the player out of car %d: the guest sits in it (seat %d), it gets out too\n",
		host.guestCurVeh, host.guestCurSeat);
	EvictGuestFromVehicle();
}

// Host: the host player walks to a passenger seat of v because the guest drives it, and the script ped needs the last one: the host goes
// for the wheel instead (and pulls the guest out). True when so.
static bool
HostTakesWheelInstead(CPed *ped, CVehicle *v)
{
	CPed *hp = CCoop::RealHostPed();
	if(hp && ped != hp && host.link.scriptPassVeh && CPools::GetVehicle(host.link.scriptPassVeh) == v && !hp->bInVehicle
		&& !hp->EnteringCar() && hp->m_objective == OBJECTIVE_ENTER_CAR_AS_PASSENGER && hp->m_carInObjective == v && v->pDriver == proxy
		&& ScriptSeatsLeft(v, ped) < 2){
		host.link.scriptPassVeh = 0;
		// always on
		printf("[COOP] script ped %d needs the last passenger seat of car %d: the host goes for the wheel instead and pulls the guest out\n",
			CPools::GetPedPool()->GetJustIndex_NoFreeAssert(ped), HandleOfVehicle(v));
		Say("NO SEAT LEFT: YOU PULL THE GUEST OUT");
		hp->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, v);
		return true;
	}
	return false;
}

// Host: the script's peds, ped included, need more of v's passenger seats than the players leave them. True when a player must make room.
static bool
ScriptPedsLackSeats(CPed *ped, CVehicle *v)
{
	int need = 0, players = 0;
	CPed *hostPed = CCoop::RealHostPed();
	for(int i = 0; i < v->m_nNumMaxPassengers && i < (int)ARRAY_SIZE(v->pPassengers); i++){
		CPed *p = v->pPassengers[i];
		if(p && (p == proxy || p == hostPed)) players++; else if(p) need++;
	}
	bool counted = false;
	ForEachPed([&](CPed *p){
		if(p->IsPlayer() || p == proxy || p->bInVehicle || p->DyingOrDead() || p->CharCreatedBy != MISSION_CHAR) return;
		if(p == ped){
			counted = true;
			need++;
		}
		else if(p->m_objective == OBJECTIVE_ENTER_CAR_AS_PASSENGER && p->m_carInObjective == v) need++;
	});
	if(!counted) need++;
	if(players == 0 || need + players <= v->m_nNumMaxPassengers) return false;	// room for all, or no player to ask out
	if(coopAudit)
		printf("[COOP] script peds need %d of the %d passenger seats of car %d, players hold %d\n",
			need, v->m_nNumMaxPassengers, HandleOfVehicle(v), players);
	return true;
}

// Host: the player in a passenger seat of v is asked out for the script ped: the guest by eviction (once), the host player steps out.
static void
AskPlayerOutForPed(CPed *ped, CVehicle *v)
{
	CPed *me = CCoop::RealHostPed();
	for(int i = 0; i < (int)ARRAY_SIZE(v->pPassengers); i++){
		CPed *p = v->pPassengers[i];
		if(!p) continue;
		if(p == proxy && host.guestCurVeh >= 0 && CPools::GetVehicle(host.guestCurVeh) == v){
			if(host.evictVeh == host.guestCurVeh) return;	// asked out already (a follower asks every frame until its seat is free)
			printf("[COOP] script ped %d needs a seat in car %d (%d of %d taken): the guest is asked out of seat %d\n",
				CPools::GetPedPool()->GetJustIndex_NoFreeAssert(ped), HandleOfVehicle(v), v->m_nNumPassengers, v->m_nNumMaxPassengers,
				i + 1);
			Say("A PASSENGER NEEDS THE GUEST'S SEAT");
			EvictGuestFromVehicle();
			return;
		}
		if(p == me && me->m_nPedState != COOP_PED_EXIT_CAR){
			printf("[COOP] script ped %d needs a seat in car %d (%d of %d taken): the host steps out of seat %d\n",
				CPools::GetPedPool()->GetJustIndex_NoFreeAssert(ped), HandleOfVehicle(v), v->m_nNumPassengers, v->m_nNumMaxPassengers,
				i + 1);
			Say("A PASSENGER NEEDS YOUR SEAT");
			me->SetObjective(OBJECTIVE_LEAVE_CAR, v);
			return;
		}
	}
}

void
CCoop::ScriptPedWantsSeat(CPed *ped, CVehicle *v)
{
	if(!isHost || coopState != COOP_LINKED || !v || !ped) return;
	// the host's player on its way to a passenger seat because the guest holds this car's wheel (ScriptDriverSeatHeld), and this script ped
	// needs the last one (a script orders a ped in right after the player): the host goes for the wheel after all and pulls the
	// guest out
	if(HostTakesWheelInstead(ped, v)) return;
	// seats the script's peds need: those seated (no player) and every living script ped ordered into this car as a passenger, this one
	// too. Counting only who sat already would miss three followers sent to a four-door whose one seat the other player has: two get in and
	// the third stands outside for good
	if(!ScriptPedsLackSeats(ped, v)) return;
	pendingSeat = true;
	pendingSeatPed = CPools::GetPedRef(ped);
	pendingSeatVeh = CPools::GetVehicleRef(v);
	pendingSeatUntil = NowMs() + 20000;
	AskPlayerOutForPed(ped, v);
}

bool
CCoop::SeatBeingFreed(CVehicle *v)
{
	if(!isHost || coopState != COOP_LINKED || !v) return false;
	CPed *me = CCoop::RealHostPed();
	for(int i = 0; i < (int)ARRAY_SIZE(v->pPassengers); i++){
		CPed *p = v->pPassengers[i];
		// the guest was asked out: its avatar leaves the seat when its state says so
		if(p && p == proxy && host.evictVeh == HandleOfVehicle(v)) return true;
		if(p && p == me && (me->m_nPedState == COOP_PED_EXIT_CAR || me->m_objective == OBJECTIVE_LEAVE_CAR)) return true;
	}
	return false;
}

// host: passenger seats of v nobody sits in, less one for each living script ped (but except) already ordered into it as a passenger and on its way
static int
ScriptSeatsLeft(CVehicle *v, CPed *except)
{
	int left = 0;
	for(int i = 0; i < v->m_nNumMaxPassengers && i < (int)ARRAY_SIZE(v->pPassengers); i++) if(!v->pPassengers[i]) left++;
	ForEachPed([&](CPed *p){
		if(p == except || p->IsPlayer() || p == proxy || p->bInVehicle || p->DyingOrDead() || p->CharCreatedBy != MISSION_CHAR)
			return;
		if(p->m_objective == OBJECTIVE_ENTER_CAR_AS_PASSENGER && p->m_carInObjective == v) left--;
	});
	return left;
}

// host: SET_CHAR_OBJ_ENTER_CAR_AS_DRIVER into a car whose wheel the guest holds (its avatar seated there, or the guest walking to it). The host's
// player takes a free passenger seat instead (as the enter key does), counting the seats script peds
// already sent in as passengers are walking to; with none left it goes for the wheel and the engine's jack pulls the guest out (the steal path:
// HostGuestVehicle sees the avatar dragged and tells the guest, evictSeq). A script ped always goes for the wheel:
// it jacks the avatar (ScriptPedJacksAvatar), the guest is pulled out on its own screen (dragVeh) and told (evictSeq). A car the guest owns is the
// host's again first: its AI and physics must be this side's for the ped to drive it.
bool
CCoop::ScriptDriverSeatHeld(CPed *ped, CVehicle *v)
{
	if(!isHost || coopState != COOP_LINKED || !ped || !v || !proxy) return false;
	// always on
	if(CoopHost::OwnedEnt *o = FindOwnedVeh(v)){
		printf("[COOP] script orders ped %d into car %d as driver: the guest owns the car, the host takes it back\n",
			CPools::GetPedPool()->GetJustIndex_NoFreeAssert(ped), HandleOfVehicle(v));
		OwnTakeBack(o, "a script sends a driver into it");
	}
	int h = HandleOfVehicle(v);
	bool atWheel = v->pDriver == proxy;
	// as EnterObjective reads the claim
	bool walking = !atWheel && !v->pDriver && h >= 0 && h == otherClaim && otherClaimDriver && otherClaimTime
		&& (int32)(NowMs() - otherClaimTime) < 1000;
	if(!atWheel && !walking) return false;
	CPed *me = CCoop::RealHostPed();
	int pid = CPools::GetPedPool()->GetJustIndex_NoFreeAssert(ped);
	if(ped != me){
		// always on
		printf("[COOP] script orders ped %d into car %d as driver: the guest %s, the ped pulls it out\n",
			pid, h, atWheel ? "drives it" : "walks to its wheel");
		return false;
	}
	// (a boat: the engine boards a player as driver only; seated in it already: the order is done)
	if(!(v->IsCar() || v->IsBike()) || (ped->bInVehicle && ped->m_pMyVehicle == v)) return false;
	int left = ScriptSeatsLeft(v, nil);
	if(left > 0){
		// always on
		printf("[COOP] script orders the host into car %d as driver: the guest %s, the host takes a passenger seat (%d free for it)\n",
			h, atWheel ? "drives it" : "walks to its wheel", left);
		Say("THE GUEST HAS THE WHEEL: YOU RIDE ALONG");
		host.link.scriptPassVeh = CPools::GetVehicleRef(v);
		return true;
	}
	host.link.scriptPassVeh = 0;
	if(walking){
		// always on
		printf("[COOP] script orders the host into car %d as driver: no free seat, the guest only walks to its wheel: the host takes it first\n",
			h);
		return false;
	}
	printf("[COOP] script orders the host into car %d as driver: no free seat: the host pulls the guest out\n", h);	// always on
	Say("NO SEAT LEFT: YOU PULL THE GUEST OUT");
	return false;
}

// host: CPed::SetCarJack's rule lets a ped that is not a player jack nobody out of a mission car (unless it is out to kill), so a script ped
// sent to drive the car the guest drives stood at its door for ever. The guest's avatar at the wheel is jacked as a lone player would be: the
// drag reaches the guest's game as dragVeh and evictSeq (HostGuestVehicle), the ped then drives
bool
CCoop::ScriptPedJacksAvatar(CPed *jacker, CVehicle *v, CPed *inSeat)
{
	if(!isHost || coopState != COOP_LINKED || !jacker || !v || !inSeat || inSeat != proxy || v->pDriver != proxy) return false;
	if(jacker->IsPlayer() || jacker->CharCreatedBy != MISSION_CHAR || jacker->m_objective != OBJECTIVE_ENTER_CAR_AS_DRIVER
		|| jacker->m_carInObjective != v)
		return false;
	uint32 &said = host.link.scriptJackSaid;
	// always on
	if(CoopEvery(said, 2000)){
		printf("[COOP] script ped %d jacks the guest out of car %d\n",
			CPools::GetPedPool()->GetJustIndex_NoFreeAssert(jacker), HandleOfVehicle(v));
	}
	return true;
}

// host: the car the guest drives takes the guest's own horn and siren state (the engine read the host's pad 0 for them)
bool
CCoop::GuestHornState(CVehicle *v)
{
	if(!PrepareGuestPad(v)) return false;
	v->m_nCarHornTimer = (remote.act & COOP_ACT_HORN) ? 1 : 0;
	v->m_bSirenOrAlarm = (remote.act & COOP_ACT_SIREN) != 0;
	return true;
}

// host: the guest stands in front of a ringing payphone on foot (the same box and facing as the host player's pickup)
bool
CCoop::GuestAtPhone(const CVector &phonePos, const CVector &phoneForward)
{
	if(!IsHostLinked() || !haveRemote || remote.vehModel >= 0) return false;
	CVector2D d(remote.x - phonePos.x, remote.y - phonePos.y);
	if(Abs(d.x) >= 1.0f || Abs(d.y) >= 1.0f || d.Magnitude() < 0.01f) return false;
	return (d.x*phoneForward.x + d.y*phoneForward.y)/d.Magnitude() < -0.85f;
}

bool
CCoop::GuestNear(const CVector &pos, float radius)
{
	return IsHostLinked() && haveRemote && CVector2D(remote.x - pos.x, remote.y - pos.y).MagnitudeSqr() < radius*radius;
}

// host: the guest was just killed / arrested (the script's death and arrest checks: a mission fails when either player does;
// COOP_GUESTDEATHNOFAIL=1 turns it off)
bool
CCoop::GuestWasted(void)
{
	// held while the guest lies dead, as the host's own death is (a 1.5 s pulse alone was lost by a stalled frame)
	bool r = IsHostLinked() && !guestDeathNoFail
		&& ((host.guestWastedUntil && (int32)(NowMs() - host.guestWastedUntil) < 0) || (haveRemote && remote.guestDead));
	static bool said;
	if(r && !said) printf("[COOP] the script sees the guest dead\n");
	said = r;
	return r;
}

bool
CCoop::GuestBusted(void)
{
	// held while the guest is under arrest
	bool r = IsHostLinked() && !guestDeathNoFail
		&& ((host.guestBustedUntil && (int32)(NowMs() - host.guestBustedUntil) < 0)
			|| (haveRemote && !remote.guestDead && remote.pedState == COOP_PED_ARRESTED));
	static bool said;
	if(r && !said) printf("[COOP] the script sees the guest arrested\n");
	said = r;
	return r;
}

// GuestFailsMission: the guest's fail held till the mission's cutscene ends: the script, the launch count then, its name, how, when
static CRunningScript *heldFor;
static unsigned heldLaunch;
static char heldName[8];
static bool heldWasted;
static uint32 heldAt;

// the plugin's DoDeatharrestCheck stub: the guest wasted or busted fails the mission too
bool __cdecl
GuestFailsMission(CRunningScript *s)
{
	// a fail held through a cutscene (below): this mission's, while the link stands. The guest's dead or arrested state does not last as
	// long as an intro cutscene can (it respawns), so the fail is kept here and fires once the cutscene is over
	// (another script's check leaves it alone; one held longer than any cutscene runs is stale: its mission ended some other way, and a
	// mission launched since is a new run, even in the same slot under the same name)
	if(heldFor && (!CCoop::IsHostLinked() || (int32)(NowMs() - heldAt) > 300000 || heldLaunch != CCoop::missionLaunches)){
		printf("[COOP] mission %.8s: the guest's held fail dropped (%s)\n", heldName,
			heldLaunch != CCoop::missionLaunches ? "a mission was launched since" : "stale");
		heldFor = nil;
	}
	bool mine = heldFor == s && !memcmp(heldName, s->m_abScriptName, sizeof(heldName));
	bool wasted = CCoop::GuestWasted();
	bool busted = !wasted && CCoop::GuestBusted();
	if(!wasted && !busted && mine){
		wasted = heldWasted;
		busted = !heldWasted;
	}
	if(!wasted && !busted) return false;
	// a fail inside the mission's cutscene leaves its HAS_CUTSCENE_FINISHED loop with the cutscene never cleared: both players locked in it
	if(CCutsceneMgr::IsRunning()){
		static uint32 said;
		if(CoopEvery(said, 2000)) printf("[COOP] mission %.8s: the guest's fail waits for the cutscene's end\n", s->m_abScriptName);
		if(!mine) heldAt = NowMs();
		heldFor = s;
		heldLaunch = CCoop::missionLaunches;
		memcpy(heldName, s->m_abScriptName, sizeof(heldName));
		heldWasted = wasted;
		return false;
	}
	if(mine) heldFor = nil;
	printf("[COOP] mission %.8s failed: the guest was %s\n", s->m_abScriptName, wasted ? "wasted" : "busted");
	// the host's own death fades in at its restart; the guest's leaves a faded-out host (the mission's start fade) black, and the guest with it
	if(TheCamera.GetScreenFadeStatus() != FADE_0){
		TheCamera.Fade(0.5f, FADE_IN);
		printf("[COOP] the host's screen fades in after the guest's fail\n");
	}
	return true;
}

// host: the guest holds the cross button
bool
CCoop::GuestCross(void)
{
	return IsHostLinked() && (remote.act & COOP_ACT_CROSS);
}

// host: the guest's cross as the script's IS_BUTTON_PRESSED 0 16, only while the guest's controls are held (a scene, its shop). Free, cross is
// its sprint and accelerate: it bought in the host's Ammu-Nation every 300 ms and skipped the host's intros wherever the guest was
bool
CCoop::GuestCrossPressed(void)
{
	return GuestCross() && GuestControlsHeld();
}

// host: the guest's cross went down this frame. Asked only while a script waits with its skip on (MESSAGE_WAIT): a frame without a
// call before this one starts over without an edge, so a cross held from before the wait does not skip it
bool
CCoop::GuestCrossJustDown(void)
{
	uint32 f = CTimer::GetFrameCounter();
	if(f == host.link.crossFrame) return host.link.crossJust;
	bool now = GuestCross();
	host.link.crossJust = now && host.link.crossFrame == f - 1 && !host.link.crossWas;
	host.link.crossWas = now;
	host.link.crossFrame = f;
	return host.link.crossJust;
}

// host: what the guest carries of a weapon (one slot a packet, CoopPacket.ammoSlot: the script's GET_AMMO_IN_PLAYER_WEAPON)
int32
CCoop::GuestAmmo(int weaponType)
{
	if(!IsHostLinked() || !host.link.ammoKnown) return -1;
	int32 n = 0;
	for(int k = 0; k < COOP_WEAPON_SLOTS; k++)
		if(host.link.ammoType[k] == weaponType) n += host.link.ammo[k];
	return n;
}

// host: what the guest carries in a weapon slot (one slot a packet), empty while not known or just taken
void
CCoop::GuestWeaponSlot(int slot, int32 *type, int32 *ammo)
{
	*type = *ammo = 0;
	if(!IsHostLinked() || !host.link.ammoKnown || slot < 0 || slot >= COOP_WEAPON_SLOTS) return;
	if(host.link.weaponsTakenUntil && (int32)(NowMs() - host.link.weaponsTakenUntil) < 0) return;
	*type = host.link.ammoType[slot];
	*ammo = host.link.ammo[slot];
}

// host: the guest's weapons go; its slots read empty until its packets have said each slot again since (2 s)
void
CCoop::GuestWeaponsTaken(void)
{
	if(!IsHostLinked()) return;
	// (a detector takes them each frame the player stands on it: once the guest holds none, no event)
	bool any = !host.link.ammoKnown;
	for(int i = 0; i < COOP_WEAPON_SLOTS; i++) any = any || host.link.ammo[i] != 0;
	if(!any) return;
	CutEvent(CUT_REMOVE_WEAPONS);
	memset(host.link.ammo, 0, sizeof(host.link.ammo));
	memset(host.link.ammoType, 0, sizeof(host.link.ammoType));
	host.link.weaponsTakenUntil = NowMs() + 2000;
}

// host: the guest drives a car and holds its horn (a mission can wait for a honk)
bool
CCoop::GuestHonking(void)
{
	return IsHostLinked() && host.guestCurVeh >= 0 && host.guestCurSeat == 0 && (remote.act & (COOP_ACT_HORN | COOP_ACT_HORNKEY));
}

// host: what the script set on a car reaches the guest's own copy of it. The guest's copy of the car it drives is the one that takes damage, and
// the per-command events (62, 63) only go out while the guest sits in the car: a mission proofs its car when it is created, before anybody is in,
// so the whole set goes again when the guest takes the wheel, and with SET_CAR_ONLY_DAMAGED_BY_PLAYER.
// Event 140: a = proofs 1 2 4 8 16 (bullet fire explosion collision melee), 32 takes less damage, 64 only damaged by the player, 128 the next
// three are valid (a car): 256 watertight, 512 not damaged upside down, 1024 more resistant, 2048 fixed colour; id = the vehicle's handle.
void
SendScriptCarState(CVehicle *v, const char *why)
{
	if(!isHost || !v) return;
	int a =
		(v->bBulletProof ? 1
			: 0) | (v->bFireProof ? 2 : 0) | (v->bExplosionProof ? 4 : 0) | (v->bCollisionProof ? 8 : 0) | (v->bMeleeProof ? 16 : 0) |
	        (v->bTakeLessDamage ? 32 : 0) | (v->bOnlyDamagedByPlayer ? 64 : 0);
	if(v->IsCar()){
		CAutomobile *c = (CAutomobile*)v;
		a |= 128 | (c->bWaterTight ? 256
			: 0) | (c->bNotDamagedUpsideDown ? 512 : 0) | (c->bMoreResistantToDamage ? 1024 : 0) | (c->bFixedColour ? 2048 : 0);
	}
	printf("[COOP] script car state %d of vehicle %d sent to the guest: %s\n", a, HandleOfVehicle(v), why);
	CCoop::CutEvent(CUT_CAR_FLAGS_ALL, a, HandleOfVehicle(v));
}

// host: SET_CAR_STATUS on the car the guest drives. Its copy here is STATUS_PLAYER with the blank pad 1 and the guest's pedals (PrepareGuestPad,
// GuestCarPedals), placed from the guest after each step; another status set here (a script setting its car's status after a scripted
// drive) would run the copy on the AI's controls until the guest gets out and in again. The guest's own copy is its player's car whatever this
// says (GuestOwnCar sets STATUS_PLAYER each frame), so nothing goes to the guest.
bool
CCoop::ScriptCarStatus(CVehicle *v, int status)
{
	if(!IsHostLinked() || !v || !IsGuestCar(v) || host.guestCurSeat != 0 || v->pDriver != proxy || status == STATUS_PLAYER) return false;
	// always on
	printf("[COOP] script status %d for car %d, which the guest drives: kept as the player's (the guest's game drives it)\n",
		status, HandleOfVehicle(v));
	return true;
}

// host: a script turned the car the guest drives (SET_CAR_HEADING) or moved it (SET_CAR_COORDINATES). The copy here is placed from the guest after
// each step, so a turn, or a move under the 5 m PlaceGuestCar takes for a warp, would be undone the next frame and never reach the guest's car.
// Event 160: id the car, id2 0 a turn (a = the heading in tenths of a degree), 1 a move (x y z the position the command gave it).
void
CCoop::ScriptPosedCar(CVehicle *v, bool moved, const CVector &from)
{
	if(!IsHostLinked() || !v || !IsGuestCar(v) || host.guestCurSeat != 0) return;
	CVector f = v->GetForward();
	int h = (int)(RADTODEG(Atan2(-f.x, f.y))*10.0f + 3600.5f) % 3600;
	CVector at = v->GetPosition();
	// always on
	printf("[COOP] script %s car %d, which the guest drives (heading %.1f, %.1f m from where it was): sent to the guest\n",
		moved ? "moved" : "turned", HandleOfVehicle(v), h/10.0f, (at - from).Magnitude());
	CutEvent(CUT_CAR_POSED, h, HandleOfVehicle(v), moved ? 1 : 0, &at);
}

// host: a blow-up of the car the guest drives (EXPLODE_CAR, a bomb, a blast: CCoop::BlowUpBlocked, from each game's BlowUpCar hooks). The copy
// here blows up and its avatar dies (the guest dies through killSeq), but the guest owns its car's health: BlowUpCar is no InflictDamage
// (dmgToGuestCar never saw it) and the blast's damage to its own copy is blocked there (OnDamage), so the guest would die in a whole car.
// Event 161: the guest blows up its own copy.
void
CCoop::ScriptBlowsUpCar(CVehicle *v)
{
	if(!IsHostLinked() || !v || !IsGuestCar(v) || host.guestCurSeat != 0 || v->GetStatus() == STATUS_WRECKED) return;
	printf("[COOP] car %d, which the guest drives, blows up here: the guest's own copy too\n", HandleOfVehicle(v));	// always on
	CutEvent(CUT_CAR_EXPLODED, 0, HandleOfVehicle(v));
}

// host: CLEAR_AREA_OF_CARS (CWorld::ClearCarsFromArea) and ClearSpaceForMissionEntity delete what CanBeDeleted allows. The host's own car is kept
// while its player gets in or out (m_nNumGettingIn, m_nGettingOutFlags), but the guest's avatar does no engine entry or exit: a car the guest walked
// to, opened or is climbing out of would be an empty car here (the one it sits in is kept by its seated avatar, a mission char).
bool
CCoop::GuestKeepsCar(CVehicle *v)
{
	if(!IsHostLinked() || !v) return false;
	int hv = HandleOfVehicle(v);
	const char *why = IsGuestCar(v) ? "the guest sits in it" : !haveRemote ? nil : remote.claimVeh == hv ? "the guest is getting in"
		: remote.doorVeh == hv
		&& remote.doorIdx >= 0 ? "the guest works its door" : remote.exiting && remote.seatVeh == hv ? "the guest is getting out" : nil;
	if(!why) return false;
	static uint32 said;
	static int saidVeh;
	// always on (a clear runs every frame in some scripts)
	if(saidVeh != hv || !said || (int32)(NowMs() - said) > 1000){
		said = NowMs();
		saidVeh = hv;
		printf("[COOP] script clear leaves car %d alone: %s\n", hv, why);
	}
	return true;
}

// host: IS_POINT_OBSCURED_BY_A_MISSION_ENTITY (III's 14 uses: a mission car stuck for 8 s and off both screens is put on the nearest car node
// unless this says the node is taken). The guest's avatar is a mission char here (seated too: it rides in the guest's car), so a node at the guest
// counts as taken, where the host's own player (a random char) never does: the car is not put down on the guest. Log only.
void
CCoop::PointObscured(const CVector &at, int n, CEntity **found)
{
	if(!IsHostLinked() || n <= 0 || !found) return;
	const char *who = nil;
	for(int i = 0; i < n && !who; i++){
		CEntity *e = found[i];
		if(!e) continue;
		if(e == proxy) who = proxy->bInVehicle ? "the guest's avatar, seated" : "the guest's avatar";
		else if(e->IsVehicle() && IsGuestCar((CVehicle*)e)) who = "the guest's car";
	}
	if(!who) return;
	static uint32 said;
	if(CoopWithin(NowMs(), said, 1000)) return;	// a stuck car's script asks every frame
	said = NowMs();
	// always on
	printf("[COOP] script point %.1f %.1f %.1f is obscured by %s (a mission entity here): nothing is put down there\n",
		at.x, at.y, at.z, who);
}

// host: IS_CAR_IN_AIR_PROPER (m_nCollisionRecords == 0; the HJ and USJ stunt scripts on the car STORE_CAR_PLAYER_IS_IN_NO_SAVE stored) asked of
// the copy of the guest's car. That copy runs this game's physics step from the pose it was placed at (PlaceGuestCar), so its wheel and body
// contacts are this game's own of the guest's moment shown; the seated avatar is no contact (SkipContact). One line per change.
// The copy trails the guest's car: it takes off ~100 ms after the guest's own, past a stunt jump's start box (the script asks "in the air"
// inside a 3 m box at the ramp's end, with the guest's newest position), and the guest's jumps would never count. The answer is the
// guest's own game's: its car's contacts ride the state packet (vehHandbrake bit 1).
bool
CCoop::ScriptCarInAir(CVehicle *v, bool inAir)
{
	if(!IsHostLinked() || !v || !IsGuestCar(v)) return inAir;
	if(haveRemote && remote.guestVeh == HandleOfVehicle(v)) inAir = (remote.vehHandbrake & VHB_AIRBORNE) != 0;
	static int32 saidVeh;
	static int8 saidAir = -1;
	int32 h = HandleOfVehicle(v);
	if(saidVeh == h && saidAir == (int8)inAir) return inAir;
	saidVeh = h;
	saidAir = (int8)inAir;
	// always on
	printf("[COOP] script asks whether the guest's car %d is in the air: %d (z %.2f, %.1f m/s) at wall %u\n",
		h, (int)inAir, v->GetPosition().z, v->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S, NowMs());
	return inAir;
}

void
CCoop::ScriptCarState(CVehicle *v)	// a script command with no event of its own changed v (SET_CAR_ONLY_DAMAGED_BY_PLAYER)
{
	if(IsHostLinked() && IsGuestCar(v) && host.guestCurSeat == 0) SendScriptCarState(v, "a script command changed it");
}

bool
CCoop::IsPlayersCar(CEntity *e)
{
	return e && e->IsVehicle() && IsGuestCar((CVehicle*)e);
}

// host: the guest driving v pressed its car gun while v carries a bomb to arm; the press travels as the gun shot counter
bool
CCoop::GuestCarGun(CVehicle *v)
{
	if(!IsGuestCar(v) || !v->IsCar()) return false;
	// presses from another car (a drive-by) are spent
	if(host.gunShotsVeh != host.guestCurVeh){
		host.gunShotsVeh = host.guestCurVeh;
		host.gunShotsSeen = remote.gunShots;
	}
	int bomb = ((CAutomobile*)v)->m_bombType;
	if(host.guestCurSeat != 0 || bomb != CARBOMB_TIMED && bomb != CARBOMB_ONIGNITION){
		float lr, ud;
		// a press that arms nothing and fires no gun here is spent: kept, it would arm a bomb fitted later with no press, or
		// fire the Rhino the moment the guest became its gunner
		if(!(CarHasGun(v) && GuestGunAngles(v, &lr, &ud)))
			host.gunShotsSeen = remote.gunShots;
		return false;
	}
	if(remote.gunShots == host.gunShotsSeen) return false;
	host.gunShotsSeen = remote.gunShots;
	printf("[COOP] guest pressed the car gun in its car: arming the bomb here\n");
	return true;
}

void
CCoop::CarGunPressed(void)
{
	if(IsGuest()) guest.gunShots++;
}
