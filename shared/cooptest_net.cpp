// Test hooks about the link and the world's sync: dropped links, frame rate, clock and weather, the mirror and debug-port queries.
// A test build only (coop_test.h).
#include "coop_internal.h"
#include "coop_test_access.h"
#include "cooptest_internal.h"

namespace CoopTest {

// what one player sees round it (COOP_POPLOG's "pop near:" line; a solo game's are the scenarios' floors): the people on foot within 60 m in
// its own area (an interior's, or the street's), the traffic (random cars; on the guest every car but its own, the copies of the host's) within
// 60 m and how much of it moves (over 1 m/s)
static const float COOP_POP_NEAR_M = 60.0f;
static const float COOP_POP_MOVING = 0.02f;	// m_vecMoveSpeed per 1/50 s: 1 m/s
static void
PopNearCount(const CVector &at, int area, bool randomOnly, int *peds, int *traffic, int *moving)
{
	*peds = *traffic = *moving = 0;
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	for(int i = 0; i < pp->GetSize(); i++){
		CPed *p = pp->GetSlot(i);
		if(!p || p->IsPlayer() || p == proxy || p == host.sensor || p->bInVehicle || CoopPedArea(p) != area) continue;
		*peds += (p->GetPosition() - at).Magnitude2D() < COOP_POP_NEAR_M;
	}
	CVehiclePool *vp = CPools::GetVehiclePool();
	for(int i = 0; i < vp->GetSize(); i++){
		CVehicle *v = vp->GetSlot(i);
		if(!v || (randomOnly ? v->VehicleCreatedBy != RANDOM_VEHICLE : v == FindPlayerVehicle())
			|| (v->GetPosition() - at).Magnitude2D() >= COOP_POP_NEAR_M) continue;
		(*traffic)++;
		*moving += v->m_vecMoveSpeed.Magnitude() > COOP_POP_MOVING;
	}
}
static void
PopNearLine(const CVector &h, const CVector &g, bool linked)
{
	int hp, ht, hm, gp = -1, gt = -1, gm = -1;
	PopNearCount(h, CoopArea(), true, &hp, &ht, &hm);
	if(linked) PopNearCount(g, remote.area, true, &gp, &gt, &gm);
	printf("[COOP] pop near: host peds %d traffic %d moving %d area %d; guest peds %d traffic %d moving %d area %d, linked %d\n",
		hp, ht, hm, (int)CoopArea(), gp, gt, gm, linked ? (int)remote.area : -1, (int)linked);
}

bool
Hook_COOP_POPLOG(void)
{
	// test only: COOP_POPLOG=1 counts the street around both players every 5 s (host); the guest what its own game shows round it
	if(getenv("COOP_POPLOG") && !TestHost() && guest.guestActive && FindPlayerPed()){
		static uint32 seenAt;
		if(CoopEvery(seenAt, 5000)){
			int p, t, m;
			PopNearCount(FindPlayerCoors(), CoopArea(), false, &p, &t, &m);
			printf("[COOP] pop seen: peds %d cars %d moving %d area %d\n", p, t, m, (int)CoopArea());
		}
	}
	{
		static uint32 popAt;
		if(getenv("COOP_POPLOG") && TestHost() && FindPlayerPed() && CoopEvery(popAt, 5000)){
			CVector h = FindPlayerCoors(), g(remote.x, remote.y, remote.z);
			bool linked = coopState == COOP_LINKED && haveRemote;
			int byType[32] = {}, byState[64] = {}, hostType[32] = {};
			int peds = 0, onFoot = 0, ph60 = 0, ph120 = 0, pg60 = 0, pg120 = 0, cars = 0, ch60 = 0, ch120 = 0, cg60 = 0, cg120 = 0;
			CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
			for(int i = 0; i < pp->GetSize(); i++){
				CPed *p = pp->GetSlot(i);
				if(!p || p->IsPlayer() || p == proxy || p == host.sensor) continue;
				peds++;
				if(p->bInVehicle) continue;
				onFoot++;
				float dh = (p->GetPosition() - h).Magnitude2D(), dg = linked ? (p->GetPosition() - g).Magnitude2D() : 1e9f;
				ph60 += dh < 60.0f;
				ph120 += dh < 120.0f;
				pg60 += dg < 60.0f;
				pg120 += dg < 120.0f;
				if(dg < 60.0f && p->m_nPedType < ARRAY_SIZE(byType)) byType[p->m_nPedType]++;
				if(dh < 60.0f && p->m_nPedType < ARRAY_SIZE(hostType)) hostType[p->m_nPedType]++;
				if(dg < 60.0f) byState[p->m_nPedState < 63 ? p->m_nPedState : 63]++;
			}
			char types[256] = "", states[512] = "";
			for(int t = 0; t < ARRAY_SIZE(byType); t++) if(byType[t]) sprintf(types + strlen(types), " %d:%d", t, byType[t]);
			for(int t = 0; t < ARRAY_SIZE(byState); t++) if(byState[t]) sprintf(states + strlen(states), " %d:%d", t, byState[t]);
			printf("[COOP] pop: peds on foot within 60 m of the guest by type%s, by state%s\n", types, states);
			types[0] = 0;
			for(int t = 0; t < ARRAY_SIZE(hostType); t++) if(hostType[t]) sprintf(types + strlen(types), " %d:%d", t, hostType[t]);
			printf("[COOP] pop: peds on foot within 60 m of the host by type%s\n", types);
			CVehiclePool *vp = CPools::GetVehiclePool();
			for(int i = 0; i < vp->GetSize(); i++){
				CVehicle *v = vp->GetSlot(i);
				if(!v || v->IsTrain() || v->IsPlane() || v->IsHeli()) continue;
				cars++;
				float dh = (v->GetPosition() - h).Magnitude2D(), dg = linked ? (v->GetPosition() - g).Magnitude2D() : 1e9f;
				ch60 += dh < 60.0f;
				ch120 += dh < 120.0f;
				cg60 += dg < 60.0f;
				cg120 += dg < 120.0f;
			}
			printf("[COOP] pop: peds %d (on foot %d; host 60 m %d, 120 m %d; guest 60 m %d, 120 m %d), cars %d (host 60 m %d, 120 m %d; guest 60 m %d, 120 m %d), random cars %d, parked %d, pool peds %d/%d, players %.0f m apart, linked %d\n",
				peds, onFoot, ph60, ph120, pg60, pg120, cars, ch60, ch120, cg60, cg120,
				CCarCtrl::NumRandomCars, CCarCtrl::NumParkedCars, pp->GetNoOfUsedSpaces(), pp->GetSize(),
				linked ? (g - h).Magnitude2D() : -1.0f, (int)linked);
			PopNearLine(h, g, linked);
		}
	}
	return false;
}

bool
Hook_COOP_DROPLINK(void)
{
	// test only: this side's socket closes; both time out, then host/join again
	if(getenv("COOP_DROPLINK") && coopState == COOP_LINKED && frames == EnvFrame("COOP_DROPLINK")){
		CloseSocket();
		printf("[COOP] test: link dropped\n");
	}
	return false;
}

bool
Hook_COOP_HOSTSKIP(void)
{
	// test only: the host skips its cutscene
	if(getenv("COOP_HOSTSKIP") && isHost && frames == EnvFrame("COOP_HOSTSKIP") && CCutsceneMgr::IsRunning())
		CCutsceneMgr::FinishCutscene();
	return false;
}

bool
Hook_COOP_WORLDLOG(void)
{
	if(getenv("COOP_WORLDLOG") && FindPlayerPed()){	// test only: fires and script-made objects near me
		static uint32 lastWL;
		if(CoopEvery(lastWL, 5000)){
			CVector me = FindPlayerPed()->GetPosition();
			int fires = 0, vfires = 0;
			for(int i = 0; i < NUM_FIRES; i++){
				CFire &f = gFireManager.m_aFires[i];
				if(!f.m_bIsOngoing) continue;
				if((f.m_vecPos - me).Magnitude2D() > 250.0f) continue;
				if(f.m_pEntity) vfires++; else fires++;
			}
			int byType[8] = {0};
			char names[300] = "";
			CObjectPool *op = CPools::GetObjectPool();
			for(int i = 0; i < op->GetSize(); i++){
				CObject *o = op->GetSlot(i);
				if(!o || (o->GetPosition() - me).Magnitude2D() > 250.0f) continue;
				if(o->ObjectCreatedBy >= 0 && o->ObjectCreatedBy < 8) byType[(int)o->ObjectCreatedBy]++;
				if(o->ObjectCreatedBy == MISSION_OBJECT && strlen(names) < 250){
					char b[40];
					snprintf(b, sizeof(b), "%s ", CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName());
					strcat(names, b);
				}
			}
			{
				int sw = 0, iv = 0;
				for(int i = 0; i < MAX_NUM_BUILDING_SWAPS; i++) sw += CTheScripts::BuildingSwapArray[i].m_pBuilding != nil;
				for(int i = 0; i < MAX_NUM_INVISIBILITY_SETTINGS; i++) iv += CTheScripts::InvisibilitySettingArray[i] != nil;
				printf("[COOP] world %s edits: %d building swaps, %d hidden objects\n", MyName(), sw, iv);
			}
			{	// every wrecked or burning car anywhere, and how far it is
				CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
				for(int i = 0; i < vp->GetSize(); i++){
					CVehicle *v = vp->GetSlot(i);
					if(!v || !(v->GetStatus() == STATUS_WRECKED || v->m_pCarFire || v->bRenderScorched)) continue;
					printf("[COOP] world %s car %s: %.0f m away, wrecked %d fire %d scorched %d health %.0f, mirrored here %d\n",
						MyName(), CModelInfo::GetModelInfo(v->GetModelIndex())->GetModelName(),
						(v->GetPosition() - me).Magnitude2D(), v->GetStatus() == STATUS_WRECKED, v->m_pCarFire != nil,
						(int)v->bRenderScorched, v->m_fHealth, isHost ? -1 : FindMirrorVeh(v) != nil);
				}
			}
			{	// persistent particle effects (script fires, smoke, steam)
				int byT[24] = {0};
				float nearest[24];
				for(int i = 0; i < 24; i++) nearest[i] = 1e9f;
				for(int i = 0; i < MAX_PARTICLEOBJECTS; i++){
					CParticleObject &po = gPObjectArray[i];
					if(po.m_nState == POBJECTSTATE_FREE) continue;
					int t = Clamp((int)po.m_Type, 0, 23);
					byT[t]++;
					float d = (po.GetPosition() - me).Magnitude2D();
					if(d < nearest[t]) nearest[t] = d;
				}
				char b[400] = "";
				for(int t = 0; t < 24; t++)
					if(byT[t]){
						char c[40];
						snprintf(c, sizeof(c), "type%d x%d (nearest %.0f m) ", t, byT[t], nearest[t]);
						strcat(b, c);
					}
				printf("[COOP] world %s particle objects: %s\n", MyName(), b);
			}
			printf("[COOP] world %s: fires %d (+%d on entities), objects by creator [%d %d %d %d %d], mission objects: %s\n",
				MyName(), fires, vfires, byType[0], byType[1], byType[2], byType[3], byType[4], names);
		}
	}
	return false;
}

bool
Hook_COOP_HOSTPOP(void)
{
	// test only: what exists around each player on the host?
	if(getenv("COOP_HOSTPOP") && isHost && coopState == COOP_LINKED && haveRemote && FindPlayerPed()){
		static uint32 lastH;
		if(CoopEvery(lastH, 3000)){
			CVector g(remote.x, remote.y, remote.z), h = FindPlayerPed()->GetPosition();
			int pg = 0, ph = 0, vg = 0, vh = 0;
			CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
			for(int i = 0; i < pp->GetSize(); i++){
				CPed *e = pp->GetSlot(i);
				if(!e || IsProxyEntity(e)) continue;
				if((e->GetPosition() - g).Magnitude2D() < 70.0f) pg++;
				if((e->GetPosition() - h).Magnitude2D() < 70.0f) ph++;
			}
			CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
			for(int i = 0; i < vp->GetSize(); i++){
				CVehicle *e = vp->GetSlot(i);
				if(!e || IsProxyEntity(e)) continue;
				if((e->GetPosition() - g).Magnitude2D() < 70.0f) vg++;
				if((e->GetPosition() - h).Magnitude2D() < 70.0f) vh++;
			}
			printf("[COOP] host world: near host %d peds %d vehicles, near guest %d peds %d vehicles (guest %.0f m away, pass %d)\n",
				ph, vh, pg, vg, (g - h).Magnitude2D(), (int)passActive);
		}
	}
	return false;
}

bool
Hook_COOP_MIRRORLOG(void)
{
	if(getenv("COOP_MIRRORLOG") && !isHost && guest.guestActive && FindPlayerPed()){	// test only: how many mirrored things are near me?
		static uint32 lastM;
		if(CoopEvery(lastM, 3000)){
			int np = 0, nv = 0, np2 = 0, nv2 = 0;
			for(int i = 0; i < COOP_MIRROR_PEDS; i++) if(guest.mirrorPeds[i].ped){
				np2++;
				if((guest.mirrorPeds[i].ped->GetPosition() - FindPlayerPed()->GetPosition()).Magnitude2D() < 70.0f) np++;
			}
			for(int i = 0; i < COOP_MIRROR_VEHS; i++) if(guest.mirrorVehs[i].veh){
				nv2++;
				if((guest.mirrorVehs[i].veh->GetPosition() - FindPlayerPed()->GetPosition()).Magnitude2D() < 70.0f) nv++;
			}
			printf("[COOP] mirrors near me: %d peds, %d vehicles (of %d / %d total)\n", np, nv, np2, nv2);
		}
	}
	return false;
}

bool
Hook_COOP_CLOCK(void)
{
	// test only (videos): the host's clock at this hour from early on (the guest follows the host's clock)
	if(getenv("COOP_CLOCK") && TestHost() && (frames == 150 || frames == 400 || frames == 900)){
		CClock::SetGameClock(atoi(getenv("COOP_CLOCK")), 0);
		if(getenv("COOP_SETWEATHER")) CWeather::ForceWeatherNow(atoi(getenv("COOP_SETWEATHER")));
	}
	return false;
}

bool
Hook_COOP_SETWEATHER(void)
{
	if(getenv("COOP_SETWEATHER") && frames == 700 && TestHost()){	// test only: switch the host to this weather and a different time
		CWeather::ForceWeatherNow(atoi(getenv("COOP_SETWEATHER")));
		CClock::SetGameClock(14, 5);
	}
	return false;
}

bool
Hook_COOP_WEATHERLOG(void)
{
	if(getenv("COOP_WEATHERLOG")){	// test only: the values both sides should agree on
		static uint32 lastW;
		if(CoopEvery(lastW, 2000)){
			printf("[COOP] weather %s: clock %02d:%02d old %d new %d interp %.2f rain %.2f fog %.2f cloud %.2f wind %.2f wet %.2f\n",
				MyName(), CClock::GetHours(), CClock::GetMinutes(), CWeather::OldWeatherType, CWeather::NewWeatherType,
				CWeather::InterpolationValue, CWeather::Rain, CWeather::Foggyness, CWeather::CloudCoverage, CWeather::Wind,
				CWeather::WetRoads);
		}
	}
	return false;
}

bool
Hook_COOP_FPSSETTING(void)
{
	// test only: the co-op framerate as the menu sets it (0 = 30, 1 = 60); run with coop-run's COOP_SETFPS=none
	if(getenv("COOP_FPSSETTING")) CCoop::fpsSetting = atoi(getenv("COOP_FPSSETTING"));
	return false;
}

bool
Hook_COOP_SETFPS(void)
{
	// test only: this side's frame rate (0 = uncapped: the menu's frame limiter off), over the guest's 60 fps mode
	if(getenv("COOP_SETFPS")){
		int want = atoi(getenv("COOP_SETFPS"));
		if(want > 0){
			RsGlobal.maxFPS = want;
			COOP_FRAME_LIMITER = true;
		}
		else COOP_FRAME_LIMITER = false;
	}
	return false;
}

bool
Hook_COOP_FPS(void)
{
	if(getenv("COOP_FPS")){	// test only: frame rate and how long this module takes per frame
		static uint32 lastF, prevT, worst;
		static int nf;
		nf++;
		uint32 t = NowMs();
		if(prevT && t - prevT > worst) worst = t - prevT;	// the slowest frame in the interval
		prevT = t;
		if(CoopLongAgo(t, lastF, 2000)){
			COnscreenTimerEntry &te = COOP_ONSCN_CLOCK;
			if(lastF)
				printf("[COOP] fps %s: %.1f (linked for %d s), slowest frame %u ms, game time step %.2f, game time %u; mission timer var %u = %d disabled %d\n",
					MyName(), nf*1000.0f/(t - lastF),
					coopState == COOP_LINKED ? (int)((NowMs() - coopLink.linkedAt)/1000) : -1, worst, CTimer::GetTimeStep(),
					CTimer::GetTimeInMilliseconds(), te.COOP_CLOCK_OFF,
					te.COOP_CLOCK_OFF ? *CTheScripts::GetPointerToScriptVariable(te.COOP_CLOCK_OFF) : 0,
					(int)CUserDisplay::OnscnTimer.m_bDisabled);
			if(lastF && isHost && host.sensor && host.sensor->m_pWanted)
				printf("[COOP] guest wanted %d chaos %d\n", host.sensor->m_pWanted->GetWantedLevel(), host.sensor->m_pWanted->m_nChaos);
			lastF = t;
			nf = 0;
			worst = 0;
		}
	}
	return false;
}

bool
Hook_COOP_STALL(void)
{
	// test only: "+ms,dur[,every]": this game's frame stalls dur ms once (what the socket's receive buffer holds while the game is busy:
	// COOP_RCVBUF), or again every `every` ms (a game that hitches: what a hitch does to the cars drawn from it or in it)
	static bool done;
	static uint32 stalledAt;
	static int every;
	if(getenv("COOP_STALL") && (done ? every > 0 && CoopElapsed(NowMs(), stalledAt) >= every : frames >= EnvFrame("COOP_STALL"))){
		const char *c = strchr(getenv("COOP_STALL"), ',');
		int dur = c ? atoi(c + 1) : 500;
		const char *e = c ? strchr(c + 1, ',') : nil;
		every = e ? atoi(e + 1) : 0;
		if(!done || coopAudit) printf("[COOP] test: stalling %d ms at wall %u\n", dur, NowMs());
		done = true;
#ifdef _WIN32
		Sleep(dur);
#else
		usleep(dur*1000);
#endif
		stalledAt = NowMs();
	}
	return false;
}

bool
Hook_COOP_FREECONTROLS(void)
{
	// test only (benchmarks): the skipped intro's MakePlayerSafe lock came back on the host after it got into a car
	if(getenv("COOP_FREECONTROLS") && !CCutsceneMgr::IsRunning()) CPad::GetPad(0)->DisablePlayerControls &= ~PLAYERCONTROL_PLAYERINFO;
	return false;
}

bool
Hook_COOP_WARPHOLD(void)
{
	// test only: the exit key held (as the cutscene skip) while the script warps the host into the test car
	if(getenv("COOP_WARPHOLD") && isHost && TestCar() && frames >= EnvFrame("COOP_WARPHOLD") && frames < EnvFrame("COOP_WARPHOLD") + 20){
		// pressed in the warp's own frame (the skip press), held on
		if(frames >= EnvFrame("COOP_WARPHOLD") + 5) CPad::GetPad(0)->NewState.Triangle = 255;
		if(frames == EnvFrame("COOP_WARPHOLD") + 5){
			CPed *me = FindPlayerPed();
			me->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, TestCar());
			me->WarpPedIntoCar(TestCar());
			CCoop::exitKeyHeldAtWarp = true;
			printf("[COOP] test: warped into the car with the exit key held\n");
		}
	}
	return false;
}

