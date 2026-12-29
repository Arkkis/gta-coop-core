// Test hooks about vehicles: spawning, driving, damage, ownership and the soak's random traffic.
// A test build only (coop_test.h).
#include "coop_internal.h"
#include "coop_test_access.h"
#include "cooptest_internal.h"
#ifdef _WIN32
#include <psapi.h>	// GetProcessMemoryInfo (kernel32's K32 entry from Windows 7 on)
#endif

namespace CoopTest {

// test only (guest): a car, a ped and an object of this game's own, as another mod would make them; co-op must share them with the host
// (coop_guestcar.cpp, coop_guestspawn.cpp), and take the ped and the object away there when they are removed here.
// COOP_LOCALCAR_SIT: the player is put at its wheel at once, as a trainer does;
// COOP_LOCALCAR_MODEL: another land vehicle's model id
bool
Hook_COOP_LOCALCAR(void)
{
	static int32 veh, ped, obj;
	static uint32 madeAt;
	static bool said;
	static CVector at;
	if(isHost || !FindPlayerPed()) return false;
	if(!madeAt){
		if(frames < EnvFrame("COOP_LOCALCAR")) return false;
		const char *other = getenv("COOP_LOCALCAR_MODEL");
		int model = other ? atoi(other) : COOP_MODEL_STALLION;
		CStreaming::RequestModel(model, STREAMFLAGS_DONT_REMOVE);
		CStreaming::RequestModel(COOP_MODEL_MALE01, STREAMFLAGS_DONT_REMOVE);
		int objModel = -1;	// a street object's: every game has one with a collision model
		CModelInfo::GetModelInfo("barrel4", &objModel);
		if(objModel >= 0) CStreaming::RequestModel(objModel, STREAMFLAGS_DONT_REMOVE);
		CTimer::Stop();
		CStreaming::LoadAllRequestedModels(false);
		CTimer::Update();
		at = FindPlayerCoors() + CVector(6.0f, 4.0f, 0.5f);
		CVehicle *v = GameNewVehicle(model, RANDOM_VEHICLE);
		v->SetPosition(at);
		v->SetStatus(STATUS_ABANDONED);
		CWorld::Add(v);
		CPed *p = new CCivilianPed(PEDTYPE_CIVMALE, COOP_MODEL_MALE01);
		p->SetPosition(at + CVector(0.0f, -4.0f, 0.5f));
		CWorld::Add(p);
		if(getenv("COOP_LOCALCAR_SIT")){
			FindPlayerPed()->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, v);
			FindPlayerPed()->WarpPedIntoCar(v);
		}
		if(objModel >= 0){
			CObject *o = new CObject(objModel, true);
			o->ObjectCreatedBy = MISSION_OBJECT;
			o->SetPosition(at + CVector(-4.0f, 4.0f, 1.0f));
			CWorld::Add(o);
			obj = CPools::GetObjectRef(o);
		}
		veh = CPools::GetVehiclePool()->GetIndex(v);
		ped = CPools::GetPedPool()->GetIndex(p);
		madeAt = NowMs();
		printf("[COOP] test: local car %d and ped %d made, object %d (model %d)\n", veh, ped, obj, objModel);
		return false;
	}
	if(said || (int32)(NowMs() - madeAt) < 10000) return false;
	said = true;
	CVehicle *v = CPools::GetVehicle(veh);
	CPed *p = CPools::GetPed(ped);
	bool shared = v && CCoop::IsMirror(v) && v->bIsVisible && v->bUsesCollision && (v->GetPosition() - at).Magnitude2D() < 3.0f;
	MirrorPed *m = p ? FindMirrorPed(p) : nil;
	bool pedShared = m && m->owned && p->bIsVisible && p->bUsesCollision;
	CObject *o = obj ? CPools::GetObjectPool()->GetAt(obj) : nil;
	printf("[COOP] test: local car shared %d driven %d ped shared %d object kept %d after 10 s (car %s, ped %s)\n",
		(int)shared, (int)(v && v->pDriver == FindPlayerPed()), (int)pedShared, (int)(o && o->bIsVisible && o->bUsesCollision), v ? "there" : "gone",
		p ? "there" : "gone");
	if(p) CPopulation::RemovePed(p);
	if(!o) return false;
	CWorld::Remove(o);
	CWorld::RemoveReferencesToDeletedObject(o);
	delete o;
	return false;
}

// COOP_SOAK=1 (both sides, test only): hours of unattended play on a seeded schedule (COOP_SEED), for leaks and slow breakage a short
// scenario never reaches: each side drives (the traffic AI at the wheel), walks, teleports across the islands and shoots; the host sets off
// blasts at street cars, starts a random story mission every 10 min and puts a car beside a guest on foot; the guest drops the link every
// 30 min (both host and join again). One "soak:" line a minute (pools, memory, mirrors, ownership, events, frame times): tools/soak-check.py
static bool soakDrive;
static uint32 soakStart;	// the soak wants the traffic AI to drive this player's car (the COOP_AUTODRIVE block)
static uint32 soakRand = 1;
static uint32
SoakRand(uint32 n)
{
	soakRand = soakRand*1103515245u + 12345u;
	return (soakRand >> 8) % n;
}
static CVehicle *
SoakSpawnCar(const CVector &near)
{
	static const char *models[] = { "kuruma",
		"sentinel", "stallion", "banshee", "esperant", "manana", "idaho", "landstal", "taxi", "mule", "stinger", "infernus", "patriot",
		"perennial", "cheetah" };
	int id;
	if(!CModelInfo::GetModelInfo(models[SoakRand(ARRAY_SIZE(models))], &id)) return nil;
	if(CPools::GetVehiclePool()->GetNoOfUsedSpaces() > CPools::GetVehiclePool()->GetSize() - 12) return nil;
	CStreaming::RequestModel(id, 0);
	CStreaming::LoadAllRequestedModels(false);
	CVector pos = near;
	pos.z = CWorld::FindGroundZFor3DCoord(pos.x, pos.y, pos.z + 3.0f, nil);
	if(pos.z < -50.0f) return nil;
	CAutomobile *car = new CAutomobile(id, RANDOM_VEHICLE);	// the population removes it like any street car once nobody is near
	pos.z += car->GetDistanceFromCentreOfMassToBaseOfModel();
	car->SetPosition(pos);
	car->SetHeading(DEGTORAD((float)SoakRand(360)));
	car->SetStatus(STATUS_ABANDONED);
	car->m_nDoorLock = CARLOCK_UNLOCKED;
	CWorld::Add(car);
	return car;
}
static void
SoakStopCar(CVehicle *v)	// the traffic AI at the wheel brakes first, as a player would: nobody gets out of a moving car (CanPedExitCar)
{
	if(!v || v->pDriver != FindPlayerPed()) return;
	v->AutoPilot.m_nCruiseSpeed = 0;
	v->AutoPilot.m_nCarMission = MISSION_NONE;
}
static void
SoakStats(void)
{
	static uint32 since, framesThen, worstGap, lastFrameMs;
	uint32 now = NowMs();
	if(lastFrameMs && (int32)(now - lastFrameMs) > (int32)worstGap) worstGap = now - lastFrameMs;
	lastFrameMs = now;
	if(!since){
		since = now;
		framesThen = frames;
		return;
	}
	if((int32)(now - since) < 60000) return;
	long rss = 0, heap = 0, inuse = -1;
#ifdef __linux__
	if(FILE *f = fopen("/proc/self/statm", "r")){
		long a, b;
		if(fscanf(f, "%ld %ld", &a, &b) == 2) rss = b * (sysconf(_SC_PAGESIZE) / 1024) / 1024;
		fclose(f);
	}
	// what the heap holds in use (RSS also counts freed pages it kept)
	{
		struct mallinfo2 mi = mallinfo2();
		heap = (long)(mi.uordblks / (1024*1024));
		inuse = heap;
	}
#elif defined(_WIN32)
	// the working set, and the committed private bytes in place of the heap (the game's own allocator, the CRT's and the plugins' together;
	// PagefileUsage, which Wine fills, where PrivateUsage stays 0)
	PROCESS_MEMORY_COUNTERS pm = { sizeof(pm) };
	if(GetProcessMemoryInfo(GetCurrentProcess(), &pm, sizeof(pm))){
		rss = (long)(pm.WorkingSetSize / (1024*1024));
		heap = (long)(pm.PagefileUsage / (1024*1024));
	}
	// what the heaps hold in use: committed bytes are a high-water mark (a heap keeps the pages it freed), so growth is judged on the busy blocks
	{
		HANDLE heaps[64];
		DWORD n = GetProcessHeaps(ARRAY_SIZE(heaps), heaps);
		uint64 busy = 0;
		for(DWORD i = 0; i < n && i < ARRAY_SIZE(heaps); i++){
			if(!HeapLock(heaps[i])) continue;
			PROCESS_HEAP_ENTRY e = {};
			while(HeapWalk(heaps[i], &e))
				if(e.wFlags & PROCESS_HEAP_ENTRY_BUSY) busy += e.cbData;
			HeapUnlock(heaps[i]);
		}
		inuse = (long)(busy / (1024*1024));
	}
#endif
	int mp = 0, mv = 0;
	for(int i = 0; i < COOP_MIRROR_PEDS; i++) if(guest.mirrorPeds[i].ped) mp++;
	for(int i = 0; i < COOP_MIRROR_VEHS; i++) if(guest.mirrorVehs[i].veh) mv++;
	printf("[COOP] soak: %u s, rss %ld MB, heap %ld MB, streaming %d MB, peds %d/%d, cars %d/%d, objects %d/%d, ptrnodes %d/%d, entryinfo %d/%d, dummies %d/%d, audio objects %d/%d, mirrors %d peds %d cars, owned %d, events queued %d, fps %.1f, worst frame %u ms, wanted %d, linked %d, mission %d, inuse %ld MB\n",
		(now - soakStart) / 1000, rss, heap, (int)(CStreaming::ms_memoryUsed / (1024*1024)), CPools::GetPedPool()->GetNoOfUsedSpaces(),
		CPools::GetPedPool()->GetSize(), CPools::GetVehiclePool()->GetNoOfUsedSpaces(), CPools::GetVehiclePool()->GetSize(),
		CPools::GetObjectPool()->GetNoOfUsedSpaces(), CPools::GetObjectPool()->GetSize(), CPools::GetPtrNodePool()->GetNoOfUsedSpaces(),
		CPools::GetPtrNodePool()->GetSize(), CPools::GetEntryInfoNodePool()->GetNoOfUsedSpaces(), CPools::GetEntryInfoNodePool()->GetSize(),
		CPools::GetDummyPool()->GetNoOfUsedSpaces(), CPools::GetDummyPool()->GetSize(),
		CPools::GetAudioScriptObjectPool()->GetNoOfUsedSpaces(), CPools::GetAudioScriptObjectPool()->GetSize(), mp, mv, host.numOwned,
		EventsQueued(), (frames - framesThen) * 1000.0f / (now - since), worstGap,
		FindPlayerPed() ? FindPlayerPed()->m_pWanted->GetWantedLevel() : -1, (int)(coopState == COOP_LINKED),
		(int)CTheScripts::IsPlayerOnAMission(), inuse);
	since = NowMs();	// the walk's own time is not a frame gap
	lastFrameMs = since;
	framesThen = frames;
	worstGap = 0;
}
static void
Soak(void)
{
	static int phase = -1;	// 0 drive, 1 on foot, 2 teleport
	static uint32 phaseUntil, stepAt, lastMission, lastDrop, lastBoom, lastCarFor, footSince;
	static int stage;
	if(!getenv("COOP_SOAK") || !localSettled) return;
	CPlayerPed *me = FindPlayerPed();
	uint32 now = NowMs();
	if(!soakStart){
		soakStart = now;
		soakRand = (getenv("COOP_SEED") ? atoi(getenv("COOP_SEED")) : 1) * 2 + isHost;
		lastMission = lastDrop = now;
		printf("[COOP] soak: started\n");
	}
	// the default is half the free memory: a cache that never evicts on a big box
	{
		static bool capped;
		if(!capped && getenv("COOP_STREAMMB")){
			capped = true;
			CStreaming::ms_memoryAvailable = atoi(getenv("COOP_STREAMMB")) * 1024 * 1024;
			printf("[COOP] soak: streaming budget %s MB\n", getenv("COOP_STREAMMB"));
		}
	}
	SoakStats();
	if(!me || CCutsceneMgr::IsRunning()) return;
	bool active = isHost || guest.guestActive;
	if(!active) return;
	me->m_bCanBeDamaged = false;	// with COOP_GOD this is a stroll, not a survival test: death and arrest flows have their own scenarios
	if(isHost && CoopEveryAt(now, lastMission, 600000)){
		int n = FIRST_STORY_MISSION + SoakRand(COOP_SOAK_MISSIONS);
		printf("[COOP] soak: mission %d started\n", n);
		LaunchMissionScript(n);
	}
	if(!isHost && coopState == COOP_LINKED && CoopEveryAt(now, lastDrop, 1800000)){
		printf("[COOP] soak: link dropped\n");
		CloseSocket();
		return;
	}
	if(isHost && CoopEveryAt(now, lastBoom, 25000)){	// a blast at a street car within 60 m: wrecks, fires, dead peds, the police
		CVehicle *best = nil;
		float bd = SQR(60.0f);
		CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
		for(int i = 0; i < vp->GetSize(); i++){ CVehicle *v = vp->GetSlot(i);
			if(!v || v == FindPlayerVehicle() || CCoop::IsGuestCar(v) || v->VehicleCreatedBy != RANDOM_VEHICLE || !v->IsCar()) continue;
			float d = (v->GetPosition() - me->GetPosition()).MagnitudeSqr(); if(d > SQR(15.0f) && d < bd){ bd = d; best = v; } }
		if(best){
			CExplosion::AddExplosion(best, me, COOP_EXPLOSION_CAR, best->GetPosition(), 0);
			printf("[COOP] soak: blast at car %d\n", CPools::GetVehiclePool()->GetIndex(best));
		}
	}
	if(isHost && host.sensor && host.guestCurVeh < 0 && CoopEveryAt(now, lastCarFor, 20000)){	// a car for the guest on foot
		CVector at = host.sensor->GetPosition() + CVector(4.0f, 0.0f, 0.0f);
		if(SoakSpawnCar(at)) printf("[COOP] soak: a car beside the guest\n");
	}
	if(!phaseUntil || CoopElapsed(now, phaseUntil) >= 0){
		phase = SoakRand(10) < 5 ? 0 : SoakRand(10) < 6 ? 1 : 2;
		phaseUntil = now + 40000 + SoakRand(80000);
		stage = 0;
		stepAt = now;
		soakDrive = false;
		printf("[COOP] soak: phase %s for %d s\n",
			phase == 0 ? "drive" : phase == 1 ? "on foot" : "teleport", (int)(phaseUntil - now) / 1000);
	}
	if((int32)(now - stepAt) < 0) return;
	char buf[96];
	switch(phase){
	case 0:	// drive: a car (spawned on the host, the nearest mirror on the guest), then the traffic AI at the wheel
		if(me->InVehicle()){
			soakDrive = me->m_pMyVehicle->pDriver == me;
			stepAt = now + 5000;
			break;
		}
		// no car came: next phase
		if(stage++ > 6){
			phaseUntil = now;
			break;
		}
		if(isHost && stage == 1) SoakSpawnCar(me->GetPosition() + me->GetForward()*5.0f);
		strcpy(buf, "");
		RunStep("enter", buf);
		stepAt = now + 4000;
		break;
	case 1:	// on foot: out of the car, run about, the guest shoots the nearest street ped now and then
		if(me->InVehicle()){
			soakDrive = false;
			SoakStopCar(me->m_pMyVehicle);
			strcpy(buf, "");
			RunStep("exit", buf);
			stepAt = now + 3000;
			footSince = now;
			break;
		}
		CPad::GetPad(0)->NewState.LeftStickY = -128;
		CPad::GetPad(0)->NewState.LeftStickX = 40;
		if(!isHost && CoopLongAgo(now, footSince, 8000) && SoakRand(100) < 2){
			strcpy(buf, "1");
			RunStep("kill", buf);
		}
		break;
	case 2: {	// teleport: on foot to a road somewhere on the three islands (streaming, island collision, mirrors coming and going)
		static const float spots[][3] = {
			{1100,-700,15}, {900,-400,15}, {1300,-500,30}, {1100,-100,15}, {1000,-950,15}, {300,-500,26}, {100,-1100,25}, {-100,-300,30},
			{450,-1300,25}, {100,-600,20}, {-700,-100,20}, {-1000,200,25}, {-800,-600,15}, {-600,500,20}
		};
		if(me->InVehicle()){
			soakDrive = false;
			SoakStopCar(me->m_pMyVehicle);
			strcpy(buf, "");
			RunStep("exit", buf);
			stepAt = now + 3000;
			break;
		}
		if(stage++ == 0){
			const float *p = spots[SoakRand(ARRAY_SIZE(spots))];
			snprintf(buf, sizeof buf, "%.0f,%.0f,%.0f", p[0], p[1], p[2]);
			printf("[COOP] soak: teleport to %s\n", buf);
			RunStep("road", buf);
		}
		stepAt = now + 5000;
		break;
	}
	}
}


