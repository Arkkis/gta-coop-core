// The other player's avatar: the proxy ped and its car, seats, steals, car entry/exit, aim and shots.
#include "coop_internal.h"
#include "coop_multi.h"
#include "RwHelper.h"
#include "CdStream.h"
#include "Directory.h"
#include "FileMgr.h"
#include <dirent.h>
#include "CutsceneObject.h"
// distances (metres)
#define COOP_AV_BEHIND_M 5.0f	// the avatar this far off its state, beyond what its speed explains, is out of place
#define COOP_AV_DOOR_SNAP_M 20.0f	// at a car door: further off than this it is put there, nearer it is pulled
#define COOP_GUEST_CAR_WARP_M 5.0f	// the guest's car moved this far by the host is a warp, and the guest is there within it

// test switches, read once (release reads none: TestEnv)
static const bool hitLog = LogEnv("COOP_HITLOG") != nil;	// every hit this player takes, with its state
static const char *const seatBlip = TestEnv("COOP_SEATBLIP");	// ms after seating: one packet without the guest's seat
static const bool holdExit = TestEnv("COOP_HOLD") != nil;	// the exit key counts as held for the steal watch

// holding the enter key this long at a car's door turns the entry into a steal of the driver seat
#define COOP_STEAL_HOLD_MS 600

static uint8 StatusAfterSeating(CVehicle *v, uint8 fallback);
static void HealAdriftAvatar(CVehicle *v, int seat);
CVector lastShotAt;	// end of the local player's last instant-hit shot
bool haveShot;
int32 watchVehRef = -1;	// vehicle the local player is entering as a passenger; holding the key turns it into a steal
static uint32 watchStart;

int
HandleOfVehicle(CVehicle *v)	// host-world handle, shared by both games
{
	if(!v) return -1;
	if(isHost) return CPools::GetVehicleRef(v);
	MirrorVeh *m = FindMirrorVeh(v);
	return m ? m->id : -1;
}

int
LocalClaim(void)	// vehicle the local player sits in or is walking to
{
	CPed *me = FindPlayerPed();
	if(!me) return -1;
	if(CVehicle *v = FindPlayerVehicle()) return HandleOfVehicle(v);
	switch(me->m_nPedState){
	case COOP_PED_SEEK_CAR: case COOP_PED_ENTER_CAR: case COOP_PED_CARJACK:
		return HandleOfVehicle(me->m_carInObjective);
	default: break;
	}
	return -1;
}

void
RemoveProxy(void)
{
	avatarUndressed = false;
	if(proxy){
		if(proxy->bInVehicle && proxy->m_pMyVehicle) SeatRemove(proxy->m_pMyVehicle, proxy);
		CWorld::Remove(proxy);
		delete proxy;
		proxy = nil;
	}
}

// ---------------------------------------------------------------- hits on the avatar: the other player's game takes them
// A punch, a bullet, a blast or a car on the other player's avatar is not applied to the avatar (a puppet: its health means nothing, its
// reaction anims are not the player's); it goes to that player's game as a hit (weapon, damage, body part, direction) and is taken
// there by the real player with the engine's own reaction: the fight-defend anim for a blow, the hit-by-gun anim for a bullet, a fall
// when a blow takes it under 20 health. Friendly fire works both ways. Host: every hit on the guest's avatar (police, gangs, the host); guest: only its own
// player's on the host's avatar (the host's world hits the host itself).
static bool applyingRemoteHit;
static bool remoteWasOnFire;	// the other player was burning in its own game at the last MirrorAvatarFire
static bool avatarFireMirrored;	// the other player burns in its own game: flames on the avatar, no damage from them

bool CCoop::ApplyingRemoteHit(void) { return applyingRemoteHit; }

bool
CCoop::AvatarHit(CPed *victim, CEntity *by, int weapon, float damage, int piece, int dir)
{
	if(victim && victim != proxy && isHost && CoopMultiOtherHit(victim, by, weapon, damage, piece, dir)) return true;
	if(applyingRemoteHit || !IsLinked() || !proxy || victim != proxy) return false;
	CPed *me = CCoop::RealHostPed();
	bool fromPlayer = by && me && (by == me || (me->bInVehicle && by == me->m_pMyVehicle));
	if(!isHost && !fromPlayer) return true;	// guest: only its own player's hits on the host's avatar are real
	// the copy of a ped the guest owns: its shots are only shown here (the guest's own game took them)
	if(isHost && by && FindOwnedPed(by)) return true;
	// the other player burns in its own game: that fire hurts it there (lit here first, the avatar's own fire would hurt it twice)
	if(weapon == COOP_WEAPON_FLAMETHROWER && (avatarFireMirrored || remote.onFire)) return true;
	// a blast is taken by the player's own game: the guest's own, and the host's replayed there (ApplyExpl); on the guest the host's copy
	// of the guest's blast hurts the host. Forwarding the host's blasts too would hurt a guest on foot twice
	if(weapon == COOP_WEAPON_EXPLOSION) return true;
	// a car's hit is the player's own game's (its copies of the cars hit it there): the avatar here is drawn ~180 ms in the past, so a car
	// that passed beside the guest on its screen would run the avatar over here and kill it
	if(weapon == COOP_WEAPON_RAMMEDBYCAR || weapon == COOP_WEAPON_RUNOVERBYCAR) return true;
	// the player's own game drowns it or hurts its fall; the avatar, placed a little late, would slip off a moving boat's deck into the water
	// here every tick
	if(weapon == COOP_WEAPON_DROWNING || weapon == COOP_WEAPON_FALL) return true;
	// the guest's attacker: its followers go for it
	if(isHost && by && by->IsPed() && !fromPlayer && !((CPed*)by)->IsPlayer() && (!host.sensor || ((CPed*)by)->m_leader != host.sensor)){
		host.link.fightPed = CPools::GetPedRef((CPed*)by);
		host.link.fightAt = NowMs();
	}
	CoopEvent e = {};
	e.kind = EV_PLAYERHIT;
	EvPlayerHit &h = e.phit;
	h.weapon = weapon;
	h.piece = piece;
	h.dir = dir;
	h.damage = damage;
	h.fromPlayer = fromPlayer;
	h.kind = CoopWeaponIsMelee(weapon) ? HITKIND_MELEE : CoopWeaponIsGun(weapon) ? HITKIND_GUN : HITKIND_OTHER;
	QueueEvent(e);
	printf("[COOP] hit on the %s's avatar: weapon %d damage %.1f piece %d dir %d (%s), sent as hit %u\n",
		OtherName(), weapon, damage, piece, dir, fromPlayer ? "this player" : "the world", e.seq);
	return true;
}

void
ApplyPlayerHit(const EvPlayerHit &h, uint32 seq)
{
	CPlayerPed *me = FindPlayerPed();
	{
		if(!me || me->DyingOrDead() || !me->m_rwObject) return;
		// off the wire: the whole eWeaponType (explosions, fire, a car) and the ped pieces
		if(h.weapon > COOP_WEAPON_UNIDENTIFIED || h.piece > PEDPIECE_HEAD) return;
		applyingRemoteHit = true;
		CEntity *by = h.fromPlayer && proxy ? (CEntity*)proxy : nil;
	// the blow lands: the engine's reaction
	if(h.kind == HITKIND_MELEE && !me->bInVehicle && me->IsPedInControl()) me->StartFightDefend(h.dir, HITLEVEL_MEDIUM, 0);
		if(h.kind == HITKIND_GUN && !me->bInVehicle && me->m_nHitAnimDelayTimer < CTimer::GetTimeInMilliseconds()){
			me->ClearAttackByRemovingAnim();
			if(CAnimBlendAssociation *a = CAnimManager::AddAnimation(me->GetClump(), COOP_ANIMGRP_STD,
				AnimationId(CoopAnimHitByGun(h.dir & 3)))){
				a->blendAmount = 0.0f;
				a->blendDelta = 8.0f;
			}
			me->m_nHitAnimDelayTimer = CTimer::GetTimeInMilliseconds() + 1000;
		}
		if(coopAudit)
			printf("[COOP] hit %u reaction: %s (weapon %d, in control %d, state %d)\n",
				seq, h.kind == HITKIND_MELEE ? "defend" : h.kind == HITKIND_GUN ? "flinch" : "none", h.weapon, (int)me->IsPedInControl(), me->m_nPedState);
		float before = me->m_fHealth, armourBefore = me->m_fArmour;
		if(coopAudit || hitLog)
			printf("[COOP] taking hit %u: collision %d canBeDamaged %d meleeProof %d state %d armour %.0f, onlyByPlayer %d dying %d focus player %d\n",
				seq,
				(int)me->bUsesCollision,
				(int)me->m_bCanBeDamaged,
				(int)me->bMeleeProof,
				me->m_nPedState,
				me->m_fArmour,
				(int)me->bOnlyDamagedByPlayer,
				(int)me->DyingOrDead(),
				(int)(FindPlayerPed() == me));
		me->InflictDamage(by, (eWeaponType)h.weapon, h.damage, (ePedPieceTypes)h.piece, h.dir);
		if(h.kind == HITKIND_MELEE && !me->bInVehicle && me->m_fHealth < 20.0f && before >= 20.0f && !me->DyingOrDead())
			me->SetFall(0, (AnimationId)CoopAnimHighImpact(h.dir & 3), 0);
		applyingRemoteHit = false;
		printf("[COOP] hit %u taken from the %s's game: weapon %d damage %.1f (%s), health %.0f -> %.0f, armour %.0f -> %.0f\n",
			seq, OtherName(), h.weapon, h.damage, h.fromPlayer ? "its player" : "its world", before, me->m_fHealth,
			armourBefore, me->m_fArmour);
	}
}

// An avatar on foot that is not where its player is (both on foot, no entry or exit under way) for a second: whatever left it standing
// (an UpdateProxy early return, a seat lost without a placing), it is named here and put at its player. Both sides, before PlaceAvatar.
static void
HealStrayAvatar(void)
{
	uint32 &since = coopLink.avatarStraySince;
	static uint32 lastSaid;
	// a cutscene: nothing places the avatar while it runs, and its second would count from inside one
	if(!proxy || proxy->bInVehicle || !haveRemote || coopState != COOP_LINKED || CCutsceneMgr::IsRunning()){
		since = 0;
		return;
	}
	bool otherSeated = isHost ? (remote.guestVeh >= 0 || host.guestCurVeh >= 0) : remote.seatVeh >= 0;
	if(otherSeated || remote.pedState == COOP_PED_DIE || remote.pedState == COOP_PED_DEAD || remote.pedState == COOP_PED_DRAG_FROM_CAR
		|| proxy->m_nPedState == COOP_PED_DRAG_FROM_CAR){
		since = 0;
		return;
	}
	CVector pos = WireVec(remote.pedPos);
	float d = (proxy->GetPosition() - pos).Magnitude();
	float speed = WireVec(remote.vel).Magnitude() * 50.0f;	// m/s (vel is per 20 ms step)
	// drawn AvatarDelay() in the past: a fast fall or slide is legitimately that far behind the newest state (a 50 m drop would be healed on the way
	// down)
	if(d < COOP_AV_BEHIND_M + speed * AvatarDelay() / 1000.0f * 1.5f){
		since = 0;
		return;
	}
	uint32 now = NowMs();
	if(!since){
		since = now;
		return;
	}
	if((since && (int32)(now - since) < 1000)) return;
	if(CoopEveryAt(now, lastSaid, 5000)){
		// always on
		printf("[COOP] avatar adrift on foot: %.1f m from its player (state %d, remote state %d, moving list %d, in world %d, visible %d, clump %d, cutscene %d, world processing off %d): placed at its player\n",
			d, proxy->m_nPedState, remote.pedState, proxy->m_movingListNode != nil, proxy->m_entryInfoList.first != nil,
			(int)proxy->bIsVisible, proxy->m_rwObject != nil, (int)CCutsceneMgr::IsRunning(), (int)CWorld::bProcessCutsceneOnly);
	}
	since = 0;
	proxy->SetPosition(pos);
}
// the puppet's anims (the other player's walk-up, door and get-in) go when the avatar is put in a seat: left on, held at blend 1 with
// nothing ending them, they would mix with the engine's sit anim and the avatar would sit sideways toward the passenger seat, low
static void
ClearPuppetAnims(CPed *p)
{
	if(!p || !p->m_rwObject) return;
	for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(p->GetClump()); a; a = RpAnimBlendGetNextAssociation(a)){
		FadeAndDelete(p, a, -1000.0f);
		a->blendAmount = 0.0f;
	}
	p->m_pVehicleAnim = nil;
}

static bool avatarPuppet;	// the avatar is on foot and plays the other player's whole animation set (ApplyAnimSet): the engine picks none for it

static bool
AvatarCarWork(void)	// the other player is at a car door, getting out or seated: the newest state, not the past one
{
	return remote.seatVeh >= 0 || remote.pedState == COOP_PED_ENTER_CAR || remote.pedState == COOP_PED_CARJACK
		|| remote.pedState == COOP_PED_EXIT_CAR || remote.pedState == COOP_PED_DRAG_FROM_CAR || remote.pedState == COOP_PED_OPEN_DOOR
		|| remote.pedState == COOP_PED_STEAL_CAR || remote.pedState == COOP_PED_SEEK_CAR;
}

// host: the avatar placed by hand gets its frame and, skinned, its bones there too: they follow only when it is drawn, so off the host's
// screen a ped's line of sight to its chest would miss (a far-away guest would never be shot)
static void
ResortAvatar(void)
{
	if(!isHost) return;
	proxy->GetMatrix().UpdateRW();	// its frame too: a ped aims at the avatar's chest bone (world space), which would stay at the old spot
	proxy->UpdateRwFrame();
}

// How old the other player's newest state is, at most COOP_AV_AGE_MAX_MS (a state that long ago is not carried on further)
static int32
RemoteAgeMs(void)
{
	return Min(COOP_AV_AGE_MAX_MS, (int32)(NowMs() - remoteAtMs));
}

// the avatar's pose for this frame: interpolated (on foot) or the newest state's
static void
PoseAvatar(bool afterStep)
{
	CVector pos;
	float heading;
	const AvState *as = nil;
	int32 age = 0;
	if(!AvatarCarWork() && AvatarAt(pos, heading, &as, age)){
		proxy->m_fRotationCur = proxy->m_fRotationDest = heading;
		if(afterStep){
			proxy->SetPosition(pos);
			proxy->SetHeading(heading);
			ResortAvatar();
		}
		if(avatarPuppet) ApplyAnims(proxy, as->numAnims, as->anims, age);
		return;
	}
	if(avatarPuppet) ApplyAnimSet(proxy, remote, RemoteAgeMs());
}

// UpdateProxy wants the avatar placed at the other player this frame (done in PlaceAvatar, after the world step)
static bool avatarFollow;