bool
Hook_COOP_REPORTBUG(void)
{
	// test only: the pause menu's REPORT BUG with a note typed (COOP_REPORTBUGNOTE, else a fixed one), once linked
	if(getenv("COOP_REPORTBUG") && coopState == COOP_LINKED && frames == EnvFrame("COOP_REPORTBUG")){
		const char *note = getenv("COOP_REPORTBUGNOTE");
		BugReportTestNote(note ? note : "TEST REPORT");
	}
	return false;
}

bool
Hook_COOP_REPORTBUGWIN(void)
{
	// test only: the menu's REPORT BUG (its window), then COOP_REPORTBUGPRESS=send|dont pressed in it 2 s later, the note typed first
	static uint32 openedAt;
	static bool pressed;
	if(!getenv("COOP_REPORTBUGWIN")) return false;
	if(!openedAt && coopState == COOP_LINKED && frames == EnvFrame("COOP_REPORTBUGWIN")){
		CCoop::ReportBug(true);
		openedAt = NowMs();
	}
	const char *press = getenv("COOP_REPORTBUGPRESS");
	if(openedAt && press && !pressed && NowMs() - openedAt > 2000){
		const char *note = getenv("COOP_REPORTBUGNOTE");
		if(CoopBugReportTestPress(!strcmp(press, "send"), note ? note : "TEST REPORT")){
			pressed = true;
			printf("[COOP] test: report window: %s pressed\n", press);
		}
	}
	return false;
}

