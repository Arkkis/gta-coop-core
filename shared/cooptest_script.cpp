// Test hooks about the script: missions, cutscenes, text, blips, the HUD, taxi jobs, garages and the wanted level.
// A test build only (coop_test.h).
#include "coop_internal.h"
#include "coop_multi.h"
#include "coop_test_access.h"
#include "cooptest_internal.h"

namespace CoopTest {

bool
Hook_COOP_STAGELOG(void)
{
	// test only, host: COOP_STAGELOG=n[,n...] prints "stage: $n = v at wall W" whenever a listed script global changes (read each frame),
	// so a mission's stages come from the log; "w" in the list is the host's wanted level ("stage: wanted = v")
	static int ids[32], last[32], n;
	static bool init;
	if(!isHost) return false;
	if(!init){
		init = true;
		for(const char *g = getenv("COOP_STAGELOG"); g && *g && n < 32; ){
			ids[n] = *g == 'w' ? -1 : atoi(g);
			last[n] = 0x7fffffff;
			if(ids[n]) n++;
			while(*g && *g != ',') g++;
			if(*g == ',') g++;
		}
	}
	for(int i = 0; i < n; i++){
		if(ids[i] < 0){
			CPlayerPed *p = FindPlayerPed();
			int v = p && p->m_pWanted ? p->m_pWanted->GetWantedLevel() : 0;
			if(v != last[i]){
				last[i] = v;
				printf("[COOP] stage: wanted = %d at wall %u\n", v, (unsigned)NowMs());
			}
			continue;
		}
		if(ids[i]*4 >= CTheScripts::GetSizeOfVariableSpace()) continue;
		int v = *(int32*)CTheScripts::GetPointerToScriptVariable(ids[i]*4);
		if(v != last[i]){
			last[i] = v;
			printf("[COOP] stage: $%d = %d at wall %u\n", ids[i], v, (unsigned)NowMs());
		}
	}
	return false;
}

bool
Hook_COOP_SKIPINTRO(void)
{
	// COOP_KEEPCUTS: hand sessions skip the intro only, mission cutscenes play
	// test only: this game's own cutscenes, never one replayed from the host (> not >=: frames was counted after this once)
	if(getenv("COOP_SKIPINTRO") && !guest.guestActive && !(isHost && getenv("COOP_TESTCUT") && frames > EnvFrame("COOP_TESTCUT"))
		&& !(getenv("COOP_KEEPCUTS") && readyMs)){
		static bool wasRunning, skipped;
		if(CCutsceneMgr::IsRunning()){
			// once per cutscene, with its flyby camera up, as the skip key does: called every frame it would set the clock to the finish time
			// of a camera no longer in flyby mode, 0, and a script waiting for its own clock would never end
			if(!skipped && TheCamera.Cams[TheCamera.ActiveCam].Mode == CCam::MODE_FLYBY){
				CCutsceneMgr::FinishCutscene();
				skipped = true;
			}
			wasRunning = true;
			introSkipped = true;
		}else if(wasRunning){
			wasRunning = false;
			skipped = false;
			TheCamera.RestoreWithJumpCut();
		}
	}
	return false;
}

bool
Hook_COOP_KILLHOST(void)
{
	// test only: the host shot dead (its wasted fade stays on its own screen)
	if(getenv("COOP_KILLHOST") && TestHost() && FindPlayerPed() && frames == EnvFrame("COOP_KILLHOST")){
		CPlayerPed *me = FindPlayerPed();
		me->m_bCanBeDamaged = true;
		me->bBulletProof = false;
		if(me->bInVehicle) me->SetDead();
		else me->InflictDamage(nil, COOP_WEAPON_COLT45, 1000.0f, PEDPIECE_TORSO, 0);
		printf("[COOP] test: host shot dead, state %d\n", me->m_nPedState);
	}
	return false;
}

bool
Hook_COOP_SKIPINTRO_FREECONTROL(void)
{
	// test only: the skipped intro's SET_PLAYER_CONTROL 0 never gets its 1. Only while the intro script runs: every frame it would cancel each
	// mission's hold too, and the guest would drive on through scripted scenes
	if(getenv("COOP_SKIPINTRO") && isHost && !getenv("COOP_TESTLOCK"))
		for(CRunningScript *s = CTheScripts::pActiveScripts; s; s = s->GetNext())
			if(s->m_nIp >= SIZE_MAIN_SCRIPT && !strncmp(s->m_abScriptName, COOP_INTRO_SCRIPT, 8)) CCoop::scriptHoldsPlayer = false;
	return false;
}

bool
Hook_AuditCutsceneStartEnd(void)
{
	{
		static bool wasRun;
		if(CCutsceneMgr::IsRunning() != wasRun){
			wasRun = CCutsceneMgr::IsRunning();
			if(coopAudit)
				printf("[COOP] cutscene %s %s at wall %u ms\n", CCutsceneMgr::GetCutsceneName(), wasRun ? "started" : "ended", NowMs());
		}
	}
	return false;
}

bool
Hook_AuditCutsceneObjects(void)
{
	if(coopAudit && CCutsceneMgr::IsRunning()){	// test only: what the cutscene looks like on this side
		static uint32 lastCO;
		if(CoopEvery(lastCO, 2000)){
			int vis = 0, n = CCutsceneMgr::GetNumCutsceneObjs();
			for(int i = 0; i < n; i++){
				CCutsceneObject *o = CCutsceneMgr::GetCutsceneObject(i);
				if(o && o->m_rwObject && o->bIsVisible) vis++;
			}
			CVector cp = TheCamera.GetPosition();
			int nearCars = 0, nearPeds = 0;
			{
				CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
				for(int i = 0; i < vp->GetSize(); i++){
					CVehicle *v = vp->GetSlot(i);
					if(v && (v->GetPosition() - cp).Magnitude2D() < 160.0f) nearCars++;
				}
				CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
				for(int i = 0; i < pp->GetSize(); i++){
					CPed *q = pp->GetSlot(i);
					if(q && !q->IsPlayer() && (q->GetPosition() - cp).Magnitude2D() < 160.0f) nearPeds++;
				}
			}
			int occ = 0;
			{
				CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
				for(int i = 0; i < vp->GetSize(); i++){
					CVehicle *v = vp->GetSlot(i);
					if(v && (v->GetPosition() - cp).Magnitude2D() < 160.0f) occ += (v->pDriver != nil) + (v->m_nNumPassengers);
				}
			}
			printf("[COOP] %s cutscene: %d cars (%d occupants) and %d peds within 160 m of the camera\n",
				isHost ? "host" : guest.guestActive ? "guest" : "solo", nearCars, occ, nearPeds);
			printf("[COOP] %s cutscene: %d objects, %d with model, camera %.0f %.0f %.0f, player %.0f %.0f, level %d collision %d\n",
				isHost ? "host" : guest.guestActive ? "guest" : "solo", n, vis, cp.x, cp.y, cp.z, FindPlayerCoors().x, FindPlayerCoors().y,
				(int)CGame::currLevel, (int)CCollision::ms_collisionInMemory);
			for(int i = 0; i < n && i < 12; i++){
				CCutsceneObject *o = CCutsceneMgr::GetCutsceneObject(i);
				if(o)
					printf("[COOP]   obj %d model %d (%s) at %.0f %.0f %.0f rw %d vis %d anim %d\n",
						i, o->GetModelIndex(), CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName(), o->GetPosition().x,
						o->GetPosition().y, o->GetPosition().z, o->m_rwObject != nil, (int)o->bIsVisible,
						o->m_rwObject && RwObjectGetType(o->m_rwObject) == rpCLUMP
							&& RpAnimBlendClumpGetFirstAssociation((RpClump*)o->m_rwObject) != nil);
			}
		}
	}
	return false;
}

bool
Hook_COOP_SETWANTED(void)
{
	// test only
	if(getenv("COOP_SETWANTED") && frames == (getenv("COOP_SETWANTED_AT") ? EnvFrame("COOP_SETWANTED_AT") : 700) && isHost
		&& FindPlayerPed()){
		FindPlayerPed()->SetWantedLevel(atoi(getenv("COOP_SETWANTED")));
		printf("[COOP] test: host wanted %d\n", atoi(getenv("COOP_SETWANTED")));
	}
	return false;
}

bool
Hook_COOP_CAMAT(void)
{
	// test only: COOP_CAMAT=x,y,z,tx,ty,tz fixed camera from COOP_CAMAT_AT (a frame grab of one spot from both sides)
	if(getenv("COOP_CAMAT") && frames >= EnvFrame("COOP_CAMAT_AT")){
		float c[6];
		if(sscanf(getenv("COOP_CAMAT"), "%f,%f,%f,%f,%f,%f", &c[0], &c[1], &c[2], &c[3], &c[4], &c[5]) == 6){
			TheCamera.SetCamPositionForFixedMode(WireVec(c), CVector(0.0f, 0.0f, 0.0f));
			TheCamera.TakeControlNoEntity(CVector(c[3], c[4], c[5]), JUMP_CUT, CAMCONTROL_SCRIPT);
		}
	}
	return false;
}

bool
Hook_COOP_CAMSIDE(void)
{
	// test only: camera beside the car the local player sits in
	if(getenv("COOP_CAMSIDE") && frames >= EnvFrame("COOP_CAMSIDE") && FindPlayerVehicle()){
		CVehicle *cv = FindPlayerVehicle();
		CVector cp = cv->GetPosition();
		TheCamera.SetCamPositionForFixedMode(cp + cv->GetRight()*4.2f + CVector(0.0f, 0.0f, 1.3f), CVector(0.0f, 0.0f, 0.0f));
		TheCamera.TakeControlNoEntity(cp + CVector(0.0f, 0.0f, 0.7f), JUMP_CUT, CAMCONTROL_SCRIPT);
	}
	return false;
}

bool
Hook_COOP_MISSIONKEY(void)
{
	// test only: the side-mission key held 6 frames (the script launches on its release)
	if(getenv("COOP_MISSIONKEY") && frames >= EnvFrame("COOP_MISSIONKEY") && frames < EnvFrame("COOP_MISSIONKEY") + 6
		&& (isHost || guest.guestActive))
		CPad::GetPad(0)->NewState.RightShock = 255;
	return false;
}

bool
Hook_COOP_TAXIFETCH(void)
{
	// test only: the guest's taxi is put beside the customer its radar shows (once a customer), and the blips are listed each 2 s
	if(getenv("COOP_TAXIFETCH") && !isHost && guest.guestActive && frames >= EnvFrame("COOP_TAXIFETCH") && FindPlayerVehicle()){
		static bool fetched;
		static uint32 listed;
		static int oldCoord[NUMRADARBLIPS];
		for(int i = 0; i < NUMRADARBLIPS && !fetched; i++){
			sRadarTrace &t = CRadar::ms_RadarTrace[i];
			if(!t.m_bInUse || t.m_eBlipType != BLIP_CHAR) continue;
			CPed *c = CPools::GetPed(t.m_nEntityHandle);
			if(!c) continue;
			CVehicle *v = FindPlayerVehicle();
			v->Teleport(TaxiSpotBeside(c, 0));
			v->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			// VC keeps standing coord blips: the destination is a new one
			fetched = true;
			for(int j = 0; j < NUMRADARBLIPS; j++)
				if(CRadar::ms_RadarTrace[j].m_bInUse && CRadar::ms_RadarTrace[j].m_eBlipType == BLIP_COORD)
					oldCoord[j] = CRadar::ms_RadarTrace[j].m_BlipIndex;
			printf("[COOP] test: my taxi put beside the customer at %.0f %.0f\n", c->GetPosition().x, c->GetPosition().y);
		}
		static bool atDest;
		// the destination shows up once the fare sits in: 15 m short of it, facing it
		for(int i = 0; i < NUMRADARBLIPS && fetched && !atDest && FindPlayerVehicle()->m_nNumPassengers > 0; i++){
			sRadarTrace &t = CRadar::ms_RadarTrace[i];
			if(!t.m_bInUse || t.m_eBlipType != BLIP_COORD || (oldCoord[i] && oldCoord[i] == t.m_BlipIndex)) continue;
			CVehicle *v = FindPlayerVehicle();
			CVector d = t.m_vecPos - v->GetPosition();
			d.z = 0.0f;
			d.Normalise();
			CVector at = t.m_vecPos - d*15.0f;
			at.z = CWorld::FindGroundZForCoord(at.x, at.y) + 1.0f;
			v->Teleport(at);
			v->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			v->SetHeading(CGeneral::GetATanOfXY(d.x, d.y) - HALFPI);
			atDest = true;
			printf("[COOP] test: my taxi put 15 m short of the destination at %.0f %.0f\n", t.m_vecPos.x, t.m_vecPos.y);
		}
		static int destFrames;
		// 3 s later: what the guest sees there
		if(atDest && getenv("COOP_SHOT") && ++destFrames == 90){
			char path[512];
			snprintf(path, sizeof(path), "%s.0.ppm", getenv("COOP_SHOT"));
			DumpFrame(path);
			printf("[COOP] test: taxi destination shot\n");
			for(int m = 0; m < NUM3DMARKERS; m++){
				C3dMarker &mk = C3dMarkers::m_aMarkerArray[m];
				if(mk.m_bIsUsed)
					printf("[COOP] test: 3d marker %d type %d at %.0f %.0f %.0f\n",
						m, mk.m_nType, mk.m_Matrix.GetPosition().x, mk.m_Matrix.GetPosition().y, mk.m_Matrix.GetPosition().z);
			}
			for(int d = 0; d < numDrawGuest; d++)
				printf("[COOP] test: script draw %d type %d at %.0f %.0f %.0f size %.1f\n",
					d, drawGuest[d].type, drawGuest[d].x, drawGuest[d].y, drawGuest[d].z, drawGuest[d].size);
		}
		if(fetched && CoopEvery(listed, 2000)){
			for(int i = 0; i < NUMRADARBLIPS; i++){
				sRadarTrace &t = CRadar::ms_RadarTrace[i];
				if(t.m_bInUse)
					printf("[COOP] test: taxi blip %d type %d display %d at %.0f %.0f\n",
						i, t.m_eBlipType, t.m_eBlipDisplay, t.m_vec2DPos.x, t.m_vec2DPos.y);
			}
		}
	}
	return false;
}

bool
Hook_COOP_DAMAGEABLE(void)
{
	// test only: the skipped prologue leaves the player safe and proof against everything (as GuestEnter clears them for the guest;
	// bExplosionProof kept a guest blast off the host) (MakePlayerSafe)
	if(getenv("COOP_DAMAGEABLE") && FindPlayerPed()){
		CPlayerPed *me = FindPlayerPed();
		me->m_bCanBeDamaged = true;
		me->bOnlyDamagedByPlayer = false;
		me->bBulletProof = me->bMeleeProof = me->bExplosionProof = me->bFireProof = me->bCollisionProof = false;
	}
	return false;
}

bool
Hook_COOP_MENUMISSION(void)
{
	// test only: COOP_MENUMISSION=pick@when does what the CO-OP page's MISSION row and START MISSION button do (pick 2 = Drive Misty For
	// Me)
	{
		const char *mm = getenv("COOP_MENUMISSION");
		char when[16] = "";
		int pick = 0;
		static bool done;
		if(mm && !done && sscanf(mm, "%d@%15s", &pick, when) == 2 && frames == TestFrame("COOP_MENUMISSION", when)){
			done = true;
			CCoop::missionPick = pick;
			// the button also closes the menu: it is not open here (opening and closing it in one frame left it open)
			CCoop::StartMission(FIRST_STORY_MISSION + CCoop::missionPick);
			printf("[COOP] test: menu mission %d (%s) picked\n", pick, CCoop::missionKeys[pick]);
		}
	}
	return false;
}

bool
Hook_COOP_SCMVARS(void)
{
	if(TestHost() && frames == 10)	// test only: COOP_SCMVARS=n=v,... sets those script globals on the host (the checklist's flags)
		for(const char *s = getenv("COOP_SCMVARS"); s && *s; ){
			int n, v, len = 0;
			if(sscanf(s, "%d=%d%n", &n, &v, &len) < 2) break;
			*(int32*)&CTheScripts::ScriptSpace[n*4] = v;
			s += len;
			if(*s == ',') s++;
		}
	return false;
}

bool
Hook_COOP_CHECKLIST(void)
{
	// test only: the 100% checklist page's rows, as drawn
	if(!strcmp(getenv("COOP_MENUCOOP"), "checklist") && FrontEndMenuManager.m_bMenuActive && frames % 30 == 0)
		for(int i = 0, d, t; i < CCoop::ChecklistRows(); i++){
			const char *n = CCoop::ChecklistRow(i, &d, &t);
			printf("[COOP] test: checklist %s %d/%d\n", n, d, t);
		}
	return false;
}

bool
Hook_COOP_MISSIONSPASSED(void)
{
	// test only: the story that far (after the first mission the guest respawns at hospitals and police stations)
	if(getenv("COOP_MISSIONSPASSED") && TestHost() && frames == 10)
	{	CStats::MissionsPassed = atoi(getenv("COOP_MISSIONSPASSED"));
		// as a real game past its first mission has: the mission retry prompt is offered from then on
		if(CStats::MissionsPassed > 0) strcpy(CStats::LastMissionPassedName, "LM1");
	}
	return false;
}

bool
Hook_COOP_DROPMISSION(void)
{
	// hand sessions (tools/coop-handtest.sh): the named mission script is dropped once it runs (side missions can start), the host then
	// goes to COOP_DROPTP=x,y,z
	if(const char *dm = localSettled && !guest.guestActive ? getenv("COOP_DROPMISSION") : nil){
		// (the intro's own ending must run first: dropped halfway it left world processing off, the red tint and the controls locked)
		static bool dropped;
		CRunningScript *m = MissionScript();
		float x, y, z;
		if(!dropped && m && m->m_nIp >= SIZE_MAIN_SCRIPT && !strncmp(m->m_abScriptName, dm, 8) && !CCutsceneMgr::IsRunning()){
			dropped = true;
			LaunchMissionScript(-1);
			GameDropMissionCleanup();
			float hd = 0.0f;
			// x,y,z[,heading deg]
			if(getenv("COOP_DROPTP") && sscanf(getenv("COOP_DROPTP"), "%f,%f,%f,%f", &x, &y, &z, &hd) >= 3 && FindPlayerPed()){
				FindPlayerPed()->Teleport(CVector(x, y, z));
				FindPlayerPed()->SetHeading(DEGTORAD(hd));
				TheCamera.SetCameraDirectlyBehindForFollowPed_CamOnAString();
			}
			printf("[COOP] test: mission %s dropped for the hand session\n", dm);
		}
		// COOP_SPAWNLIST="model@x,y,heading;...": after the drop, each car parked once there is ground under it (other islands' too)
		static uint32 parked;
		const char *sl = getenv("COOP_SPAWNLIST");
		for(int k = 0; dropped && sl && *sl && k < 32; k++){
			char name[24];
			float px, py, ph;
			int used = 0;
			if(sscanf(sl, " %23[^@]@%f,%f,%f%n", name, &px, &py, &ph, &used) != 4) break;
			sl += used;
			if(*sl == ';') sl++;
			int mi;
			bool ground = false;
			if(parked & (1u << k) || !CModelInfo::GetModelInfo(name, &mi)) continue;
			float gz = CWorld::FindGroundZFor3DCoord(px, py, 200.0f, &ground);
			if(!ground) continue;
			parked |= 1u << k;
			CStreaming::RequestModel(mi, 0);
			CStreaming::LoadAllRequestedModels(false);
			CVehicle *car = GameNewVehicle(mi, MISSION_VEHICLE);
			car->SetHeading(DEGTORAD(ph));
			// a spot with a wall or another car in the car's footprint blew the cars up in a chain: look outward for a clear one (three
			// spheres along the car, buildings, objects, vehicles, peds)
			{
				float hr = DEGTORAD(ph), fx = -sinf(hr), fy = cosf(hr);
				auto clear = [&](float x, float y, float z){
					// rotors reach 6 m round it: the helicopter needs open air, not a car's footprint
					bool heli = ((CVehicleModelInfo*)CModelInfo::GetModelInfo(mi))->m_vehicleType == VEHICLE_TYPE_HELI
						|| !strcmp(name, "sparrow");
					for(float d = heli ? -4.0f : -1.9f; d < (heli ? 4.1f : 2.0f); d += heli ? 4.0f : 1.9f)
						if(CWorld::TestSphereAgainstWorld(CVector(x + fx*d, y + fy*d, z + (heli ? 11.0f : 1.7f)), heli ? 9.0f : 1.3f, nil,
							true, !heli, !heli, true, true, false))
							return false;
					// and 12 m of clear line in 16 directions at two heights (the sphere test misses some walls)
					if(heli) for(int k = 0; k < 16; k++){
						float an = k*(2*3.14159265f/16);
						for(float h = 2.0f; h < 14.0f; h += 4.0f)
							if(!CWorld::GetIsLineOfSightClear(CVector(x, y, z + h), CVector(x + 12.0f*cosf(an), y + 12.0f*sinf(an), z + h),
								true, false, false, true, true, false))
								return false;
					}
					return true;
				};
				if(!clear(px, py, gz)){
					bool found = false;
					for(float r = 3.0f; r <= 160.0f && !found; r += 3.0f)
						for(int a = 0; a < 12 && !found; a++){
							float cx = px + r*cosf(a*M_PI/6), cy = py + r*sinf(a*M_PI/6);
							bool g2 = false;
							float z2 = CWorld::FindGroundZFor3DCoord(cx, cy, gz + 3.0f, &g2);
							if(g2 && fabsf(z2 - gz) < 1.5f && clear(cx, cy, z2)){
								printf("[COOP] test: %s spot %.0f %.0f blocked, parked at %.0f %.0f instead\n", name, px, py, cx, cy);
								px = cx;
								py = cy;
								gz = z2;
								found = true;
							}
						}
					if(!found){
						printf("[COOP] test: %s spot %.0f %.0f blocked, no clear spot within 40 m: not parked\n", name, px, py);
						delete car;
						continue;
					}
				}
			}
			if(!strcmp(name, "sparrow")){
				char b[400];
				int n = 0;
				for(int q = 0; q < 16; q++){
					CColPoint cp;
					CEntity *en = nil;
					float an = q*(2*3.14159265f/16), dd = 99;
					for(float hh = 2.0f; hh < 14.0f; hh += 4.0f)
						if(CWorld::ProcessLineOfSight(CVector(px, py, gz + hh), CVector(px + 40*cosf(an), py + 40*sinf(an), gz + hh), cp,
							en, true, true, false, true, true, false)){
						float d = (cp.point - CVector(px, py, gz + hh)).Magnitude2D();
						if(d < dd) dd = d;
					}
					n += snprintf(b + n, sizeof b - n, "%.0f ", dd);
				}
				printf("[COOP] test: %s free distance per 22.5 degrees: %s\n", name, b);
			}
			car->SetPosition(CVector(px, py, gz + car->GetDistanceFromCentreOfMassToBaseOfModel()));
			car->SetStatus(STATUS_ABANDONED);
			car->bIsLocked = true;
			car->m_nDoorLock = CARLOCK_UNLOCKED;
			CWorld::Add(car);
			printf("[COOP] test: %s parked at %.0f %.0f %.1f\n", name, px, py, gz);
		}
	}
	return false;
}

bool
Hook_COOP_TAXISURVEY(void)
{
	// test only: road nodes, districts and landmarks to a file (choosing taxi destinations; COOP_TAXISURVEY_OUT: its name, taxisurvey.txt)
	if(getenv("COOP_TAXISURVEY") && isHost && frames == EnvFrame("COOP_TAXISURVEY")){
		FILE *f = fopen(getenv("COOP_TAXISURVEY_OUT") ? getenv("COOP_TAXISURVEY_OUT") : "taxisurvey.txt", "w");
		auto zoneOf = [](CVector p, char *lab,
			char *txt){ CZone *z = COOP_ZONE_AT(p); strcpy(lab,
				z ? z->name
					: "-"); txt[0] = 0; if(z){ wchar *w = TheText.Get(z->name); int k = 0; for(; w && w[k]
						&& k < 63; k++) txt[k] = (char)w[k]; txt[k] = 0; } for(char *c = txt; *c; c++) if(*c == ' ') *c = '_'; };
		char lab[16], txt[64];
		for(int i = 0; f && i < ThePaths.m_numPathNodes; i++){
			CPathNode &n = ThePaths.m_pathNodes[i];
			CVector npos = n.GetPosition();
			zoneOf(npos, lab, txt);
			fprintf(f, "NODE %d %d %.1f %.1f %.1f %d %s %s", i, i < ThePaths.m_numCarPathNodes ? 1 : 0, n.GetX(), n.GetY(), n.GetZ(),
				CTheZones::GetLevelFromPosition(&npos), lab, txt);
			for(int k = 0; k < n.numLinks; k++) fprintf(f, " %d", ThePaths.ConnectedNode(n.firstLink + k));
			fprintf(f, "\n");
		}
		for(int i = 0; f && i < CRestart::NumberOfHospitalRestarts; i++){
			zoneOf(CRestart::HospitalRestartPoints[i], lab, txt);
			fprintf(f, "MARK hospital %.1f %.1f %.1f %s %s\n", CRestart::HospitalRestartPoints[i].x, CRestart::HospitalRestartPoints[i].y,
				CRestart::HospitalRestartPoints[i].z, lab, txt);
		}
		for(int i = 0; f && i < CRestart::NumberOfPoliceRestarts; i++){
			zoneOf(CRestart::PoliceRestartPoints[i], lab, txt);
			fprintf(f, "MARK police %.1f %.1f %.1f %s %s\n", CRestart::PoliceRestartPoints[i].x, CRestart::PoliceRestartPoints[i].y,
				CRestart::PoliceRestartPoints[i].z, lab, txt);
		}
		for(int i = 0; f && i < (int)CGarages::NumGarages; i++){
			CGarage &g = CGarages::aGarages[i];
			CVector c((COOP_GARAGE_MINX(g) + COOP_GARAGE_MAXX(g))/2, (COOP_GARAGE_MINY(g) + COOP_GARAGE_MAXY(g))/2, COOP_GARAGE_MINZ(g));
			zoneOf(c, lab, txt);
			fprintf(f, "MARK garage%d %.1f %.1f %.1f %s %s\n", g.m_eGarageType, c.x, c.y, c.z, lab, txt);
		}
		for(int i = 0; f && i < NUMPICKUPS; i++){
			CPickup &p = CPickups::aPickUps[i];
			if(p.m_eType == PICKUP_NONE) continue;
			zoneOf(p.m_vecPos, lab, txt);
			fprintf(f, "MARK pickup%d_%d %.1f %.1f %.1f %s %s\n", p.m_eType, p.m_eModelIndex, p.m_vecPos.x, p.m_vecPos.y, p.m_vecPos.z, lab,
				txt);
		}
		for(int i = 0; f && i < gPhoneInfo.m_nMax; i++){
			CVector pp = gPhoneInfo.m_aPhones[i].m_vecPos;
			zoneOf(pp, lab, txt);
			fprintf(f, "MARK phone %.1f %.1f %.1f %s %s\n", pp.x, pp.y, pp.z, lab, txt);
		}
		for(int i = 0; f && i < CPools::GetBuildingPool()->GetSize(); i++){
			CBuilding *b = CPools::GetBuildingPool()->GetSlot(i);
			if(!b) continue;
			CBaseModelInfo *mi = CModelInfo::GetModelInfo(b->GetModelIndex());
			fprintf(f, "BLDG %s %.1f %.1f %.1f %.1f\n", mi ? mi->GetModelName() : "?", b->GetPosition().x, b->GetPosition().y,
				b->GetPosition().z, mi && mi->GetColModel() ? mi->GetColModel()->boundingSphere.radius : 0.0f);
		}
		for(int i = 0; f && i < CPools::GetTreadablePool()->GetSize(); i++){
			CTreadable *b = CPools::GetTreadablePool()->GetSlot(i);
			if(!b) continue;
			CBaseModelInfo *mi = CModelInfo::GetModelInfo(b->GetModelIndex());
			fprintf(f, "TREAD %s %.1f %.1f %.1f\n", mi ? mi->GetModelName() : "?", b->GetPosition().x, b->GetPosition().y,
				b->GetPosition().z);
		}
		// III: FARE1-26; VC: FARE1-15 (beach), MFARE1-2 and WFARE3-15 (mainland)
		for(int i = 1; f && i <= 26*3; i++){
			char key[16];
			sprintf(key, i <= 26 ? "FARE%d" : i <= 52 ? "WFARE%d" : "MFARE%d", (i - 1)%26 + 1);
			wchar *w = TheText.Get(key);
			char a[128];
			int k = 0;
			for(; w && w[k] && k < 127; k++) a[k] = (char)w[k];
			a[k] = 0;
			fprintf(f, "TEXT %s %s\n", key, a);
		}
		if(f) fclose(f);
		printf("[COOP] test: taxi survey written\n");
	}
	return false;
}

bool
Hook_COOP_TAXIPROBE(void)
{
	// test only: ground under each candidate taxi destination box (isl|name|zone|x,y,z|hx,hy per line, read from the file COOP_TAXIPROBE_IN):
	// height, cover, flatness, buildings
	if(getenv("COOP_TAXIPROBE") && isHost && frames == EnvFrame("COOP_TAXIPROBE")){
		FILE *f = fopen(getenv("COOP_TAXIPROBE_IN") ? getenv("COOP_TAXIPROBE_IN") : "", "r");
		char line[256];
		int n = 0;
		while(f && fgets(line, sizeof(line), f)){
			char *p = line;
			for(int k = 0; k < 3 && p; k++){
				p = strchr(p, '|');
				if(p) p++;
			}
			float x, y, z, hx, hy;
			if(!p || sscanf(p, "%f,%f,%f|%f,%f", &x, &y, &z, &hx, &hy) != 5) continue;
			GameLoadCollisionAt(x, y);
			bool found;
			float g = CWorld::FindGroundZFor3DCoord(x, y, z + 3.0f, &found);
			float top = CWorld::FindGroundZForCoord(x, y);
			float lo = g, hi = g;
			int bad = 0;
			for(int c = 0; c < 4; c++){
				bool fc;
				float gc = CWorld::FindGroundZFor3DCoord(x + ((c & 1) ? hx : -hx)*0.8f, y + ((c & 2) ? hy : -hy)*0.8f, g + 3.0f, &fc);
				if(!fc) bad++; else {
					lo = Min(lo, gc);
					hi = Max(hi, gc);
				}
			}
			CEntity *b = CWorld::TestSphereAgainstWorld(CVector(x, y, g + 1.5f), 1.2f, nil, true, false, false, false, false, false);
			printf("[COOP] taxi probe %d: ground %d %.2f, top %.2f, corners %.2f..%.2f (%d without ground), building %s\n",
				n++, found, g, top, lo, hi, bad, b ? CModelInfo::GetModelInfo(b->GetModelIndex())->GetModelName() : "-");
		}
		if(f) fclose(f);
	}
	return false;
}

bool
Hook_COOP_TAXIDELIVER(void)
{
	// test only: the host's taxi job, fare after fare: put beside the customer, then stopped in the middle of the drop-off box, and the
	// drop-off counted
	if(getenv("COOP_TAXIDELIVER") && isHost && frames >= EnvFrame("COOP_TAXIDELIVER") && FindPlayerVehicle() && CCoop::sideMission){
		static int stage;
		static uint32 since;
		static int32 faresAt, lastFare = -1, placedFare = -1;
		static uint32 deliveredAt;
		static CVector home;
		static bool homeSet;
		CVehicle *v = FindPlayerVehicle();
		// the start street: back there after each drop-off (the next fare is searched within 90 m of the driver)
		if(!homeSet){
			home = v->GetPosition();
			homeSet = true;
		}
		auto var = [](int n){ return CTheScripts::GetPointerToScriptVariable(n*4); };
		auto fvar = [&](int n){ float f; memcpy(&f, var(n), 4); return f; };
		// a fare the script changed is followed at once (VC's shift timer runs while the taxi waits)
		if(stage == 0 || (stage == 1 && (!since || (int32)(NowMs() - since) > 20000 || *var(COOP_TAXI_FARE) != placedFare))){
			CPed *c = *var(COOP_TAXI_FARE) >= 0 ? CPools::GetPed(*var(COOP_TAXI_FARE)) : nil;	// the script's fare
			static int tries;
			// the fare just delivered is not the next one while it gets out (VC may choose it again later)
			if(c && !c->bInVehicle && c != proxy && (*var(COOP_TAXI_FARE) != lastFare || (int32)(NowMs() - deliveredAt) > 8000)){
				tries = stage == 1 ? tries + 1 : 0;
				v->Teleport(TaxiSpotBeside(c, tries));
				v->SetMoveSpeed(0.0f, 0.0f, 0.0f);
				v->SetTurnSpeed(0.0f, 0.0f, 0.0f);
				// upright and whole: the test is about the destinations, not the car (one at 244 caught fire and the job ended)
				v->SetHeading(v->GetForward().Heading());
				v->m_fHealth = 1000.0f;
				stage = 1;
				since = NowMs();
				placedFare = *var(COOP_TAXI_FARE);
				printf("[COOP] test: taxi put beside the customer at %.0f %.0f\n", c->GetPosition().x, c->GetPosition().y);
			}
		}else if(stage == 1){
			bool dest = false;
			float area[6];
			CCoop::TaxiDropArea(area);
			float x1 = area[0], y1 = area[1], x2 = area[3], y2 = area[4];
			// the drop-off's blip: a coordinate blip on the area (VC keeps other coordinate blips about)
			for(int i = 0; i < NUMRADARBLIPS; i++)
				if(CRadar::ms_RadarTrace[i].m_bInUse && CRadar::ms_RadarTrace[i].m_eBlipType == BLIP_COORD
					&& (CRadar::ms_RadarTrace[i].m_vecPos - CVector((x1 + x2)/2, (y1 + y2)/2,
						CRadar::ms_RadarTrace[i].m_vecPos.z)).Magnitude2D() < 5.0f)
					dest = true;
			if(dest && (!since || (int32)(NowMs() - since) > 1000)){
				CVector at((x1 + x2)/2, (y1 + y2)/2, 0.0f);
				GameLoadCollisionAt(at.x, at.y);
				bool found;
				at.z = CWorld::FindGroundZFor3DCoord(at.x, at.y, Max(area[2], area[5]), &found) + 1.0f;
				v->Teleport(at);
				v->SetMoveSpeed(0.0f, 0.0f, 0.0f);
				v->SetTurnSpeed(0.0f, 0.0f, 0.0f);
				v->SetHeading(Abs(x2 - x1) > Abs(y2 - y1) ? HALFPI : 0.0f);
				v->m_fHealth = 1000.0f;
				faresAt = *var(COOP_TAXI_FARES);
				stage = 2;
				since = NowMs();
				printf("[COOP] test: taxi put in the drop-off box at %.1f %.1f %.1f (area %.0f %.0f %.1f .. %.0f %.0f %.1f, destination %d)\n",
					at.x, at.y, at.z, x1, y1, area[2], x2, y2, area[5], *var(COOP_TAXI_DRAW));
			}
		}else if(stage == 2){
			if(*var(COOP_TAXI_FARES) != faresAt){
				printf("[COOP] test: fare delivered at destination %d (fares %d)\n", *var(COOP_TAXI_DRAW), *var(COOP_TAXI_FARES));
				stage = 3;
				since = deliveredAt = NowMs();
				lastFare = *var(COOP_TAXI_FARE);
			}
			else if((!since || (int32)(NowMs() - since) > 20000)){
				printf("[COOP] test: no drop-off at destination %d in 20 s\n", *var(COOP_TAXI_DRAW));
				stage = 0;
			}
		}else if(stage == 3 && (!since || (int32)(NowMs() - since) > 4000)){	// the fare has got out: back to the start street
			v->Teleport(home);
			v->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			v->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			stage = 0;
		}
	}
	return false;
}

bool
Hook_COOP_TESTWANTEDSTORE(void)
{
	// test only: what YD1 does around its scene: store, clear, restore (the host at 2 stars, the guest at 4)
	if(getenv("COOP_TESTWANTEDSTORE") && isHost && frames == EnvFrame("COOP_TESTWANTEDSTORE")){
		CPlayerPed *me = FindPlayerPed();
		me->SetWantedLevel(2);
		CCoop::SensorWanted(SENSOR_WANTED_LEVEL, 4);
		int stored = me->m_pWanted->GetWantedLevel();
		CCoop::GuestWantedStored(stored);
		me->SetWantedLevel(0);
		CCoop::ClearGuestWanted();
		me->SetWantedLevel(stored);
		CCoop::SensorWanted(SENSOR_WANTED_LEVEL, CCoop::GuestWantedRestore(stored));
		printf("[COOP] test: after the restore the host has %d, the guest %d\n",
			me->m_pWanted->GetWantedLevel(), host.sensor ? host.sensor->m_pWanted->GetWantedLevel() : -1);
	}
	return false;
}

bool
Hook_COOP_TESTDESTROYPROJ(void)
{
	static bool done;
	// test only: DESTROY_PROJECTILES_IN_AREA round the guest, as RM1/RM4 run it, until it finds the copy of the guest's grenade
	if(getenv("COOP_TESTDESTROYPROJ") && isHost && host.sensor && !done && frames >= EnvFrame("COOP_TESTDESTROYPROJ")
		&& frames < EnvFrame("COOP_TESTDESTROYPROJ") + 300){
		CVector g = host.sensor->GetPosition(), inf = g - CVector(40.0f, 40.0f, 20.0f), sup = g + CVector(40.0f, 40.0f, 20.0f);
		if(CCoop::GuestProjectileIn(inf.x, sup.x, inf.y, sup.y, inf.z, sup.z)){	// as DESTROY_PROJECTILES_IN_AREA does
			done = true;
			CProjectileInfo::IsProjectileInRange(inf.x, sup.x, inf.y, sup.y, inf.z, sup.z, true);
			CCoop::CutEvent(CUT_DESTROY_PROJECTILES, 0, 0, 0, &inf, nil, &sup);
			printf("[COOP] test: the script's projectile box destroyed the copy of the guest's grenade\n");
		}
	}
	return false;
}

bool
Hook_COOP_TESTWANTEDCHECK(void)
{
	// test only: IS_WANTED_LEVEL_GREATER's level for a script whose last check named nobody, the host, the guest
	if(getenv("COOP_TESTWANTEDCHECK") && isHost && frames == EnvFrame("COOP_TESTWANTEDCHECK")){
		static CRunningScript fake;
		strncpy(fake.m_abScriptName, "testwl", sizeof(fake.m_abScriptName));
		int h = FindPlayerPed()->m_pWanted->GetWantedLevel(), r[3];
		for(int who = 0; who < 3; who++){
			fake.m_coop.player = who;
			r[who] = CCoop::ScriptWantedLevel(&fake, h);
		}
		fake.m_coop.player = 0;
		printf("[COOP] test: wanted check: none named %d, host named %d, guest named %d (host %d, guest %d)\n",
			r[0], r[1], r[2], h, host.sensor && host.sensor->m_pWanted ? host.sensor->m_pWanted->GetWantedLevel() : -1);
	}
	return false;
}

bool
Hook_COOP_TESTCHARSCREEN(void)
{
	// test only: IS_CHAR_ON_SCREEN's two halves for the test civilian, on change
	if(getenv("COOP_TESTCHARSCREEN") && TestPed() && CPools::GetPedRef(TestPed()) >= 0){
		static int last = -1;
		int h = TheCamera.IsSphereVisible(TestPed()->GetBoundCentre(), TestPed()->GetBoundRadius()) ? 1 : 0,
			g = CCoop::OnGuestScreen(TestPed()) ? 1 : 0;
		if(h*2 + g != last){
			last = h*2 + g;
			printf("[COOP] test: civilian on the host's screen %d, on the guest's %d\n", h, g);
		}
	}
	return false;
}

bool
Hook_COOP_TESTLOCATE(void)
{
	// test only: does the guest count for the script's locates now (CompanionWithHostOnly), on change
	if(getenv("COOP_TESTLOCATE") && host.sensor){
		static int last = -1;
		CVector gp;
		bool gv, gs;
		int now = CCoop::PlayerCandidate(1, nil, &gp, &gv, &gs) ? 1 : 0;
		if(now != last){
			last = now;
			printf("[COOP] test: guest counts for locates %d\n", now);
		}
	}
	return false;
}

bool
Hook_COOP_TESTSTOPCHECK(void)
{
	// test only: the script's IS_PLAYER_STOPPED as its retry asks it of the guest (the stand-in swapped in), on change
	if(getenv("COOP_TESTSTOPCHECK") && host.sensor){
		static int last = -1;
		CCoop::SensorSwap(true);
		int now = CTheScripts::IsPlayerStopped(&CWorld::Players[CWorld::PlayerInFocus]) ? 1 : 0;
		CCoop::SensorSwap(false);
		if(now != last){
			last = now;
			printf("[COOP] test: guest stopped check %d\n", now);
		}
		{
			static int n;
			if(!(n++%60))
				printf("[COOP] test: stand-in move state %d, guest gait %d speed %d\n",
					host.sensor->m_nMoveState, (int)remote.moveState, (int)remote.moveSpeed);
		}
	}
	return false;
}

bool
Hook_COOP_SCRIPTWARP(void)
{
	// test only: what WARP_PLAYER_INTO_CAR does with the car the guest drives
	if(getenv("COOP_SCRIPTWARP") && frames == EnvFrame("COOP_SCRIPTWARP") && host.guestCurVeh >= 0){
		CVehicle *v = CPools::GetVehicle(host.guestCurVeh);
		CCoop::ScriptTakesDriverSeat(v);
		FindPlayerPed()->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, v);
		FindPlayerPed()->WarpPedIntoCar(v);
		printf("[COOP] test: host warped into vehicle as the script would (driver %s)\n", v->pDriver == FindPlayerPed() ? "host" : "other");
	}
	return false;
}

