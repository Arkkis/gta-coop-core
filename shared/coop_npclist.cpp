// The NPC list: the host's peds and vehicles near either player described and sent (SendNpcs), and the guest's copies of them made, placed
// and seated from it (HandleNpcPacket).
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
#include <algorithm>
// distances (metres)
#define COOP_TRACK_OFF_M 3.0f	// a running copy further than this from its track is put on it at once
#define COOP_PED_SNAP_M 15.0f	// a copy further than this from the list's place is put there, nearer it is pulled
#define COOP_MODEL_FIRST_M 120.0f	// a listed car nearer than this to me: its model is loaded before others
#define COOP_CUTSCENE_NEAR_M 160.0f	// the host lists what is within this of a cutscene's centre

// test switches, read once (release reads none: TestEnv)
static const bool pedGunLog = LogEnv("COOP_PEDGUNLOG") != nil;	// mirror peds' guns
static const bool noModel = TestEnv("COOP_NOMODEL") != nil;	// every model but the stand-ins counts as missing here

// guest: a character slot the list may not change now. The engine throws the slot's old model out at once, and an actor of the scene still
// running here (the host's is over already) went with it; a list sent before the script's own load would put the old character back
static bool
SlotHeld(int slot)
{
	if(guest.slotSetAt[slot] && CoopWithin(NowMs(), guest.slotSetAt[slot], 3000)) return true;
	if(!CCutsceneMgr::HasLoaded()) return false;
	for(int i = 0; i < CCutsceneMgr::GetNumCutsceneObjs(); i++){
		CCutsceneObject *o = CCutsceneMgr::GetCutsceneObject(i);
		if(o && o->GetModelIndex() == COOP_MODEL_SPECIAL01 + slot) return true;
	}
	return false;
}

static void
NpcSpecialChar(NpcHeader &h, int e)
{
	h.special[e].name[10] = 0;
	int i = h.special[e].slot;
	if(i >= COOP_SPECIAL_SLOTS) return;	// 0xFF: nothing in this entry
	const char *name = h.special[e].name;
	CBaseModelInfo *smi = CModelInfo::GetModelInfo(COOP_MODEL_SPECIAL01 + i);
	uint32 pos, size;
	if(!name[0] || !strcmp(smi->GetModelName(), name)) return;
	if(SlotHeld(i)){	// the list names every slot again and again: taken once the scene is over
		static uint32 said;
		if(CoopEvery(said, 1000))
			printf("[COOP] special character slot %d: %s from the host's list waits, %s is in use here\n", i + 1, name, smi->GetModelName());
		return;
	}
	if(!CStreaming::ms_pExtraObjectsDir->FindItem(name, pos, size)) return;	// slot still holds its placeholder
	for(int k = 0; k < COOP_MIRROR_PEDS; k++)	// peds wearing the old character go away first
		if(guest.mirrorPeds[k].ped && guest.mirrorPeds[k].ped->GetModelIndex() == COOP_MODEL_SPECIAL01 + i){
			ReleaseMirrorPed(&guest.mirrorPeds[k]);
		}
	CStreaming::RequestSpecialChar(i, name, 0);
	printf("[COOP] special character slot %d: %s requested from the host\n", i + 1, name);
}

// A model the host's game has and this one does not (a car or ped mod the guest lacks): a stock one of the same kind stands in (a
// vehicle of its kind, cls being CoopVehClass from the host's list). -1 (an empty seat) stays.
int
LocalModel(int model, int type, int cls)
{
	if(model < 0) return model;
	int stock = type == MITYPE_PED ? COOP_MODEL_MALE01 : CoopStockVehicle(cls);
	CBaseModelInfo *mi = model < MODELINFOSIZE ? CModelInfo::GetModelInfo(model) : nil;
	bool plane = type == MITYPE_VEHICLE && CoopPlaneModel(model);	// a mirror is made as a car, boat, heli or bike, never as a plane
	if(mi && mi->GetModelType() == type && !(noModel && model != stock) && !plane) return model;
	static int said[8];
	int k = 0;
	while(k < (int)ARRAY_SIZE(said) && said[k] && said[k] != model + 1) k++;
	// always on, once a model, eight at most
	if(k < (int)ARRAY_SIZE(said) && !said[k]){
		said[k] = model + 1;
		printf("[COOP] model %d %s: %s stands in\n",
			model, plane ? "is a plane, a mirror cannot be one" : "is not in this game", CModelInfo::GetModelInfo(stock)->GetModelName());
	}
	return stock;
}

// what the host's list says of who simulates a mirror (MirrorPed or MirrorVeh): its owner field. Owner 1 from the spell before this request (a
// list sent before the give-back) is not this grant
template<class T> static void
NoteListOwner(T *m, uint8 owner, uint8 ownerSeq)
{
	bool oldGrant = owner == 1 && m->owned && ownerSeq == m->staleSeq;
	m->listOwner = oldGrant ? 0 : owner;
	if(owner == 1) m->seenSeq = ownerSeq;
	if(owner == 1 && m->owned && !oldGrant) m->wasGranted = true;
}

// guest: a copy still seated here (or still in its exit sequence) whose host ped is on foot: it starts or finishes its exit, waits for
// the engine to put it out, or is unseated; true: the entry is done (nothing more applies this list)
static bool
ReconcileSeatedCopy(MirrorPed *m, const NpcPed &np, CPed *ped, uint32 now)
{
	if(ped->bInVehicle && ped->m_pMyVehicle){	// still seated here, but the host's ped is on foot (or on its way out)
		if(np.state == COOP_PED_EXIT_CAR || np.state == COOP_PED_DRAG_FROM_CAR){
			StartExit(m, ped->m_pMyVehicle, np.state);
			return true;
		}
		MirrorVeh *tv = np.targetVeh >= 0 ? FindMirrorVehById(np.targetVeh) : nil;
		if(tv && tv->veh == ped->m_pMyVehicle
			&& (np.state == COOP_PED_SEEK_CAR || np.state == COOP_PED_ENTER_CAR || np.state == COOP_PED_CARJACK))
			return true;	// got in here before the host's ped did: pulling it out made it walk in a second time
		// this game's engine puts it out (the guest jacked it)
		if(!m->exiting && (ped->m_nPedState == COOP_PED_EXIT_CAR || ped->m_nPedState == COOP_PED_DRAG_FROM_CAR)){
			m->exiting = true;
			m->stageStart = now;
			printf("[COOP] mirror ped %d is being put out of car %d by this game's engine (state %d): its sequence finishes\n",
				m->id, HandleOfVehicle(ped->m_pMyVehicle), ped->m_nPedState);
		}
		if(coopAudit) ExitTrace(m, now);
		// its exit sequence runs here: the host's ped, a one-way trip ahead, already stands outside; the engine's callback puts this one
		// out (unseated here, every exit would be cut short by that much: the ped would stand up beside the car)
		if(IsPutOutByEngine(m, ped, now)) return true;
		printf("[COOP] mirror ped %d seated in car %d here, on foot on the host (state %d; here state %d, exiting %d for %d ms): unseated\n",
			m->id, HandleOfVehicle(ped->m_pMyVehicle), np.state, ped->m_nPedState, (int)m->exiting,
			m->exiting && m->stageStart ? (int32)(now - m->stageStart) : 0);
		SeatRemove(ped->m_pMyVehicle, ped);
		ped->bUsesCollision = true;
		m->exiting = false;
	}
	if(m->exiting){	// the engine is playing the exit sequence
		if(coopAudit) ExitTrace(m, now);
		if(IsPutOutByEngine(m, ped, now)) return true;	// (exiting is set here)
		m->exiting = false;
	}
	return false;
}

// guest: car entry as a puppet of the host's ped: the car, door and stage it works from the list; returns whether it works the door (or
// already overlaps the car it goes for): no collision then
static bool
PuppetCarEntry(MirrorPed *m, const NpcPed &np, CPed *ped, const CVector &pos, uint32 now)
{
	bool going = np.targetVeh >= 0 && (np.state == COOP_PED_SEEK_CAR || np.state == COOP_PED_ENTER_CAR || np.state == COOP_PED_CARJACK);
	bool atDoor = false;
	if(going){
		if(!m->entering){
			m->entering = true;
			m->stageStart = now;
			printf("[COOP] mirror ped %d walks to car %d (%s seat, door %d)\n",
				np.id, np.targetVeh, (np.entryBits & ENTRY_DRIVER) ? "driver" : "passenger", ((np.entryBits >> ENTRY_DOOR_SHIFT) & ENTRY_DOOR_MASK) - 1);
		}
		m->enterVeh = np.targetVeh;
		m->enterDriver = (np.entryBits & ENTRY_DRIVER) != 0;
		m->enterDoor = ((np.entryBits >> ENTRY_DOOR_SHIFT) & ENTRY_DOOR_MASK) - 1;
		// its door follows the host's for that long after the last word (the close after sitting down, the walk away after giving up)
		m->doorUntil = now + 2000;
		// working the door: no collision, as the avatar (the car's would push it off its spot each frame)
		atDoor = np.state != COOP_PED_SEEK_CAR;
		// still walking, but placed from the host it may already overlap the car here (the last steps end against the hull): colliding
		// there it would shove the car about
		if(!atDoor){
			CEntity *e = CWorld::TestSphereAgainstWorld(pos + CVector(0.0f, 0.0f, 0.3f), 0.6f, ped, false, true, false, false, false,
				false);
			MirrorVeh *tv = FindMirrorVehById(np.targetVeh);
			// the car it goes for only: any car would make a fleeing criminal (always after a car) a ghost the guest's car drives
			// through; and not one moving at run-over speed, which hits whoever comes to drag its driver out
			if(e && e->IsVehicle() && tv && e == tv->veh && tv->veh->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S < COOP_RUNOVER_MIN_MS)
				atDoor = true;
		}
	// the host's ped stopped going for the car: gave up (sat down: the seat list seats this copy, the ped list no longer carries it)
	}else if(m->entering){
		m->entering = false;
		printf("[COOP] mirror ped %d gave up on car %d (host state %d)\n", np.id, m->enterVeh, CoopLogState(np.state));
	}
	return atDoor;
}

