// The players' and mirror peds' animations: the set a ped plays read for the wire, and the sender's set (or a mirror ped's) played
// again on a copy, with the gait kept running.
#include "coop_internal.h"
#include "CopPed.h"
#include "Wanted.h"
#include "EmergencyPed.h"
#include "AudioManager.h"
#include "CarCtrl.h"
#include "AnimBlendAssocGroup.h"
#include "WaterCannon.h"
#include "References.h"
#include "PlayerInfo.h"

// test switches, read once (release reads none: TestEnv)
static const bool dumpAnims = TestEnv("COOP_DUMPANIMS") != nil;	// the player's anim set as sent, twice a second
static const bool pedAnimLog = LogEnv("COOP_PEDANIMLOG") != nil;	// mirror peds' anims changed or missing
static const bool truthLog = LogEnv("COOP_TRUTHLOG") != nil;	// mirror peds' anims missing here

// host: the animations a ped plays that the guest could not guess from its speed (hit reactions, falls, death, fights...)
void
ReadPedAnims(CPed *p, NpcPed &e)
{
	CAnimBlendAssociation *best[2] = { nil, nil };
	int ids[2] = { 0, 0 };
	// a ped without a model has no anim list (GetClump() on a null object crashes in SendOwned: a ped just taken may have its
	// clump purged by streaming)
	if(p->m_rwObject)
	for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(p->GetClump()); a; a = RpAnimBlendGetNextAssociation(a)){
		if(a->flags & ASSOC_MOVEMENT) continue;	// death and hit anims are flagged partial, so partial ones count
		// the four gait loops travel as moveState; start-walk, run-stops and the idle variations (panting after a flee, looking at the camera)
		// go as anims
		if(a->blendAmount < 0.3f) continue;
		int id = a->animId;
#ifdef COOP_LOOSE_ANIMS	// SA: a clip a script or a gang member plays from an anim block has no anim id (-1): sent as its block and place there
		if(id < 0 || (!CoopAnimIsStd(id) && GameAssocGroup(a) != GameWeaponAnimGroup(p->GetWeapon()->m_eWeaponType)
			&& GameAssocGroup(a) != GameSceneAnimGroup(id))){
			if((id = GameClipId(a->hierarchy)) < 0) continue;
		}else
#endif
		if(CoopAnimIsGait(id)) continue;
		// past the standard ones only a scene group's (VC: a club's dancers) or the weapon's own (VC: a worker's hammer swing) count, played there
		// from the same weapon's group
		if(id == a->animId && !CoopAnimIsStd(id)
			&& (GameAssocGroup(a) < 0
				|| (GameAssocGroup(a) != GameWeaponAnimGroup(p->GetWeapon()->m_eWeaponType)
					&& GameAssocGroup(a) != GameSceneAnimGroup(a->animId))))
			continue;
		// a door anim that finished and lingers on a seated ped (close door at its last frame): listed for ever, the copy would keep its arm
		// on the door
		if(IsDoorAnim(a->animId) && !a->IsRunning() && a->currentTime >= a->hierarchy->totalLength - 0.02f) continue;
		// the same anim started again over its own fading one: one place, not both
		if((best[0] && ids[0] == id) || (best[1] && ids[1] == id)){
			int k = best[0] && ids[0] == id ? 0 : 1;
			if(a->blendDelta > best[k]->blendDelta || (a->blendDelta == best[k]->blendDelta && a->blendAmount > best[k]->blendAmount)) best[k] = a;
			continue;
		}
#ifdef COOP_LOOSE_ANIMS	// a face takes only a place no anim of the body wants
		bool face = COOP_ANIM_IS_FACE(id), over0 = best[0] && COOP_ANIM_IS_FACE(ids[0]), over1 = best[1] && COOP_ANIM_IS_FACE(ids[1]);
		if(face && best[0] && best[1]) continue;
		if(!face && best[0] && best[1] && (over0 || over1)){
			best[over0 ? 0 : 1] = a;
			ids[over0 ? 0 : 1] = id;
			continue;
		}
#endif
		if(!best[0] || a->blendAmount > best[0]->blendAmount){
			best[1] = best[0];
			ids[1] = ids[0];
			best[0] = a;
			ids[0] = id;
		}
		else if(!best[1] || a->blendAmount > best[1]->blendAmount){
			best[1] = a;
			ids[1] = id;
		}
	}
	e.animA = ids[0];
	e.timeA = best[0] ? Clamp(best[0]->currentTime*1000.0f, 0.0f, 65000.0f) : 0;
	e.flagsA = best[0] ? (best[0]->flags & (ASSOC_REPEAT | ASSOC_DELETEFADEDOUT | ASSOC_FADEOUTWHENDONE | ASSOC_FRONTAL))
		| (best[0]->IsRunning() ? 0 : COOP_ANIM_HELD) : 0;
	e.animB = ids[1];
	e.timeB = best[1] ? Clamp(best[1]->currentTime*1000.0f, 0.0f, 65000.0f) : 0;
	e.flagsB = best[1] ? (best[1]->flags & (ASSOC_REPEAT | ASSOC_DELETEFADEDOUT | ASSOC_FADEOUTWHENDONE | ASSOC_FRONTAL))
		| (best[1]->IsRunning() ? 0 : COOP_ANIM_HELD) : 0;
#ifdef COOP_LOOSE_ANIMS
	if(ids[0] >= COOP_CLIP_FIRST) e.flagsA |= best[0]->flags & COOP_CLIP_FLAGS;
	if(ids[1] >= COOP_CLIP_FIRST) e.flagsB |= best[1]->flags & COOP_CLIP_FLAGS;
#endif
	e.state = p->m_nPedState;
	e.flags = p->DyingOrDead() ? NPF_DEAD : 0;
	e.shots = pedShots[PedSlot(p)];
	e.owner = e.ownerSeq = e.health = 0;
}