bool
Hook_COOP_PAUSEMENU(void)
{
	// test only: open the pause menu (for a frame grab)
	if(getenv("COOP_PAUSEMENU") && frames == EnvFrame("COOP_PAUSEMENU")) FrontEndMenuManager.RequestFrontEndStartUp();
	return false;
}

bool
Hook_COOP_PAUSEMENU_OPEN(void)
{
	// ... and while it is open: does the world go on (game time, the other player's avatar)?
	if(getenv("COOP_PAUSEMENU") && FrontEndMenuManager.m_bMenuActive && frames % 30 == 0)
		printf("[COOP] test: menu open, game time %u, avatar at %.1f %.1f\n",
			CTimer::GetTimeInMilliseconds(), proxy ? proxy->GetPosition().x : 0.0f, proxy ? proxy->GetPosition().y : 0.0f);
	return false;
}

bool
Hook_COOP_LOADSLOT(void)
{
	// test only: COOP_LOADSLOT=slot@when loads that save slot (1-based) through the pause menu's own load page, then says what was loaded
	{
		static bool loadAsked;
		static int loadSlot;	// set while the menu is being opened for the load
		static uint32 loadAt;
		const char *ls = getenv("COOP_LOADSLOT");
		char when[16] = "";
		int slot = 0;
		if(ls && !loadAsked && sscanf(ls, "%d@%15s", &slot, when) == 2 && frames == TestFrame("COOP_LOADSLOT", when)){
			loadAsked = true;
			bool valid = CheckSlotDataValid(slot - 1);
			printf("[COOP] test: loading save slot %d (valid %d)\n", slot, (int)valid);
			if(valid){
				loadSlot = slot;
				FrontEndMenuManager.RequestFrontEndStartUp();
			}
		}
		// a linked guest's load is refused (GuestMenuGuard): the confirm page, as a player reaches it
		if(loadSlot && FrontEndMenuManager.m_bMenuActive && !TestHost() && CCoop::IsLinked()){
			FrontEndMenuManager.m_nCurrSaveSlot = loadSlot - 1;
			FrontEndMenuManager.m_nCurrScreen = MENUPAGE_LOAD_SLOT_CONFIRM;
			printf("[COOP] test: the guest opens the load confirm page\n");
			loadSlot = 0;
		}
		// the menu's Process later this frame runs the load page: flags set here were cleared by it, and no restart came
		if(loadSlot && FrontEndMenuManager.m_bMenuActive){
			FrontEndMenuManager.m_nCurrSaveSlot = loadSlot - 1;
			FrontEndMenuManager.m_nCurrScreen = MENUPAGE_LOADING_IN_PROGRESS;
			loadSlot = 0;
			loadAt = NowMs();
		}
		if(loadAt && (int32)(NowMs() - loadAt) > 8000 && FindPlayerPed()){
			loadAt = 0;
			printf("[COOP] test: loaded game: last mission %.8s, %d missions passed, player at %.1f %.1f %.1f\n",
				CStats::LastMissionPassedName, CStats::MissionsPassed, FindPlayerCoors().x, FindPlayerCoors().y, FindPlayerCoors().z);
		}
	}
	return false;
}