// guest: a copy placed where the host's ped is by now (a long way: at once, else part of the way), its heading, dead or alive, and its
// gait and walk style
static void
PlaceCopyPed(MirrorPed *m, const NpcPed &np, CPed *ped, CVector pos, bool atDoor)
{
	CWorld::Remove(ped);
	CVector cur = ped->GetPosition();
	uint8 ms = (np.flags & NPF_DEAD) ? (uint8)COOP_MOVE_NONE : CoopMoveOK(np.moveState & NPM_STATE_MASK) ? np.moveState & NPM_STATE_MASK
		: np.speed > 6.0f ? (uint8)COOP_MOVE_SPRINT : np.speed > 3.0f ? (uint8)COOP_MOVE_RUN : np.speed > 0.4f ? (uint8)COOP_MOVE_WALK
		: (uint8)COOP_MOVE_STILL;
	// Walking or running on foot: on a track the host's list gives (TrackRunningCopies moves it every frame after the world step). Pulled
	// 60% toward each list as it landed, between lists moved by its own gait anim, a running copy stepped short and long in turn (1.9,
	// 13.5, 5.3, 13.8 m/s against the host's steady 5-10: gait_probe60) and slid. Not at a car door (PuppetCarEntry places it), not in a
	// full-body anim of the host's (a fall, cowering: those move it themselves)
	bool track = !atDoor && !(np.flags & (NPF_DEAD | NPF_SEATED)) && !ped->bInVehicle && !ped->DyingOrDead()
		&& (ms == COOP_MOVE_WALK || ms == COOP_MOVE_RUN || ms == COOP_MOVE_SPRINT) && !GaitBlocked(ped, np.animA, np.animB);
	if(track){
		uint32 now = NowMs();
		uint32 at = now - (uint32)Max(0, (int)guest.npcAgeMs);
		// Its velocity from the list's own positions, the host's ped's real ground speed: np.speed (|m_vecMoveSpeed|*30) read a running
		// ped at 1 m/s against the 5 it covers (its anim's root motion is not in m_vecMoveSpeed when the list is filled). Averaged with
		// the last (the list's age is known to a few ms, at 16-33 ms apart); the first list, or one far in time or space: along its heading
		CVector vel = CVector(-Sin(np.heading), Cos(np.heading), 0.0f)*(np.speed/30.0f/COOP_STEP_MS);
		int32 dt = (int32)(at - m->trackAt);
		if(m->tracking && dt >= 8 && dt <= 300){
			CVector meas = (pos - m->trackPos)/(float)dt;
			meas.z = 0.0f;
			if(meas.Magnitude() < 0.015f) vel = m->trackVel*0.5f + meas*0.5f;	// 15 m/s: faster is a teleport, not a run
		}
		CVector was = m->trackPos + m->trackVel*(float)Clamp((int32)(now - m->trackAt), (int32)0, (int32)250);	// the old track, now
		m->trackPos = pos;
		m->trackVel = vel;
		m->trackAt = at;
		CVector target = pos + m->trackVel*(float)Min((int32)(now - m->trackAt), (int32)250);
		CVector d = cur - target;
		d.z = 0.0f;
		// new on the track, or far off it: there at once
		if(!m->tracking || d.Magnitude() > COOP_TRACK_OFF_M){
			ped->SetPosition(target);
			m->trackOfs = CVector(0.0f, 0.0f, 0.0f);
		}else{
			// on from where the old track has it this frame, not from where it stood last frame (a frame behind the new target: at 60 fps
			// a list comes every frame, and each one's frame added to the offset kept the copy 130 ms behind). The offset fades out
			m->trackOfs = was + m->trackOfs*expf(-(int32)(now - m->trackLast)/120.0f) - target;
			m->trackOfs.z = 0.0f;
		}
		m->trackLast = now;
		m->tracking = true;
		ped->m_vecMoveSpeed = m->trackVel*COOP_STEP_MS;
	}else{
		m->tracking = false;
		// walking/running: where it is on the host by now, less the step this frame's walk animation adds after this
		if(np.speed > 0.6f && !(np.flags & NPF_DEAD))
			pos += CVector(-Sin(np.heading), Cos(np.heading), 0.0f)*(np.speed/30.0f)*(Max(0.0f, guest.npcAgeMs/COOP_STEP_MS - CTimer::GetTimeStep()));
		ped->SetPosition((pos - cur).Magnitude() > COOP_PED_SNAP_M ? pos : cur + (pos - cur)*0.6f);
		ped->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
	}
	ped->m_fRotationCur = ped->m_fRotationDest = np.heading;
	// a corpse here the host lists alive: it stands up now: the line names how (given back by
	// ownership, a handle reused, the host's own ped)
	if(!(np.flags & NPF_DEAD) && ped->m_nPedState == COOP_PED_DEAD)
		// always on
		printf("[COOP] mirror ped %d (model %d) was dead here, the host lists it alive: stands up (host state %d, health %d, anim %d, owner %d, was owned %d, %.1f m from its corpse)\n",
			m->id, ped->GetModelIndex(), CoopLogState(np.state), np.health, np.animA, np.owner, (int)m->wasGranted, (pos - cur).Magnitude());
	// a dead one in an in-control state would get the engine's walk/idle anims blended over the host's death anim (it stands up)
	ped->m_nPedState = (np.flags & NPF_DEAD) ? COOP_PED_DEAD : COOP_PED_NONE;
	// gait: the host ped's own move state; the engine blends a walk in over a second (SetMoveAnim, delta 1), which would show the mirror
	// standing while the host's ped walks
	{
		bool changed = ped->m_nMoveState != ms;
		ped->m_nMoveState = (eMoveState)ms;
		// its walk style
		if(np.animGroup < NUM_ANIM_ASSOC_GROUPS && ped->m_animGroup != (AssocGroupId)np.animGroup){
			ped->m_animGroup = (AssocGroupId)np.animGroup;
			changed = true;
		}
		// The gait is checked on every update, not only when the move state changes: SetMoveAnim does nothing while a blocking
		// anim plays (hands up or cowering at a gunshot) or when its stored state already matches, so a walk lost that way never
		// came back and the mirror slid along with no legs moving (ped-gait.py: every gait at blend 0 while the host's walked).
		if(!(np.flags & NPF_DEAD)){
			KeepGait(ped, ms, np.animA, np.animB, changed, m->id);
			KeepGaitSpeed(ped, np.moveState >> NPM_SPEED_SHIFT);
			// a ped fleeing from someone blends its run in at 3 (SetMoveAnim), the copy (state NONE here) at 1: for half a second it showed
			// the walk's lowered arms under the host's arms-up run (gait-probe60: full run 240 ms after the host's, p90 520). That rate, both
			// ways. Not for one fleeing a spot (FLEE_POS: 1 there too, the copy then ran ahead of it)
			if(np.state == COOP_PED_FLEE_ENTITY && ped->m_rwObject)
				for(int g = 0; g < 4; g++)
					if(CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(ped->GetClump(), gaitAnims[g])){
						if(a->blendDelta > 0.0f && a->blendDelta < 3.0f) a->blendDelta = 3.0f;
						else if(a->blendDelta < 0.0f && a->blendDelta > -3.0f) a->blendDelta = -3.0f;
					}
		}
	}
	CWorld::Add(ped);
}

// guest, after the world step (PostWorld, before the frame is drawn and sampled): each copy on a track (PlaceCopyPed) where the host's ped
// is by now, extrapolated from the list at most 250 ms (a list that stops coming leaves it standing, not running off), plus what is left
// of the offset it had when that list came. Only x and y: its height is the engine's (ground, steps). Its move speed set to the track's
// so the engine's own code (collisions, the gait's root motion next frame) sees it moving
void
TrackRunningCopies(void)
{
	uint32 now = NowMs();
	for(int i = 0; i < COOP_MIRROR_PEDS; i++){
		MirrorPed *m = &guest.mirrorPeds[i];
		if(!m->tracking) continue;
		CPed *ped = m->ped;
		if(!ped || m->owned || ped == proxy || ped->bInVehicle || ped->DyingOrDead()){
			m->tracking = false;
			continue;
		}
		int32 dt = (int32)(now - m->trackLast);
		m->trackLast = now;
		if(dt > 0) m->trackOfs *= expf(-dt/120.0f);
		CVector target = m->trackPos + m->trackVel*(float)Clamp((int32)(now - m->trackAt), (int32)0, (int32)250);
		CVector cur = ped->GetPosition();
		CVector want = target + m->trackOfs;
		CVector d = want - cur;
		d.z = 0.0f;
		if(d.Magnitude() > COOP_TRACK_OFF_M){	// far off (pushed, blocked): on the track itself
			m->trackOfs = CVector(0.0f, 0.0f, 0.0f);
			want = target;
		}
		CWorld::Remove(ped);
		ped->SetPosition(CVector(want.x, want.y, cur.z));
		ped->m_vecMoveSpeed = m->trackVel*COOP_STEP_MS;
		CWorld::Add(ped);
	}
}

// guest: what the host's list says of a copy besides its pose: bleeding, scorched, the game's bit, can't be dragged out, its line, its
// fire
static void
ApplyPedFlags(MirrorPed *m, const NpcPed &np, CPed *ped)
{
	if((np.flags & NPF_SCORCHED) && !ped->bRenderScorched && coopAudit) printf("[COOP] mirror ped %d scorched\n", m->id);
	if(ped->bPedIsBleeding != !!(np.flags & NPF_BLEEDING)) printf("[COOP] mirror ped %d bleeding: %d\n", m->id, !!(np.flags & NPF_BLEEDING));
	ped->bPedIsBleeding = !!(np.flags & NPF_BLEEDING);	// SET_CHAR_BLEEDING (the paramedic's patients)
	// a fireproof mirror never gets its burnt look from its own fire
	ped->bRenderScorched = !!(np.flags & NPF_SCORCHED);
	CoopPedGameBitApply(ped, (np.entryBits & ENTRY_GAME) != 0);
	if(ped->bDontDragMeOutCar != !!(np.flags & NPF_NODRAG)) printf("[COOP] mirror ped %d cannot be dragged out: %d\n", m->id, !!(np.flags & NPF_NODRAG));
	// SET_CHAR_CANT_BE_DRAGGED_OUT: the guest's own jack of a mission driver
	ped->bDontDragMeOutCar = !!(np.flags & NPF_NODRAG);
	// its line, once (Say keeps the engine's own distance and camera rules)
	if(np.sound != SOUND_NO_SOUND && np.sound < SOUND_TOTAL_SOUNDS && np.sound != m->lastSound){
		ped->Say(np.sound);
		m->lastSound = np.sound;
		if(coopAudit) printf("[COOP] mirror ped %d says %d\n", m->id, np.sound);
	}
	else if(np.sound == SOUND_NO_SOUND) m->lastSound = SOUND_NO_SOUND;
	// burning on the host: flames here too (the mirror is fireproof; its moves still come from the host)
	if((np.flags & NPF_BURNING) && !ped->m_pFire && !(np.flags & NPF_DEAD)){
		if(gFireManager.StartFire(ped, nil, 0.8f, false)){
			ped->ClearFlee();
			ped->m_nPedState = COOP_PED_NONE;
			if(coopAudit) printf("[COOP] mirror ped %d on fire\n", m->id);
		}
	}
	// burns as long as the host says so (a ped fire times itself out after 4-5 s; the mirror's could go out before the host's, so "fire
	// out" would never show)
	if((np.flags & NPF_BURNING) && ped->m_pFire) ped->m_pFire->m_nExtinguishTime = CTimer::GetTimeInMilliseconds() + 10000;
	if(!(np.flags & NPF_BURNING) && ped->m_pFire){
		ped->m_pFire->Extinguish();
		ped->m_nPedState = (np.flags & NPF_DEAD) ? COOP_PED_DEAD : COOP_PED_NONE;
		if(coopAudit) printf("[COOP] mirror ped %d fire out\n", m->id);
	}
}

// guest: the weapon the host's ped holds, in the copy's hand once its model is loaded
static void
ApplyHeldWeapon(MirrorPed *m, const NpcPed &np, CPed *ped)
{
	int wmi = np.weapon ? CWeaponInfo::GetWeaponInfo((eWeaponType)np.weapon)->m_nModelId : -1;
	// in hand once loaded (a script's hammer: AddWeaponModel does nothing with an unloaded model, so the copy would swing empty-handed)
	if(np.weapon != m->weapon && wmi > 0 && !CStreaming::HasModelLoaded(wmi)) CStreaming::RequestModel(wmi, 0);
	else if(np.weapon != m->weapon){	// show the weapon it holds
		m->weapon = np.weapon;
		if(coopAudit && wmi > 0) printf("[COOP] mirror ped %d holds weapon %d (model %d)\n", m->id, np.weapon, wmi);
		HoldWeapon(ped, np.weapon);
	}
}

static void
NpcPedEntry(NpcPed np, uint32 now)
{
	np.model = LocalModel(np.model, MITYPE_PED);
	if(!CoopFinite(&np.x, 5) || !CoopFinite(&np.aimYaw, 1) || !CoopOnMap(np.x, np.y)) return;
	if(!CoopWeaponOK(np.weapon)) np.weapon = 0;
	CVector pos(np.x, np.y, np.z);
	MirrorPed *m = MirrorPedFor(np.id, np.model, pos);
	if(!m) return;
	m->seen = now;
	m->listPos = pos;	// RequestOwn: not taken while its copy is still on its way there
	NoteListOwner(m, np.owner, np.ownerSeq);
	CoopSetPedArea(m->ped, (np.fade >> NPFADE_AREA_SHIFT) & NPFADE_AREA_MASK);	// an owned one's too: the host says which interior it belongs to
	// I simulate it (ownership): its pose and anims are mine, the host's entry only says whether it agrees (OwnFrame)
	if(m->owned) return;
	CPed *ped = m->ped;
	// the host's health: a wounded ped taken over (RequestOwn) goes on as wounded, not at the copy's 100 (above 1: MirrorPedDiesHere)
	if(!(np.flags & NPF_DEAD) && !ped->DyingOrDead()) ped->m_fHealth = Max((float)np.health, 2.0f);
	ped->bFadeOut = (np.fade & NPFADE_OUT) != 0;
	CoopPedLosePart(ped, (np.fade >> NPFADE_PART_SHIFT) & NPFADE_PART_MASK);
	if(GameMirrorPedRide(m, np, ped, pos)) return;	// (III: riding a train)
#ifdef COOP_TESTHOOKS
	DoorAudit("pedlist");
#endif
	if(ReconcileSeatedCopy(m, np, ped, now)) return;
	// Car entry is a puppet of the host's ped, as the other player's is: the list carries its position, gait, door anims (align, open, get in) and the
	// door it works (ApplyDoors follows the host's angle on that door, on my own car too), and the seat list seats it once its get-in anim has
	// ended here. The engine's own walk-in sequence (SetObjective) is not used: started a one-way trip late and gated at the door by the
	// host's half-open door, door flags and SeekCar's own refusals, the copy would sit down a second or more after the host's ped, or not
	// at all within the budget and be warped in
	bool atDoor = PuppetCarEntry(m, np, ped, pos, now);
	ped->bUsesCollision = !atDoor;
	PlaceCopyPed(m, np, ped, pos, atDoor);
	ApplyPedAnims(m, np);
	ApplyPedFlags(m, np, ped);
	ApplyHeldWeapon(m, np, ped);
	ShowPedShots(ped, m, np);
}

// a copy shows its ped's shots, each once, and its aim (the guest's mirrors of host peds; the host's copies of peds the guest owns): harmless,
// the side that runs the ped decides what its bullets hit
void
ShowPedShots(CPed *ped, MirrorPed *m, const NpcPed &np)
{
	// its shots, each once (not one per list while it fires, or a pistol would fire like an Uzi)
	int newShots = NewShots(m->shotsSeen, m->shotsKnown, np.shots);
	if((np.flags & NPF_FIRING) && np.weapon && !(np.flags & NPF_DEAD)){
		ped->m_fRotationCur = ped->m_fRotationDest = np.aimYaw;	// the shot and the gun point where the host's ped aims
		ped->SetAimFlag(np.aimYaw);
		for(int k = 0; k < Min(newShots, 3); k++){
			CWeapon *w = ped->GetWeapon();
			// from its hand at the muzzle (Fire(ped, nil) shoots from its head)
			CVector firePos = CWeaponInfo::GetWeaponInfo(w->m_eWeaponType)->m_vecFireOffset;
			ped->TransformToNode(firePos, COOP_PED_HANDR);
			FireCopy(ped, w, firePos);
		}
		if(pedGunLog){
			static int shots;
			if(++shots % 10 == 1)
				printf("[COOP] mirror ped %d holds weapon %d and fired (%d shots shown so far) aim %.2f\n",
					m->id, np.weapon, shots, np.aimYaw);
		}
	}else if(ped->bIsAimingGun)	// muzzle flash, tracers, sound; its damage is dropped, the host decides
		ped->ClearAimFlag();
}