bool
Hook_COOP_ONLYPLAYER(void)
{
	// test only: the second spawned car may only be damaged by the player (a mission car); its health is logged
	if(getenv("COOP_ONLYPLAYER") && frames >= EnvFrame("COOP_ONLYPLAYER") && TestCar2()){
		static uint32 lastSaid;
		static bool flagged, hit;
		if(!flagged){
			flagged = true;
			TestCar2()->bOnlyDamagedByPlayer = true;
			printf("[COOP] test: second car is only damaged by the player\n");
		}
		if(!hit && TestCar2()->m_fHealth < 1000.0f){
			hit = true;
			printf("[COOP] test: only-player car damaged, health %.0f\n", TestCar2()->m_fHealth);
		}
		if(CoopEvery(lastSaid, 1000)){
			printf("[COOP] test: only-player car health %.0f\n", TestCar2()->m_fHealth);
		}
	}
	return false;
}

bool
Hook_COOP_MISSIONLOG(void)
{
	// test only: where the running mission script is, once a second (offsets as tools/scmdec.py prints them)
	if(getenv("COOP_MISSIONLOG")){
		static uint32 last;
		if(CoopEvery(last, 1000)){
			for(CRunningScript *s = CTheScripts::pActiveScripts; s; s = s->GetNext())
				if(s->m_bIsMissionScript)
					printf("[COOP] mission script %.8s at %d (player control %d, in car %d, cutscene %d, timers %d %d, step %.2f)\n",
						s->m_abScriptName, (int)(s->m_nIp - SIZE_MAIN_SCRIPT),
						(int)!(CPad::GetPad(0)->DisablePlayerControls & PLAYERCONTROL_PLAYERINFO), (int)(FindPlayerVehicle() != nil),
						(int)CCutsceneMgr::IsRunning(), (int)s->m_anLocalVariables[NUM_LOCAL_VARS],
						(int)s->m_anLocalVariables[NUM_LOCAL_VARS + 1], CTimer::GetTimeStep());
			for(int i = 0; i < NUM_GARAGES; i++){
				CGarage &g = CGarages::aGarages[i];
				if(!g.m_pTarget) continue;
				printf("[COOP] mission garage %d type %d state %d door %.2f target %d inside %d, player %.1f m from it (outside %d), in car %d, other car touching %d\n",
					i, g.m_eGarageType, g.m_eGarageState, g.m_fDoorPos, CPools::GetVehiclePool()->GetIndex(g.m_pTarget),
					(int)g.IsEntityEntirelyInside3D(g.m_pTarget, 0.0f),
					(CVector2D(FindPlayerCoors()) - CVector2D(g.GetGarageCenterX(), g.GetGarageCenterY())).Magnitude(),
					(int)g.IsEntityEntirelyOutside(FindPlayerPed(), 2.0f), (int)(FindPlayerVehicle() != nil),
					(int)g.IsAnyOtherCarTouchingGarage(g.m_pTarget));
				if(g.m_pDoor1)
					printf("[COOP]   its door: %s model %d at z %.2f (closed z %.2f), collision %d\n",
						g.m_pDoor1->IsBuilding() ? "building" : g.m_pDoor1->IsObject() ? "object" : g.m_pDoor1->IsDummy() ? "dummy"
							: "other",
						g.m_pDoor1->GetModelIndex(), g.m_pDoor1->GetPosition().z, g.m_fDoor1Z, (int)g.m_pDoor1->bUsesCollision);
			}
			for(int i = 0; i < CCranes::NumCranes; i++){
				CCrane &c = CCranes::aCranes[i];
				if(!c.m_bIsCrusher && !c.m_pVehiclePickedUp) continue;
				printf("[COOP] crane %d%s state %d picked vehicle %d%s\n",
					i, c.m_bIsCrusher ? " (crusher)" : "", c.m_nCraneState,
					c.m_pVehiclePickedUp ? CPools::GetVehiclePool()->GetIndex(c.m_pVehiclePickedUp) : -1,
					c.m_pVehiclePickedUp && c.m_pVehiclePickedUp->pDriver ? " (has a driver)" : "");
			}
			if(CVehicle *hv = FindPlayerVehicle())
				printf("[COOP] my car: status %d autopilot mission %d dest %.1f %.1f cruise %d speed %.2f at %.1f %.1f %.1f\n",
					hv->GetStatus(), hv->AutoPilot.m_nCarMission, hv->AutoPilot.m_vecDestinationCoors.x,
					hv->AutoPilot.m_vecDestinationCoors.y, hv->AutoPilot.m_nCruiseSpeed, hv->m_vecMoveSpeed.Magnitude(),
					hv->GetPosition().x, hv->GetPosition().y, hv->GetPosition().z);
			CPool<CVehicle,CAutomobile> *vp = CPools::GetVehiclePool();
			for(int i = 0; i < vp->GetSize(); i++){
				CVehicle *v = vp->GetSlot(i);
				if(!v || v->VehicleCreatedBy != MISSION_VEHICLE) continue;
				printf("[COOP] mission car %d model %d status %d health %.0f speed %.3f up %.2f at %.1f %.1f %.1f driver %s passengers %d of %d, autopilot mission %d nodes %d %d %d dest %.0f %.0f %.0f\n",
					i, v->GetModelIndex(), v->GetStatus(), v->m_fHealth, v->m_vecMoveSpeed.Magnitude(), v->GetUp().z, v->GetPosition().x,
					v->GetPosition().y, v->GetPosition().z,
					v->pDriver ? (v->pDriver->IsPlayer() ? "player" : v->pDriver == proxy ? "avatar" : "ped") : "none", v->m_nNumPassengers,
					v->m_nNumMaxPassengers, v->AutoPilot.m_nCarMission, v->AutoPilot.m_nPrevRouteNode, v->AutoPilot.m_nCurrentRouteNode,
					v->AutoPilot.m_nNextRouteNode, v->AutoPilot.m_vecDestinationCoors.x, v->AutoPilot.m_vecDestinationCoors.y,
					v->AutoPilot.m_vecDestinationCoors.z);
			}
		}
	}
	return false;
}