// ---------------------------------------------------------------- the players' whole animation state (the avatar is a puppet of it)
// Each association of the sender's player goes out as group + id (naming the hierarchy), time, blend, speed and running/repeat; the
// avatar gets exactly that set every frame and nothing else: no gait picked here from a move state, no two-anim summary, no local
// engine anims left over.
// where an anim id sits in a group's list, or -1 when the group's block is not loaded or the group lacks it. VC groups start at a first anim
// id (the bike groups at ANIM_BIKE_RIDE): indexed by the raw id no bike anim is ever found
static int
GroupIndex(const CAnimBlendAssocGroup &grp, int id)
{
	int idx = id - COOP_ANIM_FIRST(grp);
	return grp.assocList && idx >= 0 && idx < grp.numAssociations ? idx : -1;
}

static bool
GroupHolds(int g, CAnimBlendAssociation *a)
{
	CAnimBlendAssocGroup *grp = CAnimManager::GetAssocGroup(g);
	// a rider's bike anims would never go on the wire if the group were indexed by the raw id
	int idx = GroupIndex(*grp, a->animId);
	return idx >= 0 && grp->assocList[idx].hierarchy == GameAnimSource(a->hierarchy);
}

static int
GroupOf(CAnimBlendAssociation *a)
{
	// a hit is checked against its group again: VC unloads anim blocks, and another hierarchy comes at the same address
	// (process-wide: an entry is checked against its group at every use)
	static CAnimBlendHierarchy *cacheH[64];
	static int8 cacheG[64];
	int slot = ((uintptr)a->hierarchy >> 4) & 63;
	if(cacheH[slot] == a->hierarchy && cacheG[slot] >= 0 && GroupHolds(cacheG[slot], a)) return cacheG[slot];
	int found = -1;
	for(int g = 0; g < NUM_ANIM_ASSOC_GROUPS && found < 0; g++)
		if(GroupHolds(g, a)) found = g;
	cacheH[slot] = a->hierarchy;
	cacheG[slot] = found;
	return found;
}

void
ReadAnimSet(CPed *p, CoopPacket &out)
{
	out.numAnims = 0;
	for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(p->GetClump()); a
		&& out.numAnims < COOP_MAX_ANIMS; a = RpAnimBlendGetNextAssociation(a)){
		if(a->blendAmount < 0.01f && a->blendDelta <= 0.0f) continue;	// on its way out
		int g = GroupOf(a), id = a->animId;
#ifdef COOP_LOOSE_ANIMS	// SA: a script's anims by block and name (the parachute's), of no group
		if(g < 0 && (id = GameLooseAnimId(a)) >= 0) g = COOP_ANIM_LOOSE;
#endif
		if(g < 0) continue;	// not a ped group's (a cutscene's): nothing the other side could name
		CoopAnim &e = out.anims[out.numAnims++];
		e.id = id;
		e.group = g;
		e.flags = (a->IsRunning() ? ANIMF_RUNNING : 0) | (a->IsRepeating() ? ANIMF_REPEAT : 0);
#ifdef COOP_LOOSE_ANIMS
		if(g == COOP_ANIM_LOOSE && id >= COOP_CLIP_FIRST) e.flags |= a->flags & COOP_CLIP_FLAGS;
#endif
		e.timeMs = (uint16)Clamp(a->currentTime*1000.0f, 0.0f, 65535.0f);
		e.blend = (uint8)Clamp(a->blendAmount*255.0f + 0.5f, 0.0f, 255.0f);
		e.speed = (uint8)Clamp(a->speed*64.0f + 0.5f, 0.0f, 255.0f);
	}
	if(dumpAnims && p == FindPlayerPed()){	// test only: the anim set sent, twice a second
		static uint32 said;
		if(CoopEvery(said, 500)){
			char buf[1024];	// one printf: another thread's line cannot land inside it
			int n = CoopAppended(0, snprintf(buf, sizeof(buf), "[COOP] anim set:"), sizeof(buf));
			for(int i = 0; i < out.numAnims; i++)
				n = CoopAppended(n, snprintf(buf + n, sizeof(buf) - n, " %d/%d f%d t%d b%d s%d",
					out.anims[i].group, out.anims[i].id, out.anims[i].flags, out.anims[i].timeMs, out.anims[i].blend, out.anims[i].speed), sizeof(buf));
			snprintf(buf + n, sizeof(buf) - n, " (state %d)", p->m_nPedState);
			printf("%s\n", buf);
		}
	}
	// first person (sniper, M16, rocket launcher): the engine plays nothing on the player, so the avatar stood with its gun down. It holds the
	// AK's aim (WEAPON_AK_body at 0.65 s): rendered with the aim IK on, 0.48-0.88 s points the rifle forward; up to 0.4 s (the weapon data's
	// loop start) it is still being raised, pointing up
	if(p == FindPlayerPed() && FirstPersonAim(p) && out.numAnims < COOP_MAX_ANIMS){
		CoopAnim &e = out.anims[out.numAnims];
		int id, group, ms;
		if(CoopFirstPersonAimAnim(p->GetWeapon()->m_eWeaponType, id, group, ms)){
			out.numAnims++;
			e.id = id;
			e.group = group;
			e.flags = 0;	// held there
			e.timeMs = ms;
			e.blend = 255;
			e.speed = 64;
		}
	}
}

bool
FirstPersonAim(CPed *p)
{
	return p->m_nPedState == COOP_PED_SNIPER_MODE;
}

