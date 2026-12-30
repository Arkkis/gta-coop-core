// Everything that only logs: audits of the mirrors, seats, exits and collisions, switched on by COOP_AUDIT or a log variable. Nothing here
// changes the game or the wire.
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

// audit: a copy's exit as it plays here (its place in its car, its state and anims)
void
ExitTrace(MirrorPed *m, uint32 now)
{
	CPed *p = m->ped;
	CVehicle *v = p->m_pMyVehicle;
	if(!v) return;
	CVector l = Invert(v->GetMatrix()) * p->GetPosition();
	char an[200];
	int n = 0;
	an[0] = 0;
	for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(p->GetClump()); a && n < 180; a = RpAnimBlendGetNextAssociation(a))
		n += snprintf(an + n, sizeof(an) - n, " %d@%.2f/%.2f", a->animId, a->currentTime, a->blendAmount);
	printf("[COOP] AUDIT exit of mirror ped %d, %d ms: local %.2f %.2f %.2f, state %d inVeh %d door %d seek %d vehanim %d, anims%s (ped at %.2f %.2f %.2f, car at %.2f %.2f %.2f)\n",
		m->id, (int32)(now - m->stageStart), l.x, l.y, l.z, CoopLogState(p->m_nPedState), (int)p->bInVehicle, p->m_vehDoor,
		(int)(p->m_pSeekTarget != nil), p->m_pVehicleAnim ? p->m_pVehicleAnim->animId : -1, an, p->GetPosition().x, p->GetPosition().y,
		p->GetPosition().z, v->GetPosition().x, v->GetPosition().y, v->GetPosition().z);
}

// COOP_AUDIT: every sound request counted per sample over 5 s, the busiest printed (a one-shot requested every frame sounds like a loop too)
struct SoundCount { uint32 sample; int32 entity; uint32 loops, shots; uint8 volume; CVector pos; };
static SoundCount soundCounts[64];
static int numSoundCounts;
static bool auditSounds;
void
CCoop::SoundRequested(uint32 sample, int32 entity, uint32 loopCount, uint8 volume, const CVector &pos)
{
	if(!auditSounds) return;
	int k = 0;
	while(k < numSoundCounts && (soundCounts[k].sample != sample || soundCounts[k].entity != entity)) k++;
	if(k == numSoundCounts){
		if(k == (int)ARRAY_SIZE(soundCounts)) return;
		soundCounts[numSoundCounts++] = SoundCount();
		soundCounts[k].sample = sample;
		soundCounts[k].entity = entity;
	}
	if(loopCount == 0) soundCounts[k].loops++; else soundCounts[k].shots++;
	if(volume > soundCounts[k].volume) soundCounts[k].volume = volume;
	soundCounts[k].pos = pos;
}

// audit: a pair of entities heard colliding; the pointers are only compared until each is known to be the same entity still (ColStill)
struct ColCount { CEntity *a, *b; uint8 kindA, kindB; int32 refA, refB; int n; };
static ColCount colCounts[32];
static int numColCounts;

// the entity's pool and handle (kind 0: a building or nothing, never freed while the audit holds it)
int32
ColRef(CEntity *x, uint8 *kind)
{
	*kind = 0;
	if(!x) return 0;
	if(x->IsPed()){
		*kind = 1;
		return CPools::GetPedRef((CPed*)x);
	}
	if(x->IsVehicle()){
		*kind = 2;
		return CPools::GetVehicleRef((CVehicle*)x);
	}
	if(x->IsObject()){
		*kind = 3;
		return CPools::GetObjectRef((CObject*)x);
	}
	return 0;
}

static bool
ColStill(CEntity *x, uint8 kind, int32 ref)
{
	switch(kind){
	case 1: return PedAlive((CPed*)x, ref);
	case 2: return VehAlive((CVehicle*)x, ref);
	case 3: return ObjAlive((CObject*)x, ref);
	}
	return true;
}