bool
Hook_COOP_SCRIPTGIVE(void)
{
	// test only: GIVE_WEAPON_TO_PLAYER + SET_CURRENT_PLAYER_WEAPON as a mission runs them (a sniper rifle)
	if(getenv("COOP_SCRIPTGIVE") && frames == EnvFrame("COOP_SCRIPTGIVE")){
		NoTestScript noScript;
		CStreaming::RequestModel(CWeaponInfo::GetWeaponInfo(COOP_WEAPON_SNIPERRIFLE)->m_nModelId, STREAMFLAGS_DONT_REMOVE);
		CStreaming::LoadAllRequestedModels(false);
		FindPlayerPed()->m_nSelectedWepSlot = TestGiveWeapon(FindPlayerPed(), COOP_WEAPON_SNIPERRIFLE, 20);
		CCoop::CutEvent(CUT_GIVE_WEAPON, COOP_WEAPON_SNIPERRIFLE, 20);
		CCoop::CutEvent(CUT_CURRENT_WEAPON, COOP_WEAPON_SNIPERRIFLE);
		printf("[COOP] test: script gave the player a sniper rifle\n");
	}
	return false;
}

bool
Hook_COOP_SCRIPTPLAYER(void)
{
	// test only: the script's weapon/health/armour/ammo/wanted commands for the player, as the commands run them
	if(getenv("COOP_SCRIPTPLAYER") && frames == EnvFrame("COOP_SCRIPTPLAYER")){
		NoTestScript noScript;
		TestGiveWeapon(FindPlayerPed(), COOP_WEAPON_COLT45, 10);
		CCoop::CutEvent(CUT_GIVE_WEAPON, COOP_WEAPON_COLT45, 10);
		CCoop::CutEvent(CUT_ADD_AMMO, COOP_WEAPON_COLT45, 25);
		FindPlayerPed()->m_fArmour = 0;
		CCoop::CutEvent(CUT_PLAYER_HEALTH, 77);
		CCoop::CutEvent(CUT_PLAYER_ARMOUR, 40);
		CCoop::CutEvent(CUT_REMOVE_WEAPONS);
		CCoop::ClearGuestWanted();
		printf("[COOP] test: script health, armour, ammo, weapon removal and wanted clear sent\n");
	}
	return false;
}