bool
Hook_Soak(void)
{
	Soak();
	return false;
}

bool
Hook_COOP_HITGUESTCAR(void)
{
	// test only (host): a hit on the copy of the guest's car (what only the host sees: dmgToGuestCar); COOP_HITGUESTCARDMG=<health>: its size (300)
	{
		static bool hit;
		if(getenv("COOP_HITGUESTCAR") && isHost && !hit && frames >= EnvFrame("COOP_HITGUESTCAR")){
			hit = true;
			CVehicle *gv = GuestCar();
			float dmg = getenv("COOP_HITGUESTCARDMG") ? atof(getenv("COOP_HITGUESTCARDMG")) : 300.0f;
			if(gv) gv->InflictDamage(FindPlayerPed(), COOP_WEAPON_COLT45, dmg);
			printf("[COOP] test: hit the guest's car %d for %.0f (seated here %d)\n", host.guestCurVeh, dmg, gv != nil);
		}
	}
	return false;
}

bool
Hook_AuditSkyJumps(void)
{
	if(coopAudit && CCoop::IsGuest()){	// the sky should change smoothly: count frame-to-frame jumps of its colour
		static int lastR = -1, lastG, lastB, jumps;
		static uint32 since;
		int r = CTimeCycle::GetSkyTopRed(), g = CTimeCycle::GetSkyTopGreen(), b = CTimeCycle::GetSkyTopBlue();
		if(lastR >= 0 && Abs(r - lastR) + Abs(g - lastG) + Abs(b - lastB) > 6) jumps++;
		lastR = r;
		lastG = g;
		lastB = b;
		if(!since) since = NowMs();
		if(CoopElapsed(NowMs(), since) > 10000){
			printf("[COOP] sky jumps in 10 s: %d (sky %d %d %d, clock %02d:%02d, weather %d->%d %.2f)\n",
				jumps, r, g, b, CClock::GetHours(), CClock::GetMinutes(), CWeather::OldWeatherType, CWeather::NewWeatherType,
				CWeather::InterpolationValue);
			jumps = 0;
			since = NowMs();
		}
	}
	return false;
}

bool
Hook_AuditHostCars(void)
{
	if(coopAudit && isHost && FindPlayerPed()){
		static uint32 lastHA;
		if(CoopEvery(lastHA, 3000)){
			CVehicle *hv = FindPlayerVehicle();
			{
				CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
				for(int i = 0; i < vp->GetSize(); i++){
					CVehicle *q = vp->GetSlot(i);
					if(q && !IsProxyEntity(q) && (q->GetPosition() - FindPlayerCoors()).Magnitude() < 30.0f)
						printf("[COOP] host has car %s at %.0f %.0f %.0f: collision %d, status %d, locked %d lock %d, driver %s, passengers %d\n",
							CModelInfo::GetModelInfo(q->GetModelIndex())->GetModelName(), q->GetPosition().x, q->GetPosition().y,
							q->GetPosition().z, (int)q->bUsesCollision, (int)q->GetStatus(), (int)q->bIsLocked, (int)q->m_nDoorLock,
							q->pDriver ? CModelInfo::GetModelInfo(q->pDriver->GetModelIndex())->GetModelName() : "-",
							(int)q->m_nNumPassengers);
				}
			}
			printf("[COOP] host at %.0f %.0f %.0f, vehicle %s, state %d, cutscene %d, script %d, fade %.0f fading %d\n",
				FindPlayerCoors().x, FindPlayerCoors().y, FindPlayerCoors().z,
				hv ? CModelInfo::GetModelInfo(hv->GetModelIndex())->GetModelName() : "none", FindPlayerPed()->m_nPedState,
				(int)CCutsceneMgr::IsRunning(), (int)CTheScripts::IsPlayerOnAMission(), TheCamera.m_fFLOATingFade,
				(int)TheCamera.m_bFading);
		}
	}
	return false;
}

bool
Hook_COOP_PEDCARLOG(void)
{
	if(getenv("COOP_PEDCARLOG") && !isHost && guest.guestActive){	// test only: mirrored peds that are in or going to a car
		static uint32 lastPC;
		if(CoopEvery(lastPC, 700)){
			for(int i = 0; i < COOP_MIRROR_PEDS; i++)
				if(guest.mirrorPeds[i].ped && (guest.mirrorPeds[i].ped->bInVehicle || EngineDriven(guest.mirrorPeds[i].ped)))
				{
					CPed *mp = guest.mirrorPeds[i].ped;
					printf("[COOP] mirror ped %d: state %d inVeh %d entering %d exiting %d\n",
						guest.mirrorPeds[i].id, mp->m_nPedState, (int)mp->bInVehicle, (int)guest.mirrorPeds[i].entering,
						(int)guest.mirrorPeds[i].exiting);
					// the driver's lean into a turn: the engine plays it here from the mirrored steering
					if(mp->bInVehicle && mp->m_pMyVehicle && mp->m_pMyVehicle->pDriver == mp){
						CAnimBlendAssociation *l = RpAnimBlendClumpGetAssociation(mp->GetClump(), COOP_ANIM_CAR_DRIVE_LEFT),
							*r = RpAnimBlendClumpGetAssociation(mp->GetClump(), COOP_ANIM_CAR_DRIVE_RIGHT);
						printf("[COOP] mirror driver %d: steer %.2f lean left %.2f right %.2f\n",
							guest.mirrorPeds[i].id, mp->m_pMyVehicle->m_fSteerAngle, l ? l->blendAmount : 0.0f, r ? r->blendAmount : 0.0f);
					}
				}
		}
	}
	return false;
}

bool
Hook_COOP_DOORLOG(void)
{
	// test only: twice a second, my car's doors (driver, passenger, rear left, rear right: 0-255 open) and how often the other player's
	// door was put on it (a door that keeps banging counts up)
	CPed *me = FindPlayerPed();
	if(getenv("COOP_DOORLOG") && me && me->bInVehicle && me->m_pMyVehicle){
		static uint32 lastDL;
		if(CoopEvery(lastDL, 500)){
			uint8 d[4];
			ReadDoors(me->m_pMyVehicle, d);
			printf("[COOP] test: doors %d %d %d %d, seat %s, remote door sets %u, speed %.2f\n", d[0], d[1], d[2], d[3],
				me->m_pMyVehicle->pDriver == me ? "driver" : "passenger", testRemoteDoorSets, me->m_pMyVehicle->m_vecMoveSpeed.Magnitude());
		}
	}
	return false;
}

bool
Hook_COOP_VEHSTATE(void)
{
	if(getenv("COOP_VEHSTATE") && !isHost && guest.guestActive){	// test only: the look of the mirrored car nearest to me
		static uint32 lastVS;
		if(CoopEvery(lastVS, 2000)){
			for(int i = 0; i < COOP_MIRROR_VEHS; i++){
				MirrorVeh *b = &guest.mirrorVehs[i];
				if(!b->veh || !b->veh->IsCar()) continue;
				CAutomobile *a = (CAutomobile*)b->veh;
				if(a->m_fHealth >= 999.0f && !a->bLightsOn && !a->m_pCarFire) continue;	// only cars that look different from new
				printf("[COOP] mirror car %d: health %.0f lights %d fire %d door0 %d bumper %d panel1 %d lightFL %d status %d\n",
					b->id, a->m_fHealth, (int)a->bLightsOn, a->m_pCarFire != nil, a->Damage.GetDoorStatus(DOOR_FRONT_LEFT),
					a->Damage.GetPanelStatus(VEHBUMPER_FRONT), a->Damage.GetPanelStatus(VEHPANEL_FRONT_RIGHT),
					a->Damage.GetLightStatus(VEHLIGHT_FRONT_LEFT), a->GetStatus());
			}
		}
	}
	return false;
}

bool
Hook_COOP_HOSTREVERSE(void)
{
	// test only: the host backs up
	if(getenv("COOP_HOSTREVERSE") && isHost && frames >= EnvFrame("COOP_HOSTREVERSE") && FindPlayerVehicle())
		CPad::GetPad(0)->NewState.Square = 255;
	return false;
}

bool
Hook_COOP_HOSTCANNON(void)
{
	// test only: the host sprays / fires its car gun
	if(getenv("COOP_HOSTCANNON") && isHost && frames >= EnvFrame("COOP_HOSTCANNON") && FindPlayerVehicle()){
		CPad::GetPad(0)->NewState.Circle = 255;
		CPad::GetPad(0)->NewState.RightStickX = 60;
	}
	return false;
}

bool
Hook_COOP_TURRETMOUSE(void)
{
	// test only: this side's mouse moves sideways (turns a car gun it works)
	if(getenv("COOP_TURRETMOUSE") && FindPlayerVehicle() && frames >= EnvFrame("COOP_TURRETMOUSE") && (isHost || guest.guestActive))
		CPad::GetPad(0)->NewMouseControllerState.x = atof(getenv("COOP_TURRETMOUSE"));
	return false;
}

bool
Hook_COOP_DRIVEGUN(void)
{
	// test only: the guest turns its car gun
	if(getenv("COOP_DRIVEGUN") && guest.guestActive && FindPlayerVehicle() && frames >= EnvFrame("COOP_DRIVEGUN"))
		CPad::GetPad(0)->NewState.RightStickX = atoi(getenv("COOP_DRIVEGUN"));
	return false;
}

bool
Hook_COOP_DRIVEFIRE(void)
{
	// test only: ... and fires it every 2 s
	if(getenv("COOP_DRIVEFIRE") && guest.guestActive && FindPlayerVehicle() && frames >= EnvFrame("COOP_DRIVEFIRE") && frames % 60 == 0)
		CPad::GetPad(0)->NewState.Circle = 255;
	return false;
}