void
CCoop::CollisionReported(CEntity *a, CEntity *b)
{
	if(!auditSounds) return;
	uint8 kindA, kindB;
	int32 refA = ColRef(a, &kindA), refB = ColRef(b, &kindB);
	int k = 0;
	while(k < numColCounts && (colCounts[k].a != a || colCounts[k].b != b || colCounts[k].refA != refA || colCounts[k].refB != refB)) k++;
	if(k == numColCounts){
		if(k == (int)ARRAY_SIZE(colCounts)) return;
		colCounts[numColCounts++] = ColCount();
		colCounts[k].a = a;
		colCounts[k].b = b;
		colCounts[k].kindA = kindA;
		colCounts[k].kindB = kindB;
		colCounts[k].refA = refA;
		colCounts[k].refB = refB;
	}
	colCounts[k].n++;
}

static void
DescribeEntity(CEntity *x, char *out, int len)
{
	CVehicle *predVeh = SafeVehAt(predVehRef);
	if(!x){
		snprintf(out, len, "nothing");
		return;
	}
	if(x->IsVehicle()){
		MirrorVeh *m = FindMirrorVeh(x);
		snprintf(out, len, "%s %s%s at %.0f %.0f %.0f", CModelInfo::GetModelInfo(x->GetModelIndex())->GetModelName(),
			m ? "(mirror)" : x == predVeh ? "(my car)" : "(other car)", ((CVehicle*)x)->GetStatus() == STATUS_WRECKED ? " wrecked" : "",
			x->GetPosition().x, x->GetPosition().y, x->GetPosition().z);
	}
	else if(x->IsPed()){
		CPed *p = (CPed*)x;
		MirrorPed *m = FindMirrorPed(p);
		snprintf(out, len, "ped %s%s model %s state %d health %.0f coll %d at %.0f %.0f %.0f",
			x == proxy ? "(avatar)" : x == FindPlayerPed() ? "(me)" : m ? "(mirror " : "(other", "",
			CModelInfo::GetModelInfo(x->GetModelIndex())->GetModelName(), p->m_nPedState, p->m_fHealth, (int)p->bUsesCollision,
			x->GetPosition().x, x->GetPosition().y, x->GetPosition().z);
		if(m){
			char id[24];
			snprintf(id, sizeof(id), "%d)", m->id);
			char *q = strstr(out, "(mirror ");
			if(q){
				memmove(q + 8 + strlen(id), q + 8, strlen(q + 8) + 1);
				memcpy(q + 8, id, strlen(id));
			}
		}
	}
	else
		snprintf(out, len, "%s %s at %.0f %.0f %.0f", x->IsObject() ? "object" : "building",
			CModelInfo::GetModelInfo(x->GetModelIndex())->GetModelName(), x->GetPosition().x, x->GetPosition().y, x->GetPosition().z);
}