// a vehicle entry's seats as the guest reads them: its crew entry (seats 4-8 and the seated peds' lines) and every seat's model, host id and
// state
struct ListSeats
{
	NpcCrew crew;	// the entry's NpcCrew, or an empty one (no seats, no lines) when the packet has none for it
	int16 occ[COOP_VEH_SEATS];	// model here (LocalModel), -1 empty
	int32 occId[COOP_VEH_SEATS];	// the host's id of its ped, -1 empty
	uint8 occState[COOP_VEH_SEATS];	// OCC_ bits
};

// guest: an NpcVeh entry's crew entry merged with its own four seats into s (written)
static void
MergeCrew(const NpcVeh &nv, const uint8 *crewAt, int nCrew, ListSeats &s)
{
	bool haveCrew = false;
	for(int i = 0; i < nCrew && !haveCrew; i++){
		memcpy(&s.crew, crewAt + i*sizeof(NpcCrew), sizeof(s.crew));
		haveCrew = s.crew.id == nv.id;
	}
	if(!haveCrew){
		memset(&s.crew, 0, sizeof(s.crew));
		for(int k = 0; k < COOP_CREW_SEATS; k++){
			s.crew.occ[k] = -1;
			s.crew.occId[k] = -1;
		}
		for(int k = 0; k < COOP_VEH_SEATS; k++) s.crew.sound[k] = SOUND_NO_SOUND;
	}
	// every seat: the entry's four, the crew entry's five
	for(int k = 0; k < COOP_VEH_SEATS; k++){
		s.occ[k] = LocalModel(k < COOP_ENTRY_SEATS ? nv.occ[k] : s.crew.occ[k - COOP_ENTRY_SEATS], MITYPE_PED);
		s.occId[k] = k < COOP_ENTRY_SEATS ? nv.occId[k] : s.crew.occId[k - COOP_ENTRY_SEATS];
		s.occState[k] = k < COOP_ENTRY_SEATS ? nv.occState[k] : s.crew.occState[k - COOP_ENTRY_SEATS];
	}
}

// guest: the mirror slot of a listed vehicle: the one already made (one of another variation is deleted), else a new copy in a free slot
// (created set); nil: none yet (no free slot, a nearly full vehicle pool, a bad model, the model still loading)
static MirrorVeh*
FindOrMakeMirrorVeh(const NpcVeh &nv, bool &created)
{
	MirrorVeh *m = nil, *freeSlot = nil;
	for(int k = 0; k < COOP_MIRROR_VEHS; k++){
		if(guest.mirrorVehs[k].veh && guest.mirrorVehs[k].id == nv.id && guest.mirrorVehs[k].model == nv.model){
			// built with another variation (a reused handle); a police heli has none: its numbers are left from the last car made, in each game its own
			if(!CoopHeliModel(nv.model) && (guest.mirrorVehs[k].veh->m_aExtras[0] != nv.extras[0] || guest.mirrorVehs[k].veh->m_aExtras[1] != nv.extras[1])
				&& guest.mirrorVehs[k].veh != FindPlayerVehicle()){
				DeleteMirrorVeh(&guest.mirrorVehs[k]);
				continue;
			}
			m = &guest.mirrorVehs[k];
			break;
		}
		if(!guest.mirrorVehs[k].veh && !freeSlot) freeSlot = &guest.mirrorVehs[k];
	}
	if(!m){
		if(GuestCarAwaited(nv.model, CVector(nv.x, nv.y, nv.z))) return nil;
		if(!freeSlot || CPools::GetVehiclePool()->GetNoOfUsedSpaces() > CPools::GetVehiclePool()->GetSize() - 8) return nil;
		CBaseModelInfo *mi = nv.model >= 0 && nv.model < MODELINFOSIZE ? CModelInfo::GetModelInfo(nv.model) : nil;
		if(!mi || mi->GetModelType() != MITYPE_VEHICLE){
			printf("[COOP] bad vehicle model %d\n", nv.model);
			return nil;
		}
		// a car near the guest jumps the streaming queue (within 120 m a parked car whose model is still
		if(!CStreaming::HasModelLoaded(nv.model) || !mi->GetRwObject()){
			// loading would appear right ahead of a driving guest)
			CStreaming::RequestModel(nv.model,
				(CVector(nv.x, nv.y, nv.z) - FindPlayerCoors()).MagnitudeSqr() < COOP_MODEL_FIRST_M*COOP_MODEL_FIRST_M ? STREAMFLAGS_PRIORITY : 0);
			return nil;
		}
		// the last car's state went to the next in its slot: its samples (else the glide draws the new car from the old one's spot), owned, a
		// refusal's 10 s
		memset((void*)freeSlot, 0, sizeof(*freeSlot));
		freeSlot->id = nv.id;
		freeSlot->model = nv.model;
		freeSlot->veh = MakeVehicle(nv.model, nv.extras[0], nv.extras[1]);
		freeSlot->vehRef = CPools::GetVehicleRef(freeSlot->veh);
		if(coopAudit)
			printf("[COOP] mirror %s variation %d %d (host %d %d)%s\n",
				mi->GetModelName(),
				freeSlot->veh->m_aExtras[0],
				freeSlot->veh->m_aExtras[1],
				nv.extras[0],
				nv.extras[1],
				freeSlot->veh->m_aExtras[0] != nv.extras[0] || freeSlot->veh->m_aExtras[1] != nv.extras[1] ? " MISMATCH" : "");
		if(CoopHeliModel(nv.model)) printf("[COOP] mirror police heli %d made at %.0f %.0f %.0f\n", nv.id, nv.x, nv.y, nv.z);
		m = freeSlot;
		created = true;
	}
	return m;
}

// guest: a mirror vehicle's pose from the list: reconciled when this game predicts it, left to the state packet when the host drives it,
// to this game's physics after a hit by the guest's car, else placed (a moving one keeps its shown place, the step glides it)
static void
PlaceMirrorFromList(MirrorVeh *m, const NpcVeh &nv, bool created)
{
	if(Predicting(m->veh))
		Reconcile(m->veh, nv.mat, &nv.x, nv.sp, guest.npcAgeMs, nv.colours, (nv.vflags & NVF_WARPED) != 0, (nv.vflags & NVF_SCRIPT) != 0);
	// the car the host drives: its pose and speed come from the 60 Hz state packet (PlaceHostCar); this older list sample would pull it
	// back and forth. Only a copy too far off for that (the host's car was moved) is placed from the list
	else if((nv.vflags & NVF_HOSTDRIVES) && !created && haveRemote && remote.vehModel >= 0
		&& (CVector(nv.x, nv.y, nv.z) - m->veh->GetPosition()).Magnitude() <= COOP_HOST_CAR_LOST_M){
		SetColours(m->veh, nv.colours);
	}else if(m->localUntil){	// hit by this guest's car a moment ago: its own physics here (the colours still)
		SetColours(m->veh, nv.colours);
	}else{
		CVector was = m->veh->GetPosition();
		PlaceVehicle(m->veh, nv.mat, &nv.x, nv.sp, nv.colours);
		CVector sp = WireVec(nv.sp), target = CVector(nv.x, nv.y, nv.z) + sp*(guest.npcAgeMs/COOP_STEP_MS);
		// moving: stay where it was shown, the per-frame step glides it on (snapping to each update would make a car sat in shake)
		if(!created && sp.MagnitudeSqr() >= 0.0004f && (target - was).Magnitude() < 5.0f){
			CWorld::Remove(m->veh);
			m->veh->GetMatrix().GetPosition() = was;
			CWorld::Add(m->veh);
		}
	}
}

// guest: bonnet and boot as the host has them (not on the car this guest drives), or the turret's angles on a car with a gun
static void
ApplyLidsAndGun(MirrorVeh *m, const NpcVeh &nv, bool iDrive)
{
	// bonnet and boot as the host has them; the car this guest drives keeps its own (its crashes swing them here first: the host's copy
	// only follows)
	if(m->veh->IsCar() && !CarHasGun(m->veh)){
		if(!iDrive) ApplyLids(m->veh, nv, m->id);
		else{
			CAutomobile *a = (CAutomobile*)m->veh;
			float hb = COOP_BOOT_OPEN(nv), mb = DoorRatio(a, DOOR_BOOT);
			float hn = COOP_BONNET_OPEN(nv), mn = DoorRatio(a, DOOR_BONNET);
			static uint32 lidSaid;	// (a log throttle)
			if((Abs(hb - mb) > COOP_LID_EPS || Abs(hn - mn) > COOP_LID_EPS) && CoopEvery(lidSaid, 2000)){
				printf("[COOP] my car %d keeps its own lids: bonnet %.2f boot %.2f here, the host's copy %.2f %.2f\n",
					m->id, mn, mb, hn, hb);
			}
		}
	}else
	if(m->veh->IsCar() && !(FindPlayerVehicle() == m->veh && m->guestGunner)){
		((CAutomobile*)m->veh)->m_fCarGunLR = COOP_TURRET_LR(nv);
		((CAutomobile*)m->veh)->m_fCarGunUD = COOP_TURRET_UD(nv);
		static uint32 lastSaid;
		// always on
		if(CoopEvery(lastSaid, 2000)){
			printf("[COOP] car gun: the host works the gun of %d (%s), its angle %.2f set on my copy\n",
				m->id, FindPlayerVehicle() == m->veh ? "my car" : "a mirror", COOP_TURRET_LR(nv));
		}
	}	// Rhino turret, fire truck cannon: the host's angles unless this player works them
}

// host: a police heli's searchlight and ropes into the fields a heli has no other use for
static void
FillHeli(NpcVeh &e, CVehicle *v)
{
	float x = 0.0f, y = 0.0f, bright = 0.0f;
	uint8 ropes = 0;
	GameHeliState(v, x, y, bright, ropes);
	CVector at = v->GetPosition();
	e.gunLR = Clamp((x - at.x)*COOP_HELI_LIGHT_SCALE, -COOP_HELI_LIGHT_MAX, COOP_HELI_LIGHT_MAX);
	e.gunUD = Clamp((y - at.y)*COOP_HELI_LIGHT_SCALE, -COOP_HELI_LIGHT_MAX, COOP_HELI_LIGHT_MAX);
	int level = Clamp(bright, 0.0f, 1.0f)*COOP_HELI_BRIGHT_MAX + 0.5f;
	e.cannonOn = (ropes & COOP_HELI_ROPES) | level << COOP_HELI_BRIGHT_SHIFT;
}

// guest: the host's searchlight and ropes, kept for this heli's own step (MirrorHeliLight, MirrorHeliRopes)
static void
ApplyHeli(MirrorVeh *m, const NpcVeh &nv)
{
	m->lightX = nv.x + nv.gunLR/COOP_HELI_LIGHT_SCALE;
	m->lightY = nv.y + nv.gunUD/COOP_HELI_LIGHT_SCALE;
	m->lightOn = (float)(nv.cannonOn >> COOP_HELI_BRIGHT_SHIFT)/COOP_HELI_BRIGHT_MAX;
	uint8 ropes = nv.cannonOn & COOP_HELI_ROPES;
	if(ropes != m->ropes) printf("[COOP] mirror heli %d ropes %x (the host's)\n", m->id, ropes);
	m->ropes = ropes;
}

void
CCoop::MirrorHeliLight(CVehicle *heli, float &x, float &y, float &bright)
{
	MirrorVeh *m = FindMirrorVeh(heli);
	if(!m) return;
	// the light glides over the gap between two lists; one that was dark starts where the host's is
	float k = bright > 0.0f ? Min(1.0f, 0.3f*CTimer::GetTimeStep()) : 1.0f;
	x += (m->lightX - x)*k;
	y += (m->lightY - y)*k;
	bright = m->lightOn;
}

uint8
CCoop::MirrorHeliRopes(CVehicle *heli)
{
	MirrorVeh *m = FindMirrorVeh(heli);
	return m ? m->ropes : 0;
}

// guest: what a mirror vehicle does besides moving: steering, a bike's lean, engine, radio, gunner, lids or turret, cannon, door lock,
// alarm (the car this guest drives keeps its own engine, station and steering)
static void
ApplyVehFlags(MirrorVeh *m, const NpcVeh &nv, bool created)
{
	bool iDrive = FindPlayerVehicle() == m->veh && m->veh->pDriver == FindPlayerPed();	// my own car: my engine, my station
	if(!iDrive) m->veh->m_fSteerAngle = nv.steer/100.0f;
	if(m->veh->IsBike() && !iDrive){
		// what the last frame drew: the host's previous lean, unless this copy's step worked out its own (it would lean hard for the
		// smallest turn)
		float drawn = CoopBikeLeanAngle(m->veh);
		if(coopAudit && !created && m->veh->pDriver && Abs(drawn - m->lean) > 0.05f)
			printf("[COOP] mirror bike drawn lean %.2f off the host's %.2f\n", drawn, m->lean);
		m->lean = COOP_BIKE_LEAN(nv);
		GameSetBikeLean(m->veh, m->lean);
		static uint32 lastLean;
		if(coopAudit && CoopEvery(lastLean, 1000)){
			printf("[COOP] mirror bike lean %.2f drawn %.2f wheel %.2f\n", COOP_BIKE_LEAN(nv), drawn, nv.steer/100.0f);
		}
	}
	if(coopAudit
		&& (m->veh->bEngineOn != !!(nv.vflags & NVF_ENGINE) || m->veh->m_nDoorLock != nv.lock || (m->veh->m_nAlarmState > 0) != !!(nv.vflags & NVF_ALARM)
			|| m->veh->m_nRadioStation != nv.radio)
		&& !iDrive)
		printf("[COOP] mirror %d engine %d lock %d alarm %d radio %d\n", m->id, nv.vflags & NVF_ENGINE, nv.lock, !!(nv.vflags & NVF_ALARM), nv.radio);
	CoopVehGameBitApply(m->veh, (nv.vflags & NVF_GAME) != 0);
	if(!iDrive){
		m->veh->bEngineOn = nv.vflags & NVF_ENGINE;
		// the driver picked a station: whoever listens to this car here follows
		if(m->veh->m_nRadioStation != nv.radio && nv.radio <= RADIO_OFF){
			m->veh->m_nRadioStation = nv.radio;
			if(FindPlayerVehicle() == m->veh) MusicManager.RetuneToCar();
		}
	}
	m->guestGunner = (nv.vflags & NVF_GUNNER) != 0;
	m->hostDrives = (nv.vflags & NVF_HOSTDRIVES) != 0;
	ApplyLidsAndGun(m, nv, iDrive);
	if(CoopHeliModel(nv.model)) ApplyHeli(m, nv);
	else{
		if(m->cannon != (nv.cannonOn != 0) && coopAudit) printf("[COOP] mirror %d cannon %s\n", m->id, nv.cannonOn ? "on" : "off");
		m->cannon = nv.cannonOn != 0;
	}
	m->veh->m_nDoorLock = (eCarLock)nv.lock;
	if((nv.vflags & NVF_ALARM) && m->veh->m_nAlarmState <= 0) printf("[COOP] the alarm of %d rings (the host's)\n", m->id);
	if(nv.vflags & NVF_ALARM) m->veh->m_nAlarmState = 2000;
	else if(m->veh->m_nAlarmState > 0) m->veh->m_nAlarmState = 0;
}