bool
Hook_COOP_AUTODRIVE(void)
{
	// test only (videos): the traffic AI drives the car this player sits in, cruising the road network
	if((soakDrive || getenv("COOP_AUTODRIVE") && frames >= EnvFrame("COOP_AUTODRIVE")) && FindPlayerVehicle()
		&& FindPlayerVehicle()->pDriver == FindPlayerPed() && (isHost || Predicting(FindPlayerVehicle()))){
		CVehicle *v = FindPlayerVehicle();
		if(v->GetStatus() != STATUS_PHYSICS || v->AutoPilot.m_nCarMission != MISSION_CRUISE){
			CCarCtrl::JoinCarWithRoadSystem(v);
			v->SetStatus(STATUS_PHYSICS);
			v->AutoPilot.m_nCarMission = MISSION_CRUISE;
			v->AutoPilot.m_nCruiseSpeed = getenv("COOP_AUTOSPEED") ? atoi(getenv("COOP_AUTOSPEED")) : 12;
			v->AutoPilot.m_nDrivingStyle = DRIVINGSTYLE_STOP_FOR_CARS;
			v->bEngineOn = true;
			autoDriving = true;
			printf("[COOP] test: the traffic AI drives my car (cruise %d)\n", v->AutoPilot.m_nCruiseSpeed);
		}
	}
	return false;
}

bool
Hook_COOP_FLIPMYCAR(void)
{
	// test only: the car this player drives lands on its roof (either side)
	if(getenv("COOP_FLIPMYCAR") && frames == EnvFrame("COOP_FLIPMYCAR") && FindPlayerVehicle()
		&& FindPlayerVehicle()->pDriver == FindPlayerPed()){
		CVehicle *v = FindPlayerVehicle();
		CWorld::Remove(v);
		v->GetMatrix().GetUp() = -v->GetUp();
		v->GetMatrix().GetRight() = -v->GetRight();
		v->GetMatrix().GetPosition().z += 1.5f;
		CWorld::Add(v);
		printf("[COOP] test: my car flipped\n");
	}
	return false;
}

bool
Hook_COOP_HOSTGAS(void)
{
	// test only: floor it with a little steering (+N = N ms after entering, as the other hooks)
	if(getenv("COOP_HOSTGAS") && frames >= EnvFrame("COOP_HOSTGAS")){
		TestDrivePedals(CPad::GetPad(0), 255);
		CPad::GetPad(0)->NewState.LeftStickX = TestSteerFrom(getenv("COOP_HOSTSTEER"), 25);
		if(frames % 150 == 0 && FindPlayerPed())
			printf("[COOP] test: gas pressed: in vehicle %d (status %d), speed %.2f, controls disabled %x\n",
				(int)!!FindPlayerVehicle(), FindPlayerVehicle() ? FindPlayerVehicle()->GetStatus() : -1,
				FindPlayerVehicle() ? FindPlayerVehicle()->m_vecMoveSpeed.Magnitude() : 0.0f, CPad::GetPad(0)->DisablePlayerControls);
	}
	return false;
}

bool
Hook_COOP_TESTDETONATE(void)
{
	// test only: the guest presses fire with the detonator in hand
	if(getenv("COOP_TESTDETONATE") && !isHost && guest.guestActive && frames >= EnvFrame("COOP_TESTDETONATE")
		&& frames < EnvFrame("COOP_TESTDETONATE") + 60){
		CPlayerPed *me = FindPlayerPed();
		// in hand, as the player picks it
		if(me && me->GetWeapon()->m_eWeaponType != COOP_WEAPON_DETONATOR) WeaponInHand(me, COOP_WEAPON_DETONATOR);
		// aim held (a projectile weapon fires only while aiming), then fire
		if(me && me->GetWeapon()->m_eWeaponType == COOP_WEAPON_DETONATOR){
			CPad::GetPad(0)->NewState.RightShoulder1 = 255;
			if(frames >= EnvFrame("COOP_TESTDETONATE") + 10) CPad::GetPad(0)->NewState.Circle = 255;
		}
		else if(me && frames == EnvFrame("COOP_TESTDETONATE"))
			printf("[COOP] test: no detonator in hand (weapon %d)\n", me->GetWeapon()->m_eWeaponType);
		if(me && (frames - EnvFrame("COOP_TESTDETONATE")) % 10 == 0)
			printf("[COOP] test: detonator press: weapon %d state %d, ped state %d, target selected %d, controls off %d\n",
				me->GetWeapon()->m_eWeaponType, me->GetWeapon()->m_eWeaponState, me->m_nPedState,
				(int)((CPlayerPed*)me)->m_bHaveTargetSelected, (int)CPad::GetPad(0)->ArePlayerControlsDisabled());
	}
	return false;
}

bool
Hook_COOP_HORN(void)
{
	// COOP_HORNHOLD=1: held without pause
	// test only: the horn button, 1.5 s in every 4 (60 fps guest: 0.75 s in 2); pressed before this frame's packet goes out
	if(getenv("COOP_HORN") && frames >= EnvFrame("COOP_HORN") && (frames % 120 < 45 || getenv("COOP_HORNHOLD"))
		&& (isHost || guest.guestActive))
		CPad::GetPad(0)->NewState.LeftShock = 255;
	return false;
}

bool
Hook_COOP_RADIOKEY(void)
{
	// test only: the change-station button, one press
	if(getenv("COOP_RADIOKEY") && frames == EnvFrame("COOP_RADIOKEY") && (isHost || guest.guestActive)){
		CPad::GetPad(0)->NewState.LeftShoulder1 = 255;
		CPad::GetPad(0)->OldState.LeftShoulder1 = 0;
		printf("[COOP] test: radio key pressed\n");
	}
	return false;
}

bool
Hook_COOP_DRIVEBY(void)
{
	// test only: seated with an uzi, look right and hold the car gun (a drive-by out of the right window)
	if(getenv("COOP_DRIVEBY") && frames >= EnvFrame("COOP_DRIVEBY") && FindPlayerVehicle()){
		CPlayerPed *me = FindPlayerPed();
		if(me->GetWeapon()->m_eWeaponType != COOP_WEAPON_UZI){
			TestGiveWeapon(me, COOP_WEAPON_UZI, 300);
			WeaponInHand(me, COOP_WEAPON_UZI);
			printf("[COOP] test: uzi in hand for a drive-by\n");
		}
		if(getenv("COOP_DRIVEBY_LEFT")) CPad::GetPad(0)->NewState.LeftShoulder2 = 255;	// out of the left one
		else CPad::GetPad(0)->NewState.RightShoulder2 = 255;
		CPad::GetPad(0)->NewState.Circle = 255;
	}
	return false;
}

bool
Hook_COOP_CARGUN(void)
{
	// test only: the car gun button for 3 frames (arms a timed bomb in one's own car)
	if(getenv("COOP_CARGUN") && frames >= EnvFrame("COOP_CARGUN") && frames < EnvFrame("COOP_CARGUN") + 3 && (isHost || guest.guestActive))
		CPad::GetPad(0)->NewState.Circle = 255;
	return false;
}

bool
Hook_COOP_GOD(void)
{
	if(getenv("COOP_GOD") && FindPlayerPed()){	// test only: this side's player cannot be hurt, its car stays drivable
		CPlayerPed *me = FindPlayerPed();
		// COOP_GOD=hurt: it can be hurt and never killed (a check of who hurts it needs the hits to land)
		if(!strcmp(getenv("COOP_GOD"), "hurt")) me->m_fHealth = Max(me->m_fHealth, 60.0f);
		else{
			me->m_fHealth = Max(me->m_fHealth, 100.0f);
			me->m_bCanBeDamaged = false;
		}
		// COOP_NOBUST=1 as well: cops never arrest this player (a guest parked at six stars was busted by the cops it owns)
		if(getenv("COOP_NOBUST") && me->m_pWanted) me->m_pWanted->m_bIgnoredByCops = true;
		if(CVehicle *v = FindPlayerVehicle()) if(v->m_fHealth < 300.0f && v->GetStatus() != STATUS_WRECKED) v->m_fHealth = 300.0f;
		// COOP_GOD_RC=1 as well: the RC toy flown too (FindPlayerVehicle skips it; the guest's RC heli, bumped at each rcto set-down,
		// burned out mid-course). Not by default: rc_wreck_guest wrecks an RC toy on purpose
		if(CVehicle *v = getenv("COOP_GOD_RC") ? CWorld::Players[0].m_pRemoteVehicle : nil)
			if(v->m_fHealth < 300.0f && v->GetStatus() != STATUS_WRECKED) v->m_fHealth = 300.0f;
	}
	return false;
}

bool
Hook_HoldRcCar(void)
{
	if(rcHoldUntil && (int32)(NowMs() - rcHoldUntil) < 0){
		CVehicle *rc = CWorld::Players[0].m_pRemoteVehicle;
		if(rc){
			rc->Teleport(rcHoldAt);
			rc->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
			rc->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
		}
	}
	if(cannonUntil && (int32)(NowMs() - cannonUntil) < 0 && FindPlayerVehicle()){
		CPad::GetPad(0)->NewState.Circle = 255;
		TheCamera.m_bCamDirectlyBehind = true;
	}
	// the history too: Mr. Whoopee's jingle and the sirens read the horn's edge from it, filled in UpdatePads before this
	if(hornUntil && (int32)(NowMs() - hornUntil) < 0){
		CPad::GetPad(0)->NewState.LeftShock = 255;
		CPad::GetPad(0)->bHornHistory[CPad::GetPad(0)->iCurrHornHistory] = true;
	}
	return false;
}

bool
Hook_HoldHandbrake(void)
{
	if(handbrakeUntil && (int32)(NowMs() - handbrakeUntil) < 0) CPad::GetPad(0)->NewState.RightShoulder1 = 255;
	return false;
}

bool
Hook_DriveTo(void)
{
	if(driveUntil && FindPlayerVehicle()){
		int32 left = (int32)(driveUntil - NowMs());
		if(left > 0 && driveTo){
			CVehicle *dv = FindPlayerVehicle();
			float rem = (driveToX - dv->GetPosition().x)*dv->GetForward().x + (driveToY - dv->GetPosition().y)*dv->GetForward().y,
				v = DotProduct(dv->GetMoveSpeed(), dv->GetForward())*50.0f;
			if(rem - v*v/40.0f <= 0.0f){
				driveUntil = NowMs();
				left = 0;
			}
		}
		if(left > 0){
			CPad::GetPad(0)->NewState.Cross = driveGas;
			if(int pitch = TestPitch()) CPad::GetPad(0)->NewState.LeftStickY = pitch;	// an aircraft's (COOP_DRIVEPITCH)
		}
		// brake, never into reverse; then the handbrake
		else if(left > -800){
			if(DotProduct(FindPlayerVehicle()->GetMoveSpeed(), FindPlayerVehicle()->GetForward()) > 0.005f)
				CPad::GetPad(0)->NewState.Square = 255; else CPad::GetPad(0)->NewState.RightShoulder1 = 255;
		}
		else{
			driveUntil = 0;
			printf("[COOP] test: drove to %.1f %.1f %.1f\n",
				FindPlayerVehicle()->GetPosition().x, FindPlayerVehicle()->GetPosition().y, FindPlayerVehicle()->GetPosition().z);
		}
	}
	return false;
}

bool
Hook_COOP_DELETEGUESTCAR(void)
{
	// test only: the car the guest sits in is deleted here, as a script's DELETE_CAR would (the guest's copy of it times out under the
	// guest)
	if(getenv("COOP_DELETEGUESTCAR") && host.guestCurVeh >= 0 && frames >= EnvFrame("COOP_DELETEGUESTCAR")){
		static bool done;
		CVehicle *v = done ? nil : CPools::GetVehicle(host.guestCurVeh);
		done = true;
		if(v){
			printf("[COOP] test: deleting the guest's car %d\n", host.guestCurVeh);
			CWorld::Remove(v);
			delete v;
		}
	}
	return false;
}

bool
Hook_COOP_TESTDETONATOR(void)
{
	// test only: what DIAB2 does: a remote bomb in the test car, the detonator for the player (and so for the guest)
	if(getenv("COOP_TESTDETONATOR") && isHost && TestCar() && frames == EnvFrame("COOP_TESTDETONATOR")){
		NoTestScript noScript;
		((CAutomobile*)TestCar())->m_bombType = CARBOMB_REMOTE;
		((CAutomobile*)TestCar())->m_pBombRigger = FindPlayerPed();
		CGarages::GivePlayerDetonator();
		CCoop::CutEvent(CUT_GIVE_WEAPON, COOP_WEAPON_DETONATOR, 1);
		printf("[COOP] test: remote bomb in car %d, detonator given\n", CPools::GetVehicleRef(TestCar()));
	}
	return false;
}

// test only: the spawned car gets a mission's proofs (Van Heist's Securicar: bullet, fire, melee), strong and only-by-player before the
// guest takes it
bool
Hook_COOP_PROOFCAR(void)
{
	static bool done;
	if(!done && frames >= EnvFrame("COOP_PROOFCAR") && TestCar()){
		done = true;
		TestCar()->bBulletProof = true;
		TestCar()->bFireProof = true;
		TestCar()->bMeleeProof = true;
		TestCar()->bTakeLessDamage = true;
		TestCar()->bOnlyDamagedByPlayer = true;
		printf("[COOP] test: the spawned car is proofed before the guest is in (vehicle %d)\n", HandleOfVehicle(TestCar()));
	}
	static bool flagsSent;
	// then SET_CAR_HEAVY and SWITCH_CAR_SIREN on it, as the commands send them
	if(done && !flagsSent && TestCar() && CCoop::IsGuestCar(TestCar()) && host.guestCurSeat == 0
		&& (int32)(NowMs() - host.guestEnterTime) > 3000){
		flagsSent = true;
		CCoop::CutEvent(CUT_CAR_FLAG, CARFLAG_HEAVY, 1);
		CCoop::CutEvent(CUT_CAR_FLAG, 14, 1);
		printf("[COOP] test: heavy and siren sent for the guest's car\n");
	}
	return false;
}