// COOP_AUDIT, guest: the looping sounds playing right now and the busiest requests (a sound that never stops)
void
LoopSoundAudit(void)
{
	CVehicle *predVeh = SafeVehAt(predVehRef);
	static uint32 lastSaid;
	if(!coopAudit || CoopWithin(NowMs(), lastSaid, 5000)) return;
	lastSaid = NowMs();
	auditSounds = true;
	for(int i = 0; i < numSoundCounts; i++){
		SoundCount &c = soundCounts[i];
		if(c.loops + c.shots < 60 || c.volume < 20) continue;	// under 12 a second, or quiet: not it
		float dMe = (c.pos - FindPlayerCoors()).Magnitude(), dAv = proxy ? (c.pos - proxy->GetPosition()).Magnitude() : -1.0f;
		char who[160] = "";
		if(c.entity >= 0 && c.entity < NUM_AUDIOENTITIES && AudioManager.m_asAudioEntities[c.entity].m_nType == AUDIOTYPE_PHYSICAL
			&& AudioManager.m_asAudioEntities[c.entity].m_pEntity)
			DescribeEntity((CEntity*)AudioManager.m_asAudioEntities[c.entity].m_pEntity, who, sizeof(who));
		printf("[COOP] busy sound: sample %u entity %d (%s): %u loop and %u one-shot requests in 5 s, volume up to %d, %.0f m from me, %.0f m from the avatar\n",
			c.sample, c.entity, who, c.loops, c.shots, c.volume, dMe, dAv);
	}
	numSoundCounts = 0;
	for(int i = 0; i < numColCounts; i++){	// the pairs the audio heard collide 20 times or more in 5 s
		if(colCounts[i].n < 20) continue;
		char a[160], b[160];
		ColCount &c = colCounts[i];
		if(ColStill(c.a, c.kindA, c.refA)) DescribeEntity(c.a, a, sizeof(a)); else snprintf(a, sizeof(a), "an entity gone since");
		if(ColStill(c.b, c.kindB, c.refB)) DescribeEntity(c.b, b, sizeof(b)); else snprintf(b, sizeof(b), "an entity gone since");
		printf("[COOP] busy collision: %d in 5 s between %s and %s\n", colCounts[i].n, a, b);
	}
	numColCounts = 0;
	for(int i = 0; i < NUM_CHANNELS_GENERIC; i++){
		tSound &s = AudioManager.m_asActiveSamples[i];
		if(s.m_nSampleIndex == NO_SAMPLE || s.m_nLoopCount != 0 || s.m_nEntityIndex < 0 || s.m_nEntityIndex >= NUM_AUDIOENTITIES) continue;
		tAudioEntity &e = AudioManager.m_asAudioEntities[s.m_nEntityIndex];
		float dMe = (s.m_vecPos - FindPlayerCoors()).Magnitude(), dAv = proxy ? (s.m_vecPos - proxy->GetPosition()).Magnitude() : -1.0f;
		if(!(dMe >= 0.0f) || !s.m_nVolume) continue;	// no position, or an unused slot: a silent game's sample table (the ASI's with no sound) is not played
		const char *ent = e.m_nType == AUDIOTYPE_PHYSICAL && e.m_pEntity == proxy ? " (the avatar)" : e.m_nType == AUDIOTYPE_PHYSICAL
			&& e.m_pEntity == FindPlayerPed() ? " (me)" : e.m_nType == AUDIOTYPE_PHYSICAL && e.m_pEntity
			&& ((CEntity*)e.m_pEntity)->IsVehicle() ? " (a vehicle)" : "";
		printf("[COOP] loop sfx: sample %u, audio entity %d type %d%s, volume %d, %.0f m from me, %.0f m from the avatar\n",
			s.m_nSampleIndex, s.m_nEntityIndex, (int)e.m_nType, ent, s.m_nVolume, dMe, dAv);
	}
	// a scrape loop is a collision reported every frame: which pair (m_asCollisions2 keeps the repeated ones)
	cAudioCollisionManager &cm = AudioManager.m_sCollisionManager;
	for(int i = 0; i < NUMAUDIOCOLLISIONS; i++){
		cAudioCollision &c = cm.m_asCollisions2[i];
		if(!c.m_pEntity1 && !c.m_pEntity2) continue;
		char who[2][80];
		CEntity *ee[2] = { c.m_pEntity1, c.m_pEntity2 };
		for(int k = 0; k < 2; k++){
			CEntity *x = ee[k];
			if(!x) snprintf(who[k], sizeof(who[k]), "nothing");
			else if(x->IsVehicle())
				snprintf(who[k], sizeof(who[k]), "%s %s%s%s", CModelInfo::GetModelInfo(x->GetModelIndex())->GetModelName(),
					FindMirrorVeh(x) ? "(mirror)" : x == predVeh ? "(my car)" : "(other car)",
					((CVehicle*)x)->GetStatus() == STATUS_WRECKED ? " wrecked" : "",
					FindMirrorVeh(x) && KinematicMirror(FindMirrorVeh(x)) ? " kinematic" : "");
			else if(x->IsPed())
				snprintf(who[k], sizeof(who[k]), "ped %s",
					x == proxy ? "(avatar)" : x == FindPlayerPed() ? "(me)" : FindMirrorPed(x) ? "(mirror)" : "(other)");
			else
				snprintf(who[k], sizeof(who[k]), "%s %s", x->IsObject() ? "object" : "building",
					CModelInfo::GetModelInfo(x->GetModelIndex())->GetModelName());
		}
		printf("[COOP] scrape loop: %s on %s, slide %.3f, at %.0f %.0f %.0f (%.0f m from me)\n",
			who[0], who[1], c.m_fIntensity2, c.m_vecPosition.x, c.m_vecPosition.y, c.m_vecPosition.z,
			(c.m_vecPosition - FindPlayerCoors()).Magnitude());
	}
}