// guest: the host's avatar sits in the mirror of the car the host sits in (its seat from the state packet), from the moment
// the host is seated until its exit starts; walking up, the door, the get-in and the exit are the host's own anims at the host's ped position
// (on foot, ApplyAnimSet). The mirror's own occupant copy of the host is not used then (SyncOccupant), so the avatar is never swapped for it.
static bool
GuestPuppetSeat(void)
{
	CVehicle *mine = FindPlayerVehicle() ? FindPlayerVehicle() : FindPlayerPed() ? FindPlayerPed()->m_carInObjective : nil;
	// the local player is pulling the host's avatar out, or taking over its seat
	if(proxy && proxy->m_pMyVehicle
		&& (proxy->m_nPedState == COOP_PED_DRAG_FROM_CAR || (proxy->m_nPedState == COOP_PED_EXIT_CAR && proxy->m_pMyVehicle == mine))){
		MirrorVeh *jm = FindMirrorVeh(proxy->m_pMyVehicle);
		if(jm && guest.jackedVeh != jm->id && (!guest.jackedAt || (int32)(NowMs() - guest.jackedAt) > 1000))
			printf("[COOP] steal: pulling the host's avatar out of %d\n", jm->id);
		guest.jackedVeh = jm ? jm->id : -1;
		guest.jackedAt = NowMs();
	}
	if(guest.jackedVeh >= 0 && ((!guest.jackedAt || (int32)(NowMs() - guest.jackedAt) > 4000) || remote.seatVeh < 0)) guest.jackedVeh = -1;
	if(guest.jackedVeh >= 0) return true;	// the engine plays the drag out; the host's side follows within a moment
	bool seated = remote.seatVeh >= 0 && !remote.exiting && remote.pedState != COOP_PED_EXIT_CAR;
	MirrorVeh *mv = seated ? FindMirrorVehById(remote.seatVeh) : nil;
	if(mv && proxy && (mv->veh->IsCar() || mv->veh->IsBike() || mv->veh->IsBoat())){
		if(!(proxy->bInVehicle && proxy->m_pMyVehicle == mv->veh)){
			if(proxy->bInVehicle && proxy->m_pMyVehicle) SeatRemove(proxy->m_pMyVehicle, proxy);
			int seat = Clamp((int)remote.seatIdx, 0, COOP_VEH_SEATS - 1);
			CPed *occ = seat == 0 ? mv->veh->pDriver : mv->veh->pPassengers[seat - 1];
			if(occ == FindPlayerPed()) return true;	// that seat is mine here: wait for the host's side to settle it
			if(occ && occ != proxy){	// the mirror's copy of the host (or a stale passenger) holds the seat
				SeatRemove(mv->veh, occ);
				for(int k = 0; k < COOP_VEH_SEATS; k++) if(mv->occ[k] == occ) mv->occ[k] = nil;
				if(IsAvatarModel(occ->GetModelIndex()) && FindMirrorPed(occ)){
					MirrorPed *om = FindMirrorPed(occ);
					ForgetPed(occ);
					CPopulation::RemovePed(occ);
					om->ped = nil;
				}else{
					EjectPedBesideCar(mv->veh, occ);
				}
			}
			// undressed (no model): seated once dressed again, as on the host (WarpPedIntoCar reaches for its clump)
			if(!proxy->m_rwObject) return true;
			uint8 st = mv->veh->GetStatus();
			ClearPuppetAnims(proxy);
			WarpSeat(proxy, mv->veh, seat);
			// WarpPedIntoCar switches on AI or player control; the mirror stays as it was (placed from the network, or mine)
			mv->veh->SetStatus(st);
			proxy->bIsVisible = true;
			printf("[COOP] host avatar sits in mirror %d seat %d at wall %u\n", mv->id, seat, NowMs());
		}else
			HealAdriftAvatar(mv->veh, Clamp((int)remote.seatIdx, 0, COOP_VEH_SEATS - 1));
		return true;
	}
	// the host's exit started (or it is out): on foot now, its own exit anims
	if(proxy && proxy->bInVehicle && proxy->m_pMyVehicle && !proxy->m_pMyVehicle->IsTrain()){
		CVehicle *v = proxy->m_pMyVehicle;
		proxy->m_pVehicleAnim = nil;
		SeatRemove(v, proxy);
		proxy->SetPedState(COOP_PED_NONE);
		proxy->bUsesCollision = false;
		printf("[COOP] host avatar out of mirror %d at wall %u\n", HandleOfVehicle(v), NowMs());
	}
	return false;
}

void
CCoop::AvatarUndress(int model)
{
	// with the model gone the ped's hit col model is freed: a line-of-sight test against the avatar would crash (the script takes the player out of the world
	// too) An avatar in another skin keeps its model: a mission's UNDRESS_CHAR would take its model off a guest riding a bike, and the bike would read its
	// rider's nil clump.
	if(!proxy || avatarUndressed || proxy->GetModelIndex() != model) return;
	avatarUndressed = true;
	proxy->DeleteRwObject();
	if(!proxy->bInVehicle) CWorld::Remove(proxy);
	// seated peds are still processed (CPed::ProcessControl on no model crashed the host while the guest drove)
	else proxy->RemoveFromMovingList();
}

// the avatar holds the other player's weapon
static void
AvatarWeapon(void)
{
	int mi = remote.weapon > 0
		&& remote.weapon < COOP_WEAPON_TYPES ? CWeaponInfo::GetWeaponInfo((eWeaponType)remote.weapon)->m_nModelId : -1;
	// on foot the weapon is in its hand again: a seat took the model off (CPed::RemoveWeaponWhenEnteringVehicle) and the puppet's way out
	// never puts it back (a guest out of a car held its grenades with none in hand)
	bool handEmpty = proxyWeapon == remote.weapon && mi > 0 && !proxy->bInVehicle && !proxy->m_pWeaponModel;
	if(proxyWeapon != remote.weapon || handEmpty){
		// in hand once loaded (an unloaded model crashed AddWeaponModel)
		if(mi > 0 && !CStreaming::HasModelLoaded(mi)){
			CStreaming::RequestModel(mi, STREAMFLAGS_DONT_REMOVE);
			return;
		}
		printf("[COOP] avatar weapon %d -> %d (model %d loaded %d)\n",
			proxyWeapon, remote.weapon, remote.weapon > 0 ? CWeaponInfo::GetWeaponInfo((eWeaponType)remote.weapon)->m_nModelId : -1,
			remote.weapon > 0 ? (int)CStreaming::HasModelLoaded(CWeaponInfo::GetWeaponInfo((eWeaponType)remote.weapon)->m_nModelId) : -1);
		proxyWeapon = remote.weapon;
		HoldWeapon(proxy, proxyWeapon);
		// what is in its hand now: a weapon mod's switch logic or randomizer would leave another gun there
		printf("[COOP] avatar holds weapon %d (the other player's %d)\n", CoopLogWeapon(proxy->GetWeapon()->m_eWeaponType),
			CoopLogWeapon(proxyWeapon));
	}
}

// Host: the guest pressed its detonator: its own remote bombs go off, else on a mission the host's (the script rigs those to the host player).
static void
AvatarDetonate(void)
{
	int own = 0;	// remote bombs a bomb shop fitted for the guest: rigged to its stand-in (the garage ran with it as the player)
	if(host.sensor) for(int i = CPools::GetVehiclePool()->GetSize() - 1; i >= 0; i--){
		CVehicle *bv = CPools::GetVehiclePool()->GetSlot(i);
		if(bv && bv->IsCar() && ((CAutomobile*)bv)->m_bombType == CARBOMB_REMOTE && ((CAutomobile*)bv)->m_pBombRigger == host.sensor)
			own++;
	}
	CCoop::guestDetonates = true;	// (VC: the host's own remote grenades stay; the guest's are its game's and come as explosions)
	// its own go off, and only those: the host's own shop bomb is the host's to set off (else it blows at the guest's press, the guest's
	// never does)
	if(own){
		printf("[COOP] the guest used its detonator: its own %d remote bomb(s) go off\n", own);
		CWorld::UseDetonator(host.sensor);
	}else if(CTheScripts::IsPlayerOnAMission()){	// a mission's script rigged the bomb, to the host player
		printf("[COOP] the guest used its detonator: the host's remote bombs go off (on a mission)\n");
		CWorld::UseDetonator(FindPlayerPed());
	}else printf("[COOP] the guest used its detonator with no bomb of its own: the host's shop bomb stays the host's\n");
	CCoop::guestDetonates = false;
}

// Both sides: one shot of the other player's, from the avatar's hand at its weapon's muzzle (beside the car for a car's drive-by).
static void
FireAvatarShot(void)
{
	CWeapon *w = proxy->GetWeapon();
	CWeaponInfo *info = CWeaponInfo::GetWeaponInfo(w->m_eWeaponType);
	// first person too: the sender's aim anim is held there (ReadAnimSet), so the hand holds the gun up
	CVector firePos = info->m_vecFireOffset;
	// the sniper rifle's offset (0 0.66 0.05) is not along the hand: the game only fires it from the camera.
	if(w->m_eWeaponType == COOP_WEAPON_SNIPERRIFLE)
		firePos = CWeaponInfo::GetWeaponInfo(COOP_WEAPON_M16)->m_vecFireOffset;	// The M16's: the same grip, a barrel about as long
	CVehicle *v = proxy->bInVehicle ? proxy->m_pMyVehicle : nil;
	// a drive-by: from beside the car on the side it shot to, as CWeapon::FireInstantHitFromCar (the hand would hit the car)
	if(v && v->IsCar()){
		float side;
		firePos = DriveByFirePos(proxy, v, WireVec(remote.shotAt), side);
		static uint32 said;
		if(CoopEvery(said, 1000)){
			printf("[COOP] avatar drive-by shot out of the %s of %d\n", side < 0.0f ? "left" : "right", HandleOfVehicle(v));
		}
	}else{
		proxy->TransformToNode(firePos, COOP_PED_HANDR);
		static uint32 saidSeat;
		// a bike's rider or pillion, a boat's driver
		if(v && CoopEvery(saidSeat, 1000)){
			printf("[COOP] avatar shot from its seat on vehicle %d (weapon %d)\n",
				HandleOfVehicle(v), CoopLogWeapon(w->m_eWeaponType));
		}
	}
	FireCopy(proxy, w, firePos);
}

// the other player's shots, each once, from the avatar's hand at its weapon's muzzle (a ped's attack fires there too). Fire(proxy, nil) every
// frame while `firing` was set made every gun a fast pistol, its bullets starting 0.6 m above the avatar's middle (its head)
static void
AvatarShots(void)
{
	int n = NewShots(coopLink.shotsSeen, coopLink.shotsKnown, remote.shotCount);
	eWeaponFire kind = proxyWeapon != COOP_WEAPON_UNARMED ? CWeaponInfo::GetWeaponInfo((eWeaponType)proxyWeapon)->m_eWeaponFire
		: WEAPON_FIRE_MELEE;
	// the guest pressed its detonator (a "projectile" weapon): the bombs the script armed are the host player's (ARM_CAR_WITH_BOMB rigs
	// them to it)
	if(isHost && proxyWeapon == COOP_WEAPON_DETONATOR && n > 0){
		AvatarDetonate();
		return;
	}
	// host: the guest's rockets and grenades are its copies in flight (ApplyProjectiles) and its explosion events; the avatar's own rocket
	// would start at its feet, blow up there and its blast kill the guest. The guest still fires the host's (they are not sent)
	if(isHost && kind == WEAPON_FIRE_PROJECTILE) n = 0;
	if(kind != WEAPON_FIRE_MELEE)
		for(int i = 0; i < Min(n, 3); i++)
			FireAvatarShot();
}

// the other player seated in a car: its gun, its lean out of the window (the drive-by anim in its anim set) and its drive-by shots
static void
AvatarDriveBy(void)
{
	if(!proxy || !proxy->bInVehicle || !proxy->m_pMyVehicle || !proxy->m_rwObject) return;
	// VC: riding pillion, the free aim
	if(GameAvatarSeatAim()){
		AvatarWeapon();
		AvatarShots();
		return;
	}
	if(!proxy->m_pMyVehicle->IsCar() && !proxy->m_pMyVehicle->IsBoat()){	// (a boat's drive-by is a car's)
		// VC: at a bike's handlebars, while its player plays the bike's drive-by (its anim set shows the pose)
		if(GameAvatarRiderDriveBy()){
			AvatarWeapon();
			AvatarShots();
		}
		return;
	}
	// only while its player leans out to shoot: a boat's driver stands in view, gun in hand the whole ride otherwise
	if(proxy->m_pMyVehicle->IsBoat()){
		bool leans = false;
		for(int i = 0; i < Min((int)remote.numAnims, COOP_MAX_ANIMS); i++)
			leans |= remote.anims[i].group == COOP_ANIMGRP_STD && remote.anims[i].id >= COOP_ANIM_CAR_DRIVEBY_LEFT
				&& remote.anims[i].id <= COOP_ANIM_CAR_DRIVEBY_RIGHT;
		if(!leans) return;
	}
	AvatarWeapon();
	for(int id = COOP_ANIM_CAR_DRIVEBY_LEFT; id <= COOP_ANIM_CAR_DRIVEBY_RIGHT; id++){
		bool on = false;
		for(int i = 0; i < Min((int)remote.numAnims, COOP_MAX_ANIMS); i++)
			on |= remote.anims[i].group == COOP_ANIMGRP_STD && remote.anims[i].id == id;
		CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(proxy->GetClump(), id);
		if(on && (!a || a->blendDelta < 0.0f)){
			CAnimManager::AddAnimation(proxy->GetClump(), COOP_ANIMGRP_STD, (AnimationId)id);
			if(id == COOP_ANIM_CAR_DRIVEBY_RIGHT) GameSeatDriveByPose(proxy);
		}else if(!on && a)
			a->blendDelta = -1000.0f;
	}
	AvatarShots();
}

// Both sides: logs the enter/exit steps of this player and of the avatar, on change (compare these wall times across both logs).
static void
TraceEnterExit(void)
{
	auto &me = coopLink.meSeen, &av = coopLink.avSeen;
	bool m = FindPlayerPed() && FindPlayerPed()->bInVehicle, a = proxy && proxy->bInVehicle;
	bool md = FindPlayerPed() && FindPlayerPed()->EnteringCar(), ad = proxy && proxy->EnteringCar();
	if(m != me.in) printf("[COOP] player %s at wall %u\n", m ? "seated" : "out", NowMs());
	if(a != av.in) printf("[COOP] avatar %s at wall %u\n", a ? "seated" : "out", NowMs());
	if(md && !me.door) printf("[COOP] player at the door at wall %u\n", NowMs());
	if(ad && !av.door) printf("[COOP] avatar at the door at wall %u\n", NowMs());
	CPed *mp = FindPlayerPed();
	bool mg = mp && !mp->bInVehicle
		&& (mp->m_objective == OBJECTIVE_ENTER_CAR_AS_DRIVER || mp->m_objective == OBJECTIVE_ENTER_CAR_AS_PASSENGER);
	bool ag = proxy && !proxy->bInVehicle
		&& (proxy->m_objective == OBJECTIVE_ENTER_CAR_AS_DRIVER || proxy->m_objective == OBJECTIVE_ENTER_CAR_AS_PASSENGER);
	if(mg && !me.go) printf("[COOP] player heads for a car at wall %u\n", NowMs());
	if(ag && !av.go) printf("[COOP] avatar heads for a car at wall %u\n", NowMs());
	me.in = m;
	av.in = a;
	me.door = md;
	av.door = ad;
	me.go = mg;
	av.go = ag;
	// every state change of both, e.g. 44 driving, 50 carjack, 51 dragged from car, 52 enter, 54 exit
	int ms = mp ? mp->m_nPedState : -1, as = proxy ? proxy->m_nPedState : -1;
	if(ms != me.state)
		printf("[COOP] player state %d -> %d (objective %d) at wall %u, at %.1f %.1f %.1f\n",
			CoopLogState(me.state),
			CoopLogState(ms),
			mp ? mp->m_objective : -1,
			NowMs(),
			mp ? mp->GetPosition().x : 0.0f,
			mp ? mp->GetPosition().y : 0.0f,
			mp ? mp->GetPosition().z : 0.0f);
	if(as != av.state && !(as == COOP_PED_NONE && av.state == COOP_PED_NONE))
		printf("[COOP] avatar state %d -> %d (objective %d) at wall %u\n",
			CoopLogState(av.state), CoopLogState(as), proxy ? proxy->m_objective : -1, NowMs());
	me.state = ms;
	av.state = as;
}

// Both sides: a carjack the other player's game runs: on the host a ped of the host's pulled out by the guest, on either side this player.
static void
ApplyRemoteDrag(void)
{
	// the other player's game is pulling this player's avatar out of the car this player sits in (it carjacks it, from either door):
	// pulled out here at the same moment, as its avatar here runs no jack of its own
	CPed *me = FindPlayerPed();
	CVehicle *myv = me && me->bInVehicle ? me->m_pMyVehicle : nil;
	if(isHost && remote.dragVeh >= 0 && (remote.dragDoor & DRAG_HOST_PED)){
		CVehicle *jv = SafeVehAt(remote.dragVeh);
		int s = CoopDragSeat(remote.dragDoor);
		CPed *o = !jv ? nil : s == 0 ? jv->pDriver : s <= (int)ARRAY_SIZE(jv->pPassengers) ? jv->pPassengers[s - 1] : nil;
		// (a bike's rider and a passenger-door steal count too, not only a car's driver jacked at its door)
		if(o && !o->IsPlayer() && !CCoop::IsProxy(o) && o->m_nPedState == COOP_PED_DRIVING && !FindOwnedPed(o)){
			if(remote.dragDoor & DRAG_STEP_OUT) o->SetObjective(OBJECTIVE_LEAVE_CAR, jv);
			// the jacker's game sends the other passengers out at the drag (VC)
			else{
				o->SetBeingDraggedFromCar(jv, remote.dragDoor & DRAG_DOOR_MASK, (remote.dragDoor & DRAG_QUICK) != 0);
				GameJackPassengers(jv, o);
			}
			printf("[COOP] steal: ped %d pulled out of %d (seat %d, door %d%s) by the guest's avatar\n",
				CPools::GetPedPool()->GetIndex(o), remote.dragVeh, s, remote.dragDoor & DRAG_DOOR_MASK,
				(remote.dragDoor & DRAG_STEP_OUT) ? ", steps out" : "");
		}
	}
	if(remote.dragVeh >= 0 && !(remote.dragDoor & DRAG_HOST_PED) && myv && HandleOfVehicle(myv) == remote.dragVeh
		&& me->m_nPedState == COOP_PED_DRIVING){
		if(remote.dragDoor & DRAG_STEP_OUT) me->SetObjective(OBJECTIVE_LEAVE_CAR, myv);	// stepped out there, steps out here
		else me->SetBeingDraggedFromCar(myv, remote.dragDoor, false);
		printf("[COOP] steal: %s player pulled out of %d by the %s's avatar\n",
			MyName(), remote.dragVeh, OtherName());
	}
}