bool
Hook_COOP_TESTHORNCHECK(void)
{
	if(getenv("COOP_TESTHORNCHECK")){	// test only: the script's "player pressing horn" check, as a mission would ask it, on change
		static int last = -1;
		int now = CCoop::GuestHonking() ? 1 : 0;
		if(now != last){
			last = now;
			printf("[COOP] test: script horn check %d\n", now);
		}
	}
	return false;
}

bool
Hook_COOP_SCRIPTCAR(void)
{
	// test only: the car commands of a mission (proofs, strong, health, ...) on the car the guest drives, as the commands send them
	if(getenv("COOP_SCRIPTCAR") && frames == EnvFrame("COOP_SCRIPTCAR") && host.guestCurVeh >= 0){
		CVehicle *gv = CPools::GetVehicle(host.guestCurVeh);
		if(CCoop::IsGuestCar(gv)){
			CCoop::CutEvent(CUT_CAR_PROOFS, 1|4|8);
			CCoop::CutEvent(CUT_CAR_FLAG, CARFLAG_STRONG, 1);
			CCoop::CutEvent(CUT_CAR_FLAG, CARFLAG_WATERTIGHT, 1);
			CCoop::CutEvent(CUT_CAR_HEALTH, 0, 777);
			CCoop::CutEvent(CUT_CARS_DAMAGEABLE, 0);
			CCoop::CutEvent(CUT_RADIO_CHANNEL, 3, 0);
			CCoop::CutEvent(CUT_MUSIC_FADE, 0);
			CCoop::CutEvent(CUT_RUBBISH, 0);
			CCoop::CutEvent(CUT_CAMERA_IN_FRONT);
			CCoop::CutEvent(CUT_APPLY_BRAKES, 1);
			CCoop::CutEvent(CUT_SCRIPT_FIRE_AUDIO, 0, 1);
			CCoop::SensorWanted(SENSOR_WANTED_LEVEL, 2);
			CCoop::SensorWanted(SENSOR_SWAT_REQUIRED, 1);
			CCoop::SensorWanted(SENSOR_IGNORED_BY_COPS, 1);
			CCoop::SensorWanted(SENSOR_IGNORED_BY_EVERYONE, 1);
			printf("[COOP] test: script car commands, radio, rubbish, brakes and wanted commands sent\n");
		}
	}
	return false;
}

bool
Hook_COOP_BOMBTEST(void)
{
	// test only: a timed bomb in the guest's car, as the bomb shop would fit; logs when it is activated
	if(getenv("COOP_BOMBTEST") && frames >= EnvFrame("COOP_BOMBTEST") && host.guestCurVeh >= 0){
		static bool armed, active;
		CVehicle *gv = CPools::GetVehicle(host.guestCurVeh);
		if(gv && gv->IsCar()){
			CAutomobile *a = (CAutomobile*)gv;
			if(!armed){
				armed = true;
				a->m_bombType = CARBOMB_TIMED;
				printf("[COOP] test: timed bomb fitted in the guest's car\n");
			}
			if(!active && a->m_bombType == CARBOMB_TIMEDACTIVE){
				active = true;
				printf("[COOP] test: the guest activated the timed bomb\n");
			}
		}
	}
	return false;
}

bool
Hook_COOP_ROADBLOCKS(void)
{
	// test only: every road block spot the guest nears is closed
	if(getenv("COOP_ROADBLOCKS") && host.sensor) host.sensor->m_pWanted->m_RoadblockDensity = 127;
	return false;
}

bool
Hook_COOP_PEDENTER(void)
{
	if(getenv("COOP_PEDENTER") && frames == EnvFrame("COOP_PEDENTER"))
		printf("[COOP] test: pedenter check: ped %p ref %d car %p ref %d\n",
			(void*)TestPed(), TestPed() ? CPools::GetPedRef(TestPed()) : -2, (void*)TestCar(), TestCar() ? CPools::GetVehicleRef(TestCar()) : -2);
	return false;
}

bool
Hook_COOP_PEDENTER_WALK(void)
{
	// test only: the civilian walks to the car and drives
	if(getenv("COOP_PEDENTER") && frames >= EnvFrame("COOP_PEDENTER") && !firedPedEnter && TestPed() && TestCar()
		&& CPools::GetPedRef(TestPed()) >= 0){
		firedPedEnter = true;
		TestPed()->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, TestCar());
		printf("[COOP] test: civilian %d told to enter car %d\n", CPools::GetPedRef(TestPed()), CPools::GetVehicleRef(TestCar()));
	}
	return false;
}

bool
Hook_COOP_PEDENTERPASS(void)
{
	// test only: as a script's SET_CHAR_OBJ_ENTER_CAR_AS_PASSENGER (Misty into the players' car)
	if(getenv("COOP_PEDENTERPASS") && frames >= EnvFrame("COOP_PEDENTERPASS") && TestPed() && TestCar() && CPools::GetPedRef(TestPed()) >= 0){
		static bool fired, sat;
		if(!fired){
			fired = true;
			// a script's ped: a street civilian that bumps into something while seeking a car gives the order up in VC
			// (CPed::ProcessObjective wait state HIT_WALL)
			TestPed()->CharCreatedBy = MISSION_CHAR;
			CCoop::ScriptPedWantsSeat(TestPed(), TestCar());
			TestPed()->SetObjective(OBJECTIVE_ENTER_CAR_AS_PASSENGER, TestCar());
			printf("[COOP] test: civilian %d told to enter car %d as passenger (%d of %d seats taken)\n",
				CPools::GetPedRef(TestPed()), CPools::GetVehicleRef(TestCar()), TestCar()->m_nNumPassengers, TestCar()->m_nNumMaxPassengers);
		}else if(!sat && TestPed()->bInVehicle && TestPed()->m_pMyVehicle == TestCar()){
			sat = true;
			printf("[COOP] test: civilian %d seated in car %d as passenger\n", CPools::GetPedRef(TestPed()), CPools::GetVehicleRef(TestCar()));
		}else if(!sat){
			static uint32 lastSaid;
			if(CoopEvery(lastSaid, 1000)){
				printf("[COOP] test: civilian state %d objective %d (car %d) move %d stay %d createdBy %d doorBlocked %d jackTimer %u; car passengers %d/%d p0 %p in %x out %x, %.1f m away, at %.1f %.1f %.1f door %d, car at %.1f %.1f status %d\n",
					TestPed()->m_nPedState, TestPed()->m_objective, TestPed()->m_carInObjective == TestCar(), TestPed()->m_nMoveState,
					(int)TestPed()->bKindaStayInSamePlace, (int)TestPed()->CharCreatedBy, (int)TestPed()->bVehEnterDoorIsBlocked,
					TestPed()->m_carJackTimer, TestCar()->m_nNumPassengers, TestCar()->m_nNumMaxPassengers, (void*)TestCar()->pPassengers[0],
					TestCar()->m_nGettingInFlags, TestCar()->m_nGettingOutFlags, (TestPed()->GetPosition() - TestCar()->GetPosition()).Magnitude(),
					TestPed()->GetPosition().x, TestPed()->GetPosition().y, TestPed()->GetPosition().z, (int)TestPed()->m_vehDoor,
					TestCar()->GetPosition().x, TestCar()->GetPosition().y, (int)TestCar()->GetStatus());
			}
		}
	}
	return false;
}

bool
Hook_COOP_PEDDRIVE(void)
{
	if(getenv("COOP_PEDDRIVE") && TestPed() && TestCar() && CPools::GetPedRef(TestPed()) >= 0 && TestPed()->bInVehicle
		&& TestCar()->pDriver == TestPed() && TestPed()->m_nPedState == COOP_PED_DRIVING){
		static bool firedPedDrive;
		static uint32 lastSteerLog;
		if(CoopEvery(lastSteerLog, 700)){
			printf("[COOP] test: civilian's car mission %d status %d speed %.2f steer %.2f\n",
				TestCar()->AutoPilot.m_nCarMission, TestCar()->GetStatus(), TestCar()->GetMoveSpeed().Magnitude()*50.0f, TestCar()->m_fSteerAngle);
		}
		if(firedPedDrive) goto pedDriveDone;
		firedPedDrive = true;	// test only: the civilian at the wheel drives off with the traffic AI
		CCarCtrl::JoinCarWithRoadSystem(TestCar());
		TestCar()->SetStatus(STATUS_PHYSICS);
		TestCar()->AutoPilot.m_nCarMission = MISSION_CRUISE;
		TestCar()->AutoPilot.m_nCruiseSpeed = 10;
		TestCar()->bEngineOn = true;
		printf("[COOP] test: civilian drives off\n");
	}
	pedDriveDone:
	return false;
}

bool
Hook_COOP_SPAWNCOPCAR(void)
{
	// test only (ownership): a police car with its cops 25 m behind the guest, on a chase (the town's own cops come when they come)
	if(getenv("COOP_SPAWNCOPCAR") && frames >= EnvFrame("COOP_SPAWNCOPCAR") && haveRemote){
		static bool fired;
		if(!fired){
			fired = true;
			CStreaming::RequestModel(COOP_MODEL_POLICE, 0);
			CStreaming::RequestModel(COOP_MODEL_COP, 0);
			CStreaming::LoadAllRequestedModels(false);
			CVector at(remote.x, remote.y, remote.z);
			at -= CVector(-Sin(remote.heading), Cos(remote.heading), 0.0f)*25.0f;
			at.z = CWorld::FindGroundZForCoord(at.x, at.y) + 1.0f;
			// COOP_SPAWNCOPCARAT=x,y,z,heading: there instead (on foot in the yard, 25 m behind is a warehouse roof)
			float heading = remote.heading, hd;
			if(getenv("COOP_SPAWNCOPCARAT") && sscanf(getenv("COOP_SPAWNCOPCARAT"), "%f,%f,%f,%f", &at.x, &at.y, &at.z, &hd) == 4)
				heading = DEGTORAD(hd);
			CAutomobile *c = new CAutomobile(COOP_MODEL_POLICE, RANDOM_VEHICLE);
			c->SetPosition(at);
			c->SetOrientation(0.0f, 0.0f, heading);
			c->SetStatus(STATUS_PHYSICS);
			c->bIsLawEnforcer = true;
			c->bEngineOn = true;
			CWorld::Add(c);
			CCarAI::AddPoliceCarOccupants(c);
			CCarCtrl::JoinCarWithRoadSystem(c);
			c->AutoPilot.m_nCarMission = MISSION_RAMPLAYER_FARAWAY;
			c->AutoPilot.m_nCruiseSpeed = 30;
			printf("[COOP] test: police car %d spawned 25 m behind the guest, on a chase\n", CPools::GetVehicleRef(c));
		}
	}
	return false;
}

bool
Hook_COOP_BREAKCAR(void)
{
	// test only: damage the parked car, light it, set it on fire, then blow something up nearby
	if(getenv("COOP_BREAKCAR") && frames >= EnvFrame("COOP_BREAKCAR") && !firedBreak && TestCar() && CPools::GetVehicleRef(TestCar()) >= 0){
		firedBreak = true;
		CAutomobile *c = TestCar();
		c->Damage.SetDoorStatus(DOOR_FRONT_LEFT, DOOR_STATUS_MISSING);
		c->Damage.SetPanelStatus(VEHBUMPER_FRONT, PANEL_STATUS_SMASHED2);
		c->Damage.SetPanelStatus(VEHPANEL_FRONT_RIGHT, PANEL_STATUS_SMASHED1);
		c->Damage.SetLightStatus(VEHLIGHT_FRONT_LEFT, LIGHT_STATUS_BROKEN);
		c->m_fHealth = 300.0f;
		c->bLightsOn = true;
		gFireManager.StartFire(c, nil, 0.8f, true);
		CExplosion::AddExplosion(nil, nil, COOP_EXPLOSION_MOLOTOV, c->GetPosition() + CVector(0.0f, 25.0f, 0.0f), 0);
		printf("[COOP] test: host car damaged (health 300, door/bumper/panel/light, lights on, fire) and an explosion set off\n");
	}
	return false;
}

// waits for ground under the car (another island's collision loads late); true: it may be made now
static bool
SpawnCarGround(void)
{
	static int spawnTries;
	bool spawnGround = true;
	// waits for ground under it (another island's collision loads late)
	if(getenv("COOP_SPAWNCAR") && frames >= EnvFrame("COOP_SPAWNCAR") && !firedSpawnCar && FindPlayerPed()){
		float sh0 = getenv("COOP_SPAWNHEADING") ? DEGTORAD(atof(getenv("COOP_SPAWNHEADING"))) : 0.0f;
		CVector at = FindPlayerPed()->GetPosition() + CVector(-Sin(sh0)*7.0f, Cos(sh0)*7.0f, 0.0f);
		float ax, ay, az;
		if(getenv("COOP_SPAWNAT") && sscanf(getenv("COOP_SPAWNAT"), "%f,%f,%f", &ax, &ay, &az) == 3) at = CVector(ax, ay, az);
		int boatId = -1;
		// (a boat goes on water: no ground wanted)
		if(!(getenv("COOP_SPAWNMODEL") && CModelInfo::GetModelInfo(getenv("COOP_SPAWNMODEL"), &boatId) && CModelInfo::IsBoatModel(boatId)))
			CWorld::FindGroundZFor3DCoord(at.x, at.y, at.z + 5.0f, &spawnGround);
		if(!spawnGround && ++spawnTries == 300) printf("[COOP] test: still no ground to park the car on\n");
	}
	return spawnGround;
}