// The original exes aim a gun with the mouse camera by the crosshair alone: the target key raises no arm and sets no
// bIsAimingGun, and the store holdup's check (IS_PLAYER_TARGETTING_CHAR) tests the crosshair. Sent as aiming where the camera looks.
bool
CrosshairAim(CPed *p)
{
#ifdef COOP_GAME_FEEDS_AIM	// San Andreas: GameFeedAim sets bIsAimingGun itself, off while the gun arm is blocked
	return false;
#endif
	if(p->InVehicle() || !CPad::GetPad(0)->GetTarget() || !TheCamera.Cams[TheCamera.ActiveCam].Using3rdPersonMouseCam()) return false;
	CWeapon *w = p->GetWeapon();
	return w && w->m_eWeaponType != COOP_WEAPON_UNARMED && !w->IsTypeMelee() && w->m_nAmmoTotal > 0;
}

bool
ApplyAnimSet(CPed *ped, const CoopPacket &in, int32 ageMs)
{
	return ApplyAnims(ped, in.numAnims, in.anims, ageMs);
}

bool
ApplyAnims(CPed *ped, int numAnims, const CoopAnim *anims, int32 ageMs)
{
	if(!ped->m_rwObject || numAnims == 0) return false;
	CAnimBlendAssociation *wanted[COOP_MAX_ANIMS];
	int n = Min(numAnims, COOP_MAX_ANIMS);
	for(int i = 0; i < n; i++){
		const CoopAnim &e = anims[i];
		wanted[i] = nil;
		CAnimBlendAssociation *a = nil;
#ifdef COOP_LOOSE_ANIMS
		if(e.group == COOP_ANIM_LOOSE){
			if(!(a = GameLooseAnim(ped->GetClump(), e.id))) continue;
			if(e.id >= COOP_CLIP_FIRST) a->flags = (a->flags & ~COOP_CLIP_FLAGS) | (e.flags & COOP_CLIP_FLAGS);
		}else{
#endif
		if(e.group >= NUM_ANIM_ASSOC_GROUPS) continue;
		CAnimBlendAssocGroup *grp = CAnimManager::GetAssocGroup(e.group);
		// VC: a group streamed with its block, asked for here (the other player's first-person aim holds a rifle's)
		if(!grp->assocList){
			GameGroupHasAnim(e.group, e.id);
			continue;
		}
		int idx = GroupIndex(*grp, e.id);	// the group's list starts at its first anim id (bike groups)
		if(idx < 0) continue;
		CAnimBlendHierarchy *h = grp->assocList[idx].hierarchy;
		// (by id too: two anims of a group can share one clip, the idle and the scripts' idle stance)
		for(CAnimBlendAssociation *c = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); c && !a; c = RpAnimBlendGetNextAssociation(c))
			if(c->hierarchy == h && c->animId == e.id && c->blendDelta >= 0.0f) a = c;
		if(!a){
			a = CAnimManager::AddAnimation(ped->GetClump(), (AssocGroupId)e.group, (AnimationId)e.id);
			if(!a) continue;
			a->callbackType = CAnimBlendAssociation::CB_NONE;	// ours: no engine callback ends it
			a->callback = nil;
		}
#ifdef COOP_LOOSE_ANIMS
		}
#endif
		wanted[i] = a;
		a->flags = (a->flags & ~(ASSOC_RUNNING | ASSOC_REPEAT | ASSOC_DELETEFADEDOUT | ASSOC_FADEOUTWHENDONE))
			| ((e.flags & ANIMF_RUNNING) ? ASSOC_RUNNING : 0) | ((e.flags & ANIMF_REPEAT) ? ASSOC_REPEAT : 0);
		a->blendAmount = e.blend/255.0f;
		a->blendDelta = 0.0f;
		a->speed = e.speed/64.0f;
		float len = a->hierarchy->totalLength;
		float t = e.timeMs/1000.0f + ((e.flags & ANIMF_RUNNING) ? ageMs/1000.0f*a->speed : 0.0f);	// where the sender is now
		if(len > 0.0f) t = (e.flags & ANIMF_REPEAT) ? fmodf(t, len) : Min(t, len);
		float d = Abs(a->currentTime - t);
		if((e.flags & ANIMF_REPEAT) && len > 0.0f) d = Min(d, len - d);	// a loop's wrap is no gap
		if(d > 0.08f) a->SetCurrentTime(t);
	}
#ifdef COOP_LOOSE_ANIMS	// none of them is in here yet: the ped keeps what it has, no pose at all otherwise
	bool any = false;
	for(int i = 0; i < n; i++) any |= wanted[i] != nil;
	if(!any) return false;
#endif
	// anything else goes: the engine's own (a fall, a flinch, a gait it picked)
	for(CAnimBlendAssociation *c = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); c; c = RpAnimBlendGetNextAssociation(c)){
		bool keep = false;
		for(int i = 0; i < n && !keep; i++) keep = wanted[i] == c;
		if(keep) continue;
		FadeAndDelete(ped, c, -1000.0f);
		c->blendAmount = 0.0f;
	}
	return true;
}

#ifdef COOP_LOOSE_ANIMS
// ---- the peds seated in vehicles: their pose (a driver's, a tired one's, a biker's) and what plays over it (tapping along, a drive-by)

// (process-wide: a ped's handle is the host's, one owner each)
struct SeatHeard {
	SeatAnims s;
	uint32 at, heard;
};
static SeatHeard seatHeard[COOP_POOL_SLOTS];
static uint32 seatUpSig[COOP_POOL_SLOTS], seatUpAt[COOP_POOL_SLOTS];	// guest: the peds it owns, as last sent (CoopHostTables.seatSig)
static uint8 seatOut[sizeof(SeatHeader) + COOP_SEATS_PER_PACKET*sizeof(SeatAnims)];

static bool
FillSeatAnims(CPed *p, int32 id, SeatAnims &s)
{
	COOP_SCRATCH static CoopPacket set;
	ReadAnimSet(p, set);
	memset(&s, 0, sizeof(s));
	s.id = id;
	while(s.n < COOP_SEAT_ANIMS){	// the strongest first
		int best = -1;
		for(int i = 0; i < set.numAnims; i++) if(set.anims[i].blend && (best < 0 || set.anims[i].blend > set.anims[best].blend)) best = i;
		if(best < 0) break;
		s.a[s.n++] = set.anims[best];
		set.anims[best].blend = 0;
	}
	return s.n > 0;
}