bool
Hook_COOP_PRESAVE(void)
// test only: COOP_PRESAVE=slot (either side): its own solo game is saved in that slot (1-based) once its world settled, before the guest
// enters the host's: a save of its own for COOP_LOADSLOT to load while linked
{
	static bool done;
	if(done || !localSettled || (TestHost() ? CCoop::IsLinked() : guest.guestActive) || !FindPlayerPed() || CCutsceneMgr::IsRunning())
		return false;
	done = true;
	int slot = atoi(getenv("COOP_PRESAVE"));
	if(slot < 1 || slot > SLOT_COUNT) return false;
	// saved like a player saves, off a mission: a save keeps the running scripts' positions but not the mission's code, and the settled
	// test world is still in the first mission (the prologue): its script, saved at a mission-space position, ran garbage once the save
	// was loaded (guest_pause_loadgame on the Mac: Script.cpp GetPointerToScriptVariable assert, then a crash in ProcessCommands0To99)
	int inMission = 0;
	for(CRunningScript *s = CTheScripts::pActiveScripts; s; s = s->GetNext()) if(s->m_nIp >= SIZE_MAIN_SCRIPT) inMission++;
	if(inMission || (CTheScripts::OnAMissionFlag && *(int32*)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag])){
		printf("[COOP] test: COOP_PRESAVE: %d script(s) in mission space, the mission dropped before saving\n", inMission);
		LaunchMissionScript(-1);
	}
	inMission = 0;
	for(CRunningScript *s = CTheScripts::pActiveScripts; s; s = s->GetNext()) if(s->m_nIp >= SIZE_MAIN_SCRIPT) inMission++;
	CPlayerPed *me = FindPlayerPed();
	// on foot, as at a safehouse: a save keeps no seated player (CPools::SavePedPool), and the loaded game had none
	if(me->bInVehicle && me->m_pMyVehicle){
		// (Vice City's test world starts in the intro's Admiral: IS_PLAYER_IN_SHORTCUT_TAXI read a nil player, on the original exe too)
		CVehicle *v = me->m_pMyVehicle;
		printf("[COOP] test: COOP_PRESAVE: out of the %s first\n", CModelInfo::GetModelInfo(v->GetModelIndex())->GetModelName());
		SeatRemove(v, me);
		me->bUsesCollision = true;
		me->SetPedState(COOP_PED_IDLE);
		me->SetMoveSpeed(0.0f, 0.0f, 0.0f);
		me->RemoveInCarAnims();
		if(me->m_pVehicleAnim) me->m_pVehicleAnim->blendDelta = -1000.0f;
		me->m_pVehicleAnim = nil;
		CAnimManager::BlendAnimation(me->GetClump(), me->m_animGroup, COOP_ANIM_IDLE, 100.0f);
		me->SetPosition(v->GetPosition() + v->GetRight() * -2.5f);
	}
	CFileMgr::SetDir("");
	bool ok = GameSaveSlot(slot - 1);
	PcSaveHelper.PopulateSlotInfo();
	printf("[COOP] test: own game saved in slot %d before %s: %d, player at %.0f %.0f %.0f, scripts in mission space %d, on a mission %d\n",
		slot, TestHost() ? "hosting" : "joining", (int)ok, FindPlayerCoors().x, FindPlayerCoors().y, FindPlayerCoors().z, inMission,
		CTheScripts::OnAMissionFlag ? *(int32*)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] : 0);
	return false;
}