// the model asked for (COOP_SPAWNMODEL), requested and loaded
static int
SpawnCarModel(void)
{
	int carModel = COOP_MODEL_STALLION;	// COOP_SPAWNMODEL=kuruma picks another one
	if(getenv("COOP_SPAWNMODEL")){
		int id;
		if(CModelInfo::GetModelInfo(getenv("COOP_SPAWNMODEL"), &id)) carModel = id;
	}
	CStreaming::RequestModel(carModel, 0);
	CStreaming::LoadAllRequestedModels(false);
	return carModel;
}

// where the car goes (7 m ahead, COOP_SPAWNAT, a road node or open water), and its heading
static CVector
SpawnCarSpot(CVehicle *car, bool boat)
{
	// facing that way (degrees, 0 north, 90 west), 7 m ahead
	float sh = getenv("COOP_SPAWNHEADING") ? DEGTORAD(atof(getenv("COOP_SPAWNHEADING"))) : 0.0f;
	CVector pos = FindPlayerPed()->GetPosition() + CVector(-Sin(sh)*7.0f, Cos(sh)*7.0f, 0.0f);
	float ax, ay, az, ah;	// COOP_SPAWNAT=x,y,z[,heading]: there instead (the host may have moved on already)
	int an = getenv("COOP_SPAWNAT") ? sscanf(getenv("COOP_SPAWNAT"), "%f,%f,%f,%f", &ax, &ay, &az, &ah) : 0;
	if(an >= 3){
		pos = CVector(ax, ay, az);
		if(an == 4) sh = DEGTORAD(ah);
	}
	if(getenv("COOP_SPAWNONROAD") && !boat){	// on the nearest road node, facing along the road (a ram into traffic)
		int n = ThePaths.FindNodeClosestToCoors(pos, PATH_CAR, 200.0f);
		if(n >= 0){
			CPathNode &nd = ThePaths.m_pathNodes[n];
			pos = nd.GetPosition();
			if(nd.numLinks > 0){
				CVector d = ThePaths.m_pathNodes[ThePaths.ConnectedNode(nd.firstLink)].GetPosition() - pos;
				sh = CGeneral::GetATanOfXY(d.x, d.y) - HALFPI;
			}
			printf("[COOP] test: car on the road at node %d\n", n);
		}
	}
	// on a road from the road's own height: the elevated railway over it is ground too
	bool ground = false;
	float gz = getenv("COOP_SPAWNONROAD") ? CWorld::FindGroundZFor3DCoord(pos.x, pos.y, pos.z + 2.0f, &ground) : 0.0f;
	pos.z = (ground ? gz : CWorld::FindGroundZForCoord(pos.x, pos.y)) + car->GetDistanceFromCentreOfMassToBaseOfModel();
	if(sh != 0.0f) car->SetHeading(sh);
	// a boat goes on the nearest open water (COOP_SPAWNONLAND: where it is, a boat on land)
	for(float r = an >= 3 ? 0.0f : 10.0f; boat && !getenv("COOP_SPAWNONLAND") && r < 150.0f; r += 5.0f)
		for(int a = 0; a < 16; a++){
			CVector q = (an >= 3 ? CVector(ax, ay, az) : FindPlayerPed()->GetPosition()) + CVector(Cos(a*PI/8.0f)*r, Sin(a*PI/8.0f)*r,
				0.0f);
			float w;
			bool ground;
			if(!CWaterLevel::GetWaterLevelNoWaves(q.x, q.y, q.z, &w)) continue;
			// the water table covers land too (streets, elevated rail); a high bridge does not count
			float gz = CWorld::FindGroundZFor3DCoord(q.x, q.y, w + 30.0f, &ground);
			if(ground && gz > w - 2.0f) continue;
			pos = CVector(q.x, q.y, w + 0.5f);
			r = 150.0f;
			break;
		}
	return pos;
}

// COOP_SPAWNAT2: a second parked car
static void
SpawnSecondCar(int carModel, uint8 createdBy, bool boat)
{
	float bx, by, bz, bh;	// COOP_SPAWNAT2=x,y,z,heading: a second parked car there (benchmarks: one per player)
	if(getenv("COOP_SPAWNAT2") && sscanf(getenv("COOP_SPAWNAT2"), "%f,%f,%f,%f", &bx, &by, &bz, &bh) == 4 && !boat){
		int model2 = carModel;	// COOP_SPAWNMODEL2: another model for it
		if(getenv("COOP_SPAWNMODEL2")){
			int id;
			if(CModelInfo::GetModelInfo(getenv("COOP_SPAWNMODEL2"), &id)){
				model2 = id;
				CStreaming::RequestModel(model2, 0);
				CStreaming::LoadAllRequestedModels(false);
			}
		}
		CAutomobile *car2 = (CAutomobile*)GameNewVehicle(model2, createdBy);
		CVector p2(bx, by, CWorld::FindGroundZForCoord(bx, by) + car2->GetDistanceFromCentreOfMassToBaseOfModel());
		car2->SetHeading(DEGTORAD(bh));
		car2->SetPosition(p2);
		car2->SetStatus(STATUS_ABANDONED);
		car2->bIsLocked = true;
		car2->m_nDoorLock = CARLOCK_UNLOCKED;
		CWorld::Add(car2);
		// COOP_SPAWNLAW2=1: it counts as a police car (a parked police model is not one)
		if(getenv("COOP_SPAWNLAW2")) car2->ChangeLawEnforcerState(true);
		testCar2Ref = CPools::GetVehicleRef(car2);
		printf("[COOP] test: second parked car spawned at %.1f %.1f %.1f\n", p2.x, p2.y, p2.z);
	}
}

// COOP_SPAWNNPC: someone in the car
static void
SpawnCarNpc(CVehicle *car, const CVector &pos)
{
	if(getenv("COOP_SPAWNNPC")){	// test only: someone already sits in the front passenger seat
		// requested here, loaded below; COOP_SPAWNNPCMODEL=<ped model>: that one (a SWAT rider, one the guest drops without stars)
		int npModel = getenv("COOP_SPAWNNPCMODEL") ? atoi(getenv("COOP_SPAWNNPCMODEL")) : GameTestCivModel();
		if(getenv("COOP_SPAWNNPCMODEL")) CStreaming::RequestModel(npModel, STREAMFLAGS_DONT_REMOVE);
		CStreaming::LoadAllRequestedModels(false);
		CCivilianPed *np = new CCivilianPed(PEDTYPE_CIVMALE, npModel);
		np->SetPosition(pos);
		// (street traffic, COOP_SPAWNRANDOM with COOP_NPCDRIVE: its driver is a street ped too, which the guest may own)
		np->CharCreatedBy = getenv("COOP_SPAWNRANDOM") && getenv("COOP_NPCDRIVE") ? RANDOM_CHAR : MISSION_CHAR;
		CWorld::Add(np);
		int ns = atoi(getenv("COOP_SPAWNNPC"));
		// VC sends a passenger out when someone takes the wheel (PedSetInCarCB) unless it stays on jack, as a script's companion does;
		// the driver is the one the host jacks
		COOP_STAY_ON_JACK(np, ns != 0);
		if(ns == 9){	// walks to the car and gets in by himself, like the script's 8-Ball after the intro
			np->SetPosition(pos + CVector(5.0f, 0.0f, 0.0f));
			np->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, car);
		}else
			WarpSeat(np, car, ns);	// 0 = 8-Ball drives, 1 = front passenger
		// COOP_NPCDRIVE=cruise speed: the driver is traffic, the car cruises the road network (an NPC bike driving past a guest)
		if(ns == 0 && getenv("COOP_NPCDRIVE")){
			COOP_STAY_ON_JACK(np, true);
			car->SetStatus(STATUS_PHYSICS);
			car->AutoPilot.m_nDrivingStyle = DRIVINGSTYLE_STOP_FOR_CARS;
			car->AutoPilot.m_nCruiseSpeed = car->AutoPilot.m_fMaxTrafficSpeed = atoi(getenv("COOP_NPCDRIVE"));
			car->AutoPilot.m_nCarMission = MISSION_CRUISE;
			CCarCtrl::JoinCarWithRoadSystem(car);
		}else
		// VC: a driver of an abandoned car is no one to SeekCar (entered over, then popped out at the seating): an occupied car is a
		// live one, so the player jacks its driver
		car->SetStatus(ns == 0 ? STATUS_PHYSICS : STATUS_ABANDONED);
	}
}

// COOP_SPAWNRIDER: a passenger in that seat
static void
SpawnCarRider(CVehicle *car, const CVector &pos)
{
	if(TestEnv("COOP_SPAWNRIDER")){	// test only: a passenger in that seat (1 front), an ordinary one: it does not stay on jack
		CCivilianPed *rp = new CCivilianPed(PEDTYPE_CIVMALE, GameTestCivModel());
		CStreaming::LoadAllRequestedModels(false);
		rp->SetPosition(pos);
		CWorld::Add(rp);
		WarpSeat(rp, car, atoi(TestEnv("COOP_SPAWNRIDER")));
		printf("[COOP] test: passenger ped %d in seat %s\n", CPools::GetPedPool()->GetIndex(rp), TestEnv("COOP_SPAWNRIDER"));
	}
}

bool
Hook_COOP_SPAWNCAR(void)
{
	bool spawnGround = SpawnCarGround();
	// test only: an empty parked car beside the host
	if(getenv("COOP_SPAWNCAR") && frames >= EnvFrame("COOP_SPAWNCAR") && !firedSpawnCar && FindPlayerPed() && spawnGround){
		firedSpawnCar = true;
		int carModel = SpawnCarModel();
		bool boat = CModelInfo::IsBoatModel(carModel);
		// COOP_SPAWNRANDOM=1: an ordinary car (Import/Export refuses mission cars)
		uint8 createdBy = getenv("COOP_SPAWNRANDOM") ? RANDOM_VEHICLE : MISSION_VEHICLE;
		// (VC: a bike is a CBike; testCar points at it too, bike scenarios use only what both share)
		CVehicle *car = boat ? (CVehicle*)new CBoat(carModel, createdBy) : GameNewVehicle(carModel, createdBy);
		CVector pos = SpawnCarSpot(car, boat);
		car->bIsLocked = true;
		car->SetStatus(STATUS_ABANDONED);
		car->m_nDoorLock = CARLOCK_UNLOCKED;
		car->SetPosition(pos);
		CWorld::Add(car);
		testCarRef = boat ? -1 : CPools::GetVehicleRef(car);
		printf("[COOP] test: parked car spawned at %.1f %.1f %.1f\n", pos.x, pos.y, pos.z);
		SpawnSecondCar(carModel, createdBy, boat);
		SpawnCarNpc(car, pos);
		SpawnCarRider(car, pos);
	}
	return false;
}

bool
Hook_COOP_DOORSWING(void)
{
	CVehicle *v = FindPlayerPed() ? FindPlayerPed()->m_pMyVehicle : nil;
	// test only: the car the host left keeps its driver's door open and swinging (as a hurried exit leaves it)
	if(getenv("COOP_DOORSWING") && frames == EnvFrame("COOP_DOORSWING") && v && v->IsCar() && !FindPlayerPed()->bInVehicle){
		((CAutomobile*)v)->Damage.SetDoorStatus(DOOR_FRONT_LEFT, DOOR_STATUS_SWINGING);
		((CAutomobile*)v)->OpenDoor(CAR_DOOR_LF, DOOR_FRONT_LEFT, 0.8f);
		printf("[COOP] test: the driver's door of %d left swinging\n", CPools::GetVehicleRef(v));
	}
	return false;
}

bool
Hook_COOP_BLOWMIRROR(void)
{
	CVehicle *predVeh = SafeVehAt(predVehRef);
	// test only (guest): the nearest mirror car that is not mine blows up on this screen alone, as if something unnamed had made it
	// damageable (Gone Fishing's Ghost)
	{
		static bool blown;
		if(guest.guestActive && getenv("COOP_BLOWMIRROR") && !blown && frames >= EnvFrame("COOP_BLOWMIRROR")){
			MirrorVeh *best = nil;
			float bd = 1e9f;
			for(int i = 0; i < COOP_MIRROR_VEHS; i++){
				MirrorVeh *m = &guest.mirrorVehs[i];
				if(!m->veh || m->veh == predVeh || m->owned || m->veh->GetStatus() == STATUS_WRECKED) continue;
				float d = (m->veh->GetPosition() - FindPlayerPed()->GetPosition()).Magnitude();
				if(d < bd){
					bd = d;
					best = m;
				}
			}
			if(best){
				blown = true;
				best->veh->bCanBeDamaged = true;
				((CBoat*)best->veh)->IsBoat() ? ((CBoat*)best->veh)->BlowUpCar(nil) : ((CAutomobile*)best->veh)->BlowUpCar(nil);
				printf("[COOP] test: mirror car %d blown up here (status now %d)\n", best->id, best->veh->GetStatus());
			}
		}
	}
	return false;
}