bool
Hook_COOP_OBJFLAGS(void)
{
	// test only: a script object whose collision, visibility and blip flash the script switches (SET_OBJECT_COLLISION, FLASH_OBJECT)
	if(getenv("COOP_OBJFLAGS") && frames == EnvFrame("COOP_OBJFLAGS")){
		CStreaming::RequestModel(COOP_TEST_OBJECT, 0);
		CStreaming::LoadAllRequestedModels(false);
		CObject *o = new CObject(COOP_TEST_OBJECT, true);
		o->ObjectCreatedBy = MISSION_OBJECT;
		o->SetPosition(FindPlayerCoors() + CVector(6.0f, 0.0f, 0.5f));
		o->GetMatrix().UpdateRW();
		o->UpdateRwFrame();
		CWorld::Add(o);
		o->bUsesCollision = false;
		o->bIsVisible = false;
		o->bHasBlip = true;
		o->bRenderDamaged = true;
		o->bDrawLast = true;
		printf("[COOP] test: script object without collision, hidden, flashing\n");
	}
	return false;
}

bool
Hook_COOP_TESTFADE(void)
{
	// test only (host): COOP_TESTFADE=+ms fades the screen out and in every 1.5 s, COOP_FADESTEPS (6) times (`test fade out|in step K at
	// wall`; the guest's `fade out|in from the host at wall` is the arrival)
	static uint32 t0;
	static int step;
	if(!getenv("COOP_TESTFADE") || frames < EnvFrame("COOP_TESTFADE") || !FindPlayerPed()) return false;
	uint32 now = NowMs();
	if(!t0){
		t0 = now;
		return false;
	}
	int steps = getenv("COOP_FADESTEPS") ? atoi(getenv("COOP_FADESTEPS")) : 6;
	if(step >= steps || (int32)(now - t0) < 1500*(step + 1)) return false;
	bool out = !(step & 1);
	printf("[COOP] test fade %s step %d at wall %u\n", out ? "out" : "in", step, now);
	TheCamera.Fade(0.3f, out ? FADE_OUT : FADE_IN);
	step++;
	return false;
}