// Host: the guest carjacks a car a host ped drives: the car stops while the guest works its door, as for a jack in this game (it drove on
// here with the guest's jacker hanging on its door there, and the door swung shut on the moving car); the driver's speed comes back if the
// guest lets go before the drag
static void
HoldJackedCar(void)
{
	int32 &held = coopLink.jackHeldVeh;
	CVehicle *v = remote.pedState == COOP_PED_CARJACK && remote.doorVeh >= 0 ? SafeVehAt(remote.doorVeh) : nil;
	CPed *d = v ? v->pDriver : nil;
	bool hold = d && !d->IsPlayer() && !CCoop::IsProxy(d) && !FindOwnedVeh(v);
	int32 h = hold ? HandleOfVehicle(v) : -1;
	if(held >= 0 && held != h){
		CVehicle *was = SafeVehAt(held);
		CPed *wd = was ? was->pDriver : nil;
		if(wd && !wd->IsPlayer() && !CCoop::IsProxy(wd) && wd->m_nPedState == COOP_PED_DRIVING){
			was->AutoPilot.m_nCruiseSpeed = coopLink.jackHeldCruise;
			printf("[COOP] jack: car %d drives on (the guest let go of its door)\n", held);
		}
		held = -1;
	}
	if(!hold) return;
	if(held != h){
		held = h;
		coopLink.jackHeldCruise = v->AutoPilot.m_nCruiseSpeed;
		printf("[COOP] jack: car %d stops while the guest works its door (cruise %d)\n", h, v->AutoPilot.m_nCruiseSpeed);
	}
	v->AutoPilot.m_nCruiseSpeed = 0;
}

// Host, avatar present: the guest's avatar was killed here outright (an exploding car kills its occupants without a hit): the guest dies too.
static void
WatchAvatarDeath(void)
{
	bool &wasDead = host.link.avatarWasDead;
	// not when its car was deleted under it (~CVehicle flags every occupant PED_DEAD and for removal: a script's DELETE_CAR wasted the
	// guest)
	bool dead = proxy->DyingOrDead() && !proxy->bRemoveFromWorld;
	if(proxy->bRemoveFromWorld){
		static uint32 said;
		if(CoopEvery(said, 1000)){
			printf("[COOP] guest's avatar goes with its deleted car (not a death)\n");
		}
	}
	if(dead && !wasDead){
		host.killSeq++;
		host.guestWastedUntil = NowMs() + 1500;
		printf("[COOP] guest's avatar died (state %d, in vehicle %d)\n", proxy->m_nPedState, (int)proxy->bInVehicle);
	}
	wasDead = dead;
}

// Both sides, avatar present: the other player is alive again (respawned): its avatar is healed, or removed to be made anew.
static void
ReviveAvatar(void)
{
	int was = proxy->m_nPedState;
	// host: a guest avatar taken out of the wrecked car at 0 health would be killed again by the engine (the respawned guest dying a
	// second time at the hospital); guest: the host's avatar would lie dead at the explosion for ever and say its death line every frame
	proxy->m_fHealth = 1000.0f;
	// a fresh one is made at its player next frame (set back to idle in the wreck, the engine would kill it again every few frames)
	if(proxy->DyingOrDead()) RemoveProxy();
	printf("[COOP] the %s is alive again: its avatar %s (was state %d)\n",
		OtherName(), proxy ? "healed" : "made anew", was);
}

// Both sides: flames on the avatar while its player burns in its own game, put out when that one is.
static void
MirrorAvatarFire(void)
{
	if(!proxy) avatarFireMirrored = false;
	else if(remote.onFire && !proxy->m_pFire && !proxy->bInVehicle){
		PedState st = proxy->m_nPedState;
		// sets a flee and PED_ON_FIRE on a non-player: the avatar keeps following its player instead
		if(gFireManager.StartFire(proxy, nil, 0.8f, false)){
			proxy->ClearFlee();
			proxy->m_nPedState = st;
			proxy->bFireProof = true;
			avatarFireMirrored = true;
			if(coopAudit) printf("[COOP] avatar on fire (mirrored)\n");
		}
	}else if(!remote.onFire && avatarFireMirrored){
		PedState st = proxy->m_nPedState;
		if(proxy->m_pFire) proxy->m_pFire->Extinguish();
		proxy->m_nPedState = st;
		proxy->bFireProof = false;
		avatarFireMirrored = false;
		if(coopAudit) printf("[COOP] avatar fire out\n");
	}else if(!remote.onFire && remoteWasOnFire && proxy->m_pFire){
		// a fire here lit the avatar (its ticks lit the player there); the player's fire is out (water, time): so is the avatar's, else its
		// ticks would set the player alight again
		PedState st = proxy->m_nPedState;
		proxy->m_pFire->Extinguish();
		proxy->m_nPedState = st;
		printf("[COOP] avatar fire out: its player's went out\n");
	}
	remoteWasOnFire = proxy && remote.onFire;
}

// Both sides: the other player sits in a vehicle (the car carries the avatar, only its drive-by runs here); true when it does.
static bool
AvatarRidesSeated(void)
{
	if(!isHost && guest.guestActive && GuestPuppetSeat()){	// the host sits in a car: so does its avatar
		AvatarDriveBy();
		return true;
	}
	if(host.guestCurVeh >= 0){	// seated in a vehicle: the car carries the avatar
		AvatarDriveBy();
		return true;
	}
	return false;
}

// Both sides, no avatar yet: makes one at its player's position; false while the player skin is not loaded (no avatar this frame).
static bool
SpawnProxy(const CVector &pos)
{
	int avModel = AvatarModel();
	// the player skin is swapped out (cutscene) or still loading: the ctor would crash
	if(!CModelInfo::GetModelInfo(avModel)->GetRwObject()) return false;
	printf("[COOP] proxy spawned at %.1f %.1f %.1f\n", pos.x, pos.y, pos.z);
	proxy = new CCivilianPed(PEDTYPE_CIVMALE, avModel);	// looks like the player, as the other side sees itself
	proxyRef = CPools::GetPedRef(proxy);
	proxy->SetPosition(pos);
	proxy->SetOrientation(0.0f, 0.0f, 0.0f);
	proxy->m_nPedState = COOP_PED_NONE;
	proxy->bIsStanding = true;
	proxy->bCollisionProof = true;
	proxy->m_fHealth = 1000.0f;	// damage it takes is forwarded to the real player, so it never dies here
	proxy->CharCreatedBy = MISSION_CHAR;
	proxyWeapon = -1;
	CWorld::Add(proxy);
	return true;
}

// Both sides, avatar present: its gun raised and pointed, and its head turned, like the other player's.
static void
AimAvatar(void)
{
	// gun raised and pointed like the other player's (CPed::AimGun takes the pitch from CCoop::AvatarAimPitch)
	if(remote.act & COOP_ACT_AIM){
		float yaw = remote.aimYaw;
		// its rocket aim pose (WEAPON_sniper held, ReadAnimSet) points the launcher right of
		if(remote.pedState == COOP_PED_SNIPER_MODE && remote.weapon == COOP_WEAPON_ROCKETLAUNCHER)
			// the torso the IK turns: 40 degrees left, it points where the rocket flies (rendered: 20 and 30 still off to the side)
			yaw = CGeneral::LimitRadianAngle(yaw + DEGTORAD(40.0f));
		proxy->SetAimFlag(yaw);
	}
	else if(proxy->bIsAimingGun)
		proxy->ClearAimFlag();
	if(remote.act & COOP_ACT_LOOK)	// its head turns where the other player's does
		proxy->SetLookFlag(remote.lookYaw, true);
	else if(proxy->bIsLooking)
		proxy->ClearLookFlag();
}

// Both sides, avatar present, COOP_AUDIT: the avatar's aim and look on change, and once a second while it aims.
static void
AuditAvatarAim(void)
{
	uint32 &lastAim = coopLink.aimSaidAt;
	uint8 &lastAct = coopLink.aimActSeen;
	if((remote.act & (COOP_ACT_AIM | COOP_ACT_LOOK)) != lastAct || ((remote.act & COOP_ACT_AIM) && CoopLongAgo(NowMs(), lastAim, 1000))){
		lastAim = NowMs();
		lastAct = remote.act & (COOP_ACT_AIM | COOP_ACT_LOOK);
		printf("[COOP] avatar aim %d yaw %.2f pitch %.2f (pointed %d, arm %d) look %d yaw %.2f (looking %d, dir %.2f)\n",
			(int)!!(remote.act & COOP_ACT_AIM), remote.aimYaw, remote.aimPitch,
			(int)!!(proxy->m_pedIK.m_flags & CPedIK::GUN_POINTED_SUCCESSFULLY), (int)!!(proxy->m_pedIK.m_flags & CPedIK::AIMS_WITH_ARM),
			(int)!!(remote.act & COOP_ACT_LOOK), remote.lookYaw, (int)proxy->bIsLooking, proxy->m_fLookDirection);
	}
}

// Both sides, avatar present: hidden while its player is in another interior, or outdoors while this player is inside.
static void
ShowAvatarByArea(void)
{
	// its player is in another interior, or outdoors while I am inside: peds are drawn in every area, and an interior can lie on its own
	// street's coordinates (VC's hotel: the avatar would stand in the lobby's wall, or on the pavement seen from the lobby)
	bool elsewhere = remote.area != CoopArea();
	if(elsewhere != coopLink.avatarElsewhere){
		coopLink.avatarElsewhere = elsewhere;
		// always on
		printf("[COOP] avatar %s: its player is in area %d, I am in area %d\n",
			elsewhere ? "hidden" : "shown again", (int)remote.area, (int)CoopArea());
	}
	proxy->bIsVisible = !(remote.hidden & HID_SCRIPT) && !elsewhere;	// (hidden: its player's script made it invisible)
}

// Both sides, avatar present: its collision, off while it works a car door (carWork) or stands in a car body, and its gait.
static void
SetAvatarCollisionAndGait(bool carWork)
{
	{	// placed where its player is, every frame: inside a car here (its player stood clear of that car's copy there) the physics could
		// never part them, and the car would be "stuck" and shoved until it flipped and blew up
		CEntity *e = CWorld::TestSphereAgainstWorld(proxy->GetPosition() + CVector(0.0f, 0.0f, 0.3f), 0.45f, proxy, false, true, false,
			false, false, false);
		if(e && e->IsVehicle()) carWork = true;
	}
	// on foot it must be shootable (damage and bullets ignore peds without collision); seated, the engine turns it off; at a car door it
	// must not push the car
	proxy->bUsesCollision = !carWork;
	float ms = remote.moveSpeed/50.0f;	// the player's own walk/run blend: under 1 it walks, from 1 it runs (CPlayerPed::SetRealMoveAnim)
	eMoveState gait = remote.moveState == COOP_MOVE_SPRINT ? COOP_MOVE_SPRINT : ms < 0.05f ? COOP_MOVE_STILL : ms < 1.0f ? COOP_MOVE_WALK
		: COOP_MOVE_RUN;
	proxy->m_nMoveState = gait;
	proxy->m_nStoredMoveState = gait;	// the anims are the player's own set; the AI of others still reads the move state
}

void
UpdateProxy(void)
{
	avatarPuppet = false;	// set again below on the on-foot path
	TraceEnterExit();
	if(!haveRemote || coopState != COOP_LINKED){
		RemoveProxy();
		return;
	}
	// the engine deleted it after all
	if(proxy && !PedAlive(proxy, proxyRef)){
		proxy = nil;
		avatarUndressed = false;
	}
#ifdef COOP_TESTHOOKS
	DoorAudit("avatar-frame");
#endif
	ApplyRemoteDoor();	// the door the other player works, on this game's copy of the car
#ifdef COOP_TESTHOOKS
	DoorAudit("remotedoor");
#endif
	{
		// the other player's own ped state, on change (its avatar no longer runs states of its own)
		int &lastRemoteState = coopLink.remoteStateSeen;
		if(remote.pedState != lastRemoteState){
			printf("[COOP] remote ped state %d -> %d at wall %u\n", CoopLogState(lastRemoteState), CoopLogState(remote.pedState), NowMs());
			lastRemoteState = remote.pedState;
		}
		ApplyRemoteDrag();
		if(isHost) HoldJackedCar();
	}
#ifdef COOP_TESTHOOKS
	DoorAudit("drag");
#endif
	if(isHost && proxy) WatchAvatarDeath();
	// the other player is alive again (respawned): its avatar too
	if(proxy && (proxy->m_fHealth < 1.0f || proxy->DyingOrDead()) && !(isHost && remote.guestDead) && remote.pedState != COOP_PED_DIE
		&& remote.pedState != COOP_PED_DEAD){
		ReviveAvatar();
	}
	// one death line, not one a frame while it lies there
	if(proxy && proxy->DyingOrDead() && proxy->m_lastQueuedSound == SOUND_PED_DEATH) proxy->m_queuedSound = SOUND_NO_SOUND;
	MirrorAvatarFire();
	if(AvatarRidesSeated()) return;
	// pulled out of a car by a carjack: the engine plays it out before the avatar follows the other player again
	uint32 &draggedAt = coopLink.draggedAt;
	if(proxy && proxy->m_nPedState == COOP_PED_DRAG_FROM_CAR){
		if(!draggedAt) draggedAt = NowMs();
		if(draggedAt && (int32)(NowMs() - draggedAt) < 4000) return;
	}else
		draggedAt = 0;
	if(proxy && GameAvatarRide())
		return;
	CVector pos = WireVec(remote.pedPos);
	if(!proxy && !SpawnProxy(pos)) return;
	// the position itself is set after the world step (PlaceAvatar): placed before it, the avatar would be a frame behind what this frame draws
	avatarFollow = true;
	proxy->m_fRotationCur = proxy->m_fRotationDest = remote.pedHeading;
	proxy->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
	proxy->m_nPedState = COOP_PED_NONE;
	avatarPuppet = remote.numAnims > 0 && proxy->m_rwObject;
	PoseAvatar(false);	// before the world step too: it animates from the right set (applied again after it, PlaceAvatar)
	AvatarWeapon();
	AimAvatar();
	if(coopAudit) AuditAvatarAim();
	AvatarShots();
	bool carWork = (remote.pedState == COOP_PED_ENTER_CAR || remote.pedState == COOP_PED_CARJACK || remote.pedState == COOP_PED_EXIT_CAR
		|| remote.pedState == COOP_PED_DRAG_FROM_CAR || remote.pedState == COOP_PED_OPEN_DOOR || remote.pedState == COOP_PED_STEAL_CAR
		|| remote.seatVeh >= 0);
	// the guest sits in a car but the avatar is not seated (yet): never leave it standing inside the car body
	if(isHost && remote.guestVeh >= 0 && !remote.exiting && remote.pedState != COOP_PED_EXIT_CAR){
		proxy->bUsesCollision = false;
		proxy->bIsVisible = false;
		return;
	}
	ShowAvatarByArea();
	SetAvatarCollisionAndGait(carWork);
}

// host: the guest is asked out of the vehicle it sits in (evictSeq tells its game) and kept from sitting down in it again
void
EvictGuestFromVehicle(void)
{
	host.evictVeh = host.guestCurVeh;
	host.evictSeq++;
	host.blockedVeh = host.guestCurVeh;
}