static void
SendSeatAnims(void)
{
	uint32 *sigs = isHost ? HostTables().seatSig : seatUpSig, *ats = isHost ? HostTables().seatAt : seatUpAt;
	uint32 now = NowMs();
	int n = 0;
	auto flush = [&](){
		if(!n) return;
		SeatHeader h;
		memset(&h, 0, sizeof(h));
		WireHead(h.head, COOP_SEAT_MAGIC);
		h.n = n;
		h.sentMs = now;
		memcpy(seatOut, &h, sizeof(h));
		Out(seatOut, sizeof(h) + n*sizeof(SeatAnims));
		n = 0;
	};
	auto add = [&](CPed *p, int32 id){
		if(!p || !p->m_rwObject || p->IsPlayer() || p == proxy || !p->bInVehicle || !p->m_pMyVehicle) return;
		SeatAnims s;
		if(!FillSeatAnims(p, id, s)) return;
		// a blend counts in four steps: a fade in or out goes as it runs
		uint32 sig = id;
		for(int i = 0; i < s.n; i++)
			sig = sig*31 + (uint32)s.a[i].id*7 + s.a[i].group*131 + s.a[i].flags*17 + (s.a[i].blend >> 6);
		int slot = PedSlot(p);
		if(sig == sigs[slot] && CoopElapsed(now, ats[slot]) < 500) return;
		sigs[slot] = sig;
		ats[slot] = now;
		memcpy(seatOut + sizeof(SeatHeader) + n*sizeof(SeatAnims), &s, sizeof(s));
		if(++n == COOP_SEATS_PER_PACKET) flush();
	};
	if(isHost){
		CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
		for(int i = 0; i < pp->GetSize(); i++){
			CPed *p = pp->GetSlot(i);
			if(!p || GuestDist2(p->GetPosition()) > COOP_VEH_RANGE*COOP_VEH_RANGE || FindOwnedPed(p)) continue;
			add(p, CPools::GetPedRef(p));
		}
	}else
		for(int i = 0; i < COOP_MIRROR_PEDS; i++)
			if(guest.mirrorPeds[i].ped && guest.mirrorPeds[i].owned) add(guest.mirrorPeds[i].ped, guest.mirrorPeds[i].id);
	flush();
}

void
HandleSeatPacket(const uint8 *buf, int n)
{
	SeatHeader h;
	memcpy(&h, buf, sizeof(h));
	if(h.n > COOP_SEATS_PER_PACKET || n != (int)(sizeof(h) + h.n*sizeof(SeatAnims)) || (!isHost && !guest.guestActive)) return;
	uint32 at = ArrivedMs() - AgeOf(isHost ? host.link.ownAge : guest.link.npcAge, ArrivedMs(), h.sentMs);
	const uint8 *q = buf + sizeof(h);
	for(int i = 0; i < h.n; i++, q += sizeof(SeatAnims)){
		SeatAnims s;
		memcpy(&s, q, sizeof(s));
		if(s.id < 0 || s.n > COOP_SEAT_ANIMS) continue;
		SeatHeard &d = seatHeard[(uint32)(s.id >> 8) % COOP_POOL_SLOTS];
		if(d.s.id == s.id && d.at && (int32)(at - d.at) < 0) continue;	// reordered
		d.s = s;
		d.at = at;
		d.heard = NowMs();
	}
}

static void
PlaySeatAnims(CPed *p, int32 id)
{
	if(!p || id < 0 || !p->m_rwObject || !p->bInVehicle || !p->m_pMyVehicle) return;
	const SeatHeard &d = seatHeard[(uint32)(id >> 8) % COOP_POOL_SLOTS];
	uint32 now = NowMs();
	if(d.s.id != id || !d.at || CoopElapsed(now, d.heard) > 1500) return;
	ApplyAnims(p, d.s.n, d.s.a, (int32)(now - d.at));
}

void
SeatAnimsFrame(void)
{
	if(coopState != COOP_LINKED || !HavePeer()) return;
	SendSeatAnims();
	if(isHost){
		for(int i = 0; i < host.numOwned; i++) if(!host.owned[i].isVeh) PlaySeatAnims(host.owned[i].pm.ped, host.owned[i].id);
	}else if(guest.guestActive)
		for(int i = 0; i < COOP_MIRROR_PEDS; i++){
			MirrorPed *m = &guest.mirrorPeds[i];
			if(m->ped && !m->owned && !m->entering && !m->exiting) PlaySeatAnims(m->ped, m->id);
		}
}
#endif