// guest, audit: where a mirror police heli is drawn against the host's place, and how far away a new mirror car appeared
static void
AuditMirrorVehDraw(MirrorVeh *m, const NpcVeh &nv, bool created, uint32 now)
{
	if(coopAudit && !created && CoopHeliModel(nv.model) && m->veh->m_rwObject){
		static uint32 lastHeli;
		if(CoopEveryAt(now, lastHeli, 1000)){
			CVector d = m->veh->GetPosition();
			RwV3d f = RwFrameGetMatrix(RpClumpGetFrame(m->veh->GetClump()))->pos;
			printf("[COOP] mirror heli %d drawn at %.0f %.0f %.0f, host %.0f %.0f %.0f, model frame %.0f m off, visible %d in view %d, %.0f m from me\n",
				m->id, d.x, d.y, d.z, nv.x, nv.y, nv.z,
				(d - CVector(f.x, f.y, f.z)).Magnitude(), (int)m->veh->bIsVisible, (int)m->veh->GetIsOnScreen(), (d - FindPlayerCoors()).Magnitude());
		}
	}
	if(created && coopAudit)	// pop-in check: cars should appear far away or out of view
		printf("[COOP] mirror car appeared %.0f m away, in view %d\n",
			(m->veh->GetPosition() - TheCamera.GetPosition()).Magnitude(), (int)m->veh->GetIsOnScreen());
}

// guest: the host's pose of a mirror vehicle as a sample by this game's clock (extrapolated from when the host had it), kept in its
// history
static void
RecordSample(MirrorVeh *m, const NpcVeh &nv, uint32 now)
{
	m->pos = CVector(nv.x, nv.y, nv.z);
	m->speed = WireVec(nv.sp);
	m->turn = WireVec(nv.turn);
	memcpy(m->mat, nv.mat, sizeof(m->mat));
	m->posTime = now - guest.npcAgeMs;	// extrapolated from when the host had it there
	m->posHeld = false;
	// its last samples by this clock (a passenger's ride draws cars between two of them)
	if(!m->histN || (int32)(m->posTime - m->hist[(m->histN - 1) % (int)ARRAY_SIZE(m->hist)].t) > 0){
		int k = m->histN % (int)ARRAY_SIZE(m->hist);
		m->hist[k].t = m->posTime;
		m->hist[k].pos[0] = nv.x;
		m->hist[k].pos[1] = nv.y;
		m->hist[k].pos[2] = nv.z;
		memcpy(m->hist[k].mat, nv.mat, sizeof(nv.mat));
		m->histN++;
	}
}

// guest: my car's seat list as the host sends it, logged on change
static void
LogMyCarSeats(MirrorVeh *m, const NpcVeh &nv, uint32 now)
{
	int32 *lastOcc = guest.link.seatListLast;
	if(memcmp(lastOcc, nv.occId, sizeof(guest.link.seatListLast))){
		memcpy(lastOcc, nv.occId, sizeof(guest.link.seatListLast));
		CPed *self = FindPlayerPed();
		printf("[COOP] my car %d seats from host (model/id/state): d %d/%d/%d p1 %d/%d/%d p2 %d/%d/%d p3 %d/%d/%d; I sit d %d p1 %d p2 %d p3 %d at wall %u\n",
			m->id, nv.occ[0], nv.occId[0], nv.occState[0], nv.occ[1], nv.occId[1], nv.occState[1], nv.occ[2], nv.occId[2],
			nv.occState[2], nv.occ[3], nv.occId[3], nv.occState[3], m->veh->pDriver == self, m->veh->pPassengers[0] == self,
			m->veh->pPassengers[1] == self, m->veh->pPassengers[2] == self, now);
	}
}

// guest: every seat of a mirror vehicle from the host's list (not the guest's own seat): its occupant, shield and queued line; then
// which of my owned peds seated in it the host still has as mine
static void
SyncSeats(MirrorVeh *m, const NpcVeh &nv, const ListSeats &s, uint32 now)
{
	// the four the entry carries, and a Coach's back rows (a seat past the model's passengers is never filled)
	int seats = Clamp((int)m->veh->m_nNumMaxPassengers + 1, 4, COOP_VEH_SEATS);
	for(int k = 0; k < seats; k++){
		CPed *self = FindPlayerPed();
		// the guest's own seat is managed by the engine, the others are still the host's people
		if(FindPlayerVehicle() == m->veh && self && (k == 0 ? m->veh->pDriver : m->veh->pPassengers[k - 1]) == self) continue;
		// known before its exit starts here: the copy's own engine decides about the door when it steps out
		if(MirrorPed *mp = s.occId[k] >= 0 ? FindMirrorPedById(s.occId[k]) : nil)
			mp->leavesOpen = k < COOP_ENTRY_SEATS ? (nv.occOwned >> (OCC_LEAVES_OPEN_SHIFT + k) & 1) != 0
				: (s.crew.leaveOpen >> (k - COOP_ENTRY_SEATS) & 1) != 0;
		SyncOccupant(m, k, s.occ[k], s.occId[k], s.occState[k] & OCC_STATE_MASK, s.occId, now);
		// a script's "cannot be shot in its vehicle": the shooter's game decides, so the copy needs it
		if(m->occ[k]) CoopOccShield(m->occ[k], (s.occState[k] & OCC_SHIELD) != 0);
		// a seated ped's line (a driver's insult, a passenger's scream): said here once, the engine's own distance rules
		uint16 line = s.crew.sound[k] < SOUND_TOTAL_SOUNDS && s.crew.sound[k] != SOUND_NO_SOUND ? s.crew.sound[k] + 1 : 0;
		bool fresh = line && line != m->occLine[k];
		m->occLine[k] = line;
		if(m->occ[k] && fresh){
			m->occ[k]->Say(s.crew.sound[k]);
			// always on: seated speech is rare (a line every few seconds at most)
			printf("[COOP] mirror ped %d says %d in car %d seat %d\n", s.occId[k], s.crew.sound[k], m->id, k);
		}
	}
	// my owned ped seated in a car I do not own: the car's seat list says whether the host still has it as mine (the ped list skips it)
	if(!m->owned) for(int k = 0; k < seats; k++){
		if(s.occId[k] < 0) continue;
		bool ownedThere = k < COOP_ENTRY_SEATS ? (nv.occOwned >> k & 1) != 0 : (s.crew.occOwned >> (k - COOP_ENTRY_SEATS) & 1) != 0;
		for(int j = 0; j < COOP_MIRROR_PEDS; j++){
			MirrorPed *mp = &guest.mirrorPeds[j];
			if(mp->ped && mp->owned && mp->id == s.occId[k]){
				mp->listOwner = ownedThere ? 1 : 0;
				mp->seen = now;
			}
		}
	}
}

// A vehicle entry to and from the list's form (NpcVehWire)
static int16
WireFixed(float f, float scale)
{
	return (int16)Clamp(f*scale, -32767.0f, 32767.0f);
}

void
PackNpcVeh(NpcVehWire &w, const NpcVeh &e)
{
	memset(&w, 0, sizeof(w));
	w.id = e.id;
	w.model = e.model;
	w.fade = e.fade;
	w.occOwned = e.occOwned;
	for(int k = 0; k < COOP_ENTRY_SEATS; k++){
		w.occ[k] = (uint16)(e.occ[k] + 1);
		w.occId[k] = (uint32)e.occId[k] + 1;
		w.occState[k] = e.occState[k];
	}
	memcpy(w.door, e.door, sizeof(w.door));
	w.extras[0] = (uint8)(e.extras[0] + 1);
	w.extras[1] = (uint8)(e.extras[1] + 1);
	w.horn = e.horn;
	w.hornHeld = e.hornHeld;
	w.radio = e.radio;
	w.lock = e.lock;
	w.vflags = e.vflags;
	w.cannonOn = e.cannonOn;
	w.gunLR = e.gunLR;
	w.gunUD = e.gunUD;
	w.colours = e.colours;
	w.x = e.x;
	w.y = e.y;
	w.z = e.z;
	for(int c = 0; c < 3; c++){
		w.forward[c] = WireFixed(e.mat[3 + c], COOP_WIRE_AXIS);
		w.up[c] = WireFixed(e.mat[6 + c], COOP_WIRE_AXIS);
		w.sp[c] = WireFixed(e.sp[c], COOP_WIRE_SPEED);
		w.turn[c] = WireFixed(e.turn[c], COOP_WIRE_TURN);
	}
	w.steer = e.steer;
	w.owner = e.owner;
	w.ownerSeq = e.ownerSeq;
	w.mission = e.mission;
	w.health = e.health;
	w.vfire = e.vfire;
	w.style = e.style;
	w.cruise = e.cruise;
}

void
UnpackNpcVeh(NpcVeh &e, const uint8 *q)
{
	NpcVehWire w;
	memcpy(&w, q, sizeof(w));
	memset(&e, 0, sizeof(e));
	e.id = w.id;
	e.model = w.model;
	e.fade = w.fade;
	e.occOwned = w.occOwned;
	for(int k = 0; k < COOP_ENTRY_SEATS; k++){
		e.occ[k] = (int16)(w.occ[k] - 1);
		e.occId[k] = (int32)(w.occId[k] - 1);
		e.occState[k] = w.occState[k];
	}
	memcpy(e.door, w.door, sizeof(e.door));
	e.extras[0] = (int8)(w.extras[0] - 1);
	e.extras[1] = (int8)(w.extras[1] - 1);
	e.horn = w.horn;
	e.hornHeld = w.hornHeld;
	e.radio = w.radio;
	e.lock = w.lock;
	e.vflags = w.vflags;
	e.cannonOn = w.cannonOn;
	e.gunLR = w.gunLR;
	e.gunUD = w.gunUD;
	e.colours = w.colours;
	e.x = w.x;
	e.y = w.y;
	e.z = w.z;
	for(int c = 0; c < 3; c++){
		e.mat[3 + c] = w.forward[c]/COOP_WIRE_AXIS;
		e.mat[6 + c] = w.up[c]/COOP_WIRE_AXIS;
		e.sp[c] = w.sp[c]/COOP_WIRE_SPEED;
		e.turn[c] = w.turn[c]/COOP_WIRE_TURN;
	}
	// right = forward x up
	e.mat[0] = e.mat[4]*e.mat[8] - e.mat[5]*e.mat[7];
	e.mat[1] = e.mat[5]*e.mat[6] - e.mat[3]*e.mat[8];
	e.mat[2] = e.mat[3]*e.mat[7] - e.mat[4]*e.mat[6];
	e.steer = w.steer;
	e.owner = w.owner;
	e.ownerSeq = w.ownerSeq;
	e.mission = w.mission;
	e.health = w.health;
	e.vfire = w.vfire;
	e.style = w.style;
	e.cruise = w.cruise;
}

static void
// crewAt: the packet's NpcCrew entries (seats 4-8, seated peds' lines)
NpcVehEntry(NpcVeh nv, uint32 now, const uint8 *crewAt, int nCrew)
{
	nv.model = LocalModel(nv.model, MITYPE_VEHICLE, nv.fade >> NVFADE_CLASS_SHIFT & NVFADE_CLASS_MASK);
	ListSeats s;
	MergeCrew(nv, crewAt, nCrew, s);
	if(!CoopFinite(nv.mat, 9) || !CoopFinite(&nv.x, 9) || !CoopOnMap(nv.x, nv.y)) return;
	bool created = false;
	MirrorVeh *m = FindOrMakeMirrorVeh(nv, created);
	if(!m) return;
	m->seen = now;
	NoteListOwner(m, nv.owner, nv.ownerSeq);	// as for peds
	m->mission = nv.mission;
	if(m->owned) return;	// mine to simulate (ownership)
	// the host's driver's mood: the guest's engine drives from it once it owns the car. Not the car the guest drives: its autopilot is the
	// guest's own (the host's copy has cruise 0: the traffic AI driving the guest's car would be stopped every list)
	if(!Predicting(m->veh)){
		m->veh->AutoPilot.m_nDrivingStyle = CoopDrivingStyle(nv.style);
		m->veh->AutoPilot.m_nCruiseSpeed = nv.cruise;
	}
	ClearStaleDoorFlags(m);
	PlaceMirrorFromList(m, nv, created);
	m->veh->bFadeOut = nv.fade & NVFADE_OUT;
	// besides moving: engine running (a mirror must not run its engine always, parked cars too), a script's door lock, the alarm, the
	// radio station
	ApplyVehFlags(m, nv, created);
	// horns: traffic honks in a pattern while its timer runs down here too, a player's held horn is one blast (CCoop::HornHeld)
	if(!Predicting(m->veh)){
		if(nv.horn && !m->veh->m_nCarHornTimer && coopAudit) printf("[COOP] mirror %d horn %d held %d\n", m->id, nv.horn, nv.hornHeld);
		if(nv.horn > m->veh->m_nCarHornTimer || nv.hornHeld || !nv.horn) m->veh->m_nCarHornTimer = nv.horn;
		m->hornHeld = nv.hornHeld != 0;
		m->hornTime = now;
	}
	AuditMirrorVehDraw(m, nv, created, now);
	RecordSample(m, nv, now);
	ApplyListDoors(m, nv, now);
	if(FindPlayerVehicle() == m->veh) LogMyCarSeats(m, nv, now);	// my car's seat list as the host sends it, on change
	SyncSeats(m, nv, s, now);
}