// Host, while the guest is seated: its car's horn on every change and, once a second, the car's state as the host has it (COOP_AUDIT: the seated
// avatar's anims too).
static void
LogGuestCarState(void)
{
	if(host.guestCurVeh >= 0 && coopAudit){	// every change of the guest car's horn (the 1 s line below misses short honks)
		int &lastHorn = host.link.guestHornLast;
		CVehicle *hv = CPools::GetVehicle(host.guestCurVeh);
		if(hv && hv->m_nCarHornTimer != lastHorn){
			lastHorn = hv->m_nCarHornTimer;
			printf("[COOP] guest car horn timer %d (changed) at wall %u\n", lastHorn, NowMs());
		}
}
if(host.guestCurVeh >= 0){
	static uint32 lastPrint;
	if(CoopEvery(lastPrint, 1000)){
		CVehicle *dv = CPools::GetVehicle(host.guestCurVeh);
		if(dv)
			printf("[COOP] guest car state at host: gas %.2f brake %.2f steer %.2f hb %d | my gas %.2f brake %.2f | guest vehicle at %.1f %.1f z %.1f speed %.2f status %d driver %d health %.0f up %.2f\n",
				remote.vehGas,
				remote.vehBrake,
				remote.vehSteer,
				(int)remote.vehHandbrake,
				dv->m_fGasPedal,
				dv->m_fBrakePedal,
				dv->GetPosition().x,
				dv->GetPosition().y,
				dv->GetPosition().z,
				dv->m_vecMoveSpeed.Magnitude(),
				dv->GetStatus(),
				dv->pDriver == proxy,
				dv->m_fHealth,
				dv->GetUp().z);
		if(dv && coopAudit)
			printf("[COOP] guest car horn timer %d siren %d turret %.2f (gun angle %d/%d shots %d)\n",
				dv->m_nCarHornTimer,
				(int)dv->m_bSirenOrAlarm,
				dv->IsCar() ? ((CAutomobile*)dv)->m_fCarGunLR : 0.0f,
				remote.gunLR,
				remote.gunUD,
				remote.gunShots);
		// (no model while a script has it undressed: GetClump asserts) how the seated avatar looks: anims it
		// plays (car sit vs standing), state, offset from the car
		if(dv && coopAudit && proxy && proxy->m_rwObject && !CCutsceneMgr::IsRunning()){
			char buf[2048];	// one printf: another thread's line cannot land inside it
			int n = CoopAppended(0, snprintf(buf, sizeof(buf), "[COOP] seated avatar: state %d inVeh %d visible %d, %.2f m from the car, anims",
				proxy->m_nPedState, (int)proxy->bInVehicle, (int)proxy->bIsVisible,
				(proxy->GetPosition() - dv->GetPosition()).Magnitude()), sizeof(buf));
			for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(proxy->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
				n = CoopAppended(n, snprintf(buf + n, sizeof(buf) - n, " %d(%.2f)", a->animId, a->blendAmount), sizeof(buf));
			printf("%s\n", buf);
		}
	}
}
}

// Host, the guest seated in cur, avatar present: the host player pulled it out (or its seat is gone): evicted, true when so.
static bool
DetectGuestEvicted(CVehicle *cur)
{
	bool seated = host.guestCurSeat == 0 ? cur->pDriver == proxy : PassengerSlotOf(cur, proxy, (int)ARRAY_SIZE(cur->pPassengers)) >= 0;
	if(!seated || proxy->m_nPedState == COOP_PED_DRAG_FROM_CAR){
		EvictGuestFromVehicle();
		char st[64];
		SeatTable(cur, st);
		printf("[COOP] guest pulled out of vehicle %d by the host (seat %d, in seat list %d, avatar state %d inVeh %d myVeh %p; seats %s) at wall %u\n",
			host.guestCurVeh, host.guestCurSeat, (int)seated, proxy->m_nPedState, (int)proxy->bInVehicle, (void*)proxy->m_pMyVehicle,
			st, NowMs());
		// its seat was taken with no drag (the host was already getting on the bike behind it when the key turned that into a steal): out at
		// once. Left "in" the bike, it stood there on this screen until the guest's own game had let go of it
		if(!seated && proxy->m_nPedState == COOP_PED_DRIVING){
			SeatRemove(cur, proxy);
			ClearPuppetAnims(proxy);
			proxy->SetPedState(COOP_PED_NONE);
			proxy->bUsesCollision = false;
		}
		host.guestCurVeh = -1;
		return true;
	}
	return false;
}

// Host, the guest seated in cur, avatar present: an avatar in its seat but in another state (drawn standing there) sits back down.
static void
SitAvatarBackDown(CVehicle *cur)
{
	if(proxy->m_rwObject && proxy->m_nPedState != COOP_PED_DRIVING && proxy->m_nPedState != COOP_PED_EXIT_CAR && !proxy->DyingOrDead()){
		printf("[COOP] seated avatar was in state %d, sat back down\n", proxy->m_nPedState);
		proxy->SetPedState(COOP_PED_DRIVING);
		proxy->bUsesCollision = false;
		GameSitAnim(proxy, cur, host.guestCurSeat == 0);
		proxy->StopNonPartialAnims();
	}
}

// Host, the guest drives cur: the station its game picks.
static void
SyncGuestRadio(CVehicle *cur)
{
	int &lastRadio = host.link.guestRadioLast;
	if(remote.radio != lastRadio){
		lastRadio = remote.radio;
		if(coopAudit) printf("[COOP] guest car radio %d\n", remote.radio);
	}
	if(cur->m_nRadioStation != remote.radio){
		cur->m_nRadioStation = remote.radio;
		if(FindPlayerVehicle() == cur) MusicManager.RetuneToCar();	// the host rides along or stands by: it follows the guest's choice
	}
}

// Host: the guest got out of the vehicle it sat in (or changed seat or car: re-seated next frame): the avatar off the seat, on foot.
static void
GuestLeftVehicle(CVehicle *cur, int want, int seat)
{
	bool exitAnim = cur && proxy && want < 0 && proxy->bInVehicle && proxy->m_pMyVehicle == cur;
	if(cur && proxy){	// out of the seat now, on foot at the guest's ped with the guest's own exit anims
		if(proxy->bInVehicle && proxy->m_pMyVehicle == cur){
			proxy->m_pVehicleAnim = nil;
			SeatRemove(cur, proxy);
		}
		proxy->SetPedState(COOP_PED_NONE);
		proxy->bUsesCollision = false;
	}
	// placed on until the shown moment passes the exit (PlaceGuestCar)
	if(cur && host.guestCurSeat == 0){
		if(cur->GetStatus() != STATUS_WRECKED) cur->SetStatus(STATUS_ABANDONED);
		if(exitAnim) host.link.exitCarRef = CPools::GetVehicleRef(cur);
	}
	printf("[COOP] guest left vehicle %d (now %d; seat %d was %d, exiting %d, avatar state %d inVeh %d, exit anim %d, car %p proxy %p) at wall %u\n",
		host.guestCurVeh, want, seat, host.guestCurSeat, remote.exiting, proxy ? proxy->m_nPedState : -1,
		proxy ? (int)proxy->bInVehicle : -1, (int)exitAnim, (void*)cur, (void*)proxy, NowMs());
	host.guestCurVeh = -1;
}

// Host: v's driver seat, wanted by the guest, held by another ped: the host player is asked out, a ped being dragged out waited for (2 s
// at most), any other put out beside the car. False while the seat is not free yet (retried every frame).
static bool
ClearDriverSeatForGuest(CVehicle *v)
{
	CPed *d = v->pDriver;
	if(d->IsPlayer()){	// the guest only gets seat 0 locally by jacking, so this is a steal: the host player is pulled out
		if(d->m_nPedState != COOP_PED_EXIT_CAR && d->m_nPedState != COOP_PED_DRAG_FROM_CAR)
			d->SetObjective(OBJECTIVE_LEAVE_CAR, v);
		return false;	// retried every frame until the seat is free
	}else if((d->m_nPedState == COOP_PED_DRAG_FROM_CAR || d->m_nPedState == COOP_PED_EXIT_CAR)
		&& (!host.link.jackWaitSince || (int32)(NowMs() - host.link.jackWaitSince) < 2000)){
		if(!host.link.jackWaitSince) host.link.jackWaitSince = NowMs();
		return false;	// its drag (the guest's jack, UpdateProxy) puts it out: retried until then
	}else{
		PutPedOutOfCar(v, d);
		printf("[COOP] the guest jacked ped %d: put out beside the car on the host\n", CPools::GetPedPool()->GetIndex(d));
	}
	return true;
}

// Host, avatar present: the avatar is seated in v (handle want) at seat, the car taken over as the guest's when it is the driver.
static void
SeatGuestAvatar(CVehicle *v, int want, int seat)
{
	// undressed by a script (no model): seated once dressed again (WarpPedIntoCar reaches for its clump)
	if(!proxy->m_rwObject) return;
	// back in the car it was asked out of: no longer leaving it (else SeatBeingFreed keeps peds waiting at its door for ever)
	if(host.evictVeh == HandleOfVehicle(v)) host.evictVeh = -1;
	uint8 oldStatus = v->GetStatus();
	ClearPuppetAnims(proxy);
	WarpSeat(proxy, v, seat);
	if(seat == 0){
		CCoop::AvatarTookCar(v);
		GameDriverTaken(v);
		SendScriptCarState(v, "the guest took its wheel");
	}
	host.link.jackWaitSince = 0;
	// an armed parked car: the guest getting in sets its alarm off, as CPed::PedSetInCarCB does for the host (the avatar does no engine
	// entry); it rings on the guest through NpcVeh.vflags 2
	if(v->m_nAlarmState == -1){
		v->m_nAlarmState = 15000;
		printf("[COOP] the guest set off the alarm of vehicle %d\n", want);
	}
	proxy->bIsVisible = true;	// (the door: the guest's own, from its packets, closes it)
	// (a wreck stays one: the dead guest claiming its wreck again made the copy whole, and it was blown up once more)
	if(oldStatus == STATUS_WRECKED) v->SetStatus(STATUS_WRECKED);
	else if(seat == 0){
		v->SetStatus(STATUS_PLAYER);
		v->AutoPilot.m_nCarMission = MISSION_NONE;
		v->AutoPilot.m_nTempAction = TEMPACT_NONE;
	}else
		v->SetStatus(StatusAfterSeating(v, oldStatus));
	host.guestCurVeh = want;
	host.guestCurSeat = seat;
	host.guestEnterTime = NowMs();
	char st[64];
	SeatTable(v, st);
	printf("[COOP] guest took seat %d of vehicle %d (seats %s) at wall %u\n", seat, want, st, NowMs());
}

// Host, the guest seated nowhere: an avatar still in a vehicle (an engine drag out whose end never came: the host's steal took the seat, the
// avatar kept bInVehicle and its car, and stayed drawn there through the guest's death and respawn) is put on foot after a moment, so it
// follows the guest again
static void
HealStaleSeat(int want)
{
	uint32 &since = host.link.staleSeatSince;
	if(host.guestCurVeh >= 0 || want >= 0 || !proxy || !proxy->bInVehicle || !proxy->m_pMyVehicle || proxy->m_pMyVehicle->IsTrain()
		|| proxy->DyingOrDead()){
		since = 0;
		return;
	}
	CVehicle *v = proxy->m_pMyVehicle;
	bool inList = v->pDriver == proxy || PassengerSlotOf(v, proxy, (int)ARRAY_SIZE(v->pPassengers)) >= 0;
	// the engine's own drag out or exit lets go of it (in its seat: up to 3 s)
	bool leaving = proxy->m_nPedState == COOP_PED_DRAG_FROM_CAR || proxy->m_nPedState == COOP_PED_EXIT_CAR;
	uint32 now = NowMs();
	if(!since) since = now;
	if((int32)(now - since) < (leaving && inList ? 3000 : 500)) return;
	since = 0;
	// always on
	printf("[COOP] avatar still in vehicle %d with the guest on foot (state %d, in seat list %d): put on foot at wall %u\n",
		HandleOfVehicle(v), proxy->m_nPedState, (int)inList, now);
	proxy->m_pVehicleAnim = nil;
	if(inList) SeatRemove(v, proxy);
	proxy->bInVehicle = false;
	proxy->m_pMyVehicle = nil;
	ClearPuppetAnims(proxy);
	proxy->SetPedState(COOP_PED_NONE);
	proxy->bUsesCollision = false;
}

// ---------------------------------------------------------------- guest sitting in a host-world vehicle
void
HostGuestVehicle(void)
{
	// getting out counts as out: the avatar's exit starts with the guest's
	int want = haveRemote && !remote.exiting ? remote.guestVeh : -1;
	int seat = remote.guestSeat;
	{	// what the guest claims, on every change: seat trouble shows here first
		const SeatClaimSeen &c = host.link.guestClaimSeen;
		if(host.link.guestClaimSeen.Changed(remote.guestVeh, remote.guestSeat, remote.exiting, remote.claimVeh, remote.claimDriver)){
			printf("[COOP] guest says: veh %d seat %d exiting %d claim %d driver %d (avatar state %d inVeh %d, have %d/%d) at wall %u\n",
				c.veh, c.seat, c.exiting, c.claimVeh, c.driver, proxy ? proxy->m_nPedState : -1, proxy ? (int)proxy->bInVehicle : -1, host.guestCurVeh,
				host.guestCurSeat, NowMs());
		}
	}
	// test only: one blip a process
	static bool blipped;
	// test only: one packet without the guest's seat (ms after seating), as seen online
	if(seatBlip && !blipped && host.guestCurVeh >= 0
		&& (!host.guestEnterTime || (int32)(NowMs() - host.guestEnterTime) > atoi(seatBlip))){
		want = -1;
		blipped = true;
	}
	LogGuestCarState();
	CVehicle *cur = GuestCar();
	if(want != host.blockedVeh) host.blockedVeh = -1;
	if(host.guestCurVeh >= 0 && cur && proxy){	// pulled out by the host player?
		if(DetectGuestEvicted(cur)) return;
		SitAvatarBackDown(cur);
	}
	if(cur && proxy) HealAdriftAvatar(cur, host.guestCurSeat);	// seated and adrift, or not seated at all
	if(cur && host.guestCurSeat == 0 && remote.radio != COOP_RADIO_NONE){	// the driver's game picks the station
		SyncGuestRadio(cur);
	}
	// one packet without the guest's seat (seen online, COOP_SEATBLIP replays it): the avatar's exit started, the re-seat warped it back
	// mid-exit, and the finished exit evicted the guest
	uint32 &dropSince = host.link.seatDropSince;
	// a real exit comes with remote.exiting; anything else waits for the next packets
	bool blip = CoopBlip(dropSince, host.guestCurVeh >= 0 && want < 0 && haveRemote && !remote.exiting, NowMs(), 300);
	if(host.guestCurVeh >= 0 && !blip && (want != host.guestCurVeh || seat != host.guestCurSeat || !cur || !proxy)){
		// got out (or changed seat/car: re-seated next frame)
		GuestLeftVehicle(cur, want, seat);
	}
	HealStaleSeat(want);
	if(want < 0) host.link.jackWaitSince = 0;
	if(host.guestCurVeh >= 0 || want < 0 || !proxy || want == host.blockedVeh) return;
	CVehicle *v = SafeVehAt(want);
	if(!v || !(v->IsCar() || v->IsBike() || v->IsBoat())) return;	// boats are boarded by a jump, no door walk: warped straight in
	if(seat == 0 && v->pDriver && v->pDriver != proxy && !ClearDriverSeatForGuest(v)) return;
	SeatGuestAvatar(v, want, seat);
}

// A passenger's seat is the one behind the door it opened (PedSetInCarCB: RF 0, LR 1, RR 2), but AddPassenger(ped, slot) refuses a taken
// slot, and linked the slot can be taken while the player walks up: the other player's avatar warped in where that player sits, a
// mirrored ped seated from the host's list. The player then sat in no seat, drawn at the front passenger position (SetPedPositionInCar's
// fallback) with the door it came in through as its door: it worked and closed a door it did not sit at, and reported seat 0 (the driver's)
// in its state. Here it takes the first free seat and that seat's door
void
CCoop::PassengerSeated(CPed *ped, CVehicle *v)
{
	if(!IsLinked() || !ped || !v || !ped->IsPlayer()) return;
	static const uint32 doors[3] = { CAR_DOOR_RF, CAR_DOOR_LR, CAR_DOOR_RR };	// passenger slots 0-2
	int slot = CoopSeatOfDoor(ped->m_vehDoor, doors);
	if(PassengerSlotOf(v, ped, v->m_nNumMaxPassengers) >= 0) return;	// seated where its door says
	CPed *taker = slot >= 0 && slot < v->m_nNumMaxPassengers ? v->pPassengers[slot] : nil;
	const char *who = !taker ? "nobody" : IsProxy(taker) ? "the other player's avatar" : IsMirrorPed(taker) ? "a mirrored ped"
		: taker->IsPlayer() ? "the player" : "a ped";
	if(!v->AddPassenger(ped)){
		printf("[COOP] player sat in %d by door %d, but every passenger seat is taken (%s in its door's seat): seated without a seat\n",
			HandleOfVehicle(v), ped->m_vehDoor, who);
		return;
	}
	int got = PassengerSlotOf(v, ped, v->m_nNumMaxPassengers);
	uint32 oldDoor = ped->m_vehDoor;
	ped->m_vehDoor = CoopDoorOfSeat(got, doors, ped->m_vehDoor);
	// always on
	printf("[COOP] player sat in %d by door %d, its seat taken by %s: seat %d instead, door %d is the player's now\n",
		HandleOfVehicle(v), oldDoor, who, got + 1, ped->m_vehDoor);
}

// the local player pressed "enter vehicle" next to v: take the next free seat if the other player has this
// vehicle; holding the key longer turns it into a steal of the driver seat
void
CCoop::EnterObjective(CPed *ped, CVehicle *v)
{
	int h = HandleOfVehicle(v);
	bool claimed = coopState == COOP_LINKED && h >= 0 && h == otherClaim && (otherClaimTime && (int32)(NowMs() - otherClaimTime) < 1000);
	// their avatar sits at the wheel here: theirs whatever the claim's age (a path stalled for a second: the guest jacked the host it meant
	// to ride with)
	bool atWheel = coopState == COOP_LINKED && proxy && v->pDriver == proxy;
	// the driver seat is theirs: take the next free seat; if they only hold a passenger seat the driver seat is free
	if((claimed && otherClaimDriver || atWheel || CoopPeerHasWheel(v)) && (v->IsCar() || v->IsBike())){
		ped->SetObjective(OBJECTIVE_ENTER_CAR_AS_PASSENGER, v);
		watchVehRef = CPools::GetVehicleRef(v);
		watchStart = NowMs();
	}else
		ped->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, v);
}