static void
PlayHostAnim(CPed *ped, int16 id, uint16 timeMs, uint16 flags)
{
	CAnimBlendAssociation *a;
#ifdef COOP_LOOSE_ANIMS
	if(id >= COOP_CLIP_FIRST){
		if(!ped->m_rwObject) return;
		a = GameClipBlend(ped->GetClump(), id, flags & COOP_CLIP_FLAGS, 6.0f);	// nil: its block is asked for, the next packet plays it
	}else{
#endif
	// a weapon's own anim: from the group of the weapon in its hand (the same weapon as the host's ped)
	int group = CoopAnimIsStd(id) ? COOP_ANIMGRP_STD : GameSceneAnimGroup(id) >= 0 ? GameSceneAnimGroup(id)
		: GameWeaponAnimGroup(ped->GetWeapon()->m_eWeaponType);
	// GetClump() asserts on a missing model; the id is off the wire
	if(!ped->m_rwObject || id < 0 || group < 0 || (!CoopAnimIsStd(id) && !GameGroupHasAnim(group, id))) return;
	a = RpAnimBlendClumpGetAssociation(ped->GetClump(), id);
	if(a && !CoopAnimIsStd(id) && GameAssocGroup(a) != group){
		// the last weapon's anim: the weapon groups share their ids, and BlendAnimation would bring that one back in
		for(CAnimBlendAssociation *c = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); c; c = RpAnimBlendGetNextAssociation(c))
			if(c->animId == id && GameAssocGroup(c) != group) FadeAndDelete(ped, c, -8.0f);
		for(a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
			if(a->animId == id && GameAssocGroup(a) == group && a->blendDelta >= 0.0f) break;
		if(!a && (a = CAnimManager::AddAnimation(ped->GetClump(), (AssocGroupId)group, (AnimationId)id))){
			a->blendAmount = 0.0f;
			a->blendDelta = 8.0f;
		}
	}else if(!a || a->blendDelta < 0.0f){
		// fading out here (a gait change blended over it) while the host still plays it: back in
		a = CAnimManager::BlendAnimation(ped->GetClump(), (AssocGroupId)group, (AnimationId)id, 6.0f);
		if(a && !CoopAnimIsStd(id) && coopAudit) printf("[COOP] mirror ped %p plays weapon anim %d from group %d\n", (void*)ped, id, group);
	}
#ifdef COOP_LOOSE_ANIMS
	}
#endif
	if(!a) return;
	float t = timeMs/1000.0f;
	if(flags & COOP_ANIM_HELD){	// stopped on a frame there (a raised gun while aiming): the same frame here
		a->flags &= ~ASSOC_RUNNING;
		if(Abs(a->currentTime - t) > 0.02f) a->SetCurrentTime(t);
	}else{
		if(!a->IsRunning() && a->currentTime < a->hierarchy->totalLength - 0.05f) a->SetRun();	// let go again
		if(Abs(a->currentTime - t) > 0.25f) a->SetCurrentTime(t);
	}
	// not faded at its own end: the other side ends it, StopHostAnim. A punch the player repeats restarts there before its end; the copy
	// would get to the end first, fade out and come back a packet later (a gap in every combo, the jump's glide the same)
	// (nor as a movement: the list never has one, and SA's fight shuffles come flagged so from their group: the copy's gait would fade it out)
	a->flags = (a->flags & ~(ASSOC_REPEAT | ASSOC_DELETEFADEDOUT | ASSOC_FADEOUTWHENDONE | ASSOC_MOVEMENT))
		| (flags & ~(COOP_ANIM_HELD | ASSOC_FADEOUTWHENDONE | ASSOC_DELETEFADEDOUT));
}

static void
StopHostAnim(CPed *ped, int16 id)
{
	if(!ped->m_rwObject) return;	// GetClump() asserts on a missing model
	if(CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(ped->GetClump(), id)){
		FadeAndDelete(ped, a, -4.0f);
	}
}

// the copies struck by a hit that counts for nothing here, and when: the engine starts the flinch whatever the damage hook answers
static struct {
	CPed *ped;
	uint32 at;
} harmlessHits[32];
static int harmlessNext;

void
CCoop::HarmlessHit(CPed *ped)
{
	if(!IsMirrorPed(ped)) return;
	int k = 0;
	while(k < 32 && harmlessHits[k].ped != ped) k++;
	if(k == 32) k = harmlessNext++ % 32;
	harmlessHits[k].ped = ped;
	harmlessHits[k].at = NowMs();
}

// The engine makes the ped that was run into stumble. A ped this guest runs bumps into copies here only, so the copy's stumble is not the
// host's (one the host has too is listed, and stays). The local player's own bumps show at once
void
CCoop::PedBumped(CPed *ped, CPed *by)
{
	if(isHost || !ped || ped == FindPlayerPed() || by == FindPlayerPed()) return;
	HarmlessHit(ped);
}

// A copy is put where its original is, a little off the ground or against something here: the engine then takes it for falling, or for
// stuck, and lands it over and over (every 8 frames), each time at full blend. The host's list says whether it falls
bool
CCoop::CopyStaysGrounded(CPed *ped)
{
	if(isHost || !ped || ped->m_fHealth <= 0.0f || ped->bInVehicle || EngineDriven(ped)) return false;
	MirrorPed *m = FindMirrorPed(ped);
	if(!m || m->owned || m->exiting || (!m->entering && m->stageStart && (int32)(NowMs() - m->stageStart) < 3000)) return false;
#ifdef COOP_ANIM_IS_AIR
	return !COOP_ANIM_IS_AIR(m->playA) && !COOP_ANIM_IS_AIR(m->playB);
#else
	return false;
#endif
}

static bool
JustHitHarmlessly(CPed *ped, uint32 now)
{
	for(auto &h : harmlessHits)
		if(h.ped == ped) return CoopElapsed(now, h.at) < 300;
	return false;
}