bool
Hook_COOP_SCRIPTMISC(void)
{
	// test only: side-mission commands (never tired, jail/hospital free, crime sensitivity, FBI/army, a bleeding patient)
	if(getenv("COOP_SCRIPTMISC") && frames == EnvFrame("COOP_SCRIPTMISC")){
		CCoop::CutEvent(CUT_NEVER_TIRED, 1);
		CCoop::CutEvent(CUT_GET_OUT_OF_JAIL_FREE, 1);
		CCoop::CutEvent(CUT_FREE_HEALTH_CARE, 1);
		float zero = 0.0f;
		int bits;
		memcpy(&bits, &zero, 4);
		CCoop::SensorWanted(SENSOR_CRIME_SENSITIVITY, bits);
		CCoop::SensorWanted(SENSOR_FBI_REQUIRED, 1);
		CCoop::SensorWanted(SENSOR_ARMY_REQUIRED, 1);
		if(TestPed()) TestPed()->bPedIsBleeding = true;
		printf("[COOP] test: side-mission commands sent\n");
	}
	return false;
}

bool
Hook_COOP_TESTSHOOTCHECK(void)
{
	if(getenv("COOP_TESTSHOOTCHECK")){	// test only: the script's IS_PLAYER_SHOOTING, as a mission would ask it, on change
		static int last = -1;
		int now = FindPlayerPed() && (FindPlayerPed()->bIsShooting || CCoop::GuestShooting()) ? 1 : 0;
		if(now != last){
			last = now;
			printf("[COOP] test: script shooting check %d\n", now);
		}
	}
	return false;
}

bool
Hook_COOP_SCRIPTKILL(void)
{
	// test only: the spawned ped beside the guest, then SET_CHAR_OBJ_KILL_PLAYER_ON_FOOT as a script gives it (COOP_SCRIPTKILLANY: ..._ANY_MEANS)
	if(getenv("COOP_SCRIPTKILL") && frames == EnvFrame("COOP_SCRIPTKILL") && TestPed() && host.sensor){
		bool atHost = getenv("COOP_SCRIPTKILLHOST") != nil;	// control: the same order against the host
		// the cartel of S.A.M.: 15, weapon 5 (AK), any means
		float dist = getenv("COOP_SCRIPTKILLDIST") ? atof(getenv("COOP_SCRIPTKILLDIST")) : 4.0f;
		eWeaponType wep = getenv("COOP_SCRIPTKILLWEAPON") ? (eWeaponType)atoi(getenv("COOP_SCRIPTKILLWEAPON")) : COOP_WEAPON_COLT45;
		// the ground where the guest stands (far from the host nothing may be loaded there: the killer fell through the world)
		CStreaming::LoadScene((atHost ? FindPlayerPed() : (CPed*)host.sensor)->GetPosition());
		// a set distance goes north: off the host-guest line
		TestPed()->Teleport((atHost ? FindPlayerPed() : (CPed*)host.sensor)->GetPosition() + (COOP_KILL_NORTH
			&& getenv("COOP_SCRIPTKILLDIST") ? CVector(0.0f, dist, 0.0f) : CVector(dist, 0.0f, 0.0f)));
		if(CWeaponInfo::GetWeaponInfo(wep)->m_nModelId >= 0){	// as a script does first (fists have no model)
			CStreaming::RequestModel(CWeaponInfo::GetWeaponInfo(wep)->m_nModelId, STREAMFLAGS_DONT_REMOVE);
			CStreaming::LoadAllRequestedModels(false);
		}
		TestGiveWeapon(TestPed(), wep, 1000);
		WeaponInHand(TestPed(), wep);
		CPed *target = atHost ? FindPlayerPed() : CCoop::NearerPlayer(TestPed(), FindPlayerPed());
		TestPed()->bScriptObjectiveCompleted = false;
		TestPed()->SetObjective(getenv("COOP_SCRIPTKILLANY") ? OBJECTIVE_KILL_CHAR_ANY_MEANS : OBJECTIVE_KILL_CHAR_ON_FOOT, target);
		// as S.A.M.'s cartel: mission gang ped, SET_CHAR_THREAT_SEARCH 1
		if(getenv("COOP_SCRIPTKILLMISSION")){
			TestPed()->CharCreatedBy = MISSION_CHAR;
			TestPed()->m_nPedType = PEDTYPE_GANG6;
			TestPed()->m_fearFlags |= COOP_PED_FLAG_PLAYER1;
			TestPed()->m_fArmour = getenv("COOP_SCRIPTKILLARMOUR") ? atof(getenv("COOP_SCRIPTKILLARMOUR")) : 100.0f;
		}
		printf("[COOP] test: script kill objective on the %s\n", target != FindPlayerPed() ? "guest" : "host");
	}
	return false;
}

bool
Hook_COOP_SCRIPTKILLMISSION(void)
{
	// the script's loop re-issues the order every frame
	if(getenv("COOP_SCRIPTKILLMISSION") && frames > EnvFrame("COOP_SCRIPTKILL") && TestPed() && host.sensor){
		TestPed()->bScriptObjectiveCompleted = false;
		TestPed()->SetObjective(OBJECTIVE_KILL_CHAR_ANY_MEANS, CCoop::NearerPlayer(TestPed(), FindPlayerPed()));
	}
	return false;
}

bool
Hook_COOP_SCRIPTKILL_WATCH(void)
{
	if(getenv("COOP_SCRIPTKILL") && frames > EnvFrame("COOP_SCRIPTKILL") && TestPed() && frames % 90 == 0){
		CPed *t = TestPed()->m_pedInObjective;
		printf("[COOP] test: killer state %d objective %d target %s weapon %d shooting %d, %.1f m, sensor col %d vis %d, avatar health %.0f, host health %.0f, wstate %d ammo %d\n",
			TestPed()->m_nPedState, TestPed()->m_objective, t == host.sensor ? "sensor" : t == proxy ? "avatar" : t ? "other" : "none",
			TestPed()->GetWeapon()->m_eWeaponType, TestPed()->bIsShooting, t ? (t->GetPosition() - TestPed()->GetPosition()).Magnitude() : -1.0f,
			host.sensor->bUsesCollision, host.sensor->bIsVisible, proxy ? proxy->m_fHealth : -1.0f, FindPlayerPed()->m_fHealth,
			TestPed()->GetWeapon()->m_eWeaponState, TestPed()->GetWeapon()->m_nAmmoTotal);
		printf("[COOP] test: killer at %.1f %.1f %.1f, avatar at %.1f %.1f %.1f, stand-in at %.1f %.1f %.1f\n",
			TestPed()->GetPosition().x, TestPed()->GetPosition().y, TestPed()->GetPosition().z, proxy ? proxy->GetPosition().x : 0.0f,
			proxy ? proxy->GetPosition().y : 0.0f, proxy ? proxy->GetPosition().z : 0.0f, host.sensor->GetPosition().x,
			host.sensor->GetPosition().y, host.sensor->GetPosition().z);
	}
	return false;
}

bool
Hook_COOP_CLEARAREA(void)
{
	// test only: a script's CLEAR_AREA around the guest's car
	if(getenv("COOP_CLEARAREA") && frames == EnvFrame("COOP_CLEARAREA") && host.guestCurVeh >= 0){
		CVehicle *gv = CPools::GetVehicle(host.guestCurVeh);
		CVector at = gv->GetPosition();
		CWorld::ClearExcitingStuffFromArea(at, 10.0f, true);
		printf("[COOP] test: area cleared around the guest's car: car %s\n", CPools::GetVehicle(host.guestCurVeh) == gv ? "kept" : "gone");
	}
	return false;
}

bool
Hook_COOP_TESTSOUND(void)
{
	if(getenv("COOP_TESTSOUND")){	// test only: script sound events, to see the guest replay them
		static int lf;
		lf++;
		// frames since the link
		int f0 = EnvFrame("COOP_TESTSOUND");
		int frames = lf;
		CVector p = FindPlayerCoors();
		if(frames == f0) CCoop::CutEvent(CUT_ONE_OFF_SOUND, SCRIPT_SOUND_RACE_START_GO, 0, 0, &p);
		if(frames == f0 + 20) CCoop::CutEvent(CUT_ONE_OFF_SOUND, 3, 0, 0, &p);
		if(frames == f0 + 40) CCoop::CutEvent(CUT_CONTINUOUS_SOUND, 3, 777, 0, &p);
		if(frames == f0 + 120) CCoop::CutEvent(CUT_REMOVE_SOUND, 0, 777);
	}
	return false;
}

bool
Hook_COOP_TESTCUT(void)
{
	if(getenv("COOP_TESTCUT")){	// test only: a script-less cutscene on the host, to see the guest replay it
		int f0 = EnvFrame("COOP_TESTCUT");
		if(frames == f0){
			CCutsceneMgr::LoadCutsceneData("jb");
			CCoop::CutEvent(CUT_LOAD_CUTSCENE, 0, 0, 0, nil, "jb");
			CCutsceneMgr::StartCutsceneProcessing();
			CCoop::CutEvent(CUT_SAFE_FOR_CUTSCENE);
		}
		if(frames == f0 + 60){
			CCutsceneMgr::ms_cutsceneLoadStatus = 1;
			CCoop::CutEvent(CUT_START_CUTSCENE);
		}
		// COOP_TESTCUTEND: its end (400 frames on by default); a relink takes the 5 s link timeout and more, so a test of the open
		// cutscene's replay to a rejoining guest needs a later end than 400 frames at 60 fps
		int end = getenv("COOP_TESTCUTEND") ? EnvFrame("COOP_TESTCUTEND") : f0 + 400;
		if(frames == end){
			CCutsceneMgr::DeleteCutsceneData();
			CCoop::CutEvent(CUT_CLEAR_CUTSCENE);
		}
		if(frames > f0 && frames % 100 == 0) printf("[COOP] test: host cutscene running %d\n", (int)CCutsceneMgr::IsRunning());
	}
	return false;
}

bool
Hook_COOP_CUTSHOTS(void)
{
	// test only: COOP_CUTSHOTS=dir: at the middle of each planned cutscene shot, dir/<SCENE>.shotNN.want (a walk: four, shotNNa to d, through
	// it); core/tools/cutfollow-review.sh takes the screen off this game's Xvfb then (the plugin cannot read the D3D back buffer)
	static char scene[16];
	static uint8 done[COOP_CUT_SHOTS];
	const CutPlan &p = cutPlan;
	if(!CCutsceneMgr::IsRunning() || !coopLink.cutFollow.planned || p.shots < 1) return false;
	char now[16] = {};
	for(int i = 0; i < 15 && CCutsceneMgr::ms_cutsceneName[i]; i++) now[i] = toupper(CCutsceneMgr::ms_cutsceneName[i]);	// the guest's: lower case
	if(strcmp(scene, now)){
		snprintf(scene, sizeof(scene), "%s", now);
		memset(done, 0, sizeof(done));
	}
	float t = CCutsceneMgr::GetCutsceneTimeInMilleseconds()/1000.0f;
	for(int i = 0; i < p.shots && i < COOP_CUT_SHOTS; i++){
		const CutShot &s = p.shot[i];
		int frames = s.mode == 'w' ? 4 : 1, j = 0;
		while(j < frames && (done[i] & 1 << j || t < s.t0 + (s.t1 - s.t0)*(j + 1)/(frames + 1))) j++;
		if(j == frames || t >= s.t1) continue;
		done[i] |= 1 << j;
		char path[300], part[2] = { frames > 1 ? (char)('a' + j) : '\0', '\0' };
		snprintf(path, sizeof(path), "%s/%s.shot%02d%s.want", getenv("COOP_CUTSHOTS"), scene, i, part);
		FILE *f = fopen(path, "w");
		if(f) fclose(f);
		const CutFollow &cf = coopLink.cutFollow;
		int k = Clamp((int)(t*10.0f), 0, p.samples - 1);	// the plan samples at 10 Hz
		CVector c = TheCamera.GetPosition(), w = TheCamera.GetForward(), at = cf.follow ? cf.follow->GetPosition() : CVector(0.0f, 0.0f, 0.0f);
		float fx, fy, lx, ly;	// the follower's origin is its hips, the lead's track its floor
		bool fIn = CutsceneInFrame(p, k, at + CVector(0.0f, 0.0f, 0.4f), fx, fy);
		bool lIn = CutsceneInFrame(p, k, p.at[0][k] + CVector(0.0f, 0.0f, 1.4f), lx, ly);
		printf("[COOP] test: cutscene shot %d asked for %s; camera %.1f %.1f %.1f looking %.2f %.2f %.2f (planned %.1f %.1f %.1f to %.1f %.1f %.1f); "
			"follower %s at %.1f %.1f %.1f, %s; on screen follower %+.2f %+.2f%s, lead %+.2f %+.2f%s, lens %.0f\n", i, path, c.x, c.y, c.z, w.x, w.y,
			w.z, p.cam[k].x, p.cam[k].y, p.cam[k].z, p.look[k].x, p.look[k].y, p.look[k].z, cf.follow && cf.follow->bIsVisible ? "shown" : "hidden",
			at.x, at.y, at.z, cf.follow && TheCamera.IsSphereVisible(at, 1.0f) ? "in the frame" : "out of the frame", fx, fy, fIn ? "" : " behind",
			lx, ly, lIn ? "" : " behind", p.fov[k]);
	}
	return false;
}