// Both sides, audit: a steal ends with this player at the wheel within 8 s, or never (a handle, never a pointer: the car can go meanwhile).
static void
AuditStealEnd(void)
{
	uint32 &stoleAt = coopLink.stoleAt;
	CVehicle *stoleVeh = stoleAt ? CPools::GetVehicle(coopLink.stoleVeh) : nil;
	if(stoleVeh && FindPlayerVehicle() == stoleVeh && stoleVeh->pDriver == FindPlayerPed()){
		printf("[COOP] steal: seated as driver after %d ms\n", (int32)(NowMs() - stoleAt));
		stoleAt = 0;
	}else if(stoleAt && (!stoleVeh || (int32)(NowMs() - stoleAt) > 8000)){
		printf("[COOP] steal: never got the driver seat\n");
		stoleAt = 0;
	}
}

// Host, audit: the host player is being pulled out of its car: by the guest's avatar, or by which ped (every 3 s at most).
static void
AuditHostDragged(void)
{
	static uint32 lastDrag;
	if(!lastDrag || (int32)(NowMs() - lastDrag) > 3000){	// who: any ped jacking that car (a mission's gang can, BIKE_3's bikers did)
		CVehicle *v = FindPlayerPed()->m_pMyVehicle;
		CPed *by = nil;
		CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
		for(int i = 0; i < pp->GetSize() && !by; i++){
			CPed *p = pp->GetSlot(i);
			if(p && p != FindPlayerPed() && p->m_nPedState == COOP_PED_CARJACK && (p->m_pMyVehicle == v || p->m_carInObjective == v))
				by = p;
		}
		if(by && !CCoop::IsProxy(by))
			printf("[COOP] steal: host player pulled out of %d by ped %d (model %d), not the guest\n",
				HandleOfVehicle(v), CPools::GetPedRef(by), by->GetModelIndex());
		else printf("[COOP] steal: host player pulled out of %d by the guest's avatar\n", HandleOfVehicle(v));
	}
	lastDrag = NowMs();
}

void
UpdateSteal(void)
{
	AuditStealEnd();
	// audit: the guest's avatar is pulling the host out
	if(isHost && FindPlayerPed() && FindPlayerPed()->m_nPedState == COOP_PED_DRAG_FROM_CAR) AuditHostDragged();
	uint32 &stoleAt = coopLink.stoleAt;
	if(watchVehRef == -1) return;
	CPed *me = FindPlayerPed();
	CVehicle *watchVeh = SafeVehAt(watchVehRef);	// nil: the car is gone, the watch ends as for any other reason
	if(!watchVeh || !me || FindPlayerVehicle() || !(CPad::GetPad(0)->GetExitVehicle() || holdExit) || me->m_carInObjective != watchVeh){
		watchVehRef = -1;
		return;
	}
	if(!watchStart || (int32)(NowMs() - watchStart) > COOP_STEAL_HOLD_MS){
		me->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, watchVeh);
		printf("[COOP] key held: stealing the driver seat\n");
		// the key is still down when the thief sits: the engine reads a held key as "get out", so it left the car the moment it had it
		CCoop::exitKeyHeldAtWarp = true;
		coopLink.stoleVeh = watchVehRef;
		stoleAt = NowMs();
		watchVehRef = -1;
	}
}
// Both sides, after the world step: the avatar on foot at the other player's dead-reckoned position, when UpdateProxy asked for it this frame.
static void
PlaceFollowingAvatar(void)
{
	if(!avatarFollow || !proxy) return;
	avatarFollow = false;
	if(proxy->bInVehicle) return;
	CVector ip;
	float ih;
	const AvState *as = nil;
	int32 age;
	// on foot: drawn in the past, between two states
	if(!AvatarCarWork() && AvatarAt(ip, ih, &as, age)){
		PoseAvatar(true);
		return;
	}
	// at a car door, getting out: the newest state (the car is placed at "now"), half the gap per 30 fps frame
	CVector pos = WireVec(remote.pedPos), cur = proxy->GetPosition(), d = pos - cur;
	if(d.Magnitude() > COOP_AV_DOOR_SNAP_M) cur = pos;
	else cur += d * (1.0f - powf(0.5f, CTimer::GetTimeStep()/(50.0f/30.0f)));
	proxy->SetPosition(cur);	// the engine re-sorts it into its sector on its next process (Remove/Add here crashed the guest)
	proxy->SetHeading(remote.pedHeading);
	ResortAvatar();
	// whatever the world step started on it is gone again before the frame is drawn
	if(avatarPuppet) ApplyAnimSet(proxy, remote, RemoteAgeMs());
}

// after the world step: the avatar placed on foot, with the exit audit of this player before and of the avatar after
void
CCoop::PlaceAvatar(void)
{
	if(FindPlayerPed() && FindPlayerPed()->m_nPedState == COOP_PED_EXIT_CAR) ExitAudit(FindPlayerPed(), "player");
	HealStrayAvatar();
	PlaceFollowingAvatar();
	if(proxy && !proxy->bInVehicle && remote.pedState == COOP_PED_EXIT_CAR) ExitAudit(proxy, "avatar");
}

bool
CCoop::AvatarPuppet(CPed *p)
{
	return avatarPuppet && p && p == proxy;
}

// A seated avatar must move with its car (CPed::ProcessControl -> LineUpPedWithCar -> SetPedPositionInCar). After a cutscene
// the host's avatar could hang in the air where the host's car had been while the car drives on.
// Whatever stopped it (off the moving list, out of the world, a lost sit anim, a freed clump), it is named here, once, and the avatar is
// warped into its seat again. Both sides: the guest's host avatar (GuestPuppetSeat) and the host's guest avatar (HostGuestVehicle)
static void
HealAdriftAvatar(CVehicle *v, int seat)
{
	uint32 &adriftSince = coopLink.avatarAdriftSince;
	static uint32 lastSaid;
	if(!proxy || !v) return;
	float d = (proxy->GetPosition() - v->GetPosition()).Magnitude();
	// its player sits, it does not: nothing places an avatar out of its seat while its player sits
	bool unseated = !(proxy->bInVehicle && proxy->m_pMyVehicle == v);
	// a long car's seats are farther than 3 m from its middle (the fire truck's driver: 3.0 m, healed every run)
	float limit = Max(3.0f, v->GetColModel()->boundingSphere.radius);
	if(d < limit && !unseated){
		adriftSince = 0;
		return;
	}
	uint32 now = NowMs();
	if(!adriftSince){
		adriftSince = now;
		return;
	}
	if((adriftSince && (int32)(now - adriftSince) < 500)) return;
	bool inList = v->pDriver == proxy || PassengerSlotOf(v, proxy, v->m_nNumMaxPassengers) >= 0;
	bool sit = proxy->m_rwObject
		&& (RpAnimBlendClumpGetAssociation(proxy->GetClump(), COOP_ANIM_CAR_SIT)
			|| RpAnimBlendClumpGetAssociation(proxy->GetClump(), COOP_ANIM_CAR_SIT_P)
			|| RpAnimBlendClumpGetAssociation(proxy->GetClump(), COOP_ANIM_CAR_SIT_LO)
			|| RpAnimBlendClumpGetAssociation(proxy->GetClump(), COOP_ANIM_CAR_SIT_P_LO) || GameRideAnimOn(proxy));
	if(CoopEveryAt(now, lastSaid, 5000)){
		// always on
		printf("[COOP] seated avatar adrift: %.1f m from its car (seat %d): seated here %d, in seat list %d, moving list %d, in world %d, static %d, clump %d, sit anim %d, changed seat %d, state %d, visible %d, veh anim %d, car status %d, cutscene %d, world processing off %d: sat down again\n",
			d, seat, (int)!unseated, (int)inList, proxy->m_movingListNode != nil, proxy->m_entryInfoList.first != nil,
			(int)proxy->bIsStatic, proxy->m_rwObject != nil, (int)sit, (int)proxy->bChangedSeat, proxy->m_nPedState, (int)proxy->bIsVisible,
			proxy->m_pVehicleAnim ? (int)proxy->m_pVehicleAnim->animId : -1, v->GetStatus(), (int)CCutsceneMgr::IsRunning(),
			(int)CWorld::bProcessCutsceneOnly);
	}
	adriftSince = 0;
	if(!proxy->m_rwObject) return;	// no model to seat (DressAvatar puts it back when the model is in)
	uint8 st = v->GetStatus();
	if(proxy->bInVehicle && proxy->m_pMyVehicle) SeatRemove(proxy->m_pMyVehicle, proxy);
	ClearPuppetAnims(proxy);
	WarpSeat(proxy, v, seat);
	v->SetStatus(st);
	// a seated ped is processed from the moving list (never after CWorld::Add: Add does it)
	if(!proxy->m_movingListNode) proxy->AddToMovingList();
	proxy->bIsVisible = true;
}

// the status a car should have once an avatar sat down as passenger: the host at the wheel means STATUS_PLAYER, whatever it was when the entry
// began (the guest starting to get in while the host is still walking round would leave the host's car STATUS_ABANDONED: no throttle)
static uint8
StatusAfterSeating(CVehicle *v, uint8 fallback)
{
	CPed *hp = CCoop::RealHostPed();
	if(v->pDriver && v->pDriver == hp) return STATUS_PLAYER;
	return fallback == STATUS_PLAYER ? (uint8)STATUS_ABANDONED : fallback;
}

// vehicle code asks this each frame: does the guest drive this car? (pad 1 is only a token now, blank: the guest owns the car's
// motion and sends its state; GuestCarPedals and PlaceGuestCar put it on the host's copy)
bool
CCoop::PrepareGuestPad(CVehicle *v)
{
	if(!isHost || host.guestCurVeh < 0 || host.guestCurSeat != 0 || !haveRemote || v != CPools::GetVehicle(host.guestCurVeh)) return false;
	CPad *pad = CPad::GetPad(1);
	pad->DisablePlayerControls = PLAYERCONTROL_ENABLED;
	pad->NewState.LeftStickX = pad->NewState.LeftStickY = pad->NewState.Cross = pad->NewState.Square = pad->NewState.RightShoulder1 = 0;
	return true;
}

// host, from CAutomobile::ProcessControl after the pad read: the guest car's steering and pedals as the guest has them (wheels, engine sound, brake lights)
void
CCoop::GuestCarHit(CVehicle *v, float damage)
{
	if(!isHost || host.guestCurVeh < 0 || host.guestCurSeat != 0 || damage <= 0.0f || v != CPools::GetVehicle(host.guestCurVeh)
		|| v->pDriver != proxy)
		return;
	if(host.guestBlast) return;	// the guest's own blast: its game damaged its car already
	host.guestCarDmg += damage;	// (restarted per car: CoopPacket.dmgToGuestCar is for ackGuestVeh)
	if(coopAudit) printf("[COOP] guest car hit for %.0f here (total %.0f sent)\n", damage, host.guestCarDmg);
}

bool
CCoop::GuestCarPedals(CVehicle *v)
{
	if(!PrepareGuestPad(v) || remote.guestVeh != host.guestCurVeh) return false;
	v->m_fSteerAngle = remote.vehSteer;
	GameSetBikeLean(v, remote.vehLean/100.0f);
	v->m_fGasPedal = remote.vehGas;
	v->m_fBrakePedal = remote.vehBrake;
	v->bIsHandbrakeOn = (remote.vehHandbrake & VHB_ON) != 0;
	return true;
}

// placing a copy from the other side's state: the matrix as sent (turned on by the turn speed over the age), the position carried forward
// by the speed over the age -- and only part of the gap to that target closed per frame (STATE_PULL per 60 fps frame, half at most): under
// 120 +-40 ms the per-packet age jitter moves the target about. The copy's own physics step already took it most of the way, so a quarter
// keeps it within 3 cm of the target; at half it shook two to three times as much (0.007-0.016 m a frame against 0.002-0.006)
#define COOP_STATE_PULL 0.25f
// what closing a gap may add to one frame's move: CATCHUP_SHARE of the car's own move that frame (it looks that much faster or slower while
// it catches up), CATCHUP_MIN_M per time step for a slow car. After a hitch of either game (150 ms on the wall, a time step capped at 60)
// the pose to reach is 1 m further on at 12 m/s, and a quarter of that in one frame was a 0.5-0.7 m jump every hitch
#define COOP_CATCHUP_SHARE 0.15f
#define COOP_CATCHUP_MIN_M 0.01f
static const bool noCatchupCap = TestEnv("COOP_NOCATCHUPCAP") != nil;	// test switch: the whole share of the gap at once (measuring)
static CVector
CatchUp(const CVector &pull, const CVector &sp)
{
	float step = CTimer::GetTimeStep();
	float cap = Max(COOP_CATCHUP_MIN_M, sp.Magnitude()*COOP_CATCHUP_SHARE)*step, len = pull.Magnitude();
	return len > cap && !noCatchupCap ? pull*(cap/len) : pull;
}
static const char *const statePullEnv = TestEnv("COOP_STATEPULL");	// test switch: another share (measuring)
static void
PlaceFromState(CVehicle *v, const float *mat, const CVector &pos, const CVector &sp, const CVector &tn, int32 age)
{
	float steps = age/COOP_STEP_MS;
	CMatrix target;
	SetMatrix9(target, mat);
	if(tn.MagnitudeSqr() > 0.0f){
		CVector w = tn*steps;
		TurnMatrix(target, w);
	}
	CVector tpos = pos + sp*steps;
	const float k = Min(0.5f, (statePullEnv ? (float)atof(statePullEnv) : COOP_STATE_PULL)*CTimer::GetTimeStep()*COOP_STEP_MS*60.0f/1000.0f);
	CMatrix &m = v->GetMatrix();
	CVector cur = m.GetPosition();
	CWorld::Remove(v);
	// far off, or rolled/spun (a lerp between near-opposite axes collapses): take it
	if((tpos - cur).Magnitude() > 2.0f || DotProduct(m.GetUp(), target.GetUp()) < 0.3f
		|| DotProduct(m.GetForward(), target.GetForward()) < 0.3f){
		if(coopAudit)
			printf("[COOP] place from state: snap %.2f m (age %d ms, speed %.1f m/s, up dot %.2f fwd dot %.2f) at wall %u\n",
				(tpos - cur).Magnitude(),
				age,
				sp.Magnitude()*COOP_STEPS_PER_S,
				DotProduct(m.GetUp(), target.GetUp()),
				DotProduct(m.GetForward(), target.GetForward()),
				NowMs());
		m.GetRight() = target.GetRight();
		m.GetForward() = target.GetForward();
		m.GetUp() = target.GetUp();
		m.GetPosition() = tpos;
	}else{
		m.GetPosition() = cur + CatchUp((tpos - cur)*k, sp);
		Orthonormalise(m, m.GetForward() + (target.GetForward() - m.GetForward())*k, m.GetUp() + (target.GetUp() - m.GetUp())*k);
	}
	v->m_vecMoveSpeed = sp;
	v->m_vecTurnSpeed = tn;
	CWorld::Add(v);
}

// A car drawn from the other side's states keeps a steady path: each frame it moves on by its shown speed for this frame's time step and
// closes a share (PLACED_PULL per 60 fps frame, PLACED_PULL_MAX at most) of what is left to the shown pose. Set exactly on the shown pose,
// every state that came late or not at all (a hitch of the other game, a jittered packet, an uneven frame here) was a 0.3-1.5 m step in one
// frame, and whoever rides in the car sees each one. The cap spreads the catching up after a long frame here (the shown moment went on by
// the wall clock, the game by its capped step) over the frames after it. The way it points goes the same way, by its shown turn speed: a
// state late by a delay spike turned the whole view at once. Further off than PLACED_SNAP_M, another car or not drawn for
// PLACED_STALE_MS: the shown pose as it is.
#define COOP_PLACED_PULL 0.12f
#define COOP_PLACED_PULL_MAX 0.25f
#define COOP_PLACED_SNAP_M 3.0f
#define COOP_PLACED_STALE_MS 1000	// (200 took a 150 ms hitch plus its frame for "not drawn": the whole gap in one frame, 1.7 m)
static const bool noSteadyPlacing = TestEnv("COOP_NOSTEADY") != nil;	// test switch: the shown pose exactly (measuring)
static void
SteadyPlacing(PlacedPath &path, CVehicle *v, CMatrix &shown, const CVector &sp, const CVector &tn)
{
	int32 ref = CPools::GetVehicleRef(v);
	uint32 now = NowMs();
	if(path.veh == ref && !CoopLongAgo(now, path.at, COOP_PLACED_STALE_MS) && !noSteadyPlacing){
		float step = CTimer::GetTimeStep();
		CVector carried = path.pos + sp*step;
		CVector gap = shown.GetPosition() - carried;
		if(gap.Magnitude() < COOP_PLACED_SNAP_M){
			float pull = Min(COOP_PLACED_PULL_MAX, COOP_PLACED_PULL*step*COOP_STEP_MS*60.0f/1000.0f);
			shown.GetPosition() = carried + CatchUp(gap*pull, sp);
			CVector w = tn*step, f = path.fwd + CrossProduct(w, path.fwd), u = path.up + CrossProduct(w, path.up);
			// rolled or spun since: the shown pose (no lerp between near-opposite axes)
			if(DotProduct(f, shown.GetForward()) > 0.3f && DotProduct(u, shown.GetUp()) > 0.3f)
				Orthonormalise(shown, f + (shown.GetForward() - f)*pull, u + (shown.GetUp() - u)*pull);
		}
	}
	path.veh = ref;
	path.pos = shown.GetPosition();
	path.fwd = shown.GetForward();
	path.up = shown.GetUp();
	path.at = now;
}