// A copy (mirror ped, avatar) plays what the other side's ped plays, but this side's engine also starts anims on it by itself: a bump or a
// door knocks it down, a gunshot nearby makes it cower, an attack makes it flinch. The copy runs none of the states that would end them
// (its AI and states are off), so they would stick (the host's avatar lying on the ground while the host stands). An anim the
// other side has not reported for 700 ms goes (seated and car entry/exit anims are this side's own and are left alone by the callers).
static void
ReapAlienAnims(CPed *ped, int16 animA, int16 animB, int id)
{
	// (process-wide: an entry is checked against its ped's anims at every call and taken over after 500 ms unseen)
	static struct { CAnimBlendAssociation *a; CPed *ped; int16 anim; uint32 since, seen; } al[256];
	if(!ped || !ped->m_rwObject) return;
	uint32 now = NowMs();
	// (the host's copy of a ped the guest runs is never hit here: the host's own blow takes the ped back first)
	bool falseHit = ped->m_fHealth > 0.0f && (isHost || JustHitHarmlessly(ped, now));
	// an entry whose association has left its ped goes: freed, its address can come back as a new anim, which must not inherit the old
	// one's time
	for(int i = 0; i < 256; i++){
		if(!al[i].a || al[i].ped != ped) continue;
		CAnimBlendAssociation *b = RpAnimBlendClumpGetFirstAssociation(ped->GetClump());
		while(b && b != al[i].a) b = RpAnimBlendGetNextAssociation(b);
		if(!b) al[i].a = nil;
	}
	for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a; a = RpAnimBlendGetNextAssociation(a)){
		if((a->flags & ASSOC_MOVEMENT) || CoopAnimIsGait(a->animId) || !CoopAnimIsStd(a->animId) || a->animId == animA
			|| a->animId == animB)
			continue;
#ifdef COOP_LOOSE_ANIMS	// this side's own face (chewing gum, talking to itself): the other side's face is the one to show
		if(COOP_ANIM_IS_FACE(a->animId) && a->blendDelta >= 0.0f){
			FadeAndDelete(ped, a, -8.0f);
			continue;
		}
#endif
#ifdef COOP_ANIM_IS_FALL	// the copy ran into a wall, lost the ground or was made to wait here, its original was not: nothing to wait for
		// (its m_nWaitState stays: cleared, the engine's next bump starts the anim again)
		if(COOP_ANIM_IS_FALL(a->animId) && a->blendDelta >= 0.0f && ped->m_fHealth > 0.0f){
			FadeAndDelete(ped, a, -8.0f);
			a->blendAmount = 0.0f;	// pressed against the wall it is asked for again every frame: a fade never gets there
			continue;
		}
#endif
		if(falseHit && a->blendDelta >= 0.0f && a->currentTime < 0.4f && !CoopAnimIsFight(a->animId)){
			FadeAndDelete(ped, a, -8.0f);
			continue;
		}
		if(a->blendAmount < 0.3f) continue;	// (one on its way out counts: a fight idle the engine keeps setting the fade of stays for seconds)
		int k = -1, freeK = -1;
		for(int i = 0; i < 256; i++){
			if(al[i].a == a && al[i].ped == ped && al[i].anim == a->animId){
				k = i;
				break;
			}
			if(freeK < 0 && (!al[i].a || CoopElapsed(now, al[i].seen) > 500)) freeK = i;
		}
		if(k < 0){
			if(freeK < 0) continue;
			k = freeK;
			al[k].a = a;
			al[k].ped = ped;
			al[k].anim = a->animId;
			al[k].since = now;
		}
		al[k].seen = now;
		if(CoopElapsed(now, al[k].since) < 700) continue;
		printf("[COOP] anim reaped: ped %d anim %d (the other side does not play it: %u ms, blend %.2f by %.2f, time %.2f of %.2f)\n",
			id, a->animId, now - al[k].since, a->blendAmount, a->blendDelta, a->currentTime, a->hierarchy->totalLength);
		if(a->blendDelta < 0.0f) a->blendAmount = 0.0f;	// told to go before, and it did not
		FadeAndDelete(ped, a, -8.0f);
		al[k].a = nil;
	}
}

// guest: play what the host's ped plays, stop what it stopped
void
ApplyPedAnims(MirrorPed *m, const NpcPed &np)
{
	CPed *ped = m->ped;
	bool dead = (np.flags & NPF_DEAD) != 0;
	auto deathPose = [](int id){ return CoopAnimIsDeathPose(id); };
	// a corpse here keeps a death pose and nothing else, and gets one if it has none: listed dead before any fall came (a fist kill), it
	if(dead && ped->m_rwObject){
		// kept the fight stance or the punches' hit reactions (partial: any partial anim must not count for a fall) and stood
		bool lying = false;
		for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a; a = RpAnimBlendGetNextAssociation(a)){
			if(deathPose(a->animId)){ if(a->blendAmount > 0.5f || a->blendDelta > 0.0f) lying = true; }
			else if(a->blendDelta >= 0.0f) FadeAndDelete(ped, a, -8.0f);
		}
		if(!lying && !deathPose(np.animA) && !deathPose(np.animB)){
			CAnimBlendAssociation *ko = CAnimManager::BlendAnimation(ped->GetClump(), COOP_ANIMGRP_STD, COOP_ANIM_KO_FRONT, 8.0f);
			if(ko){
				ko->SetCurrentTime(ko->hierarchy->totalLength);
				ko->flags &= ~ASSOC_RUNNING;
			}
			printf("[COOP] dead mirror ped %d had no death pose: laid down\n", m->id);
		}
	}
	// a corpse the host lists with no anim of its own: it keeps its last fall here (stopping it let the walk under it stand the corpse up)
	if(dead && np.animA <= 0 && m->playA > 0) return;
	if(np.animA != m->playA && m->playA > 0 && np.animB != m->playA) StopHostAnim(ped, m->playA);
	// a ped beaten dead is listed with its fall and the fight stance it fought in: the stance (full body) under the
	if(np.animB != m->playB && m->playB > 0 && np.animA != m->playB) StopHostAnim(ped, m->playB);
	auto fightAnim = [](int id){ return CoopAnimIsFight(id); };	// partial fall kept the corpse standing here
	auto doorAnim = [](int id){ return IsDoorAnim(id); };
	// a door anim the host still lists on a seated ped (the close-door frozen at its last frame) is not for a copy already in its seat:
	// it would ride with its arm out on the door
	bool seatedHere = ped->bInVehicle && !m->entering && !m->exiting;
	// a corpse plays only death poses
	if(np.animA > 0 && !(dead && !deathPose(np.animA)) && !(seatedHere && doorAnim(np.animA)))
		PlayHostAnim(ped, np.animA, np.timeA, np.flagsA);
	if(np.animB > 0 && !(dead && !deathPose(np.animB)) && !(seatedHere && doorAnim(np.animB)))
		PlayHostAnim(ped, np.animB, np.timeB, np.flagsB);
	if(seatedHere && ped->m_rwObject)
		for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
			if(doorAnim(a->animId) && a->blendDelta >= 0.0f) FadeAndDelete(ped, a, -4.0f);
	if(np.animA != m->playA && pedAnimLog)
		printf("[COOP] ped %d anim %d -> %d (state %d, dead %d), playing here %d\n",
			m->id,
			m->playA,
			np.animA,
			np.state,
			np.flags & NPF_DEAD,
			np.animA > 0 && RpAnimBlendClumpGetAssociation(ped->GetClump(), np.animA) != nil);
	// a dead ped near the guest, every 2 s: what it is drawn with
	if((np.flags & NPF_DEAD) && ped->m_rwObject && (ped->GetPosition() - FindPlayerCoors()).MagnitudeSqr() < sq(50.0f)){
		static uint32 said;
		if(CoopEvery(said, 2000)){
			char buf[256];
			int n = 0;
			for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a
				&& n < 220; a = RpAnimBlendGetNextAssociation(a))
				if(a->blendAmount > 0.05f)
					n += snprintf(buf + n, sizeof(buf) - n, " %d@%.2f(%.2f%s)", a->animId, a->blendAmount, a->currentTime,
						(a->flags & ASSOC_PARTIAL) ? "p" : "");
			buf[n] = 0;
			printf("[COOP] dead mirror ped %d: host anim %d at %u ms, state here %d; drawn with%s\n",
				m->id, np.animA, np.timeA, ped->m_nPedState, n ? buf : " nothing");
		}
	}
	m->playA = np.animA;
	m->playB = np.animB;
	// (a puppet entry's door anims are the host's, listed: kept; 3 s after an exit or drag began, the engine's own landing and get-up are
	// left to end: reaped at 0.7 s a dragged driver would snap upright)
	if(!ped->bInVehicle && !m->exiting && !EngineDriven(ped) && !(m->stageStart && (int32)(NowMs() - m->stageStart) < 3000))
		ReapAlienAnims(ped, np.animA, np.animB, m->id);
	// a corpse here never blocks the guest (one drawn standing would be solid)
	if(np.flags & NPF_DEAD) ped->bUsesCollision = false;
	// dead: only the host's death anims. The death anim is partial, so blending it in would leave the idle under it at full weight: the corpse
	// would stand
	if((np.flags & NPF_DEAD) && ped->m_rwObject)
		for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
			// 0 is "none", not ANIM_STD_WALK
			if((((np.animA <= 0 || a->animId != np.animA) && (np.animB <= 0 || a->animId != np.animB)) || fightAnim(a->animId))
				&& !(a->flags & ASSOC_PARTIAL) && a->blendDelta >= 0.0f){
				FadeAndDelete(ped, a, -8.0f);
			}
}