// ---- live state for a person or a tool: F8 writes a snapshot to the log; COOP_DEBUGPORT=<port> answers text queries on 127.0.0.1
// (UDP, one datagram each way: tools/coop-mcp.py). Commands: help, players, near [m], mirrors, snap [m] (players + near).
static char dbgOut[60000];
static int dbgLen;
static void
DbgPut(const char *fmt, ...)
{
	if(dbgLen >= (int)sizeof(dbgOut) - 1) return;
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(dbgOut + dbgLen, sizeof(dbgOut) - dbgLen, fmt, ap);
	va_end(ap);
	if(n > 0) dbgLen = Min(dbgLen + n, (int)sizeof(dbgOut) - 1);
}
static int
DbgMirrorId(CVehicle *v)	// the host's id of a mirrored car on the guest, -1 else
{
	if(!CCoop::IsGuest()) return -1;
	for(int i = 0; i < COOP_MIRROR_VEHS; i++) if(guest.mirrorVehs[i].veh == v) return guest.mirrorVehs[i].id;
	return -1;
}
static int
DbgAlpha(CEntity *e) {
	return e->m_rwObject && RwObjectGetType(e->m_rwObject) == rpCLUMP ? CVisibilityPlugins::GetClumpAlpha((RpClump*)e->m_rwObject) : -1;
}
static void
DbgPed(const char *who, CPed *p)
{
	if(!p){
		DbgPut("%s: none\n", who);
		return;
	}
	CVector c = p->GetPosition();
	CVehicle *v = p->bInVehicle ? p->m_pMyVehicle : nil;
	DbgPut("%s: %p model %d (%s) at %.1f %.1f %.1f, state %d, health %.0f, alpha %d, visible %d, collision %d",
		who, p, p->GetModelIndex(), CModelInfo::GetModelInfo(p->GetModelIndex())->GetModelName(), c.x, c.y, c.z, (int)p->m_nPedState,
		p->m_fHealth, DbgAlpha(p), (int)p->bIsVisible, (int)p->bUsesCollision);
	DbgPut(", area %d, made by %d", (int)CoopPedArea(p), (int)p->CharCreatedBy);
	if(v)
		DbgPut(", in %p (%s, mirror %d) as %s",
			v, CModelInfo::GetModelInfo(v->GetModelIndex())->GetModelName(), DbgMirrorId(v), v->pDriver == p ? "driver" : "passenger");
	DbgPut("\n");
}
static void
DbgVeh(CVehicle *v, float d)
{
	CVector c = v->GetPosition();
	DbgPut("car %p %s (model %d) %.0f m at %.1f %.1f %.1f: mirror %d, status %d, health %.0f, alpha %d, visible %d, rw %d, fadeout %d, collision %d, speed %.1f, driver %s, passengers %d%s\n",
		v, CModelInfo::GetModelInfo(v->GetModelIndex())->GetModelName(), v->GetModelIndex(), d, c.x, c.y, c.z, DbgMirrorId(v),
		v->GetStatus(), v->m_fHealth, DbgAlpha(v), (int)v->bIsVisible, v->m_rwObject != nil, (int)v->bFadeOut, (int)v->bUsesCollision,
		v->GetMoveSpeed().Magnitude() * 50.0f,
		!v->pDriver ? "-" : v->pDriver == FindPlayerPed() ? "me" : v->pDriver == proxy ? "avatar"
			: CModelInfo::GetModelInfo(v->pDriver->GetModelIndex())->GetModelName(),
		v->m_nNumPassengers, v == FindPlayerVehicle() ? ", mine" : "");
	// where its body is drawn: the clump's frame (lights and shadows go by the matrix)
	if(v->m_rwObject && RwObjectGetType(v->m_rwObject) == rpCLUMP){
		RwV3d f = RwFrameGetMatrix(RpClumpGetFrame((RpClump*)v->m_rwObject))->pos;
		float off = (CVector(f.x, f.y, f.z) - c).Magnitude();
		if(off > 0.5f) DbgPut("  its frame is %.1f m off, at %.1f %.1f %.1f\n", off, f.x, f.y, f.z);
	}
}
static void
DbgNear(float r)
{
	CVector me = FindPlayerCoors();
	CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
	int n = 0;
	for(int i = 0; i < vp->GetSize(); i++){
		CVehicle *v = vp->GetSlot(i);
		if(!v) continue;
		float d = (v->GetPosition() - me).Magnitude();
		if(d <= r){
			DbgVeh(v, d);
			n++;
		}
	}
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	for(int i = 0; i < pp->GetSize(); i++){
		CPed *p = pp->GetSlot(i);
		if(!p || p == FindPlayerPed() || p == proxy) continue;
		float d = (p->GetPosition() - me).Magnitude();
		if(d > r) continue;
		char who[48];
		snprintf(who, sizeof(who), "ped %.0f m", d);
		DbgPed(who, p);
		n++;
	}
	DbgPut("%d within %.0f m\n", n, r);
}
static void
DbgPlayers(void)
{
	DbgPut("%s, link state %d, frame %u, wall %u, clock %02d:%02d\n",
		CCoop::IsGuest() ? "guest" : TestHost() ? "host" : "alone", (int)coopState, CTimer::GetFrameCounter(), NowMs(), CClock::GetHours(),
		CClock::GetMinutes());
	DbgPed("me", FindPlayerPed());
	DbgPed("avatar", proxy);
}
static void
DbgMirrors(void)
{
	if(!CCoop::IsGuest()){
		DbgPut("mirrors: only the guest has them\n");
		return;
	}
	CVector me = FindPlayerCoors();
	int n = 0;
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		if(!m->veh) continue;
		DbgPut("[%d] id %d listed %d ms ago, ", i, m->id, m->seen ? (int32)(NowMs() - m->seen) : -1);
		DbgVeh(m->veh, (m->veh->GetPosition() - me).Magnitude());
		n++;
	}
	DbgPut("%d mirror cars\n", n);
}
static void
DbgBlips(void)	// every radar blip in use here (on the guest: the ones rebuilt from the host's list are guestBlips)
{
	int n = 0;
	for(int i = 0; i < NUMRADARBLIPS; i++){
		sRadarTrace &b = CRadar::ms_RadarTrace[i];
		if(!b.m_bInUse) continue;
		int32 h = (b.m_BlipIndex << 16) | i;
		bool fromHost = GuestBlipFromHost(h);
		DbgPut("blip %d: type %d, entity %d, at %.0f %.0f %.0f, display %d, sprite %d%s\n",
			h, (int)b.m_eBlipType, b.m_nEntityHandle, b.m_vecPos.x, b.m_vecPos.y, b.m_vecPos.z, (int)b.m_eBlipDisplay,
			(int)b.m_eRadarSprite, CCoop::IsGuest() ? (fromHost ? ", from the host" : ", NOT the host's") : "");
		n++;
	}
	DbgPut("%d blips\n", n);
}
static const char *
DbgRun(const char *cmd)	// a query's whole answer
{
	dbgLen = 0;
	dbgOut[0] = 0;
	char verb[16] = "";
	float r = 60.0f;
	sscanf(cmd, "%15s %f", verb, &r);
	if(!FindPlayerPed()){
		DbgPut("no player yet\n");
		return dbgOut;
	}
	if(!strcmp(verb, "players")) DbgPlayers();
	else if(!strcmp(verb, "near")) DbgNear(r);
	else if(!strcmp(verb, "mirrors")) DbgMirrors();
	else if(!strcmp(verb, "blips")) DbgBlips();
	else if(!strcmp(verb, "snap")){
		DbgPlayers();
		DbgNear(r);
		DbgBlips();
	}
	else DbgPut("commands: players, near [m], mirrors, blips, snap [m]\n");
	return dbgOut;
}
void
DebugFrame(void)
{
	if(FindPlayerPed() && CPad::GetPad(0)->GetFJustDown(7)){	// F8
		printf("[COOP] snapshot (F8) at wall %u:\n", NowMs());
		const char *t = DbgRun("snap 60");
		for(const char *l = t; *l; ){
			const char *e = strchr(l, '\n');
			int n = e ? (int)(e - l) : (int)strlen(l);
			printf("[COOP] snap: %.*s\n", n, l);
			l += n + (e ? 1 : 0);
		}
	}
	static int sock = -1;
	static bool tried;
	if(!tried){
		tried = true;
		const char *e = TestEnv("COOP_DEBUGPORT");
		if(!e) return;
		CoopNetInit();
		sock = (int)socket(AF_INET, SOCK_DGRAM, 0);
		sockaddr_in a = {};
		a.sin_family = AF_INET;
		a.sin_port = htons((uint16)atoi(e));
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if(sock < 0 || bind(sock, (sockaddr*)&a, sizeof(a)) != 0){
			printf("[COOP] debug port %s: could not bind\n", e);
			if(sock >= 0) CoopCloseSock(sock);
			sock = -1;
			return;
		}
		CoopNonBlock(sock);
		printf("[COOP] debug port %s: answering queries on 127.0.0.1\n", e);
	}
	if(sock < 0) return;
	for(int k = 0; k < 4; k++){
		char q[256];
		sockaddr_in from;
		socklen_t fl = sizeof(from);
		int n = (int)recvfrom(sock, q, sizeof(q) - 1, 0, (sockaddr*)&from, &fl);
		if(n <= 0) break;
		q[n] = 0;
		const char *t = DbgRun(q);
		sendto(sock, t, (int)strlen(t), 0, (sockaddr*)&from, fl);
	}
}