// an NPC list entry's two parts (NpcPedDyn/NpcPedStat, NpcVehDyn/NpcVehStat) from and to the whole record
static void
SplitNpcPed(const NpcPed &e, NpcPedDyn &d, NpcPedStat &st)
{
	memset(&d, 0, sizeof(d));
	memset(&st, 0, sizeof(st));
	d.id = e.id;
	d.x = e.x;
	d.y = e.y;
	d.z = e.z;
	d.heading = WireFixed(e.heading, COOP_WIRE_ANGLE);
	d.aimYaw = WireFixed(e.aimYaw, COOP_WIRE_ANGLE);
	d.speed = WireFixed(e.speed, COOP_WIRE_PEDSPEED);
	d.state = e.state;
	d.flags = e.flags;
	d.moveState = e.moveState;
	d.shots = e.shots;
	d.owner = e.owner;
	d.ownerSeq = e.ownerSeq;
	d.animA = e.animA;
	d.timeA = e.timeA;
	d.flagsA = e.flagsA;
	d.animB = e.animB;
	d.timeB = e.timeB;
	d.flagsB = e.flagsB;
	d.sound = e.sound;
	st.model = e.model;
	st.fade = e.fade;
	st.entryBits = e.entryBits;
	st.weapon = e.weapon;
	st.animGroup = e.animGroup;
	st.health = e.health;
	st.targetVeh = e.targetVeh;
}

static void
JoinNpcPed(NpcPed &e, const NpcPedDyn &d, const NpcPedStat &st)
{
	memset(&e, 0, sizeof(e));
	e.id = d.id;
	e.x = d.x;
	e.y = d.y;
	e.z = d.z;
	e.heading = d.heading/COOP_WIRE_ANGLE;
	e.aimYaw = d.aimYaw/COOP_WIRE_ANGLE;
	e.speed = d.speed/COOP_WIRE_PEDSPEED;
	e.state = d.state;
	e.flags = d.flags;
	e.moveState = d.moveState;
	e.shots = d.shots;
	e.owner = d.owner;
	e.ownerSeq = d.ownerSeq;
	e.animA = d.animA;
	e.timeA = d.timeA;
	e.flagsA = d.flagsA;
	e.animB = d.animB;
	e.timeB = d.timeB;
	e.flagsB = d.flagsB;
	e.sound = d.sound;
	e.model = st.model;
	e.fade = st.fade;
	e.entryBits = st.entryBits;
	e.weapon = st.weapon;
	e.animGroup = st.animGroup;
	e.health = st.health;
	e.targetVeh = st.targetVeh;
}

static void
SplitNpcVeh(const NpcVeh &e, NpcVehDyn &d, NpcVehStat &st)
{
	NpcVehWire w;	// the compact form's fields, split
	PackNpcVeh(w, e);
	memset(&d, 0, sizeof(d));
	memset(&st, 0, sizeof(st));
	d.id = w.id;
	d.x = w.x;
	d.y = w.y;
	d.z = w.z;
	memcpy(d.forward, w.forward, sizeof(d.forward));
	memcpy(d.up, w.up, sizeof(d.up));
	memcpy(d.sp, w.sp, sizeof(d.sp));
	memcpy(d.turn, w.turn, sizeof(d.turn));
	d.gunLR = w.gunLR;
	d.gunUD = w.gunUD;
	memcpy(d.door, w.door, sizeof(d.door));
	d.steer = w.steer;
	d.horn = w.horn;
	d.hornHeld = w.hornHeld;
	d.vflags = w.vflags;
	d.cannonOn = w.cannonOn;
	d.owner = w.owner;
	d.ownerSeq = w.ownerSeq;
	st.model = w.model;
	st.fade = w.fade;
	st.occOwned = w.occOwned;
	memcpy(st.occ, w.occ, sizeof(st.occ));
	memcpy(st.occId, w.occId, sizeof(st.occId));
	memcpy(st.occState, w.occState, sizeof(st.occState));
	st.colours = w.colours;
	memcpy(st.extras, w.extras, sizeof(st.extras));
	st.radio = w.radio;
	st.lock = w.lock;
	st.mission = w.mission;
	st.health = w.health;
	st.vfire = w.vfire;
	st.style = w.style;
	st.cruise = w.cruise;
}

static void
JoinNpcVeh(NpcVeh &e, const NpcVehDyn &d, const NpcVehStat &st)
{
	NpcVehWire w;
	memset(&w, 0, sizeof(w));
	w.id = d.id;
	w.x = d.x;
	w.y = d.y;
	w.z = d.z;
	memcpy(w.forward, d.forward, sizeof(w.forward));
	memcpy(w.up, d.up, sizeof(w.up));
	memcpy(w.sp, d.sp, sizeof(w.sp));
	memcpy(w.turn, d.turn, sizeof(w.turn));
	w.gunLR = d.gunLR;
	w.gunUD = d.gunUD;
	memcpy(w.door, d.door, sizeof(w.door));
	w.steer = d.steer;
	w.horn = d.horn;
	w.hornHeld = d.hornHeld;
	w.vflags = d.vflags;
	w.cannonOn = d.cannonOn;
	w.owner = d.owner;
	w.ownerSeq = d.ownerSeq;
	w.model = st.model;
	w.fade = st.fade;
	w.occOwned = st.occOwned;
	memcpy(w.occ, st.occ, sizeof(w.occ));
	memcpy(w.occId, st.occId, sizeof(w.occId));
	memcpy(w.occState, st.occState, sizeof(w.occState));
	w.colours = st.colours;
	memcpy(w.extras, st.extras, sizeof(w.extras));
	w.radio = st.radio;
	w.lock = st.lock;
	w.mission = st.mission;
	w.health = st.health;
	w.vfire = st.vfire;
	w.style = st.style;
	w.cruise = st.cruise;
	UnpackNpcVeh(e, (const uint8*)&w);
}

static NpcStatGot &
StatGot(NpcStatGot *got, int32 id)
{
	return got[(id >> 8) & (COOP_POOL_SLOTS - 1)];
}

// guest: an entry's static part, kept when it came (st: the packet's next one, advanced); false while it has none (or one of another entity
// in its slot): the entry waits for it (its mirror is neither made nor moved). stale: the static part kept is older than the entry's
static bool
EntryStat(NpcStatGot *got, int32 id, uint8 stat, const uint8 *&st, int size, uint8 *out, bool &stale)
{
	NpcStatGot &g = StatGot(got, id);
	if(stat & NPC_STAT_FOLLOWS){
		g.id = id;
		g.have = true;
		g.seq = stat & NPC_STAT_SEQ_MASK;
		memcpy(g.bytes, st, size);
		st += size;
	}
	if(!g.have || g.id != id) return false;
	stale = g.seq != (stat & NPC_STAT_SEQ_MASK);
	memcpy(out, g.bytes, size);
	return true;
}

// the length of an NPC packet's static parts: one for each dynamic part that says one follows
static int
StatBytes(const uint8 *dyn, int n, int size, int statOff, int statSize)
{
	int k = 0;
	for(int i = 0; i < n; i++) if(dyn[i*size + statOff] & NPC_STAT_FOLLOWS) k++;
	return k*statSize;
}

void
HandleNpcPacket(const uint8 *buf, int n)
{
	NpcHeader h;
	memcpy(&h, buf, sizeof(h));
	// each entry's dynamic part, peds then cars; the static parts that follow (peds' then cars'); the cars' crew entries (NpcCrew), at most
	// one a car
	int dynEnd = (int)(sizeof(h) + h.nPeds*sizeof(NpcPedDyn) + h.nVehs*sizeof(NpcVehDyn));
	if(n < dynEnd) return;
	const uint8 *pedDyn = buf + sizeof(h), *vehDyn = pedDyn + h.nPeds*sizeof(NpcPedDyn);
	int base = dynEnd + StatBytes(pedDyn, h.nPeds, sizeof(NpcPedDyn), offsetof(NpcPedDyn, stat), sizeof(NpcPedStat))
		+ StatBytes(vehDyn, h.nVehs, sizeof(NpcVehDyn), offsetof(NpcVehDyn, stat), sizeof(NpcVehStat));
	if(n < base || (n - base) % (int)sizeof(NpcCrew) || (n - base)/(int)sizeof(NpcCrew) > h.nVehs) return;
	int nCrew = (n - base)/(int)sizeof(NpcCrew);
	if(!guest.guestActive) return;
	// older than one already applied (a list may span packets of one send time: equal is fine)
	if(guest.link.npcSentKnown && (int32)(h.sentMs - guest.link.npcSentLast) < 0) return;
	guest.link.npcSentLast = h.sentMs;
	guest.link.npcSentKnown = true;
	ValidateMirrors();
	uint32 now = NowMs();
	// steady (see remoteAtMs); aged from when it landed, plus the wait for this frame's read
	guest.npcAgeMs = AgeOf(guest.link.npcAge, ArrivedMs(), h.sentMs) + (int32)(now - ArrivedMs());
	for(int i = 0; i < 4; i++) NpcSpecialChar(h, i);	// (the entry names its slot)

	const uint8 *st = buf + dynEnd;
	int waiting = 0, stale = 0;
	for(int i = 0; i < h.nPeds; i++){
		NpcPedDyn d;
		NpcPedStat ps;
		memcpy(&d, pedDyn + i*sizeof(d), sizeof(d));
		bool old = false;
		if(!EntryStat(guest.link.pedStat, d.id, d.stat, st, sizeof(ps), (uint8*)&ps, old)){
			waiting++;
			continue;
		}
		stale += old;
		NpcPed np;
		JoinNpcPed(np, d, ps);
		NpcPedEntry(np, now);
	}
	for(int i = 0; i < h.nVehs; i++){
		NpcVehDyn d;
		NpcVehStat vs;
		memcpy(&d, vehDyn + i*sizeof(d), sizeof(d));
		bool old = false;
		if(!EntryStat(guest.link.vehStat, d.id, d.stat, st, sizeof(vs), (uint8*)&vs, old)){
			waiting++;
			continue;
		}
		stale += old;
		NpcVeh nv;
		JoinNpcVeh(nv, d, vs);
		NpcVehEntry(nv, now, buf + base, nCrew);
	}
	// entries without their static part yet (a lost packet: it comes again within NPC_STAT_FLOOR_MS), or with an older one (applied as it
	// is: its moves go on)
	static uint32 said;
	if((waiting || stale) && CoopEvery(said, 5000))
		printf("[COOP] npc list: %d entries wait for their static part, %d have an older one\n", waiting, stale);
}

// host: describe every ped and vehicle near either player
// during a cutscene the interesting part of the world is where the camera is, not where the players stand
bool cutCenterOn;
CVector cutCenter;

bool
NearCutscene(const CVector &p)
{
	return cutCenterOn && (p - cutCenter).Magnitude2D() < COOP_CUTSCENE_NEAR_M;
}

// host: how far p is from what the guest sees: its player, or the RC car it flies (a mission's site can be 100 m and more from the van the
// players sit in: its peds would never be sent)
float
GuestDist2(const CVector &p)
{
	float d = (p - CVector(remote.x, remote.y, remote.z)).MagnitudeSqr();
	CVector rc;
	if(CoopGuestRcAt(&rc)) d = Min(d, (p - rc).MagnitudeSqr());
	return d;
}

// the vehicles to mirror, nearest to either player first (the packet holds COOP_NPC_MAX_VEHS)
int
NearVehicles(CVehicle **out)
{
	CVector me = FindPlayerCoors();
	COOP_SCRATCH static CVehicle *cand[COOP_POOL_SLOTS];	// not NUMVEHICLES: a raised pool had its upper slots left out
	COOP_SCRATCH static float dist[COOP_POOL_SLOTS];
	int n = 0;
	CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
	for(int i = 0; i < vp->GetSize() && n < COOP_POOL_SLOTS; i++){
		CVehicle *v = vp->GetSlot(i);
		// a script-hidden car stays hidden
		if(!v || IsProxyEntity(v) || !v->bIsVisible || !(v->IsCar() || v->IsBike() || v->IsBoat() || v->IsHeli())) continue;
		float d = (v->GetPosition() - me).MagnitudeSqr();
		if(haveRemote) d = Min(d, GuestDist2(v->GetPosition()));
		// a player's own car always (a warp can take it out of range)
		if(NearCutscene(v->GetPosition()) || v == FindPlayerVehicle()
			|| (host.guestCurVeh >= 0 && v == CPools::GetVehicle(host.guestCurVeh)))
			d = 0.0f;
		else if(d > COOP_VEH_RANGE*COOP_VEH_RANGE) continue;
		cand[n] = v;
		dist[n] = d;
		n++;
	}
	int m = Min(n, COOP_NPC_MAX_VEHS);
	if(n > m){	// always on, at most every 10 s (the peds' twin is the 5 s "host peds" line)
		static uint32 said;
		if(CoopEvery(said, 10000)){
			printf("[COOP] host vehicles: %d in range of the players, the nearest %d listed (cap %d)\n", n, m, COOP_NPC_MAX_VEHS);
		}
	}
	for(int i = 0; i < m; i++){	// partial selection sort: only the first m matter
		int best = i;
		for(int j = i + 1; j < n; j++) if(dist[j] < dist[best]) best = j;
		CVehicle *tv = cand[i];
		cand[i] = cand[best];
		cand[best] = tv;
		float td = dist[i];
		dist[i] = dist[best];
		dist[best] = td;
		out[i] = cand[i];
	}
	return m;
}