// A mirror ped's or the avatar's gait, checked on every update (not only when the move state changes): SetMoveAnim does nothing
// while a blocking anim plays (hands up or cowering at a gunshot) or when its stored state already matches, so a walk lost that
// way would never come back and the ped would slide along with no legs moving.
// A missing or fading gait is blended back in fast, unless the other side's ped plays a full-body anim of its own (animA/animB).
static bool
// VC streams anim blocks with the ped models and some groups hold only part of the standard anims: BlendAnimation indexes the group's list
// unchecked
GroupHas(int group, int id)
{
	return GroupIndex(*CAnimManager::GetAssocGroup(group), id) >= 0;
}

static CAnimBlendAssociation *
SafeBlend(CPed *ped, AnimationId id, float delta)
{
	// VC streams anim blocks with the ped models: this group's may not be in memory (BlendAnimation would use a nil association)
	if(!GroupHas(ped->m_animGroup, id)) return nil;
	return CAnimManager::BlendAnimation(ped->GetClump(), ped->m_animGroup, id, delta);
}

// the four gait anims, by gait index (CoopGait, CoopMoveOfGait)
const AnimationId gaitAnims[] = { COOP_ANIM_IDLE, COOP_ANIM_WALK, COOP_ANIM_RUN, COOP_ANIM_RUNFAST };

// a copy's walk/run/sprint at the speed the other side's ped plays them (NpcPed.moveState's speed code; 0 = none sent): KeepGait and
// SetMoveAnim start them at 1.0 or this ped's own random speed, and its legs did not match how fast it moves. Every update: cheap
void
KeepGaitSpeed(CPed *ped, int code)
{
	if(!code || !ped->m_rwObject) return;
	for(int g = 1; g < 4; g++)
		if(CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(ped->GetClump(), gaitAnims[g])) a->speed = NpmSpeed(code);
}

// the other side's ped plays a full-body anim of its own (hands up, cower, a fall) that this copy shows: no gait over it, and it is not
// walked along a track (PlaceCopyPed)
bool
GaitBlocked(CPed *ped, int16 animA, int16 animB)
{
	if(!ped->m_rwObject) return false;
	for(int k = 0; k < 2; k++){
		int16 hid = k ? animB : animA;
		CAnimBlendAssociation *h = hid > 0 ? RpAnimBlendClumpGetAssociation(ped->GetClump(), hid) : nil;
		// coming in counts: the gait put back over it faded a fight idle out every packet
		if(h && !(h->flags & ASSOC_PARTIAL) && (h->blendAmount > 0.3f || h->blendDelta > 0.0f)) return true;
	}
	return false;
}