// host, after the world step: the car the guest drives sits where the guest's game had it a moment ago (CarShown: between two received states, as the avatar),
// so the host sees the guest's driving exactly; the host's physics step before this still handled its collisions with peds, cars and objects
// guest, after the world step: the host's car sits where the host's game has it now, from the 60 Hz state packet (carried forward by its
// age), instead of the 30 Hz list and the glide (which trails the host's car under hard braking at 120 ms).
static void
PlaceHostCar(void)
{
	if(isHost || !guest.guestActive || !haveRemote || remote.vehModel < 0) return;
	MirrorVeh *m = nil;
	for(int i = 0; i < COOP_MIRROR_VEHS; i++) if(guest.mirrorVehs[i].veh && guest.mirrorVehs[i].hostDrives){
		m = &guest.mirrorVehs[i];
		break;
	}
	if(!m || Predicting(m->veh) || m->veh->GetStatus() == STATUS_WRECKED) return;
	CVector pos(remote.x, remote.y, remote.z), sp = WireVec(remote.vehSpeed),
		tn = WireVec(remote.vehTurn);
	if((pos - m->veh->GetPosition()).Magnitude() > COOP_HOST_CAR_LOST_M) return;	// not this car after all (the list's position wins)
	int32 age = Min(300, Max(0, (int32)(NowMs() - remoteAtMs)));
	CMatrix shown;
	CVector ssp, stn;
	if(PassengerRiding() && HostCarShown(shown, ssp, stn)){	// riding along: drawn in the past (see PassengerRiding)
		SteadyPlacing(guest.link.hostCarPath, m->veh, shown, ssp, stn);
		CWorld::Remove(m->veh);
		m->veh->GetMatrix() = shown;
		m->veh->m_vecMoveSpeed = ssp;
		m->veh->m_vecTurnSpeed = stn;
		m->veh->GetMatrix().UpdateRW();
		m->veh->UpdateRwFrame();
		CWorld::Add(m->veh);
	}else
		PlaceFromState(m->veh, remote.vehMat, pos, sp, tn, age);
	m->veh->m_fSteerAngle = remote.vehSteer;
	GameSetBikeLean(m->veh, remote.vehLean/100.0f);
	bool &wasReversing = guest.link.hostReversing;
	// the damage packet's audit no longer sees a change: the pedals come from here first
	if(coopAudit && (remote.vehGas < 0.0f) != wasReversing){
		wasReversing = remote.vehGas < 0.0f;
		printf("[COOP] mirror %d %s (the host's pedals)\n", m->id, wasReversing ? "reversing" : "forward");
	}
	m->veh->m_fGasPedal = remote.vehGas;
	m->veh->m_fBrakePedal = remote.vehBrake;
	m->veh->bIsHandbrakeOn = (remote.vehHandbrake & 1) != 0;
	if(m->veh->GetStatus() != STATUS_WRECKED) m->veh->bEngineOn = true;
	m->pos = m->veh->GetPosition();
	m->posHeld = true;
}

// Host, logging only: mission peds standing on a vehicle now (a boat's crew), each remembered with its deck.
static void
NoteDeckPeds(uint32 now)
{
	ForEachPed([&](CPed *p){
		if(p->CharCreatedBy != MISSION_CHAR || p->bInVehicle || p->DyingOrDead()) return;
		CEntity *s = p->m_pCurrentPhysSurface ? (CEntity*)p->m_pCurrentPhysSurface : p->m_pCurSurface;
		if(!s || !s->IsVehicle() || !p->bIsStanding) return;
		int pr = CPools::GetPedRef(p), vr = CPools::GetVehicleRef((CVehicle*)s), k, freeK = -1;
		for(k = 0; k < ARRAY_SIZE(host.link.deck) && host.link.deck[k].ped != pr; k++) if(!host.link.deck[k].ped && freeK < 0) freeK = k;
		if(k == ARRAY_SIZE(host.link.deck)){
			if(freeK < 0) return;
			k = freeK;
		}
		// always on, once per ped and deck
		if(host.link.deck[k].ped != pr || host.link.deck[k].veh != vr)
			printf("[COOP] mission ped %d (model %d) stands on vehicle %d (model %d)\n",
				pr, p->GetModelIndex(), HandleOfVehicle((CVehicle*)s), s->GetModelIndex());
		host.link.deck[k] = { pr, vr, now };
	});// who stands on a vehicle now
}

// Host, logging only: a mission ped sent into the guest's car (a follower) that stands still for 3 s away from the door it seeks: what
// SeekCar had to go on (geometry or the copy's door spot).
static void
WatchStuckFollowers(uint32 now)
{
	CPedPool *pool = CPools::GetPedPool();
	for(int i = 0; i < pool->GetSize(); i++){
		CPed *p = pool->GetSlot(i);
		if(!p || p->CharCreatedBy != MISSION_CHAR || p->bInVehicle || p->DyingOrDead() || !p->m_carInObjective
			|| !CCoop::IsGuestCar(p->m_carInObjective)
			|| (p->m_objective != OBJECTIVE_ENTER_CAR_AS_PASSENGER && p->m_objective != OBJECTIVE_ENTER_CAR_AS_DRIVER))
			continue;
		int pr = CPools::GetPedRef(p), k, freeK = -1;
		for(k = 0; k < ARRAY_SIZE(host.link.seekWatch) && host.link.seekWatch[k].ped != pr; k++)
			if(!host.link.seekWatch[k].ped && freeK < 0) freeK = k;
		if(k == ARRAY_SIZE(host.link.seekWatch)){
			if(freeK < 0) continue;
			k = freeK;
			host.link.seekWatch[k] = { pr, p->GetPosition(), now, false };
			continue;
		}
		auto &w = host.link.seekWatch[k];
		if((p->GetPosition() - w.pos).MagnitudeSqr() > 0.5f*0.5f){
			w.pos = p->GetPosition();
			w.since = now;
			w.said = false;
			continue;
		}
		if(w.said || (int32)(now - w.since) < 3000) continue;
		w.said = true;
		CVehicle *v = p->m_carInObjective;
		CVector seek = p->m_vecSeekPos;
		// always on, once per stop
		printf("[COOP] mission ped %d (model %d) stands still %.1f m from the guest's car %d it is sent into (objective %d, state %d, move %d): seeks %.1f %.1f %.1f, %.1f m off (height %.1f), door %d, "
			"door blocked %d, can enter %d, getting-in flags %x, %d getting in, passengers %d/%d, car status %d, jack timer %d ms, ped collision %d, car speed %.1f m/s\n",
			pr, p->GetModelIndex(), (p->GetPosition() - v->GetPosition()).Magnitude(), HandleOfVehicle(v), p->m_objective, p->m_nPedState,
			p->m_nMoveState, seek.x, seek.y, seek.z, (CVector2D(seek) - CVector2D(p->GetPosition())).Magnitude(),
			seek.z - p->GetPosition().z, p->m_vehDoor, (int)p->bVehEnterDoorIsBlocked, (int)p->bCanPedEnterSeekedCar,
			(unsigned)(uint8)v->m_nGettingInFlags, (int)v->m_nNumGettingIn, (int)v->m_nNumPassengers, (int)v->m_nNumMaxPassengers,
			v->GetStatus(), (int)(int32)(p->m_carJackTimer - CTimer::GetTimeInMilliseconds()), (int)p->bUsesCollision,
			v->GetMoveSpeed().Magnitude()*COOP_STEPS_PER_S);
	}
	for(int k = 0; k < ARRAY_SIZE(host.link.seekWatch); k++){	// forget a ped that sat, died or got another order
		CPed *p = host.link.seekWatch[k].ped ? CPools::GetPed(host.link.seekWatch[k].ped) : nil;
		if(host.link.seekWatch[k].ped
			&& (!p || p->bInVehicle || p->DyingOrDead() || !p->m_carInObjective || !CCoop::IsGuestCar(p->m_carInObjective)))
			host.link.seekWatch[k].ped = 0;
	}
}

// host, each frame: mission peds standing on a vehicle (a boat's crew) are remembered; one that drops through it is named in the log with
// what held it. Logging only
void
DeckWatch(void)
{
	uint32 now = NowMs();
	NoteDeckPeds(now);
	WatchDeckFalls(now);
	WatchStuckFollowers(now);
}

// host: a cop car ramming or blocking the guest (AutoPilot RAMPLAYER/BLOCKPLAYER). It aims at the stand-in, a few metres ahead of the copy of
// the guest's car (the copy is drawn in the past), and with the copy's collision off it would drive into the copy (a chase with the host riding
// along); placed from the guest's pushed state when the guest's car met it, it would jump back to that past moment and forward again when
// the contact ended. So a chasing cop stays this side's: it collides with the copy here
// (SkipCarCrash) and is not placed from the guest (ApplyPushed); the guest's copy of it runs the guest's own crash for 1.5 s and glides back.
bool
CCoop::ChasingCar(CVehicle *v)
{
	int mission = v->AutoPilot.m_nCarMission;
	// bIsLawEnforcer: "chasing the player at the moment"; the close-range handbrake block (6) is included, or those cops still warp
	return v->bIsLawEnforcer || IsChaseMission(mission);
}

// Host, the guest got out of the car it drove (exitCarRef): that car placed at the guest's shown moment until its last state is shown.
// True when placed; false when this game's step takes the car over again from here (exitCarRef cleared).
static bool
PlaceExitedCar(void)
{
	CVehicle *v = CPools::GetVehicle(host.link.exitCarRef);
	// (the guest names its car by the host's handle, as guestCurVeh)
	CMatrix shown;
	CVector sp, tn;
	if(v && v->GetStatus() != STATUS_WRECKED && !v->pDriver && CarShown(0, shown, sp, tn, nil, host.link.exitCarRef)){
		CMatrix &m = v->GetMatrix();
		CWorld::Remove(v);
		m.GetRight() = shown.GetRight();
		m.GetForward() = shown.GetForward();
		m.GetUp() = shown.GetUp();
		m.GetPosition() = shown.GetPosition();
		v->m_vecMoveSpeed = sp;
		v->m_vecTurnSpeed = tn;
		CWorld::Add(v);
		return true;
	}
	// always on
	if(v)
		printf("[COOP] the car the guest got out of is placed by this game again at %.2f %.2f %.2f, %.2f m/s\n",
			v->GetPosition().x, v->GetPosition().y, v->GetPosition().z, v->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S);
	host.link.exitCarRef = 0;
	return false;
}

// Host, placing the guest's car v (the guest at pos, speed sp): a warp of the car on the host (garage, respawn, script) is waited for until
// the guest follows or moves its car itself. True while placing waits.
static bool
HostWarpHoldsPlacing(CVehicle *v, const CVector &pos, const CVector &sp)
{
	CVector &lastPlaced = host.link.guestCarPlaced;
	uint32 &lastPlacedAt = host.link.guestCarPlacedAt;
	uint32 &warpAt = host.guestCarWarpAt;
	CVector &warpPos = host.guestCarWarpPos, &warpGuestPos = host.guestCarWarpGuestPos;
	// someone on the host moved it since the last placing (a garage, a respawn, a script warp): the guest takes that (Reconcile sees the
	// far position), placing waits
	if(lastPlacedAt && (int32)(NowMs() - lastPlacedAt) < 500 && (v->GetPosition() - lastPlaced).Magnitude() > COOP_GUEST_CAR_WARP_M + sp.Magnitude()*2.0f){
		warpAt = NowMs();
		warpPos = v->GetPosition();
		warpGuestPos = pos;
		printf("[COOP] guest car warped on the host to %.1f %.1f %.1f (%.0f m): waiting for the guest to follow\n",
			warpPos.x, warpPos.y, warpPos.z, (warpPos - lastPlaced).Magnitude());
	}
	// the guest moved its car somewhere else itself meanwhile: its move wins (the guest ignores the warp too, Reconcile)
	if(warpAt && (pos - warpPos).Magnitude() > COOP_GUEST_CAR_WARP_M
		&& (pos - warpGuestPos).Magnitude() > COOP_OWN_CAR_JUMP_M + sp.Magnitude()*COOP_STEPS_PER_S){
		printf("[COOP] the guest moved its car itself (%.0f m) while a host warp waited: placing resumes\n",
			(pos - warpGuestPos).Magnitude());
		warpAt = 0;
		DropAvatarStates();
	}
	// the guest has not caught up yet
	if(warpAt && (int32)(NowMs() - warpAt) < 2000 && (pos - warpPos).Magnitude() > COOP_GUEST_CAR_WARP_M){
		lastPlaced = v->GetPosition();
		lastPlacedAt = NowMs();
		return true;
	}
	if(warpAt && (int32)(NowMs() - warpAt) >= 2000 && (pos - warpPos).Magnitude() > COOP_GUEST_CAR_WARP_M && coopAudit)
		printf("[COOP] guest car warp not followed within 2 s, placing resumes\n");
	// the guest has followed: the states before it are from the old spot, and placing in the past would put the copy back there for a moment
	// (hundreds of metres back and forth after a garage); seated, the avatar does not use them
	if(warpAt){
		DropAvatarStates();
	}
	warpAt = 0;
	return false;
}

// Host, COOP_AUDIT: how far each placing moved the guest's car v from before (where this game's step put it), every 5 s.
static void
AuditGuestCarPlacing(CVehicle *v, const CVector &before)
{
	// the correction itself (a steady pull is smooth) and its change from frame to frame (a shake)
	static float sum, mx, sumJ, mxJ;
	static int n;
	static uint32 since;
	static CVector lastCorr;
	CVector corr = v->GetMatrix().GetPosition() - before;
	float d = corr.Magnitude(), j = (corr - lastCorr).Magnitude();
	lastCorr = corr;
	sum += d;
	mx = Max(mx, d);
	sumJ += j;
	mxJ = Max(mxJ, j);
	n++;
	if(!since) since = NowMs();
	if(CoopElapsed(NowMs(), since) > 5000){
		printf("[COOP] guest car placing moves it %.3f m mean, %.3f max; change %.3f mean, %.3f max (%d frames, shown %d ms back)\n",
			sum/n, mx, sumJ/n, mxJ, n, AvatarDelay());
		sum = mx = sumJ = mxJ = 0;
		n = 0;
		since = NowMs();
	}
}

// Host: the guest's health and dents on the copy of its car (blown up when dead on the guest).
static void
ApplyGuestCarHealth(CVehicle *v)
{
	// the stand-in's blast hurts as the guest (GuestBlastBegin); the avatar's hurt nobody
	if(remote.vehHealth <= 0.5f){
		if(v->GetStatus() != STATUS_WRECKED && (v->IsCar() || v->IsBike() || v->IsBoat())){
			printf("[COOP] guest's car is dead on the guest: blowing up the copy\n");
			v->BlowUpCar(host.sensor ? (CEntity*)host.sensor : (CEntity*)proxy);
		}
	}
	else v->m_fHealth = remote.vehHealth;
	if(v->IsCar())
		ApplyDamageRecord((CAutomobile*)v, remote.vehEngine, remote.vehWheels, remote.vehDoors, remote.vehLights, remote.vehPanels);
	else GameBikeWheels(v, remote.vehWheels, true);
}