bool
Hook_COOP_CHEATSWITCHES(void)
// test only: COOP_CHEATSWITCHES=bits: this game's on/off cheats so from its first frame, before any link (GameCheatSwitches: III 1 fast
// time, 2 wheels only, 4 flying cars, 8 grip, 16 nasty limbs)
{
	static bool done;
	if(done || !getenv("COOP_CHEATSWITCHES")) return false;
	done = true;
	GameSetCheatSwitches((uint32)atoi(getenv("COOP_CHEATSWITCHES")));
	printf("[COOP] test: cheat switches set to %x before the link\n", GameCheatSwitches());
	return false;
}

bool
Hook_COOP_DISCONNECT(void)
{	// test only: COOP_DISCONNECT=+ms (either side): the pause menu's CO-OP > DISCONNECT, as the player picks it
	static bool done;
	if(done || frames != EnvFrame("COOP_DISCONNECT")) return false;
	done = true;
	printf("[COOP] test: disconnect picked\n");
	CCoop::Disconnect();
	return false;
}
bool
Hook_COOP_PAUSENEWGAME(void)
// test only: COOP_PAUSENEWGAME=+ms (either side): the pause menu opens and its New Game is chosen, as a player does it while linked (the
// restart path: CCoop::Init carries the link on)
{
	static bool asked, done;
	if(done || !getenv("COOP_PAUSENEWGAME")) return false;
	if(!asked && frames == EnvFrame("COOP_PAUSENEWGAME")){
		asked = true;
		printf("[COOP] test: pause menu opened for a new game\n");
		FrontEndMenuManager.RequestFrontEndStartUp();
		return false;
	}
	// the menu is up (it runs on behind while linked): its New Game, Yes -- chosen in PostWorld below, after this
	if(asked && FrontEndMenuManager.m_bMenuActive){
		// frame's CMenuManager::Process, which clears m_bWantToRestart each frame (the menu's own choice sets it inside Process, after that
		// clear)
		done = true;
		// refused while linked (GuestMenuGuard)
		if(!TestHost()){
			FrontEndMenuManager.m_nCurrScreen = MENUPAGE_NEW_GAME_RELOAD;
			printf("[COOP] test: the guest opens the new game page\n");
			return false;
		}
		pauseNewGameDue = true;
	}
	return false;
}