bool
Hook_COOP_COPLOG(void)
{
	if(getenv("COOP_COPLOG") && host.sensor){	// test only: the police each player has
		static uint32 said;
		if(CoopEvery(said, 5000)){
			int helisH = 0, helisG = 0;
			for(int i = HELI_RANDOM0; i <= HELI_RANDOM1; i++) if(CHeli::pHelis[i]){
				if((CHeli::pHelis[i]->GetPosition()
					- host.sensor->GetPosition()).Magnitude2D() < (CHeli::pHelis[i]->GetPosition() - FindPlayerCoors()).Magnitude2D())
					helisG++; else helisH++;
			}
			printf("[COOP] police by player: host cars %d helis %d, guest cars %d helis %d, %.0f m apart, world %d\n",
				CCoop::LawCarCount(FindPlayerPed()->m_pWanted), helisH, CCoop::LawCarCount(host.sensor->m_pWanted), helisG,
				(host.sensor->GetPosition() - FindPlayerCoors()).Magnitude2D(), CCarCtrl::NumLawEnforcerCars);
			CoopPlace p;
			for(int i = 0; CoopMultiMany() && i < MULTI_MAX; i++){
				if(!CoopMultiPlace(i, p) || !p.sensor) continue;
				int peds = 0, cars = 0;	// the street around it
				for(int j = CPools::GetPedPool()->GetSize() - 1; j >= 0; j--){
					CPed *q = CPools::GetPedPool()->GetSlot(j);
					if(q && !q->IsPlayer() && (q->GetPosition() - p.at).Magnitude2D() < 100.0f) peds++;
				}
				for(int j = CPools::GetVehiclePool()->GetSize() - 1; j >= 0; j--){
					CVehicle *v = CPools::GetVehiclePool()->GetSlot(j);
					if(v && (v->GetPosition() - p.at).Magnitude2D() < 150.0f) cars++;
				}
				bool ground = false;
				float z = CWorld::FindGroundZFor3DCoord(p.at.x, p.at.y, p.at.z + 1.0f, &ground);
				printf("[COOP] player %d: at %.0f %.0f %.1f, ground %s %.1f, stars %d, police cars %d cops %d, peds %d cars %d near it, %d groups\n", i + 2,
					p.at.x, p.at.y, p.at.z, ground ? "loaded" : "MISSING", z, p.sensor->m_pWanted->GetWantedLevel(),
					CCoop::LawCarCount(p.sensor->m_pWanted), CCoop::CopCount(p.sensor->m_pWanted), peds, cars, CCoop::PlayerGroups());
			}
			for(int i = CPools::GetVehiclePool()->GetSize() - 1; i >= 0; i--){
				CVehicle *v = CPools::GetVehiclePool()->GetSlot(i);
				if(v && v->bIsLawEnforcer)
					printf("[COOP] law car %d (%s) at %.0f %.0f, status %d mission %d cruise %d speed %.1f driver %d crew %d, %.0f m from the guest, %.0f from the host\n",
						CPools::GetVehiclePool()->GetIndex(v), CModelInfo::GetModelInfo(v->GetModelIndex())->GetModelName(),
						v->GetPosition().x, v->GetPosition().y, v->GetStatus(), v->AutoPilot.m_nCarMission, v->AutoPilot.m_nCruiseSpeed,
						v->GetSpeed().Magnitude()*50.0f, v->pDriver != nil, v->m_nNumPassengers,
						(v->GetPosition() - host.sensor->GetPosition()).Magnitude2D(),
						(v->GetPosition() - FindPlayerCoors()).Magnitude2D());
			}
		}
	}
	return false;
}

bool
Hook_COOP_GUESTWANTED(void)
{
	// test only: the guest becomes wanted
	if(getenv("COOP_GUESTWANTED") && frames >= EnvFrame("COOP_GUESTWANTED") && !firedGuestWanted && host.sensor){
		firedGuestWanted = true;
		CWanted::SetMaximumWantedLevel(6);	// the story's first missions cap it at 4
		CoopPlace p;
		for(int i = 0; i < MULTI_MAX; i++){
			if(!CoopMultiPlace(i, p) || !p.sensor) continue;
			PlayerPush(p.sensor, PS_PED);
			p.sensor->SetWantedLevel(atoi(getenv("COOP_GUESTWANTEDLEVEL") ? getenv("COOP_GUESTWANTEDLEVEL") : "3"));
			PlayerPop();
		}
		printf("[COOP] test: the guest is now wanted at level %d, the host at %d\n",
			host.sensor->m_pWanted->GetWantedLevel(), FindPlayerPed()->m_pWanted->GetWantedLevel());
	}
	return false;
}

bool
Hook_COOP_COPLOG_AFTERDEATH(void)
{
	// and 15 s after the guest comes back from a death or an arrest: its stars and the cops still after it
	if(getenv("COOP_COPLOG") && host.sensor){
		static bool wasOut;
		static uint32 backAt;
		bool out = remote.guestDead || remote.pedState == COOP_PED_ARRESTED || remote.pedState == COOP_PED_DEAD
			|| remote.pedState == COOP_PED_DIE;
		if(wasOut && !out) backAt = NowMs();
		wasOut = out;
		if(backAt && (int32)(NowMs() - backAt) > 15000){
			int after = 0, pursuing = 0;
			CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
			// in pursuit of it, ordered after it, or arresting it (a stale seek target or objective ped on a cop driving off with no order
			// is not)
			for(int i = 0; i < pp->GetSize(); i++){
				CPed *e = pp->GetSlot(i);
				if(!e || e->m_nPedType != PEDTYPE_COP || e == host.sensor) continue;
				CCopPed *c = (CCopPed*)e;
				bool seeks = c->m_pSeekTarget == host.sensor || c->m_pSeekTarget == proxy;
				if((c->m_bIsInPursuit && seeks)
					|| (c->m_objective != OBJECTIVE_NONE && (c->m_pedInObjective == host.sensor || c->m_pedInObjective == proxy))
					|| (c->m_nPedState == COOP_PED_ARREST_PLAYER && seeks))
					after++;
			}
			for(int i = 0; i < (int)ARRAY_SIZE(host.sensor->m_pWanted->m_pCops); i++) if(host.sensor->m_pWanted->m_pCops[i]) pursuing++;
			printf("[COOP] test: 15 s after the guest came back: guest wanted %d chaos %d, cops going for it %d, on its pursuit list %d (host wanted %d)\n",
				host.sensor->m_pWanted->GetWantedLevel(), host.sensor->m_pWanted->m_nChaos, after, pursuing,
				FindPlayerPed()->m_pWanted->GetWantedLevel());
			backAt = 0;
		}
		static uint32 lastC;
		if(CoopEvery(lastC, 3000)){
			int copsG = 0, copsH = 0, targetsGuest = 0, targetsHost = 0;
			CPool<CPed,CPlayerPed> *pp = CPools::GetPedPool();
			for(int i = 0; i < pp->GetSize(); i++){
				CPed *e = pp->GetSlot(i);
				if(!e || e->m_nPedType != PEDTYPE_COP || e == host.sensor) continue;
				if((e->GetPosition() - host.sensor->GetPosition()).Magnitude2D() < 150.0f) copsG++;
				if((e->GetPosition() - FindPlayerPed()->GetPosition()).Magnitude2D() < 150.0f) copsH++;
				if(e->m_pSeekTarget == host.sensor || e->m_pedInObjective == host.sensor) targetsGuest++;
				if(e->m_pSeekTarget == FindPlayerPed() || e->m_pedInObjective == FindPlayerPed()) targetsHost++;
			}
			printf("[COOP] cops: %d within 150 m of the guest, %d of the host; going for the guest %d, for the host %d (guest wanted %d, host wanted %d)\n",
				copsG, copsH, targetsGuest, targetsHost, host.sensor->m_pWanted->GetWantedLevel(),
				FindPlayerPed()->m_pWanted->GetWantedLevel());
		}
	}
	return false;
}

bool
Hook_COOP_HOSTBOOMS(void)
{
	// test only: n explosions in one frame, 10 m apart, 30 m north of the host (the explosion ring's burst)
	if(getenv("COOP_HOSTBOOMS") && frames == EnvFrame("COOP_HOSTBOOMSAT")){
		int n = atoi(getenv("COOP_HOSTBOOMS"));
		for(int k = 0; k < n; k++)
			CExplosion::AddExplosion(nil, nil, COOP_EXPLOSION_GRENADE, FindPlayerCoors() + CVector(k*10.0f - n*5.0f, 30.0f, 0.0f), 0);
		printf("[COOP] test: %d host explosions in one frame\n", n);
	}
	return false;
}

bool
Hook_COOP_TESTCUT_GUESTLOG(void)
{
	if(guest.guestActive && getenv("COOP_TESTCUT") && frames % 100 == 0)
		printf("[COOP] test: guest cutscene loaded %d running %d\n", (int)CCutsceneMgr::HasLoaded(), (int)CCutsceneMgr::IsRunning());
	return false;
}

bool
Hook_COOP_TESTSTRING(void)
{
	if(getenv("COOP_TESTSTRING") && isHost && frames == EnvFrame("COOP_TESTSTRING")){	// test only: a small text with a ~a~ insert
		static wchar ins[8] = { 'C', 'O', 'O', 'P', 0 };
		// a script's own small text in slot 0 would queue this one behind it (only slot 0 shows, and is synced)
		CMessages::ClearSmallMessagesOnly();
		CCoop::textFor = 0;
		CMessages::AddMessageWithString(TheText.Get("TM3_3"), 6000, 1, ins);
		CCoop::textFor = 1;
		printf("[COOP] test: string text shown (slot 0 has string %d)\n", CMessages::BriefMessages[0].m_pString != nil);
	}
	return false;
}

bool
Hook_COOP_TESTCLEARTEXT(void)
{
	// test only: a help text and a big text, cleared early by the script (CLEAR_HELP, CLEAR_THIS_BIG_PRINT)
	if(getenv("COOP_TESTCLEARTEXT") && isHost){
		int f = EnvFrame("COOP_TESTCLEARTEXT");
		static wchar bigText[8] = { 'B', 'I', 'G', 0 }, helpText[8] = { 'H', 'E', 'L', 'P', 0 };
		if(frames == f){
			CCoop::textFor = 0;
			CMessages::AddBigMessage(bigText, 20000, 0);
			CHud::SetHelpMessage(helpText, true);
			CCoop::textFor = 1;
			printf("[COOP] test: big and help text shown\n");
		}
		if(frames == f + 150){
			CMessages::ClearThisBigPrint(bigText);
			CHud::SetHelpMessage(nil, false);
			printf("[COOP] test: big and help text cleared\n");
		}
	}
	return false;
}

bool
Hook_COOP_TESTLOCATE_EACH(void)
{
	// test only: what the script's locate checks see of each player
	if(getenv("COOP_TESTLOCATE") && isHost && frames >= EnvFrame("COOP_TESTLOCATE") && frames % 60 == 0){
		CVector pos;
		bool inVeh, stopped;
		for(int who = 0; who < 2; who++)
			if(CCoop::PlayerCandidate(who, &CWorld::Players[0], &pos, &inVeh, &stopped))
				printf("[COOP] locate: %s at %.0f %.0f %.0f inVeh %d stopped %d\n",
					who ? "guest" : "host", pos.x, pos.y, pos.z, (int)inVeh, (int)stopped);
			else printf("[COOP] locate: %s none\n", who ? "guest" : "host");
	}
	return false;
}

bool
Hook_COOP_TESTSHAKE(void)
{
	// test only
	if(getenv("COOP_TESTSHAKE") && isHost && frames == EnvFrame("COOP_TESTSHAKE")){
		CCoop::CutEvent(CUT_SHAKE_PAD, 200, 1000);
		printf("[COOP] test: pad shake\n");
	}
	return false;
}

