// The COOP_STEPS verbs (one function each, rows in stepTable) and the steps' autoplay: the scripted moves of a test player.
// A test build only (coop_test.h).
#include "coop_internal.h"
#include "coop_test_access.h"
#include "cooptest_internal.h"

namespace CoopTest {

// road:x,y,z: the nearest road node to there, facing along it (a car set down beside a pillar or across a kerb flips)
void
Step_tp(CPed *me, const char *verb, char *args)
{
	float x, y, z, h;
	char carAt[64];
	// tp:mcar[:d=<m>] (host): its car d m (8) short of the nearest script-made car, facing it (a fire job's burning car), as
	// tpguest:mcar does for the guest's
	if(!strncmp(args, "mcar", 4)){
		const char *dm = strstr(args, "d=");
		float dist = dm ? (float)atof(dm + 2) : 8.0f;
		CVehicle *best = nil;
		float bd = 1000.0f*1000.0f;
		CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
		for(int i = 0; i < vp->GetSize(); i++){
			CVehicle *v = vp->GetSlot(i);
			if(!v || v == FindPlayerVehicle() || v->VehicleCreatedBy != MISSION_VEHICLE
				|| (isHost && host.guestCurVeh >= 0 && v == CPools::GetVehicle(host.guestCurVeh)))
				continue;
			float d = (v->GetPosition() - me->GetPosition()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				best = v;
			}
		}
		if(!best){
			printf("[COOP] test: step tp: no script car near\n");
			return;
		}
		CVector dir = best->GetPosition() - me->GetPosition();
		dir.z = 0.0f;
		dir.Normalise();
		CVector at = best->GetPosition() - dir*dist;
		snprintf(carAt, sizeof(carAt), "%.2f,%.2f,%.2f,%.1f", at.x, at.y, best->GetPosition().z, RADTODEG(Atan2(-dir.x, dir.y)));
		printf("[COOP] test: step tp: script car %d (model %d) at %.1f %.1f %.1f, %.0f m short of it\n",
			vp->GetIndex(best), best->GetModelIndex(), best->GetPosition().x, best->GetPosition().y, best->GetPosition().z, dist);
		args = carAt;
	}
	int n = sscanf(args, "%f,%f,%f,%f", &x, &y, &z, &h);
	if(n < 3) return;
	CVector to(x, y, z);
	CStreaming::LoadScene(to);
	// no hint: the top-most surface (under the El track or a roof, give the street's z instead)
	if(z <= -99.0f) to.z = CWorld::FindGroundZForCoord(x, y) + 1.0f;
	if(verb[0] == 'r'){
		int node = ThePaths.FindNodeClosestToCoors(to, 0, 999999.9f, true, true);
		CVector np = ThePaths.m_pathNodes[node].GetPosition();
		// the node's own height: the hint's dropped the player 18 m onto a node below it (a heal would fire on its landing)
		to.x = np.x;
		to.y = np.y;
		to.z = np.z + 1.0f;
		h = ThePaths.FindNodeOrientationForCarPlacement(node);
		n = 4;
		printf("[COOP] test: step road: node at %.1f %.1f %.1f heading %.0f, %.1f m from the spot\n",
			np.x, np.y, np.z, h, (np - CVector(x, y, np.z)).Magnitude2D());
	}
	// a far warp: the camera cuts there, it does not glide over the map (its source went out of the world)
	if((CVector2D(me->GetPosition()) - CVector2D(to)).MagnitudeSqr() > SQR(100.0f)) TheCamera.RestoreWithJumpCut();
	settleTo = to;
	settleHeading = n == 4 ? DEGTORAD(h) : FindPlayerVehicle() ? Atan2(-FindPlayerVehicle()->GetForward().x,
		FindPlayerVehicle()->GetForward().y) : -99.0f;
	settleUntil = NowMs() + 3000;
	SettleTp(true);
	printf("[COOP] test: step tp %.1f %.1f %.1f%s\n", to.x, to.y, to.z, FindPlayerVehicle() ? " with the car" : "");
}

// toother[:dx,dy]: tp to the other player's last sent position plus dx,dy (3,0): the guest after a host that went to a moving target
// (toped)
void
Step_toother(CPed *me, const char *verb, char *args)
{
	// what the chain did by falling into tp: the verb and the arguments it was given are replaced
	char otherAt[64];
	float dx = 3.0f, dy = 0.0f;
	sscanf(args, "%f,%f", &dx, &dy);
	snprintf(otherAt, sizeof(otherAt), "%.2f,%.2f,%.2f", remote.x + dx, remote.y + dy, remote.z);
	Step_tp(me, "tp", otherAt);
}

void
Step_enter(CPed *me, const char *verb, char *args)
{
	int seat = atoi(args);
	if(isHost){
		CVehicle *best = nil;
		float bd = strstr(args, "far") ? 1e12f : 400.0f;	// enter[:seat][:far]: far = the nearest anywhere
		CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
		for(int i = 0; i < vp->GetSize(); i++){
			CVehicle *v = vp->GetSlot(i);
			// not one the guest is getting into (both in at once would DESYNC); boats and bikes too
			if(!v || !(v->IsCar() || v->IsBike() || v->IsBoat() || (v->IsHeli() && GameFlyableHeli(v->GetModelIndex())))
				|| (CoopHeliModel(v->GetModelIndex()) && !GameFlyableHeli(v->GetModelIndex()))	// the police's own: no seat for a player
				|| CCoop::IsGuestCar(v) || (otherClaim >= 0 && otherClaim == HandleOfVehicle(v)))
				continue;
			// that model only: with traffic on, a passing car was nearer than the test's taxi
			int want;
			if(getenv("COOP_ENTERMODEL") && CModelInfo::GetModelInfo(getenv("COOP_ENTERMODEL"), &want) && v->GetModelIndex() != want)
				continue;
			float d = (v->GetPosition() - me->GetPosition()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				best = v;
			}
		}
		if(!best){
			if(!stepRetrying) printf("[COOP] test: step enter: no car within 20 m\n");
			stepRetry = strstr(args, "wait") != nil;
			return;
		}
		WarpSeat(me, best, seat);
		printf("[COOP] test: step enter: vehicle %d model %d seat %d\n", vp->GetIndex(best), best->GetModelIndex(), seat);
	}else{
		MirrorVeh *best = nil;
		float bd = strstr(args, "far") ? 1e12f : 400.0f;
		for(int i = 0; i < COOP_MIRROR_VEHS; i++){
			MirrorVeh *m = &guest.mirrorVehs[i];
			if(!m->veh || !(m->veh->IsCar() || m->veh->IsBike() || m->veh->IsBoat() || (m->veh->IsHeli() && GameFlyableHeli(m->model)))
				|| (CoopHeliModel(m->model) && !GameFlyableHeli(m->model)))
				continue;
			// that model only, as on the host
			{
				int want;
				if(getenv("COOP_ENTERMODEL") && CModelInfo::GetModelInfo(getenv("COOP_ENTERMODEL"), &want) && m->model != want)
					continue;
			}
			float d = (m->veh->GetPosition() - me->GetPosition()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				best = m;
			}
		}
		if(!best){
			if(!stepRetrying) printf("[COOP] test: step enter: no mirror car within 20 m\n");
			stepRetry = strstr(args, "wait") != nil;
			return;
		}
		if(seat == 0 && best->occ[0]){
			SeatRemove(best->veh, best->occ[0]);
			best->occ[0] = nil;
		}
		WarpSeat(me, best->veh, seat);
		best->veh->SetStatus(STATUS_ABANDONED);
		printf("[COOP] test: step enter: mirror vehicle %d model %d seat %d\n", best->id, best->model, seat);
	}
}

void
Step_exit(CPed *me, const char *verb, char *args)
{
	if(FindPlayerVehicle()) me->SetObjective(OBJECTIVE_LEAVE_CAR, FindPlayerVehicle());
}

// spawn[:model[:x,y[,heading]]]
void
Step_spawn(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	int model = COOP_MODEL_STALLION;
	char name[32] = "";
	float x, y, h = 0.0f, zh = 0.0f;
	// spawn:model:x,y,heading,z: z when the floor is an object the ground search does not see (a garage interior)
	int n = sscanf(args, "%31[^:]:%f,%f,%f,%f", name, &x, &y, &h, &zh);
	if(name[0]){
		int id;
		if(CModelInfo::GetModelInfo(name, &id)) model = id;
	}
	CStreaming::RequestModel(model, 0);
	CStreaming::LoadAllRequestedModels(false);
	// spawn:model:x,y:street: a street car, not a script's (a garage stores it, the population may take it)
	uint8 madeBy = strstr(args, ":street") ? RANDOM_VEHICLE : MISSION_VEHICLE;
	// a boat: give its water as x,y,heading,z (a CAutomobile of a boat model crashed)
	CVehicle *car = CModelInfo::IsBoatModel(model) ? (CVehicle*)new CBoat(model, madeBy) : GameNewVehicle(model, madeBy);
	CVector pos = n >= 3 ? CVector(x, y, 0.0f) : me->GetPosition() + me->GetForward()*5.0f;
	CStreaming::LoadScene(pos);
	// in front of the player, on the ground at its height (the top-most surface put the car on Kenji's casino roof); a wall there:
	// behind it, then beside it
	if(n < 3){
		CVector tries[4] = { me->GetForward()*5.0f, me->GetForward()*-5.0f, me->GetRight()*5.0f, me->GetRight()*-5.0f };
		for(int t = 0; t < 4; t++){
			bool found = false;
			CVector at = me->GetPosition() + tries[t];
			float gz = CWorld::FindGroundZFor3DCoord(at.x, at.y, me->GetPosition().z + 2.0f, &found);
			if(found && Abs(gz - me->GetPosition().z) < 3.0f){
				pos = CVector(at.x, at.y, gz);
				break;
			}
			pos = me->GetPosition() + tries[0];
			pos.z = me->GetPosition().z - 1.0f;
		}
	}
	pos.z = (n >= 5 ? zh : n >= 3 ? CWorld::FindGroundZForCoord(pos.x,
		pos.y) : pos.z) + car->GetDistanceFromCentreOfMassToBaseOfModel();
	car->SetHeading(n >= 3 ? DEGTORAD(h) : me->m_fRotationCur);
	car->SetPosition(pos);
	car->SetStatus(STATUS_ABANDONED);
	car->m_nDoorLock = CARLOCK_UNLOCKED;
	CWorld::Add(car);
	printf("[COOP] test: step spawn: model %d at %.1f %.1f %.1f\n", model, pos.x, pos.y, pos.z);
}

// spawnped:model[:n[:x,y]][:random] (host): n (1) standing mission peds of that model (name or id) in a ring of 6 m round the player,
// or round x,y (a kill count for the script); random: street peds instead (an ice cream customer)
void
Step_spawnped(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	char name[32] = "";
	int cnt = 1;
	float cx, cy;
	int an = sscanf(args, "%31[^:]:%d:%f,%f", name, &cnt, &cx, &cy);
	int model = -1;
	if(!CModelInfo::GetModelInfo(name, &model)) model = atoi(name);
	CBaseModelInfo *mi = model >= 0 ? CModelInfo::GetModelInfo(model) : nil;
	if(!mi || mi->GetModelType() != MITYPE_PED){
		printf("[COOP] test: step spawnped: no ped model %s\n", name);
		return;
	}
	CPedModelInfo *pmi = (CPedModelInfo*)mi;
	uint32 miOrCopType = model;
	// AddPed takes a cop's type, not its model (CCopPed picks the model): fbi, model 3, went in as COP_ARMY and an unloaded army model
	// crashed the host
	if(pmi->m_pedType == PEDTYPE_COP){
		if(model == COOP_MODEL_COP) miOrCopType = COP_STREET;
		else if(model == COOP_MODEL_FBI) miOrCopType = COP_FBI;
		else if(model == COOP_MODEL_SWAT) miOrCopType = COP_SWAT;
		else if(model == COOP_MODEL_ARMY) miOrCopType = COP_ARMY;
		else{
			printf("[COOP] test: step spawnped: no cop type for model %d\n", model);
			return;
		}
	}
	CVector c = an >= 4 ? CVector(cx, cy, 0.0f) : me->GetPosition();
	CStreaming::LoadScene(c);
	CStreaming::RequestModel(model, 0);
	CStreaming::LoadAllRequestedModels(false);
	for(int k = 0; k < cnt; k++){
		float a = k*TWOPI/cnt;
		CVector at(c.x + Cos(a)*6.0f, c.y + Sin(a)*6.0f, 0.0f);
		at.z = CWorld::FindGroundZForCoord(at.x, at.y) + 1.0f;
		CPed *np = CPopulation::AddPed(pmi->m_pedType, miOrCopType, at);
		if(np && !strstr(args, ":random")){
			np->CharCreatedBy = MISSION_CHAR;
			np->SetObjective(OBJECTIVE_WAIT_ON_FOOT);
		}
		printf("[COOP] test: step spawnped: model %d %s at %.1f %.1f %.1f\n", model, np ? "spawned" : "NOT spawned", at.x, at.y, at.z);
	}
}

// tpcrew:x,y,z[,heading]: tp, and the mission peds within 8 m of this player (up to 6, on a boat's deck) are set down at the same
// offsets
void
Step_tpcrew(CPed *me, const char *verb, char *args)
{
	CVector from = FindPlayerVehicle() ? FindPlayerVehicle()->GetPosition() : me->GetPosition();
	crewN = 0;
	CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
	for(int i = 0; i < pp->GetSize() && crewN < 6; i++){
		CPed *p = pp->GetSlot(i);
		if(!p || p->IsPlayer() || p == proxy || p->CharCreatedBy != MISSION_CHAR || p->DyingOrDead()
			|| (p->GetPosition() - from).Magnitude() > 8.0f)
			continue;
		crewHandle[crewN] = pp->GetIndex(p);
		crewOff[crewN++] = p->GetPosition() - from;
	}
	printf("[COOP] test: step tpcrew: %d mission peds go along\n", crewN);
	RunStep("tp", args);
}

// follow:m=model[:dx,dy] (host): the host (and the car it sits in) is set down on the road node nearest to the living script-made ped
// of that model, wherever it is: a chase to be kept within a script's distance
void
Step_follow(CPed *me, const char *verb, char *args)
{
	const char *pm = strstr(args, "m=");
	int want = pm ? atoi(pm + 2) : -1;
	CPed *pp = nil;
	if(isHost){
		CPool<CPed,CPlayerPed> *pool = CPools::GetPedPool();
		for(int i = 0; i < pool->GetSize(); i++){
			CPed *p = pool->GetSlot(i);
			if(p && !p->IsPlayer() && p != proxy && p->CharCreatedBy == MISSION_CHAR && p->m_fHealth > 0.0f
				&& (want < 0 || p->GetModelIndex() == want)){
				pp = p;
				break;
			}
		}
	}else for(int k = 0; k < COOP_MIRROR_PEDS; k++){	// the guest: the host's ped as its mirror shows it
		CPed *p = guest.mirrorPeds[k].ped;
		if(p && p != proxy && p->m_fHealth > 0.0f && (want < 0 || p->GetModelIndex() == want)){
			pp = p;
			break;
		}
	}
	CVehicle *pv = nil;
	const char *vm = strstr(args, "v=");	// v=model: follow the car of that model instead (a ped riding on its side is no free ped)
	if(vm){
		int vwant = atoi(vm + 2);
		if(isHost){
			CPool<CVehicle,CAutomobile> *vpool = CPools::GetVehiclePool();
			// a script-made car: a passing street car of the model was picked first (PORN_3 with a guest)
			for(int i = 0; i < vpool->GetSize() && !pv; i++){
				CVehicle *v = vpool->GetSlot(i);
				if(v && v->GetModelIndex() == vwant && v != me->m_pMyVehicle && v->VehicleCreatedBy == MISSION_VEHICLE) pv = v;
			}
		}else for(int k = 0; k < COOP_MIRROR_VEHS && !pv; k++){
			MirrorVeh *mv = &guest.mirrorVehs[k];
			if(mv->veh && mv->veh->GetModelIndex() == vwant && mv->veh != me->m_pMyVehicle) pv = mv->veh;
		}
	}
	if(!pp && !pv){
		printf("[COOP] test: step follow: no script ped or car\n");
		return;
	}
	CVector at = pv ? pv->GetPosition() : pp->GetPosition();
	int nd = ThePaths.FindNodeClosestToCoors(at, me->bInVehicle ? PATH_CAR : PATH_PED, 60.0f);
	CVector to = nd >= 0 ? ThePaths.m_pathNodes[nd].GetPosition() : at;
	char buf[96];
	snprintf(buf, sizeof(buf), "%.1f,%.1f,%.1f,0", to.x, to.y, to.z + 1.0f);
	printf("[COOP] test: step follow: %s at %.1f %.1f %.1f, set down at %.1f %.1f %.1f\n",
		pv ? "car" : "ped", at.x, at.y, at.z, to.x, to.y, to.z + 1.0f);
	RunStep("tp", buf);
}

// leader[:m=model] (host): the nearest living script-made ped of that model joins the host's group (SET_PLAYER_AS_LEADER with the host,
// as Mercedes in The Party)
void
Step_leader(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	const char *pm = strstr(args, "m=");
	CPed *pp = NearestMissionPedTo(me->GetPosition(), pm ? atoi(pm + 2) : -1);
	if(!pp){
		printf("[COOP] test: step leader: no script ped\n");
		return;
	}
	pp->SetObjective(OBJECTIVE_SET_LEADER, CCoop::RealHostPed());
	printf("[COOP] test: step leader: ped %d follows the host\n", CPools::GetPedPool()->GetIndex(pp));
}

// cheat:WORD (either side): the word is typed letter by letter, as on the keyboard (VC: THUGSTOOLS, ASPIRINE, PANZER; III:
// GUNSGUNSGUNS, GESUNDHEIT, GIVEUSATANK)
void
Step_cheat(CPed *me, const char *verb, char *args)
{
	int wantedWas = FindPlayerPed()->m_pWanted->GetWantedLevel();
	// cheat:pad=4413LDRULDRU: a controller's presses (1-4 the shoulder buttons, U D L R, T C X S)
	if(!strncmp(args, "pad=", 4)) for(const char *q = args + 4; *q; q++) CPad::GetPad(0)->AddToCheatString(*q);
	else
	for(const char *q = args; *q; q++) CPad::GetPad(0)->AddToPCCheatString(*q);
	printf("[COOP] test: step cheat: %s typed, health %.0f, wanted %d -> %d\n",
		args, FindPlayerPed()->m_fHealth, wantedWas, FindPlayerPed()->m_pWanted->GetWantedLevel());
}

// startscript:ip (host): a main-space thread starts at ip as START_NEW_SCRIPT starts one (a contact's trigger thread the test world's
// story has not started yet)
void
Step_startscript(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	CRunningScript *ns = CTheScripts::StartNewScript(atoi(args));
	printf("[COOP] test: step startscript: thread at %d started (%s)\n", atoi(args), ns ? "ok" : "no free script");
}

// storecar[:nosave] (host): STORE_CAR_PLAYER_IS_IN(_NO_SAVE) run by a script thread of its own, written into the mission space (no mission
// may be on); the last script global takes the car and gets its value back
void
Step_storecar(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	static int32 was;
	static uint32 startedAt;
	int32 off = CTheScripts::GetSizeOfVariableSpace() - 4, *var = (int32 *)CTheScripts::GetPointerToScriptVariable(off);
	if(!startedAt){
		was = *var;
		*var = -2;
		startedAt = NowMs();
		int op = strstr(args, "nosave") ? COMMAND_STORE_CAR_PLAYER_IS_IN_NO_SAVE : COMMAND_STORE_CAR_PLAYER_IS_IN;
		const uint8 code[] = { (uint8)op, (uint8)(op >> 8), 4, 0, 2, (uint8)off, (uint8)(off >> 8), 0x4E, 0 };	// (car: 4E ends the thread)
		memcpy((uint8 *)&CTheScripts::ScriptSpace[SIZE_MAIN_SCRIPT], code, sizeof(code));
		CTheScripts::StartNewScript(SIZE_MAIN_SCRIPT);
		stepRetry = true;
		return;
	}
	if(*var == -2 && CoopWithin(NowMs(), startedAt, 3000)){
		stepRetry = true;
		return;
	}
	CVehicle *v = *var >= 0 ? CPools::GetVehicle(*var) : nil;
	printf("[COOP] test: step storecar: the player %s, the script got %d (%s)\n", me->bInVehicle ? "in a car" : "on foot", *var,
		v ? "a car" : *var == -2 ? "NOTHING STORED" : "no car");
	*var = was;
	startedAt = 0;
}

// policeignore (host): SET_POLICE_IGNORE_PLAYER 0 1 as a mission sets it (the stand-in gets it too)
void
Step_policeignore(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	CWorld::Players[0].m_pPed->m_pWanted->m_bIgnoredByCops = true;
	CCoop::SensorWanted(SENSOR_IGNORED_BY_COPS, 1);
	printf("[COOP] test: step policeignore: stand-in ignored by cops %d\n",
		host.sensor && host.sensor->m_pWanted ? (int)host.sensor->m_pWanted->m_bIgnoredByCops : -1);
}

// followme (host): the nearest mission ped is told SET_PLAYER_AS_LEADER as a script does (the nearer player leads: CCoop::GroupLeader)
void
Step_followme(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	CPed *best = nil;
	float bd = 30.0f*30.0f;
	CPedPool *pool = CPools::GetPedPool();
	for(int i = 0; i < pool->GetSize(); i++){
		CPed *p = pool->GetSlot(i);
		if(!p || p->IsPlayer() || p == proxy || p == host.sensor || p->CharCreatedBy != MISSION_CHAR) continue;
		float d = (p->GetPosition() - me->GetPosition()).MagnitudeSqr();
		if(d < bd){
			bd = d;
			best = p;
		}
	}
	if(!best){
		printf("[COOP] test: step followme: no mission ped\n");
		return;
	}
	CPed *ld = CCoop::GroupLeader(best, me);
	best->SetObjective(OBJECTIVE_SET_LEADER, ld);
	printf("[COOP] test: step followme: ped %d follows the %s\n",
		pool->GetIndex(best), ld == host.sensor ? "guest's stand-in" : "host");
}

// safeforcut[:off] (host): MAKE_PLAYER_SAFE_FOR_CUTSCENE as a mission start runs it (the guest replays it: event 9); off: what the
// cutscene's clear undoes
void
Step_safeforcut(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	bool off = !strcmp(args, "off");
	if(off){
		CPad::GetPad(0)->SetEnablePlayerControls(PLAYERCONTROL_CUTSCENE);
		CWorld::Players[0].MakePlayerSafe(false);
		CCoop::CutEvent(CUT_CLEAR_CUTSCENE);
	}
	else{
		CPad::GetPad(0)->SetDisablePlayerControls(PLAYERCONTROL_CUTSCENE);
		CWorld::Players[0].MakePlayerSafe(true);
		CCoop::CutEvent(CUT_SAFE_FOR_CUTSCENE);
	}
	printf("[COOP] test: step safeforcut%s\n", off ? " off" : "");
}

// lastpassed (host): the story has a passed mission on record, as any real game past its first has (the engine's mission retry state
// engages only then)
void
Step_lastpassed(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	strcpy(CStats::LastMissionPassedName, "LM1");
	printf("[COOP] test: step lastpassed\n");
}

// diehost (host): the host's player is shot dead now (COOP_KILLHOST does it once, at a set frame)
void
Step_diehost(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	me->InflictDamage(nil, COOP_WEAPON_COLT45, 1000.0f, PEDPIECE_TORSO, 0);
	printf("[COOP] test: step diehost: health %.0f state %d\n", me->m_fHealth, me->m_nPedState);
}

// scriptfire (either side): a lasting fire effect 3 m ahead of this player, as a script's ADD_PARTICLE_EFFECT leaves one (the intro's
// burning wreck)
void
Step_scriptfire(CPed *me, const char *verb, char *args)
{
	CVector at = me->GetPosition() + me->GetForward()*3.0f;
	CParticleObject::AddObject(POBJECT_SMALL_FIRE, at, false);
	printf("[COOP] test: step scriptfire: at %.0f %.0f %.0f\n", at.x, at.y, at.z);
}

// fixedgun (guest, driving): one round of its vehicle's fixed guns, as CVehicle::DoFixedMachineGuns fires it (the Predator's guns),
// straight down into the host vehicle it drives: the nearest thing a round is sure to hit
void
Step_fixedgun(CPed *me, const char *verb, char *args)
{
	CVehicle *mine = !isHost ? FindPlayerVehicle() : nil;
	if(mine){
		CVector src = mine->GetPosition() + CVector(0.0f, 0.0f, 3.0f), tgt = mine->GetPosition() - CVector(0.0f, 0.0f, 2.0f);
		CCoop::FixedGunBegin(mine);
		FireOneInstantHitRound(&src, &tgt, 15);
		CCoop::FixedGunEnd();
	}
	printf("[COOP] test: step fixedgun: %s\n", mine ? "one round into the vehicle" : "no vehicle to fire from");
}

// crashnow[:abort|overflow|caught] (either side): this game dies on purpose: a write through nil, abort(), or a stack overflow (the crash
// watch's report is what the test reads); caught: a fault a system library raises and catches itself, which is no crash
void
Step_crashnow(CPed *me, const char *verb, char *args)
{
	printf("[COOP] test: step crashnow: %s\n", args[0] ? args : "nil write");
	if(!strcmp(args, "abort")) abort();
#ifdef _WIN32
	if(!strcmp(args, "caught")){
		printf("[COOP] test: a fault the library caught itself: read %s\n", IsBadReadPtr(nil, 4) ? "refused" : "passed");
		return;
	}
#endif
	if(!strcmp(args, "overflow")){
		struct R {
			static int f(volatile int n) { volatile char pad[4096]; pad[0] = (char)n; return f(n + 1) + pad[0]; }
		};
		R::f(0);
	}
	*(volatile int*)nil = 1;
}

// hangnow:seconds (either side): the main thread stands still that long, as a frozen game does (the hang watch's lines)
void
Step_hangnow(CPed *me, const char *verb, char *args)
{
	printf("[COOP] test: step hangnow: %d s\n", atoi(args));
	uint32 until = NowMs() + atoi(args)*1000;
#ifdef _WIN32
	while((int32)(NowMs() - until) < 0) Sleep(50);
#else
	while((int32)(NowMs() - until) < 0) usleep(50000);
#endif
	printf("[COOP] test: step hangnow: over\n");
}

// godped:m=model[,model...] (host): every living script-made ped of those models is proof against everything (a mission's allies whose
// random gunfight would fail the run: BANK_4's crew); the players' own is COOP_GOD
void
Step_godped(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	const char *pm = strstr(args, "m=");
	int n = 0;
	CPedPool *gpool = CPools::GetPedPool();
	for(int k = 0; pm && k < gpool->GetSize(); k++){
		CPed *gp = gpool->GetSlot(k);
		if(!gp || gp->IsPlayer() || gp->CharCreatedBy != MISSION_CHAR || gp->m_fHealth <= 0.0f) continue;
		bool match = false;
		for(const char *q = pm + 2; *q; ){
			if(atoi(q) == gp->GetModelIndex()) match = true;
			while(*q && *q != ',') q++;
			if(*q == ',') q++;
		}
		if(!match) continue;
		gp->bBulletProof = gp->bFireProof = gp->bExplosionProof = gp->bCollisionProof = gp->bMeleeProof = true;
		n++;
	}
	printf("[COOP] test: step godped: %d script peds made proof\n", n);
}

// tpped:x,y,z[:m=model][:g=global] (host): the nearest living script-made ped of that model (to the host), or the one whose handle is
// in $global (a pizza customer), is set down there; a follower whose leader walked far away on foot does not run after it
void
Step_tpped(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	float x, y, z;
	const char *pm = strstr(args, "m=");
	const char *pg = strstr(args, "g=");
	CPed *pp = pg ? CPools::GetPed(*CTheScripts::GetPointerToScriptVariable(atoi(pg + 2)*4)) : NearestMissionPedTo(me->GetPosition(),
		pm ? atoi(pm + 2) : -1);
	if(!pp || sscanf(args, "%f,%f,%f", &x, &y, &z) != 3){
		printf("[COOP] test: step tpped: no script ped%s\n", pp ? " (bad args)" : "");
		return;
	}
	CVector to(x, y, z);
	CStreaming::LoadScene(to);
	pp->Teleport(to);
	pp->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
	printf("[COOP] test: step tpped: ped %d set down at %.1f %.1f %.1f\n", CPools::GetPedPool()->GetIndex(pp), x, y, z);
}

// pedtocar:m=pedmodel:v=carmodel[:seat] (host): the nearest living script-made ped of that model is warped into the free seat (1 =
// front passenger) of the nearest car of that model, for a script ped that stands at a car it cannot reach to enter
void
Step_pedtocar(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	const char *pm = strstr(args, "m="), *vm = strstr(args, "v=");
	int seat = 1;
	if(const char *sp = strstr(args, "seat=")) seat = atoi(sp + 5);
	CPed *pp = pm ? NearestMissionPedTo(me->GetPosition(), atoi(pm + 2)) : nil;
	CVehicle *pv = nil;
	float bd = 1e12f;
	CPool<CVehicle,CAutomobile> *vpool = CPools::GetVehiclePool();
	for(int i = 0; i < vpool->GetSize(); i++){
		CVehicle *v = vpool->GetSlot(i);
		if(v && vm && v->GetModelIndex() == atoi(vm + 2) && v != me->m_pMyVehicle){
			float d = (v->GetPosition() - me->GetPosition()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				pv = v;
			}
		}
	}
	if(!pp || !pv){
		printf("[COOP] test: step pedtocar: no ped or no car\n");
		return;
	}
	WarpSeat(pp, pv, seat);
	printf("[COOP] test: step pedtocar: ped %d warped into car %d seat %d\n",
		CPools::GetPedPool()->GetIndex(pp), CPools::GetVehiclePool()->GetIndex(pv), seat);
}

// (host) the nearest car (v=model: of that model): fillcar:m=pedmodel[:n=k] seats k (every free passenger seat) new script peds of that
// model in its passenger seats from the first (a coach's back row); seatsay: every ped seated in it queues a pain line; lawcar: it is a
// police car (bIsLawEnforcer, as the traffic's own)
void
Step_fillcar(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	const char *vm = strstr(args, "v=");
	int vmodel = -1;
	if(vm){
		char nm[32];
		if(sscanf(vm + 2, "%31[^:]", nm) == 1 && !CModelInfo::GetModelInfo(nm, &vmodel)) vmodel = atoi(nm);
	}
	CVehicle *pv = nil;
	float bd = 1e12f;
	CPool<CVehicle,CAutomobile> *vpool = CPools::GetVehiclePool();
	for(int i = 0; i < vpool->GetSize(); i++){
		CVehicle *v = vpool->GetSlot(i);
		if(v && (vmodel < 0 || v->GetModelIndex() == vmodel) && v != me->m_pMyVehicle && !IsProxyEntity(v)){
			float d = (v->GetPosition() - me->GetPosition()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				pv = v;
			}
		}
	}
	if(!pv){
		printf("[COOP] test: step %s: no car\n", verb);
		return;
	}
	if(!strcmp(verb, "lawcar")){
		pv->ChangeLawEnforcerState(1);
		printf("[COOP] test: step lawcar: car %d is a police car\n", CPools::GetVehicleRef(pv));
		return;
	}
	if(!strcmp(verb, "seatsay")){
		int n = 0;
		for(int k = 0; k <= pv->m_nNumMaxPassengers && k < 9; k++){
			CPed *o = k == 0 ? pv->pDriver : pv->pPassengers[k - 1];
			if(o && !o->IsPlayer() && !IsProxyEntity(o)){
				o->Say(SOUND_PED_DAMAGE);
				n++;
			}
		}
		printf("[COOP] test: step seatsay: %d seated ped(s) of car %d say a line\n", n, CPools::GetVehicleRef(pv));
		return;
	}
	const char *pm = strstr(args, "m=");
	char pn[32] = "";
	int pmodel = -1;
	if(pm && sscanf(pm + 2, "%31[^:]", pn) == 1 && !CModelInfo::GetModelInfo(pn, &pmodel)) pmodel = atoi(pn);
	CBaseModelInfo *mi = pmodel >= 0 ? CModelInfo::GetModelInfo(pmodel) : nil;
	if(!mi || mi->GetModelType() != MITYPE_PED){
		printf("[COOP] test: step fillcar: no ped model\n");
		return;
	}
	CStreaming::RequestModel(pmodel, 0);
	CStreaming::LoadAllRequestedModels(false);
	int want = pv->m_nNumMaxPassengers;
	if(const char *nn = strstr(args, "n=")) want = Min(atoi(nn + 2), (int)pv->m_nNumMaxPassengers);
	int n = 0;
	for(int s = 1; s <= pv->m_nNumMaxPassengers && n < want; s++){
		if(pv->pPassengers[s - 1]) continue;
		CPed *np = CPopulation::AddPed(((CPedModelInfo*)mi)->m_pedType, pmodel, pv->GetPosition() + CVector(0.0f, 0.0f, 3.0f));
		if(!np) break;
		np->CharCreatedBy = MISSION_CHAR;
		WarpSeat(np, pv, s);
		// counted only when it really sits there (WarpPedIntoCar once seated nobody past the fourth slot, and this said 8)
		if(pv->pPassengers[s - 1] == np) n++;
		else printf("[COOP] test: step fillcar: ped not seated in passenger seat %d\n", s);
	}
	printf("[COOP] test: step fillcar: %d ped(s) seated in car %d (model %d, %d passenger seats)\n",
		n, CPools::GetVehicleRef(pv), pv->GetModelIndex(), pv->m_nNumMaxPassengers);
}

// (guest) ownsay: every ped this guest owns queues a pain line; owndent: every car it owns gets its front lights broken, its bonnet
// panel and front bumper damaged and its headlights on (what a crash on the guest's screen does)
void
Step_ownsay(CPed *me, const char *verb, char *args)
{
	if(isHost) return;
	int n = 0;
	if(!strcmp(verb, "ownsay")){
		for(int i = 0; i < COOP_MIRROR_PEDS; i++){
			MirrorPed *m = &guest.mirrorPeds[i];
			if(m->ped && m->owned && !m->ped->DyingOrDead()){
				m->ped->Say(SOUND_PED_DAMAGE);
				n++;
			}
		}
		printf("[COOP] test: step ownsay: %d owned ped(s) say a line\n", n);
		return;
	}
	for(int i = 0; i < COOP_MIRROR_VEHS; i++){
		MirrorVeh *m = &guest.mirrorVehs[i];
		if(!m->veh || !m->owned || m->veh->m_vehType != VEHICLE_TYPE_CAR) continue;
		CDamageManager &dm = ((CAutomobile*)m->veh)->Damage;
		uint8 wheels[4], doors[6];
		memcpy(wheels, dm.m_wheelStatus, 4);
		memcpy(doors, dm.m_doorStatus, 6);
		// lights 0 and 1 broken (2 bits each); the front panels and the front bumper (5) smashed (4 bits each)
		ApplyDamageRecord((CAutomobile*)m->veh, dm.m_engineStatus, wheels, doors, dm.m_lightStatus | 0x05,
			dm.m_panelStatus | 0x00100011);
		m->veh->bLightsOn = true;
		printf("[COOP] test: step owndent: owned car %d dented, lights %08x panels %08x\n", m->id, dm.m_lightStatus, dm.m_panelStatus);
		n++;
	}
	if(!n) printf("[COOP] test: step owndent: no owned car\n");
}

// glass[:r]: every unbroken window within r m (default 30) breaks as a car hit would (HAS_GLASS_BEEN_SHATTERED_NEARBY; the guest's
// breaks reach the host as breakables)
void
Step_glass(CPed *me, const char *verb, char *args)
{
	float r = *args ? (float)atof(args) : 30.0f;
	int n = 0;
	CObjectPool *op = CPools::GetObjectPool();
	for(int i = 0; i < op->GetSize(); i++){
		CObject *o = op->GetSlot(i);
		if(!o || !IsGlass(o->GetModelIndex()) || o->bGlassBroken || (o->GetPosition() - me->GetPosition()).Magnitude() > r) continue;
		CGlass::WindowRespondsToCollision(o, 1000.0f, CVector(0.0f, 0.0f, 0.0f), o->GetPosition(), false);
		n++;
	}
	// what the script's check would find instead: windows still dummies (never broken: HasGlassBeenShatteredAtCoors says no) or glass
	// objects farther out
	int nd = 0, no = 0;
	for(int i = 0; i < CPools::GetDummyPool()->GetSize(); i++){
		CDummy *d = CPools::GetDummyPool()->GetSlot(i);
		if(d && IsGlass(d->GetModelIndex()) && (d->GetPosition() - me->GetPosition()).Magnitude() <= r) nd++;
	}
	for(int i = 0; i < op->GetSize(); i++){
		CObject *o = op->GetSlot(i);
		if(o && IsGlass(o->GetModelIndex())) no++;
	}
	printf("[COOP] test: step glass: %d windows broken within %.0f m (%d glass dummies within it, %d glass objects anywhere)\n",
		n, r, nd, no);
}

// hitobj[:far] (host): the nearest script-made object not smashed yet (80 m, any with far) takes a blow that wrecks it (a camera or a
// crate the script waits to see damaged: HAS_OBJECT_BEEN_DAMAGED)
void
Step_hitobj(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	bool far = strstr(args, "far") != nil;
	const char *mm = strstr(args, "m=");
	int om = mm ? atoi(mm + 2) : -1;	// m=<model id>: only objects of that model
	float bd = far ? 1e12f : 6400.0f;
	CObject *best = nil;
	CObjectPool *op = CPools::GetObjectPool();
	for(int i = 0; i < op->GetSize(); i++){
		CObject *o = op->GetSlot(i);
		if(!o || o->ObjectCreatedBy != MISSION_OBJECT || o->bRenderDamaged || !o->bIsVisible || (om >= 0 && o->GetModelIndex() != om))
			continue;
		float d = (o->GetPosition() - me->GetPosition()).MagnitudeSqr();
		if(d < 6400.0f)
			printf("[COOP] test: step hitobj: candidate model %d at %.1f %.1f %.1f\n",
				o->GetModelIndex(), o->GetPosition().x, o->GetPosition().y, o->GetPosition().z);
		if(d < bd){
			bd = d;
			best = o;
		}
	}
	if(!best){
		printf("[COOP] test: step hitobj: no script object%s\n", far ? "" : " within 80 m");
		return;
	}
	printf("[COOP] test: step hitobj: object model %d, collision %d effect %d body-cast health %d\n",
		best->GetModelIndex(), (int)best->bUsesCollision, (int)best->m_nCollisionDamageEffect, COOP_BODYCAST(best));
	// a body cast keeps its health in an int16 and takes half the blow off it: 2000 empties it, 100000 wraps it positive again
	best->ObjectDamage(2000.0f);
	// an object with a small damage multiplier needs more
	if(!best->bRenderDamaged && best->bIsVisible) best->ObjectDamage(100000.0f);
	printf("[COOP] test: step hitobj: object model %d at %.1f m, damaged %d visible %d\n",
		best->GetModelIndex(), Sqrt(bd), (int)best->bRenderDamaged, (int)best->bIsVisible);
}

// boom[:far][:m=model id] (either side): a grenade-type explosion with this player as culprit on the nearest script-made object not
// smashed yet (80 m, any with far), as this player's grenade would
void
Step_boom(CPed *me, const char *verb, char *args)
{
	bool far = strstr(args, "far") != nil;
	const char *mm = strstr(args, "m=");
	int om = mm ? atoi(mm + 2) : -1;	// m=<model id>: only objects of that model
	float bd = far ? 1e12f : 6400.0f;
	CObject *best = nil;
	CObjectPool *op = CPools::GetObjectPool();
	for(int i = 0; i < op->GetSize(); i++){
		CObject *o = op->GetSlot(i);
		if(!o || o->ObjectCreatedBy != MISSION_OBJECT || o->bRenderDamaged || !o->bIsVisible || (om >= 0 && o->GetModelIndex() != om))
			continue;
		float d = (o->GetPosition() - me->GetPosition()).MagnitudeSqr();
		if(d < bd){
			bd = d;
			best = o;
		}
	}
	if(!best){
		printf("[COOP] test: step boom: no script object%s\n", far ? "" : " within 80 m");
		return;
	}
	CExplosion::AddExplosion(nil, me, COOP_EXPLOSION_GRENADE, best->GetPosition(), 0);
	printf("[COOP] test: step boom: %s explosion on object model %d at %.1f m\n",
		MyName(), best->GetModelIndex(), Sqrt(bd));
}

// toped[:m=model][:d=<m>] (host): this player (its car too) beside the nearest living script-made ped of that model, 1 m east of it: a
// pick-up locate of 3 m
void
Step_toped(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	const char *om = strstr(args, "m=");
	CPed *p = NearestMissionPedTo(me->GetPosition(), om ? atoi(om + 2) : -1);
	if(!p){
		printf("[COOP] test: step toped: no such script ped\n");
		return;
	}
	char at[64];
	const char *od = strstr(args, "d=");	// d=<m>: that far east instead (an ambulance beside its patient: 6)
	snprintf(at, sizeof(at), "%.2f,%.2f,%.2f", p->GetPosition().x + (od ? (float)atof(od + 2) : 1.0f), p->GetPosition().y,
		p->GetPosition().z);
	printf("[COOP] test: step toped: ped %d model %d at %.1f %.1f %.1f\n",
		CPools::GetPedPool()->GetIndex(p), p->GetModelIndex(), p->GetPosition().x, p->GetPosition().y, p->GetPosition().z);
	RunStep("tp", at);
}

// topick[:far][:noweapon] (either side: the guest's copies of the host's pickups too): this player (its boat too) on the nearest
// floating package pickup (the boat collects it by touching it within 2 m)
void
Step_topick(CPed *me, const char *verb, char *args)
{
	CVector at;
	// no package on the water: the nearest script-made pickup (a dead ped's drop, a mission item) within 60 m (far: 500 m; ROCK_1's
	// dealer dies on a fleeing bike)
	if(!NearestFloatingPackage(me->GetPosition(), &at)){
		float bd = strstr(args, "far") ? 250000.0f : 3600.0f;
		bool found = false, foundBlip = false;
		// m=<model id or name>: that pickup only (CNT_2's plates lay among the courier's guns and cash)
		int pm = ModelArg(strstr(args, "m=") ? strstr(args, "m=") + 2 : nil);
		for(int i = 0; i < NUMPICKUPS; i++){
			CPickup &k = CPickups::aPickUps[i];
			// a hidden package is never the target; a mission item far away has no object yet (JOB_4's rifle went to a package)
			if(k.m_bRemoved || k.m_eType == PICKUP_FLOATINGPACKAGE_FLOATING || k.m_eType == PICKUP_COLLECTABLE1) continue;
			if(!k.m_pObject && k.m_eType != PICKUP_ONCE && k.m_eType != PICKUP_ONCE_TIMEOUT) continue;
			// noweapon: a gun lying nearer is not the drop (COL_3's briefcase was 20 m past an ammo pickup)
			if(strstr(args, "noweapon")
				&& CPickups::WeaponForModel(k.m_pObject ? k.m_pObject->GetModelIndex() : k.m_eModelIndex) != COOP_WEAPON_UNARMED)
				continue;
			if(pm >= 0 && (k.m_pObject ? k.m_pObject->GetModelIndex() : k.m_eModelIndex) != pm) continue;
			CVector kp = k.m_pObject ? k.m_pObject->GetPosition() : k.m_vecPos;
			float d = (kp - me->GetPosition()).MagnitudeSqr();
			// a pickup the script blipped is the one it waits for: it wins over any nearer one (ROCK_1's case lay past a dead biker's cash and gun)
			bool blipped = false;
			if(k.m_pObject){
				int h = CPools::GetObjectPool()->GetIndex(k.m_pObject);
				for(int b = 0; b < NUMRADARBLIPS; b++){
					sRadarTrace &t = CRadar::ms_RadarTrace[b];
					if(t.m_bInUse && t.m_eBlipType == BLIP_OBJECT && t.m_nEntityHandle == h) blipped = true;
				}
			}
			if(blipped && !foundBlip){
				foundBlip = true;
				bd = d + 1.0f;
			}
			if(foundBlip && !blipped) continue;
			if(d < bd){
				bd = d;
				at = kp;
				found = true;
				printf("[COOP] test: step topick: pickup type %d model %d%s at %.1f %.1f %.1f\n",
					(int)k.m_eType, k.m_pObject ? k.m_pObject->GetModelIndex() : k.m_eModelIndex, blipped ? " (blipped)" : "", at.x,
					at.y, at.z);
			}
		}
		if(!found){
			RetryStep("topick", args);
			return;
		}
	}
	char tp[64];
	snprintf(tp, sizeof(tp), "%.2f,%.2f,%.2f", at.x, at.y, at.z);
	retryUntil = 0;
	printf("[COOP] test: step topick: package at %.1f %.1f %.1f\n", at.x, at.y, at.z);
	RunStep("tp", tp);
}

// togv:xvar,yvar (host): this player (its car too) on the top-most surface at the point whose x and y are the float script globals
// $xvar and $yvar (a race's checkpoint: a 2D locate of 6 m); togv:xvar,yvar,zvar: at the height of $zvar instead (a 3D locate whose
// checkpoint lies under a bridge or a roof: the top-most surface missed it)
void
Step_togv(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	int xv, yv, zv = 0;
	int space = CTheScripts::GetSizeOfVariableSpace();
	if(sscanf(args, "%d,%d,%d", &xv, &yv, &zv) < 2 || xv <= 0 || yv <= 0 || zv < 0 || xv*4 >= space || yv*4 >= space || zv*4 >= space)
		return;
	char rd[64];
	snprintf(rd, sizeof(rd), "%.2f,%.2f,%.2f", *(float*)CTheScripts::GetPointerToScriptVariable(xv*4),
		*(float*)CTheScripts::GetPointerToScriptVariable(yv*4), zv ? *(float*)CTheScripts::GetPointerToScriptVariable(zv*4) + 1.0f : -100.0f);
	RunStep("tp", rd);
}

// toblip[:wait][:z][:skip] (either side): this player (its car too) on the top-most surface at its own checkpoint blip
void
Step_toblip(CPed *me, const char *verb, char *args)
{
	char cp[64];
	float x, y;
	if(!CheckpointBlip(me->GetPosition(), cp, sizeof(cp), isHost ? 1 : 2, strstr(args, "skip") ? 4.0f : 0.0f)){
		stepRetry = strstr(args, "wait") != nil;
		if(!stepRetrying) printf("[COOP] test: step toblip: no checkpoint blip\n");
		return;
	}
	sscanf(cp, "%f,%f", &x, &y);
	// z: at the blip's own height (a helicopter's checkpoint in the air, one under a bridge)
	if(!strstr(args, ":z") && strncmp(args, "z", 1) != 0) snprintf(cp, sizeof(cp), "%.2f,%.2f,-100", x, y);
	RunStep("tp", cp);
}

// tocar[:model]: beside the nearest mission car (host) / mirror car (guest), of that model if given (host: a mission one first)
void
Step_tocar(CPed *me, const char *verb, char *args)
{
	int model = -1;
	if(args[0]){
		int id;
		if(CModelInfo::GetModelInfo(args, &id)) model = id;
	}
	CVehicle *v = nil;
	if(isHost){
		float bd = 1e12f;
		CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
		for(int i = 0; i < vp->GetSize(); i++){
			CVehicle *c = vp->GetSlot(i);
			if(!c || c == FindPlayerVehicle() || CCoop::IsGuestCar(c)
				|| (isHost && (c->GetStatus() == STATUS_WRECKED || c->m_fHealth <= 0.0f))
				|| (model >= 0 ? c->GetModelIndex() != model : c->VehicleCreatedBy != MISSION_VEHICLE))
				continue;
			// a mission car of the model before any traffic one
			float d = (c->GetPosition() - me->GetPosition()).MagnitudeSqr() + (c->VehicleCreatedBy == MISSION_VEHICLE ? 0.0f : 1e11f);
			if(d < bd){
				bd = d;
				v = c;
			}
		}
	}else{
		float bd = 1e12f;
		for(int i = 0; i < COOP_MIRROR_VEHS; i++){
			MirrorVeh *m = &guest.mirrorVehs[i];
			if(!m->veh || m->veh == FindPlayerVehicle() || (model >= 0 && m->model != model)) continue;
			float d = (m->veh->GetPosition() - me->GetPosition()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				v = m->veh;
			}
		}
	}
	if(!v){
		printf("[COOP] test: step tocar: no such car\n");
		return;
	}
	CVector to = v->GetPosition() + v->GetRight()*2.5f;
	CStreaming::LoadScene(to);
	me->Teleport(to);
	printf("[COOP] test: step tocar: beside vehicle model %d at %.1f %.1f %.1f\n", v->GetModelIndex(), to.x, to.y, to.z);
}

void
Step_kill(CPed *me, const char *verb, char *args)
{
	// kill[:n][:far][:m=model,model][:w=weapon type] (weapon: 2 pistol, 1 bat, 19 uzi drive-by ...)
	int want = args[0] ? atoi(args) : 1;
	bool far = strstr(args, "far") != nil;
	int models[4], nm = 0;
	const char *mm = strstr(args, "m=");
	for(const char *q = mm ? mm + 2 : nil; q && nm < 4; q = strchr(q, ',') ? strchr(q, ',') + 1 : nil) models[nm++] = atoi(q);
	const char *ww = strstr(args, "w=");
	eWeaponType kw = ww ? (eWeaponType)atoi(ww + 2) : COOP_WEAPON_COLT45;
	int32 taken[24];
	int nt = 0;
	for(int k = 0; k < want && k < 24; k++){
		float bd = far ? 1e12f : 6400.0f;
		if(isHost){
			CPed *best = nil;
			CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
			for(int i = 0; i < pp->GetSize(); i++){
				CPed *p = pp->GetSlot(i);
				if(!p || p->IsPlayer() || p == proxy || p->CharCreatedBy != MISSION_CHAR || p->DyingOrDead()) continue;
				bool had = false;
				for(int t = 0; t < nt; t++) if(taken[t] == pp->GetIndex(p)) had = true;
				if(had) continue;
				bool ok = nm == 0;
				for(int t = 0; t < nm; t++) if(p->GetModelIndex() == models[t]) ok = true;
				if(!ok) continue;
				float d = (p->GetPosition() - me->GetPosition()).MagnitudeSqr();
				if(d < bd){
					bd = d;
					best = p;
				}
			}
			if(!best){
				if(!stepRetrying) printf("[COOP] test: step kill: no mission ped%s\n", far ? "" : " within 80 m");
				stepRetry = strstr(args, "wait") != nil;
				return;
			}
			printf("[COOP] test: step kill: ped %d model %d at %.1f m\n", pp->GetIndex(best), best->GetModelIndex(), Sqrt(bd));
			taken[nt++] = pp->GetIndex(best);
			// a shot driver of a stopped car gets out and dies; of a moving one it lingers at 1 health
			if(best->bInVehicle && best->m_pMyVehicle){
				best->m_pMyVehicle->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
				best->m_pMyVehicle->AutoPilot.m_nCruiseSpeed = 0;
			}
			bool coll = best->bUsesCollision;
			bool proof = best->bBulletProof;
			best->bUsesCollision = true;	// a seated ped has none and takes no damage then
			// a script's bullet-proof target (a randomized car can leave them on foot, where the
			// seat's kill below never comes)
			best->bBulletProof = false;
			for(int j = 0; j < 3 && !best->DyingOrDead(); j++) best->InflictDamage(me, kw, 1000.0f, PEDPIECE_HEAD, 0);
			best->bUsesCollision = coll;
			best->bBulletProof = proof;
			// told to get out and die: a driving car never stops for it; die in the seat, as the engine does when the car cannot be
			// left
			if(!best->DyingOrDead() && best->bInVehicle && best->m_pMyVehicle){
				CVehicle *v = best->m_pMyVehicle;
				v->AutoPilot.m_nCarMission = MISSION_NONE;
				if(v->pDriver == best) v->SetStatus(STATUS_ABANDONED);
				best->m_fHealth = 0.0f;
				best->SetDie(COOP_ANIM_KO_FRONT, 4.0f, 0.0f);
			}
			printf("[COOP] test: step kill: ped health now %.0f dead %d state %d inVeh %d\n",
				best->m_fHealth, (int)best->DyingOrDead(), best->m_nPedState, (int)best->bInVehicle);
			if(!best->DyingOrDead() && !stepRetrying)
				printf("[COOP] test: step kill: refused: type %d collision %d only by player %d bullet-proof %d, vehicle %p\n",
					best->m_nPedType, (int)best->bUsesCollision, (int)best->bOnlyDamagedByPlayer, (int)proof,
					(void *)best->m_pMyVehicle);
		}else{
			MirrorPed *best = nil;
			int seatedSkipped = 0;
			for(int i = 0; i < COOP_MIRROR_PEDS; i++){
				MirrorPed *m = &guest.mirrorPeds[i];
				if(!m->ped || m->ped->DyingOrDead()) continue;
				bool had = nm > 0;
				for(int t = 0; t < nm; t++) if(m->ped->GetModelIndex() == models[t]) had = false;
				for(int t = 0; t < nt; t++) if(taken[t] == m->id) had = true;
				if(had) continue;
				// a seated ped takes no bullet (no collision, vanilla): with :wait the step waits until it is out (AS1's cartel were
				// still in their car); :seated sends the hits anyway (JOB_3's targets drive)
				if(m->ped->bInVehicle && !strstr(args, "seated")){
					seatedSkipped++;
					continue;
				}
				float d = (m->ped->GetPosition() - me->GetPosition()).MagnitudeSqr();
				if(d < bd){
					bd = d;
					best = m;
				}
			}
			// (mission_diab2_guest waited on the ice cream van's seated driver for good: the host kills a driver)
			if(!best){
				if(!stepRetrying)
					printf("[COOP] test: step kill: no mirror ped%s (%d of the model seated, skipped: a seated ped takes no hit)\n",
						far ? "" : " within 80 m", seatedSkipped);
				stepRetry = strstr(args, "wait") != nil;
				return;
			}
			taken[nt++] = best->id;
			printf("[COOP] test: step kill: mirror ped %d at %.1f m (hit events to the host)\n", best->id, Sqrt(bd));
			QueueHit(best->id, false, kw, 1000.0f, PEDPIECE_HEAD);
			QueueHit(best->id, false, kw, 1000.0f, PEDPIECE_HEAD);
		}
	}
}

// carto:x,y,z[:m=modelname][:g=global] (host): the nearest mission car (of that model, any distance) is set down there with whoever
// sits in it (a getaway car the script drives across the map while the player is elsewhere)
void
Step_carto(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	float x, y, z;
	int hmodel = -1;
	if(const char *mn = strstr(args, "m=")){
		char nm[32];
		int id;
		if(sscanf(mn + 2, "%31[^:]", nm) == 1 && CModelInfo::GetModelInfo(nm, &id)) hmodel = id;
	}
	CVehicle *v = nil;
	// g=global: the car whose handle is in $global (one of a convoy of the same model)
	if(const char *pg = strstr(args, "g=")){
		int g = atoi(pg + 2);
		if(g > 0 && g*4 < CTheScripts::GetSizeOfVariableSpace()) v = CPools::GetVehicle(*CTheScripts::GetPointerToScriptVariable(g*4));
		if(!v || v->GetStatus() == STATUS_WRECKED){
			printf("[COOP] test: step carto: no car in $%d\n", g);
			return;
		}
	}
	else {	// a car with a driver first (the script's mover), else the nearest of that model
		CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
		for(int i = 0; i < vp->GetSize() && !v; i++){
			CVehicle *c = vp->GetSlot(i);
			if(c && c->VehicleCreatedBy == MISSION_VEHICLE && c->pDriver && !c->pDriver->IsPlayer() && c != FindPlayerVehicle()
				&& !CCoop::IsGuestCar(c) && (hmodel < 0 || c->GetModelIndex() == hmodel) && c->GetStatus() != STATUS_WRECKED)
				v = c;
		}
		if(!v) v = NearestMissionCar(0.0f, true, hmodel);
	}
	if(!v || sscanf(args, "%f,%f,%f", &x, &y, &z) != 3){
		printf("[COOP] test: step carto: no mission car\n");
		return;
	}
	CVector to(x, y, z);
	CStreaming::LoadScene(to);
	bool found = false;
	float gz = z <= -99.0f ? CWorld::FindGroundZForCoord(x, y) : CWorld::FindGroundZFor3DCoord(x, y, z + 2.0f, &found);
	if(z <= -99.0f || (found && Abs(gz - z) < 4.0f)) to.z = gz;
	to.z += v->GetDistanceFromCentreOfMassToBaseOfModel();
	v->Teleport(to);
	v->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
	printf("[COOP] test: step carto: vehicle %d model %d set down at %.1f %.1f %.1f\n",
		CPools::GetVehiclePool()->GetIndex(v), v->GetModelIndex(), to.x, to.y, to.z);
}

// rcto:x,y,z: this player's own RC toy is set down there (the guest's RC through a job's checkpoints)
void
Step_rcto(CPed *me, const char *verb, char *args)
{
	CVehicle *v = CWorld::Players[0].m_pRemoteVehicle;
	float x, y, z;
	char cp[64];
	// rcto:blip[:wait]: onto the job's current checkpoint (CheckpointBlip); wait = try again each frame until one shows (a race's
	// countdown)
	if(v && !strncmp(args, "blip", 4)){
		if(!CheckpointBlip(v->GetPosition(), cp, sizeof(cp), isHost ? 1 : 2)){
			if(strstr(args, "wait")){
				stepRetry = true;
				if(!stepRetrying) printf("[COOP] test: step rcto: no checkpoint blip yet, waiting\n");
				return;
			}
			printf("[COOP] test: step rcto: no checkpoint blip\n");
			return;
		}
		args = cp;
	}
	if(!v || sscanf(args, "%f,%f,%f", &x, &y, &z) != 3){
		printf("[COOP] test: step rcto: no RC car\n");
		return;
	}
	v->Teleport(CVector(x, y, z + v->GetDistanceFromCentreOfMassToBaseOfModel()));
	v->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
	// rcto:x,y,z:hold=ms: kept there that long (an RC plane hovering over its target instead of dropping into the water)
	const char *hold = strstr(args, "hold=");
	if(hold){
		rcHoldAt = v->GetPosition();
		rcHoldUntil = NowMs() + atoi(hold + 5);
	}
	printf("[COOP] test: step rcto: RC car set down at %.1f %.1f %.1f%s (health %.0f)\n", x, y, z, hold ? ", held" : "", v->m_fHealth);
}

// siren: this player's car's siren (an ice cream van's jingle) on, or off again
void
Step_siren(CPed *me, const char *verb, char *args)
{
	CVehicle *v = FindPlayerVehicle();
	if(!v){
		printf("[COOP] test: step siren: not in a car\n");
		return;
	}
	v->m_bSirenOrAlarm = !v->m_bSirenOrAlarm;
	printf("[COOP] test: step siren: %s\n", v->m_bSirenOrAlarm ? "on" : "off");
}

// fling:x,y,z:vx,vy,vz (either side): this player's car set there in the air, facing along and moving at that speed (m/s): a stunt jump
// made
void
Step_fling(CPed *me, const char *verb, char *args)
{
	float x, y, z, vx, vy, vz;
	CVehicle *v = FindPlayerVehicle();
	if(!v || sscanf(args, "%f,%f,%f:%f,%f,%f", &x, &y, &z, &vx, &vy, &vz) != 6){
		printf("[COOP] test: step fling: not in a car, or bad args\n");
		return;
	}
	CStreaming::LoadScene(CVector(x, y, z));
	v->Teleport(CVector(x, y, z));
	v->SetHeading(Atan2(-vx, vy));
	v->SetMoveSpeed(vx/50.0f, vy/50.0f, vz/50.0f);
	v->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	printf("[COOP] test: step fling: car at %.1f %.1f %.1f, speed %.1f %.1f %.1f m/s\n", x, y, z, vx, vy, vz);
}

// specialchar:slot:name (host): that special-character slot (1-21) loads that model with no cutscene event, as a late joiner would find
// it: only the NPC list's slot table tells the guest
void
Step_specialchar(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	int slot = atoi(args);
	const char *nm = strchr(args, ':');
	if(slot < 1 || slot > COOP_SPECIAL_SLOTS || !nm){
		printf("[COOP] test: step specialchar: bad args\n");
		return;
	}
	CStreaming::RequestSpecialChar(slot - 1, nm + 1, STREAMFLAGS_DEPENDENCY | STREAMFLAGS_SCRIPTOWNED);
	CStreaming::LoadAllRequestedModels(false);
	printf("[COOP] test: step specialchar: slot %d holds %s\n",
		slot, CModelInfo::GetModelInfo(COOP_MODEL_SPECIAL01 + slot - 1)->GetModelName());
}

// hurtped:dmg[:m=model] (host): the nearest living script-made ped of that model takes a pistol hit of dmg (a witness who must be hurt,
// not killed)
void
Step_hurtped(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	const char *pm = strstr(args, "m=");
	CPed *pp = NearestMissionPedTo(me->GetPosition(), pm ? atoi(pm + 2) : -1);
	if(strstr(args, ":street")){	// hurtped:dmg:street: the nearest living street ped instead (one the guest may take over)
		pp = nil;
		float bd = 900.0f;
		for(int i = 0; i < CPools::GetPedPool()->GetSize(); i++){
			CPed *q = CPools::GetPedPool()->GetSlot(i);
			if(q && !q->IsPlayer() && !IsProxyEntity(q) && !q->bInVehicle && !q->DyingOrDead() && q->CharCreatedBy == RANDOM_CHAR){
				float d = (q->GetPosition() - me->GetPosition()).MagnitudeSqr();
				if(d < bd){
					bd = d;
					pp = q;
				}
			}
		}
	}
	float dmg = atof(args);
	if(!pp){
		printf("[COOP] test: step hurtped: no script ped\n");
		return;
	}
	pp->InflictDamage(me, COOP_WEAPON_COLT45, dmg > 0.0f ? dmg : 20.0f, PEDPIECE_TORSO, 0);
	printf("[COOP] test: step hurtped: ped %d model %d health now %.0f\n",
		CPools::GetPedPool()->GetIndex(pp), pp->GetModelIndex(), pp->m_fHealth);
}

// guesthit[:dmg] (host): the entity of the nearest char or car blip takes a hit from the guest, through the guest's hit path
// (ApplyHit); a seated ped's car is hit instead
void
Step_guesthit(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	float dmg = args[0] ? atof(args) : 2000.0f, bd = 1e12f;
	CEntity *best = nil;
	// guesthit:dmg:near: the street ped of the avatar's type nearest the guest (its friends' cars avenge it)
	if(strstr(args, "near") && proxy){
		for(int i = CPools::GetPedPool()->GetSize() - 1; i >= 0; i--){
			CPed *p = CPools::GetPedPool()->GetSlot(i);
			if(!p || p == proxy || p == host.sensor || p->IsPlayer() || p->bInVehicle || p->DyingOrDead()
				|| p->m_nPedType != proxy->m_nPedType || p->CharCreatedBy != RANDOM_CHAR)
				continue;
			float d = (p->GetPosition() - proxy->GetPosition()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				best = p;
			}
		}
	}else
	for(int i = 0; i < NUMRADARBLIPS; i++){
		sRadarTrace &t = CRadar::ms_RadarTrace[i];
		if(!t.m_bInUse || (t.m_eBlipType != BLIP_CHAR && t.m_eBlipType != BLIP_CAR)) continue;
		CEntity *e = t.m_eBlipType == BLIP_CHAR ? (CEntity*)CPools::GetPedPool()->GetAt(t.m_nEntityHandle)
			: (CEntity*)CPools::GetVehiclePool()->GetAt(t.m_nEntityHandle);
		// not the guest's own car (the other player's blip)
		if(!e || e == proxy || e == FindPlayerPed() || (e->IsVehicle() && CCoop::IsGuestCar((CVehicle*)e))) continue;
		float d = (e->GetPosition() - me->GetPosition()).MagnitudeSqr();
		if(d < bd){
			bd = d;
			best = e;
		}
	}
	if(!best){
		stepRetry = strstr(args, "wait") != nil;
		if(!stepRetrying) printf("[COOP] test: step guesthit: no char or car blip\n");
		return;
	}
	// guesthit:dmg:ped: the seated ped itself
	if(best->IsPed() && ((CPed*)best)->bInVehicle && ((CPed*)best)->m_pMyVehicle && !strstr(args, "ped"))
		best = ((CPed*)best)->m_pMyVehicle;
	EvHit h = {};
	h.isVeh = best->IsVehicle();
	h.target = h.isVeh ? CPools::GetVehiclePool()->GetIndex((CVehicle*)best) : CPools::GetPedPool()->GetIndex((CPed*)best);
	h.weapon = h.isVeh ? COOP_WEAPON_RAMMEDBYCAR : COOP_WEAPON_COLT45;
	h.damage = dmg;
	h.piece = h.isVeh ? 0 : PEDPIECE_HEAD;
	printf("[COOP] test: step guesthit: %s %d at %.0f m takes %.0f from the guest\n", h.isVeh ? "car" : "ped", h.target, Sqrt(bd), dmg);
	ApplyHit(h);
}

void
Step_hitcar(CPed *me, const char *verb, char *args)
{
	float dmg = atof(args);
	bool far = strstr(args, "far") != nil;
	int hmodel = -1;	// hitcar:dmg[:far][:m=modelname]: that model only (a boat among other mission cars)
	if(const char *mn = strstr(args, "m=")){
		char nm[32];
		int id;
		if(sscanf(mn + 2, "%31[^:]", nm) == 1 && CModelInfo::GetModelInfo(nm, &id)) hmodel = id;
	}
	if(dmg <= 0.0f) dmg = 150.0f;
	if(isHost){
		CVehicle *v = NearestMissionCar(80.0f, far, hmodel);
		if(!v){
			printf("[COOP] test: step hitcar: no mission car\n");
			return;
		}
		// hitcar:dmg:melee: a melee blow, what a player does to a car that is collision-proof
		eWeaponType hw = strstr(args, "melee") ? COOP_MELEE_WEAPON : COOP_WEAPON_RAMMEDBYCAR;
		float h0 = v->m_fHealth;
		v->InflictDamage(me, hw, dmg);	// a ram: mission cars are often bulletproof
		printf("[COOP] test: step hitcar: vehicle %d model %d hit for %.0f, health %.0f -> %.0f (status %d, can be damaged %d, collision proof %d, melee proof %d, mirror %d)\n",
			CPools::GetVehiclePool()->GetIndex(v), v->GetModelIndex(), dmg, h0, v->m_fHealth, v->GetStatus(), (int)v->bCanBeDamaged,
			(int)v->bCollisionProof, COOP_MELEE_PROOF(v), (int)CCoop::IsMirror(v));
	}else{
		MirrorVeh *best = nil;
		float bd = far ? 1e12f : 6400.0f;
		for(int i = 0; i < COOP_MIRROR_VEHS; i++){
			MirrorVeh *m = &guest.mirrorVehs[i];
			// a wreck is no target (it stayed the nearest car and took every later hit)
			if(!m->veh || m->veh == FindPlayerVehicle() || m->hostDrives || (hmodel >= 0 && m->model != hmodel)
				|| m->veh->GetStatus() == STATUS_WRECKED || m->veh->m_fHealth <= 0.0f)
				continue;
			float d = (m->veh->GetPosition() - me->GetPosition()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				best = m;
			}
		}
		if(!best){
			printf("[COOP] test: step hitcar: no mirror car\n");
			return;
		}
		QueueHit(best->id, true, strstr(args, "melee") ? COOP_MELEE_WEAPON : COOP_WEAPON_RAMMEDBYCAR, dmg, 0);
		printf("[COOP] test: step hitcar: mirror vehicle %d hit for %.0f (hit event to the host)\n", best->id, dmg);
	}
}

void
Step_horn(CPed *me, const char *verb, char *args)
{
	hornUntil = NowMs() + (args[0] ? atoi(args) : 2000);
}

// cannon[:ms] (either side): the car's fire button held (a fire truck's water cannon), the handbrake on and the camera behind the car
// (VC aims the cannon with the camera)
void
Step_cannon(CPed *me, const char *verb, char *args)
{
	handbrakeUntil = cannonUntil = NowMs() + (args[0] ? atoi(args) : 5000);
}

// drive:ms[:gas] forward in the car this player sits in, then brake 800 ms (into a garage: a warp inside it can sit in its walls)
void
Step_drive(CPed *me, const char *verb, char *args)
{
	int ms = 1500, gas = 100;
	// drive:ms:gas:x,y: the throttle is released when what is left to x,y along the car's heading is its braking distance (the cars
	// differ: a fixed ms put a Cheetah in the back wall and a Stinger in the doorway)
	driveTo = sscanf(args, "%d:%d:%f,%f", &ms, &gas, &driveToX, &driveToY) == 4;
	driveUntil = NowMs() + ms;
	driveGas = gas;
}

// handbrake:ms, a parked car on a slope rolls out of its box
void
Step_handbrake(CPed *me, const char *verb, char *args)
{
	handbrakeUntil = NowMs() + (args[0] ? atoi(args) : 5000);
}

// burns (either side): the peds within 150 m of the guest that burn, are hurt or dead (a flamethrower's harm)
void
Step_burns(CPed *me, const char *verb, char *args)
{
	int burning = 0, hurt = 0, dead = 0;
	for(int i = CPools::GetPedPool()->GetSize() - 1; i >= 0; i--){
		CPed *p = CPools::GetPedPool()->GetSlot(i);
		if(!p || p == FindPlayerPed() || p == proxy || (isHost && p == host.sensor)
			|| (p->GetPosition() - (isHost && proxy ? proxy : me)->GetPosition()).Magnitude() > 150.0f)
			continue;
		if(p->m_pFire) burning++;
		if(p->DyingOrDead() || p->m_fHealth <= 0.0f) dead++;
		else if(p->m_fHealth < 100.0f) hurt++;
	}
	printf("[COOP] test: step burns: %d burning, %d hurt, %d dead\n", burning, hurt, dead);
}

// fire[:frames][:ped|:avatar]: the fire button held that long (ped: turned to the nearest ped; avatar: to the other player)
void
Step_fire(CPed *me, const char *verb, char *args)
{
	fireFrames = args[0] ? Max(3, atoi(args)) : 3;
	fireAtPed = strstr(args, "ped") != nil;
	fireAtAvatar = strstr(args, "avatar") != nil;
}

// arm (either side): this player gets an uzi with 300 rounds in its hand (a later fire step then shoots: fists do not count as
// shooting)
void
Step_arm(CPed *me, const char *verb, char *args)
{
	eWeaponType w = strstr(args, "flame") ? COOP_WEAPON_FLAMETHROWER : COOP_WEAPON_UZI;	// arm:flame: a flamethrower
	CStreaming::RequestModel(CWeaponInfo::GetWeaponInfo(w)->m_nModelId, 0);
	CStreaming::LoadAllRequestedModels(false);
	TestGiveWeapon(FindPlayerPed(), w, 300);
	TestInHand(FindPlayerPed(), w);
	printf("[COOP] test: step arm: an uzi in hand (weapon %d)\n", (int)FindPlayerPed()->GetWeapon()->m_eWeaponType);
}

// shootobj on the host: its own bullet's damage on the nearest shown undamaged mission object 5-40 m away that a bullet can damage
// (HAS_OBJECT_BEEN_DAMAGED: bRenderDamaged or hidden)
static void
Step_shootobj_host(CPed *me, const char *verb, char *args)
{
	CObject *best = nil;
	float bd = 40.0f;
	CObjectPool *pool = CPools::GetObjectPool();
	for(int k = 0; k < pool->GetSize(); k++){
		CObject *o = pool->GetSlot(k);
		if(!o || o->ObjectCreatedBy != MISSION_OBJECT || !o->bIsVisible || o->bRenderDamaged || !o->m_nCollisionDamageEffect
			|| !o->bUsesCollision)
			continue;
		float d = (o->GetPosition() - FindPlayerCoors()).Magnitude();
		if(d > 5.0f && d < bd){
			bd = d;
			best = o;
		}
	}
	if(best){
		best->ObjectDamage(50.0f);
		printf("[COOP] test: shootobj: host shot mission object model %d %.0f m\n", best->GetModelIndex(), bd);
	}
}

// shootobj (guest): its bullet on the nearest shown mirrored mission object 5-40 m away (the range's targets, past the stand; they
// don't smash, the script asks HAS_OBJECT_BEEN_DAMAGED), as CWeapon's impact reports it
static void
Step_shootobj_guest(CPed *me, const char *verb, char *args)
{
	// an object still shown after 3 shots is no target (the range's frame: only its five parts count)
	static int shotId[COOP_WORLD_MAX_OBJS], shotN[COOP_WORLD_MAX_OBJS];
	CObject *best = nil;
	float bd = 40.0f;
	int bestK = -1;
	for(int k = 0; k < COOP_WORLD_MAX_OBJS; k++){
		CObject *o = ObjAlive(guest.mirrorObjs[k].obj, guest.mirrorObjs[k].objRef) ? guest.mirrorObjs[k].obj : nil;
		float d = o ? (o->GetPosition() - FindPlayerCoors()).Magnitude() : 0.0f;
		if(o && shotId[k] == guest.mirrorObjs[k].id && shotN[k] >= 3) continue;
		if(o && o->bIsVisible && d > 5.0f && d < bd){
			bd = d;
			best = o;
			bestK = k;
		}
	}
	if(best){
		if(shotId[bestK] != guest.mirrorObjs[bestK].id){
			shotId[bestK] = guest.mirrorObjs[bestK].id;
			shotN[bestK] = 0;
		}
		shotN[bestK]++;
		CCoop::GuestShotObject(FindPlayerPed(), best);
	} else for(int k = 0; k < COOP_WORLD_MAX_OBJS; k++){
		CObject *o = ObjAlive(guest.mirrorObjs[k].obj, guest.mirrorObjs[k].objRef) ? guest.mirrorObjs[k].obj : nil;
		if(o && (o->GetPosition() - FindPlayerCoors()).Magnitude() < 60.0f)
			printf("[COOP] test: shootobj: no target; mirror object %d model %d effect %d %.0f m\n",
				guest.mirrorObjs[k].id, o->GetModelIndex(), o->m_nCollisionDamageEffect,
				(o->GetPosition() - FindPlayerCoors()).Magnitude());
	}
}

void
Step_shootobj(CPed *me, const char *verb, char *args)
{
	if(isHost) Step_shootobj_host(me, verb, args);
	else Step_shootobj_guest(me, verb, args);
}

// detonate: aim (R1) held, fire after 10 frames, with the detonator in hand (the script gave it: DIAB2)
void
Step_detonate(CPed *me, const char *verb, char *args)
{
	detonateFrames = 40;
}

// auto:<modes>[:ms]: the objective chaser (AutoPlay)
void
Step_auto(CPed *me, const char *verb, char *args)
{
	if(!strcmp(args, "off"))
		autoModes[0] = 0; else { snprintf(autoModes, sizeof(autoModes), "%.*s", (int)strcspn(args, ":"),
			args); autoPeriod = strchr(args,
				':') ? atoi(strchr(args, ':') + 1) : 2000; autoNext = 0; } printf("[COOP] test: auto: modes '%s' every %u ms\n",
			autoModes, autoPeriod);
}

void
Step_launch(CPed *me, const char *verb, char *args)
{
	if(isHost) LaunchMission(atoi(args));
}

void
Step_launchguest(CPed *me, const char *verb, char *args)
{
	if(isHost) LaunchMissionScript(atoi(args), true);
}

// as the pause menu's mission select starts it
// as if the guest had reached the contact
void
Step_launchmenu(CPed *me, const char *verb, char *args)
{
	if(isHost) LaunchMissionScript(atoi(args), false, true);
}

// aimlock[:kind][:m=model][:fire][:range=m] / aimlock:off: see aimKind
void
Step_aimlock(CPed *me, const char *verb, char *args)
{
	aimKind[0] = 0;
	aimModel = 0;
	aimFire = strstr(args, "fire") != nil;
	aimLockOn = strstr(args, "lockon") != nil;
	aimRange = strstr(args, "range=") ? atof(strstr(args, "range=") + 6) : 120.0f;
	aimSaid = ~0u;
	if(strncmp(args, "off", 3)){
		const char *kinds[] = { "avatar", "ped", "car", "obj", "blip" };
		snprintf(aimKind, sizeof(aimKind), "ped");
		for(const char *k : kinds) if(!strncmp(args, k, strlen(k))) snprintf(aimKind, sizeof(aimKind), "%s", k);
		if(const char *m = strstr(args, "m=")){
			int id = atoi(m + 2);
			if(!id && m[2]){
				char nm[24];
				snprintf(nm, sizeof(nm), "%.*s", (int)strcspn(m + 2, ":"), m + 2);
				CModelInfo::GetModelInfo(nm, &id);
			}
			aimModel = id;
		}
		// its anims and aim set up, as COOP_AIM does (the uzi from arm never aimed without it)
		if(CPlayerPed *me = FindPlayerPed())
			if(me->GetWeapon()->m_eWeaponType != COOP_WEAPON_UNARMED) me->MakeChangesForNewWeapon(me->m_nSelectedWepSlot);
	}else if(FindPlayerPed() && FindPlayerPed()->m_pPointGunAt != proxy) FindPlayerPed()->SetWeaponLockOnTarget(nil);
}

// timer:ms (host): the mission's on-screen countdown is set to ms (a range round, a race against the clock: the wait is not the test)
void
Step_timer(CPed *me, const char *verb, char *args)
{
	if(isHost && COOP_ONSCN_CLOCK.COOP_CLOCK_OFF){
		int32 *v = CTheScripts::GetPointerToScriptVariable(COOP_ONSCN_CLOCK.COOP_CLOCK_OFF);
		printf("[COOP] test: step timer: %d ms -> %d\n", *v, atoi(args));
		*v = atoi(args);
	}
	else if(isHost){
		printf("[COOP] test: step timer: no clock on screen\n");
		stepRetry = strstr(args, "wait") != nil;
	}
}

// cutskip (either side's own cutscene: the host's, or a guest's that is not a replay): the running cutscene is skipped as the skip key
// does, once its flyby camera is up (tried each frame for 8 s); a kept cutscene's length is not the test
void
Step_cutskip(CPed *me, const char *verb, char *args)
{
	if(CCutsceneMgr::IsRunning() && TheCamera.Cams[TheCamera.ActiveCam].Mode == CCam::MODE_FLYBY){
		CCutsceneMgr::FinishCutscene();
		printf("[COOP] test: step cutskip: cutscene skipped\n");
	}
	else {
		stepRetry = true;
		if(!stepRetrying) printf("[COOP] test: step cutskip: no cutscene up yet, waiting\n");
	}
}

// wake[:ms] (host): the running mission script's WAIT ends now and, with ms, its timers (TIMERA, TIMERB) move on by ms: a scripted
// pause, text read out or a wave on a clock is not the test
void
Step_wake(CPed *me, const char *verb, char *args)
{
	CRunningScript *m = isHost ? MissionScript() : nil;
	if(!m){
		if(isHost) printf("[COOP] test: step wake: no mission script\n");
		return;
	}
	int ms = atoi(args);
	printf("[COOP] test: step wake: %.8s at %d, wait %d ms cut, timers %d %d +%d\n",
		m->m_abScriptName, (int)(m->m_nIp - SIZE_MAIN_SCRIPT), (int)(m->m_nWakeTime - CTimer::GetTimeInMilliseconds()),
		(int)m->m_anLocalVariables[NUM_LOCAL_VARS], (int)m->m_anLocalVariables[NUM_LOCAL_VARS + 1], ms);
	m->m_nWakeTime = 0;
	m->m_anLocalVariables[NUM_LOCAL_VARS] += ms;
	m->m_anLocalVariables[NUM_LOCAL_VARS + 1] += ms;
}

void
Step_cue(CPed *me, const char *verb, char *args)
{
	if(isHost) stepCue = atoi(args);
}

void
Step_blips(CPed *me, const char *verb, char *args)
{
	ListBlips();
}

void
Step_tpguest(CPed *me, const char *verb, char *args)
{
	float x, y, z, h;
	CVehicle *gv = isHost ? GuestCar() : nil;
	char objAt[64];
	// tpguest:obj[:m=model id]: the guest's car is put on the nearest script-made object of that model (a pill, a package)
	if(!strncmp(args, "obj", 3)){
		const char *om = strstr(args, "m=");
		// min=<m>: not nearer than that to the car (a host warp under 5 m is undone by the placing of the guest's car)
		const char *mn = strstr(args, "min=");
		CObject *o = gv ? NearestScriptObject(gv->GetPosition(), om ? ModelArg(om + 2) : -1, mn ? (float)atof(mn + 4) : 0.0f) : nil;
		if(!o){
			printf("[COOP] test: step tpguest: no script object to put the guest's car on\n");
			return;
		}
		snprintf(objAt, sizeof(objAt), "%.2f,%.2f,%.2f", o->GetPosition().x, o->GetPosition().y, o->GetPosition().z);
		args = objAt;
	}
	// tpguest:gv:xvar,yvar: the guest's car goes on the top-most surface at the point of the float script globals $xvar, $yvar (a
	// race's checkpoint)
	if(!strncmp(args, "gv:", 3)){
		int xv, yv;
		if(!gv || sscanf(args + 3, "%d,%d", &xv, &yv) != 2 || xv <= 0 || yv <= 0 || xv*4 >= CTheScripts::GetSizeOfVariableSpace()
			|| yv*4 >= CTheScripts::GetSizeOfVariableSpace())
			return;
		snprintf(objAt, sizeof(objAt), "%.2f,%.2f,-100", *(float*)CTheScripts::GetPointerToScriptVariable(xv*4),
			*(float*)CTheScripts::GetPointerToScriptVariable(yv*4));
		args = objAt;
	}
	// tpguest:mcar[:d=<m>]: the guest's car d m (8) short of the nearest script-made car within 1 km (a fire job's burning car), facing
	// it
	if(!strncmp(args, "mcar", 4)){
		const char *dm = strstr(args, "d=");
		float dist = dm ? (float)atof(dm + 2) : 8.0f;
		CVehicle *best = nil;
		float bd = 1000.0f*1000.0f;
		CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
		for(int i = 0; gv && i < vp->GetSize(); i++){
			CVehicle *v = vp->GetSlot(i);
			if(!v || v == gv || v == FindPlayerVehicle() || v->VehicleCreatedBy != MISSION_VEHICLE) continue;
			float d = (v->GetPosition() - gv->GetPosition()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				best = v;
			}
		}
		// a car the script put a blip on goes first, at any distance (a fire job's target 1.3 km off)
		for(int i = 0; gv && i < NUMRADARBLIPS; i++){
			sRadarTrace &t = CRadar::ms_RadarTrace[i];
			CVehicle *v = t.m_bInUse && t.m_eBlipType == BLIP_CAR ? CPools::GetVehicle(t.m_nEntityHandle) : nil;
			if(v && v != gv && v != FindPlayerVehicle() && v->VehicleCreatedBy == MISSION_VEHICLE){
				best = v;
				break;
			}
		}
		if(!best){
			printf("[COOP] test: step tpguest: no script car near the guest's\n");
			return;
		}
		CVector dir = best->GetPosition() - gv->GetPosition();
		dir.z = 0.0f;
		dir.Normalise();
		CVector at = best->GetPosition() - dir*dist;
		snprintf(objAt, sizeof(objAt), "%.2f,%.2f,%.2f,%.1f", at.x, at.y, best->GetPosition().z, RADTODEG(Atan2(-dir.x, dir.y)));
		printf("[COOP] test: step tpguest: script car %d (model %d) at %.1f %.1f %.1f, the guest's car %.0f m short of it\n",
			vp->GetIndex(best), best->GetModelIndex(), best->GetPosition().x, best->GetPosition().y, best->GetPosition().z, dist);
		args = objAt;
	}
	if(!strncmp(args, "blip", 4)){	// tpguest:blip: the guest's car onto the job's current checkpoint (CheckpointBlip)
		// tpguest:blip:wait: try again each frame until the guest sits in a car and a checkpoint shows
		bool w = strstr(args, "wait") != nil;
		if(gv && !CheckpointBlip(gv->GetPosition(), objAt, sizeof(objAt), 2)){
			if(w){
				stepRetry = true;
				return;
			}
			printf("[COOP] test: step tpguest: no checkpoint blip\n");
			return;
		}
		if(gv){
			printf("[COOP] test: step tpguest: the checkpoint blip at %s\n", objAt);
			args = objAt;
		}
		else if(w) args = "wait";
	}
	if(!strncmp(args, "pick", 4)){	// tpguest:pick: the guest's car (boat) is put on the nearest floating package pickup
		CVector pk;
		if(!gv || !NearestFloatingPackage(gv->GetPosition(), &pk)){
			RetryStep("tpguest", "pick");
			return;
		}
		retryUntil = 0;
		snprintf(objAt, sizeof(objAt), "%.2f,%.2f,%.2f", pk.x, pk.y, pk.z);
		args = objAt;
	}
	// tpguest:ped[:m=model id][:g=global][:d=<m>][:h=<deg>]: the guest's car is put d m (1) east of the nearest living script-made ped
	// of that model (a paramedic's patient: 6, or the cleared space takes the coach it steps off, and the patient with it), or of the
	// ped whose handle is in $global (a pizza customer), facing h
	if(!strncmp(args, "ped", 3)){
		const char *pm = strstr(args, "m=");
		const char *pd = strstr(args, "d=");
		const char *pg = strstr(args, "g=");
		const char *ph = strstr(args, "h=");
		CPed *pp = !gv ? nil : pg ? CPools::GetPed(*CTheScripts::GetPointerToScriptVariable(atoi(pg + 2)*4))
			: NearestMissionPedTo(gv->GetPosition(),
			pm ? atoi(pm + 2) : -1);
		if(!pp){
			printf("[COOP] test: step tpguest: no script ped to put the guest's car by\n");
			return;
		}
		printf("[COOP] test: step tpguest: by ped %d (model %d) at %.1f %.1f %.1f\n",
			CPools::GetPedPool()->GetIndex(pp), pp->GetModelIndex(), pp->GetPosition().x, pp->GetPosition().y, pp->GetPosition().z);
		int k = snprintf(objAt, sizeof(objAt), "%.2f,%.2f,%.2f", pp->GetPosition().x + (pd ? (float)atof(pd + 2) : 1.0f),
			pp->GetPosition().y, pp->GetPosition().z);
		if(ph) snprintf(objAt + k, sizeof(objAt) - k, ",%.1f", (float)atof(ph + 2));
		args = objAt;
	}
	int n = sscanf(args, "%f,%f,%f,%f", &x, &y, &z, &h);
	// tpguest:x,y,z[:wait]: wait = try again each frame until the guest sits in a car (a lagged link: its entry arrives late)
	if(n < 3 || !gv){
		if(!gv && strstr(args, "wait")){
			stepRetry = true;
			if(!stepRetrying) printf("[COOP] test: step tpguest: the guest sits in no car yet, waiting\n");
			return;
		}
		printf("[COOP] test: step tpguest: %s\n", gv ? "bad args" : "the guest sits in no car");
		return;
	}
	CVector to(x, y, z);
	CStreaming::LoadScene(to);
	bool found = false;
	float gz = z <= -99.0f ? CWorld::FindGroundZForCoord(x, y) : CWorld::FindGroundZFor3DCoord(x, y, z + 2.0f, &found);
	if(z <= -99.0f || (found && Abs(gz - z) < 4.0f)) to.z = gz;
	// a bike set down at its rest height on a slope stood in the road: pushed out at 13 m/s on the guest's game, its rider thrown
	// (mission_bike_1_race)
	to.z += gv->GetDistanceFromCentreOfMassToBaseOfModel() + (gv->IsBike() ? 0.4f : 0.0f);
	float heading = n == 4 ? DEGTORAD(h) : Atan2(-gv->GetForward().x, gv->GetForward().y);
	// tpguest:x,y,z[,h],crew: the mission peds within 8 m of the car (standing on a boat's deck) are set down at the same offsets
	if(strstr(args, "crew")){
		CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
		for(int i = 0; i < pp->GetSize(); i++){
			CPed *p = pp->GetSlot(i);
			if(!p || p->IsPlayer() || p == proxy || p->CharCreatedBy != MISSION_CHAR || p->DyingOrDead()
				|| (p->GetPosition() - gv->GetPosition()).Magnitude() > 8.0f)
				continue;
			p->Teleport(p->GetPosition() + (to - gv->GetPosition()));
			p->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
			printf("[COOP] test: step tpguest: mission ped %d goes along\n", pp->GetIndex(p));
		}
	}
	gv->Teleport(to);
	gv->SetHeading(heading);
	// set down still (a bike that kept its speed threw its rider)
	gv->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	gv->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	gv->m_fDistanceTravelled = 0.0f;
	CTheScripts::ClearSpaceForMissionEntity(to, gv);
	printf("[COOP] test: step tpguest: the guest's car %d warped to %.1f %.1f %.1f (ground found %d, it carries %d pac-man pickups)\n",
		host.guestCurVeh, to.x, to.y, to.z, (int)found, COOP_PACMAN_CARRIED(gv));
}

// fkey:n: this game's F key, just down this frame
void
Step_fkey(CPed *me, const char *verb, char *args)
{
	int n = atoi(args);
	if(n >= 1 && n <= 12){
		CPad::GetPad(0)->NewKeyState.F[n-1] = 255;
		CPad::GetPad(0)->OldKeyState.F[n-1] = 0;
		printf("[COOP] test: step fkey: F%d pressed\n", n);
	}
}

// clock:h[:m] (host): the game clock jumps there (a mission that waits for a time of day)
void
Step_clock(CPed *me, const char *verb, char *args)
{
	int h = 0, m = 0;
	sscanf(args, "%d:%d", &h, &m);
	if(isHost){
		printf("[COOP] test: step clock: game time was %02d:%02d, set to %02d:%02d\n", CClock::GetHours(), CClock::GetMinutes(), h, m);
		CClock::SetGameClock(h, m);
	}
}

// ground:x,y[,zfrom]: what a vertical line from zfrom (300) down hits there (model of the entity, z), buildings and objects
void
Step_ground(CPed *me, const char *verb, char *args)
{
	float x, y, z = 300.0f;
	if(sscanf(args, "%f,%f,%f", &x, &y, &z) < 2) return;
	CColPoint cp;
	CEntity *e = nil;
	bool hit = CWorld::ProcessVerticalLine(CVector(x, y, z), -100.0f, cp, e, true, false, false, true, false, false, nil);
	printf("[COOP] test: ground at %.1f %.1f from %.0f: %s z %.2f entity model %d (%s) uses collision %d\n",
		x, y, z, hit ? "hit" : "nothing", hit ? cp.point.z : 0.0f, e ? e->GetModelIndex() : -1,
		e ? CModelInfo::GetModelInfo(e->GetModelIndex())->GetModelName() : "-", e ? (int)e->bUsesCollision : -1);
}

// loaded:id[,id...]: prints whether each model (and its collision model) is streamed in
void
Step_loaded(CPed *me, const char *verb, char *args)
{
	for(const char *q = args; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : nil){
		int id = atoi(q);
		CBaseModelInfo *mi = CModelInfo::GetModelInfo(id);
		printf("[COOP] test: model %d (%s) loaded %d, collision %s, ref count %d\n",
			id, mi ? mi->GetModelName() : "?", (int)CStreaming::HasModelLoaded(id), mi && mi->GetColModel() ? "yes" : "no",
			mi ? mi->GetNumRefs() : -1);
	}
}

// tophone:x,y: this player on foot 0.7 m in front of the payphone nearest to x,y (within 30 m), facing it (the call starts by itself
// within 1 m of a ringing phone)
void
Step_tophone(CPed *me, const char *verb, char *args)
{
	float x, y;
	int best = -1;
	float bd = 900.0f;
	if(sscanf(args, "%f,%f", &x, &y) == 2) for(int i = 0; i < gPhoneInfo.m_nMax; i++){
		CPhone &ph = gPhoneInfo.m_aPhones[i];
		float d = (CVector2D(ph.m_vecPos.x, ph.m_vecPos.y) - CVector2D(x, y)).MagnitudeSqr();
		if(ph.m_pEntity && d < bd){
			bd = d;
			best = i;
		}
	}
	if(best < 0){
		printf("[COOP] test: step tophone: no payphone within 30 m\n");
		return;
	}
	CPhone &ph = gPhoneInfo.m_aPhones[best];
	CVector fwd = ph.m_pEntity->GetForward();
	settleTo = CVector(ph.m_vecPos.x - fwd.x*0.7f, ph.m_vecPos.y - fwd.y*0.7f, ph.m_vecPos.z);
	settleHeading = Atan2(-fwd.x, fwd.y);
	settleUntil = NowMs() + 3000;
	CStreaming::LoadScene(settleTo);
	SettleTp(true);
	printf("[COOP] test: step tophone: payphone %d at %.1f %.1f %.1f, standing at %.1f %.1f\n",
		best, ph.m_vecPos.x, ph.m_vecPos.y, ph.m_vecPos.z, settleTo.x, settleTo.y);
}

// lid:bonnet|boot[:ratio] (either side): opens that lid of the nearest car, as a script's POP_CAR_BOOT or a crash leaves one
void
Step_lid(CPed *me, const char *verb, char *args)
{
	CVehicle *best = nil;
	float bd = 1e12f;
	for(int i = 0; i < CPools::GetVehiclePool()->GetSize(); i++){
		CVehicle *q = CPools::GetVehiclePool()->GetSlot(i);
		if(q && q->IsCar()){
			float d = (q->GetPosition() - FindPlayerCoors()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				best = q;
			}
		}
	}
	bool boot = !strncmp(args, "boot", 4);
	const char *r = strchr(args, ':');
	if(best) ((CAutomobile*)best)->OpenDoor(boot ? CAR_BOOT : CAR_BONNET, boot ? DOOR_BOOT : DOOR_BONNET, r ? atof(r + 1) : 1.0f);
	printf("[COOP] test: step lid: %s of %s\n", boot ? "boot" : "bonnet", best ? "the nearest car" : "no car");
}

// helptext:KEY (host): that game text as a help box for both players
void
Step_helptext(CPed *me, const char *verb, char *args)
{
	if(isHost){
		CCoop::textFor = 0;
		wchar *t = TheText.Get(args);
		CHud::SetHelpMessage(t, false);
		CCoop::textFor = 1;
		int n = 0;
		while(t[n]) n++;
		printf("[COOP] test: step helptext: %s, %d characters\n", args, n);
	}
}

// nowtext:KEY (host): that game text as PRINT_NOW for both players
void
Step_nowtext(CPed *me, const char *verb, char *args)
{
	if(isHost){
		CCoop::textFor = 0;
		wchar *t = TheText.Get(args);
		CMessages::AddMessageJumpQ(t, 8000, 1);
		CCoop::textFor = 1;
		int n = 0;
		while(t[n]) n++;
		printf("[COOP] test: step nowtext: %s, %d characters\n", args, n);
	}
}

// money:n (host): the wallet is set (a bomb shop wants $1000)
void
Step_money(CPed *me, const char *verb, char *args)
{
	if(isHost){
		CWorld::Players[CWorld::PlayerInFocus].m_nMoney = atoi(args);
		printf("[COOP] test: step money: the host has $%d\n", atoi(args));
	}
}

// shot:name: this frame to $COOP_SHOT.name.ppm
void
Step_shot(CPed *me, const char *verb, char *args)
{
	if(getenv("COOP_SHOT")){
		char path[512];
		snprintf(path, sizeof(path), "%s.%s.ppm", getenv("COOP_SHOT"), args);
		DumpFrame(path);
		printf("[COOP] test: step shot: %s\n", path);
	}
}

// wanted:n (host): the wanted level is set (0: the heat lost, as a mission's "shake the cops" asks)
void
Step_wanted(CPed *me, const char *verb, char *args)
{
	if(isHost){
		FindPlayerPed()->SetWantedLevel(atoi(args));
		printf("[COOP] test: step wanted: the host's level is %d\n", atoi(args));
	}
}

// guestwanted (host): the guest's stand-in loses its stars, as a guest that shook off the police
void
Step_guestwanted(CPed *me, const char *verb, char *args)
{
	if(isHost){
		CCoop::ClearGuestWanted();
		printf("[COOP] test: step guestwanted: the guest's stars cleared (the heat lost)\n");
	}
}

// listobj: every script-made object (model, name, position, collision, visible): which model id a mission's -18x object is
void
Step_listobj(CPed *me, const char *verb, char *args)
{
	CObjectPool *op = CPools::GetObjectPool();
	for(int i = 0; i < op->GetSize(); i++){
		CObject *o = op->GetSlot(i);
		if(!o || o->ObjectCreatedBy != MISSION_OBJECT) continue;
		printf("[COOP] test: listobj: object %d model %d (%s) at %.1f %.1f %.1f, collision %d visible %d moving %d\n",
			i, o->GetModelIndex(), CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName(), o->GetPosition().x, o->GetPosition().y,
			o->GetPosition().z, (int)o->bUsesCollision, (int)o->bIsVisible, (int)!o->GetIsStatic());
	}
}

// carsin:x1,y1,z1,x2,y2,z2: the vehicles standing in that box, counted (a script's clear of an area)
void
Step_carsin(CPed *me, const char *verb, char *args)
{
	float b[6] = {};
	if(sscanf(args, "%f,%f,%f,%f,%f,%f", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) return;
	auto *vp = CPools::GetVehiclePool();
	int n = 0;
	for(int i = 0; i < vp->GetSize(); i++){
		CVehicle *v = vp->GetSlot(i);
		if(!v) continue;
		const CVector &p = v->GetPosition();
		if(p.x >= b[0] && p.x <= b[3] && p.y >= b[1] && p.y <= b[4] && p.z >= b[2] && p.z <= b[5]) n++;
	}
	printf("[COOP] test: carsin: %d vehicle(s) in the box\n", n);
}

// logglobal:n[,n..] (host): prints the script globals $n (a mission's stage counters) as ints
void
Step_logglobal(CPed *me, const char *verb, char *args)
{
	if(isHost){
		char *p = args;
		while(*p){
			int gn = atoi(p);
			if(gn > 0 && gn*4 < CTheScripts::GetSizeOfVariableSpace())
				printf("[COOP] test: global $%d = %d\n", gn, *(int32*)CTheScripts::GetPointerToScriptVariable(gn*4));
			while(*p && *p != ',') p++;
			if(*p == ',') p++;
		}
	}
}

// setglobal:n:v (host): a script variable is set now (a countdown the mission keeps: it starts the next stage at once); v with a '.' is
// a float (ROCK_3's detonation bar)
void
Step_setglobal(CPed *me, const char *verb, char *args)
{
	int gn = 0, gv = 0;
	float gf = 0.0f;
	const char *c = strchr(args, ':');
	bool fl = c && strchr(c, '.');
	if(isHost && (fl ? sscanf(args, "%d:%f", &gn, &gf) : sscanf(args, "%d:%d", &gn, &gv)) == 2 && gn > 0
		&& gn*4 < CTheScripts::GetSizeOfVariableSpace()){
		if(fl) memcpy(CTheScripts::GetPointerToScriptVariable(gn*4), &gf, 4); else *CTheScripts::GetPointerToScriptVariable(gn*4) = gv;
		printf("[COOP] test: step setglobal: script global $%d = %s\n", gn, c + 1);
	}
}

// toobj[:m=model id] (either side, on foot or with the car it drives; a guest's car is moved by tpguest:obj): this player is set down
// on the nearest script-made object of that model
void
Step_toobj(CPed *me, const char *verb, char *args)
{
	const char *om = strstr(args, "m=");
	// toobj:m=files:c=1: one with collision (RM3's dropped crate; the ones still on the truck have none)
	CObject *o = NearestScriptObject(me->GetPosition(), om ? ModelArg(om + 2) : -1, 0.0f, strstr(args, "c=1") != nil);
	if(!o){
		printf("[COOP] test: step toobj: no script object\n");
		return;
	}
	char at[64];
	snprintf(at, sizeof(at), "%.2f,%.2f,%.2f", o->GetPosition().x, o->GetPosition().y, o->GetPosition().z);
	printf("[COOP] test: step toobj: object model %d at %s (the car carries %d pac-man pickups)\n",
		o->GetModelIndex(), at, FindPlayerVehicle() ? COOP_PACMAN_CARRIED(FindPlayerVehicle()) : -1);
	RunStep("tp", at);
}

// shoot:heli|plane (either side): a rocket blast with this player as culprit on the nearest helicopter / the drug-run plane (III; the
// host runs the rocket's own test on it too; the guest's explosion event makes the host do it)
void
Step_shoot(CPed *me, const char *verb, char *args)
{
	bool heli = strstr(args, "heli") != nil;
	// shoot:heli:bullets: 20 s of shots (one a frame, as this player's own: shot count and line) at the nearest helicopter
	if(heli && strstr(args, "bullets")){
		if(me->GetWeapon()->m_eWeaponType != COOP_WEAPON_M16){	// the rifle: a pistol's range ends below a hovering heli
			CStreaming::RequestModel(CWeaponInfo::GetWeaponInfo(COOP_WEAPON_M16)->m_nModelId, 0);
			CStreaming::LoadAllRequestedModels(false);
			// the player's own switch puts it in hand
			FindPlayerPed()->m_nSelectedWepSlot = TestGiveWeapon(FindPlayerPed(), COOP_WEAPON_M16, 3000);
		}
		heliBulletsUntil = NowMs() + 20000;
		printf("[COOP] test: step shoot: bullets at the nearest helicopter for 20 s\n");
		return;
	}
	CVector at;
	float dist = 0.0f;
	if(heli){
		CVehicle *tv = nil;
		float bd = 1e12f;
		CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
		for(int i = 0; i < vp->GetSize(); i++){
			CVehicle *v = vp->GetSlot(i);
			if(!v || !v->IsHeli()) continue;
			float d = (v->GetPosition() - me->GetPosition()).MagnitudeSqr();
			if(d < bd){
				bd = d;
				tv = v;
			}
		}
		if(!tv){
			printf("[COOP] test: step shoot: no helicopter\n");
			return;
		}
		at = tv->GetPosition();
		dist = Sqrt(bd);
	}else if(!GameShootPlane(me, args, at, dist)) return;	// the mission's plane, not one of the sky's ambient ones
	// the host's plane takes the rocket's test only
	if(!(isHost && !heli)) CExplosion::AddExplosion(nil, me, COOP_EXPLOSION_ROCKET, at, 0);
	if(isHost)
		printf("[COOP] test: step shoot: rocket test hit %d\n",
			(int)(heli ? CHeli::TestRocketCollision(&at) : GamePlaneRocketTest(&at)));
	GameShotFired(heli, args);
	printf("[COOP] test: step shoot: %s rocket blast at the %s %.0f %.0f %.0f (%.0f m) at wall %u, synced ms %u\n",
		MyName(), heli ? "helicopter" : "plane", at.x, at.y, at.z, dist, NowMs(), CCoop::SyncedMs());
}

void
Step_cross(CPed *me, const char *verb, char *args)
{
	crossUntil = NowMs() + (args[0] ? atoi(args) : 300);
}

// host: SET_PLAYER_VISIBLE player off, as a mission does before its cutscene
void
Step_scripthide(CPed *me, const char *verb, char *args)
{
	if(isHost && FindPlayerPed()){
		FindPlayerPed()->bIsVisible = false;
		CCoop::ScriptHidPlayer(true);
	}
}

// the screen fades out, as a script does that never fades it in again
void
Step_fadeout(CPed *me, const char *verb, char *args)
{
	TheCamera.SetFadeColour(0, 0, 0);
	TheCamera.Fade(0.5f, FADE_OUT);
}

// the Esc key pressed in this frame
void
Step_esc(CPed *me, const char *verb, char *args)
{
	CPad::OldKeyState.ESC = 0;
	CPad::NewKeyState.ESC = 1;
}

// the player shown by the engine, not the script (a cutscene's end)
void
Step_engineshow(CPed *me, const char *verb, char *args)
{
	if(FindPlayerPed()) FindPlayerPed()->bIsVisible = true;
}

// key:triangle|left|right[:ms]: this player holds that button (a shop menu: left and right pick, triangle leaves)
void
Step_key(CPed *me, const char *verb, char *args)
{
	const char *c = strchr(args, ':');
	uint32 until = NowMs() + (c ? atoi(c + 1) : 300);
	if(!strncmp(args, "triangle", 8))
		triangleUntil = until; else if(!strncmp(args, "left",
			4)) leftUntil = until; else if(!strncmp(args, "right", 5)) rightUntil = until;
	else if(!strncmp(args, "lookleft", 8)) lookLeftUntil = until; else if(!strncmp(args, "lookright", 9)) lookRightUntil = until;
	else if(!strncmp(args, "circle", 6)) circleUntil = until;
	else if(!strncmp(args, "square", 6)) squareUntil = until;
	else if(!strncmp(args, "r3", 2)) r3Until = until;	// the side-mission button
	else if(!strncmp(args, "r1", 2)) r1Until = until;	// the target button (a camera or a scope raised)
	else if(!strncmp(args, "l1", 2)) l1Until = until;	// the collect button of the default pad setup (a property's purchase)
}

// cross[:ms]: this player holds the cross button (the credits' skip, a script's IS_BUTTON_PRESSED)
// toblip: this player (and its car) to the nearest plain coordinate blip (a mission's random spots: KM5's Yakuza appear when the player
// is within 90 m of one)
void
Step_toblip_2(CPed *me, const char *verb, char *args)
{
	sRadarTrace *best = nil;
	float bd = 1e12f;
	for(int i = 0; i < NUMRADARBLIPS; i++){
		sRadarTrace &t = CRadar::ms_RadarTrace[i];
		if(!t.m_bInUse || t.m_eBlipType != BLIP_COORD || t.m_eRadarSprite != COOP_RADAR_SPRITE_NONE) continue;
		float d = (t.m_vecPos - me->GetPosition()).MagnitudeSqr();
		if(d < bd){
			bd = d;
			best = &t;
		}
	}
	// the blip may come a moment later (HAT_1's hideout)
	if(!best){
		if(!retryUntil) printf("[COOP] test: step toblip: no coordinate blip yet\n");
		RetryStep("toblip", args);
		return;
	}
	retryUntil = 0;
	char at[64];
	snprintf(at, sizeof at, "%.1f,%.1f,%.1f", best->m_vecPos.x, best->m_vecPos.y, best->m_vecPos.z);
	printf("[COOP] test: step toblip: the blip at %s, %.0f m away\n", at, Sqrt(bd));
	RunStep("tp", at);
}

// grenade:x,y,z: this player's grenade appears there (a script's IS_PROJECTILE_IN_AREA sees it; the guest's goes to the host as a
// projectile copy)
void
Step_grenade(CPed *me, const char *verb, char *args)
{
	float x, y, z;
	if(sscanf(args, "%f,%f,%f", &x, &y, &z) != 3) return;
	CProjectileInfo::AddProjectile(me, COOP_WEAPON_GRENADE, CVector(x, y, z), 0.0f);
	printf("[COOP] test: step grenade at %.1f %.1f %.1f\n", x, y, z);
}

void
Step_say(CPed *me, const char *verb, char *args)
{
	printf("[COOP] test: %s\n", args);
}

// where (either side): this player's place, ped state, weapon and its state, and whether its controls are held
void
Step_where(CPed *me, const char *verb, char *args)
{
	CPlayerPed *w = FindPlayerPed();
	printf("[COOP] test: step where: at %.1f %.1f %.1f, state %d, in vehicle %d, weapon %d state %d ammo %d, controls held %d, on ground %d\n",
		w->GetPosition().x, w->GetPosition().y, w->GetPosition().z, (int)w->m_nPedState, (int)w->bInVehicle,
		(int)w->GetWeapon()->m_eWeaponType, (int)w->GetWeapon()->m_eWeaponState, (int)w->GetWeapon()->m_nAmmoTotal,
		(int)CPad::GetPad(0)->ArePlayerControlsDisabled(), (int)w->bIsStanding);
}

// the scriptdriver/scriptpassenger steps: each ordered ped (a handle) is logged once seated in its car
ScriptOrder scriptOrder[4];
int scriptOrderN;

// scriptdriver[:m=model] / scriptpassenger:m=model (host): SET_CHAR_OBJ_ENTER_CAR_AS_DRIVER / _AS_PASSENGER's own code
// (ScriptEnterCarAsDriver/Passenger) on the host's player, or on the nearest living script ped of that model, for the car the guest
// sits in; each ordered ped is logged once it sits in that car (test: scriptorder: ...)
void
Step_scriptdriver(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	CVehicle *gv = GuestCar();
	const char *pm = strstr(args, "m=");
	CPed *pp = pm ? NearestMissionPedTo(me->GetPosition(), atoi(pm + 2)) : (CPed*)CCoop::RealHostPed();
	if(!gv || !pp){
		if(!stepRetrying)
			printf("[COOP] test: step %s: %s (tried again for 8 s)\n", verb, gv ? "no script ped" : "the guest sits in no car");
		stepRetry = true;
		return;
	}
	bool drv = verb[6] == 'd';
	if(drv) ScriptEnterCarAsDriver(pp, gv);
	else ScriptEnterCarAsPassenger(pp, gv);
	if(scriptOrderN < (int)ARRAY_SIZE(scriptOrder)){
		scriptOrder[scriptOrderN].ped = CPools::GetPedRef(pp);
		scriptOrder[scriptOrderN].veh = CPools::GetVehicleRef(gv);
		scriptOrder[scriptOrderN].host = pp->IsPlayer();
		scriptOrder[scriptOrderN].done = false;
		scriptOrderN++;
	}
	printf("[COOP] test: step %s: ped %d (%s) ordered into car %d as %s, objective %d\n",
		verb, CPools::GetPedPool()->GetIndex(pp), pp->IsPlayer() ? "the host" : "a script ped", host.guestCurVeh,
		drv ? "driver" : "passenger", (int)pp->m_objective);
}

// hide:0|1 (host): as SET_PLAYER_VISIBLE of player 0
void
Step_hide(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	bool hidden = atoi(args) != 0;
	FindPlayerPed()->bIsVisible = !hidden;
	CCoop::ScriptHidPlayer(hidden);
	printf("[COOP] test: step hide: %d\n", (int)hidden);
}

// armalarm (host): the nearest car's alarm is armed, as a car generator's parked car can be
void
Step_armalarm(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	CVehicle *best = nil;
	float bd = 1e12f;
	CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
	for(int i = 0; i < vp->GetSize(); i++){
		CVehicle *v = vp->GetSlot(i);
		if(!v || v == FindPlayerVehicle()) continue;
		float d = (v->GetPosition() - me->GetPosition()).MagnitudeSqr();
		if(d < bd){
			bd = d;
			best = v;
		}
	}
	if(best) best->m_nAlarmState = -1;
	printf("[COOP] test: step armalarm: %s\n", best ? "armed" : "no car");
}

// seatfire (host): the driver of the nearest vehicle (a cop put there if it has none) fires an uzi once at the host's player, as a
// drive-by gunner does
void
Step_seatfire(CPed *me, const char *verb, char *args)
{
	if(!isHost) return;
	CVehicle *sv = nil;
	float sd = 1e12f;
	for(int i = 0; i < CPools::GetVehiclePool()->GetSize(); i++){
		CVehicle *v = CPools::GetVehiclePool()->GetSlot(i);
		if(v && v != FindPlayerVehicle() && !(v->pDriver && (v->pDriver->IsPlayer() || CCoop::IsProxy(v->pDriver)))){
			float d = (v->GetPosition() - FindPlayerCoors()).MagnitudeSqr();
			if(d < sd){
				sd = d;
				sv = v;
			}
		}
	}
	if(sv && !sv->pDriver){
		CStreaming::RequestModel(COOP_MODEL_COP, 0);
		CStreaming::LoadAllRequestedModels(false);
		CPed *pp = CPopulation::AddPed(PEDTYPE_COP, COP_STREET, sv->GetPosition() + CVector(2.0f, 0.0f, 1.0f));
		if(pp){
			pp->CharCreatedBy = MISSION_CHAR;
			WarpSeat(pp, sv, 0);
		}
	}
	CPed *g = sv ? sv->pDriver : nil;
	if(g){
		CStreaming::RequestModel(CWeaponInfo::GetWeaponInfo(COOP_WEAPON_UZI)->m_nModelId, 0);
		CStreaming::LoadAllRequestedModels(false);
		if(g->GetWeapon()->m_eWeaponType != COOP_WEAPON_UZI) g->SetCurrentWeapon(TestGiveWeapon(g, COOP_WEAPON_UZI, 500));
		g->m_pPointGunAt = FindPlayerPed();
		g->GetWeapon()->m_eWeaponState = WEAPONSTATE_READY;
		bool f = g->GetWeapon()->Fire(g, nil);
		printf("[COOP] test: step seatfire: ped %d in vehicle %d fired %d\n",
			CPools::GetPedRef(g), CPools::GetVehiclePool()->GetIndex(sv), (int)f);
	}else printf("[COOP] test: step seatfire: no gunner\n");
}

// auto:<modes>[:ms] / auto:off (either side): the objective chaser, a mission played by its radar blips: every ms (2000) this player acts on
// the blip that names the objective (a ped's before a car's before an object's before a coordinate's; of coordinates the largest, then the nearest).
// A red blip (CHANGE_BLIP_COLOUR 0) is an enemy; the rest (yellow by default) are friends, things to fetch, places to go.
// k: a red ped killed (put beside it first); K: any blipped ped killed; g: put beside a friend's blip (to pick it up, to follow it);
// e: into a car with a friendly blip; w: a red car wrecked; W: any blipped car wrecked; c: onto an object or coordinate blip (its car with it);
// x: out of the car when a coordinate blip it stands on still shows. Sprite blips (contacts, shops, the safehouse) are no objective.
// a: armed mission peds with no blip within 40 m shot; f (host): blipped friends and followers proof against everything.
// The guest acts on the blips the host sent (on its own mirrors).
static int autoLast = -1, autoSame;
static bool
AutoHas(char c)
{
	return strchr(autoModes, c) != nil;
}

static bool
AutoBlipped(int32 handle)
{
	for(int i = 0; i < NUMRADARBLIPS; i++){
		sRadarTrace &t = CRadar::ms_RadarTrace[i];
		if(t.m_bInUse && t.m_eBlipType == BLIP_CHAR && t.m_nEntityHandle == handle) return true;
	}
	return false;
}

// the armed mission peds shot and the friends kept alive (modes a and f)
static void
AutoShootArmed(CPed *me)
{
	// a: armed mission peds with no blip within 40 m shot (an ambush, a gang the objective sits in); f: blipped friends and my followers
	// kept alive
	if(isHost && (AutoHas('a') || AutoHas('f'))){
		CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
		int shot = 0;
		for(int i = 0; i < pp->GetSize(); i++){
			CPed *p = pp->GetSlot(i);
			if(!p || p->IsPlayer() || p == proxy || p->CharCreatedBy != MISSION_CHAR || p->DyingOrDead()) continue;
			bool mark = AutoBlipped(pp->GetIndex(p)) || p->m_leader == me;
			if(AutoHas('f') && mark){
				p->bBulletProof = p->bFireProof = p->bExplosionProof = p->bCollisionProof = p->bMeleeProof = true;
				if(p->m_fHealth < 100.0f) p->m_fHealth = 100.0f;
				continue;
			}
			if(!AutoHas('a') || mark || shot >= 4 || p->GetWeapon()->m_eWeaponType == COOP_WEAPON_UNARMED
				|| (p->GetPosition() - me->GetPosition()).Magnitude() > 40.0f)
				continue;
			bool coll = p->bUsesCollision;
			p->bUsesCollision = true;
			for(int j = 0; j < 3 && !p->DyingOrDead(); j++) p->InflictDamage(me, COOP_WEAPON_COLT45, 1000.0f, PEDPIECE_HEAD, 0);
			p->bUsesCollision = coll;
			shot++;
			printf("[COOP] test: auto: armed mission ped %d model %d shot\n", pp->GetIndex(p), p->GetModelIndex());
		}
	}else if(AutoHas('a')){	// the guest: the host's armed mission peds (never granted, listOwner 2) by hit events
		int shot = 0;
		for(int i = 0; i < COOP_MIRROR_PEDS && shot < 4; i++){
			MirrorPed *m = &guest.mirrorPeds[i];
			if(!m->ped || m->ped->DyingOrDead() || m->ped->bInVehicle || m->listOwner != 2 || m->weapon == COOP_WEAPON_UNARMED
				|| AutoBlipped(CPools::GetPedPool()->GetIndex(m->ped)) || (m->ped->GetPosition() - me->GetPosition()).Magnitude() > 40.0f)
				continue;
			QueueHit(m->id, false, COOP_WEAPON_COLT45, 1000.0f, PEDPIECE_HEAD);
			shot++;
			printf("[COOP] test: auto: armed mirror ped %d shot (hit events to the host)\n", m->id);
		}
	}
}

// the blip the chaser acts on this turn (a ped's before a car's before an object's before a coordinate's)
struct AutoTarget {
	int pick, rank;
	float dist;
	CEntity *target;
	bool enemy;
	CVector at;
};

static void
AutoPickBlip(CPed *me, CVehicle *myCar, AutoTarget &tg)
{
	int &pick = tg.pick, &rank = tg.rank;
	float best = 1e30f;
	float &dist = tg.dist;
	CEntity *&target = tg.target;
	bool &enemy = tg.enemy;
	CVector &at = tg.at;
	pick = -1;
	rank = 9;
	dist = 0.0f;
	target = nil;
	enemy = false;
	for(int i = 0; i < NUMRADARBLIPS; i++){
		sRadarTrace &t = CRadar::ms_RadarTrace[i];
		if(!t.m_bInUse || t.m_eBlipDisplay == BLIP_DISPLAY_NEITHER || t.m_eRadarSprite != COOP_RADAR_SPRITE_NONE) continue;
		CEntity *e = nil;
		if(CoopMultiPlayerBlip(i)) continue;	// another guest of a game for four
		bool red = t.m_nColor == COOP_RADAR_TRACE_RED, foe = false;
		int r;
		if(t.m_eBlipType == BLIP_CHAR){
			CPed *p = CPools::GetPed(t.m_nEntityHandle);
			if(!p || p == me || p == proxy || p->IsPlayer() || p->DyingOrDead()) continue;
			foe = AutoHas('K') || red && AutoHas('k');
			if(!foe
				&& !(AutoHas('g') && (p->GetPosition() - me->GetPosition()).Magnitude() > 6.0f
					&& !(myCar && p->bInVehicle && p->m_pMyVehicle == myCar)))
				continue;
			r = 0;
			e = p;
		}else if(t.m_eBlipType == BLIP_CAR){
			CVehicle *v = CPools::GetVehicle(t.m_nEntityHandle);
			if(!v || v == myCar || v->GetStatus() == STATUS_WRECKED) continue;
			foe = AutoHas('W') || red && AutoHas('w');
			if(!foe && !AutoHas('e')) continue;
			r = 1;
			e = v;
		}else if(t.m_eBlipType == BLIP_OBJECT){
			CObject *o = CPools::GetObject(t.m_nEntityHandle);
			if(!o || !AutoHas('c')) continue;
			r = 2;
			e = o;
		}else if(t.m_eBlipType == BLIP_COORD){
			if(!AutoHas('c')) continue;
			r = 3;
		}else continue;
		CVector pos = e ? e->GetPosition() : t.m_vecPos;
		float d = (pos - me->GetPosition()).Magnitude2D();
		float score = r*1e9f - (r == 3 ? t.m_wScale*1e7f : 0.0f) + d;
		if(score < best){
			best = score;
			pick = i;
			rank = r;
			target = e;
			at = pos;
			dist = d;
			enemy = foe;
		}
	}
}

// what the chaser does at the picked blip: a step of the same verbs a test's COOP_STEPS would run
static void
AutoActOn(CPed *me, CVehicle *myCar, const AutoTarget &tg)
{
	int pick = tg.pick, rank = tg.rank;
	float dist = tg.dist;
	CEntity *target = tg.target;
	bool enemy = tg.enemy;
	CVector at = tg.at;
	char a[64];
	sRadarTrace &t = CRadar::ms_RadarTrace[pick];
	printf("[COOP] test: auto: blip %d type %d colour %u%s at %.1f %.1f %.1f, %.0f m (%d times)\n",
		pick, t.m_eBlipType, (unsigned)t.m_nColor, enemy ? " (enemy)" : "", at.x, at.y, at.z, dist, autoSame);
	// into another car: out of this one first
	if(rank == 1 && !enemy && myCar){
		a[0] = 0;
		RunStep("exit", a);
		return;
	}
	// on foot beside a coordinate blip for three turns: onto it (CNT_1's on-foot locate is half a metre wide and the car the chaser came in
	// stands on it)
	bool far = rank == 0 ? dist > (enemy ? 8.0f : 5.0f) : rank == 1 ? dist > 6.0f
		: dist > (rank == 3 && !myCar && autoSame >= 3 ? 0.3f : 4.0f);
	if(far){
		snprintf(a, sizeof(a), "%.2f,%.2f,%.2f", at.x + (rank <= 1 ? 3.5f : 0.0f), at.y, rank >= 2 && at.z < -50.0f ? -100.0f : at.z);
		RunStep("tp", a);
		if(rank >= 2 || rank == 0 && !enemy) return;	// a ped or car target is acted on now: a moving one is gone by the next turn
	}
	if(rank == 0 && enemy){
		snprintf(a, sizeof(a), "1:m=%d", target->GetModelIndex());
		RunStep("kill", a);
	}
	else if(rank == 1 && enemy){
		CVehicle *v = (CVehicle*)target;
		if(isHost){
			v->BlowUpCar(me);
			printf("[COOP] test: auto: vehicle %d blown up\n", CPools::GetVehiclePool()->GetIndex(v));
		}
		else for(int k = 0; k < COOP_MIRROR_VEHS; k++) if(guest.mirrorVehs[k].veh == v){
			QueueHit(guest.mirrorVehs[k].id, true, COOP_WEAPON_RAMMEDBYCAR, 5000.0f, 0);
			printf("[COOP] test: auto: mirror vehicle %d hit for 5000\n", guest.mirrorVehs[k].id);
		}
	}
	else if(rank == 1){
		snprintf(a, sizeof(a), "0");
		RunStep("enter", a);
	}
	else if(rank >= 2 && AutoHas('x') && myCar && autoSame >= 2){
		a[0] = 0;
		RunStep("exit", a);
	}
}

void
AutoPlay(void)
{
	if(!autoModes[0] || (int32)(NowMs() - autoNext) < 0) return;
	autoNext = NowMs() + autoPeriod;
	CPed *me = FindPlayerPed();
	if(!me || me->DyingOrDead() || CCutsceneMgr::IsRunning() || TheCamera.m_WideScreenOn) return;
	CVehicle *myCar = FindPlayerVehicle();
	AutoShootArmed(me);
	AutoTarget tg;
	AutoPickBlip(me, myCar, tg);
	if(tg.pick < 0) return;
	if(tg.pick == autoLast) autoSame++; else {
		autoLast = tg.pick;
		autoSame = 0;
	}
	AutoActOn(me, myCar, tg);
}

// "?cut=NAME": that cutscene has been played since the step before and the picture is back, or no cutscene has run for COOP_CUT_WAIT ms (it
// never came: said in the log, and the steps go on)
#define COOP_CUT_WAIT 20000
static char cutPlayed[128];	// the cutscenes ended since the last step, " NAME NAME"
static uint32 cutLastMs;	// when one last ran

static void
WatchCuts(void)
{
	static char now[16];
	if(CCutsceneMgr::IsRunning()){
		cutLastMs = NowMs();
		snprintf(now, sizeof(now), "%.8s", CCutsceneMgr::ms_cutsceneName);
		for(char *c = now; *c; c++) *c = toupper(*c);
	}else if(now[0]){
		size_t n = strlen(cutPlayed);
		snprintf(cutPlayed + n, sizeof(cutPlayed) - n, " %s ", now);
		now[0] = '\0';
	}
}

static bool
CutDone(const char *name)
{
	char want[16];
	snprintf(want, sizeof(want), " %.8s ", name);
	uint32 since = cutLastMs && (int32)(cutLastMs - lastStepMs) > 0 ? cutLastMs : lastStepMs;
	bool played = strstr(cutPlayed, want) != nil, late = (int32)(NowMs() - since) > COOP_CUT_WAIT;
	if(CCutsceneMgr::IsRunning() || (!late && !(played && (int32)(NowMs() - since) > 1500 && TheCamera.GetScreenFadeStatus() == FADE_0))) return false;
	printf("[COOP] test: cutscene %s %s\n", name, played ? "played" : "NEVER CAME");
	cutPlayed[0] = '\0';
	return true;
}

void
Steps(void)
{
	WatchCuts();
	GameTestWatch();
	AutoPlay();
	const char *s = getenv("COOP_STEPS");
	if(!s || !FindPlayerPed() || !readyMs) return;
	if(retryUntil && (int32)(NowMs() - retryAt) >= 0){
		uint32 until = retryUntil;
		char v[16], a[64];
		snprintf(v, sizeof(v), "%s", retryVerb);
		snprintf(a, sizeof(a), "%s", retryArgs);
		retryAt = NowMs() + 300;
		if((int32)(NowMs() - until) >= 0){
			retryUntil = 0;
			printf("[COOP] test: step %s gave up\n", v);
		}
		else {
			retryUntil = 0;
			RunStep(v, a);
			if(retryUntil) retryUntil = until;
		}
	}
	char step[160];
	int k = 0;
	for(const char *p = s; *p; k++){
		const char *e = strchr(p, ';');
		size_t n = e ? (size_t)(e - p) : strlen(p);
		if(n >= sizeof(step)) n = sizeof(step) - 1;
		memcpy(step, p, n);
		step[n] = '\0';
		p += n + (e ? 1 : 0);
		if(k < stepsDone) continue;
		char *verb = strchr(step, ':');
		if(!verb){
			stepsDone++;
			continue;
		}
		*verb++ = '\0';
		char *args = strchr(verb, ':');
		if(args) *args++ = '\0'; else args = step + n;
		// when&$n<v (host): the step runs only while script global $n is below v, else it is skipped at once, its wait not waited (wave
		// kills that must spare a later target: 70 skipped rounds let COL_3's thief get away)
		int guardN = 0, guardV = 0;
		if(char *g = strstr(step, "&$")){
			*g = '\0';
			sscanf(g + 2, "%d<%d", &guardN, &guardV);
		}
		// when&@off (host): the step is skipped once the mission script is at offset off or past it, or gone (shots at a wave until the
		// script moves on to its end)
		int guardIp = 0;
		if(char *g = strstr(step, "&@")){
			*g = '\0';
			guardIp = atoi(g + 2);
		}
		bool due;
		if(!strcmp(step, "@cue")){	// @cue:n:verb[:args] (guest): after the host's cue:n
			int cue = atoi(verb);
			verb = args;
			args = strchr(verb, ':');
			if(args) *args++ = '\0'; else args = verb + strlen(verb);
			due = !isHost && haveRemote && remote.pad5[0] >= cue;
		}
		// the script sits at a WAIT: give the loop's WAIT offset (a GOSUB to the end of the script would pass a plain >=)
		else if(step[0] == '@'){
			CRunningScript *m = MissionScript();
			int ip = m ? (int)(m->m_nIp - SIZE_MAIN_SCRIPT) : -1;
			due = m && ip >= atoi(step + 1) && ip < atoi(step + 1) + 1500;
		}
		// $n>=v (host): script global $n has reached v (a counter the mission keeps: cars arrived, kills)
		else if(step[0] == '$'){
			int gn = 0, gv = 0;
			due = isHost && sscanf(step + 1, "%d>=%d", &gn, &gv) == 2 && gn > 0 && gn*4 < CTheScripts::GetSizeOfVariableSpace()
				&& *CTheScripts::GetPointerToScriptVariable(gn*4) >= gv;
		}
		// ?ctl: the player can play (no cutscene, fade, widescreen or script hold): instead of a fixed wait after a launch
		else if(!strcmp(step, "?ctl"))
			due = !CCutsceneMgr::IsRunning() && TheCamera.GetScreenFadeStatus() == FADE_0 && !CPad::GetPad(0)->ArePlayerControlsDisabled()
				&& !TheCamera.m_WideScreenOn;
		else if(!strncmp(step, "?cut=", 5)) due = CutDone(step + 5);
		// ?blip: a blip other than the other player's is on the radar (the mission's first objective is up)
		else if(!strcmp(step, "?blip")){
			due = false;
			for(int i = 0; i < NUMRADARBLIPS && !due; i++)
				due = CRadar::ms_RadarTrace[i].m_bInUse && CRadar::ms_RadarTrace[i].m_eBlipType != BLIP_NONE
					&& (friendBlip < 0 || i != CRadar::GetActualBlipArrayIndex(friendBlip));
		}
		else if(step[0] == '~') due = (!lastStepMs || (int32)(NowMs() - lastStepMs) >= atoi(step + 1));
		else due = readyMs && (int32)(NowMs() - readyMs) >= atoi(step[0] == '+' ? step + 1 : step);
		if(guardN > 0 && guardN*4 < CTheScripts::GetSizeOfVariableSpace() && *CTheScripts::GetPointerToScriptVariable(guardN*4) >= guardV){
			stepsDone++;
			lastStepMs = NowMs();
			printf("[COOP] test: step %d (%s) %s skipped: $%d reached %d\n", k, step, verb, guardN, guardV);
			continue;
		}
		if(guardIp > 0 && isHost){
			CRunningScript *m = MissionScript();
			if(!m || (int)(m->m_nIp - SIZE_MAIN_SCRIPT) >= guardIp){
				stepsDone++;
				lastStepMs = NowMs();
				printf("[COOP] test: step %d (%s) %s skipped: the mission script is past %d\n", k, step, verb, guardIp);
				continue;
			}
		}
		if(!due) break;
		stepsDone++;
		uint32 prevStepMs = lastStepMs;
		lastStepMs = NowMs();
		if(!stepRetrying){
			stepFirstMs = lastStepMs;
			printf("[COOP] test: step %d (%s) %s %s at wall %u\n", k, step, verb, args, lastStepMs);
		}
		stepRetry = false;
		stepRetryMs = 8000;
		RunStep(verb, args);
		// not yet: the same step again next frame
		if(stepRetry && (int32)(NowMs() - stepFirstMs) < (int32)stepRetryMs){
			stepsDone--;
			lastStepMs = prevStepMs;
			stepRetrying = true;
			break;
		}
		stepRetrying = false;
	}
}

}	// namespace CoopTest