void
CCoop::PlaceGuestCar(void)
{
	if(!isHost){
		PlaceHostCar();
		return;
	}
	if(host.guestCurVeh >= 0) host.link.exitCarRef = 0;	// in a car again
	// the guest got out: the copy here is drawn a moment in the past, and left to its own step from there a car still rolling would coast
	// on from that older, faster state past where the guest's car stopped, and the guest's car would then jump there
	if(host.link.exitCarRef && haveRemote && PlaceExitedCar()) return;
	if(host.guestCurVeh < 0 || host.guestCurSeat != 0 || !haveRemote || remote.guestVeh != host.guestCurVeh) return;
	CVehicle *v = CPools::GetVehicle(host.guestCurVeh);
	if(!v || v->GetStatus() == STATUS_WRECKED || v->pDriver != proxy) return;
	if(v->IsTrain() || (!v->IsCar() && !v->IsBike() && !v->IsBoat())) return;
	CVector pos(remote.x, remote.y, remote.z), sp = WireVec(remote.vehSpeed),
		tn = WireVec(remote.vehTurn);
	if(pos.MagnitudeSqr() < 1.0f) return;	// nothing sent yet
	if(ScriptDrivesGuestCar(v)){	// the host's AI drives it (the guest follows from the list)
		// always on
		static uint32 said;
		if(CoopEvery(said, 1000)){
			printf("[COOP] a script drives the guest's car %d (mission %d) at %.1f %.1f %.1f toward %.1f %.1f, %.1f m/s\n",
				host.guestCurVeh, v->AutoPilot.m_nCarMission, v->GetPosition().x, v->GetPosition().y, v->GetPosition().z,
				v->AutoPilot.m_vecDestinationCoors.x, v->AutoPilot.m_vecDestinationCoors.y, v->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S);
		}
		return;
	}
	if(HostWarpHoldsPlacing(v, pos, sp)) return;
	CVector before = v->GetPosition();
	CMatrix shown;
	if(!CarShown(0, shown, sp, tn)) return;
	SteadyPlacing(host.link.guestCarPath, v, shown, sp, tn);
	CMatrix &m = v->GetMatrix();
	CWorld::Remove(v);
	m.GetRight() = shown.GetRight();
	m.GetForward() = shown.GetForward();
	m.GetUp() = shown.GetUp();
	m.GetPosition() = shown.GetPosition();
	v->m_vecMoveSpeed = sp;
	v->m_vecTurnSpeed = tn;
	// the guest's lean, not the one this copy's step worked out (riders re-seated in it: GameAfterPlacing)
	GameSetBikeLean(v, remote.vehLean/100.0f);
	CWorld::Add(v);
	CVector &lastPlaced = host.link.guestCarPlaced;
	uint32 &lastPlacedAt = host.link.guestCarPlacedAt;
	lastPlaced = m.GetPosition();
	lastPlacedAt = NowMs();
	if(coopAudit){	// how far each placing moves the copy from where this game's physics step put it: a jump in the shown path
		AuditGuestCarPlacing(v, before);
	}
	// a cutscene's SWITCH_WORLD_PROCESSING 0: nobody's ProcessControl puts the people in their seats, the car goes on and the avatar stays
	// in the air
	if(CWorld::bProcessCutsceneOnly){
		CPed *seated[COOP_VEH_SEATS];
		SeatedPeds(v, seated, Min(v->m_nNumMaxPassengers, (int)ARRAY_SIZE(v->pPassengers)));
		for(int i = 0; i < COOP_VEH_SEATS; i++)
			if(seated[i] && seated[i]->bInVehicle && seated[i]->m_pMyVehicle == v){
				RefitSeated(seated[i]);
			}
	}
	// the guest's health and dents on this copy (its own collisions are its own; what only the host saw went back as dmgToGuestCar)
	if(remote.vehHealth >= 0.0f) ApplyGuestCarHealth(v);
	static uint32 lastSaid;
	if(coopAudit && CoopEvery(lastSaid, 1000)){
		printf("[COOP] guest car placed from its state: %d ms back, speed %.2f, turn %.3f\n",
			AvatarDelay(), sp.Magnitude(), tn.Magnitude());
		if(v->IsBike()) printf("[COOP] guest bike lean %.2f wheel %.2f\n", CoopBikeLean(v)/100.0f, v->m_fSteerAngle);
	}
}

// the avatar's IK pitch while it aims (the engine's own peds always aim level)
float
CCoop::AvatarAimPitch(void)
{
	return haveRemote && (remote.act & COOP_ACT_AIM) ? remote.aimPitch : 0.0f;
}

// a shot of the avatar flies where the other player's last one went, not along its heading with the engine's auto-aim
bool
CCoop::AvatarShotTarget(CEntity *shooter, const CVector &from, CVector &target, float range)
{
	if(seatShotPed && shooter == seatShotPed){	// a seated host ped's copy: toward what the host's ped shot at
		CVector sd = seatShotAt - from;
		if(sd.MagnitudeSqr() < 0.01f) return false;
		sd.Normalise();
		target = from + sd*range;
		return true;
	}
	if(!proxy || shooter != proxy || !haveRemote || !(remote.act & COOP_ACT_SHOT)) return false;
	CVector d = WireVec(remote.shotAt) - from;
	if(d.MagnitudeSqr() < 0.01f) return false;
	d.Normalise();
	target = from + d*range;
	// the police helis take bullets by a test of their own, which the engine runs only on its free-aim paths (never here), so the guest's
	// bullets would do nothing to a heli;
	if(isHost){
		int8 helis[NUM_HELIS];	// the one that brings a heli down makes it the guest's crime
		CVector src = from, end = target, at;
		HeliWatch(helis);
		CHeli::TestBulletCollision(&src, &end, &at, 4);
		HeliWatchEnd(helis, HELISHOT_BULLET);
	}
	if(coopAudit && FindPlayerPed()){
		CVector me = FindPlayerPed()->GetPosition() - from;
		float along = DotProduct(me, d);
		printf("[COOP] avatar shot passes %.2f m from the local player (%.1f m away)\n", (me - d*along).Magnitude(), along);
	}
	return true;
}

CPed *
CCoop::DriveByShooter(CVehicle *v, int &seat, bool &mayFire)
{
	CPed *me = FindPlayerPed();
	if(!me || !me->bInVehicle || me->m_pMyVehicle != v) return nil;
	mayFire = true;
	if(v->pDriver == me){
		seat = -1;
		// the other player sits beside the driver (or behind it on a bike): the driver has the left side only
		mayFire = !(proxy && proxy->bInVehicle && v->pPassengers[0] == proxy);
		bool &held = coopLink.driveByHeld;
		if(held != !mayFire){
			held = !mayFire;
			printf("[COOP] drive-by: the driver %s\n", held ? "shoots left only, the other player sits beside it" : "shoots both sides");
		}
		return me;
	}
	for(seat = 0; seat < (int)ARRAY_SIZE(v->pPassengers); seat++)
		if(v->pPassengers[seat] == me) return me;
	return nil;
}

void
CCoop::PlayerShot(const CVector &target)
{
	lastShotAt = target;
	haveShot = true;
	if(coopAudit && proxy && FindPlayerPed()){	// compare with the other side's "avatar shot passes"
		CVector from = FindPlayerPed()->GetPosition(), d = target - from;
		d.Normalise();
		CVector av = proxy->GetPosition() - from;
		float along = DotProduct(av, d);
		printf("[COOP] player shot passes %.2f m from the avatar (%.1f m away)\n", (av - d*along).Magnitude(), along);
	}
}

// guest: a mirrored car whose horn a player holds on the host (one long blast, not the traffic pattern)
bool
CCoop::HornHeld(CVehicle *v)
{
	if(isHost || !guest.guestActive) return false;
	for(int i = 0; i < COOP_MIRROR_VEHS; i++)
		if(guest.mirrorVehs[i].veh == v)
			return guest.mirrorVehs[i].hornHeld && (guest.mirrorVehs[i].hornTime && (int32)(NowMs() - guest.mirrorVehs[i].hornTime) < 300);
	return false;
}

// both sides, each frame: the car this game's player sits in or walks to keeps only the door flags someone really works. A ped taken out
// of a sequence (the other player's avatar pulled out by a steal: a puppet, it never ends the engine's exit; a mirrored fare) leaves
// "getting out" on its door, and SetExitCar refuses a door someone is getting out of: neither player could leave that car again
void
SweepPlayerCarDoors(void)
{
	CPed *me = CCoop::RealHostPed();
	if(!me || coopState != COOP_LINKED) return;
	CVehicle *cars[2] = { me->bInVehicle ? me->m_pMyVehicle : nil, me->m_carInObjective };
	for(int c = 0; c < 2; c++){
		CVehicle *v = cars[c];
		if(!v || (c == 1 && v == cars[0]) || (!v->m_nGettingInFlags && !v->m_nGettingOutFlags)) continue;
		uint32 usedIn = 0, usedOut = 0;
		for(int i = CPools::GetPedPool()->GetSize() - 1; i >= 0; i--){
			CPed *p = CPools::GetPedPool()->GetSlot(i);
			// the avatar runs no engine sequence: its door comes as the other player's state (ApplyRemoteDoor)
			if(!p || p == proxy) continue;
			uint32 f = GetCarDoorFlag(p->m_vehDoor);
			// (in the door sequence its car is m_pMyVehicle: a copy getting in would have its flag cleared halfway and start over)
			if((p->m_carInObjective == v || p->m_pMyVehicle == v)
				&& (p->EnteringCar() || p->m_nPedState == COOP_PED_SEEK_CAR || p->m_nPedState == COOP_PED_CARJACK))
				usedIn |= f;
			if(p->m_pMyVehicle == v && (p->m_nPedState == COOP_PED_EXIT_CAR || p->m_nPedState == COOP_PED_DRAG_FROM_CAR)) usedOut |= f;
		}
		uint8 staleIn = v->m_nGettingInFlags & ~usedIn, staleOut = v->m_nGettingOutFlags & ~usedOut;
		if(!staleIn && !staleOut) continue;
		// a handle: the car can be deleted between frames
		uint32 &since = coopLink.doorSweepSince;
		int32 &sinceVeh = coopLink.doorSweepVeh;
		if(!since || sinceVeh != CPools::GetVehicleRef(v)){
			sinceVeh = CPools::GetVehicleRef(v);
			since = NowMs();
			continue;
		}
		// a sequence starting this very frame sets its flag before its state: give it a moment
		if((int32)(NowMs() - since) < 500) continue;
		printf("[COOP] car %d: stale door flags cleared (in %x out %x; in use %x/%x): nobody works those doors\n",
			HandleOfVehicle(v), v->m_nGettingInFlags, v->m_nGettingOutFlags, usedIn, usedOut);
		v->m_nGettingInFlags &= ~staleIn;
		v->m_nGettingOutFlags &= ~staleOut;
		since = 0;
	}
}

// Cheats are shared: a cheat either player types runs in both games. Weapons, health, armour and the world's switches
// (weather, time, wanted level, the car and ped flags) take effect for both; a spawned car is the host's, made beside whoever typed it; a new
// look, the suicide and III's money (one wallet) are the typer's own. The 27 newest characters of the typed buffer go as EV_GAME 2 (the
// longest cheat is 26 long), a controller's 12 presses as EV_GAME 3.
bool CCoop::cheatRemote;
void
CCoop::CheatTyped(const char *typed, bool buttons)
{
	ChatCheatTyped();
	if(coopState != COOP_LINKED || cheatRemote || (!isHost && !guest.guestActive)) return;
	CoopEvent e = {};
	e.kind = EV_GAME;
	char b[27];
	memcpy(b, typed, 27);
	memcpy(e.game.i, b, 12);
	memcpy(e.game.f, b + 12, 12);
	e.game.what = (buttons ? EVG_CHEAT_PAD : EVG_CHEAT_KEYS) | ((uint8)b[24] << 8) | ((uint8)b[25] << 16) | ((uint32)(uint8)b[26] << 24);
	QueueEvent(e);
	printf("[COOP] my cheat goes to the other player\n");
	// a switch cheat flips each game's own state: replayed alone, one switched on before the link would stay opposite for good
	SendCheatSwitches("after my cheat");
}

// EV_GAME 150: the on/off cheats as they stand here after a cheat (the other game set them so, whatever its replay flipped), and the host's at each link
void
SendCheatSwitches(const char *why)
{
	if(coopState != COOP_LINKED) return;
	CoopEvent e = {};
	e.kind = EV_GAME;
	e.game.what = EVG_CHEAT_SWITCHES;
	e.game.i[0] = (int32)GameCheatSwitches();
	QueueEvent(e);
	printf("[COOP] my cheat switches go to the other player (%s): %x\n", why, (unsigned)e.game.i[0]);	// always on
}

CVector
CCoop::CheatSpot(const CVector &mine)
{
	if(!(isHost && coopState == COOP_LINKED && cheatRemote && host.sensor)) return mine;
	printf("[COOP] cheat car beside the guest at %.0f %.0f\n", host.sensor->GetPosition().x, host.sensor->GetPosition().y);
	return host.sensor->GetPosition();
}

bool
CoopCheatEvent(const EvGame &g)
{
	if(g.what == EVG_CHEAT_SWITCHES){	// the other player's on/off cheats: this game's the same
		uint32 was = GameCheatSwitches();
		GameSetCheatSwitches((uint32)g.i[0]);
		printf("[COOP] cheat switches set to the other player's: %x (were %x)\n", (unsigned)g.i[0], (unsigned)was);	// always on
		return true;
	}
	if((g.what & 0xFF) != EVG_CHEAT_KEYS && (g.what & 0xFF) != EVG_CHEAT_PAD) return false;	// 2 typed on the keyboard, 3 pressed on a controller
	char typed[30];
	memset(typed, 0, sizeof(typed));
	memcpy(typed, g.i, 12);
	memcpy(typed + 12, g.f, 12);
	typed[24] = (g.what >> 8) & 0xFF;
	typed[25] = (g.what >> 16) & 0xFF;
	typed[26] = (g.what >> 24) & 0xFF;
	for(int k = 0; k < 27; k++) if(typed[k] && (typed[k] < 32 || typed[k] > 126)) return true;	// off the wire: typed characters only
	if(!FindPlayerPed()) return true;
	printf("[COOP] the other player's cheat runs here\n");
	CCoop::cheatRemote = true;
	// the guest's wanted cheat raises or clears the guest's stars (the stand-in's, which the guest shows), not the host's
	bool onGuest = isHost && host.sensor && (g.what & 0xFF) == EVG_CHEAT_KEYS && GameCheatIsWanted(typed);
	if(onGuest) PlayerPush(host.sensor, PS_PED);
	CPad::CoopReplayCheat(typed, (g.what & 0xFF) == EVG_CHEAT_PAD);
	if(onGuest) PlayerPop();
	CCoop::cheatRemote = false;
	return true;
}

// host: the blow-up-cars cheat runs in both games (the typer's and the replay); a car the guest's game simulates blows up there and its wreck comes from
// there (PlaceGuestCar's "dead on the guest", the owned car's state and explosion event). Blown up here as well, the guest's car would go off twice on the
// host.
bool
CCoop::CheatSparesCar(CVehicle *v)
{
	if(!isHost || coopState != COOP_LINKED || !v) return false;
	const char *why = IsGuestCar(v) ? "the guest's car" : IsGuestRc(v) ? "the guest's RC car" : FindOwnedVeh(v) ? "a car the guest owns"
		: nil;
	// always on
	if(why)
		printf("[COOP] blow-up-cars cheat: car %d (model %d) is %s: left to the guest's game\n",
			HandleOfVehicle(v), v->GetModelIndex(), why);
	return why != nil;
}

// The Predator's fixed guns hit with no attacker (FireOneInstantHitRound: InflictDamage(nil, ...)). On the guest a hit on a host ped or car is
// sent to the host only when the guest's player or its vehicle made it (CCoop::OnDamage), so its boat's rounds would hurt nothing (the guest's police boat
// could not damage the target boat). Named as the boat for the length of each round.
static CVehicle *fixedGunBy;
void CCoop::FixedGunBegin(CVehicle *v) {
	fixedGunBy = coopState == COOP_LINKED && !isHost && LocalPlayerDrives(v) ? v : nil;
}
void CCoop::FixedGunEnd(void) { fixedGunBy = nil; }
CEntity *CCoop::FixedGunShooter(void) { return fixedGunBy; }

uint8 CCoop::throwPower;
void CCoop::Threw(float power) {
	throwPower = (uint8)Clamp(power*100.0f, 1.0f, 127.0f);
	if(coopAudit) printf("[COOP] my throw: power %.2f\n", power);
}
float CCoop::AvatarThrowPower(void) {
	int p = haveRemote ? remote.hidden >> HID_THROW_SHIFT : 0;
	if(coopAudit) printf("[COOP] the avatar throws with power %.2f\n", p ? p/100.0f : 0.3f);
	return p ? p/100.0f : 0.3f;
}

uint8 localBoatShots, localVehRockets;
void
CCoop::VehRocketFired(CVehicle *v)
{
	if(coopState == COOP_LINKED && LocalPlayerDrives(v)) localVehRockets++;
}

bool CCoop::HostGunship(CEntity *e) {
	return e && !isHost && coopState == COOP_LINKED && guest.link.gunshipRef && e == (CEntity*)SafeVehAt(guest.link.gunshipRef);
}