// how often an entity goes out (the list is built at 30 Hz): near the guest every time, moving elsewhere 10 Hz, standing still
// 2 Hz -- the guest extrapolates in between and expires a mirror only after 1.5 s of silence. Staggered by id so the
// load stays even. (Everything at 30 Hz would queue up on a home connection's upload.)
static uint32 npcTick;	// SendNpcs calls
int npcListHz = 30;	// how often SendNpcs runs (PostWorld): 60 at the 60 fps setting

static bool
NpcDue(CEntity *e, int id, float nearDist)
{
	uint32 tick = npcTick;
	if(!haveRemote) return true;
	if(GuestDist2(e->GetPosition()) < nearDist*nearDist || NearCutscene(e->GetPosition())) return true;
	if(e == FindPlayerVehicle() || (host.guestCurVeh >= 0 && e == CPools::GetVehicle(host.guestCurVeh))) return true;
	bool moving = (e->IsVehicle() || e->IsPed()) && ((CPhysical*)e)->m_vecMoveSpeed.MagnitudeSqr() > 0.01f*0.01f;
	uint32 every = (moving ? 3 : 15)*(npcListHz/COOP_FPS_LOW);	// 10 Hz moving, 2 Hz still, whatever the list rate
	return (tick + id) % every == 0;
}

// the lists' tables by pool slot, a copy for each guest: behind a pointer like CoopHostTables
static struct ListTables {
	uint16 soundSnap[COOP_POOL_SLOTS], soundHeld[COOP_POOL_SLOTS];	// SnapPedSounds
	uint8 soundSends[COOP_POOL_SLOTS];
	float pedPrio[COOP_POOL_SLOTS], vehPrio[COOP_POOL_SLOTS];	// PacedSelect
	uint32 pedSentAt[COOP_POOL_SLOTS], vehSentAt[COOP_POOL_SLOTS];
} *listTables;
static ListTables&
Tables(void)
{
	if(!listTables) listTables = (ListTables*)calloc(1, sizeof(ListTables));
	return *listTables;
}
static bool pedSoundSnapClear;	// the table set to no line (it starts as zeros, and 0 is a sound)
void
NpcTablesForget(void)
{
	listTables = nil;
	pedSoundSnapClear = false;
}
// how many more lists carry it, so that one lost packet does not lose the line. The receiver says a line once while the lists go on naming it
enum { COOP_PED_LINE_SENDS = 3 };
// the line a ped still has queued from an earlier frame: taken once. A ped the step does not process keeps its line queued (four peds
// sent sound 103 every list for minutes, 8000 audit lines in one host log); the copy says it once anyway (MirrorPed lastSound)
static bool
NewPedLine(int slot, uint16 sound)
{
	if(sound == SOUND_NO_SOUND || sound == Tables().soundHeld[slot]){
		Tables().soundHeld[slot] = sound;
		return false;
	}
	Tables().soundHeld[slot] = sound;
	return true;
}
static void
QueuePedLine(int slot, uint16 sound)
{
	Tables().soundSnap[slot] = sound;
	Tables().soundSends[slot] = COOP_PED_LINE_SENDS;
}
// the line for this list's entry of a ped. again: the receiver takes a repeated one for the same line (else it goes once)
static uint16
TakePedLine(int slot, bool again)
{
	uint16 sound = Tables().soundSnap[slot];
	if(sound == SOUND_NO_SOUND) return sound;
	if(again && Tables().soundSends[slot] > 1) Tables().soundSends[slot]--;
	else Tables().soundSnap[slot] = SOUND_NO_SOUND;
	return sound;
}
void
// host, before the world step: each ped's queued line this frame (CPed::Say sets it, the step's audio processing clears it)
SnapPedSounds(void)
{
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	int n = 0;
	// (0 is a sound id: a never-written slot is no line)
	if(!pedSoundSnapClear){
		for(int i = 0; i < COOP_POOL_SLOTS; i++) Tables().soundSnap[i] = Tables().soundHeld[i] = SOUND_NO_SOUND;
		pedSoundSnapClear = true;
	}
	// guest: the peds it owns only (SendOwned carries their lines to the host's copies, every frame); a mirror's lines are the host's
	if(!isHost){
		for(int i = 0; i < COOP_MIRROR_PEDS; i++){
			MirrorPed *m = &guest.mirrorPeds[i];
			if(m->ped && m->owned && NewPedLine(PedSlot(m->ped), m->ped->m_queuedSound)){
				QueuePedLine(PedSlot(m->ped), m->ped->m_queuedSound);
				n++;
			}
		}
		if(n && coopAudit) printf("[COOP] speech snapshot: %d owned ped(s) with a line queued\n", n);
		return;
	}
	// a line stays until a list carries it: above 30 fps frames pass between lists
	for(int i = 0; i < pp->GetSize() && i < COOP_POOL_SLOTS; i++){
		CPed *p = pp->GetSlot(i);
		if(!p) Tables().soundSnap[i] = Tables().soundHeld[i] = SOUND_NO_SOUND;
		else if(NewPedLine(i, p->m_queuedSound)){
			QueuePedLine(i, p->m_queuedSound);
			n++;
		}
	}
	if(n && coopAudit) printf("[COOP] speech snapshot: %d ped(s) with a line queued\n", n);
}

// the list entry of a ped as this side has it: the host for its list (SendNpcs), the guest for the peds it owns (SendOwned)
void
FillNpcPed(CPed *p, NpcPed &e)
{
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	bool rider = p->bInVehicle && p->m_pMyVehicle && p->m_pMyVehicle->IsTrain();
	e.id = pp->GetIndex(p);
	e.model = WireModelOf(p);
	e.fade = (p->bFadeOut ? NPFADE_OUT : 0) | CoopPedArea(p) << NPFADE_AREA_SHIFT | CoopPedLostPart(p) << NPFADE_PART_SHIFT;
	e.x = p->GetPosition().x;
	e.y = p->GetPosition().y;
	e.z = p->GetPosition().z;
	e.heading = p->m_fRotationCur;
	e.speed = p->m_vecMoveSpeed.Magnitude()*30.0f;
	e.entryBits = p->m_objective == OBJECTIVE_ENTER_CAR_AS_DRIVER ? ENTRY_DRIVER : 0;
	e.targetVeh = ((p->m_nPedState == COOP_PED_SEEK_CAR || p->m_nPedState == COOP_PED_ENTER_CAR || p->m_nPedState == COOP_PED_CARJACK)
		&& p->m_carInObjective) ? CPools::GetVehicleRef(p->m_carInObjective) : -1;
	// the door it works: the copy's door follows the host's (a puppet entry)
	if(e.targetVeh >= 0) for(int i = 0; i < COOP_CAR_DOORS; i++) if(doorMap[i].comp == p->m_vehDoor) e.entryBits |= (i + 1) << ENTRY_DOOR_SHIFT;
	ReadPedAnims(p, e);
	{	// what is in the ped's hand, and is it firing right now
		CWeapon *w = p->GetWeapon();
		bool ranged = CWeaponInfo::GetWeaponInfo(w->m_eWeaponType)->m_eWeaponFire != WEAPON_FIRE_MELEE;
		// melee ones too: the copy holds the hammer or bat, and its swing is that weapon's anim (VC)
		e.weapon = w->m_eWeaponType != COOP_WEAPON_UNARMED ? w->m_eWeaponType : 0;
		if(ranged && e.weapon && w->m_eWeaponState == WEAPONSTATE_FIRING) e.flags |= NPF_FIRING;
	}
	if(p->m_pFire) e.flags |= NPF_BURNING;
	if(p->bRenderScorched) e.flags |= NPF_SCORCHED;
	if(rider) e.flags |= NPF_RIDER;
	if(p->bPedIsBleeding) e.flags |= NPF_BLEEDING;
	if(CoopPedGameBit(p)) e.entryBits |= ENTRY_GAME;
	if(p->bDontDragMeOutCar) e.flags |= NPF_NODRAG;
	// what it queued to say this frame, taken before the world step (the step consumes it; the list goes out after)
	// (a guest without COOP_FEAT_LINES_AGAIN tells a repeat on foot too, by MirrorPed.lastSound)
	e.sound = isHost || pedSoundSnapClear ? TakePedLine(PedSlot(p), isHost || (WireCommon() & COOP_FEAT_LINES_AGAIN)) : (uint16)SOUND_NO_SOUND;
	if(coopAudit && e.sound != SOUND_NO_SOUND) printf("[COOP] ped %d says %d (sent)\n", e.id, e.sound);
	e.moveState = p->m_nMoveState;
	// no move state (a gang member walking or running while it shoots, PED_ATTACK), or stopped while its run still carries it (a worker
	// reaching the RC: still, but 1.5 m more on the run's root motion, so the copy would idle and slide there): the gait it is
	// drawn with. Not for every ped: the drawn gait lags the move state by the engine's blend (up to a second), and walks started late here
	if((e.moveState == COOP_MOVE_NONE || (e.moveState == COOP_MOVE_STILL && e.speed > 0.6f)) && p->m_rwObject && !p->DyingOrDead()){
		float best = 0.3f;
		for(int g = 0; g < 4; g++)
			if(CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(p->GetClump(), gaitAnims[g])) if(a->blendAmount > best){
			best = a->blendAmount;
			e.moveState = CoopMoveOfGait(g);
		}
	}
	// the speed its walk/run/sprint plays at (see NpmSpeedCode): the copy's legs keep the host ped's cadence
	int gaitGroup = -1;
	if(p->m_rwObject && !p->DyingOrDead()){
		CAnimBlendAssociation *best = nil;
		for(int g = 1; g < 4; g++)
			if(CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(p->GetClump(), gaitAnims[g]))
				if(a->blendAmount > 0.3f && (!best || a->blendAmount > best->blendAmount)) best = a;
		if(best) e.moveState |= NpmSpeedCode(best->speed) << NPM_SPEED_SHIFT;
		gaitGroup = best ? GameAssocGroup(best) : -1;
		// VC: a group known per association and holding that gait (III keeps none: the ped's group)
		if(best && !GameGroupHasAnim(gaitGroup, best->animId)) gaitGroup = -1;
	}
	// the walk style: the group the gait it is drawn with came from. Its m_animGroup can differ from it (a jogger's arms-up jog drawn
	// from another group than the one the ped names), and the copy, made from that group, ran with its arms down
	e.animGroup = gaitGroup >= 0 ? gaitGroup : p->m_leader && p->m_leader->IsPlayer() ? COOP_ANIMGRP_PLAYER : p->m_animGroup;
	e.aimYaw = p->m_fRotationCur;
	if((e.flags & NPF_FIRING) && p->m_pPointGunAt){	// shooting at something: the mirror's gun points there too (the tracer went along its heading)
		CVector t = p->m_pPointGunAt->GetPosition();
		e.aimYaw = CGeneral::GetRadianAngleBetweenPoints(t.x, t.y, p->GetPosition().x, p->GetPosition().y);
	}
	// seated (an owned ped's seat on the guest: the host seats or unseats its copy; the host's own list never carries seated peds)
	if(p->bInVehicle && p->m_pMyVehicle && !rider) e.flags |= NPF_SEATED;
	// (the guest's snapshot holds its owned peds' lines only: SendOwned carries them, the host's copy says them)
	e.health = (uint8)Clamp(p->m_fHealth, 0.0f, 255.0f);
	CoopHost::OwnedEnt *o = isHost ? FindOwnedPed(p) : nil;
	e.owner = isHost ? (o ? 1 : 0) : 1;
	// never granted (a mission ped, a player's), or not before he lands: the guest does not ask
	if(isHost && !o){
		int why = OwnRefusal(e.id, false);
		if(why == OWN_MISSION_ENTITY || why == OWN_PLAYER_SIDE || why == OWN_ON_ROPE) e.owner = 2;
	}
	e.ownerSeq = o ? o->seq : 0;
}