bool
Hook_COOP_TESTRESTART(void)
{
	// test only: what a load does to the link
	if(getenv("COOP_TESTRESTART") && isHost && frames == EnvFrame("COOP_TESTRESTART")){
		printf("[COOP] test: game restart (CCoop::Init)\n");
		CCoop::Init();
	}
	return false;
}

bool
Hook_COOP_WORLDOFF(void)
{
	// test only: "+ms,dur": the script's SWITCH_WORLD_PROCESSING 0 for dur ms (cutscenes: only cutscene objects are processed)
	if(getenv("COOP_WORLDOFF") && isHost){
		static int state;
		int at = EnvFrame("COOP_WORLDOFF");
		const char *c = strchr(getenv("COOP_WORLDOFF"), ',');
		int dur = c ? atoi(c + 1) : 5000;
		if(state == 0 && frames >= at){
			state = 1;
			CWorld::bProcessCutsceneOnly = true;
			printf("[COOP] test: world processing off\n");
		}
		if(state == 1 && frames >= at + dur*30/1000){
			state = 2;
			CWorld::bProcessCutsceneOnly = false;
			printf("[COOP] test: world processing on\n");
		}
	}
	return false;
}

bool
Hook_COOP_LATTEST(void)
{
	// test: wall time from the first throttle (COOP_DRIVE) to the guest's car visibly moving
	if(getenv("COOP_LATTEST") && guest.guestActive && FindPlayerVehicle()){
		static uint32 pressAt, moveAt;
		static CVector startPos;
		int from = getenv("COOP_DRIVEFROM") ? EnvFrame("COOP_DRIVEFROM") : 0;
		if(frames == from){
			pressAt = NowMs();
			startPos = FindPlayerVehicle()->GetPosition();
		}
		if(pressAt && !moveAt && (FindPlayerVehicle()->GetPosition() - startPos).Magnitude() > 0.05f){
			moveAt = NowMs();
			printf("[COOP] input to motion: %u ms\n", moveAt - pressAt);
		}
	}
	return false;
}

