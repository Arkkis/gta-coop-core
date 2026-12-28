// coop_script_cmds_before.inc -- the cases of the plugin's GameScriptCommand switch before the original handler runs that are the same in both
// games, included inside each game's switch (<game>/script.cpp), so it stays one switch. Each game numbers the OP_ names (its
// engine/opcodes.h) and reads the arguments by its own table of argument counts; these bodies use the names of that function and
// file: the script s, the handler run, its position ip, the arguments P (F(i), V(i)), the 8-byte name, the exe's ScriptParams params,
// the flags skip, extra, hostSide, isPlayer, and the file's cutModel, fareNear, farePos, Ground.
	case OP_SET_PLAYER_HEADING:
		if(!CCoop::GuestScript()) return run(s);
		CCoop::CutEvent(CUT_PLAYER_HEADING, (int)(F(1) * 10.0f));
		s->m_nIp = ip;
		return 0;
	case OP_ADD_ONE_OFF_SOUND:	// a front-end sound (at 0 0 0) of the guest's own taxi job: the guest's alone
		skip = CCoop::GuestTaxiCommand() && F(0) == 0.0f && F(1) == 0.0f && F(2) == 0.0f;
		break;
	case OP_REMOVE_SOUND:
		if(!CPools::GetAudioScriptObjectPool()->GetAt(P[0])) return run(s);
		break;
	case OP_CREATE_CUTSCENE_OBJECT:
		cutModel = P[0];
		break;
	case OP_TERMINATE_THIS_SCRIPT:
		if(s == CCoop::sideMission) CCoop::sideMission = nil;
		if(s->m_bIsMissionScript && s->m_nIp >= SIZE_MAIN_SCRIPT) CCoop::missionByGuest = false;
		break;
	case OP_IS_PLAYER_DEAD:
		extra = P[0] == 0 && CCoop::GuestWasted();
		break;
	case OP_HAS_PLAYER_BEEN_ARRESTED:
		extra = P[0] == 0 && CCoop::GuestBusted();
		break;
	case OP_IS_PLAYER_TOUCHING_OBJECT: {
		CObject *o = CPools::GetObjectPool()->GetAt(P[1]);
		extra = o && CCoop::GuestTouching(o);
		break;
	}
	case OP_IS_POINT_ON_SCREEN: {
		CVector pos = Ground(P);
		extra = CCoop::PointOnGuestScreen(pos, F(3));
		break;
	}
	case OP_IS_PLAYER_SHOOTING:
		extra = CCoop::GuestShooting();
		break;
	case OP_IS_PROJECTILE_IN_AREA: {
		float ix = F(0), iy = F(1), iz = F(2), sx = F(3), sy = F(4), sz = F(5);
		if(ix > sx){
			ix = F(3);
			sx = F(0);
		}
		if(iy > sy){
			iy = F(4);
			sy = F(1);
		}
		if(iz > sz){
			iz = F(5);
			sz = F(2);
		}
		extra = CCoop::GuestProjectileIn(ix, sx, iy, sy, iz, sz);
		break;
	}
	case OP_IS_PLAYER_PRESSING_HORN:
		extra = CCoop::GuestHonking();
		break;
	case OP_WARP_PLAYER_FROM_CAR_TO_COORD: {
		CPlayerPed *ped = CWorld::Players[P[0]].m_pPed;
		CVector pos = Ground(P + 1);
		// (an interior door takes in its own player alone: the host off the pillion, the guest rides on)
		if(ped->InVehicle() && ped->m_pMyVehicle && !CCoop::DoorScript()) CCoop::ScriptTakesDriverSeat(ped->m_pMyVehicle);
		CCoop::ScriptWarpsFromCar(pos);
		CCoop::ScriptMovesHost(pos, s);
		break;
	}
	case OP_CREATE_CAR:
		if(s->m_bIsMissionScript){
			CVector pos = *V(1);
			CCoop::MissionPlacesAt(pos);
		}
		break;
	case OP_SET_TIME_SCALE:
		if(F(0) < 1.0f) CCoop::StuntSceneBegins();
		if(CCoop::StuntJumper()){
			printf("[COOP] stunt jump by the %s: time scale %.2f not set, the camera is the jumper's screen only\n",
				CCoop::StuntJumper() == 3 ? "host and guest" : CCoop::StuntJumper() == 2 ? "guest" : "host", F(0));
			skip = true;
		}
		break;
	case OP_GET_RANDOM_CHAR_IN_ZONE:
		farePos = FindPlayerCoors();
		fareNear = CCoop::SideFareCentre(&farePos);
		break;
	// never a second mission over a running one; logs the fade status
	case OP_LOAD_AND_LAUNCH_MISSION_INTERNAL:
		if(!CCoop::MissionLaunchAllowed(s)) skip = true;
		else CCoop::missionLaunches++;
		break;
	case OP_ACTIVATE_SAVE_MENU:
		// per script: the global is any later locate's (the import garage's overwrote it)
		if(s->m_coop.guestLocate && CCoop::IsHostLinked()){
			printf("[COOP] save point reached by the guest: the host's save menu stays shut\n");
			skip = true;
		}
		break;
	case OP_DRAW_SHADOW: {
		CVector pos = *V(1);
		CCoop::DrawEvent(DRAWT_SHADOW, pos, F(5), P[7], P[8], P[9], P[6], P[0], F(4));
		break;
	}
	case OP_DRAW_LIGHT: {
		CVector pos = *V(0);
		CCoop::DrawEvent(DRAWT_LIGHT, pos, 12.0f, P[3], P[4], P[5]);
		break;
	}
	case OP_DRAW_SPRITE:
		CCoop::DrawEvent(DRAWT_RECT, CVector(F(1), F(2), F(1) + F(3)), F(2) + F(4), P[5], P[6], P[7], P[8], P[0]);
		break;
	case OP_DRAW_RECT:
		CCoop::DrawEvent(DRAWT_RECT, CVector(F(0), F(1), F(0) + F(2)), F(1) + F(3), P[4], P[5], P[6], P[7], 0);
		break;
	case OP_DRAW_SPHERE: {
		CVector pos = Ground(P);
		CCoop::DrawEvent(DRAWT_CYLINDER, pos, F(3));
		break;
	}