void
FillNpcVeh(CVehicle *v, NpcVeh &e)
{
	CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
	CMatrix &m = v->GetMatrix();
	e.id = vp->GetIndex(v);
	e.model = v->GetModelIndex();
	e.fade = v->bFadeOut | CoopVehClass(v) << NVFADE_CLASS_SHIFT;	// bits 1-3: its kind, for a stand-in where the model is missing
	e.extras[0] = v->m_aExtras[0];
	e.extras[1] = v->m_aExtras[1];
	e.horn = Min((int)v->m_nCarHornTimer, 255);
	e.hornHeld = v->m_nCarHornTimer > 0 && v->GetStatus() == STATUS_PLAYER;	// a player's horn (the host's, or the guest's own car)
	ReadDoors(v, e.door);
	e.occOwned = 0;
	for(int k = 0; k < COOP_ENTRY_SEATS; k++){
		CPed *o = k == 0 ? v->pDriver : v->pPassengers[k - 1];
		if(o && o == proxy) o = nil;	// the guest's own avatar: the guest seats itself, mirroring it would show it twice
		if(o && isHost && FindOwnedPed(o)) e.occOwned |= 1 << k;
		if(o && CoopLeavesDoorOpen(o)) e.occOwned |= 1 << (OCC_LEAVES_OPEN_SHIFT + k);
		e.occ[k] = o ? WireModelOf(o) : -1;
		e.occId[k] = o ? CPools::GetPedRef(o) : -1;
		e.occState[k] = o ? (o->m_nPedState & OCC_STATE_MASK) | (CoopOccShielded(o) ? OCC_SHIELD : 0) : 0;
	}
	e.colours = v->m_currentColour1 | v->m_currentColour2 << 8;
	memcpy(e.turn, &v->m_vecTurnSpeed, 12);
	e.steer = (int8)Clamp(v->m_fSteerAngle*100.0f, -127.0f, 127.0f);
	e.radio = v->m_nRadioStation;
	e.mission = v->AutoPilot.m_nCarMission;
	e.health = (uint8)Clamp(v->m_fHealth/4.0f, 0.0f, 255.0f);
	e.vfire = v->m_pCarFire != nil;
	e.style = v->AutoPilot.m_nDrivingStyle;
	e.cruise = v->AutoPilot.m_nCruiseSpeed;
	e.lock = v->m_nDoorLock;
	bool guestIn = host.guestCurVeh >= 0 && v == CPools::GetVehicle(host.guestCurVeh);
	bool hostIn = FindPlayerVehicle() == v;
	e.vflags = (v->bEngineOn ? NVF_ENGINE : 0) | (v->m_nAlarmState > 0 ? NVF_ALARM : 0) | (guestIn
		&& (host.guestCurSeat != 0 || !hostIn) ? NVF_GUNNER : 0) | (hostIn && v->pDriver == FindPlayerPed() ? NVF_HOSTDRIVES : 0) | (guestIn
		&& host.guestCarWarpAt
		&& (int32)(NowMs() - host.guestCarWarpAt) < 2000 ? NVF_WARPED : 0) | (v->GetStatus() == STATUS_WRECKED ? NVF_WRECKED : 0)
			| (ScriptDrivesGuestCar(v) ? NVF_SCRIPT : 0) | (CoopVehGameBit(v) ? NVF_GAME : 0);
	e.gunLR = e.gunUD = 0;
	e.cannonOn = 0;
	if(v->IsBike()) COOP_SET_BIKE_LEAN(e, CoopBikeLeanAngle(v));
	if(CoopHeliModel(v->GetModelIndex())) FillHeli(e, v);
	if(v->IsCar()){	// turret / cannon angles; a fire truck's spray is on while its cannon has live segments
		CAutomobile *a = (CAutomobile*)v;
		COOP_SET_TURRET_LR(e, a->m_fCarGunLR);
		COOP_SET_TURRET_UD(e, a->m_fCarGunUD);
		// a car without a gun: the two fields carry how far its bonnet and boot stand open (a script's popped boot, a lid flapping at
		// speed)
		if(!CarHasGun(v)){
			e.gunLR = a->IsDoorMissing(DOOR_BONNET) ? 0 : COOP_DOOR_RATIO_WIRE(Clamp(DoorRatio(a, DOOR_BONNET), 0.0f, 1.0f));
			e.gunUD = a->IsDoorMissing(DOOR_BOOT) ? 0 : COOP_DOOR_RATIO_WIRE(Clamp(DoorRatio(a, DOOR_BOOT), 0.0f, 1.0f));
		}
		if(FireTruckSprays(v)) e.cannonOn = 1;
	}
	PackMatrix9(e.mat, m);
	e.x = m.GetPosition().x;
	e.y = m.GetPosition().y;
	e.z = m.GetPosition().z;
	memcpy(e.sp, &v->m_vecMoveSpeed, 12);
	CoopHost::OwnedEnt *o = isHost ? FindOwnedVeh(v) : nil;
	e.owner = isHost ? (o ? 1 : 0) : 1;
	if(isHost && !o){
		int why = OwnRefusal(e.id, true);
		if(why == OWN_MISSION_ENTITY || why == OWN_PLAYER_SIDE) e.owner = 2;
	}
	e.ownerSeq = o ? o->seq : 0;
}

// host: a car's crew entry (NpcCrew): its seats past the entry's four and the lines its seated peds queued; false when it has neither
static bool
FillNpcCrew(CVehicle *v, NpcCrew &c)
{
	memset(&c, 0, sizeof(c));
	c.id = CPools::GetVehiclePool()->GetIndex(v);
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	bool any = false;
	for(int k = 0; k < COOP_VEH_SEATS; k++){
		CPed *o = k == 0 ? v->pDriver : v->pPassengers[k - 1];
		if(o && o == proxy) o = nil;	// the guest's own avatar: the guest seats itself (FillNpcVeh)
		c.sound[k] = SOUND_NO_SOUND;
		// the line it queued since the last list that carried this car (SnapPedSounds); a ped on foot goes in its own entry
		if(o && !o->IsPlayer()){
			c.sound[k] = TakePedLine(PedSlot(o), (WireCommon() & COOP_FEAT_LINES_AGAIN) != 0);
			if(c.sound[k] != SOUND_NO_SOUND){
				any = true;
				if(coopAudit) printf("[COOP] seated ped %d says %d (sent with car %d)\n", CPools::GetPedRef(o), c.sound[k], c.id);
			}
		}
		if(k < COOP_ENTRY_SEATS) continue;
		c.occ[k - COOP_ENTRY_SEATS] = o ? WireModelOf(o) : -1;
		c.occId[k - COOP_ENTRY_SEATS] = o ? CPools::GetPedRef(o) : -1;
		c.occState[k - COOP_ENTRY_SEATS] = o ? (o->m_nPedState & OCC_STATE_MASK) | (CoopOccShielded(o) ? OCC_SHIELD : 0) : 0;
		if(o && FindOwnedPed(o)) c.occOwned |= 1 << (k - COOP_ENTRY_SEATS);
		if(o && CoopLeavesDoorOpen(o)) c.leaveOpen |= 1 << (k - COOP_ENTRY_SEATS);
		if(o) any = true;
	}
	return any;
}

// the vehicles of one NPC packet and their crew entries always fit: the room test in SendNpcs shrinks only the peds
static_assert(sizeof(NpcHeader) + COOP_NPC_VEHS_PER_PACKET*(sizeof(NpcVehDyn) + sizeof(NpcVehStat) + sizeof(NpcCrew)) <= COOP_MAX_PACKET,
	"a full vehicle part of an NPC packet must fit one packet");

// host: whether a listable ped goes out in this list: its state or animations changed since the last (then at once), else at its rate
// a ped's animations, state and gait in one word: a change goes out at once
static uint32
PedSig(CPed *p)
{
	NpcPed probe;
	ReadPedAnims(p, probe);
	return (uint16)probe.animA | (uint32)(uint16)probe.animB << 16 ^ (uint32)p->m_nPedState << 8
		^ ((uint32)p->m_nMoveState << 28) ^ (p->m_vecMoveSpeed.MagnitudeSqr() > 0.01f*0.01f ? 1u : 0u);
}

static bool
PedChangedSinceList(CPed *p, CPool<CPed,CPlayerPed> *pp)
{
	uint32 *pedSig = HostTables().pedSig;
	uint32 sig = PedSig(p);
	int idx = PedSlot(p);	// the slot (GetIndex is slot << 8 | id)
	bool changed = pedSig[idx] != sig;
	if(!changed && !NpcDue(p, pp->GetIndex(p), 40.0f)) return false;
	pedSig[idx] = sig;
	return true;
}

// host: whether a ped goes in the list at all (in range of either player, drawn, on foot or on a train); forGuest: in the guest's range
static bool
ListablePed(CPed *p, const CVector &me, bool &forGuest)
{
	float r2 = COOP_NPC_RANGE*COOP_NPC_RANGE;
	// trains are each game's own: a rider is sent as a ped and put on the guest's copy
	bool rider = p->bInVehicle && p->m_pMyVehicle && p->m_pMyVehicle->IsTrain();
	// no model or hidden: a cutscene/script hides it
	if(p->IsPlayer() || p == proxy || (p->bInVehicle && !rider) || !p->m_rwObject || !p->bIsVisible) return false;
	forGuest = (haveRemote && GuestDist2(p->GetPosition()) < r2) || NearCutscene(p->GetPosition());
	return forGuest || (p->GetPosition() - me).MagnitudeSqr() <= r2;
}

// host: the peds to list into peds, the guest's surroundings first, the host's with what room is left; returns how many, nearGuest how
// many of them are for the guest (written)
static int
CollectNpcPeds(NpcPed *peds, const CVector &me, int &nearGuest)
{
	int np = 0;
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	// the guest is the one who sees these: its surroundings first, the host's only with what room is left
	// (the other guests' avatars before both: a player is never the one left out)
	int most = COOP_NPC_MAX_PEDS;
	for(int pass = 0; pass < 3; pass++){
	if(pass == 1) most = Min(np + COOP_NPC_MAX_OTHERS, COOP_NPC_MAX_PEDS);
	for(int i = 0; i < pp->GetSize() && np < most; i++){
		CPed *p = pp->GetSlot(i);
		bool forGuest;
		if(!p || !ListablePed(p, me, forGuest)) continue;
		if((CoopMultiIsProxy(p) ? 0 : forGuest ? 1 : 2) != pass) continue;
		// a ped whose state or animations changed goes out now, whatever its rate (standing peds are listed at 2 Hz: an idle variation, a
		// punch or a fall arrived up to 500 ms late)
		if(!PedChangedSinceList(p, pp)) continue;
		if(forGuest) nearGuest++;
		NpcPed &e = peds[np++];
		FillNpcPed(p, e);
	}
	}
	return np;
}

// host, every 5 s: what the guest's surroundings get in the ped list, and why a mission ped by the guest is left out (always on)
static void
SayPedListing(int np, int nearGuest)
{
	float r2 = COOP_NPC_RANGE*COOP_NPC_RANGE;
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	static uint32 lastSaid;
	if(CoopEvery(lastSaid, 5000)){
		int total = 0, nearG = 0;
		ForEachPed([&](CPed *p){
			if(p->IsPlayer() || p == proxy) return;
			total++;
			if(haveRemote && GuestDist2(p->GetPosition()) < r2) nearG++;
		});
		printf("[COOP] host peds: %d in all, %d within 90 m of the guest, %d sent this list (%d for the guest, cap %d)\n",
			total, nearG, np, nearGuest, COOP_NPC_MAX_PEDS);
		// a mission ped by the guest the list leaves out: why
		ForEachPed([&](CPed *p){
			if(p->IsPlayer() || p == proxy || p->CharCreatedBy != MISSION_CHAR || !haveRemote
				|| GuestDist2(p->GetPosition()) >= r2)
				return;
			if(p->bInVehicle || !p->m_rwObject || !p->bIsVisible)
				printf("[COOP] mission ped %d by the guest not listed: in car %d, model drawn %d, visible %d\n",
					pp->GetIndex(p), p->bInVehicle, p->m_rwObject != nil, p->bIsVisible);
		});
	}
}

// host: the special-character slots of an NPC packet: first those its peds wear (a mirror made before its slot's name arrived would
// have no model), then going round all 21, 4 an entry list
static void
FillSpecialSlots(NpcHeader &h, const NpcPed *peds)
{
	// a cursor round the slots: any start will do
	static int specialRot;
	const int nSlots = COOP_SPECIAL_SLOTS;
	int pedSlots[COOP_NPC_PEDS_PER_PACKET], pick[4];
	for(int k = 0; k < h.nPeds && k < COOP_NPC_PEDS_PER_PACKET; k++) pedSlots[k] = peds[k].model - COOP_MODEL_SPECIAL01;
	CoopSpecialPick(pedSlots, Min((int)h.nPeds, (int)COOP_NPC_PEDS_PER_PACKET), nSlots, specialRot, pick);
	for(int k = 0; k < 4; k++){
		int slot = pick[k];
		const char *nm = CModelInfo::GetModelInfo(COOP_MODEL_SPECIAL01 + slot)->GetModelName();
		size_t l = Min(strlen(nm), sizeof(h.special[k].name) - 1);
		h.special[k].slot = slot;
		memcpy(h.special[k].name, nm, l);
		h.special[k].name[l] = 0;
	}
}

// ---------------------------------------------------------------- the send budget (PaceScale): a congested link gets a smaller list
// On a clear link the list goes as NpcDue says. Cut, it gets that share of what it sent on a clear link (listBps): the players' cars, the
// cutscene's and whatever waited PACE_WAIT_MS go whatever they cost; the rest by priority, which grows each list by the entity's rate
// (every list within 40 m of the guest for peds and 60 m for cars, else 10 Hz moving and 2 Hz still, an animation change at once) until it
// is sent: a far one waits longer, none waits forever
#define PACE_WAIT_MS 1000	// the guest expires a mirror after 1.5 s of silence
static float listBps;	// what the list sent a second on a clear link (raw bytes, a slow mean)
struct PaceCand {
	CEntity *e;
	float key;	// the order among the rest: the priority, near the guest four times, in its range twice
	int cost;	// its bytes in the list
	bool must, forGuest;	// goes whatever the budget; in the guest's range
	uint32 sig;	// a ped's PedSig, kept once it is sent
};
COOP_SCRATCH static PaceCand paceCand[2*COOP_POOL_SLOTS];	// PacedSelect's candidates