bool
Hook_COOP_TESTCAMERA(void)
{
	// test only: a scripted scene's camera: fixed position, point, widescreen; restored 3 s later. Both sides log what their camera does
	if(getenv("COOP_TESTCAMERA")){
		int f = EnvFrame("COOP_TESTCAMERA");
		if(isHost && frames == f){
			CVector at = FindPlayerCoors() + CVector(8.0f, -8.0f, 6.0f), up(0.0f, 0.0f, 0.0f), look = FindPlayerCoors();
			TheCamera.SetWideScreenOn();
			CCoop::CutEvent(CUT_WIDESCREEN, 1);
			TheCamera.SetCamPositionForFixedMode(at, up);
			CCoop::CutEvent(CUT_CAMERA_FIXED, 0, 0, 0, &at, nil, &up);
			TheCamera.TakeControlNoEntity(look, 2, CAMCONTROL_SCRIPT);
			CCoop::CutEvent(CUT_CAMERA_AT_POINT, 2, 0, 0, &look);
			printf("[COOP] test: scripted camera on\n");
		}
		if(isHost && frames == f + 90){
			TheCamera.RestoreWithJumpCut();
			CCoop::CutEvent(CUT_RESTORE_CAMERA_JUMPCUT);
			if(getenv("COOP_TESTCAMERACLEANUP")) CTheScripts::MissionCleanUp.Process(); else {
				TheCamera.SetWideScreenOff();
				CCoop::CutEvent(CUT_WIDESCREEN, 0);
			}
			printf("[COOP] test: scripted camera off\n");
		}
		static int lastWide = -1, lastMode = -1;
		bool watching = isHost ? frames >= f : guest.guestActive;	// not the intro's own widescreen
		if(watching && ((int)TheCamera.m_WideScreenOn != lastWide || TheCamera.Cams[TheCamera.ActiveCam].Mode != lastMode)){
			if(lastWide == 1 && !TheCamera.m_WideScreenOn) printf("[COOP] test: letterbox cleared\n");
			lastWide = TheCamera.m_WideScreenOn;
			lastMode = TheCamera.Cams[TheCamera.ActiveCam].Mode;
			printf("[COOP] test: widescreen %d cam mode %d at wall %u\n", lastWide, lastMode, NowMs());
		}
	}
	return false;
}

bool
Hook_COOP_TESTPHONE(void)
{
	// test only
	if(getenv("COOP_TESTPHONE") && isHost && frames == EnvFrame("COOP_TESTPHONE") && gPhoneInfo.m_nMax > 0){
		gPhoneInfo.m_aPhones[0].m_nState = PHONE_STATE_9;
		printf("[COOP] test: phone 0 rings\n");
	}
	return false;
}

bool
Hook_COOP_LIFTOBJ(void)
{
	// test only, once the host's own world is settled (before the guest can arrive): COOP_LIFTOBJ=n:dz lifts the script object whose handle
	// is in global $n (Joey's door $29 slid open before the guest arrives)
	{
		static bool lifted;
		if(getenv("COOP_LIFTOBJ") && TestHost() && localSettled && !lifted){
			lifted = true;
			int n;
			float dz;
			if(sscanf(getenv("COOP_LIFTOBJ"), "%d:%f", &n, &dz) == 2 && n > 0 && n*4 < CTheScripts::GetSizeOfVariableSpace()){
				CObject *o = CPools::GetObjectPool()->GetAt(*CTheScripts::GetPointerToScriptVariable(n*4));
				if(o){
					CWorld::Remove(o);
					o->SetPosition(o->GetPosition() + CVector(0.0f, 0.0f, dz));
					o->GetMatrix().UpdateRW();
					o->UpdateRwFrame();
					CWorld::Add(o);
					printf("[COOP] test: object $%d (%s) lifted to %.1f\n",
						n, CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName(), o->GetPosition().z);
				}
			}
		}
	}
	return false;
}

bool
Hook_COOP_DELOBJ(void)
{
	// test only: COOP_DELOBJ=n deletes the script object whose handle is in global $n as DELETE_OBJECT does (a road block LOVE3 removes),
	// at once or at COOP_DELOBJAT=+ms
	{
		static bool deleted;
		if(getenv("COOP_DELOBJ") && TestHost() && localSettled && !deleted
			&& (!getenv("COOP_DELOBJAT") || EnvFrame("COOP_DELOBJAT") <= frames)){
			deleted = true;
			int n = atoi(getenv("COOP_DELOBJ"));
			CObject *o = n > 0
				&& n*4 < CTheScripts::GetSizeOfVariableSpace() ? CPools::GetObjectPool()->GetAt(*CTheScripts::GetPointerToScriptVariable(n*4))
				: nil;
			if(o){
				printf("[COOP] test: object $%d (%s) at %.0f %.0f %.0f deleted\n",
					n, CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName(), o->GetPosition().x, o->GetPosition().y,
					o->GetPosition().z);
				CWorld::Remove(o);
				CWorld::RemoveReferencesToDeletedObject(o);
				delete o;
			} else printf("[COOP] test: object $%d not found\n", n);
		}
	}
	return false;
}

bool
Hook_COOP_SETGLOBAL(void)
{
	// test only, once the host's own world is settled: COOP_SETGLOBAL=n:v[,n:v...] sets script globals (story flags a test needs: $245
	// opens the safehouse door after LM1)
	{
		static bool set;
		if(getenv("COOP_SETGLOBAL") && TestHost() && localSettled && !set){
			set = true;
			int n, v, len;
			for(const char *g = getenv("COOP_SETGLOBAL"); sscanf(g, "%d:%d%n", &n, &v, &len) == 2; g += len + (g[len] == ',')){
				if(n > 0 && n*4 < CTheScripts::GetSizeOfVariableSpace()){
					*CTheScripts::GetPointerToScriptVariable(n*4) = v;
					printf("[COOP] test: script global $%d = %d\n", n, v);
				}
				if(!g[len]) break;
			}
		}
	}
	return false;
}

bool
Hook_COOP_WIND(void)
{
	// test only: the wind the waves are scaled by (1 = a storm's: the water level swings 1 m)
	if(getenv("COOP_WIND")) CWeather::Wind = atof(getenv("COOP_WIND"));
	return false;
}

bool
Hook_COOP_TESTSAFE(void)
{
	// test only: MAKE_PLAYER_SAFE_FOR_CUTSCENE with no SET_PLAYER_CONTROL (a scene's start), 2 s, then the end that clears the bit and the
	// safe state
	if(getenv("COOP_TESTSAFE") && isHost){
		int f = EnvFrame("COOP_TESTSAFE");
		if(frames == f){
			CPad::GetPad(0)->SetDisablePlayerControls(PLAYERCONTROL_CUTSCENE);
			CWorld::Players[0].MakePlayerSafe(true);
			printf("[COOP] test: player safe for a cutscene\n");
		}
		if(frames == f + 60){
			CPad::GetPad(0)->SetEnablePlayerControls(PLAYERCONTROL_CUTSCENE);
			CWorld::Players[0].MakePlayerSafe(false);
			printf("[COOP] test: player safe state over\n");
		}
	}
	return false;
}

bool
Hook_COOP_TESTLEAKCUT(void)
{
	// test only: the guest's replayed "safe for cutscene" (event 9) whose clear never came
	if(getenv("COOP_TESTLEAKCUT") && !isHost && frames == EnvFrame("COOP_TESTLEAKCUT")){
		CPad::GetPad(0)->SetDisablePlayerControls(PLAYERCONTROL_CUTSCENE);
		CWorld::Players[0].MakePlayerSafe(true);
		printf("[COOP] test: the guest's cutscene lock set with no cutscene on the host\n");
	}
	return false;
}

bool
Hook_COOP_TESTDEADCHECK(void)
{
	// test only: what a mission script polling IS_PLAYER_DEAD / HAS_PLAYER_BEEN_ARRESTED does every frame
	if(getenv("COOP_TESTDEADCHECK") && isHost){
		CCoop::GuestWasted();
		CCoop::GuestBusted();
	}
	return false;
}

#ifndef COOP_BLIP_ARROW_TYPE
#define COOP_BLIP_ARROW_TYPE MARKERTYPE_ARROW	// the 3D marker CRadar puts over a blip's entity (SA: its own, coop_game.h)
#endif
void
ListBlips(void)	// test only: this side's radar blips (entity blips with what their handle names now) and the arrows drawn
{
		int used = 0;
		for(int i = 0; i < NUMRADARBLIPS; i++) used += CRadar::ms_RadarTrace[i].m_bInUse;
		printf("[COOP] test: %d blips in use\n", used);
		{
			int arrows = 0;
			for(int i = 0; i < NUM3DMARKERS; i++) arrows += C3dMarkers::m_aMarkerArray[i].m_nType == COOP_BLIP_ARROW_TYPE;
			printf("[COOP] test: %d arrow markers drawn\n", arrows);
		}
		printf("[COOP] test: friend blip index %d (slot %d)\n",
			friendBlip, friendBlip >= 0 ? CRadar::GetActualBlipArrayIndex(friendBlip) : -1);
		for(int i = 0; i < NUMRADARBLIPS; i++){
			sRadarTrace &t = CRadar::ms_RadarTrace[i];
			if(!t.m_bInUse) continue;
			CEntity *en = t.m_eBlipType == BLIP_CAR ? (CEntity*)CPools::GetVehicle(t.m_nEntityHandle)
				: t.m_eBlipType == BLIP_CHAR ? (CEntity*)CPools::GetPed(t.m_nEntityHandle) : nil;
			CVector at = en ? en->GetPosition() : t.m_vecPos;
			printf("[COOP] test: blip %d type %d sprite %d display %d colour %d handle %d entity %s at %.0f %.0f%s%s\n",
				i, t.m_eBlipType, t.m_eRadarSprite, t.m_eBlipDisplay, t.m_nColor, t.m_nEntityHandle,
				en ? CModelInfo::GetModelInfo(en->GetModelIndex())->GetModelName() : "-", at.x, at.y,
				CCoop::BlipHiddenHere(i) ? " (the guest's job)" : CCoop::BlipHostOnly(i) ? " (the host's job)" : "",
				COOP_BLIP_SHORT(t) ? " short" : "");
		}
		{	// the entity blips gone since the last list (a job's target dealt with: the job moved on to another)
			static int32 last[NUMRADARBLIPS];
			static int nlast = -1;
			int32 now[NUMRADARBLIPS];
			int n = 0, gone = 0;
			for(int i = 0; i < NUMRADARBLIPS; i++){
				sRadarTrace &t = CRadar::ms_RadarTrace[i];
				if(t.m_bInUse && (t.m_eBlipType == BLIP_CAR || t.m_eBlipType == BLIP_CHAR)) now[n++] = t.m_nEntityHandle;
			}
			for(int k = 0; k < nlast; k++){
				bool still = false;
				for(int m = 0; m < n; m++) if(now[m] == last[k]) still = true;
				gone += !still;
			}
			if(nlast >= 0) printf("[COOP] test: blips: %d entity blips, %d gone since the last list\n", n, gone);
			memcpy(last, now, sizeof(now));
			nlast = n;
		}
	}

static void
HudText(uint32 n, const char *kind, const wchar *w, int32 age)	// test only: one text line of HudDump, in ASCII
{
	char a[80];
	int i = 0;
	for(; w[i] && i < (int)sizeof(a) - 1; i++) a[i] = w[i] < 128 && w[i] >= 32 ? (char)w[i] : '?';
	a[i] = 0;
	printf("[COOP] test: hud %u: %s age %d %s\n", n, kind, age, a);
}

// the host's texts by audience: one shown to both (0) is compared with the guest's screen as `brief`/`big`/`help`; one for the host alone (1)
// is printed as `<kind>host`, one for the guest alone (2) as `<kind>guest` too (hud-diff.py compares the plain kinds; the others say who saw what)
static void
HudTextFor(uint32 n, const char *kind, const wchar *w, int32 age, int audience)
{
	char k[16];
	if(isHost && audience == 1){
		snprintf(k, sizeof(k), "%shost", kind);
		HudText(n, k, w, age);
		return;
	}
	HudText(n, kind, w, age);
	if(isHost && audience == 2){
		snprintf(k, sizeof(k), "%sguest", kind);
		HudText(n, k, w, age);
	}
}