// a mirror ped's or the avatar's walk/run/idle kept playing (id -2: the avatar, in logs)
void
KeepGait(CPed *ped, int ms, int16 animA, int16 animB, bool changed, int id)
{
	const int gi = CoopGait(ms);
	if(!ped->m_rwObject || gi < 0) return;
	// A gait from another group than the walk style the list names is stale: the copy was made with its model's group, or the style
	// changed, and BlendAnimation reuses an association by id, so the old group's walk/run stayed (a jogger's copy ran with its arms down).
	// Swapped for the same anim of the right group at the same blend and time (no frame without a gait: no T-pose), the old one dropped
	CAnimBlendAssociation *stale[4];
	int ns = 0;
	for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a && ns < 4; a = RpAnimBlendGetNextAssociation(a))
		if(CoopAnimIsGait(a->animId) && a->blendAmount > 0.0f && GameGroupHasAnim(GameAssocGroup(a), a->animId)
			&& GameAssocGroup(a) != ped->m_animGroup && GroupHas(ped->m_animGroup, a->animId))
			stale[ns++] = a;
	for(int i = 0; i < ns; i++){
		CAnimBlendAssociation *a = stale[i];
		CAnimBlendAssociation *n = CAnimManager::AddAnimation(ped->GetClump(), ped->m_animGroup, (AnimationId)a->animId);
		if(!n) continue;
		n->SetCurrentTime(a->currentTime);
		n->blendAmount = a->blendAmount;
		n->blendDelta = a->blendDelta;
		n->speed = a->speed;
		n->flags = (n->flags & ~ASSOC_DELETEFADEDOUT) | (a->flags & ASSOC_DELETEFADEDOUT);
		if(pedAnimLog || truthLog)
			printf("[COOP] ped %d: gait anim %d from group %d, wanted group %d: replaced\n", id, a->animId, GameAssocGroup(a), ped->m_animGroup);
		a->blendAmount = 0.0f;
		FadeAndDelete(ped, a, -8.0f);
	}
	CAnimBlendAssociation *want = RpAnimBlendClumpGetAssociation(ped->GetClump(), gaitAnims[gi]);
	bool missing = !want || (want->blendAmount < 0.5f && want->blendDelta <= 0.0f);
	// The fast blend (8) is for a copy showing no gait at all (made just now, or its gait lost under a blocking anim): it arrives a packet
	// late and the engine's second would show it standing while the host's ped ran. A copy going from one gait to another that still shows
	// keeps the engine's own rate, the one the host's ped blends at (SetMoveAnim: 1, 3 fleeing): forced to 8, a flee start had the copy's
	// legs at full run while the host's ped was still speeding up, and it slid against the positions the list gave it
	bool shown = false;
	for(int g = 0; g < 4 && !shown; g++)
		if(CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(ped->GetClump(), gaitAnims[g])) shown = a->blendAmount >= 0.5f;
	if(!shown && want && want->blendDelta > 0.0f && want->blendDelta < 8.0f) want->blendDelta = 8.0f;
	bool blocked = GaitBlocked(ped, animA, animB);
	// a blocking anim the other side's ped is not playing (left over here) keeps SetMoveAnim from starting the gait: gone
	if(missing && !blocked)
		for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
			if((a->flags & ASSOC_BLOCK) && a->animId != animA && a->animId != animB && a->blendDelta >= 0.0f){
				if(pedAnimLog || truthLog)
					printf("[COOP] ped %d: stale blocking anim %d (blend %.2f) faded so its gait %d can play\n",
						id, a->animId, a->blendAmount, ms);
				FadeAndDelete(ped, a, -8.0f);
			}
	if(!changed && !(missing && !blocked)) return;
	// VC streams anim blocks with the ped models: this group's may not be in memory yet (BlendAnimation would use a nil association)
	if(!GroupHas(ped->m_animGroup, gaitAnims[gi])) return;
	// The guest's punch leaves the engine's fight idle on the copy (and a tired idle can linger the same way). While either is on the
	// clump, SetMoveAnim blends the standing idle in at 4-8 instead of the gait, and the put-back below blends the gait in again: every
	// update the two traded, and a fleeing ped's copy ran at half idle, half run, its arms hanging, for as long as it ran. Not one the
	// other side's ped plays itself: faded, and the gait blended here without SetMoveAnim until it is gone. Dropped at once (blend 0):
	// faded, every BlendAnimation of the update (SetMoveAnim's idle, the gait here) set its fade to -8 x its own blend, so it only ever
	// neared 0 and stayed on the clump and the idle/run trade continued.
	bool leftover = false;
	if(gi > 0 && !blocked)
		for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(ped->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
			if((a->animId == COOP_ANIM_FIGHT_IDLE || a->animId == COOP_ANIM_IDLE_TIRED) && a->animId != animA && a->animId != animB){
				if(pedAnimLog || truthLog)
					printf("[COOP] ped %d: leftover idle anim %d (blend %.2f) faded so its gait %d can play\n", id, a->animId, a->blendAmount, ms);
				a->blendAmount = 0.0f;
				FadeAndDelete(ped, a, -8.0f);
				leftover = true;
			}
	ped->m_nStoredMoveState = COOP_MOVE_NONE;	// SetMoveAnim returns at once when it thinks this gait is already on
	if(!leftover) ped->SetMoveAnim();
	want = RpAnimBlendClumpGetAssociation(ped->GetClump(), gaitAnims[gi]);
	if(leftover && !blocked && (!want || want->blendDelta <= 0.0f)) want = SafeBlend(ped, gaitAnims[gi], 8.0f);
	else if(!want && !blocked) want = SafeBlend(ped, gaitAnims[gi], 8.0f);
	// there but fading out: back in, the other gaits out (by hand, the idle stayed at full blend under it)
	else if(want && !blocked && want->blendDelta <= 0.0f && want->blendAmount < 0.5f){
		want->flags &= ~ASSOC_DELETEFADEDOUT;
		want = SafeBlend(ped, gaitAnims[gi], 8.0f);
	}
	if(missing && (pedAnimLog || truthLog))
		printf("[COOP] ped %d: gait %d was gone, put back (%s)\n", id, ms, want ? "ok" : "none");
	if(shown) return;	// a change between shown gaits: at the engine's rate (above)
	for(int g = 0; g < 4; g++)
		if(CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(ped->GetClump(), gaitAnims[g]))
			if(a->blendDelta > 0.0f && a->blendDelta < 8.0f) a->blendDelta = 8.0f;
}