void
CCoop::BoatGunFired(CVehicle *v)
{
	if(coopState == COOP_LINKED && LocalPlayerDrives(v)) localBoatShots++;
}

// The players' own lines (VC: Tommy's taunts, pain, busted lines) reach the other game as the sample said: the avatar
// says that one where it stands. Only these: the avatar's engine makes none of its own. They travel as an optional block
// (COOP_BLOCK_PLAYER_LINE): a build without the feature on either side links all the same, and its avatar says no lines.
static uint8 localLineSeq;
static uint16 localLine;
static uint32 localLineAt;	// when it was said (0 never)
#define COOP_LINE_RESEND_MS 2000	// a line rides every state packet this long after it was said: a lost packet loses none

void
CCoop::PlayerSaid(CEntity *e, int32 sample)
{
	if(e && e == FindPlayerPed() && sample >= 0 && sample < 0xFFFF){
		localLine = sample;
		localLineSeq++;
		localLineAt = NowMs();
		if(coopAudit) printf("[COOP] my player says line %d\n", sample);
	}
}

int
FillPlayerLineBlock(uint8 *out, int cap)
{
	BlockPlayerLine b = { localLine, localLineSeq, 0 };
	if(!localLineAt || (int32)(NowMs() - localLineAt) > COOP_LINE_RESEND_MS || cap < (int)sizeof(b)) return 0;
	memcpy(out, &b, sizeof(b));
	return sizeof(b);
}

void
ApplyPlayerLineBlock(const uint8 *data, int len)
{
	BlockPlayerLine b;
	CoopBlockCopy(&b, sizeof(b), data, len);
	coopLink.lineIn = b.line;
	coopLink.lineSeqIn = b.seq;
	coopLink.lineInHave = true;
}

void
ReplayAvatarLine(void)
{
	if(coopState != COOP_LINKED || !haveRemote){
		coopLink.lineKnown = false;
		coopLink.avatarLine = -1;
		return;
	}
	if(!coopLink.lineInHave) return;	// no line said lately (the block comes only then), or a build without the feature
	// a block comes only for a while after its line was said: the first one of a link is a new line too
	if(!coopLink.lineKnown || coopLink.lineSeqIn != coopLink.lineSeen){
		coopLink.avatarLine = coopLink.lineIn;
		coopLink.avatarLineAt = NowMs();
		printf("[COOP] the other player says line %d\n", coopLink.lineIn);	// always on (rare: a line every few seconds at most)
	}
	coopLink.lineSeen = coopLink.lineSeqIn;
	coopLink.lineKnown = true;
}

int32
CCoop::AvatarLine(void)
{
	int32 s = coopLink.avatarLine;
	coopLink.avatarLine = -1;
	return s >= 0 && (int32)(NowMs() - coopLink.avatarLineAt) < 1000 ? s : -1;	// said while the avatar was out of earshot: stale
}

// the other player's Predator fires: this game's copy of its boat shows the two rounds (CVehicle::DoFixedMachineGuns' muzzles, 60 m
// ahead) and their sound. Visual only: the guest's hits travel as its hit events, the host's on mirrors are the host's damage
void
ReplayBoatShots(void)
{
	uint8 &seen = coopLink.boatShotsSeen;
	bool &known = coopLink.boatShotsKnown;
	if(coopState != COOP_LINKED || !haveRemote){
		known = false;
		coopLink.vehRocketsKnown = false;
		return;
	}
	int n = known ? (uint8)(remote.boatShots - seen) : 0;
	seen = remote.boatShots;
	known = true;
	int rockets = coopLink.vehRocketsKnown ? (uint8)(remote.vehRockets - coopLink.vehRocketsSeen) : 0;
	coopLink.vehRocketsSeen = remote.vehRockets;
	coopLink.vehRocketsKnown = true;
	if((n <= 0 || n > 8) && (rockets <= 0 || rockets > 8)) return;
	CVehicle *v = nil;
	if(isHost){ if(host.guestCurVeh >= 0 && host.guestCurSeat == 0) v = CPools::GetVehicle(host.guestCurVeh); }
	else if(remote.seatVeh >= 0 && remote.seatIdx == 0){
		MirrorVeh *m = FindMirrorVehById(remote.seatVeh);
		if(m) v = m->veh;
	}
	if(!v) return;
	// a gunship (the game's own muzzles): its rounds on both sides; its rockets on the guest only (the guest's own reach the host as
	// CoopProj)
	if(!v->IsBoat()){
		if(n > 0 && n <= 8) GameReplayVehGun(v, n);
		if(rockets > 0 && rockets <= 8 && !isHost){
			guest.link.gunshipRef = CPools::GetVehicleRef(v);
			GameReplayVehRockets(v, rockets);
			printf("[COOP] the host's vehicle %d fired %d rocket pair(s): flown from its copy\n", HandleOfVehicle(v), rockets);
		}
		return;
	}
	if(n <= 0 || n > 8) return;
	CVector fwd(v->GetForward().x, v->GetForward().y, 0.0f);
	if(fwd.MagnitudeSqr() < 0.01f) fwd = CVector(0.0f, 1.0f, 0.0f);
	fwd.Normalise();
	for(int i = 0; i < Min(n, 3); i++)
		for(int side = -1; side <= 1; side += 2){
			CVector src = v->GetMatrix() * CVector(2.0f*side, 2.5f, 1.0f), dst = src + fwd*60.0f;
			GameAddTrace(src, dst);
		}
#ifdef COOP_GAME_VEH_GUN_SOUND
	GameVehGunSound(v);
#else
	DMAudio.PlayOneShot(v->m_audioEntityId, SOUND_WEAPON_SHOT_FIRED, 0.0f);
#endif
	static uint32 said;
	if(CoopEvery(said, 1000)){
		printf("[COOP] the other player's boat guns fired %d time(s): shown on boat %d\n", n, HandleOfVehicle(v));
	}
}

bool
CCoop::LocalPlayerDrives(CVehicle *v)
{
	if(coopState != COOP_LINKED) return true;
	CPed *me = CCoop::RealHostPed();
	return v && me && v->pDriver == me;
}

// This game's horn key (horn, siren, hydraulics, the horn-jump cheat) on v is not its own: linked, and the other player (or nobody here) drives it.
// Each copy of a player's car is STATUS_PLAYER, so the engine read pad 0 on the other player's copy too: a passenger's horn key sounded the driver's car
// here only and flipped a police car's siren until the next damage record. The horn and siren come from the driver's game (mirror list, state packet).
static uint32 keysSaid[2];	// (a log throttle: the horn, the rest)
bool
CCoop::KeysNotMine(CVehicle *v, const char *what)
{
	if(LocalPlayerDrives(v)) return false;
	uint32 &said = keysSaid[strcmp(what, "horn") ? 1 : 0];
	if(CPad::GetPad(0)->GetHorn() && CoopEvery(said, 2000)){
		printf("[COOP] my horn key is not vehicle %d's %s: the other player drives it\n", HandleOfVehicle(v), what);
	}
	return true;
}

// Flying and boat control read pad 0 for any STATUS_PLAYER vehicle, and this game's copy of the vehicle the other player drives is one (VC: the
// walk key is the thrust of a heli, so walking pushed the other player's helicopter about between two placings; a passenger's keys flew it).
static uint32 padSaid;
int
CCoop::DriverPad(CVehicle *v)
{
	if(LocalPlayerDrives(v)) return 0;
	CPad *pad = CPad::GetPad(1);
	pad->DisablePlayerControls = PLAYERCONTROL_ENABLED;
	pad->NewState.Clear();
	pad->OldState.Clear();
	if(coopAudit && (CPad::GetPad(0)->GetAccelerate() || CPad::GetPad(0)->GetBrake()) && CoopEvery(padSaid, 2000)){
		printf("[COOP] my pedals are not vehicle %d's: the other player drives it\n", HandleOfVehicle(v));
	}
	return 1;
}

bool
CCoop::BoardBoatAsPassenger(CPed *ped, CVehicle *boat)
{
	if(coopState != COOP_LINKED || !ped || !boat || !boat->IsBoat() || !boat->pDriver || boat->pDriver == ped || ped->bInVehicle)
		return false;
	int seat = -1;
	for(int i = 0; i < boat->m_nNumMaxPassengers; i++) if(!boat->pPassengers[i]){
		seat = i;
		break;
	}
	if(seat < 0) return false;
	ped->m_objective = OBJECTIVE_ENTER_CAR_AS_PASSENGER;
	ped->WarpPedIntoCar(boat);
	// a player dropped onto the deck was mid-landing: the warp takes its landing anim away and nothing would end the flag (VC: it blocked
	// every objective)
	ped->bIsLanding = false;
	// WarpPedIntoCar does not count it: leaving underflowed the count
	if(PassengerSlotOf(boat, ped, boat->m_nNumMaxPassengers) >= 0) boat->m_nNumPassengers++;
	printf("[COOP] boarded boat %d as its passenger (seat %d), %s at the wheel\n",
		HandleOfVehicle(boat), seat + 1, boat->pDriver == proxy ? "the other player" : "someone");
	return true;
}

// guest: its player's grenades, molotovs and rockets in flight
void
FillProjectiles(CoopProj *out)
{
	memset(out, 0, COOP_MAX_PROJ*sizeof(CoopProj));
	if(!FindPlayerPed()) return;
	int n = 0;
	for(int i = 0; i < NUM_PROJECTILES; i++){
		CProjectileInfo &pi = gaProjectileInfo[i];
		CProjectile *pr = CProjectileInfo::ms_apProjectile[i];
		// its own, and those of the vehicle it flies (VC: the Hunter's rockets)
		if(!pi.m_bInUse || !pr || !(pi.m_pSource == FindPlayerPed() || (pi.m_pSource && pi.m_pSource == (CEntity*)FindPlayerVehicle())))
			continue;
		if(!CoopProjSent(pi.m_eWeaponType)) continue;
		if(n == COOP_MAX_PROJ){	// always on, at most every 10 s: the rest fly on the guest only (their blasts still reach the host)
			static uint32 said;
			if(CoopEvery(said, 10000)){
				printf("[COOP] projectiles: more than %d of mine in flight, the rest not shown on the host\n", COOP_MAX_PROJ);
			}
			break;
		}
		CoopProj &e = out[n++];
		e.type = pi.m_eWeaponType;
		e.id = i + 1;
		PackVec(e.pos, pr->GetPosition());
		PackVec(e.vel, pr->GetMoveSpeed());
	}
}

// the ghost of the guest's projectile slot i, nil once the engine deleted it (area clears, object cleanup)
static CObject *
Ghost(int i)
{
	if(host.projGhost[i] && !ObjAlive(host.projGhost[i], host.projGhostRef[i])) host.projGhost[i] = nil;
	return host.projGhost[i];
}

static void
DropGhost(int i)
{
	if(!Ghost(i)) return;
	CWorld::Remove(host.projGhost[i]);
	delete host.projGhost[i];
	host.projGhost[i] = nil;
}

void
HeliWatch(int8 *was)
{
	for(int i = 0; i < NUM_HELIS; i++) was[i] = CHeli::pHelis[i] ? CHeli::pHelis[i]->m_heliStatus : -1;
}

void
HeliWatchEnd(const int8 *was, HeliShotBy by)
{
	static uint32 said;
	// audit: what the guest's bullets do to the helis
	if(coopAudit && proxy && by == HELISHOT_BULLET && CoopEvery(said, 1000)){
		CVector from = proxy->GetPosition(), to = WireVec(remote.shotAt);
		for(int i = 0; i < NUM_HELIS; i++) if(CHeli::pHelis[i])
			printf("[COOP] guest bullets: heli %d has %d damage, status %d, bullet proof %d, %.0f m from the avatar, the shot aimed %.1f m from it (%.0f m long)\n",
				i, (int)CHeli::pHelis[i]->m_nBulletDamage, CHeli::pHelis[i]->m_heliStatus,
				(int)CHeli::pHelis[i]->bBulletProof, (CHeli::pHelis[i]->GetPosition() - from).Magnitude(),
					(CHeli::pHelis[i]->GetPosition() - to).Magnitude(), (to - from).Magnitude());
	}
	for(int i = 0; i < NUM_HELIS; i++)
		// shot down: it falls for seconds yet, the crime comes when it blows up
		if(CHeli::pHelis[i] && was[i] >= 0 && CHeli::pHelis[i]->m_heliStatus != was[i]){
			host.link.heliByGuest |= 1 << i;
			printf("[COOP] the guest's %s shot heli %d down\n", by == HELISHOT_BULLET ? "bullet" : "rocket", i);
		}
}

// host: a guest rocket hits what only its rocket test sees (CProjectileInfo runs it for real rockets): the police helis, III's Cesnas (GameRocketAt).
// As the stand-in: the tests register CRIME_DESTROYED_CESSNA / CRIME_SHOOT_HELI on the player in focus (else the host would get the guest's stars)
void
GuestRocketAt(CVector pos)
{
	PlayerPush(host.sensor, PS_PED);
	GameRocketAt(pos);
	int8 was[NUM_HELIS];
	HeliWatch(was);
	bool heli = CHeli::TestRocketCollision(&pos);
	HeliWatchEnd(was, HELISHOT_ROCKET);
	PlayerPop();
	if(heli)
		printf("[COOP] guest's rocket hit a heli at %.0f %.0f %.0f (guest wanted %d)\n",
			pos.x, pos.y, pos.z, host.sensor ? host.sensor->m_pWanted->GetWantedLevel() : -1);
}

// host: show those projectiles in flight (no collision, no gravity, no explosion of their own); the pass also gives IS_PROJECTILE_IN_AREA something to see
void
ApplyProjectiles(const CoopProj *in)
{
	bool seen[NUM_PROJECTILES] = {};
	host.projGhostMs = NowMs();
	for(int j = 0; j < COOP_MAX_PROJ; j++){
		const CoopProj &e = in[j];
		int i = (int)e.id - 1;
		if(!e.type || i < 0 || i >= NUM_PROJECTILES) continue;
		if(!CoopProjSent(e.type)) continue;	// off the wire
		int model = CoopProjModel(e.type);
		CVector pos = WireVec(e.pos);
		seen[i] = true;
		GameProjGhost(e.type, pos);
		if(!Ghost(i)){
			CBaseModelInfo *mi = CModelInfo::GetModelInfo(model);
			if(!mi || !CStreaming::HasModelLoaded(model) || !mi->GetRwObject()){
				CStreaming::RequestModel(model, STREAMFLAGS_DONT_REMOVE);
				continue;
			}
			CObject *o = new CObject(model, false);
			if(!o) continue;	// the object pool is full
			o->bUsesCollision = false;
			o->bAffectedByGravity = false;
			o->SetPosition(pos);
			o->GetMatrix().UpdateRW();
			o->UpdateRwFrame();
			CWorld::Add(o);
			host.projGhost[i] = o;
			host.projGhostRef[i] = CPools::GetObjectRef(o);
			// the engine may delete it (area clears, object cleanup): the pointer goes nil instead of dangling into CWorld::Remove
			o->RegisterReference((CEntity**)&host.projGhost[i]);
			printf("[COOP] guest's projectile type %d in flight shown\n", (int)e.type);
		}else{
			CObject *o = host.projGhost[i];
			if(e.type == COOP_WEAPON_ROCKETLAUNCHER) GuestRocketAt(pos);
			CWorld::Remove(o);
			o->SetPosition(pos);
			o->GetMatrix().UpdateRW();
			o->UpdateRwFrame();
			CWorld::Add(o);
		}
	}
	for(int i = 0; i < NUM_PROJECTILES; i++)
		if(!seen[i]) DropGhost(i);
}

void
ExpireProjectileGhosts(void)	// the link went away with projectiles in the air
{
	if(CoopLongAgo(NowMs(), host.projGhostMs, 1000))
		for(int i = 0; i < NUM_PROJECTILES; i++) DropGhost(i);
}

// IS_PROJECTILE_IN_AREA: the guest's too
bool
CCoop::GuestProjectileIn(float x1, float x2, float y1, float y2, float z1, float z2)
{
	if(!isHost) return false;
	for(int i = 0; i < NUM_PROJECTILES; i++)
		if(CObject *o = Ghost(i)){
			const CVector &p = o->GetPosition();
			if(p.x >= x1 && p.x <= x2 && p.y >= y1 && p.y <= y2 && p.z >= z1 && p.z <= z2) return true;
		}
	return false;
}

// host: whose crime a shot-down heli is when it blows up, seconds after the hit (CHeli::UpdateHelis gives it to the player in
// focus: the host would get the stars for a heli the guest shot down)
CPlayerPed*
CCoop::HeliCulprit(int slot)
{
	bool byGuest = host.sensor && (host.link.heliByGuest & 1 << slot);
	host.link.heliByGuest &= ~(1 << slot);
	if(byGuest) printf("[COOP] heli %d shot down by the guest: its crime\n", slot);
	return byGuest ? host.sensor : FindPlayerPed();
}