// test only: what this side shows its player of a mission, for tools/hud-diff.py (the other player's blip and the host's own job blips left
// out)
void
HudDump(uint32 n)
{
	CPed *me = FindPlayerPed();
	CVector at = me ? me->GetPosition() : CVector(0.0f, 0.0f, 0.0f), other = proxy ? proxy->GetPosition() : CVector(0.0f, 0.0f, 0.0f);
	printf("[COOP] test: hud %u: me %.0f %.0f %.0f other %.0f %.0f %.0f\n", n, at.x, at.y, at.z, other.x, other.y, other.z);
	int friendSlot = friendBlip >= 0 ? CRadar::GetActualBlipArrayIndex(friendBlip) : -1;
	for(int i = 0; i < NUMRADARBLIPS; i++){
		sRadarTrace &t = CRadar::ms_RadarTrace[i];
		// the host's own (its taxi fare, its race checkpoint) are not the guest's to see; the guest's own, hidden here, are
		if(!t.m_bInUse || i == friendSlot || CCoop::BlipHostOnly(i)) continue;
		CEntity *en = t.m_eBlipType == BLIP_CAR ? (CEntity*)CPools::GetVehicle(t.m_nEntityHandle)
			: t.m_eBlipType == BLIP_CHAR ? (CEntity*)CPools::GetPed(t.m_nEntityHandle)
			: t.m_eBlipType == BLIP_OBJECT ? (CEntity*)CPools::GetObjectPool()->GetAt(t.m_nEntityHandle) : nil;
		// one marking the guest or its car is not sent (it is in it)
		if(isHost && en && (IsProxyEntity(en) || (en->IsVehicle() && CCoop::IsGuestCar((CVehicle*)en)))) continue;
		CVector p = en ? en->GetPosition() : t.m_vecPos;
		printf("[COOP] test: hud %u: blip type %d sprite %d colour %d display %d at %.1f %.1f %.1f%s\n",
			n, t.m_eBlipType, t.m_eRadarSprite, t.m_nColor, t.m_eBlipDisplay, p.x, p.y, p.z,
			(t.m_eBlipType == BLIP_CAR || t.m_eBlipType == BLIP_CHAR || t.m_eBlipType == BLIP_OBJECT) && !en ? " (its entity is missing)"
				: "");
	}
	for(int i = 0; i < NUM3DMARKERS; i++){
		C3dMarker &m = C3dMarkers::m_aMarkerArray[i];
		if(!m.m_pAtomic) continue;	// drawn last frame: an unused marker's object goes at the next render
		uint32 slot = m.m_nIdentifier & 0xFFFF;	// a blip's arrow or cylinder: slot | blip index << 16 (CRadar::Draw3dMarkers)
		if(slot < NUMRADARBLIPS && CRadar::ms_RadarTrace[slot].m_bInUse
			&& CRadar::ms_RadarTrace[slot].m_BlipIndex == (m.m_nIdentifier >> 16) && CCoop::BlipHostOnly(slot))
			continue;
		CVector p = m.m_Matrix.GetPosition();
		printf("[COOP] test: hud %u: marker type %d at %.1f %.1f %.1f\n", n, m.m_nType, p.x, p.y, p.z);
	}
	auto &c = COOP_ONSCN_CLOCK;
	if(c.COOP_CLOCK_OFF)
		printf("[COOP] test: hud %u: clock %.10s %d s%s\n",
			n, c.COOP_CLOCK_TEXT, *CTheScripts::GetPointerToScriptVariable(c.COOP_CLOCK_OFF) / 1000,
			CUserDisplay::OnscnTimer.m_bDisabled ? " (hidden)" : "");
	auto &k = COOP_ONSCN_COUNTER;
	if(k.m_nCounterOffset)
		printf("[COOP] test: hud %u: counter %.10s %d\n",
			n, k.m_aCounterText, *CTheScripts::GetPointerToScriptVariable(k.m_nCounterOffset));
	for(int i = 0; i < COOP_ONSCN_MORE && (isHost || !CoopOwnCounters()); i++){	// (the guest's own laps and place in a race are its own)
		auto &m = COOP_ONSCN_COUNTER_N(i);
		if(m.m_nCounterOffset)
			printf("[COOP] test: hud %u: counter %.10s %d\n",
				n, m.m_aCounterText, *CTheScripts::GetPointerToScriptVariable(m.m_nCounterOffset));
	}
	uint32 now = CTimer::GetTimeInMilliseconds();
	tMessage &b = CMessages::BriefMessages[0];
	if(b.m_pText && (int32)(b.m_nTime - (now - b.m_nStartTime)) > 0) HudTextFor(n, "brief", b.m_pText, now - b.m_nStartTime, b.m_nCoopFor);
	for(int i = 0; i < NUMBIGMESSAGES; i++){
		tMessage &m = CMessages::BIGMessages[i].m_Stack[0];
		if(m.m_pText && (int32)(m.m_nTime - (now - m.m_nStartTime)) > 0)
			HudTextFor(n, "big", m.m_pText, now - m.m_nStartTime, m.m_nCoopFor);
	}
	if(CHud::m_HelpMessage[0]) HudTextFor(n, "help", CHud::m_HelpMessage, 0, CHud::m_HelpFor);
}

bool
Hook_COOP_HUDEVERY(void)
{
	// test only, both sides: every N ms of the shared wall clock (NowMs' base is the same for every game on the box) this side's
	// mission HUD as `test: hud <NowMs/N>:` lines, so the two logs hold snapshots of the same moments (tools/hud-diff.py)
	static uint32 last;
	const char *e = TestEnv("COOP_HUDEVERY");
	int every = e ? atoi(e) : 0;
	if(every <= 0 || coopState != COOP_LINKED || !haveRemote || (!isHost && !guest.guestActive)) return false;
	uint32 n = NowMs() / every;
	if(n != last){
		last = n;
		HudDump(n);
	}
	return false;
}

bool
Hook_COOP_LISTBLIPS(void)
{
	if(getenv("COOP_LISTBLIPS") && frames == EnvFrame("COOP_LISTBLIPS")) ListBlips();
	return false;
}

bool
Hook_COOP_TESTTUNE(void)
{
	// test only: what PLAY_MISSION_PASSED_TUNE 1 does
	if(getenv("COOP_TESTTUNE") && isHost && frames == EnvFrame("COOP_TESTTUNE")){
		DMAudio.ChangeMusicMode(MUSICMODE_FRONTEND);
		DMAudio.PlayFrontEndTrack(STREAMED_SOUND_MISSION_COMPLETED, FALSE);
		CCoop::CutEvent(CUT_MISSION_PASSED_TUNE, 1);
		printf("[COOP] test: mission passed tune\n");
	}
	return false;
}

bool
Hook_COOP_TESTBOOM(void)
{
	static bool boomed;
	// (a latch, not frames ==: the frame counter can step over the number)
	if(getenv("COOP_TESTBOOM") && !boomed && frames >= EnvFrame("COOP_TESTBOOM") && FindPlayerPed()){
		boomed = true;	// test only: this game's player sets off a grenade-type explosion 6 m ahead
		CVector at = FindPlayerCoors() + FindPlayerPed()->GetForward()*6.0f;
		float bx, by, bz;	// COOP_TESTBOOMAT=x,y,z: there instead
		if(getenv("COOP_TESTBOOMAT") && sscanf(getenv("COOP_TESTBOOMAT"), "%f,%f,%f", &bx, &by, &bz) == 3) at = CVector(bx, by, bz);
		CExplosion::AddExplosion(nil, FindPlayerPed(), COOP_EXPLOSION_GRENADE, at, 0);
		printf("[COOP] test: %s explosion\n", MyName());
	}
	return false;
}

bool
Hook_COOP_TESTPHONECALL(void)
{
	// test only: the phone nearest the host player rings (host); the guest stands in front of it
	if(getenv("COOP_TESTPHONECALL") && frames == EnvFrame("COOP_TESTPHONECALL") && FindPlayerPed()){
		int near = 0;
		for(int i = 1; i < gPhoneInfo.m_nMax; i++)
			if((gPhoneInfo.m_aPhones[i].m_vecPos
				- FindPlayerCoors()).Magnitude2D() < (gPhoneInfo.m_aPhones[near].m_vecPos - FindPlayerCoors()).Magnitude2D())
				near = i;
		CPhone ph = gPhoneInfo.m_aPhones[near];
		static wchar ring[] = { 'R', 'I', 'N', 'G', 0 };
		if(isHost){
			CVector hat = ph.m_vecPos + ph.m_pEntity->GetForward()*8.0f;	// the host stands near it so the phone is in range
			FindPlayerPed()->Teleport(CVector(hat.x, hat.y, ph.m_vecPos.z + 1.0f));
			// a script phone already, or take one for the script
			int id = near < gPhoneInfo.m_nScriptPhonesMax ? near : gPhoneInfo.GrabPhone(ph.m_vecPos.x, ph.m_vecPos.y);
			gPhoneInfo.m_aPhones[id].m_visibleToCam = true;
			gPhoneInfo.m_aPhones[id].m_visibleToCam = true;
			gPhoneInfo.SetPhoneMessage_Repeatedly(id, ring, nil, nil, nil, nil, nil);
			printf("[COOP] test: payphone %d rings at %.0f %.0f\n",
				id, gPhoneInfo.m_aPhones[id].m_vecPos.x, gPhoneInfo.m_aPhones[id].m_vecPos.y);
		}else if(ph.m_pEntity){
			CVector at = ph.m_vecPos - ph.m_pEntity->GetForward()*0.8f;
			FindPlayerPed()->Teleport(CVector(at.x, at.y, ph.m_vecPos.z + 1.0f));
			printf("[COOP] test: guest at the payphone %.0f %.0f\n", at.x, at.y);
		}
	}
	return false;
}

bool
Hook_COOP_TESTDRAW(void)
{
	// test only: a red rectangle and a shadow by the host, as the script commands send them
	if(getenv("COOP_TESTDRAW") && isHost && frames >= EnvFrame("COOP_TESTDRAW") && FindPlayerPed()){
		CCoop::DrawEvent(DRAWT_RECT, CVector(40.0f, 120.0f, 240.0f), 220.0f, 255, 0, 0, 200, 0);
		CCoop::DrawEvent(DRAWT_SHADOW, FindPlayerCoors() + CVector(2.0f, 0.0f, 0.0f), 2.0f, 255, 255, 255, 255, 1, 0.5f);
		// DISPLAY_TEXT: set per frame, as the script does; six lines, as a race result screen (III holds 2)
		for(int k = 0; k < 6 && k < (int)ARRAY_SIZE(CTheScripts::IntroTextLines); k++){
			intro_text_line &t = CTheScripts::IntroTextLines[k];
			t.m_fAtX = 320.0f;
			t.m_fAtY = 200.0f + 20.0f*k;
			t.m_bCentered = true;
			for(int i = 0; i < 9; i++) t.m_Text[i] = L"TEXTLINE!"[i];
			t.m_Text[9] = 0;
		}
	}
	return false;
}

bool
Hook_COOP_GIVEMONEY(void)
{
	// once, at the first frame from COOP_GIVEMONEY_AT on linked (host) or with the guest in (an exact frame passed before it entered)
	static bool given;
	// test only
	if(getenv("COOP_GIVEMONEY") && !given && (isHost ? coopState == COOP_LINKED : guest.guestActive)
		&& frames >= (getenv("COOP_GIVEMONEY_AT") ? EnvFrame("COOP_GIVEMONEY_AT") : 600)){
		given = true;
		CWorld::Players[0].m_nMoney = atoi(getenv("COOP_GIVEMONEY"));
	}
	return false;
}

bool
Hook_COOP_TESTTEXTFOR(void)
{
	// test only: a big text for the host alone (slot 3) and one for the guest alone (slot 4): the first never leaves, the second is sent
	// and not drawn here
	if(getenv("COOP_TESTTEXTFOR") && isHost){
		static wchar hostText[16], guestText[16];
		int f = EnvFrame("COOP_TESTTEXTFOR");
		if(frames == f){
			AsciiToUnicode("HOST ONLY", hostText);
			AsciiToUnicode("GUEST ONLY", guestText);
			CCoop::textFor = 1;
			CMessages::AddBigMessage(hostText, 8000, 3);
			CCoop::textFor = 2;
			CMessages::AddBigMessage(guestText, 8000, 4);
			CCoop::textFor = 1;
			printf("[COOP] test: text audience: host-only big in slot 3, guest-only big in slot 4\n");
		}
		if(frames == f + 30)
			printf("[COOP] test: guest-only big text drawn on the host: %d, host-only drawn: %d\n",
				CHud::m_BigMessage[4][0] != 0, CHud::m_BigMessage[3][0] != 0);
	}
	return false;
}

bool
Hook_COOP_TESTTIMER(void)
{
	// test only: a 60 s mission clock and a counter at 7, in the last two script globals
	if(getenv("COOP_TESTTIMER") && isHost && frames == EnvFrame("COOP_TESTTIMER")){
		int32 t = CTheScripts::GetSizeOfVariableSpace() - 8, c = t + 4;
		*CTheScripts::GetPointerToScriptVariable(t) = 60000;
		*CTheScripts::GetPointerToScriptVariable(c) = 7;
		COOP_ADD_CLOCK(t);
		COOP_ADD_COUNTER(c);
		printf("[COOP] test: mission timer started\n");
	}
	return false;
}

bool
Hook_COOP_TESTPAGER(void)
{
	// test only: what ADD_PAGER_MESSAGE does (the rampage pager text)
	if(getenv("COOP_TESTPAGER") && isHost && frames == EnvFrame("COOP_TESTPAGER")){
		CUserDisplay::Pager.AddMessage(TheText.Get("PAGE_00"), 140, 2, 0);
		CCoop::CutEvent(CUT_PAGER_MESSAGE, 140, 2, 0, nil, "PAGE_00");
		printf("[COOP] test: pager message PAGE_00\n");
	}
	return false;
}

}	// namespace CoopTest