bool
Hook_COOP_ENTERCAR(void)
{
	if(guest.guestActive && getenv("COOP_ENTERCAR") && frames >= EnvFrame("COOP_ENTERCAR") && !firedWarp){	// test only
		CPed *me = FindPlayerPed();
		MirrorVeh *best = nil;
		float bd = 1e9f;
		for(int i = 0; i < COOP_MIRROR_VEHS; i++)
			// COOP_ENTERBOAT: the nearest boat; COOP_ENTERMODEL: of that model
			if(guest.mirrorVehs[i].veh
				&& (getenv("COOP_ENTERBOAT") ? guest.mirrorVehs[i].veh->IsBoat()
					: (guest.mirrorVehs[i].veh->IsCar() || guest.mirrorVehs[i].veh->IsBike()))
				&& (!guest.mirrorVehs[i].occ[0] || !getenv("COOP_SEAT"))
				&& (!getenv("COOP_ENTERMODEL")
					|| !strcasecmp(CModelInfo::GetModelInfo(guest.mirrorVehs[i].model)->GetModelName(), getenv("COOP_ENTERMODEL")))){
				float d = (guest.mirrorVehs[i].veh->GetPosition() - me->GetPosition()).Magnitude();
				if(d < bd){
					bd = d;
					best = &guest.mirrorVehs[i];
				}
			}
		if(best){
			firedWarp = true;	// tried again every frame until the mirror exists (its model may still be streaming in)
			if(best->occ[0]){
				SeatRemove(best->veh, best->occ[0]);
				best->occ[0] = nil;
			}
			WarpSeat(me, best->veh, getenv("COOP_SEAT") ? atoi(getenv("COOP_SEAT")) : 0);
			best->veh->SetStatus(STATUS_ABANDONED);
			printf("[COOP] test: guest entered mirror vehicle %d (%.1f m away)\n", best->id, bd);
		}
	}
	return false;
}

bool
Hook_COOP_TESTLOCK(void)
{
	if(getenv("COOP_TESTLOCK") && isHost){	// test only: the script holds the player for 2 s
		int f = EnvFrame("COOP_TESTLOCK");
		if(frames == f){
			CWorld::Players[0].MakePlayerSafe(true);
			CCoop::scriptHoldsPlayer = true;
			printf("[COOP] test: player controls off\n");
		}
		if(frames == f + 60){
			CWorld::Players[0].MakePlayerSafe(false);
			if(!getenv("COOP_TESTLOCKCLEANUP")) CCoop::scriptHoldsPlayer = false;
			printf("[COOP] test: player controls on%s\n",
				getenv("COOP_TESTLOCKCLEANUP") ? " (as a mission's cleanup frees them: no SET_PLAYER_CONTROL 1)" : "");
		}
	}
	return false;
}

bool
Hook_COOP_GARAGETARGET(void)
{
	static bool garageTargetSet;
	static uint32 carMovedAt;
	if(getenv("COOP_GARAGETARGET") && isHost && !garageTargetSet && frames >= EnvFrame("COOP_GARAGETARGET") && host.sensor
		&& host.sensor->InVehicle()){
		// COOP_GARAGETARGETIN=n: garage n instead (VC: a bomb shop), the guest's car warped into its middle first, 1.5 s later the host
		// beside it (a host jump over 60 m with the guest in reach of it pulls the guest out of its car)
		int gi = getenv("COOP_GARAGETARGETIN") ? atoi(getenv("COOP_GARAGETARGETIN")) : 5;
		CGarage &g = CGarages::aGarages[gi];
		CVector2D mid, along;
		float l1, l2;
		GameGarageShape(g, mid, along, l1, l2);
		if(getenv("COOP_GARAGETARGETIN") && !carMovedAt){
			CVector c(mid.x, mid.y, COOP_GARAGE_MINZ(g) + 1.0f);
			CStreaming::LoadScene(c);
			CVehicle *gcar = host.sensor->m_pMyVehicle;
			gcar->SetHeading(CGeneral::GetATanOfXY(along.x, along.y) - HALFPI);
			gcar->Teleport(c);
			gcar->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			carMovedAt = NowMs();
			return false;
		}
		if(carMovedAt && (int32)(NowMs() - carMovedAt) < 1500) return false;
		// test only: what FM1 does: Salvatore's garage (5) waits for the car the guest sits in (KEEPCAR_REMAINCLOSED)
		garageTargetSet = true;
		// the host nearer to the garage's middle (the point the script chooses by) than the guest's car
		if(getenv("COOP_GARAGETARGETIN")) FindPlayerPed()->Teleport(CVector(mid.x + 0.5f, mid.y, COOP_GARAGE_MINZ(g) + 1.0f));
		CGarages::ChangeGarageType(gi, GARAGE_MISSION_KEEPCAR_REMAINCLOSED, 0);
		CGarages::SetTargetCarForMissonGarage(gi, host.sensor->m_pMyVehicle);
		printf("[COOP] test: garage %d (%.1f..%.1f, %.1f..%.1f) waits for the guest's car; host %.1f m from its middle, guest's car %.1f m\n",
			gi, COOP_GARAGE_MINX(g), COOP_GARAGE_MAXX(g), COOP_GARAGE_MINY(g), COOP_GARAGE_MAXY(g),
			(CVector2D(FindPlayerCoors()) - CVector2D(g.GetGarageCenterX(), g.GetGarageCenterY())).Magnitude(),
			(CVector2D(host.sensor->m_pMyVehicle->GetPosition()) - CVector2D(g.GetGarageCenterX(), g.GetGarageCenterY())).Magnitude());
	}
	return false;
}

bool
Hook_COOP_SCRIPTMOVEHOST(void)
{
	// test only: what TM3's end does, SET_PLAYER_COORDINATES to Salvatore's door (the host stays put)
	if(getenv("COOP_SCRIPTMOVEHOST") && isHost && frames == EnvFrame("COOP_SCRIPTMOVEHOST")){
		CVector to(1454.56f, -189.5f, 55.0f);
		float tx, ty, tz;
		// (VC: there instead)
		if(getenv("COOP_SCRIPTMOVEHOSTAT") && sscanf(getenv("COOP_SCRIPTMOVEHOSTAT"), "%f,%f,%f", &tx, &ty, &tz) == 3)
			to = CVector(tx, ty, tz);
		if(getenv("COOP_GARAGESHUT")){	// the garage the guest stands in is shut now (VC: a bomb shop stands open)
			int gi = atoi(getenv("COOP_GARAGESHUT"));
			CGarages::ChangeGarageType(gi, GARAGE_MISSION_KEEPCAR_REMAINCLOSED, 0);
			CGarages::aGarages[gi].m_fDoorPos = 0.0f;
		}
		printf("[COOP] test: script moves the host to %.0f %.0f %.0f\n", to.x, to.y, to.z);
		CCoop::ScriptMovesHost(to);
	}
	return false;
}

bool
Hook_COOP_BLIPCAR(void)
{
	static bool done;
	// test only (host): what ADD_BLIP_FOR_CAR does on the test car: a radar blip and the arrow over it
	if(getenv("COOP_BLIPCAR") && isHost && TestCar() && !done && frames >= EnvFrame("COOP_BLIPCAR")){
		done = true;
		// COOP_BLIPCARPED=1: on the ped sitting in it (ADD_BLIP_FOR_CHAR: the arrow is drawn over its car)
		CPed *in = TestCar()->pDriver ? TestCar()->pDriver : TestCar()->pPassengers[0];
		if(getenv("COOP_BLIPCARPED") && in){
			CRadar::SetEntityBlip(BLIP_CHAR, CPools::GetPedRef(in), 0, BLIP_DISPLAY_BOTH);
			printf("[COOP] test: blip with a marker on the ped in the test car\n");
			return false;
		}
		CRadar::SetEntityBlip(BLIP_CAR, CPools::GetVehicleRef(TestCar()), 0, BLIP_DISPLAY_BOTH);
		printf("[COOP] test: blip with a marker on the test car\n");
	}
	return false;
}

bool
Hook_COOP_RAMLOG(void)
{
	// test only: every 100 ms this side's own car speed and the nearest other car (ram tests: "the guest drives a speedy tank")
	if(getenv("COOP_RAMLOG") && (isHost || guest.guestActive)){
		static uint32 last;
		CPed *me = FindPlayerPed();
		CVehicle *mine = me && me->bInVehicle ? me->m_pMyVehicle : nil;
		// the host on foot: its copy of the guest's car
		if(!mine && isHost && host.guestCurVeh >= 0) mine = CPools::GetVehicle(host.guestCurVeh);
		if(mine && (!last || CoopElapsed(NowMs(), last) >= 100)){
			last = NowMs();
			CVehicle *near = nil;
			float nd = 30.0f;
			for(int i = 0; i < CPools::GetVehiclePool()->GetSize(); i++){
				CVehicle *v = CPools::GetVehiclePool()->GetSlot(i);
				if(v && v != mine && (v->GetPosition() - mine->GetPosition()).Magnitude() < nd){
					nd = (v->GetPosition() - mine->GetPosition()).Magnitude();
					near = v;
				}
			}
			printf("[COOP] ram: my car at %.1f %.1f speed %.2f health %.0f heading %.1f steer %.2f; nearest car %s at %.1f %.1f %.1f speed %.2f\n",
				mine->GetPosition().x, mine->GetPosition().y, mine->m_vecMoveSpeed.Magnitude()*50.0f, mine->m_fHealth,
				RADTODEG(mine->GetForward().Heading()), mine->m_fSteerAngle, near ? "" : "none", near ? near->GetPosition().x : 0.0f,
				near ? near->GetPosition().y : 0.0f, near ? near->GetPosition().z : 0.0f,
				near ? near->m_vecMoveSpeed.Magnitude()*50.0f : 0.0f);
		}
	}
	return false;
}

bool
Hook_COOP_DENTMYCAR(void)
{
	// test only
	if(getenv("COOP_DENTMYCAR") && guest.guestActive && FindPlayerVehicle() && frames == EnvFrame("COOP_DENTMYCAR")){
		FindPlayerVehicle()->m_fHealth = 500.0f;
		if(FindPlayerVehicle()->IsCar()) ((CAutomobile*)FindPlayerVehicle())->Damage.SetPanelStatus(VEHBUMPER_FRONT, PANEL_STATUS_SMASHED2);
		printf("[COOP] test: my car dented, health 500\n");
	}
	return false;
}

bool
Hook_COOP_BURNMYCAR(void)
{
	// test only: below 250 the engine burns, 5 s later the car blows up
	if(getenv("COOP_BURNMYCAR") && guest.guestActive && FindPlayerVehicle() && frames == EnvFrame("COOP_BURNMYCAR")){
		FindPlayerVehicle()->m_fHealth = 240.0f;
		printf("[COOP] test: my car's engine is burning\n");
	}
	return false;
}

bool
Hook_COOP_BOOMGUESTCAR(void)
{
	// test only: a grenade-type explosion of the host's world 5 m from the car the guest drives
	if(getenv("COOP_BOOMGUESTCAR") && isHost && host.guestCurVeh >= 0 && frames == EnvFrame("COOP_BOOMGUESTCAR")){
		CVehicle *gv = CPools::GetVehicle(host.guestCurVeh);
		if(gv){
			CExplosion::AddExplosion(nil, nil, COOP_EXPLOSION_GRENADE, gv->GetPosition() + gv->GetRight()*5.0f, 0);
			printf("[COOP] test: explosion beside the guest's car (health here %.0f)\n", gv->m_fHealth);
		}
	}
	return false;
}

bool
Hook_COOP_OWNCAR(void)
{
	// test only: take the nearest mirror car, shove it forward, give it back after 4 s
	if(getenv("COOP_OWNCAR") && !isHost && guest.guestActive && frames >= EnvFrame("COOP_OWNCAR")){
		static MirrorVeh *tv;
		static uint32 at;
		static CVector from;
		static int stage;
		if(stage == 0){
			float bd = 40.0f;
			for(int i = 0; i < COOP_MIRROR_VEHS; i++){
				MirrorVeh *m = &guest.mirrorVehs[i];
				if(!m->veh || Predicting(m->veh)) continue;
				float d = (m->veh->GetPosition() - FindPlayerCoors()).Magnitude();
				if(d < bd){
					bd = d;
					tv = m;
				}
			}
			if(tv && RequestOwnVeh(tv)){
				at = NowMs();
				from = tv->veh->GetPosition();
				stage = 1;
				printf("[COOP] test: owning car %d, %.1f m away\n", tv->id, bd);
				// COOP_OWNCARTHROW: its driver is owned with it, to be thrown off
				MirrorPed *driver = getenv("COOP_OWNCARTHROW") && tv->veh->pDriver ? FindMirrorPed(tv->veh->pDriver) : nil;
				if(driver) RequestOwn(driver);
			}
		// COOP_OWNCARTHROW: the driver comes off, as a crash throws a bike's rider; the car is given back without it
		}else if(stage == 1 && (!at || (int32)(NowMs() - at) > 600) && tv->veh && tv->owned && getenv("COOP_OWNCARTHROW")){
			CPed *driver = tv->veh->pDriver;
			if(driver){
				SeatRemove(tv->veh, driver);
				EjectPedBesideCar(tv->veh, driver);
			}
			stage = 2;
			printf("[COOP] test: owned car %d lost its driver (%d)\n", tv->id, driver != nil);
		// COOP_OWNCARBURN: set it burning instead; it blows up here (this game owns its fire)
		}else if(stage == 1 && (!at || (int32)(NowMs() - at) > 600) && tv->veh && tv->owned && getenv("COOP_OWNCARBURN")){
			tv->veh->m_fHealth = 240.0f;
			stage = 4;
			printf("[COOP] test: owned car %d set burning, my money %d\n", tv->id, CWorld::Players[0].m_nMoney);
		}else if(stage == 4 && (!at || (int32)(NowMs() - at) > 9000)){
			printf("[COOP] test: owned car %d: status %d health %.0f, my money %d\n",
				tv->id, tv->veh ? tv->veh->GetStatus() : -1, tv->veh ? tv->veh->m_fHealth : -1.0f, CWorld::Players[0].m_nMoney);
			stage = 5;
		}else if(stage == 1 && (!at || (int32)(NowMs() - at) > 600) && tv->veh && tv->owned){
			tv->veh->bIsHandbrakeOn = false;
			tv->veh->ApplyMoveForce(tv->veh->GetForward()*tv->veh->m_fMass*COOP_TEST_PUSH);
			stage = 2;
			printf("[COOP] test: owned car %d shoved\n", tv->id);
		}else if(stage == 2 && (!at || (int32)(NowMs() - at) > 4000)){
			if(tv->veh) printf("[COOP] test: owned car %d rolled %.1f m\n", tv->id, (tv->veh->GetPosition() - from).Magnitude());
			GiveBackOwnVeh(tv);
			stage = 3;
		}
	}
	return false;
}