// both sides, once a second while linked: a ped that hangs in the air without moving, has no animation at all, or is "in a car" with no car, for
// 3 s, is named in the log with everything that says whose it is and why nothing moves it (peds hovering without animation). Logging only: nothing is put
// right here
void
StuckPedWatch(void)
{
	static uint32 nextAt;
	uint32 now = NowMs();
	if(!CCoop::IsLinked() || (nextAt && (int32)(now - nextAt) < 0)) return;
	nextAt = now + 1000;
	enum { SLOTS = 512 };
	// log only, each entry keyed by the ped's handle (a new ped in the slot starts over)
	static CVector lastPos[SLOTS];
	static uint32 since[SLOTS], saidAt[SLOTS];
	static int32 ofRef[SLOTS];
	CPed *me = FindPlayerPed();
	int said = 0, n = Min(CPools::GetPedPool()->GetSize(), (int)SLOTS);
	for(int i = 0; i < n; i++){
		CPed *p = CPools::GetPedPool()->GetSlot(i);
		// the dead too: a body is what hung there (see ApplyOwned)
		if(!p || p == me || p == proxy || p == host.sensor || !p->m_rwObject){
			since[i] = 0;
			continue;
		}
		int32 ref = CPools::GetPedRef(p);
		CVector pos = p->GetPosition();
		bool still = ofRef[i] == ref && (pos - lastPos[i]).MagnitudeSqr() < 0.05f*0.05f;
		lastPos[i] = pos;
		if(ofRef[i] != ref){
			ofRef[i] = ref;
			since[i] = 0;
			saidAt[i] = 0;
		}
		int nAnims = 0;
		for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(p->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
			nAnims++;
		bool found = false;
		float gz = CWorld::FindGroundZFor3DCoord(pos.x, pos.y, pos.z, &found);
		float above = found ? pos.z - 1.0f - gz : 0.0f;	// its feet over the ground under it
		bool noCar = p->bInVehicle && !p->m_pMyVehicle;
		bool hangs = !p->bInVehicle && still && found && above > 1.0f;
		const char *what = noCar ? "is in a car that does not exist" : hangs ? "hangs in the air without moving" : !nAnims
			&& !p->DyingOrDead() ? "has no animation at all" : nAnims >= 20 ? "carries a pile of animations" : nil;
		if(!what){
			since[i] = 0;
			continue;
		}
		if(!since[i]){
			since[i] = now;
			continue;
		}
		if((int32)(now - since[i]) < 3000 || (saidAt[i] && (int32)(now - saidAt[i]) < 30000) || said >= 4) continue;
		saidAt[i] = now;
		said++;
		char role[160];
		CoopHost::OwnedEnt *o = FindOwnedPed(p);
		MirrorPed *m = nil;
		if(!isHost) for(int k = 0; k < COOP_MIRROR_PEDS; k++) if(guest.mirrorPeds[k].ped == p){
			m = &guest.mirrorPeds[k];
			break;
		}
		if(o)
			snprintf(role, sizeof(role), "the guest owns it (record %d, state %s, last state %d ms ago, %d samples)", o->id,
				o->haveState ? "yes" : "none yet", o->lastState ? (int)(int32)(now - o->lastState) : -1, o->ringN);
		else if(m)
			snprintf(role, sizeof(role), "a mirror of host ped %d (%s, last listed %d ms ago)", m->id,
				m->owned ? "owned here" : "the host's", m->seen ? (int)(int32)(now - m->seen) : -1);
		else snprintf(role, sizeof(role), "this game's own");
		printf("[COOP] STUCK PED %d (model %d, type %d, made by %d) %s for %d s: %s; state %d, objective %d, move state %d, in vehicle %d (car %d), collision %d, standing %d, in the air %d, "
			"in the moving list %d, static %d, visible %d, treated as a mirror %d, %d animations, at %.1f %.1f %.1f, feet %.1f m over the ground, speed %.3f, %.0f m from me\n",
			ref, p->GetModelIndex(), (int)p->m_nPedType, (int)p->CharCreatedBy, what, (int)((int32)(now - since[i])/1000), role,
			(int)p->m_nPedState, (int)p->m_objective, (int)p->m_nMoveState, (int)p->bInVehicle,
			p->m_pMyVehicle ? CPools::GetVehicleRef(p->m_pMyVehicle) : -1, (int)p->bUsesCollision, (int)p->bIsStanding, (int)p->bIsInTheAir,
			p->m_movingListNode ? 1 : 0, (int)p->GetIsStatic(), (int)p->bIsVisible, CCoop::IsMirrorPed(p) ? 1 : 0, nAnims, pos.x, pos.y,
			pos.z, above, p->m_vecMoveSpeed.Magnitude(), me ? (pos - me->GetPosition()).Magnitude() : -1.0f);
	}
}

// always on, both sides: a cop still sitting in a stopped car within 30 m of a wanted player for 3 s (its partner out, it never got out): who simulates it
// here, its state and objective, its pursuit, its car's mission and status, every 3 s while it lasts
void
SeatedCopTrace(uint32 now)
{
	CPlayerPed *me = FindPlayerPed();
	CPed *wantedAt[2] = {
		me && me->m_pWanted && me->m_pWanted->GetWantedLevel() ? me : nil,
		isHost && host.sensor && host.sensor->m_pWanted && host.sensor->m_pWanted->GetWantedLevel() ? (CPed*)host.sensor
			: (!isHost && proxy && haveRemote && remote.hostWanted ? proxy : nil)
	};
	auto &st = coopLink.stuckCop;
	for(int k = 0; k < (int)ARRAY_SIZE(st); k++){
		CPed *p = st[k].ped ? CPools::GetPed(st[k].ped) : nil;
		if(!p || !p->bInVehicle || p->m_nPedType != PEDTYPE_COP) st[k].ped = 0;
	}
	if(!wantedAt[0] && !wantedAt[1]) return;
	ForEachPed([&](CPed *p){
		if(p->m_nPedType != PEDTYPE_COP || !p->bInVehicle || !p->m_pMyVehicle || p->DyingOrDead()) return;
		CVehicle *v = p->m_pMyVehicle;
		float d = 1e9f;
		for(int w = 0; w < 2; w++) if(wantedAt[w]) d = Min(d, (wantedAt[w]->GetPosition() - v->GetPosition()).Magnitude());
		int32 ref = CPools::GetPedRef(p);
		int k = 0;
		while(k < (int)ARRAY_SIZE(st) && st[k].ped != ref) k++;
		bool stopped = d < 30.0f && v->m_vecMoveSpeed.MagnitudeSqr() < 0.01f*0.01f;
		if(!stopped){
			if(k < (int)ARRAY_SIZE(st)) st[k].ped = 0;
			return;
		}
		if(k == (int)ARRAY_SIZE(st)){
			k = 0;
			while(k < (int)ARRAY_SIZE(st) && st[k].ped) k++;
			if(k == (int)ARRAY_SIZE(st)) return;
			st[k].ped = ref;
			st[k].since = now;
			st[k].saidAt = 0;
		}
		if((int32)(now - st[k].since) < 3000 || (st[k].saidAt && (int32)(now - st[k].saidAt) < 3000)) return;
		st[k].saidAt = now;
		MirrorPed *mp = isHost ? nil : FindMirrorPed(p);
		const char *who = isHost ? (FindOwnedPed(p) ? "the guest's (owned)" : "the host's")
			: (mp ? (mp->owned ? "mine (owned)" : "a mirror") : "this game's own");
		int others = 0;
		CPed *crew[COOP_ENTRY_SEATS] = { v->pDriver, v->pPassengers[0], v->pPassengers[1], v->pPassengers[2] };
		for(int c = 0; c < COOP_ENTRY_SEATS; c++) if(crew[c] && crew[c] != p) others++;
		// always on
		printf("[COOP] cop %d sits in stopped car %d %.0f m from a wanted player for %d ms: %s, state %d objective %d, pursuit %d, %s, car mission %d status %d, %d others aboard%s\n",
			mp ? mp->id : ref, CPools::GetVehicleRef(v), d, (int32)(now - st[k].since), who, p->m_nPedState, p->m_objective,
			(int)((CCopPed*)p)->m_bIsInPursuit, v->pDriver == p ? "driver" : "passenger", v->AutoPilot.m_nCarMission, v->GetStatus(),
			others, mp && !mp->owned ? (mp->exiting ? ", exiting here" : ", the host lists it seated") : "");
	});
}

// 3 s after a cutscene ends: any ped wearing a player model that is not this player, its avatar or the stand-in is named (a copy left
// standing where a car was when the cutscene started), with the avatar's own standing. Both sides, always on.
void
AfterCutsceneCheck(void)
{
	CPed *me = FindPlayerPed();
	CPedPool *pool = CPools::GetPedPool();
	ForEachPed([&](CPed *p){
		if(p == me || p == proxy || p == CCoop::GuestStandIn() || !IsAvatarModel(p->GetModelIndex())) return;
		printf("[COOP] after the cutscene: stray player-model ped %d (%s) at %.1f %.1f %.1f: state %d, in vehicle %d, mirror %d, moving list %d, in world %d, visible %d, created by %d\n",
			pool->GetJustIndex_NoFreeAssert(p), CModelInfo::GetModelInfo(p->GetModelIndex())->GetModelName(), p->GetPosition().x,
			p->GetPosition().y, p->GetPosition().z, p->m_nPedState, (int)p->bInVehicle, FindMirrorPed(p) != nil, p->m_movingListNode != nil,
			p->m_entryInfoList.first != nil, (int)p->bIsVisible, (int)p->CharCreatedBy);
	});
	if(proxy){
		CVector pos = WireVec(remote.pedPos);
		printf("[COOP] after the cutscene: avatar at %.1f %.1f %.1f, %.1f m from its player's ped, in vehicle %d (its player's seat %d), state %d, moving list %d, in world %d, visible %d, clump %d\n",
			proxy->GetPosition().x, proxy->GetPosition().y, proxy->GetPosition().z, (proxy->GetPosition() - pos).Magnitude(),
			(int)proxy->bInVehicle, isHost ? remote.guestVeh : remote.seatVeh, proxy->m_nPedState, proxy->m_movingListNode != nil,
			proxy->m_entryInfoList.first != nil, (int)proxy->bIsVisible, proxy->m_rwObject != nil);
	}
}

// "d:M p1:M p2:M p3:M": who sits where (model index, A the avatar, P the local player, - empty)
void
SeatTable(CVehicle *v, char *out)
{
	int o = 0;
	for(int k = 0; k < COOP_ENTRY_SEATS; k++){
		CPed *p = k == 0 ? v->pDriver : v->pPassengers[k-1];
		o += snprintf(out + o, 64 - o, "%s%s:", k ? " " : "", k == 0 ? "d" : k == 1 ? "p1" : k == 2 ? "p2" : "p3");
		if(!p) o += snprintf(out + o, 64 - o, "-");
		else if(p == proxy) o += snprintf(out + o, 64 - o, "A");
		else if(p == FindPlayerPed()) o += snprintf(out + o, 64 - o, "P");
		else o += snprintf(out + o, 64 - o, "%d", p->GetModelIndex());
	}
}


// audit: where each ped stood when its exit began (0 player, 1 avatar), and when it was last seen getting out
static CVector exitAuditFrom[2];
static uint32 exitAuditLast[2];
void
// a ped getting out: how far it has moved from where its exit began, to compare the player with its avatar
ExitAudit(CPed *p, const char *who)
{
	if(!coopAudit || !p) return;
	int k = p == proxy;
	if(!exitAuditLast[k] || (int32)(NowMs() - exitAuditLast[k]) > 500) exitAuditFrom[k] = p->GetPosition();	// a new exit
	exitAuditLast[k] = NowMs();
	printf("[COOP] exit pose %s: at %.2f %.2f %.2f heading %.2f moved %.2f wall %u\n",
		who, p->GetPosition().x, p->GetPosition().y, p->GetPosition().z, p->GetForward().Heading(),
		(p->GetPosition() - exitAuditFrom[k]).Magnitude2D(), NowMs());
}

// Host, logging only: a remembered deck ped that left its deck: one that dropped through it is named with what held it.
void
WatchDeckFalls(uint32 now)
{
	for(int k = 0; k < ARRAY_SIZE(host.link.deck); k++){	// who left it: walked off, got in, or fell through
		auto &d = host.link.deck[k];
		if(!d.ped) continue;
		CPed *p = CPools::GetPed(d.ped);
		CVehicle *v = CPools::GetVehicle(d.veh);
		// gone, seated, dead or stepped off the side
		if(!p || !v || p->bInVehicle || p->DyingOrDead() || !OverFootprint(v, p)){
			d.ped = 0;
			continue;
		}
		float below = v->GetPosition().z - p->GetPosition().z;	// a ped standing on a deck is above the vehicle's centre
		if(below > 1.0f){
			CPed *hp = CCoop::RealHostPed();
			const char *driver = !v->pDriver ? "nobody" : v->pDriver == proxy ? "the guest" : v->pDriver == hp ? "the host" : "a ped";
			// always on
			printf("[COOP] mission ped %d (model %d) fell through vehicle %d (model %d): %.1f m under its centre, %d ms after it last stood on it; vehicle status %d, driven by %s, "
				"the guest's car %d, guest-owned %d, collision %d, ped collision %d, contact skipped %d (SkipPedHit), in water %d, anchored %d, speed %.1f m/s\n",
				d.ped, p->GetModelIndex(), HandleOfVehicle(v), v->GetModelIndex(), below, (int)(now - d.at), v->GetStatus(), driver,
				(int)CCoop::IsGuestCar(v), FindOwnedVeh(v) != nil, (int)v->bUsesCollision, (int)p->bUsesCollision,
				(int)CCoop::SkipPedHit(v, p), (int)v->bIsInWater, (int)(v->IsBoat() && ((CBoat*)v)->m_bIsAnchored),
				v->GetMoveSpeed().Magnitude()*COOP_STEPS_PER_S);
			d.ped = 0;
		}else if((int32)(now - d.at) > 5000) d.ped = 0;	// on it but standing on nothing for 5 s: no longer watched
	}
}

// both sides, logged always: a police car near the car the guest drives that moved more than a metre beyond its own speed this frame (a warp),
// and who had it: the host's physics (status), a placing from the guest (pushed), or on the guest the mirror's local crash / list placing / glide
void
ChaseJumpAudit(void)
{
	// log only: an entry of an earlier link is never compared (seen within 200 ms), so nothing here needs the link's reset
	static int32 ids[16];
	static CVector last[16];
	static uint32 seen[16];
	static int next;
	static uint32 saidAt;
	static int said;
	CVehicle *mine = isHost ? GuestCar() : SafeVehAt(predVehRef);
	if(!mine) return;
	if(CoopEvery(saidAt, 1000)){
		said = 0;
	}
	ForEachVehicle([&](CVehicle *v){
		if(v == mine || !v->bIsLawEnforcer) return;
		float dist = (v->GetPosition() - mine->GetPosition()).Magnitude();
		if(dist > 25.0f) return;
		int32 id = HandleOfVehicle(v), k = 0;
		while(k < (int)ARRAY_SIZE(ids) && ids[k] != id) k++;
		if(k == (int)ARRAY_SIZE(ids)){
			k = next;
			next = (next + 1) % (int)ARRAY_SIZE(ids);
			ids[k] = id;
			seen[k] = 0;
		}
		float jump = (v->GetPosition() - last[k]).Magnitude(), expected = v->m_vecMoveSpeed.Magnitude()*CTimer::GetTimeStep();
		if(seen[k] && (int32)(NowMs() - seen[k]) < 200 && jump > expected + 1.0f && said < 5){
			said++;
			const char *by = "this side's physics";
			if(isHost){
				for(int q = 0; q < COOP_MAX_PUSHED; q++) if(remote.pushed[q].id1 == id + 1) by = "the guest's pushed state";
			}
			else{
				MirrorVeh *m = FindMirrorVeh(v);
				if(m)
					by = m->localUntil ? "my own crash (local physics)"
						: (jump > 5.0f ? "the host's list (snap)" : "the host's list (glide)");
			}
			printf("[COOP] police car %d jumped %.1f m this frame (its speed gives %.1f), %.1f m from %s car, status %d mission %d: %s\n",
				id, jump, expected, dist, isHost ? "the guest's" : "my", v->GetStatus(), v->AutoPilot.m_nCarMission, by);
		}
		last[k] = v->GetPosition();
		seen[k] = NowMs();
	});
}