bool
Hook_COOP_TESTSAVE(void)
{
	// test only: what a save at a safehouse tells the guest (the host's own game is not written)
	if(getenv("COOP_TESTSAVE") && isHost && frames == EnvFrame("COOP_TESTSAVE"))
		CCoop::OnGameSaved();
	return false;
}

// COOP_WIREPROTO=<d>[,<dmin>]: this side advertises protocol COOP_PROTOCOL+d, speaking from COOP_PROTOCOL+dmin (default d): "-1" an
// older build the other side no longer speaks, "1,0" a newer one that still speaks this protocol; COOP_WIREFEATURES=<mask>: only these of
// its feature bits (0: a build without any optional data). Two "different" builds from one plugin (scenarios wire_*)
static const char *const wireProto = TestEnv("COOP_WIREPROTO");
static const char *const wireFeatures = TestEnv("COOP_WIREFEATURES");

void
Advertise(uint16 &protocol, uint16 &protocolMin, uint32 &features)
{
	if(wireProto){
		int d = atoi(wireProto);
		const char *comma = strchr(wireProto, ',');
		int dMin = comma ? atoi(comma + 1) : d;
		protocol = (uint16)(COOP_PROTOCOL + d);
		protocolMin = (uint16)(COOP_PROTOCOL + dMin);
	}
	if(wireFeatures) features &= (uint32)strtoul(wireFeatures, nil, 0);
}

}	// namespace CoopTest