bool
Hook_COOP_HITBURST(void)
{
	// test only: n hits of 1 HP a frame on the nearest ped copy (the hit ring's capacity and loss)
	if(getenv("COOP_HITBURST") && !isHost && guest.guestActive && frames >= EnvFrame("COOP_HITBURST")
		&& frames < EnvFrame("COOP_HITBURST") + (getenv("COOP_HITBURSTFRAMES") ? atoi(getenv("COOP_HITBURSTFRAMES")) : 1)){
		MirrorPed *best = nil;
		float bd = 50.0f;
		for(int i = 0; i < COOP_MIRROR_PEDS; i++){
			MirrorPed *m = &guest.mirrorPeds[i];
			if(!m->ped) continue;
			float d = (m->ped->GetPosition() - FindPlayerCoors()).Magnitude();
			if(d < bd){
				bd = d;
				best = m;
			}
		}
		for(int k = 0; best && k < (getenv("COOP_HITBURSTN") ? atoi(getenv("COOP_HITBURSTN")) : 1); k++)
			QueueHit(best->id, false, COOP_WEAPON_COLT45, 1.0f, PEDPIECE_TORSO);
	}
	return false;
}

bool
Hook_COOP_RUNOVERSEATED(void)
{
	// test only: a run-over of the ped riding in my car goes to the host (the event a fare knocked down at the door sent)
	if(getenv("COOP_RUNOVERSEATED") && !isHost && guest.guestActive && frames == EnvFrame("COOP_RUNOVERSEATED")){
		CVehicle *mine = FindPlayerVehicle();
		for(int i = 0; mine
			&& i < COOP_MIRROR_PEDS; i++){ MirrorPed *m = &guest.mirrorPeds[i]; if(!m->ped || !m->ped->bInVehicle
				|| m->ped->m_pMyVehicle != mine) continue;
			CoopEvent e = {};
			e.kind = EV_CONTACT;
			e.contact.target = m->id;
			e.contact.impulse = 20.0f;
			e.contact.isPed = 1;
			QueueEvent(e);
			printf("[COOP] test: run-over of seated mirror ped %d sent\n", m->id); break; }
	}
	return false;
}

// the frame a test hook last pushed or turned this player's car: the jerk audit leaves out the frames whose second difference spans it
static int jerkTestKick = -100;

bool
Hook_COOP_RAMNEAREST(void)
{
	// test only: the car this player drives is driven at the nearest breakable map object for 3 s
	if(getenv("COOP_RAMNEAREST") && frames >= EnvFrame("COOP_RAMNEAREST") && frames < EnvFrame("COOP_RAMNEAREST") + 180
		&& FindPlayerVehicle() && FindPlayerVehicle()->pDriver == FindPlayerPed() && (isHost || Predicting(FindPlayerVehicle()))){
		CVehicle *v = FindPlayerVehicle();
		CObjectPool *pool = CPools::GetObjectPool();
		CObject *best = nil;
		float bd = 60.0f;
		bd = 150.0f;
		for(int i = 0; i < pool->GetSize(); i++){
			CObject *o = pool->GetSlot(i);
			if(!o || o->ObjectCreatedBy != GAME_OBJECT || !(o->m_fUprootLimit > 0.0f || o->m_nCollisionDamageEffect)) continue;
			float d = (o->GetPosition() - v->GetPosition()).Magnitude2D();
			if(d < bd){
				bd = d;
				best = o;
			}
		}
		if(!best && frames == EnvFrame("COOP_RAMNEAREST")) printf("[COOP] test: ramming: no breakable map object within 150 m\n");
		if(best){
			CVector dir = best->GetPosition() - v->GetPosition();
			dir.z = 0.0f;
			dir.Normalise();
			// aimed and pushed once; then only the throttle (rewriting the matrix every frame fought the physics: the car shook, jerk 0.3
			// m)
			if(frames == EnvFrame("COOP_RAMNEAREST")){
				CWorld::Remove(v);
				v->SetHeading(CGeneral::GetRadianAngleBetweenPoints(dir.x, dir.y, 0.0f, 0.0f));
				CWorld::Add(v);
				v->m_vecMoveSpeed = dir*0.25f;
				jerkTestKick = frames;
			}
			CPad::GetPad(0)->NewState.Cross = 255;
			if(frames % 30 == 0)
				printf("[COOP] test: ramming %s %.1f m away (static %d, infinite mass %d); my car status %d speed %.2f gas %.2f controls %x\n",
					CModelInfo::GetModelInfo(best->GetModelIndex())->GetModelName(), bd, (int)best->GetIsStatic(), (int)best->bInfiniteMass,
					v->GetStatus(), v->m_vecMoveSpeed.Magnitude(), v->m_fGasPedal, CPad::GetPad(0)->DisablePlayerControls);
		}
	}
	return false;
}

bool
Hook_COOP_RAMCAR(void)
{
	// test only: the guest steers its car at the nearest moving copy of a host car for 10 s, full throttle
	if(getenv("COOP_RAMCAR") && guest.guestActive && Predicting(FindPlayerVehicle()) && frames >= EnvFrame("COOP_RAMCAR")
		&& frames < EnvFrame("COOP_RAMCAR") + 300){
		CVehicle *v = FindPlayerVehicle(), *best = nil;
		float bd = 80.0f;
		for(int i = 0; i < COOP_MIRROR_VEHS; i++){
			MirrorVeh *m = &guest.mirrorVehs[i];
			if(!m->veh || m->veh == v || m->hostDrives || m->veh->IsTrain()) continue;
			float d = (m->veh->GetPosition() - v->GetPosition()).Magnitude2D();
			if(d < bd && (m->veh->m_vecMoveSpeed.Magnitude() > 0.05f || m->localUntil)){
				bd = d;
				best = m->veh;
			}
		}
		CPad *pad = CPad::GetPad(0);
		if(best){
			CVector d = best->GetPosition() - v->GetPosition();
			float a = CGeneral::LimitRadianAngle(CGeneral::GetATanOfXY(d.x, d.y) - CGeneral::GetATanOfXY(v->GetForward().x,
				v->GetForward().y));
			pad->NewState.LeftStickX = Clamp((int)(-a*200.0f), -128, 127);
			pad->NewState.Cross = 255;
			if(frames % 30 == 0)
				printf("[COOP] test: ramming car %d %.1f m away (its speed %.2f), my speed %.2f\n",
					CPools::GetVehiclePool()->GetIndex(best), bd, best->m_vecMoveSpeed.Magnitude(), v->m_vecMoveSpeed.Magnitude());
		}else if(frames % 30 == 0) printf("[COOP] test: ramming: no moving car within 80 m\n");
	}
	return false;
}

bool
Hook_COOP_DRIVE(void)
{
	// test only: the guest's own pad drives (its car is simulated here too)
	if(getenv("COOP_DRIVE") && guest.guestActive && FindPlayerVehicle()
		&& frames >= (getenv("COOP_DRIVEFROM") ? EnvFrame("COOP_DRIVEFROM") : 0)){
		CPad *pad = CPad::GetPad(0);
		if(getenv("COOP_DRIVEUNTIL") && frames >= EnvFrame("COOP_DRIVEUNTIL")){	// then brake to a stop and let go
			if(FindPlayerVehicle()->m_vecMoveSpeed.Magnitude() > 0.01f) pad->NewState.Square = 255;
			return false;
		}
		TestDrivePedals(pad, 255);
		pad->NewState.LeftStickX = TestSteer();
		pad->NewState.LeftStickY = TestPitch();
	}
	return false;
}

// test only: the car the guest drives (or last drove), its position on each side every 6 frames, to compare by wall time
bool
Hook_COOP_WATCHCAR(void)
{
	static int32 ref = -1;
	CVehicle *v = nil;
	if(isHost){ if(host.guestCurVeh >= 0) v = CPools::GetVehicle(host.guestCurVeh); }
	else v = FindPlayerVehicle();
	if(v) ref = CPools::GetVehicleRef(v);
	else if(ref >= 0) v = CPools::GetVehicle(ref);
	static CVector last;
	static bool had;
	if(v && had && v->m_vecMoveSpeed.Magnitude() < 0.05f && (v->GetPosition() - last).Magnitude() > 0.3f)
		printf("[COOP] test: watched car jumped %.2f m at wall %u\n", (v->GetPosition() - last).Magnitude(), NowMs());
	had = v != nil;
	if(v) last = v->GetPosition();
	if(v && frames % 6 == 0)
		printf("[COOP] test: watched car at %.2f %.2f %.2f speed %.3f driver %d at wall %u\n",
			v->GetPosition().x, v->GetPosition().y, v->GetPosition().z, v->m_vecMoveSpeed.Magnitude(), v->pDriver ? 1 : 0, NowMs());
	return false;
}

bool
Hook_AuditOwnCarShake(void)
{
	// how much the car this player sits in shakes: frame-to-frame change of its step, while it moves (host too: as passenger it rides the
	// placed copy of the guest's car)
	if(coopAudit && (isHost || guest.guestActive) && FindPlayerVehicle()){
		static CVector p0, p1;
		static int n, frames2;
		static float sum, sumH, h0, h1;
		static uint32 since, jerkWall1;
		static float jerkStep1, jerkStep2;	// the last frame's time step and wall clock (a jerk from uneven frames, not from the car)
		CVector p2 = FindPlayerVehicle()->GetPosition();
		float h2 = FindPlayerVehicle()->GetForward().Heading();
		if(frames2++ >= 2 && frames > jerkTestKick + 2 && FindPlayerVehicle()->m_vecMoveSpeed.Magnitude() > 0.05f){
			// the last step against the one before, scaled by their time steps (this runs before the world step: p1 -> p2 is the last
			// frame's, jerkStep1): an uneven frame is no shake (at 25 m/s and 20 fps a 2.45 -> 2.93 step read 0.45 m)
			float jerk = ((p2 - p1) - (p1 - p0)*(jerkStep2 > 0.0f ? jerkStep1/jerkStep2 : 1.0f)).Magnitude();
			sum += jerk;
			if(jerk > 0.3f)
				printf("[COOP] jerk frame of my car: %.2f m (step %.2f -> %.2f m, speed %.1f m/s, state age %d ms, time steps %.2f -> %.2f, frame %d ms) at wall %u\n",
					jerk, (p1 - p0).Magnitude(), (p2 - p1).Magnitude(), FindPlayerVehicle()->m_vecMoveSpeed.Magnitude()*50.0f,
					(int32)(NowMs() - remoteAtMs), jerkStep1, CTimer::GetTimeStep(), (int32)(NowMs() - jerkWall1), NowMs());
			float a = h2 - h1, b = h1 - h0;	// turning rate change, wrapped
			while(a > PI) a -= TWOPI;
			while(a < -PI) a += TWOPI;
			while(b > PI) b -= TWOPI;
			while(b < -PI) b += TWOPI;
			sumH += Abs(a - b);
			n++;
		}
		p0 = p1;
		p1 = p2;
		h0 = h1;
		h1 = h2;
		jerkStep2 = jerkStep1;
		jerkStep1 = CTimer::GetTimeStep();
		jerkWall1 = NowMs();
		if(!since) since = NowMs();
		if(CoopElapsed(NowMs(), since) > 5000){
			if(n)
				printf("[COOP] own car jerk %.3f m heading %.4f rad (%d frames, %s)\n",
					sum/n, sumH/n, n,
					isHost ? (FindPlayerVehicle()->pDriver == FindPlayerPed() ? "host driving" : "host passenger")
						: Predicting(FindPlayerVehicle()) ? "predicted" : "mirrored");
			sum = sumH = 0;
			n = 0;
			since = NowMs();
		}
	}
	return false;
}

// the shake audit of the car the other player drives, seen from outside (ShakeOfOtherCar)
struct OtherCarShake
{
	CVector pos0, pos1;	// where it was drawn two frames and one frame ago
	float step1, step2;	// the time steps of the last frame and the one before (the audit runs before the world step: the newest move is the last frame's)
	float sum;	// metres of shake summed over the window
	int frames, counted;	// frames seen in a row, frames in the sum
	uint32 since;	// the window's start (NowMs)
};
static OtherCarShake otherShake;