// host: an entry's static part goes when it changed, in the lists of the NPC_STAT_HEAL_MS after (a lost packet), and NPC_STAT_FLOOR_MS after
// it last went (a late joiner, a loss past that)
#define NPC_STAT_HEAL_MS 300
#define NPC_STAT_FLOOR_MS 500

// host: whether this entity's static part (bytes) goes with its dynamic part in this list; returns the dynamic part's stat byte
static uint8
StatDecide(NpcStatSent *sent, int32 id, const void *bytes, int size, uint32 now)
{
	NpcStatSent &s = sent[(id >> 8) & (COOP_POOL_SLOTS - 1)];
	bool fresh = !s.have || s.id != id;
	if(fresh || memcmp(s.bytes, bytes, size)){
		s.seq = (uint8)((s.seq + 1) & NPC_STAT_SEQ_MASK);
		s.changedAt = now;
		s.id = id;
		s.have = true;
		memcpy(s.bytes, bytes, size);
	}
	bool send = CoopWithin(now, s.changedAt, NPC_STAT_HEAL_MS) || !CoopWithin(now, s.sentAt, NPC_STAT_FLOOR_MS);
	if(send) s.sentAt = now;
	return s.seq | (send ? NPC_STAT_FOLLOWS : 0);
}

// host, pacing: whether its static part will likely go too (a change not seen yet aside)
static bool
StatLikely(const NpcStatSent *sent, int32 id, uint32 now)
{
	const NpcStatSent &s = sent[(id >> 8) & (COOP_POOL_SLOTS - 1)];
	return !s.have || s.id != id || CoopWithin(now, s.changedAt, NPC_STAT_HEAL_MS) || !CoopWithin(now, s.sentAt, NPC_STAT_FLOOR_MS);
}

// how much an entity's priority grows a list: 1 where NpcDue sends it every list, else its share of the lists
static float
PaceGain(CEntity *e, float nearDist, bool &near)
{
	near = !haveRemote || GuestDist2(e->GetPosition()) < nearDist*nearDist || NearCutscene(e->GetPosition());
	if(near) return 1.0f;
	bool moving = (e->IsVehicle() || e->IsPed()) && ((CPhysical*)e)->m_vecMoveSpeed.MagnitudeSqr() > 0.01f*0.01f;
	return 1.0f/((moving ? 3 : 15)*(npcListHz/COOP_FPS_LOW));
}

// the paced list: which peds and cars go (into peds and vehs, as SendNpcs fills them), within budget bytes; returns the ped count
static int
PacedSelect(NpcPed *peds, CVehicle **near, int nn, CVehicle **vehOut, int &nv, int &nearGuest, int budget)
{
	PaceCand *cand = paceCand;
	int nc = 0, due = 0;
	uint32 now = NowMs();
	CVector me = FindPlayerCoors();
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	for(int i = 0; i < pp->GetSize(); i++){
		CPed *p = pp->GetSlot(i);
		bool forGuest, nearP;
		if(!p || !ListablePed(p, me, forGuest)) continue;
		int slot = PedSlot(p);
		uint32 sig = PedSig(p);
		Tables().pedPrio[slot] += PaceGain(p, 40.0f, nearP) + (sig != HostTables().pedSig[slot] ? 1.0f : 0.0f);
		bool waited = !CoopWithin(now, Tables().pedSentAt[slot], PACE_WAIT_MS);
		if(Tables().pedPrio[slot] < 1.0f && !waited) continue;
		PaceCand &c = cand[nc++];
		c.e = p;
		c.key = Tables().pedPrio[slot]*(nearP ? 4.0f : forGuest ? 2.0f : 1.0f);
		c.cost = sizeof(NpcPedDyn) + (StatLikely(HostTables().pedStat, pp->GetIndex(p), now) ? sizeof(NpcPedStat) : 0);
		c.must = waited || NearCutscene(p->GetPosition());
		if(CoopMultiIsProxy(p)){	// another player goes before everything else
			c.must = true;
			c.key += 1000000.0f;
		}
		c.forGuest = forGuest;
		c.sig = sig;
	}
	CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
	for(int i = 0; i < nn; i++){
		CVehicle *v = near[i];
		bool nearV;
		int slot = vp->GetIndex(v) >> 8;
		Tables().vehPrio[slot] += PaceGain(v, 60.0f, nearV);
		bool player = v == FindPlayerVehicle() || (host.guestCurVeh >= 0 && v == CPools::GetVehicle(host.guestCurVeh));
		bool waited = !CoopWithin(now, Tables().vehSentAt[slot], PACE_WAIT_MS);
		if(Tables().vehPrio[slot] < 1.0f && !waited && !player) continue;
		PaceCand &c = cand[nc++];
		c.e = v;
		c.key = Tables().vehPrio[slot]*(nearV ? 4.0f : 1.0f);
		c.cost = sizeof(NpcVehDyn) + (StatLikely(HostTables().vehStat, vp->GetIndex(v), now) ? sizeof(NpcVehStat) : 0);
		c.must = player || waited || NearCutscene(v->GetPosition());
		c.forGuest = true;
		c.sig = 0;
	}
	due = nc;
	std::sort(cand, cand + nc, [](const PaceCand &a, const PaceCand &b){ return a.must != b.must ? a.must : a.key > b.key; });
	int np = 0, used = 0, left = 0;
	nv = 0;
	for(int i = 0; i < nc; i++){
		PaceCand &c = cand[i];
		bool ped = c.e->IsPed();
		if((ped ? np >= COOP_NPC_MAX_PEDS : nv >= COOP_NPC_MAX_VEHS) || (!c.must && used + c.cost > budget)){
			left++;
			continue;
		}
		used += c.cost;
		if(ped){
			CPed *p = (CPed*)c.e;
			int slot = PedSlot(p);
			HostTables().pedSig[slot] = c.sig;
			Tables().pedPrio[slot] = 0.0f;
			Tables().pedSentAt[slot] = now;
			if(c.forGuest) nearGuest++;
			FillNpcPed(p, peds[np++]);
		}else{
			int slot = vp->GetIndex((CVehicle*)c.e) >> 8;
			Tables().vehPrio[slot] = 0.0f;
			Tables().vehSentAt[slot] = now;
			vehOut[nv++] = (CVehicle*)c.e;
		}
	}
	static uint32 said;	// always on while paced, at most every 5 s
	if(CoopEvery(said, 5000))
		printf("[COOP] host list paced: budget %d bytes a list (%.0f %% of %.0f B/s), %d of %d due sent (%d bytes), %d wait\n",
			budget, (double)(PaceScale()*100.0f), (double)listBps, due - left, due, used, left);
	return np;
}

// SendNpcs: the list being sent, each entry in its two parts
static NpcPedDyn listPedDyn[COOP_NPC_MAX_PEDS];
static NpcPedStat listPedStat[COOP_NPC_MAX_PEDS];
static NpcVehDyn listVehDyn[COOP_NPC_MAX_VEHS];
static NpcVehStat listVehStat[COOP_NPC_MAX_VEHS];
static uint8 npcOut[2*COOP_MAX_PACKET];	// a part as built: over COOP_MAX_PACKET until it is cut

// one NPC packet in out: the head, the dynamic parts of h.nPeds peds and h.nVehs cars, the static parts of those that send theirs (peds'
// first), then the crew of each car that has one; its length
static int
NpcPart(uint8 *out, NpcHeader &h, int pi, int vi, const NpcCrew *crews, const bool *hasCrew)
{
	int len = sizeof(h);
	memcpy(out, &h, sizeof(h));
	memcpy(out + len, listPedDyn + pi, h.nPeds*sizeof(NpcPedDyn));
	len += h.nPeds*sizeof(NpcPedDyn);
	memcpy(out + len, listVehDyn + vi, h.nVehs*sizeof(NpcVehDyn));
	len += h.nVehs*sizeof(NpcVehDyn);
	for(int k = pi; k < pi + h.nPeds; k++) if(listPedDyn[k].stat & NPC_STAT_FOLLOWS){
		memcpy(out + len, &listPedStat[k], sizeof(NpcPedStat));
		len += sizeof(NpcPedStat);
	}
	for(int k = vi; k < vi + h.nVehs; k++) if(listVehDyn[k].stat & NPC_STAT_FOLLOWS){
		memcpy(out + len, &listVehStat[k], sizeof(NpcVehStat));
		len += sizeof(NpcVehStat);
	}
	for(int k = vi; k < vi + h.nVehs; k++) if(hasCrew[k]){
		memcpy(out + len, &crews[k], sizeof(NpcCrew));
		len += sizeof(NpcCrew);
	}
	return len;
}

void
SendNpcs(void)
{
	if(!HavePeer() || !FindPlayerPed()) return;
	npcTick++;
	static NpcPed peds[COOP_NPC_MAX_PEDS];
	// each listed car's seats 4-8 and seated lines, when it has any
	static NpcCrew crews[COOP_NPC_MAX_VEHS];
	static bool hasCrew[COOP_NPC_MAX_VEHS];
	int nv = 0;
	CVector me = FindPlayerCoors();
	int nearGuest = 0, np;
	CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
	CVehicle *near[COOP_NPC_MAX_VEHS], *chosen[COOP_NPC_MAX_VEHS];
	int nn = NearVehicles(near), nc = 0;
	// a congested link: the budget's share of the clear link's rate, by priority (none known yet: the list as it is)
	bool paced = PaceScale() < 1.0f && listBps > 0.0f;
	if(paced)
		np = PacedSelect(peds, near, nn, chosen, nc, nearGuest, (int)(PaceScale()*listBps/npcListHz));
	else{
		np = CollectNpcPeds(peds, me, nearGuest);
		for(int i = 0; i < nn; i++)
			if(NpcDue(near[i], vp->GetIndex(near[i]), 60.0f)) chosen[nc++] = near[i];
		uint32 now = NowMs();	// what went when (the paced list's wait)
		for(int i = 0; i < np; i++) Tables().pedSentAt[PedSlot(CPools::GetPed(peds[i].id))] = now;
		for(int i = 0; i < nc; i++) Tables().vehSentAt[vp->GetIndex(chosen[i]) >> 8] = now;
	}
	SayPedListing(np, nearGuest);	// every 5 s: what the guest's surroundings get (always on)
	uint32 now = NowMs();
	int bytes = 0;
	for(int i = 0; i < np; i++){
		SplitNpcPed(peds[i], listPedDyn[i], listPedStat[i]);
		listPedDyn[i].stat = StatDecide(HostTables().pedStat, peds[i].id, &listPedStat[i], sizeof(NpcPedStat), now);
		bytes += sizeof(NpcPedDyn) + (listPedDyn[i].stat & NPC_STAT_FOLLOWS ? sizeof(NpcPedStat) : 0);
	}
	for(int i = 0; i < nc; i++){
		CVehicle *v = chosen[i];
		hasCrew[nv] = FillNpcCrew(v, crews[nv]);
		NpcVeh e;
		FillNpcVeh(v, e);
		SplitNpcVeh(e, listVehDyn[nv], listVehStat[nv]);
		listVehDyn[nv].stat = StatDecide(HostTables().vehStat, e.id, &listVehStat[nv], sizeof(NpcVehStat), now);
		bytes += sizeof(NpcVehDyn) + (listVehDyn[nv].stat & NPC_STAT_FOLLOWS ? sizeof(NpcVehStat) : 0);
		nv++;
	}
	if(!paced){	// the clear link's rate, raw (the budget's base)
		float bps = (float)bytes*npcListHz;
		listBps = listBps > 0.0f ? listBps*0.98f + bps*0.02f : bps;
	}
	uint8 *out = npcOut;
	for(int pi = 0, vi = 0; pi < np || vi < nv;){
		NpcHeader h;
		memset(&h, 0, sizeof(h));
		WireHead(h.head, COOP_NPC_MAGIC);
		h.sentMs = NowMs();
		h.nPeds = Min(np - pi, COOP_NPC_PEDS_PER_PACKET);
		h.nVehs = Min(nv - vi, COOP_NPC_VEHS_PER_PACKET);
		// a crew entry or a static part takes a ped's room (the rest go in the next packet)
		while(h.nPeds > 0 && NpcPart(out, h, pi, vi, crews, hasCrew) > COOP_MAX_PACKET) h.nPeds--;
		// one datagram of the wire limit: fewer peds first, then fewer cars (with their crews), at least one entry a packet
		FillSpecialSlots(h, peds + pi);
		int len = NpcPart(out, h, pi, vi, crews, hasCrew);
		if(PackedLength(out, len) > WireLimit()){
			bool trimPeds = h.nPeds > 0;
			int most = trimPeds ? h.nPeds : h.nVehs;
			int fits = 0, over = most;	// fits: known to fit; over: known not to
			while(over - fits > 1){
				int mid = (fits + over)/2;
				(trimPeds ? h.nPeds : h.nVehs) = mid;
				if(PackedLength(out, NpcPart(out, h, pi, vi, crews, hasCrew)) <= WireLimit())
					fits = mid;
				else
					over = mid;
			}
			if(trimPeds) h.nPeds = fits;
			else h.nVehs = fits;
			// no ped fits beside the cars: the cars go alone (trimmed in the next round), else the one ped
			if(trimPeds && !fits && h.nVehs) h.nVehs = Min(h.nVehs, 1), h.nPeds = 0;
			if(!h.nPeds && !h.nVehs) (pi < np ? h.nPeds : h.nVehs) = 1;
			FillSpecialSlots(h, peds + pi);	// the special slots of the peds it now carries
			len = NpcPart(out, h, pi, vi, crews, hasCrew);
		}
		Out(out, len);
		pi += h.nPeds;
		vi += h.nVehs;
	}
}
