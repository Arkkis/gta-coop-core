// Test hooks about peds and the avatar: spawning, animations, entering and leaving cars, aiming and shots.
// A test build only (coop_test.h).
#include "coop_internal.h"
#include "coop_test_access.h"
#include "cooptest_internal.h"

namespace CoopTest {

bool
Hook_COOP_PICKLISTSTOP(void)
{
	// test only (guest)
	if(getenv("COOP_PICKLISTSTOP") && !isHost && guest.guestActive && frames >= EnvFrame("COOP_PICKLISTSTOP") && testPickShown
		&& !testHoldPickLists){
		testHoldPickLists = true;
		printf("[COOP] test: the host's pickup lists are held from here\n");
	}
	return false;
}

bool
Hook_OwnWorldSettled(void)
{
	if(!guest.guestActive && !localSettled && FindPlayerPed() && !CCutsceneMgr::IsRunning() && TheCamera.GetScreenFadeStatus() == FADE_0
		&& (introSkipped || !getenv("COOP_SKIPINTRO") || frames > 450)){
		localSettled = true;	// its own world is in play: placements and "+N" timing may start (a link before this counts from here)
		if(enteredFrame >= 0) enteredFrame = Max(enteredFrame, frames);
		printf("[COOP] test: own world settled at frame %d (intro skipped %d, playing intro %d)\n",
			frames, (int)introSkipped, (int)CGame::playingIntro);
	}else if(!localSettled && frames > 0 && frames % 600 == 0){	// what holds it
		// the dropped intro's fade-out held for good: nothing of the intro is left to fade back in
		if(introSkipped && !CCutsceneMgr::IsRunning() && TheCamera.GetScreenFadeStatus() == FADE_2){
			printf("[COOP] test: the skipped intro left the screen faded out: faded in\n");
			TheCamera.Fade(0.5f, FADE_IN);
		}
		printf("[COOP] test: own world not settled at frame %d: player %d, cutscene %d, fade %d, intro skipped %d, playing intro %d\n",
			frames, FindPlayerPed() != nil, (int)CCutsceneMgr::IsRunning(), (int)TheCamera.GetScreenFadeStatus(), (int)introSkipped,
			(int)CGame::playingIntro);
	}
	return false;
}

bool
Hook_COOP_DIEBEFOREENTER(void)
{
	// test only: the guest is shot dead in its own world just before it joins
	// the skipped intro left it invulnerable
	// (VC's dropped intro leaves the player seated: damage alone does not reach a seated player)
	{
		static bool died;
		if(getenv("COOP_DIEBEFOREENTER") && !TestHost() && localSettled && !guest.guestActive && !died && FindPlayerPed()){
			died = true;
			CPlayerPed *me = FindPlayerPed();
			me->m_bCanBeDamaged = true;
			me->bBulletProof = false;
			if(me->bInVehicle) me->SetDead(); else me->InflictDamage(nil, COOP_WEAPON_COLT45, 1000.0f, PEDPIECE_TORSO, 0);
			printf("[COOP] test: guest shot dead before entering, state %d\n", FindPlayerPed()->m_nPedState);
		}
	}
	return false;
}

bool
Hook_COOP_KNOCKAVATAR(void)
{
	// test only: the engine knocks the avatar down here; 3 s on, is it still lying?
	if(getenv("COOP_KNOCKAVATAR") && proxy && proxy->m_rwObject
		&& (frames == EnvFrame("COOP_KNOCKAVATAR") || frames == EnvFrame("COOP_KNOCKAVATAR") + 90)){
		if(frames == EnvFrame("COOP_KNOCKAVATAR")){
			proxy->SetFall(1000, COOP_ANIM_HIGHIMPACT_FRONT, false);
			printf("[COOP] test: avatar knocked down (state %d)\n", proxy->m_nPedState);
		}
		else{
			CAnimBlendAssociation *k = RpAnimBlendClumpGetAssociation(proxy->GetClump(), COOP_ANIM_HIGHIMPACT_FRONT);
			printf("[COOP] test: avatar 3 s after the knock-down: fall anim blend %.2f\n", k ? k->blendAmount : 0.0f);
		}
	}
	return false;
}

bool
Hook_COOP_AVATARLEANLOG(void)
{
	// test only: the avatar at the wheel leans into turns / looks back reversing
	if(getenv("COOP_AVATARLEANLOG") && proxy && proxy->bInVehicle && proxy->m_pMyVehicle && proxy->m_pMyVehicle->pDriver == proxy){
		static uint32 lastAL;
		if(CoopEvery(lastAL, 500)){
			CAnimBlendAssociation *l = RpAnimBlendClumpGetAssociation(proxy->GetClump(), COOP_ANIM_CAR_DRIVE_LEFT),
				*r = RpAnimBlendClumpGetAssociation(proxy->GetClump(), COOP_ANIM_CAR_DRIVE_RIGHT),
				*b = RpAnimBlendClumpGetAssociation(proxy->GetClump(), COOP_ANIM_CAR_LOOKBEHIND);
			printf("[COOP] avatar driver: state %d steer %.2f gas %.2f lean left %.2f right %.2f back %.2f\n",
				proxy->m_nPedState, proxy->m_pMyVehicle->m_fSteerAngle, proxy->m_pMyVehicle->m_fGasPedal, l ? l->blendAmount : 0.0f,
				r ? r->blendAmount : 0.0f, b ? b->blendAmount : 0.0f);
		}
	}
	return false;
}

bool
Hook_COOP_VITALS(void)
{
	if(getenv("COOP_VITALS") && FindPlayerPed()){	// test only: the local player's health and death/arrest state
		static uint32 lastV;
		if(CoopEvery(lastV, getenv("COOP_VITALSFAST") ? 100 : 1000)){
			CPlayerPed *vp = FindPlayerPed();
			printf("[COOP] vitals %s: health %.0f wb %d state %d pos %.0f %.0f %.0f money %d\n",
				MyName(), vp->m_fHealth, (int)CWorld::Players[0].m_WBState, vp->m_nPedState, vp->GetPosition().x,
				vp->GetPosition().y, vp->GetPosition().z, CWorld::Players[0].m_nMoney);
			if(FindPlayerVehicle()) printf("[COOP] vitals %s: car colours %d %d\n", MyName(), FindPlayerVehicle()->m_currentColour1,
				FindPlayerVehicle()->m_currentColour2);
			if(getenv("COOP_VITALSFAST")){
				CVehiclePool *vpool = CPools::GetVehiclePool();
				for(int vi = 0; vi < vpool->GetSize(); vi++){
					CVehicle *bv = vpool->GetSlot(vi);
					if(bv && bv->IsBoat()){
						printf("[COOP] boat %.2f %.2f %.2f ped %.2f %.2f %.2f standing %d surf %d vel %.2f %.2f %.2f hp %.0f\n",
							bv->GetPosition().x, bv->GetPosition().y, bv->GetPosition().z, vp->GetPosition().x, vp->GetPosition().y,
							vp->GetPosition().z, (int)vp->bIsStanding, vp->m_pCurrentPhysSurface == bv, vp->m_vecMoveSpeed.x,
							vp->m_vecMoveSpeed.y, vp->m_vecMoveSpeed.z, bv->m_fHealth);
						if(!isHost)
							if(MirrorVeh *bm = FindMirrorVeh(bv))
								printf("[COOP] boat list pos %.2f %.2f %.2f age %d status %d grav %d\n",
									bm->pos.x, bm->pos.y, bm->pos.z, (int)(NowMs() - bm->posTime), bv->GetStatus(),
									(int)bv->bAffectedByGravity);
					}
				}
			}
		}
	}
	return false;
}

bool
Hook_COOP_SAYLINE(void)
{
	// test only
	if(getenv("COOP_SAYLINE") && frames == EnvFrame("COOP_SAYLINE") && FindPlayerPed()){
		FindPlayerPed()->Say(SOUND_PED_DAMAGE);
		printf("[COOP] test: my player says a pain line\n");
		// COOP_SAYLINE_SAMPLE=<n>: the line as the audio reports it (CCoop::PlayerSaid): a silent test game's audio reports none, so
		// only this puts a line on the wire (the wire_* scenarios)
		if(getenv("COOP_SAYLINE_SAMPLE")) CCoop::PlayerSaid(FindPlayerPed(), atoi(getenv("COOP_SAYLINE_SAMPLE")));
	}
	return false;
}

bool
Hook_COOP_WALK(void)
{
	// COOP_WALK2: a second run (after a COOP_TELEPORT2)
	const char *w = getenv("COOP_WALK2") && frames >= EnvFrame("COOP_WALK2") ? "COOP_WALK2" : "COOP_WALK";
	// test only: run forward for 3 s
	if(getenv(w) && frames >= EnvFrame(w) && (isHost || guest.guestActive) && frames < EnvFrame(w) + 90){
		CPad::GetPad(0)->NewState.LeftStickY = -128;
		if(frames % 30 == 0 && FindPlayerPed())
			printf("[COOP] test: walking, my move state %d speed %.2f controls disabled %x, at %.1f %.1f facing %.2f %.2f, camera front %.2f %.2f\n",
				FindPlayerPed()->m_nMoveState, ((CPlayerPed*)FindPlayerPed())->m_fMoveSpeed, CPad::GetPad(0)->DisablePlayerControls,
				FindPlayerPed()->GetPosition().x, FindPlayerPed()->GetPosition().y, FindPlayerPed()->GetForward().x,
				FindPlayerPed()->GetForward().y, TheCamera.Cams[TheCamera.ActiveCam].Front.x, TheCamera.Cams[TheCamera.ActiveCam].Front.y);
	}
	return false;
}

bool
Hook_COOP_RUNABOUT(void)
{
	// test only (benchmarks): run in a slow circle the whole time, so the other side's avatar of this player has curved motion to follow
	if(getenv("COOP_RUNABOUT") && (isHost || guest.guestActive) && FindPlayerPed() && !FindPlayerPed()->bInVehicle){
		CPad::GetPad(0)->NewState.LeftStickY = -128;
		CPad::GetPad(0)->NewState.LeftStickX = atoi(getenv("COOP_RUNABOUT"));	// stick sideways: the turn rate
		if(frames % 300 == 0)
			printf("[COOP] test: running about, speed %.2f at %.1f %.1f\n",
				((CPlayerPed*)FindPlayerPed())->m_fMoveSpeed, FindPlayerCoors().x, FindPlayerCoors().y);
	}
	return false;
}

bool
Hook_COOP_OUTFIT(void)
{
	// test only: the outfit the script last dressed the player in is "playerp" (the main script's load/new-game flow) while a mission's
	// cutscene animates "PLAYER"
	if(getenv("COOP_OUTFIT") && frames == EnvFrame("COOP_OUTFIT")){
		CCoop::SetPlayerOutfit(COOP_PLAYER_OUTFIT);
		printf("[COOP] test: outfit is %s\n", COOP_PLAYER_OUTFIT);
	}
	return false;
}

bool
Hook_COOP_PEDMODEL(void)
{
	// test only: the player in a street ped's model, as a trainer's model list puts it ("frame:name")
	const char *v = getenv("COOP_PEDMODEL");
	const char *name = v ? strchr(v, ':') : nil;
	CPed *me = FindPlayerPed();
	if(!name || !me || frames != EnvFrame("COOP_PEDMODEL")) return false;
	int id = -1;
	if(!CModelInfo::GetModelInfo(name + 1, &id)) return false;
	CStreaming::RequestModel(id, STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
	CStreaming::LoadAllRequestedModels(false);
	me->DeleteRwObject();
	me->m_modelIndex = -1;
	me->SetModelIndex(id);
	printf("[COOP] test: player in ped model %d (%s)\n", id, name + 1);
	return false;
}

bool
Hook_COOP_REARM(void)
{
	// test only: the one-shot hooks (host walk, host enter, guest real enter/exit, warp-in) fire again from here (a second entry in one
	// run)
	if(getenv("COOP_REARM") && frames == EnvFrame("COOP_REARM")){
		// entries only (an exit re-armed fired again right after the re-entry)
		firedHostWalk = firedHostEnter = firedEnter = firedWarp = false;
		printf("[COOP] test: hooks re-armed\n");
	}
	return false;
}

bool
Hook_COOP_PRESS(void)
{
	if(const char *pk = getenv("COOP_PRESS")){	// test only: "index@frame" presses that function key (index 0 = F1) for one frame
		int idx, at;
		if(sscanf(pk, "%d@%d", &idx, &at) == 2 && frames == at){
			CPad::NewKeyState.F[idx] = 1;
			CPad::OldKeyState.F[idx] = 0;
		}
	}
	return false;
}

bool
Hook_COOP_GIVEWEAPON(void)
{
	// test only: an uzi with 300 rounds and some armour
	if(getenv("COOP_GIVEWEAPON") && FindPlayerPed() && frames == EnvFrame("COOP_GIVEWEAPON")){
		// its model, as a pickup's: without it no gun in hand and no HUD icon
		CStreaming::RequestModel(CWeaponInfo::GetWeaponInfo(COOP_WEAPON_UZI)->m_nModelId, 0);
		CStreaming::LoadAllRequestedModels(false);
		TestGiveWeapon(FindPlayerPed(), COOP_WEAPON_UZI, 300);
		// and a rocket launcher in hand
		if(getenv("COOP_GIVEROCKET")){
			CStreaming::RequestModel(CWeaponInfo::GetWeaponInfo(COOP_WEAPON_ROCKETLAUNCHER)->m_nModelId, 0);
			CStreaming::LoadAllRequestedModels(false);
			TestGiveWeapon(FindPlayerPed(), COOP_WEAPON_ROCKETLAUNCHER, 30);
			WeaponInHand(FindPlayerPed(), COOP_WEAPON_ROCKETLAUNCHER);
		}
		FindPlayerPed()->m_fArmour = 50.0f;
		printf("[COOP] test: given an uzi with 300 rounds and 50 armour\n");
	}
	return false;
}

bool
Hook_Steps(void)
{
	// test only: COOP_STEPS, before this frame's packet goes out (COOP_SOLO: a game nobody joins, once it is placed)
	if(getenv("COOP_SOLO") ? readyMs != 0 : isHost ? coopState == COOP_LINKED : guest.guestActive){
		SettleTp(false);
		CoopMultiWith(isHost ? StepGuest() : 0, Steps);
	}
	return false;
}

bool
Hook_HoldCrossHeliBullets(void)
{
	if(crossUntil && (int32)(NowMs() - crossUntil) < 0) CPad::GetPad(0)->NewState.Cross = 255;
	if(heliBulletsUntil && (int32)(NowMs() - heliBulletsUntil) < 0 && FindPlayerPed()){
		CVehicle *tv = nil;
		float bd = 1e12f;
		CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
		for(int i = 0; i < vp->GetSize(); i++){
			CVehicle *v = vp->GetSlot(i);
			if(!v || !v->IsHeli()) continue;
			float d = (v->GetPosition() - FindPlayerPed()->GetPosition()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				tv = v;
			}
		}
		if(tv){
			CCoop::PlayerShot(tv->GetPosition());
			CCoop::PlayerFired();
		}
	}
	if(triangleUntil && (int32)(NowMs() - triangleUntil) < 0) CPad::GetPad(0)->NewState.Triangle = 255;
	if(leftUntil && (int32)(NowMs() - leftUntil) < 0) CPad::GetPad(0)->NewState.DPadLeft = 255;
	if(rightUntil && (int32)(NowMs() - rightUntil) < 0) CPad::GetPad(0)->NewState.DPadRight = 255;
	if(lookLeftUntil && (int32)(NowMs() - lookLeftUntil) < 0) CPad::GetPad(0)->NewState.LeftShoulder2 = 255;
	if(lookRightUntil && (int32)(NowMs() - lookRightUntil) < 0) CPad::GetPad(0)->NewState.RightShoulder2 = 255;
	if(circleUntil && (int32)(NowMs() - circleUntil) < 0) CPad::GetPad(0)->NewState.Circle = 255;
	if(squareUntil && (int32)(NowMs() - squareUntil) < 0) CPad::GetPad(0)->NewState.Square = 255;
	if(r3Until && (int32)(NowMs() - r3Until) < 0) CPad::GetPad(0)->NewState.RightShock = 255;
	if(l1Until && (int32)(NowMs() - l1Until) < 0) CPad::GetPad(0)->NewState.LeftShoulder1 = 255;
	if(r1Until && (int32)(NowMs() - r1Until) < 0) CPad::GetPad(0)->NewState.RightShoulder1 = 255;
	return false;
}

bool
Hook_PressFire(void)
{
	if(fireFrames > 0){
		fireFrames--;
		CPad::GetPad(0)->NewState.Circle = 255;
		CPed *me = FindPlayerPed(), *best = nil;
		float bd = 15.0f*15.0f;
		if(fireAtPed && me && !me->bInVehicle)
			for(int i = CPools::GetPedPool()->GetSize() - 1; i >= 0; i--){
				CPed *p = CPools::GetPedPool()->GetSlot(i);
				if(!p || p == me || p == proxy || p->bInVehicle || p->DyingOrDead()) continue;
				float d = (p->GetPosition() - me->GetPosition()).MagnitudeSqr();
				if(d < bd){
					bd = d;
					best = p;
				}
			}
		if(fireAtAvatar && me && !me->bInVehicle && proxy && !proxy->bInVehicle) best = proxy;
		if(best){
			me->m_fRotationCur = me->m_fRotationDest = CGeneral::GetRadianAngleBetweenPoints(best->GetPosition().x, best->GetPosition().y,
				me->GetPosition().x, me->GetPosition().y);
			me->SetHeading(me->m_fRotationCur);
		}
	}
	return false;
}

bool
Hook_PressDetonate(void)
{
	if(detonateFrames > 0){
		detonateFrames--;
		CPad::GetPad(0)->NewState.RightShoulder1 = 255;
		if(detonateFrames < 30) CPad::GetPad(0)->NewState.Circle = 255;
	}
	return false;
}

static uint32
AimKey(CEntity *t)	// an entity as a pool kind and slot (the lock's memory across frames: no pointer kept)
{
	return (uint32)(t->IsPed() ? 1 : t->IsVehicle() ? 2 : 3) << 16
		| (uint32)(t->IsPed() ? CPools::GetPedPool()->GetIndex((CPed*)t) : t->IsVehicle() ? CPools::GetVehiclePool()->GetIndex((CVehicle*)t)
			: CPools::GetObjectPool()->GetIndex((CObject*)t));
}

static CEntity *
AimPick(CPed *me)
{
	CEntity *kept = nil;	// last frame's target, while it still qualifies: the lock stays on it until it dies or goes
	float best = aimRange*aimRange;
	CEntity *got = nil;
	bool gotMission = false;
	CVector at = me->GetPosition();
	auto take = [&](CEntity *e, bool mission){
		if(aimModel && e->GetModelIndex() != aimModel) return;
		float d = (e->GetPosition() - at).MagnitudeSqr();
		if(d <= aimRange*aimRange && AimKey(e) == aimSaid) kept = e;
		if(d > aimRange*aimRange || (gotMission && !mission)) return;
		if(mission && !gotMission){ gotMission = true; best = d; got = e; return; }
		if(d < best){ best = d; got = e; }
	};
	if(!strcmp(aimKind, "avatar")) return proxy && !proxy->DyingOrDead() ? proxy : nil;
	if(!strcmp(aimKind, "ped")){
		for(int i = 0; i < CPools::GetPedPool()->GetSize(); i++){
			CPed *p = CPools::GetPedPool()->GetSlot(i);
			if(!p || p == me || p == proxy || p == host.sensor || p->IsPlayer() || p->DyingOrDead()) continue;
			bool mission = p->CharCreatedBy == MISSION_CHAR;
			// a mirror the host never grants: a mission ped's
			if(!isHost)
				for(int k = 0; k < COOP_MIRROR_PEDS && !mission; k++)
					mission = guest.mirrorPeds[k].ped == p && guest.mirrorPeds[k].listOwner == 2;
			take(p, mission);
		}
	}else if(!strcmp(aimKind, "car")){
		for(int i = 0; i < CPools::GetVehiclePool()->GetSize(); i++){
			CVehicle *v = CPools::GetVehiclePool()->GetSlot(i);
			if(!v || v == FindPlayerVehicle() || v->m_fHealth <= 0.0f || (proxy && proxy->bInVehicle && proxy->m_pMyVehicle == v)) continue;
			take(v, v->VehicleCreatedBy == MISSION_VEHICLE);
		}
	}else if(!strcmp(aimKind, "obj")){
		for(int i = 0; i < CPools::GetObjectPool()->GetSize(); i++){
			CObject *o = CPools::GetObjectPool()->GetSlot(i);
			if(!o || !o->bIsVisible || !o->bUsesCollision) continue;
			take(o, o->ObjectCreatedBy == MISSION_OBJECT);
		}
	}else if(!strcmp(aimKind, "blip")){
		for(int i = 0; i < NUMRADARBLIPS; i++){
			sRadarTrace &t = CRadar::ms_RadarTrace[i];
			if(!t.m_bInUse || (t.m_eBlipType != BLIP_CHAR && t.m_eBlipType != BLIP_CAR)) continue;
			CEntity *e = t.m_eBlipType == BLIP_CHAR ? (CEntity*)CPools::GetPedPool()->GetAt(t.m_nEntityHandle)
				: (CEntity*)CPools::GetVehiclePool()->GetAt(t.m_nEntityHandle);
			if(!e || e == proxy || e == me || e == FindPlayerVehicle() || (e->IsPed() && ((CPed*)e)->DyingOrDead())) continue;
			take(e, true);
		}
	}
	return kept ? kept : got;
}

static CVector
AimSpot(CEntity *e)	// where a shot at it goes: a ped's chest, the middle of a car or an object
{
	CVector c = e->GetPosition();
	if(e->IsPed()) c.z += 0.3f;
	return c;
}

bool
Hook_AimLock(void)
{
	aimNow = nil;
	CPed *me = FindPlayerPed();
	if(!aimKind[0] || !me || !(isHost ? coopState == COOP_LINKED : guest.guestActive)) return false;
	CEntity *t = AimPick(me);
	uint32 key = t ? AimKey(t) : 0;
	if(key != aimSaid){
		aimSaid = key;
		if(t)
			printf("[COOP] test: aimlock on %s %s at %.1f m (%.1f %.1f %.1f)\n",
				aimKind, CModelInfo::GetModelInfo(t->GetModelIndex())->GetModelName(), (t->GetPosition() - me->GetPosition()).Magnitude(),
				t->GetPosition().x, t->GetPosition().y, t->GetPosition().z);
		else printf("[COOP] test: aimlock: no %s within %.0f m\n", aimKind, aimRange);
	}
	if(!t){
		if(me->m_pPointGunAt && me->m_pPointGunAt != proxy) me->SetWeaponLockOnTarget(nil);
		return false;
	}
	aimNow = t;
	CVector to = AimSpot(t) - me->GetPosition();
	if(!me->InVehicle()){
		float h = CGeneral::GetRadianAngleBetweenPoints(t->GetPosition().x, t->GetPosition().y, me->GetPosition().x, me->GetPosition().y);
		me->m_fRotationCur = me->m_fRotationDest = h;
		me->SetHeading(h);
		CCam &cam = TheCamera.Cams[TheCamera.ActiveCam];
		if(cam.Using3rdPersonMouseCam()){
			cam.Beta = COOP_MOUSECAM_BETA_BEHIND(h);
			cam.Alpha = Atan2(to.z, Sqrt(to.x*to.x + to.y*to.y)) * COOP_MOUSECAM_ALPHA_UP;
		}
	}
	static uint32 lockedAt;
	if(key != aimSaid || !lockedAt) lockedAt = frames;
	if(frames == lockedAt + 20){
		float l = to.Magnitude();
		printf("[COOP] test: aimlock camera front %.2f %.2f %.2f, wanted %.2f %.2f %.2f\n",
			TheCamera.Cams[TheCamera.ActiveCam].Front.x, TheCamera.Cams[TheCamera.ActiveCam].Front.y,
			TheCamera.Cams[TheCamera.ActiveCam].Front.z, to.x/l, to.y/l, to.z/l);
	}
	return false;
}

// the frame's end, as COOP_AIM: buttons set earlier in the frame never reached the player (VC: its pads are read after)
bool
Hook_AimLockKeys(void)
{
	CPed *me = FindPlayerPed();
	CEntity *t = aimNow;
	if(!t || !me || me->InVehicle()) return false;
	// :lockon: the target button held and the engine's lock-on on a ped target (its aim pose; VC's never fired at a mirror ped so)
	if(aimLockOn && me->GetWeapon()->m_eWeaponType != COOP_WEAPON_UNARMED){
		CPad::GetPad(0)->NewState.RightShoulder1 = 255;
		if(t->IsPed() && me->m_pPointGunAt != t) me->SetWeaponLockOnTarget(t);
	}
	if(aimFire && frames % 6 < 3) CPad::GetPad(0)->NewState.Circle = 255;	// pressed and let go: a pistol fires once per press
	return false;
}

// CCoop::TestAimPoint: the shot lines of both games: this player's shot at the aimlock target
bool
AimPoint(CEntity *shooter, CVector &from, CVector &target)
{
	if(!aimNow || !shooter || (shooter != FindPlayerPed() && shooter != FindPlayerVehicle())) return false;
	CVector spot = AimSpot(aimNow), d = spot - from;
	float l = d.Magnitude();
	if(l < 0.01f) return false;
	d = d * (1.0f / l);
	// the line starts just short of it: a wall or a slope between cannot stop the shot (a test lock never misses)
	if(l > 1.5f) from = spot - d * 1.5f;
	target = spot + d * 2.0f;	// and ends past it: the line goes through
	return true;
}

bool
Hook_PressEnterKey(void)
{
	if(keyPressFrames > 0){	// test only: hold the enter-vehicle key down for a few frames
		keyPressFrames--;
		CPad::GetPad(0)->NewState.Triangle = 255;
		if(keyPressFrames == 2) CPad::GetPad(0)->OldState.Triangle = 0;
	}
	return false;
}

bool
Hook_COOP_SHOT(void)
{
	// test only: a frame dump of this name at frame COOP_SHOTFRAME (200)
	if(getenv("COOP_SHOT") && frames == atoi(getenv("COOP_SHOTFRAME") ? getenv("COOP_SHOTFRAME") : "200")) DumpFrame(getenv("COOP_SHOT"));
	return false;
}

bool
Hook_COOP_TELEPORT(void)
{
	// test only: COOP_TELEPORT=x,y,z[,heading] at COOP_TELEPORT_AT (default 450), and a second move COOP_TELEPORT2 at COOP_TELEPORT2_AT
	// (the guest only once it is in the host world, or it would be pulled back)
	// Each move once a process: a loaded save (or any restart while linked) sets "entered" again, and the move would then take the
	// players off the save point the game just put them on
	static bool moved1, moved2;
	bool first = !moved1 && getenv("COOP_TELEPORT")
		&& frames == (getenv("COOP_TELEPORT_AT") ? EnvFrame("COOP_TELEPORT_AT") : 450);
	const char *tp = first ? getenv("COOP_TELEPORT")
		: !moved2 && getenv("COOP_TELEPORT2") && getenv("COOP_TELEPORT2_AT") && frames == EnvFrame("COOP_TELEPORT2_AT") ? getenv("COOP_TELEPORT2")
		: nil;
	// a host that links late moves before
	if(tp && FindPlayerPed()
		&& (isHost || guest.guestActive || (coopState == COOP_READY && !getenv("COOP_AUTO"))	// a game that never links
			|| (getenv("COOP_AUTO_AFTER") && getenv("COOP_AUTO") && !strcmp(getenv("COOP_AUTO"), "host")))){
		float x, y, z, h;
		int n = sscanf(tp, "%f,%f,%f,%f", &x, &y, &z, &h);
		if(n >= 3){
			CVector to(x, y, z);
			CStreaming::LoadScene(to);
			FindPlayerPed()->Teleport(to);
			if(n == 4){	// heading in degrees, 0 faces +y, 90 faces -x
				FindPlayerPed()->m_fRotationCur = FindPlayerPed()->m_fRotationDest = DEGTORAD(h);
				FindPlayerPed()->SetHeading(DEGTORAD(h));
				TheCamera.SetCameraDirectlyBehindForFollowPed_CamOnAString();	// else the idle player turns back to the camera's direction
			}
			printf("[COOP] teleported to %.0f %.0f %.0f\n", x, y, z);
			if(first) moved1 = true;
			else moved2 = true;
		}
	}
	return false;
}

bool
Hook_COOP_GOTO(void)
{
	// test only: COOP_GOTO=<spot>[,dx,dy] puts the player on a named test spot, on the ground, at COOP_GOTO_AT (default "entered":
	// after the link, the guest in the host world; a fixed frame is a different moment at another frame rate). dx/dy shift it (two players
	// on one spot). Spots: COOP_TEST_SPOTS (coop_game.h)
	static bool moved;	// once a process, as COOP_TELEPORT: not again after a loaded save
	if(!moved && getenv("COOP_GOTO") && FindPlayerPed()
		&& frames == (getenv("COOP_GOTO_AT") ? EnvFrame("COOP_GOTO_AT") : TestFrame("COOP_GOTO_AT", "entered"))
		&& (isHost || guest.guestActive)){
		struct { const char *name; float x, y, z, heading; } spots[] = {
			COOP_TEST_SPOTS
		};
		char name[32];
		float dx = 0.0f, dy = 0.0f;
		name[0] = '\0';
		sscanf(getenv("COOP_GOTO"), "%31[^,],%f,%f", name, &dx, &dy);
		int k = -1;
		for(int i = 0; i < (int)ARRAY_SIZE(spots); i++) if(!strcmp(spots[i].name, name)) k = i;
		if(k < 0){
			printf("[COOP] test: no spot %s (", name);
			for(int i = 0; i < (int)ARRAY_SIZE(spots); i++) printf("%s%s", i ? ", " : "", spots[i].name);
			printf(")\n");
		}
		else{
			CVector to(spots[k].x, spots[k].y, spots[k].z);
			bool fixedZ = GameSpotFix(name, to);
			to.x += dx;
			to.y += dy;
			CStreaming::LoadScene(to);
			gotoTo = to;
			gotoHeading = DEGTORAD(spots[k].heading);
			gotoFixedZ = fixedZ;
			gotoSince = NowMs();
			strcpy(gotoName, name);
			moved = true;
		}
	}
	return false;
}

bool
Hook_GotoGround(void)
{
	// held on the spot until there is ground under it: another island's collision loads only once the player is there
	if(gotoSince && FindPlayerPed()){
		bool found = false;
		CVector to = gotoTo;
		// from just above: not an awning or a roof over the spot
		float gz = CWorld::FindGroundZFor3DCoord(to.x, to.y, to.z + 2.0f, &found);
		bool done = found || (!gotoSince || (int32)(NowMs() - gotoSince) > 10000);
		if(found && Abs(gz - to.z) < 4.0f && !gotoFixedZ) to.z = gz + 1.0f;
		// seated: the car goes along (as a script's SET_CAR_COORDINATES would; a ped teleported alone snaps back to its car)
		if(CVehicle *pv = FindPlayerVehicle()){
			CWorld::Remove(pv);
			pv->SetPosition(to + CVector(0.0f, 0.0f, 0.5f));
			pv->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
			pv->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
			CWorld::Add(pv);
		}else
			FindPlayerPed()->Teleport(to);
		FindPlayerPed()->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
		if(done){
			FindPlayerPed()->m_fRotationCur = FindPlayerPed()->m_fRotationDest = gotoHeading;
			FindPlayerPed()->SetHeading(gotoHeading);
			TheCamera.SetCameraDirectlyBehindForFollowPed_CamOnAString();
			printf("[COOP] test: at spot %s, %.1f %.1f %.1f (ground found %d after %d ms)\n",
				gotoName, to.x, to.y, to.z, (int)found, (int32)(NowMs() - gotoSince));
			gotoSince = 0;
		}
	}
	return false;
}

bool
Hook_COOP_FLATPROBE(void)
{
	// test only: ground heights on a 5 m grid around the player, to check a test spot is flat
	if(getenv("COOP_FLATPROBE") && frames == EnvFrame("COOP_FLATPROBE") && FindPlayerPed()){
		const char *at = getenv("COOP_FLATPROBE_AT");	// or around each x,y;x,y;... (heights relative to the middle point's ground)
		for(;;){
			CVector p = FindPlayerCoors();
			float ax, ay;
			int used = 0;
			if(at && sscanf(at, " %f,%f%n", &ax, &ay, &used) == 2){
				at += used;
				if(*at == ';') at++;
				bool f;
				p = CVector(ax, ay, CWorld::FindGroundZFor3DCoord(ax, ay, 300.0f, &f));
				printf("[COOP] ground around %.0f %.0f %.1f\n", ax, ay, p.z);
			}
			else if(at) break;
			for(int j = 5; j >= -5; j--){
				printf("[COOP] ground");
				for(int i = -5; i <= 5; i++){
					bool found = false;
					// from high up: a roof counts, so buildings show
					float z = CWorld::FindGroundZFor3DCoord(p.x + i*5.0f, p.y + j*5.0f, p.z + 100.0f, &found);
					printf(found ? " %6.2f" : "    ---", z - p.z);
				}
				printf("\n");
			}
			if(!at) break;
		}
	}
	return false;
}

bool
Hook_COOP_NPCJACK(void)
{
	// test only: a civilian at the guest's door jacks it (passenger or driver)
	if(getenv("COOP_NPCJACK") && frames >= EnvFrame("COOP_NPCJACK") && proxy && proxy->bInVehicle && proxy->m_pMyVehicle){
		static bool fired;
		CVehicle *v = proxy->m_pMyVehicle;
		bool driver = v->pDriver == proxy;
		int door = driver ? CAR_DOOR_LF : v->pPassengers[0] == proxy ? CAR_DOOR_RF : v->pPassengers[1] == proxy ? CAR_DOOR_LR : CAR_DOOR_RR;
		if(!fired){
			fired = true;
			CStreaming::RequestModel(COOP_MODEL_MALE01, 0);
			CStreaming::LoadAllRequestedModels(false);
			CPed *np = CPopulation::AddPed(PEDTYPE_CIVMALE, COOP_MODEL_MALE01, CPed::GetPositionToOpenCarDoor(v, door));
			if(np){
				np->m_vehDoor = door;
				np->SetObjective(driver ? OBJECTIVE_ENTER_CAR_AS_DRIVER : OBJECTIVE_ENTER_CAR_AS_PASSENGER, v);
				np->SetCarJack(v);
			}
			printf("[COOP] test: a civilian jacks the guest at door %d (ped state %d)\n", door, np ? np->m_nPedState : -1);
		}
	}
	return false;
}

bool
Hook_COOP_MISSIONPEDS(void)
{
	// test only: the mission's peds once a second (state, objective, the car they head for and its door flags)
	if(getenv("COOP_MISSIONPEDS")){
		static uint32 last;
		if(CoopEvery(last, 1000)){
			CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
			for(int i = 0; i < pp->GetSize(); i++){
				CPed *p = pp->GetSlot(i);
				if(!p || p->IsPlayer() || p == proxy || p->CharCreatedBy != MISSION_CHAR) continue;
				CVehicle *c = p->m_carInObjective;
				printf("[COOP] mission ped %d model %d state %d objective %d inVeh %d health %.0f static %d%d moving %d vanim %.2f at %.1f %.1f %.1f%s",
					pp->GetIndex(p), p->GetModelIndex(), p->m_nPedState, p->m_objective, (int)p->bInVehicle, p->m_fHealth,
					(int)p->bIsStatic, (int)COOP_STATIC_WAITING(p), p->m_movingListNode != nil,
					p->m_pVehicleAnim ? p->m_pVehicleAnim->currentTime : -1.0f, p->GetPosition().x, p->GetPosition().y, p->GetPosition().z,
					c ? "" : "\n");
				if(c)
					printf(", car %d (model %d status %d driver %s, in %x out %x, %d/%d passengers) %.1f m away, door %d timer %u\n",
						CPools::GetVehiclePool()->GetIndex(c), c->GetModelIndex(), c->GetStatus(),
						c->pDriver ? (c->pDriver == proxy ? "avatar" : c->pDriver->IsPlayer() ? "player" : "ped") : "none",
						c->m_nGettingInFlags, c->m_nGettingOutFlags, c->m_nNumPassengers, c->m_nNumMaxPassengers,
						(c->GetPosition() - p->GetPosition()).Magnitude(), p->m_vehDoor, p->m_objectiveTimer);
			}
		}
	}
	return false;
}

bool
Hook_COOP_TESTSWING(void)
{
	// test only (host): COOP_TESTSWING=+ms makes COOP_SWINGOBJS (1) script objects near the host, then (4 s on: the guest has loaded its
	// model) turns them in COOP_SWINGSTEPS (6) steps
	// of 30 degrees 1.5 s apart (`test swing step K at wall`, the guest's `world object X turned to heading H at wall` is the arrival),
	// then COOP_SWINGFOR=secs swings them 400 degrees a second (a door under a script)
	static CObject *os[64];
	static int numObjs;
	static uint32 t0, swingEnd, lastAt;
	static int step;
	static float angle;
	if(!getenv("COOP_TESTSWING") || frames < EnvFrame("COOP_TESTSWING") || !FindPlayerPed()) return false;
	uint32 now = NowMs();
	if(!numObjs){
		CStreaming::RequestModel(COOP_TEST_OBJECT, 0);
		CStreaming::LoadAllRequestedModels(false);
		numObjs = Clamp(getenv("COOP_SWINGOBJS") ? atoi(getenv("COOP_SWINGOBJS")) : 1, 1, 64);
		for(int i = 0; i < numObjs; i++){
			os[i] = new CObject(COOP_TEST_OBJECT, true);
			os[i]->ObjectCreatedBy = MISSION_OBJECT;
			os[i]->SetPosition(FindPlayerCoors() + CVector(6.0f + 1.5f*(i/8), -6.0f + 1.5f*(i%8), 0.5f));
			os[i]->GetMatrix().UpdateRW();
			os[i]->UpdateRwFrame();
			CWorld::Add(os[i]);
		}
		t0 = now;
		// COOP_SWINGFIRES=n: n script-style fires (no entity) for the world list
		for(int i = 0, nf = getenv("COOP_SWINGFIRES") ? atoi(getenv("COOP_SWINGFIRES")) : 0; i < nf; i++)
			gFireManager.StartFire(FindPlayerCoors() + CVector(10.0f + 4.0f*i, 6.0f, 0.0f), 0.8f, false);
		printf("[COOP] test: %d swing objects made\n", numObjs);
		return false;
	}
	if((int32)(now - t0) < 4000) return false;
	int steps = getenv("COOP_SWINGSTEPS") ? atoi(getenv("COOP_SWINGSTEPS")) : 6;
	bool stepping = step < steps && (int32)(now - t0) >= 4000 + step*1500;
	bool swinging = !stepping && step >= steps && getenv("COOP_SWINGFOR");
	if(swinging && !swingEnd){
		swingEnd = now + atoi(getenv("COOP_SWINGFOR"))*1000;
		lastAt = now;
	}
	if(swinging && (int32)(now - swingEnd) > 0) swinging = false;
	if(!stepping && !swinging) return false;
	if(stepping){
		angle = (step & 1) ? 0.0f : DEGTORAD(30.0f);
		printf("[COOP] test swing step %d at wall %u\n", step, now);
		step++;
	}
	else{
		angle += DEGTORAD(400.0f)*(int32)(now - lastAt)/1000.0f;
		lastAt = now;
	}
	for(int i = 0; i < numObjs; i++){
		if(!ObjAlive(os[i])) continue;
		CVector p = os[i]->GetPosition();
		CWorld::Remove(os[i]);
		os[i]->GetMatrix().SetRotateZOnly(angle);
		os[i]->SetPosition(p);
		os[i]->GetMatrix().UpdateRW();
		os[i]->UpdateRwFrame();
		CWorld::Add(os[i]);
	}
	return false;
}

bool
Hook_COOP_NODRAG(void)
{
	if(getenv("COOP_NODRAG") && frames == EnvFrame("COOP_NODRAG") && TestPed()){
		TestPed()->bDontDragMeOutCar = true;
		printf("[COOP] test: ped set to not be dragged out of cars\n");
	}
	return false;
}

bool
Hook_COOP_CREATEPASS(void)
{
	// test only: as CREATE_CHAR_AS_PASSENGER into seat COOP_CREATEPASSSEAT (default 0, the front passenger) of the test car
	if(getenv("COOP_CREATEPASS") && isHost && TestCar() && frames == EnvFrame("COOP_CREATEPASS")){
		int seat = getenv("COOP_CREATEPASSSEAT") ? atoi(getenv("COOP_CREATEPASSSEAT")) : 0;
		CStreaming::RequestModel(COOP_MODEL_MALE01, 0);
		CStreaming::LoadAllRequestedModels(false);
		CPed *np = new CCivilianPed(PEDTYPE_CIVMALE, COOP_MODEL_MALE01);
		np->CharCreatedBy = getenv("COOP_SPAWNRANDOM") ? RANDOM_CHAR : MISSION_CHAR;
		np->SetPosition(TestCar()->GetPosition());
		seat = CCoop::ScriptPassengerSeat(TestCar(), seat);
		bool ok = seat >= 0 ? TestCar()->AddPassenger(np, seat) : TestCar()->AddPassenger(np);
		np->m_pMyVehicle = TestCar();
		np->m_pMyVehicle->RegisterReference((CEntity**)&np->m_pMyVehicle);
		np->bInVehicle = true;
		np->SetPedState(COOP_PED_DRIVING);
		np->bUsesCollision = false;
		np->m_pVehicleAnim = CAnimManager::BlendAnimation(np->GetClump(), COOP_ANIMGRP_STD, COOP_ANIM_CAR_SIT_P, 100.0f);
		np->StopNonPartialAnims();
		CWorld::Add(np);
		int at = -1;
		for(int i = 0; i < 4; i++) if(TestCar()->pPassengers[i] == np) at = i;
		printf("[COOP] test: passenger created in seat %d: %s, in seat list %d\n", seat + 1, ok ? "added" : "REFUSED", at + 1);
		if(!TestPed()) testPedRef = CPools::GetPedRef(np);	// COOP_PEDLEAVE can send it out again (a mission's passengers getting out)
	}
	return false;
}

bool
Hook_COOP_PEDGUN(void)
{
	// test only: the civilian pulls a gun and shoots every few frames
	if(getenv("COOP_PEDGUN") && frames >= EnvFrame("COOP_PEDGUN") && TestPed() && CPools::GetPedRef(TestPed()) >= 0 && !TestPed()->DyingOrDead()){
		if(!firedPedGun){
			firedPedGun = true;
			TestGiveWeapon(TestPed(), COOP_WEAPON_UZI, 9999);
			WeaponInHand(TestPed(), COOP_WEAPON_UZI);
			printf("[COOP] test: civilian armed with an uzi\n");
		}
		if(frames % 4 == 0) TestPed()->GetWeapon()->Fire(TestPed(), nil);
	}
	return false;
}

bool
Hook_COOP_PICKSPAWN(void)
{
	// test only: an uzi lying 6 m from the host
	if(getenv("COOP_PICKSPAWN") && frames >= EnvFrame("COOP_PICKSPAWN") && !firedPickSpawn && FindPlayerPed()){
		firedPickSpawn = true;
		int mi = CPickups::ModelForWeapon(COOP_WEAPON_UZI);
		if(getenv("COOP_PICKMODEL")) CModelInfo::GetModelInfo(getenv("COOP_PICKMODEL"), &mi);	// e.g. bribe, adrenaline
		CStreaming::RequestModel(mi, STREAMFLAGS_DONT_REMOVE);
		CStreaming::LoadAllRequestedModels(false);
		uint8 type = getenv("COOP_PICKTYPE") ? atoi(getenv("COOP_PICKTYPE")) : PICKUP_ON_STREET;	// 5 = a hidden package
		CVector pat = FindPlayerPed()->GetPosition() + CVector(6.0f, 0.0f, 0.0f);
		float px, py, pz;
		// COOP_PICKAT=x,y,z: there instead (a mine in a car's path)
		if(getenv("COOP_PICKAT") && sscanf(getenv("COOP_PICKAT"), "%f,%f,%f", &px, &py, &pz) == 3)
			pat = CVector(px, py, CWorld::FindGroundZForCoord(px, py) + 0.5f);
		testPickup = CPickups::GenerateNewOne(pat, mi, type, 50);
		printf("[COOP] test: pickup %s created, handle %d\n", CModelInfo::GetModelInfo(mi)->GetModelName(), testPickup);
		// COOP_PICKFILL=n: n more of them in a ring 30 m round the host, so the host's pickup list (60) is full
		if(int fill = getenv("COOP_PICKFILL") ? atoi(getenv("COOP_PICKFILL")) : 0){
			CVector c = FindPlayerPed()->GetPosition();
			int made = 0;
			for(int k = 0; k < fill; k++){
				float a = k*TWOPI/fill;
				CVector at(c.x + Cos(a)*30.0f, c.y + Sin(a)*30.0f, 0.0f);
				at.z = CWorld::FindGroundZForCoord(at.x, at.y) + 0.5f;
				made += CPickups::GenerateNewOne(at, mi, PICKUP_ON_STREET, 50) >= 0;
			}
			printf("[COOP] test: %d more pickups in a ring of 30 m\n", made);
		}
	}
	return false;
}

bool
Hook_COOP_PICKREMOVE(void)
{
	if(getenv("COOP_PICKREMOVE") && frames >= EnvFrame("COOP_PICKREMOVE") && !firedPickRemove && testPickup >= 0){
		firedPickRemove = true;
		CPickups::RemovePickUp(testPickup);
		printf("[COOP] test: uzi pickup collected on the host\n");
	}
	return false;
}

bool
Hook_COOP_PEDLEAVE(void)
{
	if(getenv("COOP_PEDLEAVE") && frames >= EnvFrame("COOP_PEDLEAVE") && !firedPedLeave && TestPed() && TestCar()
		&& CPools::GetPedRef(TestPed()) >= 0 && TestPed()->bInVehicle){
		firedPedLeave = true;
		TestPed()->SetObjective(OBJECTIVE_LEAVE_CAR, TestCar());
		printf("[COOP] test: civilian told to leave the car\n");
	}
	// COOP_PEDLEAVEOPEN: as one that flees, without shutting the door
	if(firedPedLeave && getenv("COOP_PEDLEAVEOPEN") && TestPed() && CPools::GetPedRef(TestPed()) >= 0 && TestPed()->bInVehicle) CoopTestLeaveOpen(TestPed());
	return false;
}

bool
Hook_COOP_HITPED(void)
{
	if(getenv("COOP_HITPED") && firedHitPed && TestPed() && frames == EnvFrame("COOP_HITPED") + 40 && CPools::GetPedRef(TestPed()) >= 0){
		for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(TestPed()->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
			printf("[COOP] test: dead ped anim %d flags %x blend %.2f time %.2f\n", a->animId, a->flags, a->blendAmount, a->currentTime);
	}
	return false;
}

bool
Hook_COOP_PEDTIRED(void)
{
	// test only: the spawned civilian pants (the full-body idle after a run), as it dies later
	if(getenv("COOP_PEDTIRED") && isHost && TestPed() && TestPed()->m_rwObject && frames == EnvFrame("COOP_PEDTIRED")){
		CAnimManager::BlendAnimation(TestPed()->GetClump(), COOP_ANIMGRP_STD, COOP_ANIM_IDLE_TIRED, 8.0f);
		printf("[COOP] test: civilian pants\n");
	}
	return false;
}

bool
Hook_COOP_HITPED_SHOOT(void)
{
	// test only: shoot the spawned civilian dead
	if(getenv("COOP_HITPED") && frames >= EnvFrame("COOP_HITPED") && !firedHitPed && TestPed() && CPools::GetPedRef(TestPed()) >= 0){
		firedHitPed = true;
		if(getenv("COOP_RUNOVER") && TestCar()){	// run it over with the spawned car instead
			TestCar()->m_vecMoveSpeed = TestCar()->GetForward()*0.6f;
			TestPed()->KillPedWithCar(TestCar(), 20.0f);
		}else
			// COOP_HITDMG: a wound instead of a kill
			TestPed()->InflictDamage(FindPlayerPed(), COOP_WEAPON_COLT45, getenv("COOP_HITDMG") ? atof(getenv("COOP_HITDMG")) : 200.0f,
				PEDPIECE_TORSO, 0);
		// test only: listed dead with no death pose (a fist kill)
		if(getenv("COOP_HITPEDNOANIM") && TestPed()->m_rwObject){
			RpAnimBlendClumpRemoveAllAssociations(TestPed()->GetClump());
			printf("[COOP] test: the dead civilian's anims stripped\n");
		}
		printf("[COOP] test: civilian shot, health %.0f dead %d state %d, queued sound %d\n",
			TestPed()->m_fHealth, (int)TestPed()->DyingOrDead(), TestPed()->m_nPedState, TestPed()->m_queuedSound);
	}
	return false;
}

bool
Hook_COOP_SPAWNPEDS(void)
{
	if(getenv("COOP_SPAWNPEDS") && frames % 60 == 0 && crowdRefs[0]){	// test only: how the crowd fares (a blast's victims)
		int alive = 0, dead = 0, hurt = 0, down = 0;
		for(int k = 0; k < 16; k++){
			CPed *q = crowdRefs[k] ? CPools::GetPed(crowdRefs[k]) : nil;
			if(!q){
				if(crowdRefs[k]) dead++;
				continue;
			}
			if(q->DyingOrDead()) dead++; else{
				alive++;
				if(q->m_fHealth < 100.0f) hurt++;
				if(q->m_nPedState == COOP_PED_FALL) down++;
			}
		}
		printf("[COOP] test: crowd %d alive (%d hurt), %d dead, %d on the ground\n", alive, hurt, dead, down);
	}
	return false;
}

bool
Hook_COOP_HURTAVATAR(void)
{
	if(getenv("COOP_HURTAVATAR") && frames >= EnvFrame("COOP_HURTAVATAR") && !firedHurt && proxy){	// test only: shoot the guest's avatar
		firedHurt = true;
		proxy->InflictDamage(nil, COOP_WEAPON_COLT45, getenv("COOP_HURTDMG") ? atof(getenv("COOP_HURTDMG")) : 30.0f, PEDPIECE_TORSO, 0);
		printf("[COOP] test: avatar shot, avatar health %.0f\n", proxy->m_fHealth);
	}
	return false;
}

bool
Hook_COOP_SPAWNPED(void)
{
	// test only: one civilian near the host
	if(getenv("COOP_SPAWNPED") && frames >= EnvFrame("COOP_SPAWNPED") && !firedSpawnPed && FindPlayerPed()){
		firedSpawnPed = true;
		// COOP_SPAWNPEDMODEL=cop: a street cop instead (ownership: the guest's own arrest)
		bool copPed = getenv("COOP_SPAWNPEDMODEL") && !strcmp(getenv("COOP_SPAWNPEDMODEL"), "cop");
		// =fireman: a fireman (ownership: never handed over at work)
		bool firePed = getenv("COOP_SPAWNPEDMODEL") && !strcmp(getenv("COOP_SPAWNPEDMODEL"), "fireman");
		int civ = COOP_MODEL_MALE01;	// any other name: that civilian model (VC: bmybe, a beach model, brings the sunbathe anims)
		if(getenv("COOP_SPAWNPEDMODEL") && !copPed && !firePed && !CModelInfo::GetModelInfo(getenv("COOP_SPAWNPEDMODEL"), &civ))
			civ = COOP_MODEL_MALE01;
		CStreaming::RequestModel(copPed ? COOP_MODEL_COP : firePed ? COOP_MODEL_FIREMAN : civ, 0);
		CStreaming::LoadAllRequestedModels(false);
		CVector at = FindPlayerPed()->GetPosition() + CVector(0.0f, 5.0f, 0.0f);
		float px, py, pz;	// COOP_SPAWNPEDAT=x,y,z: there, standing still (a target for the guest's car)
		bool still = getenv("COOP_SPAWNPEDAT") && sscanf(getenv("COOP_SPAWNPEDAT"), "%f,%f,%f", &px, &py, &pz) == 3;
		if(still) at = CVector(px, py, CWorld::FindGroundZForCoord(px, py) + 1.0f);
		CPed *np = copPed ? CPopulation::AddPed(PEDTYPE_COP, COP_STREET,
			at) : firePed ? CPopulation::AddPed(PEDTYPE_FIREMAN, COOP_MODEL_FIREMAN, at) : CPopulation::AddPed(PEDTYPE_CIVMALE, civ, at);
		if(np && still) np->SetObjective(OBJECTIVE_WAIT_ON_FOOT);
		if(np) crowdRefs[0] = CPools::GetPedRef(np);
		// COOP_SPAWNPEDS=n: n of them in a ring of 2.5 m round that spot (a crowd for one blast)
		for(int k = 1; still && k < (getenv("COOP_SPAWNPEDS") ? atoi(getenv("COOP_SPAWNPEDS")) : 1); k++){
			float a = k*TWOPI/(atoi(getenv("COOP_SPAWNPEDS")) - 1);
			CPed *q = CPopulation::AddPed(PEDTYPE_CIVMALE, COOP_MODEL_MALE01, at + CVector(Cos(a)*2.5f, Sin(a)*2.5f, 0.0f));
			if(q) q->SetObjective(OBJECTIVE_WAIT_ON_FOOT);
			if(q && k < 16) crowdRefs[k] = CPools::GetPedRef(q);
			printf("[COOP] test: crowd civilian %d %s\n", k, q ? "spawned" : "not spawned");
		}
		testPedRef = np ? CPools::GetPedRef(np) : -1;
		printf("[COOP] test: civilian spawned, handle %d, health %.0f\n", np ? CPools::GetPedRef(np) : -1, np ? np->m_fHealth : -1.0f);
	}
	return false;
}

bool
Hook_COOP_NANPED(void)
{
	static bool nanDone;
	// (until a ped is there) test only: the nearest street ped's position goes NaN (HealNaNMirrorEntity catches it before ProcessCollision)
	if(getenv("COOP_NANPED") && !nanDone && frames >= EnvFrame("COOP_NANPED")){
		CPed *best = nil;
		float bd = 1.0e9f;
		for(int i = CPools::GetPedPool()->GetSize()-1; i >= 0; i--){
			CPed *p = CPools::GetPedPool()->GetSlot(i);
			if(!p || p->IsPlayer() || p == proxy || p->bInVehicle) continue;
			float d = (p->GetPosition() - FindPlayerCoors()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				best = p;
			}
		}
		if(best){
			float nan = sqrtf(-1.0f + 0.0f*bd);
			best->GetMatrix().GetPosition().x = nan;
			best->m_vecMoveSpeed.x = nan;
			nanDone = true;
			printf("[COOP] test: ped %d made NaN\n", CPools::GetPedRef(best));
		}
		else{
			static bool said;
			if(!said){
				said = true;
				printf("[COOP] test: no street ped to make NaN yet (%d peds in the pool)\n", CPools::GetPedPool()->GetNoOfUsedSpaces());
			}
		}
	}
	return false;
}

bool
Hook_COOP_HOSTEXIT(void)
{
	if(getenv("COOP_HOSTEXIT") && frames == EnvFrame("COOP_HOSTEXIT") && FindPlayerVehicle())	// test only: the host gets out
		FindPlayerPed()->SetObjective(OBJECTIVE_LEAVE_CAR, FindPlayerVehicle());
	return false;
}

bool
Hook_COOP_HOSTWALK(void)
{
	// test only: the host walks to the nearest car like a player would; COOP_HOSTWALKSIDE=left|right: starts 2.2 m beside that door
	if(getenv("COOP_HOSTWALK") && frames >= EnvFrame("COOP_HOSTWALK") && !firedHostWalk && FindPlayerPed()){
		firedHostWalk = true;
		CPed *me = FindPlayerPed();
		CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
		CVehicle *best = nil;
		float bd = 1e9f;
		for(int i = 0; i < vp->GetSize(); i++){
			CVehicle *v = vp->GetSlot(i);
			// COOP_ENTERMODEL: that model only (traffic on: the nearest car was a passing one)
			if(v && (v->IsCar() || v->IsBike()) && !IsProxyEntity(v)
				&& (!getenv("COOP_ENTERMODEL")
					|| !strcasecmp(CModelInfo::GetModelInfo(v->GetModelIndex())->GetModelName(), getenv("COOP_ENTERMODEL")))){
				float d = (v->GetPosition() - me->GetPosition()).Magnitude();
				if(d < bd){
					bd = d;
					best = v;
				}
			}
		}
		if(best){
			if(const char *side = getenv("COOP_HOSTWALKSIDE"))	// left (driver door) or right: start 2.2 m beside it
				me->Teleport(best->GetPosition() + best->GetRight()*(strcmp(side, "left") ? 2.2f : -2.2f));
			CCoop::EnterObjective(me, best);
			printf("[COOP] test: host walks to vehicle %d (%.1f m)\n", HandleOfVehicle(best), bd);
		}
	}
	return false;
}

bool
Hook_COOP_HOSTWALK_LOG(void)
{
	if(getenv("COOP_HOSTWALK")){
		static uint32 lastW;
		if(CoopEvery(lastW, 1500)){
			CVehicle *hv = FindPlayerVehicle();
			if(hv){
				printf("[COOP] host in vehicle %d: driver %d, passengers %d/%d [",
					HandleOfVehicle(hv), hv->pDriver == FindPlayerPed(), hv->m_nNumPassengers, hv->m_nNumMaxPassengers);
				for(int i = 0; i < 4; i++) printf("%d ", hv->pPassengers[i] ? hv->pPassengers[i]->GetModelIndex() : -1);
				printf("]\n");
			}
		}
	}
	return false;
}

bool
Hook_COOP_HOSTENTER(void)
{
	if(getenv("COOP_HOSTENTER") && frames >= EnvFrame("COOP_HOSTENTER") && !firedHostEnter && host.guestCurVeh >= 0){	// test only
		firedHostEnter = true;
		CVehicle *v = CPools::GetVehicle(host.guestCurVeh);
		CPed *me = FindPlayerPed();
		if(v && me){
			// beside the passenger door, as a player walks up (level with the middle of a fire truck it never got along the body to the
			// cab)
			me->Teleport(CPed::GetPositionToOpenCarDoor(v, CAR_DOOR_RF) + v->GetRight()*0.8f + CVector(0.0f, 0.0f, 1.0f));
			CCoop::EnterObjective(me, v);
			printf("[COOP] test: host presses enter next to the guest's vehicle %d\n", host.guestCurVeh);
		}
	}
	return false;
}

bool
Hook_COOP_HOSTENTER_LOG(void)
{
	{
		static uint32 lastP;
		if(getenv("COOP_HOSTENTER") && CoopEvery(lastP, 1000)){
			CVehicle *hv = FindPlayerVehicle();
			int seat = -1;
			if(hv){ seat = hv->pDriver == FindPlayerPed() ? 0 : 1; }
			printf("[COOP] host vehicle %d seat %d state %d, guest vehicle %d\n",
				hv ? HandleOfVehicle(hv) : -1, seat, FindPlayerPed() ? FindPlayerPed()->m_nPedState : -1, host.guestCurVeh);
		}
	}
	return false;
}

bool
Hook_COOP_HITNPC(void)
{
	// test only: shoot the nearest mirrored pedestrian
	if(guest.guestActive && getenv("COOP_HITNPC") && frames >= EnvFrame("COOP_HITNPC") && !firedHitNpc){
		MirrorPed *best = nil;
		float bd = 1e9f;
		for(int i = 0; i < COOP_MIRROR_PEDS; i++)
			if(guest.mirrorPeds[i].ped){
				float d = (guest.mirrorPeds[i].ped->GetPosition() - FindPlayerPed()->GetPosition()).Magnitude();
				if(d < bd){
					bd = d;
					best = &guest.mirrorPeds[i];
				}
			}
		if(best){
			firedHitNpc = true;
			// COOP_HITNPCDMG: more (an armoured mission ped)
			QueueHit(best->id, false, COOP_WEAPON_COLT45, getenv("COOP_HITNPCDMG") ? atof(getenv("COOP_HITNPCDMG")) : 100.0f,
				PEDPIECE_TORSO);
			printf("[COOP] test: guest shoots mirrored ped %d (%.1f m)\n", best->id, bd);
		}
	}
	return false;
}

bool
Hook_COOP_REALENTER(void)
{
	// test only: the engine's own walk-to-door entry
	if(guest.guestActive && getenv("COOP_REALENTER") && frames >= EnvFrame("COOP_REALENTER") && !firedEnter){
		CPed *me = FindPlayerPed();
		MirrorVeh *best = nil;
		float bd = 1e9f;
		for(int i = 0; i < COOP_MIRROR_VEHS; i++)
			// parked and empty unless COOP_JACK
			if(guest.mirrorVehs[i].veh && (guest.mirrorVehs[i].veh->IsCar() || guest.mirrorVehs[i].veh->IsBike())
				&& (!guest.mirrorVehs[i].occ[0] || getenv("COOP_JACK"))){
				float d = (guest.mirrorVehs[i].veh->GetPosition() - me->GetPosition()).Magnitude();
				if(d < bd){
					bd = d;
					best = &guest.mirrorVehs[i];
				}
			}
		for(int i = 0; i < COOP_MIRROR_VEHS; i++)	// test: prefer the vehicle the other player is in
			if(guest.mirrorVehs[i].veh && guest.mirrorVehs[i].id == otherClaim && otherClaim >= 0){
				best = &guest.mirrorVehs[i];
				bd = (guest.mirrorVehs[i].veh->GetPosition() - me->GetPosition()).Magnitude();
			}
		if(best){
			firedEnter = true;	// again every frame until the mirror exists
			if(getenv("COOP_KEY")){	// press the real enter key next to it
				const char *side = getenv("COOP_KEYSIDE");	// right (default), left, front, back, far (6 m behind)
				CVector off = best->veh->GetRight()*2.2f;
				if(side && !strcmp(side, "left")) off = best->veh->GetRight()*-2.2f;
				else if(side && !strcmp(side, "front")) off = best->veh->GetForward()*3.5f;
				else if(side && !strcmp(side, "back")) off = best->veh->GetForward()*-3.5f;
				else if(side && !strcmp(side, "far")) off = best->veh->GetForward()*-6.0f;
				// "here": press it where the guest stands (no teleport the avatar would have to catch up with)
				if(!side || strcmp(side, "here")) me->Teleport(best->veh->GetPosition() + off);
				{
					CVector bc = best->veh->GetBoundCentre();
					printf("[COOP] test: guest at %.1f %.1f %.1f, car centre %.1f %.1f %.1f (dz %.2f, dist2d %.1f), car up.z %.2f status %d collision %d\n",
						me->GetPosition().x, me->GetPosition().y, me->GetPosition().z, bc.x, bc.y, bc.z, me->GetPosition().z - bc.z,
						(me->GetPosition() - bc).Magnitude2D(), best->veh->GetUp().z, (int)best->veh->GetStatus(),
						(int)best->veh->bUsesCollision);
				}
				keyPressFrames = 3;
			}else
				CCoop::EnterObjective(me, best->veh);
			printf("[COOP] test: guest walking to mirror vehicle %d (%.1f m away)\n", best->id, bd);
		}
	}
	return false;
}

bool
Hook_COOP_KEY(void)
{
	// test only: a press the game did not take (busy frame, landing) is pressed again, up to 5 times a second apart
	if(guest.guestActive && firedEnter && getenv("COOP_KEY") && FindPlayerPed() && !FindPlayerVehicle()){
		static uint32 pressedAt;
		static int presses;
		CPed *me = FindPlayerPed();
		bool going = me->m_nPedState == COOP_PED_SEEK_CAR || me->EnteringCar() || me->m_objective == OBJECTIVE_ENTER_CAR_AS_DRIVER
			|| me->m_objective == OBJECTIVE_ENTER_CAR_AS_PASSENGER;
		if(!pressedAt) pressedAt = NowMs();
		if(!going && !keyPressFrames && (!pressedAt || (int32)(NowMs() - pressedAt) > 1000) && presses < 5 && !(enteredOnce)){
			pressedAt = NowMs();
			presses++;
			keyPressFrames = 3;
			printf("[COOP] test: enter key again (%d)\n", presses);
		}
		if(going) enteredOnce = true;
	}
	return false;
}

bool
Hook_COOP_REALEXIT(void)
{
	// test only
	if(guest.guestActive && getenv("COOP_REALEXIT") && frames >= EnvFrame("COOP_REALEXIT") && !firedExit && FindPlayerVehicle()){
		firedExit = true;
		FindPlayerPed()->SetObjective(OBJECTIVE_LEAVE_CAR, FindPlayerVehicle());
		printf("[COOP] test: guest leaving vehicle at wall %u\n", NowMs());
	}
	return false;
}

// test only: COOP_ANIMWATCH=1 logs every non-gait anim (blend >= 0.3, as ReadPedAnims sends them) starting and ending on the watched peds,
// "animwatch <side> <who> <id> on|off <anim> at wall <ms>": host the spawned civilian (npc), its player (hostplayer) and the guest's avatar
// (guestplayer); guest the mirror peds within 60 m (npc, the host's id), the host's avatar (hostplayer) and its player (guestplayer).
// tools/anim-sweep.py pairs each side's intervals with the other's. COOP_ANIMSWEEP=npc|me (COOP_ANIMSWEEP_AT=+ms, _FROM/_TO anim ids)
// plays every standard anim in turn on that ped: looped ones 1.5 s, others to their end (+0.5 s), then off, 1 s apart.
static void
WatchAnims(CPed *p, const char *who, int id)
{
	static struct { CPed *p; int id; uint8 on[(COOP_ANIM_NUM + 7)/8]; uint8 gait, state; } w[48];
	if(!p || !p->m_rwObject) return;
	int k = -1;
	for(int i = 0; i < 48 && k < 0; i++) if(w[i].p == p && w[i].id == id) k = i;
	for(int i = 0; i < 48 && k < 0; i++) if(!w[i].p){
		k = i;
		w[i].p = p;
		w[i].id = id;
		memset(w[i].on, 0, sizeof(w[i].on));
		w[i].gait = w[i].state = 255;
	}
	if(k < 0) return;
	// its gait and state too: a flee shows as a run with no anim of its own
	if(w[k].gait != p->m_nMoveState || w[k].state != p->m_nPedState){
		w[k].gait = p->m_nMoveState;
		w[k].state = p->m_nPedState;
		printf("[COOP] animwatch %s %s %d gait %d state %d at wall %u\n",
			MyName(), who, id, (int)p->m_nMoveState, (int)p->m_nPedState, NowMs());
	}
	uint8 now[(COOP_ANIM_NUM + 7)/8];
	memset(now, 0, sizeof(now));
	for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(p->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
		if(!(a->flags & ASSOC_MOVEMENT) && !CoopAnimIsGait(a->animId) && CoopAnimIsStd(a->animId) && a->blendAmount >= 0.3f)
			now[a->animId >> 3] |= 1 << (a->animId & 7);
	for(int i = COOP_ANIM_IDLE + 1; i < COOP_ANIM_NUM; i++){
		bool was = w[k].on[i >> 3] & (1 << (i & 7)), is = now[i >> 3] & (1 << (i & 7));
		if(was != is)
			printf("[COOP] animwatch %s %s %d %s %d at wall %u (state %d)\n",
				MyName(), who, id, is ? "on" : "off", i, NowMs(), p->m_nPedState);
	}
	memcpy(w[k].on, now, sizeof(now));
}
static void
AnimSweep(void)
{
	static int cur = -1, last = -1;
	static uint32 phaseAt;
	static bool playing;
	if(!getenv("COOP_ANIMSWEEP") || frames < EnvFrame("COOP_ANIMSWEEP_AT")) return;
	bool npc = !strcmp(getenv("COOP_ANIMSWEEP"), "npc");
	CPed *t = npc ? (TestPed() && CPools::GetPedRef(TestPed()) >= 0 ? TestPed() : nil) : FindPlayerPed();
	if(!t || !t->m_rwObject) return;
	if(cur < 0){
		// a slice (the sweeps run as four scenarios at once)
		cur = getenv("COOP_ANIMSWEEP_FROM") ? Max(atoi(getenv("COOP_ANIMSWEEP_FROM")), COOP_ANIM_IDLE + 1) : COOP_ANIM_IDLE + 1;
		last = getenv("COOP_ANIMSWEEP_TO") ? Min(atoi(getenv("COOP_ANIMSWEEP_TO")), COOP_ANIM_NUM - 1) : COOP_ANIM_NUM - 1;
		phaseAt = NowMs();
		playing = false;
		if(npc){
			t->SetObjective(OBJECTIVE_WAIT_ON_FOOT);
			t->bKindaStayInSamePlace = true;
			t->CharCreatedBy = MISSION_CHAR;
		}
		printf("[COOP] test: anim sweep on %s %d, anims %d..%d\n", npc ? "npc" : "me", npc ? CPools::GetPedRef(t) : -1, cur, last);
	}
	if(cur > last) return;
	// the engine keeps these only in a seat or a fight (the copy's
	if(!playing
		&& ((cur >= COOP_ANIM_CAR_SIT && cur <= COOP_ANIM_CAR_SIT_P_LO) || cur == COOP_ANIM_BOAT_DRIVE || cur == COOP_ANIM_FIGHT_IDLE)){
		// engine drops them on a ped standing idle): seated copies sit by themselves, the fight stance is in the behaviour sweep
		printf("[COOP] test: sweep skips %d (a seat's or a fight's own)\n", cur);
		cur++;
		if(cur > last) printf("[COOP] test: anim sweep done\n");
		return;
	}
	// VC names some ids after another's clip (the train anims are idle_stance, the right-side crawl and roll are the left's): the copy
	// plays the first id
	if(!playing){
		CAnimBlendAssocGroup *g = CAnimManager::GetAssocGroup(COOP_ANIMGRP_STD);
		CAnimBlendHierarchy *h = g->GetAnimation(cur) ? g->GetAnimation(cur)->hierarchy : nil;
		int dup = -1;
		for(int i = COOP_ANIM_WALK; h && i < cur && dup < 0; i++) if(g->GetAnimation(i) && g->GetAnimation(i)->hierarchy == h) dup = i;
		if(dup >= 0){
			printf("[COOP] test: sweep skips %d (the same clip as %d)\n", cur, dup);
			cur++;
			if(cur > last) printf("[COOP] test: anim sweep done\n");
			return;
		}
	}
	// health: VC's fall and dive anims land it with fall damage, and it died at anim 151
	if(npc){
		t->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
		t->m_fHealth = 100.0f;
		if(t->m_nPedState != COOP_PED_IDLE && t->IsPedInControl()) t->SetIdle();
	}
	CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(t->GetClump(), cur);
	if(!playing){
		if(CoopWithin(NowMs(), phaseAt, 1000)) return;
		a = CAnimManager::BlendAnimation(t->GetClump(), COOP_ANIMGRP_STD, (AnimationId)cur, 8.0f);
		if(!a){
			printf("[COOP] test: sweep skips %d (no anim)\n", cur);
			cur++;
			return;
		}
		a->SetRun();
		a->SetCurrentTime(0.0f);
		playing = true;
		phaseAt = NowMs();
		printf("[COOP] test: sweep on %d len %.2f loop %d partial %d at wall %u\n",
			cur, a->hierarchy->totalLength, (int)!!(a->flags & ASSOC_REPEAT), (int)!!(a->flags & ASSOC_PARTIAL), NowMs());
		return;
	}
	float hold = a && !(a->flags & ASSOC_REPEAT) ? Min(a->hierarchy->totalLength, 3.0f) + 0.5f : 1.5f;
	if(a && CoopElapsed(NowMs(), phaseAt) < hold*1000.0f) return;
	if(a){
		a->flags |= ASSOC_DELETEFADEDOUT;
		a->blendDelta = -8.0f;
	}
	printf("[COOP] test: sweep off %d at wall %u (%s)\n", cur, NowMs(), a ? "stopped" : "had ended");
	playing = false;
	phaseAt = NowMs();
	cur++;
	if(cur > last) printf("[COOP] test: anim sweep done\n");
}

// a clip that is no standard anim, by a number both games give it: its block and place (GameClipId), else its name's (past the walk styles')
static int
TestClipId(CAnimBlendAssociation *a)
{
#ifdef COOP_LOOSE_ANIMS
	return GameClipId(a->hierarchy);
#else
	uint32 h = 2166136261u;
	for(int i = 0; i < 24 && a->hierarchy->name[i]; i++) h = (h ^ (a->hierarchy->name[i] | 0x20)) * 16777619u;
	return 100000 + h % 900000;
#endif
}

// test only: COOP_ANIMWATCH=all watches every ped both games may show, not only the spawned one, and every clip: a standard anim by its
// id, any other by TestClipId (a weapon's, a script's, a gang's), its walk style as 30000 + group. Also "here|gone": when the ped was there.
static void
WatchAll(CPed *p, const char *who, int id)
{
	static struct {
		CPed *p;
		int id;
		uint32 seen;
		int on[10];
	} w[160];
	static uint32 swept;
	uint32 now = NowMs();
	if(swept != now) for(int i = 0; i < (int)ARRAY_SIZE(w); i++) if(w[i].p && !CoopWithin(now, w[i].seen, 300)){
		printf("[COOP] animwatch %s %s %d gone 0 at wall %u\n", MyName(), w[i].id < 0 ? "player" : "npc", w[i].id, w[i].seen);
		w[i].p = nil;
	}
	swept = now;
	if(!p || !p->m_rwObject) return;
	int k = -1;
	for(int i = 0; i < (int)ARRAY_SIZE(w) && k < 0; i++) if(w[i].p == p && w[i].id == id) k = i;
	for(int i = 0; i < (int)ARRAY_SIZE(w) && k < 0; i++) if(!w[i].p){
		k = i;
		w[i].p = p;
		w[i].id = id;
		memset(w[i].on, 0, sizeof(w[i].on));
		printf("[COOP] animwatch %s %s %d here %d at wall %u\n", MyName(), id < 0 ? "player" : who, id, p->GetModelIndex(), now);
	}
	if(k < 0) return;
	w[k].seen = now;
	int is[10] = {};
	int n = 0;
	is[n++] = 30000 + p->m_animGroup;
#ifndef COOP_LOOSE_ANIMS
	// a player is drawn with the very clips the other side sent, whatever walk style its ped has here: the gait clip itself is compared
	if(id < 0){
		CAnimBlendAssociation *gait = nil;
		for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(p->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
			if(CoopAnimIsGait(a->animId) && (!gait || a->blendAmount > gait->blendAmount)) gait = a;
		is[0] = gait && gait->blendAmount >= 0.3f ? TestClipId(gait) : 0;
	}
#endif
	for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(p->GetClump()); a && n < 10; a = RpAnimBlendGetNextAssociation(a)){
		if((a->flags & ASSOC_MOVEMENT) || a->blendAmount < 0.3f || (a->animId >= 0 && CoopAnimIsGait(a->animId))) continue;
		int c = a->animId >= 0 && CoopAnimIsStd(a->animId) ? a->animId : TestClipId(a);
		bool dup = c < 0;
		for(int i = 0; i < n; i++) dup |= is[i] == c;
		if(!dup) is[n++] = c;
	}
	for(int pass = 0; pass < 2; pass++){	// the ended ones, then the started
		int *from = pass ? is : w[k].on, *to = pass ? w[k].on : is;
		for(int i = 0; i < 10; i++){
			bool same = !from[i];
			for(int j = 0; j < 10; j++) same |= from[i] == to[j];
			if(!same) printf("[COOP] animwatch %s %s %d %s %d at wall %u (state %d)\n",
				MyName(), who, id, pass ? "on" : "off", from[i], now, p->m_nPedState);
		}
	}
	memcpy(w[k].on, is, sizeof(is));
}

#ifdef COOP_LOOSE_ANIMS
// test only: COOP_CLIPSWEEP=+ms plays every clip of every anim block, one after another, on this side's player and (host, with
// COOP_SPAWNPED) on the spawned ped at once. COOP_CLIPSWEEP_SLICE=k/n: only every nth block, from the kth (n scenarios side by side). The
// guest goes through them backwards: a copy's block is never in memory for the test's own sake.
static void
ClipSweep(void)
{
	static int block = -1, step, clip, id, slice = 1, slices = 1, played;
	static uint32 phaseAt;
	static bool playing;
	if(!getenv("COOP_CLIPSWEEP") || frames < EnvFrame("COOP_CLIPSWEEP") || block == -2) return;
	CPed *t[2] = { FindPlayerPed(), isHost && TestPed() && CPools::GetPedRef(TestPed()) >= 0 ? TestPed() : nil };
	if(!t[0] || !t[0]->m_rwObject || (isHost && getenv("COOP_SPAWNPED") && !t[1])) return;
	int blocks = *(int *)0xB4EA30;	// CAnimManager::ms_numAnimBlocks
	if(block < 0){
		if(getenv("COOP_CLIPSWEEP_SLICE")) sscanf(getenv("COOP_CLIPSWEEP_SLICE"), "%d/%d", &slice, &slices);
		step = isHost ? slices : -slices;
		block = slice - 1;
		if(!isHost) while(block + slices < blocks) block += slices;
		phaseAt = NowMs();
		if(t[1]){
			t[1]->SetObjective(OBJECTIVE_WAIT_ON_FOOT);
			t[1]->bKindaStayInSamePlace = true;
			t[1]->CharCreatedBy = MISSION_CHAR;
		}
		printf("[COOP] test: clip sweep, slice %d of %d, %d blocks\n", slice, slices, blocks);
	}
	if(t[1]){
		t[1]->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
		t[1]->m_fHealth = 100.0f;
	}
	CAnimBlock *b = (CAnimBlock *)0xB5D4A0 + block;	// CAnimManager::ms_aAnimBlocks
	uint32 since = CoopElapsed(NowMs(), phaseAt);
	if(!playing){
		if(since < 350) return;
		id = COOP_CLIP_FIRST + (block ? block*COOP_CLIP_PER_BLOCK : COOP_CLIP_BLOCKS*COOP_CLIP_PER_BLOCK) + clip;
		CAnimBlendHierarchy *h = GameClip(id);
		if(!h && !b->isLoaded && since < 4000) return;
		if(!h){	// past its last clip, or no such file
			if(!clip) printf("[COOP] test: clip sweep: block %d %.16s not there\n", block, b->name);
			clip = 0;
			block += step;
			phaseAt = NowMs();
			if(block < 0 || block >= blocks){
				block = -2;
				printf("[COOP] test: clip sweep done, %d clips\n", played);
			}
			return;
		}
		if(!clip) printf("[COOP] test: clip sweep: block %d %.16s, %d clips from id %d\n", block, b->name, b->numAnims, id);
		for(int i = 0; i < 2; i++) if(t[i] && t[i]->m_rwObject){
			// as a script's TASK_PLAY_ANIM does: added by its hierarchy, no anim id; every other one on part of the body, as the hand signs are
			CAnimBlendAssociation *a = ((CAnimBlendAssociation *(__cdecl *)(RpClump *, CAnimBlendHierarchy *, int, float))0x4D4410)
				(t[i]->GetClump(), h, ASSOC_REPEAT | (clip & 1 ? ASSOC_PARTIAL : 0), 8.0f);
			if(!a) continue;
			a->animId = -1;
			a->SetRun();
		}
		played++;
		playing = true;
		phaseAt = NowMs();
		return;
	}
	// the first of a block longer: the other side reads the block in first
	if(since < (clip ? 650u : 1500u)) return;
	CAnimBlendHierarchy *h = GameClip(id);
	for(int i = 0; i < 2; i++) if(t[i] && t[i]->m_rwObject)
		for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(t[i]->GetClump()); a; a = RpAnimBlendGetNextAssociation(a))
			if(a->hierarchy == h && a->animId == -1){
				a->flags |= ASSOC_DELETEFADEDOUT;
				a->blendDelta = -8.0f;
			}
	playing = false;
	phaseAt = NowMs();
	clip++;
}
#else
// the same for the games whose anims all belong to an anim group: every anim of every group, a clip two groups or ids share once. The
// spawned ped plays what a ped of the game can: the standard ones, a scene's, a weapon's with that weapon in its hand.
static struct {
	int group, id, slice, slices, played;
	CAnimBlendHierarchy *done[600];
	int numDone;
	uint32 phaseAt;
	bool started, playing, over;
} clipSweep = { 0, 0, 1, 1 };

static void
SweepArmPed(CPed *p, int group)
{
	int weapon = COOP_WEAPON_UNARMED;
	for(int w = 1; w < COOP_WEAPON_TOTALWEAPONS && group != COOP_ANIMGRP_STD; w++) if(GameWeaponAnimGroup(w) == group){
		weapon = w;
		break;
	}
	if(weapon != COOP_WEAPON_UNARMED){
		int model = CWeaponInfo::GetWeaponInfo((eWeaponType)weapon)->m_nModelId;
		if(model > 0){
			CStreaming::RequestModel(model, STREAMFLAGS_DONT_REMOVE);
			CStreaming::LoadAllRequestedModels(false);
		}
		TestGiveWeapon(p, weapon, 100);
	}
	WeaponInHand(p, weapon);
}

static void
SweepNextGroup(void)
{
	clipSweep.group += isHost ? 1 : -1;
	clipSweep.id = 0;
	clipSweep.phaseAt = NowMs();
	if(clipSweep.group >= 0 && clipSweep.group < NUM_ANIM_ASSOC_GROUPS) return;
	clipSweep.over = true;
	printf("[COOP] test: clip sweep done, %d clips\n", clipSweep.played);
}

static void
ClipSweep(void)
{
	auto &c = clipSweep;
	if(!getenv("COOP_CLIPSWEEP") || frames < EnvFrame("COOP_CLIPSWEEP") || c.over) return;
	CPed *t[2] = { FindPlayerPed(), isHost && TestPed() && CPools::GetPedRef(TestPed()) >= 0 ? TestPed() : nil };
	if(!t[0] || !t[0]->m_rwObject || (isHost && getenv("COOP_SPAWNPED") && !t[1])) return;
	if(!c.started){
		c.started = true;
		if(getenv("COOP_CLIPSWEEP_SLICE")) sscanf(getenv("COOP_CLIPSWEEP_SLICE"), "%d/%d", &c.slice, &c.slices);
		c.group = isHost ? 0 : NUM_ANIM_ASSOC_GROUPS - 1;
		c.phaseAt = NowMs();
		if(t[1]){
			t[1]->SetObjective(OBJECTIVE_WAIT_ON_FOOT);
			t[1]->bKindaStayInSamePlace = true;
			t[1]->CharCreatedBy = MISSION_CHAR;
		}
		printf("[COOP] test: clip sweep, slice %d of %d, %d groups\n", c.slice, c.slices, (int)NUM_ANIM_ASSOC_GROUPS);
	}
	if(t[1]){
		t[1]->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
		t[1]->m_fHealth = 100.0f;
		if(t[1]->m_nPedState != COOP_PED_IDLE && t[1]->IsPedInControl()) t[1]->SetIdle();
	}
	CAnimBlendAssocGroup *g = CAnimManager::GetAssocGroup(c.group);
	uint32 since = CoopElapsed(NowMs(), c.phaseAt);
	if(!c.playing){
		if(since < 350) return;
		if(!g->assocList){
			GameGroupHasAnim(c.group, 0);	// asks for its block
			if(since < 4000) return;
			printf("[COOP] test: clip sweep: group %d not there\n", c.group);
			SweepNextGroup();
			return;
		}
		for(; c.id < g->numAssociations; c.id++){
			int id = COOP_ANIM_FIRST(*g) + c.id;
			CAnimBlendAssociation *a = g->GetAnimation(id);
			if(!a || !a->hierarchy || (a->flags & ASSOC_MOVEMENT) || CoopAnimIsGait(id)) continue;
			bool known = false;
			for(int i = 0; i < c.numDone && !known; i++) known = c.done[i] == a->hierarchy;
			// the engine keeps these only in a seat or a fight
			if(known || (id >= COOP_ANIM_CAR_SIT && id <= COOP_ANIM_CAR_SIT_P_LO) || id == COOP_ANIM_BOAT_DRIVE || id == COOP_ANIM_FIGHT_IDLE)
				continue;
			if(c.numDone < (int)ARRAY_SIZE(c.done)) c.done[c.numDone++] = a->hierarchy;
			if((c.group == COOP_ANIMGRP_STD ? c.id : c.group) % c.slices == c.slice - 1) break;
		}
		if(c.id >= g->numAssociations){
			SweepNextGroup();
			return;
		}
		int id = COOP_ANIM_FIRST(*g) + c.id;
		if(t[1]) SweepArmPed(t[1], c.group);
		bool peds = CoopAnimIsStd(id) || GameSceneAnimGroup(id) == c.group
			|| (t[1] && GameWeaponAnimGroup(t[1]->GetWeapon()->m_eWeaponType) == c.group);
		for(int i = 0; i < 2; i++) if(t[i] && t[i]->m_rwObject && (i == 0 || peds)){
			CAnimBlendAssociation *a = CAnimManager::BlendAnimation(t[i]->GetClump(), (AssocGroupId)c.group, (AnimationId)id, 8.0f);
			if(!a) continue;
			a->flags = (a->flags | ASSOC_REPEAT) & ~(ASSOC_FADEOUTWHENDONE | ASSOC_DELETEFADEDOUT);
			a->SetRun();
			a->SetCurrentTime(0.0f);
			if(i == 0) printf("[COOP] test: clip sweep: clip %d is %.23s, group %d anim %d%s\n",
				CoopAnimIsStd(id) ? id : TestClipId(a), a->hierarchy->name, c.group, id, peds ? "" : " (players only)");
		}
		c.played++;
		c.playing = true;
		c.phaseAt = NowMs();
		return;
	}
	// a group's first ones longer: the other side reads its block in first
	if(since < (c.id < 2 ? 1500u : 650u)) return;
	int id = COOP_ANIM_FIRST(*g) + c.id;
	for(int i = 0; i < 2; i++) if(t[i] && t[i]->m_rwObject)
		if(CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(t[i]->GetClump(), id)){
			a->flags |= ASSOC_DELETEFADEDOUT;
			a->blendDelta = -8.0f;
		}
	c.playing = false;
	c.phaseAt = NowMs();
	c.id++;
}
#endif

// test only: COOP_BEHAVESWEEP=npc|me (COOP_BEHAVESWEEP_AT=+ms) makes that ped do what the engine does in play, 6 s apart, the other side's copy
// watched with COOP_ANIMWATCH (anim-sweep.py: every anim must start and end there too, and the copy's engine must not leave its own):
// npc knocked down, hit, diving away, ducking, punching the host, hands up, fleeing, shot dead; me knocked down, hit, punching, jumping.
static void
BehaveSweep(void)
{
	static int step = -1;
	static uint32 at;
	if(!getenv("COOP_BEHAVESWEEP") || frames < EnvFrame("COOP_BEHAVESWEEP_AT")) return;
	bool npc = !strcmp(getenv("COOP_BEHAVESWEEP"), "npc");
	CPed *t = npc ? (TestPed() && CPools::GetPedRef(TestPed()) >= 0 ? TestPed() : nil) : FindPlayerPed();
	if(!t || !t->m_rwObject) return;
	static const char *npcSteps[] = { "knockdown", "dive", "duck", "punch", "handsup", "flee", "die", nil };
	static const char *meSteps[] = { "knockdown", "punch", "jump", nil };
	const char **steps = npc ? npcSteps : meSteps;
	if(step < 0){
		step = 0;
		at = NowMs();
		printf("[COOP] test: behaviour sweep on %s\n", npc ? "npc" : "me");
	}
	if(!steps[step]) return;
	const char *s = steps[step];
	uint32 dt = NowMs() - at;
	// fists: taps
	if(!strcmp(s, "punch") && !npc && dt > 300 && dt < 1800 && !t->bInVehicle) CPad::GetPad(0)->NewState.Circle = (dt / 150) % 2 ? 255 : 0;
	if(!strcmp(s, "jump") && !npc && dt > 300 && dt < 400) CPad::GetPad(0)->NewState.Square = 255;
	if(!strcmp(s, "punch") && npc && dt > 4000 && t->m_objective == OBJECTIVE_KILL_CHAR_ON_FOOT){
		t->SetObjective(OBJECTIVE_WAIT_ON_FOOT);
		t->ClearAttack();
	}
	if(!strcmp(s, "flee") && npc && dt > 3000 && t->m_objective != OBJECTIVE_WAIT_ON_FOOT){
		t->SetObjective(OBJECTIVE_WAIT_ON_FOOT);
		t->SetIdle();
	}
	if(dt < 6000){
		static int started = -1;
		if(started == step) return;
		started = step;
		printf("[COOP] test: behaviour %s at wall %u (state %d)\n", s, NowMs(), t->m_nPedState);
		if(!strcmp(s, "knockdown")) t->SetFall(1500, COOP_ANIM_KO_FRONT, false);
		else if(!strcmp(s, "dive")) t->SetEvasiveDive(FindPlayerPed(), 1);
		else if(!strcmp(s, "duck")) t->SetDuck(2500);
		else if(!strcmp(s, "punch")){
			if(npc){
				WeaponInHand(t, COOP_WEAPON_UNARMED);
				t->SetObjective(OBJECTIVE_KILL_CHAR_ON_FOOT, FindPlayerPed());
			} else WeaponInHand(t, COOP_WEAPON_UNARMED);
		}
		else if(!strcmp(s, "handsup")){	// the host points a pistol at it
			CStreaming::RequestModel(CWeaponInfo::GetWeaponInfo(COOP_WEAPON_COLT45)->m_nModelId, STREAMFLAGS_DONT_REMOVE);
			CStreaming::LoadAllRequestedModels(false);
			TestGiveWeapon(FindPlayerPed(), COOP_WEAPON_COLT45, 100);
			WeaponInHand(FindPlayerPed(), COOP_WEAPON_COLT45);
			t->ReactToPointGun(FindPlayerPed());
		}
		else if(!strcmp(s, "flee")) t->SetFlee(FindPlayerPed(), 3000);
		else if(!strcmp(s, "die")) t->InflictDamage(nil, COOP_WEAPON_COLT45, 1000.0f, PEDPIECE_TORSO, 0);
		return;
	}
	step++;
	at = NowMs();
	if(!steps[step]) printf("[COOP] test: behaviour sweep done\n");
}

bool
Hook_AnimSweep(void)
{
	AnimSweep();
	ClipSweep();
	return false;
}

bool
Hook_BehaveSweep(void)
{
	BehaveSweep();
	return false;
}

bool
Hook_COOP_ANIMWATCH(void)
{
	if(getenv("COOP_ANIMWATCH") && !strcmp(getenv("COOP_ANIMWATCH"), "all")){
		CPedPool *pool = CPools::GetPedPool();
		if(isHost) for(int i = 0; i < pool->GetSize(); i++){
			CPed *p = pool->GetSlot(i);
			if(p && p != proxy && p != FindPlayerPed() && !p->IsPlayer()) WatchAll(p, "npc", pool->GetIndex(p));
		}else for(int i = 0; i < COOP_MIRROR_PEDS && guest.guestActive; i++)
			if(guest.mirrorPeds[i].ped) WatchAll(guest.mirrorPeds[i].ped, "npc", guest.mirrorPeds[i].id);
		WatchAll(FindPlayerPed(), isHost ? "hostplayer" : "guestplayer", isHost ? -1 : -2);
		if(proxy) WatchAll(proxy, isHost ? "guestplayer" : "hostplayer", isHost ? -2 : -1);
		return false;
	}
	if(getenv("COOP_ANIMWATCH")){
		if(isHost){
			if(TestPed() && CPools::GetPedRef(TestPed()) >= 0) WatchAnims(TestPed(), "npc", CPools::GetPedPool()->GetIndex(TestPed()));
			WatchAnims(FindPlayerPed(), "hostplayer", -1);
			if(proxy) WatchAnims(proxy, "guestplayer", -1);
		}else if(guest.guestActive){
			for(int i = 0; i < COOP_MIRROR_PEDS; i++){
				CPed *mp = guest.mirrorPeds[i].ped;
				if(mp && FindPlayerPed() && (mp->GetPosition() - FindPlayerPed()->GetPosition()).MagnitudeSqr() < 60.0f*60.0f)
					WatchAnims(mp, "npc", guest.mirrorPeds[i].id);
			}
			if(proxy) WatchAnims(proxy, "hostplayer", -1);
			WatchAnims(FindPlayerPed(), "guestplayer", -1);
		}
	}
	return false;
}

bool
Hook_COOP_PLAYERANIMLOG(void)
{
	// test only: the local player's and the avatar's anims (blend > 0.2) whenever the set changes, with seat and state
	if(getenv("COOP_PLAYERANIMLOG")){
		struct PL { static void Log(const char *who, CPed *p, char *last){
			if(!p || !p->m_rwObject) return;
			char buf[256]; int o = 0;
			for(CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(p->GetClump()); a
				&& o < 220; a = RpAnimBlendGetNextAssociation(a))
				if(a->blendAmount > 0.2f)
					o += snprintf(buf + o, sizeof(buf) - o, " %d%s", a->animId, (a->flags & ASSOC_PARTIAL) ? "p" : "");
			buf[o] = 0;
			char key[300]; snprintf(key, sizeof(key), "%s|%d|%d", buf, p->m_nPedState, (int)p->bInVehicle);
			if(strcmp(key, last)){ strcpy(last, key); printf("[COOP] anims %s: state %d inVeh %d car %p:%s at wall %u\n",
				who, p->m_nPedState, (int)p->bInVehicle, (void*)p->m_pMyVehicle, buf, NowMs()); }
		} };
		static char lastMe[300], lastAv[300];
		PL::Log("player", FindPlayerPed(), lastMe);
		PL::Log("avatar", proxy, lastAv);
	}
	return false;
}

bool
Hook_COOP_SPOOKOWNED(void)
{
	// test only: the driver of each car the guest owns panics as a ram makes it (CVehicle::InflictDamage: avoid-cars style, top cruise
	// speed), once
	if(getenv("COOP_SPOOKOWNED") && !isHost && frames >= EnvFrame("COOP_SPOOKOWNED")){
		for(int i = 0; i < COOP_MIRROR_VEHS; i++){
			MirrorVeh *m = &guest.mirrorVehs[i];
			if(m->veh && m->owned && m->veh->AutoPilot.m_nDrivingStyle != DRIVINGSTYLE_AVOID_CARS){
				m->veh->AutoPilot.m_nDrivingStyle = DRIVINGSTYLE_AVOID_CARS;
				m->veh->AutoPilot.m_nCruiseSpeed = 30;
				printf("[COOP] test: the driver of owned car %d panics\n", m->id);
			}
		}
	}
	return false;
}

static const char*
TestTaskOf(CPed *p) {
	static char w[24];
	return p->m_nPedState == COOP_PED_FLEE_ENTITY
		|| p->m_nPedState == COOP_PED_FLEE_POS ? "fleeing" : p->m_objective == OBJECTIVE_KILL_CHAR_ON_FOOT ? "attacking"
			: p->m_objective == OBJECTIVE_GOTO_AREA_ON_FOOT ? "going" : p->m_nPedState == COOP_PED_INVESTIGATE ? "looking"
			: p->m_nWaitState != WAITSTATE_FALSE ? (sprintf(w,
			"waiting %d", (int)p->m_nWaitState), w) : "nothing";
}

bool
Hook_COOP_PEDFLEE(void)
{
	// test only: the civilian from COOP_SPAWNPED is given a task (COOP_PEDTASK=kill: attacks the host's player, jack: a mission ped
	// going to drag the guest from the wheel, goto: walks 40 m east, else
	// runs from the host's player for 40 s); said again 3 s after the guest gave it back (does a hand-off end it?)
	if(getenv("COOP_PEDFLEE") && frames >= EnvFrame("COOP_PEDFLEE") && TestPed() && FindPlayerPed()){
		static int stage;
		static uint32 at;
		static CVector from;
		static char was[24];
		// every change, for the log
		if(stage >= 1 && stage <= 3 && strcmp(was, TestTaskOf(TestPed()))){
			strncpy(was, TestTaskOf(TestPed()), sizeof(was) - 1);
			printf("[COOP] test: task ped is %s now (stage %d)\n", was, stage);
		}
		if(stage == 0){
			const char *k = getenv("COOP_PEDTASK");
			TestPed()->bKindaStayInSamePlace = false;
			TestPed()->SetObjective(OBJECTIVE_NONE);
			if(k && !strcmp(k, "kill")) TestPed()->SetObjective(OBJECTIVE_KILL_CHAR_ON_FOOT, FindPlayerPed());
			else if(k && !strcmp(k, "jack") && proxy && proxy->bInVehicle){
				TestPed()->CharCreatedBy = MISSION_CHAR;	// the host's all along: the guest takes none of the script's
				TestPed()->bRespondsToThreats = false;	// as a script's attacker: it does not step out of a car's way
				TestPed()->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, proxy->m_pMyVehicle);
			}
			else if(k && !strcmp(k, "goto")){
				TestPed()->SetObjective(OBJECTIVE_GOTO_AREA_ON_FOOT, TestPed()->GetPosition() + CVector(40.0f, 0.0f, 0.0f));
				TestPed()->SetMoveState(COOP_MOVE_WALK);
			}
			// wait:N: that wait state (VC: 28 lies sunbathing, 24 sits)
			else if(k && !strncmp(k, "wait:", 5)) {
				TestPed()->SetIdle();
				TestPed()->SetMoveState(COOP_MOVE_STILL);
				TestPed()->SetWaitState((eWaitState)atoi(k + 5), nil);
			}
			// obj:N: that objective number as it stands, a place 10 m east (VC 40: on its way to a cash machine; the new owner has no
			// attractor for it)
			else if(k && !strncmp(k, "obj:", 4)){
				TestPed()->m_objective = (eObjective)atoi(k + 4);
				TestPed()->m_nextRoutePointPos = TestPed()->GetPosition() + CVector(10.0f, 0.0f, 0.0f);
			}
			// look: goes to look at a blast 12 m east for 30 s
			else if(k && !strcmp(k, "look"))
				TestPed()->SetInvestigateEvent(EVENT_EXPLOSION, CVector2D(TestPed()->GetPosition() + CVector(12.0f, 0.0f, 0.0f)), 6.0f, 30000,
					0.0f);
			// fire: a fire 8 m east (COOP_SPAWNPEDMODEL=fireman goes to put it out)
			else if(k && !strcmp(k, "fire")) gFireManager.StartFire(TestPed()->GetPosition() + CVector(8.0f, 0.0f, 0.0f), 0.8f, false);
			else TestPed()->SetFlee(FindPlayerPed(), 40000);
			stage = 1;
			printf("[COOP] test: civilian given its task: %s\n", TestTaskOf(TestPed()));
		}else if(stage == 1 && FindOwnedPed(TestPed())) stage = 2;
		// held until the guest takes it
		else if(stage == 1 && getenv("COOP_PEDTASK") && !strncmp(getenv("COOP_PEDTASK"), "obj:", 4)){
			TestPed()->m_objective = (eObjective)atoi(getenv("COOP_PEDTASK") + 4);
			TestPed()->m_nextRoutePointPos = TestPed()->GetPosition() + CVector(10.0f, 0.0f, 0.0f);
		}
		else if(stage == 2 && !FindOwnedPed(TestPed())){
			stage = 3;
			at = NowMs();
			from = TestPed()->GetPosition();
		}
		else if(stage == 3 && (int32)(NowMs() - at) > 3000){
			stage = 4;
			printf("[COOP] test: task ped 3 s after its return: %s, moved %.1f m since\n",
				TestTaskOf(TestPed()), (TestPed()->GetPosition() - from).Magnitude());
		}
	}
	return false;
}

bool
Hook_COOP_OWNPED(void)
{
	// test only (ownership phase 1): take the nearest mirror ped, walk it 6 m east with the engine's own objective, give it back after 6 s
	if(getenv("COOP_OWNPED") && !isHost && guest.guestActive && frames >= EnvFrame("COOP_OWNPED")){
		static MirrorPed *tp;
		static uint32 at;
		static CVector from;
		static int stage;
		if(stage == 0){
			float bd = 40.0f;
			for(int i = 0; i < COOP_MIRROR_PEDS; i++){
				MirrorPed *m = &guest.mirrorPeds[i];
				if(!m->ped || m->ped->bInVehicle) continue;
				float d = (m->ped->GetPosition() - FindPlayerCoors()).Magnitude();
				if(d < bd){
					bd = d;
					tp = m;
				}
			}
			if(tp && RequestOwn(tp)){
				at = NowMs();
				from = tp->ped->GetPosition();
				stage = 1;
				printf("[COOP] test: owning ped %d, %.1f m away\n", tp->id, bd);
			}
		}else if(stage == 1 && (!at || (int32)(NowMs() - at) > 600) && tp->ped && tp->owned){
			// COOP_OWNHOLD: owned and left to itself (what it was doing on the host is its to go on with)
			if(getenv("COOP_OWNHOLD")){
				stage = 2;
				printf("[COOP] test: owned ped %d held, no orders\n", tp->id);
				return false;
			}
			tp->ped->SetObjective(OBJECTIVE_GOTO_AREA_ON_FOOT, from + CVector(6.0f, 0.0f, 0.0f));
			tp->ped->SetMoveState(COOP_MOVE_WALK);
			stage = 2;
			printf("[COOP] test: owned ped %d sent 6 m east\n", tp->id);
		}else if(stage == 2 && (!at || (int32)(NowMs() - at) > 6000)){
			if(tp->ped)
				printf("[COOP] test: owned ped %d walked %.1f m, %s\n",
					tp->id, (tp->ped->GetPosition() - from).Magnitude(), TestTaskOf(tp->ped));
			GiveBackOwn(tp);
			stage = 3;
		}
	}
	return false;
}

bool
Hook_COOP_TESTGRENADE(void)
{
	// test only: the guest's player throws a grenade
	if(getenv("COOP_TESTGRENADE") && !isHost && frames == EnvFrame("COOP_TESTGRENADE") && FindPlayerPed()){
		CProjectileInfo::AddProjectile(FindPlayerPed(), COOP_WEAPON_GRENADE,
			FindPlayerCoors() + FindPlayerPed()->GetForward()*1.0f + CVector(0.0f, 0.0f, 1.0f), 1.0f);
		printf("[COOP] test: guest grenade thrown\n");
	}
	return false;
}

bool
Hook_COOP_TESTFLAME(void)
{
	// test only: the guest's flamethrower fire sweeps the nearest mirrored ped
	if(getenv("COOP_TESTFLAME") && !isHost && frames >= EnvFrame("COOP_TESTFLAME") && frames < EnvFrame("COOP_TESTFLAME") + 20
		&& FindPlayerPed()){
		CPed *near = nil;
		float best = 1e9f;
		for(int i = 0; i < COOP_MIRROR_PEDS; i++){
			CPed *p = guest.mirrorPeds[i].ped;
			if(!p || !PedAlive(p)) continue;
			float d = (p->GetPosition() - FindPlayerPed()->GetPosition()).MagnitudeSqr();
			if(d < best){
				best = d;
				near = p;
			}
		}
		if(near){
			CVector at = near->GetPosition();
			CShotInfo::AddShot(FindPlayerPed(), COOP_WEAPON_FLAMETHROWER, at - CVector(0.0f, 0.5f, 0.0f), at);
		}
	}
	return false;
}

bool
Hook_COOP_TESTFLAME_BURNING(void)
{
	if(getenv("COOP_TESTFLAME") && isHost && TestPed() && TestPed()->m_pFire){
		static bool said;
		if(!said){
			said = true;
			printf("[COOP] test: civilian is burning\n");
		}
	}
	// the fire's damage, not only its flames
	if(getenv("COOP_TESTFLAME") && isHost && TestPed()){
		static bool hurt;
		if(!hurt && TestPed()->m_fHealth < 50.0f){
			hurt = true;
			printf("[COOP] test: the burning civilian is hurt: health %.0f\n", TestPed()->m_fHealth);
		}
	}
	return false;
}

bool
Hook_COOP_TESTCROSS(void)
{
	// test only: the guest holds the cross button for 2 s (before Send)
	if(getenv("COOP_TESTCROSS") && !isHost && frames >= EnvFrame("COOP_TESTCROSS") && frames < EnvFrame("COOP_TESTCROSS") + 60){
		CPad::GetPad(0)->NewState.Cross = 255;
	}
	return false;
}

bool
Hook_COOP_TESTCROSS_HELD(void)
{
	if(getenv("COOP_TESTCROSS") && isHost){
		static bool said;
		if(!said && CCoop::GuestCross()){
			said = true;
			printf("[COOP] test: the guest holds cross\n");
		}
	}
	return false;
}

bool
Hook_COOP_TESTUNDRESS(void)
{
	// test only: what the script's UNDRESS_CHAR / DRESS_CHAR do to the player (the first mission changes the outfit at the hideout)
	if(getenv("COOP_TESTUNDRESS") && isHost && FindPlayerPed()){
		int f = EnvFrame("COOP_TESTUNDRESS");
		CPed *pl = FindPlayerPed();
		if(frames == f && pl->m_rwObject){
			pl->DeleteRwObject();
			CCoop::AvatarUndress();
			CStreaming::RequestSpecialModel(0, COOP_PLAYER_OUTFIT, STREAMFLAGS_DEPENDENCY | STREAMFLAGS_SCRIPTOWNED);
			CWorld::Remove(pl);
			CCoop::CutEvent(CUT_UNDRESS_CHAR, 0, 0, 0, nil, COOP_PLAYER_OUTFIT);
			printf("[COOP] test: player undressed\n");
		}else if(frames == f + 30){
			CStreaming::LoadAllRequestedModels(false);
			pl->m_modelIndex = -1;
			pl->SetModelIndex(0);
			CWorld::Add(pl);
			CCoop::CutEvent(CUT_DRESS_CHAR);
			printf("[COOP] test: player dressed\n");
		}
	}
	return false;
}

bool
Hook_COOP_BURNPED(void)
{
	if(getenv("COOP_BURNPED") && isHost && frames == EnvFrame("COOP_BURNPED") && TestPed()){	// test only: the spawned civilian catches fire
		gFireManager.StartFire(TestPed(), nil, 0.8f, false);
		printf("[COOP] test: civilian set on fire\n");
	}
	return false;
}

bool
Hook_COOP_BURNME(void)
{
	// test only: this side's player catches fire
	if(getenv("COOP_BURNME") && frames == EnvFrame("COOP_BURNME") && FindPlayerPed() && (isHost || guest.guestActive)){
		gFireManager.StartFire(FindPlayerPed(), nil, 0.8f, false);
		printf("[COOP] test: player set on fire\n");
	}
	return false;
}

bool
Hook_COOP_AIM(void)
{
	// test only: a pistol, the target (lock-on) button held, fire every COOP_AIMFIRE frames; COOP_AIMUNTIL=<frame>: the button let go there
	if(getenv("COOP_AIM") && FindPlayerPed() && frames >= EnvFrame("COOP_AIM") && (isHost || guest.guestActive)){
		CPlayerPed *me = FindPlayerPed();
		if(frames == EnvFrame("COOP_AIM")){
			// COOP_AIMWEAPON: another gun
			eWeaponType aw = getenv("COOP_AIMWEAPON") ? (eWeaponType)CoopTestWeapon(atoi(getenv("COOP_AIMWEAPON"))) : COOP_WEAPON_COLT45;
			CStreaming::RequestModel(CWeaponInfo::GetWeaponInfo(aw)->m_nModelId, 0);
			CStreaming::LoadAllRequestedModels(false);
			TestGiveWeapon(me, aw, 500);
			TestInHand(me, aw);	// the player switches to the selected slot itself
			me->MakeChangesForNewWeapon(me->m_nSelectedWepSlot);
			if(proxy){	// face the other player, camera behind: the mouse camera aims (PC), so shots go its way
				float h = CGeneral::GetRadianAngleBetweenPoints(proxy->GetPosition().x, proxy->GetPosition().y, me->GetPosition().x,
					me->GetPosition().y);
				me->m_fRotationCur = me->m_fRotationDest = h;
				me->SetHeading(h);
				TheCamera.SetCameraDirectlyBehindForFollowPed_CamOnAString();
			}
			printf("[COOP] test: aiming a pistol\n");
		}
		if(!getenv("COOP_AIMUNTIL") || frames < EnvFrame("COOP_AIMUNTIL")){
			CPad::GetPad(0)->NewState.RightShoulder1 = 255;
			// COOP_AIMWALK=<x>,<y>: the left stick held that way (-128..127), to walk while aiming
			int sx = 0, sy = 0;
			if(getenv("COOP_AIMWALK") && sscanf(getenv("COOP_AIMWALK"), "%d,%d", &sx, &sy) == 2){
				CPad::GetPad(0)->NewState.LeftStickX = sx;
				CPad::GetPad(0)->NewState.LeftStickY = sy;
			}
			int every = getenv("COOP_AIMFIRE") ? atoi(getenv("COOP_AIMFIRE")) : 0;
			if(every > 0 && frames % every < 3) CPad::GetPad(0)->NewState.Circle = 255;
		}
		static uint32 lastA;
		if(CoopEvery(lastA, 1000)){
			CVector av = proxy ? proxy->GetPosition() : CVector(0.0f, 0.0f, 0.0f);
			printf("[COOP] test aim: aiming %d target %s state %d yaw %.2f pitch %.2f, shot %d at %.1f %.1f %.1f, avatar at %.1f %.1f %.1f\n",
				(int)me->bIsAimingGun, me->m_pPointGunAt ? (me->m_pPointGunAt == proxy ? "the avatar" : "something") : "none",
				me->m_nPedState, me->m_fLookDirection, me->m_fFPSMoveHeading, (int)haveShot, lastShotAt.x, lastShotAt.y, lastShotAt.z, av.x,
				av.y, av.z);
		}
	}
	return false;
}

bool
Hook_COOP_MANUALAIM(void)
{
	// test only: real manual aim. That weapon (6 M16, 7 sniper, 8 rocket launcher), facing the other player; the aim button pressed (the
	// game enters first person on the press, PED_SNIPER_MODE and its camera) and held; fire every COOP_AIMFIRE frames through the game's
	// own first-person shot; COOP_MANUALAIMPITCH=radians tilts that camera (positive up)
	if(getenv("COOP_MANUALAIM") && FindPlayerPed() && frames >= EnvFrame("COOP_MANUALAIM_AT") && (isHost || guest.guestActive)){
		CPlayerPed *me = FindPlayerPed();
		int since = frames - EnvFrame("COOP_MANUALAIM_AT");
		if(since == 0){
			eWeaponType w = (eWeaponType)CoopTestWeapon(atoi(getenv("COOP_MANUALAIM")));
			CStreaming::RequestModel(CWeaponInfo::GetWeaponInfo(w)->m_nModelId, 0);
			CStreaming::LoadAllRequestedModels(false);
			TestGiveWeapon(me, w, 500);
			WeaponInHand(me, w);
			me->MakeChangesForNewWeapon(me->m_nSelectedWepSlot);
			// COOP_MANUALAIM_HEADING=deg (0 north, 90 west): that way instead (a side view for the other side's camera)
			if(proxy || getenv("COOP_MANUALAIM_HEADING")){
				float h = getenv("COOP_MANUALAIM_HEADING") ? DEGTORAD(atof(getenv("COOP_MANUALAIM_HEADING")))
					: CGeneral::GetRadianAngleBetweenPoints(proxy->GetPosition().x,
					proxy->GetPosition().y, me->GetPosition().x, me->GetPosition().y);
				me->m_fRotationCur = me->m_fRotationDest = h;
				me->SetHeading(h);
				TheCamera.SetCameraDirectlyBehindForFollowPed_CamOnAString();
			}
			printf("[COOP] test: manual aim with weapon %d\n", CoopLogWeapon(w));
		}
		if(since >= 20 && (!getenv("COOP_AIMUNTIL") || frames < EnvFrame("COOP_AIMUNTIL"))){
			CPad::GetPad(0)->NewState.RightShoulder1 = 255;	// its first frame is the press
			if(since >= 25 && getenv("COOP_MANUALAIMPITCH"))
				TheCamera.Cams[TheCamera.ActiveCam].Alpha = atof(getenv("COOP_MANUALAIMPITCH"));
			int every = getenv("COOP_AIMFIRE") ? atoi(getenv("COOP_AIMFIRE")) : 0;
			if(since >= 50 && every > 0 && frames % every < 3) CPad::GetPad(0)->NewState.Circle = 255;
		}
		static uint32 lastM;
		if(CoopEvery(lastM, 1000)){
			printf("[COOP] test manual aim: state %d camera mode %d weapon %d, shot %d at %.1f %.1f %.1f\n",
				me->m_nPedState, TheCamera.Cams[TheCamera.ActiveCam].Mode, CoopLogWeapon(me->GetWeapon()->m_eWeaponType), (int)haveShot,
				lastShotAt.x, lastShotAt.y, lastShotAt.z);
		}
	}
	return false;
}

bool
Hook_COOP_LOOK(void)
{
	// test only: the player turns its head, sweeping left and right
	if(getenv("COOP_LOOK") && FindPlayerPed() && frames >= EnvFrame("COOP_LOOK") && (isHost || guest.guestActive)){
		float yaw = FindPlayerPed()->m_fRotationCur + 1.2f*Sin(frames/40.0f);
		FindPlayerPed()->SetLookFlag(yaw, true);
		FindPlayerPed()->SetLookTimer(100);
	}
	return false;
}

bool
Hook_COOP_GLASSTEST(void)
{
	static bool glassDone;
	static uint32 glassSince;
	// test only: the nearest window within 80 m breaks (COOP_GLASSKIND=1 cracks it)
	if(getenv("COOP_GLASSTEST") && !glassDone && FindPlayerPed() && frames >= EnvFrame("COOP_GLASSTEST") && (isHost || guest.guestActive)){
		CObjectPool *op = CPools::GetObjectPool();
		CObject *best = nil;
		float bd = 80.0f;
		for(int i = 0; i < op->GetSize(); i++){
			CObject *o = op->GetSlot(i);
			if(!o || !IsGlass(o->GetModelIndex()) || o->bGlassBroken) continue;
			float d = (o->GetPosition() - FindPlayerCoors()).Magnitude();
			if(d < bd){
				bd = d;
				best = o;
			}
		}
		if(!glassSince) glassSince = NowMs();
		// (VC: the map objects round a player who has just arrived come a few seconds later)
		if(!best && (int32)(NowMs() - glassSince) < 25000) return false;
		glassDone = true;
		if(!best){
			int objs = 0, near = 0;
			float nd = 1e9f;
			const char *nn = "-";
			for(int i = 0; i < op->GetSize(); i++){
				CObject *o = op->GetSlot(i);
				if(!o) continue;
				objs++;
				float d = (o->GetPosition() - FindPlayerCoors()).Magnitude();
				if(d < 80.0f) near++;
				if(d < nd){
					nd = d;
					nn = CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName();
				}
			}
			printf("[COOP] test: no window within 80 m (%d objects, %d within 80 m, nearest %s at %.1f m, area %d)\n",
				objs, near, nn, nd, (int)CoopArea());
		}
		else{
			printf("[COOP] test: window %s at %.0f %.0f %.0f (%.1f m)\n",
				CModelInfo::GetModelInfo(best->GetModelIndex())->GetModelName(), best->GetPosition().x, best->GetPosition().y,
				best->GetPosition().z, bd);
			if(getenv("COOP_GLASSKIND") && atoi(getenv("COOP_GLASSKIND")) == 1) CGlass::WasGlassHitByBullet(best, best->GetPosition());
			else CGlass::WindowRespondsToCollision(best, 1000.0f, CVector(0.0f, 0.0f, 0.0f), best->GetPosition(), false);
		}
	}
	return false;
}

bool
Hook_COOP_TESTFRENZY(void)
{
	// test only: a 20 s pistol rampage, 3 kills; COOP_FRENZYEND=pass passes it after 5 s, else it runs out
	if(getenv("COOP_TESTFRENZY") && isHost && FindPlayerPed()){
		int f = EnvFrame("COOP_TESTFRENZY");
		static uint32 frenzyAt;
		if(frames == f){
			frenzyAt = NowMs();
			CCoop::FrenzyKey("PAGE_00");
			CDarkel::StartFrenzy(COOP_WEAPON_COLT45, 20000, 3, -1, TheText.Get("PAGE_00"), -1, -1, -1, true, false);
			printf("[COOP] test: rampage started\n");
		}
		// 5 s on (150 frames were 0.15 s uncapped)
		if(frenzyAt && (int32)(NowMs() - frenzyAt) > 5000 && getenv("COOP_FRENZYEND") && !strcmp(getenv("COOP_FRENZYEND"), "pass")){
			frenzyAt = 0;
			CDarkel::KillsNeeded = 0;
			printf("[COOP] test: rampage kills done\n");
		}
	}
	return false;
}

bool
Hook_COOP_FRENZYLOG(void)
{
	if(getenv("COOP_FRENZYLOG") && FindPlayerPed() && (isHost || guest.guestActive)){
		static uint32 lastF;
		if(CoopEvery(lastF, 1000)){
			printf("[COOP] frenzy status %d kills %d left %d ms, weapon in hand %d, models %d %d %d %d\n",
				CDarkel::Status, CDarkel::KillsNeeded,
				CDarkel::TimeLimit - (int32)(CTimer::GetTimeInMilliseconds() - CDarkel::TimeOfFrenzyStart),
				FindPlayerPed()->GetWeapon()->m_eWeaponType, CDarkel::ModelToKill, CDarkel::ModelToKill2, CDarkel::ModelToKill3,
				CDarkel::ModelToKill4);
		}
	}
	return false;
}

bool
Hook_COOP_PUNCH(void)
{
	// test only: throw a punch every 45 frames (COOP_PUNCHHOLD: the button held 30 of them, a gun's burst; COOP_PUNCHLOG: the nearest ped, said every 45)
	bool on = getenv("COOP_PUNCH") && FindPlayerPed() && !FindPlayerPed()->InVehicle() && frames >= EnvFrame("COOP_PUNCH")
		&& !(getenv("COOP_PUNCHUNTIL") && frames > EnvFrame("COOP_PUNCHUNTIL")) && (isHost || guest.guestActive);
	CPed *me = FindPlayerPed(), *near = nil;
	// COOP_PUNCHMODEL=<ped model>: only peds of that model are faced and punched (the guest's own follower, standing nearer, took the
	// blows meant for the ped it fights, and each such hit replaced that ped as the one its followers go for)
	int onlyModel = -1;
	if(getenv("COOP_PUNCHMODEL") && !CModelInfo::GetModelInfo(getenv("COOP_PUNCHMODEL"), &onlyModel)) onlyModel = -1;
	// facing the nearest ped every frame, not only while the button is down: the original exe's fist fight turned the player back to the
	// camera between presses
	if(on){
		for(int i = 0; i < CPools::GetPedPool()->GetSize(); i++){
			CPed *q = CPools::GetPedPool()->GetSlot(i);
			if(q && q != me && q != proxy && !q->DyingOrDead() && (onlyModel < 0 || q->GetModelIndex() == onlyModel)
				&& (q->GetPosition() - me->GetPosition()).MagnitudeSqr() < 9.0f
				&& (!near
					|| (q->GetPosition() - me->GetPosition()).MagnitudeSqr() < (near->GetPosition() - me->GetPosition()).MagnitudeSqr()))
				near = q;
		}
		// at the other player, from any distance (the uzi's shots passed 0.48 m beside it, 5 m off)
		if(getenv("COOP_PUNCHAVATAR") && proxy) near = proxy;
		// the mouse camera turns the player its way (the original exe's): behind it, toward the ped (+ PI/2 in VC looked at the player's
		// face and every blow went the other way)
		if(near){
			float h = CGeneral::GetRadianAngleBetweenPoints(near->GetPosition().x, near->GetPosition().y, me->GetPosition().x,
				me->GetPosition().y);
			me->m_fRotationCur = me->m_fRotationDest = h;
			me->SetHeading(h);
			if(TheCamera.Cams[TheCamera.ActiveCam].Using3rdPersonMouseCam())
				TheCamera.Cams[TheCamera.ActiveCam].Beta = COOP_MOUSECAM_BETA_BEHIND(h);
		}
	}
	// with COOP_PUNCHMODEL no blow while no such ped is in reach: a swing at the air hit whoever stood in front
	if(onlyModel >= 0 && !near) on = false;
	if(on && frames % 45 < (getenv("COOP_PUNCHHOLD") ? 30 : 3)){
		// the blow or shot is this weapon's (the game's own number)
		if(getenv("COOP_PUNCHWEAPON") && FindPlayerPed()->GetWeapon()->m_eWeaponType != (eWeaponType)atoi(getenv("COOP_PUNCHWEAPON"))){
			eWeaponType w = (eWeaponType)atoi(getenv("COOP_PUNCHWEAPON"));
			CStreaming::RequestModel(CWeaponInfo::GetWeaponInfo(w)->m_nModelId, 0);
			CStreaming::LoadAllRequestedModels(false);
			// the selected slot too: III's ProcessWeaponSwitch put the fist back the same frame and no blow or shot landed
			FindPlayerPed()->SetCurrentWeapon(FindPlayerPed()->m_nSelectedWepSlot = TestGiveWeapon(FindPlayerPed(), w, 500));
			printf("[COOP] test punch: weapon %d in hand\n", (int)w);
		}
		if(getenv("COOP_PUNCHFIGHT")) CPad::GetPad(0)->NewState.RightShoulder1 = 255;
		// locked on to the other player (the target button's lock-on needs its edge, and III's shots passed 0.5 m beside it unlocked)
		if(getenv("COOP_PUNCHAVATAR") && getenv("COOP_PUNCHFIGHT") && proxy && me->m_pPointGunAt != proxy) me->SetWeaponLockOnTarget(proxy);
		// VC: the fire button, held three frames (SetAttack(nil) set the attack state and played nothing here)
		CPad::GetPad(0)->NewState.Circle = 255;
		if(frames % 45 == 0 && getenv("COOP_PUNCHLOG"))
			printf("[COOP] test punch: nearest ped %s at %.1f m, state %d, facing %.2f %.2f, camera front %.2f %.2f\n",
				near ? "yes" : "none", near ? (near->GetPosition() - me->GetPosition()).Magnitude() : -1.0f,
				near ? (int)near->m_nPedState : -1, me->GetForward().x, me->GetForward().y, TheCamera.Cams[TheCamera.ActiveCam].Front.x,
				TheCamera.Cams[TheCamera.ActiveCam].Front.y);
		// COOP_PUNCHFIGHT: at the ped, the fist fight (FightStrike) as a player facing a ped throws it; nil is a swing (FireMelee)
		if(frames % 45 == 0)
		printf("[COOP] test punch\n");
	}
	return false;
}

}	// namespace CoopTest