bool
Hook_AuditOtherCarShake(void)
{
	// how much the car the other player drives shakes as drawn here while I am not in it: the same measure as Hook_AuditOwnCarShake
	if(!coopAudit || !(isHost || guest.guestActive)) return false;
	CVehicle *v = nil;
	if(isHost){
		if(host.guestCurVeh >= 0 && host.guestCurSeat == 0) v = CPools::GetVehicle(host.guestCurVeh);
	}else
		for(int i = 0; i < COOP_MIRROR_VEHS; i++) if(guest.mirrorVehs[i].veh && guest.mirrorVehs[i].hostDrives) v = guest.mirrorVehs[i].veh;
	OtherCarShake &a = otherShake;
	if(!v || v == FindPlayerVehicle()){
		a.frames = 0;
		return false;
	}
	CVector pos2 = v->GetPosition();
	if(a.frames++ >= 2 && v->m_vecMoveSpeed.Magnitude() > 0.05f){
		float shake = ((pos2 - a.pos1) - (a.pos1 - a.pos0)*(a.step2 > 0.0f ? a.step1/a.step2 : 1.0f)).Magnitude();
		a.sum += shake;
		a.counted++;
		if(shake > 0.3f)
			printf("[COOP] jerk frame of the other car: %.2f m (step %.2f -> %.2f m, speed %.1f m/s, time steps %.2f -> %.2f) at wall %u\n",
				shake, (a.pos1 - a.pos0).Magnitude(), (pos2 - a.pos1).Magnitude(), v->m_vecMoveSpeed.Magnitude()*COOP_STEPS_PER_S,
				a.step2, a.step1, NowMs());
	}
	a.pos0 = a.pos1;
	a.pos1 = pos2;
	a.step2 = a.step1;
	a.step1 = CTimer::GetTimeStep();
	if(!a.since) a.since = NowMs();
	if(CoopElapsed(NowMs(), a.since) > 5000){
		if(a.counted) printf("[COOP] other car jerk %.3f m (%d frames, seen by the %s)\n", a.sum/a.counted, a.counted, isHost ? "host" : "guest");
		a.sum = 0.0f;
		a.counted = 0;
		a.since = NowMs();
	}
	return false;
}

// the shake audit of traffic as the guest draws it (Hook_AuditTrafficShake): per mirror the last two drawn positions
struct TrafficShake
{
	CVehicle *veh[COOP_MIRROR_VEHS];	// the car the slot's history is of
	CVector pos0[COOP_MIRROR_VEHS], pos1[COOP_MIRROR_VEHS];
	int frames[COOP_MIRROR_VEHS];
	float step1;	// the time step of the frame before (the glide ran this frame, before this audit: the newest move is this frame's)
	float sum, worst;	// metres of shake summed over the window, its worst frame
	int counted;
	uint32 since;
};
static TrafficShake trafficShake;

bool
Hook_AuditTrafficShake(void)
{
	// how much moving mirror cars within 60 m shake as drawn on the guest (not the host's car, not the guest's own): the measure of
	// Hook_AuditOwnCarShake, the mean over cars and frames
	if(!coopAudit || isHost || !guest.guestActive) return false;
	TrafficShake &a = trafficShake;
	CVector me = FindPlayerCoors();
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh &m = guest.mirrorVehs[i];
		if(!m.veh || m.hostDrives || m.veh == FindPlayerVehicle() || (m.veh->GetPosition() - me).Magnitude() > 60.0f){
			a.veh[i] = nil;
			continue;
		}
		if(a.veh[i] != m.veh){
			a.veh[i] = m.veh;
			a.frames[i] = 0;
		}
		CVector pos2 = m.veh->GetPosition();
		if(a.frames[i]++ >= 2 && (pos2 - a.pos1[i]).Magnitude() > 0.02f){
			float shake = ((pos2 - a.pos1[i]) - (a.pos1[i] - a.pos0[i])*(a.step1 > 0.0f ? CTimer::GetTimeStep()/a.step1 : 1.0f)).Magnitude();
			a.sum += shake;
			a.worst = Max(a.worst, shake);
			if(shake > 0.3f)
				printf("[COOP] jerk frame of traffic: mirror %d %.2f m (step %.2f -> %.2f m, listed speed %.1f m/s, list age %d ms, local %d owned %d held %d"
					" kinematic %d status %d, %.0f m off, time steps %.2f -> %.2f) at wall %u\n",
					m.id, shake, (a.pos1[i] - a.pos0[i]).Magnitude(), (pos2 - a.pos1[i]).Magnitude(), m.speed.Magnitude()*COOP_STEPS_PER_S,
					(int32)(NowMs() - m.posTime), m.localUntil != 0, m.owned, m.posHeld, m.kineSet, m.veh->GetStatus(), (pos2 - me).Magnitude(),
					a.step1, CTimer::GetTimeStep(), NowMs());
			a.counted++;
		}
		a.pos0[i] = a.pos1[i];
		a.pos1[i] = pos2;
	}
	a.step1 = CTimer::GetTimeStep();
	if(!a.since) a.since = NowMs();
	if(CoopElapsed(NowMs(), a.since) > 5000){
		if(a.counted) printf("[COOP] traffic jerk %.3f m, worst %.2f m (%d car frames)\n", a.sum/a.counted, a.worst, a.counted);
		a.sum = a.worst = 0.0f;
		a.counted = 0;
		a.since = NowMs();
	}
	return false;
}

bool
Hook_AuditOwnCar(void)
{
	// this side's own car as shown here (on the guest, health and damage come from the host)
	if(coopAudit && (isHost || guest.guestActive) && FindPlayerVehicle()){
		static uint32 lastO;
		if(CoopEvery(lastO, 1000)){
			CVehicle *v = FindPlayerVehicle();
			printf("[COOP] own car up %.2f health %.0f at %.1f %.1f %.1f turret %.2f, status %d, speed %.1f m/s, gas %.2f brake %.2f handbrake %d, autopilot mission %d cruise %d style %d nodes %d>%d>%d, slowed for cars %d, engine %d\n",
				v->GetUp().z, v->m_fHealth, v->GetPosition().x, v->GetPosition().y, v->GetPosition().z,
				v->IsCar() ? ((CAutomobile*)v)->m_fCarGunLR : 0.0f, v->GetStatus(), v->m_vecMoveSpeed.Magnitude()*50.0f, v->m_fGasPedal,
				v->m_fBrakePedal, (int)v->bIsHandbrakeOn, v->AutoPilot.m_nCarMission, v->AutoPilot.m_nCruiseSpeed,
				v->AutoPilot.m_nDrivingStyle, v->AutoPilot.m_nPrevRouteNode, v->AutoPilot.m_nCurrentRouteNode,
				v->AutoPilot.m_nNextRouteNode, (int)v->AutoPilot.m_bSlowedDownBecauseOfCars, (int)v->bEngineOn);
		}
	}
	return false;
}

bool
Hook_COOP_RADIO(void)
{
	if(getenv("COOP_RADIO") && FindPlayerVehicle() && (isHost || guest.guestActive)){	// test only: this side's car plays that station
		static bool said;
		if(FindPlayerVehicle()->m_nRadioStation != atoi(getenv("COOP_RADIO"))){	// and this game's radio plays it, as after the station key
			FindPlayerVehicle()->m_nRadioStation = atoi(getenv("COOP_RADIO"));
			MusicManager.RetuneToCar();
		}
		if(!said){
			said = true;
			printf("[COOP] test: radio station %d\n", atoi(getenv("COOP_RADIO")));
		}
	}
	return false;
}

bool
Hook_COOP_LOCKCAR(void)
{
	// test only: the spawned car is locked like a mission car
	if(getenv("COOP_LOCKCAR") && isHost && frames == EnvFrame("COOP_LOCKCAR") && TestCar()){
		TestCar()->m_nDoorLock = CARLOCK_LOCKED;
		printf("[COOP] test: car locked\n");
	}
	return false;
}

bool
Hook_COOP_ALARM(void)
{
	// test only: the spawned car's alarm goes off for 10 s
	if(getenv("COOP_ALARM") && isHost && frames == EnvFrame("COOP_ALARM") && TestCar()){
		TestCar()->m_nAlarmState = 10000;
		printf("[COOP] test: car alarm on\n");
	}
	return false;
}

bool
Hook_COOP_BLOWCAR(void)
{
	// test only: the spawned car blows up with whoever sits in it
	if(getenv("COOP_BLOWCAR") && isHost && frames == EnvFrame("COOP_BLOWCAR") && TestCar()){
		TestCar()->BlowUpCar(nil);
		printf("[COOP] test: car blown up\n");
	}
	return false;
}

bool
Hook_COOP_FLIPOWNED(void)
{
	static bool done;
	// test only (guest): the first car it owns that has a driver lands on its roof, as a police car in a chase does
	if(getenv("COOP_FLIPOWNED") && !done && !isHost && guest.guestActive && frames >= EnvFrame("COOP_FLIPOWNED")){
		for(int i = 0; i < COOP_MIRROR_VEHS && !done; i++){
			MirrorVeh *m = &guest.mirrorVehs[i];
			if(!m->veh || !m->owned || !m->wasGranted || !m->veh->pDriver) continue;
			CVehicle *v = m->veh;
			CWorld::Remove(v);
			v->GetMatrix().GetUp() = -v->GetUp();
			v->GetMatrix().GetRight() = -v->GetRight();
			v->GetMatrix().GetPosition().z += 1.5f;
			v->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
			v->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
			CWorld::Add(v);
			done = true;
			printf("[COOP] test: owned car %d flipped onto its roof\n", m->id);
		}
	}
	return false;
}

bool
Hook_COOP_FLIPGUESTCAR(void)
{
	// test only: the guest's car lands on its roof (on the side that owns its motion: the guest; COOP_FLIPGUESTCAR on the host shows the
	// old host-side flip)
	if(getenv("COOP_FLIPGUESTCAR") && frames == EnvFrame("COOP_FLIPGUESTCAR")
		&& (isHost ? host.guestCurVeh >= 0 : Predicting(FindPlayerVehicle()))){
		CVehicle *v = isHost ? CPools::GetVehicle(host.guestCurVeh) : FindPlayerVehicle();
		if(v){
			CWorld::Remove(v);
			v->GetMatrix().GetUp() = -v->GetUp();
			v->GetMatrix().GetRight() = -v->GetRight();
			v->GetMatrix().GetPosition().z += 1.5f;
			CWorld::Add(v);
			printf("[COOP] test: guest's car flipped\n");
		}
	}
	return false;
}

bool
Hook_COOP_GARAGETEST(void)
{
	// test only: park the guest's car in the nearest Pay 'n' Spray; COOP_GARAGEDZ=<m>: its height over the box's bottom (else the floor found)
	if(getenv("COOP_GARAGETEST") && isHost && frames == EnvFrame("COOP_GARAGETEST") && host.guestCurVeh >= 0){
		CVehicle *gv = CPools::GetVehicle(host.guestCurVeh);
		CGarage *best = nil;
		for(int i = 0; i < NUM_GARAGES; i++){
			CGarage &g = CGarages::aGarages[i];
			if(!g.IsUsed()
				|| (getenv("COOP_GARAGEHIDE") ? g.m_eGarageType != atoi(getenv("COOP_GARAGEHIDE")) :	// that type (a hideout)
					getenv("COOP_GARAGEBOMB") ? (!strcmp(getenv("COOP_GARAGEBOMB"),
					"3") ? g.m_eGarageType != GARAGE_BOMBSHOP3 : !(g.m_eGarageType == GARAGE_BOMBSHOP1
					|| g.m_eGarageType == GARAGE_BOMBSHOP2 || g.m_eGarageType == GARAGE_BOMBSHOP3)) : g.m_eGarageType != GARAGE_RESPRAY))
				continue;
			if(!best
				|| (CVector2D((COOP_GARAGE_MINX(g)+COOP_GARAGE_MAXX(g))/2,
					(COOP_GARAGE_MINY(g)+COOP_GARAGE_MAXY(g))/2)
						- CVector2D(gv->GetPosition())).MagnitudeSqr() < (CVector2D((COOP_GARAGE_MINX(*best)+COOP_GARAGE_MAXX(*best))/2,
					(COOP_GARAGE_MINY(*best)+COOP_GARAGE_MAXY(*best))/2) - CVector2D(gv->GetPosition())).MagnitudeSqr())
				best = &g;
		}
		if(gv && best){
			CVector2D mid, along;
			float l1, l2;
			// (VC garages are rotated rectangles: the middle of the rectangle, not of its bounding box)
			GameGarageShape(*best, mid, along, l1, l2);
			CVector c(mid.x, mid.y, COOP_GARAGE_MINZ(*best) + 1.0f);
			gv->SetHeading(CGeneral::GetATanOfXY(along.x, along.y) - HALFPI);	// the car lies along the longer side
			printf("[COOP] test: garage %d sides %.1f x %.1f, car heading along the longer one\n",
				(int)(best - CGarages::aGarages), l1, l2);
			CStreaming::LoadScene(c);
			// the floor (a ground probe from above found the roof or the street below)
			c.z = COOP_GARAGE_MINZ(*best) + (getenv("COOP_GARAGEDZ") ? atof(getenv("COOP_GARAGEDZ")) : 1.0f);
			// a floor above the box's bottom: III's Shoreside remote-bomb shop has its box at z 56 and its floor at 57.6 over a void (the
			// land piece is open under it), and a car parked 1 m over the box's bottom fell to -70
			if(!getenv("COOP_GARAGEDZ")){
				bool found = false;
				float gz = CWorld::FindGroundZFor3DCoord(c.x, c.y, COOP_GARAGE_MINZ(*best) + 3.0f, &found);	// probed from under the roof
				if(found && gz > COOP_GARAGE_MINZ(*best) + 0.3f && gz < COOP_GARAGE_MINZ(*best) + 3.0f){
					c.z = gz + 1.0f;
					printf("[COOP] test: garage floor at %.2f, %.2f over the box's bottom\n", gz, gz - COOP_GARAGE_MINZ(*best));
				}
			}
			gv->Teleport(c);
			gv->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			printf("[COOP] test: guest car parked in the Pay 'n' Spray at %.0f %.0f %.0f (state %d, garage type %d)\n",
				c.x, c.y, c.z, best->m_eGarageState, (int)best->m_eGarageType);
		}
	}
	return false;
}

}	// namespace CoopTest
