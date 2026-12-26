// coop_script_cmds_after.inc -- the cases of the plugin's GameScriptCommand switch after the original handler ran that are the same in both
// games, included inside each game's switch (<game>/script.cpp), so it stays one switch. Each game numbers the OP_ names (its
// engine/opcodes.h) and reads the arguments by its own table of argument counts; these bodies use the names of that function and
// file: the script s, the handler run, its position ip, the arguments P (F(i), V(i)), the 8-byte name, the exe's ScriptParams params,
// the flags skip, extra, hostSide, isPlayer, and the file's cutModel, fareNear, farePos, Ground.
	case OP_GET_RANDOM_CHAR_IN_ZONE: {
		CPed *p = fareNear && params[0] != -1 ? CPools::GetPedPool()->GetAt(params[0]) : nil;
		if(p){
			CCoop::SideFarePicked(p);
			printf("[COOP] taxi fare for the %s: ped %d, %.0f m from it\n",
				CCoop::SideOwner() == 1 ? "guest" : "host", params[0], sqrtf((p->GetPosition() - farePos).MagnitudeSqr2D()));
		}
		fareNear = false;
		break;
	}
	case OP_SHAKE_CAM:
		CCoop::CutEvent(CUT_SHAKE_CAMERA, 0, P[0]);
		break;
	case OP_POINT_CAMERA_AT_PLAYER:
		CCoop::CutEvent(CUT_CAMERA_AT_PLAYER, P[1], P[2]);
		break;
	case OP_POINT_CAMERA_AT_CAR:
		CCoop::CutEvent(CUT_CAMERA_AT_CAR, P[1], P[0], P[2]);
		break;
	case OP_POINT_CAMERA_AT_CHAR:
		CCoop::CutEvent(CUT_CAMERA_AT_CHAR, P[1], isPlayer ? -1 : P[0], P[2]);
		break;
	case OP_RESTORE_CAMERA:
		CCoop::CutEvent(CUT_RESTORE_CAMERA);
		break;
	case OP_SET_FIXED_CAMERA_POSITION:
		CCoop::CutEvent(CUT_CAMERA_FIXED, 0, 0, 0, V(0), nil, V(3));
		break;
	case OP_POINT_CAMERA_AT_POINT: {
		CVector pos = Ground(P);
		CCoop::CutEvent(CUT_CAMERA_AT_POINT, P[3], 0, 0, &pos);
		break;
	}
	case OP_ADD_ONE_OFF_SOUND:
		CCoop::CutEvent(CUT_ONE_OFF_SOUND, P[3], 0, 0, V(0));
		break;
	case OP_ADD_CONTINUOUS_SOUND:
		CCoop::CutEvent(CUT_CONTINUOUS_SOUND, P[3], params[0], 0, V(0));
		break;
	case OP_REMOVE_SOUND:
		CCoop::CutEvent(CUT_REMOVE_SOUND, 0, P[0]);
		break;
	case OP_GIVE_WEAPON_TO_PLAYER:
		CCoop::CutEvent(CUT_GIVE_WEAPON, P[1], P[2]);
		break;
	case OP_SET_PLAYER_CONTROL:
		if(!hostSide) CCoop::CutEvent(CUT_PLAYER_CONTROL, P[1] != 0);
		break;
	case OP_SET_CURRENT_PLAYER_WEAPON:
		CCoop::CutEvent(CUT_CURRENT_WEAPON, P[1]);
		break;
	case OP_APPLY_BRAKES_TO_PLAYERS_CAR:
		if(P[0] == 0) CCoop::CutEvent(CUT_APPLY_BRAKES, P[1] != 0);
		break;
	case OP_SET_PLAYER_HEALTH:
		// the health the handler gave the host: VC's caps it at the player's max health (the guest's is the same, a perk is shared), the
		// save point's 200 after a load gave the guest 200
		if(P[0] == 0 && CWorld::Players[0].m_pPed) CCoop::CutEvent(CUT_PLAYER_HEALTH, (int)CWorld::Players[0].m_pPed->m_fHealth);
		break;
	case OP_SET_CAR_HEALTH:
		CCoop::CutEvent(CUT_CAR_HEALTH, 0, P[1], P[0]);
		break;
	case OP_LOAD_SPECIAL_CHARACTER:
		CCoop::CutEvent(CUT_LOAD_SPECIAL_CHARACTER, P[0], 0, 0, nil, name);
		break;
	case OP_SET_CUTSCENE_OFFSET:
		CCoop::CutEvent(CUT_CUTSCENE_OFFSET, 0, 0, 0, V(0));
		break;
	case OP_SET_CAN_RESPRAY_CAR:
		CCoop::CutEvent(CUT_CAR_FLAG, CARFLAG_NO_RESPRAY, P[1] != 0, P[0]);
		break;
	case OP_UNLOAD_SPECIAL_CHARACTER:
		CCoop::CutEvent(CUT_UNLOAD_SPECIAL_CHARACTER, P[0]);
		break;
	case OP_SWITCH_WIDESCREEN:
		if(!skip) CCoop::ScriptBars(P[0] != 0);
		CCoop::CutEvent(CUT_WIDESCREEN, P[0] != 0);
		break;
	case OP_SET_CAR_PROOFS:
		CCoop::CutEvent(CUT_CAR_PROOFS, (P[1]?1:0)|(P[2]?2:0)|(P[3]?4:0)|(P[4]?8:0)|(P[5]?16:0), 0, P[0]);
		break;
	case OP_LOAD_CUTSCENE:
		CCoop::CutEvent(CUT_LOAD_CUTSCENE, 0, 0, 0, nil, name);
		break;
	case OP_CREATE_CUTSCENE_OBJECT:
		CCoop::CutEvent(CUT_CUTSCENE_OBJECT, P[0], params[0], CCoop::missionByGuest);
		break;
	case OP_SET_CUTSCENE_ANIM:
		CCoop::CutEvent(CUT_CUTSCENE_ANIM, 0, P[0], 0, nil, name);
		break;
	case OP_START_CUTSCENE:
		CCoop::CutEvent(CUT_START_CUTSCENE);
		break;
	case OP_CLEAR_CUTSCENE:
		CCoop::CutEvent(CUT_CLEAR_CUTSCENE);
		break;
	case OP_RESTORE_CAMERA_JUMPCUT:
		CCoop::CutEvent(CUT_RESTORE_CAMERA_JUMPCUT);
		break;
	case OP_LOAD_SPECIAL_MODEL:
		CCoop::CutEvent(CUT_LOAD_SPECIAL_MODEL, P[0], 0, 0, nil, name);
		break;
	case OP_SET_CAMERA_ZOOM:
		CCoop::CutEvent(CUT_CAMERA_ZOOM, P[0]);
		break;
	case OP_SET_PLAYER_NEVER_GETS_TIRED:
		if(P[0] == 0) CCoop::CutEvent(CUT_NEVER_TIRED, P[1] != 0);
		break;
	case OP_ADD_ARMOUR_TO_PLAYER:
		if(P[0] == 0) CCoop::CutEvent(CUT_PLAYER_ARMOUR, P[1]);
		break;
	case OP_SET_CAMERA_BEHIND_PLAYER:
		CCoop::CutEvent(CUT_CAMERA_BEHIND_PLAYER);
		break;
	case OP_LOAD_ALL_MODELS_NOW:
		CCoop::CutEvent(CUT_LOAD_ALL_MODELS);
		break;
	case OP_LOAD_SPRITE:
		CCoop::CutEvent(CUT_LOAD_SPRITE, P[0], 0, 0, nil, name);
		break;
	case OP_LOAD_TEXTURE_DICTIONARY:
		CCoop::CutEvent(CUT_LOAD_TEXTURE_DICTIONARY, 0, 0, 0, nil, name);
		break;
	case OP_REMOVE_TEXTURE_DICTIONARY:
		CCoop::CutEvent(CUT_REMOVE_TEXTURE_DICTIONARY);
		break;
	case OP_PLAY_MISSION_PASSED_TUNE:
		CCoop::CutEvent(CUT_MISSION_PASSED_TUNE, P[0]);
		break;
	case OP_SET_CAR_WATERTIGHT:
		CCoop::CutEvent(CUT_CAR_FLAG, CARFLAG_WATERTIGHT, P[1] != 0, P[0]);
		break;
	case OP_ADD_MOVING_PARTICLE_EFFECT: {
		CVector pos = Ground(P + 1);
		float size = F(7) > 0.0f ? F(7) : 0.0f;
		int sz;
		memcpy(&sz, &size, 4);
		CCoop::CutEvent(CUT_MOVING_PARTICLE, P[0], sz, P[11], &pos, nil, V(4), (P[8] & 0xFF) | (P[9] & 0xFF) << 8 | (P[10] & 0xFF) << 16);
		break;
	}
	case OP_POLICE_RADIO_MESSAGE:
		CCoop::CutEvent(CUT_POLICE_RADIO, 0, 0, 0, V(0));
		break;
	case OP_SET_CAR_STRONG:
		CCoop::CutEvent(CUT_CAR_FLAG, CARFLAG_STRONG, P[1] != 0, P[0]);
		break;
	case OP_SWITCH_RUBBISH:
		CCoop::CutEvent(CUT_RUBBISH, P[0] != 0);
		break;
	case OP_REMOVE_ALL_PLAYER_WEAPONS:
		if(P[0] == 0) CCoop::CutEvent(CUT_REMOVE_WEAPONS);
		break;
	case OP_SET_CAMERA_IN_FRONT_OF_PLAYER:
		CCoop::CutEvent(CUT_CAMERA_IN_FRONT);
		break;
	case OP_LOAD_SCENE:
		CCoop::CutEvent(CUT_LOAD_SCENE, 0, 0, 0, V(0));
		break;
	case OP_SET_UPSIDEDOWN_CAR_NOT_DAMAGED:
		CCoop::CutEvent(CUT_CAR_FLAG, CARFLAG_UPSIDEDOWN_NOT_DAMAGED, P[1] != 0, P[0]);
		break;
	case OP_SET_ALL_CARS_CAN_BE_DAMAGED:
		CCoop::CutEvent(CUT_CARS_DAMAGEABLE, P[0] != 0);
		break;
	case OP_LOAD_COLLISION:
		CCoop::CutEvent(CUT_LOAD_COLLISION, P[0]);
		break;
	case OP_SET_GET_OUT_OF_JAIL_FREE:
		if(P[0] == 0) CCoop::CutEvent(CUT_GET_OUT_OF_JAIL_FREE, P[1] != 0);
		break;
	case OP_SET_FREE_HEALTH_CARE:
		if(P[0] == 0) CCoop::CutEvent(CUT_FREE_HEALTH_CARE, P[1] != 0);
		break;
	case OP_SET_NEAR_CLIP: {
		CVector clip(F(0), 0.0f, 0.0f);
		CCoop::CutEvent(CUT_NEAR_CLIP, 0, 0, 0, &clip);
		break;
	}
	case OP_SET_RADIO_CHANNEL:
		CCoop::CutEvent(CUT_RADIO_CHANNEL, P[0], P[1]);
		break;
	case OP_START_CREDITS:
		CCoop::CutEvent(CUT_START_CREDITS);
		break;
	case OP_STOP_CREDITS:
		CCoop::CutEvent(CUT_STOP_CREDITS);
		break;
	case OP_CREATE_SINGLE_PARTICLE:
		CCoop::CutEvent(CUT_SINGLE_PARTICLE, P[0], P[7], 0, V(1), nil, V(4));
		break;
	case OP_SET_MUSIC_DOES_FADE:
		CCoop::CutEvent(CUT_MUSIC_FADE, P[0] != 0);
		break;
	case OP_PLAY_END_OF_GAME_TUNE:
		CCoop::CutEvent(CUT_PLAY_END_TUNE);
		break;
	case OP_STOP_END_OF_GAME_TUNE:
		CCoop::CutEvent(CUT_STOP_END_TUNE);
		break;
	case OP_SET_SCRIPT_FIRE_AUDIO:
		CCoop::CutEvent(CUT_SCRIPT_FIRE_AUDIO, P[0], P[1] != 0);
		break;
	case OP_MAKE_CRAIGS_CAR_A_BIT_STRONGER:
		CCoop::CutEvent(CUT_CAR_FLAG, CARFLAG_CRAIGS_CAR_STRONGER, P[1] != 0, P[0]);
		break;
	case OP_LOAD_END_OF_GAME_TUNE:
		CCoop::CutEvent(CUT_LOAD_END_TUNE);
		break;
	// The player's wanted level reaches the guest's stand-in only when the script is the guest's too (CCoop::textFor, set for this
	// command by TextForScript: 0 both, 1 the host's alone, 2 the guest's): a story mission's stars are both players', a place's script
	// (the police station desk, a shop robbery) only the player's who walked in; the host behind the station desk gave the guest two stars
	case OP_ALTER_WANTED_LEVEL:
		if(P[0] == 0 && CCoop::textFor != 1) CCoop::SensorWanted(SENSOR_WANTED_LEVEL, CCoop::GuestWantedRestore(P[1]));
		break;
	case OP_ALTER_WANTED_LEVEL_NO_DROP:
		if(P[0] == 0 && CCoop::textFor != 1) CCoop::SensorWanted(SENSOR_WANTED_NODROP, P[1]);
		break;
	case OP_CLEAR_WANTED_LEVEL:
		if(P[0] == 0 && CCoop::textFor != 1) CCoop::ClearGuestWanted();
		break;
	case OP_STORE_WANTED_LEVEL:
		CCoop::GuestWantedStored(params[0]);
		break;
	case OP_SET_SWAT_REQUIRED:
		CCoop::SensorWanted(SENSOR_SWAT_REQUIRED, P[0] != 0);
		break;
	case OP_SET_POLICE_IGNORE_PLAYER:
		if(P[0] == 0 && CCoop::textFor != 1) CCoop::SensorWanted(SENSOR_IGNORED_BY_COPS, P[1] != 0);
		break;
	case OP_SET_EVERYONE_IGNORE_PLAYER:
		if(P[0] == 0 && CCoop::textFor != 1) CCoop::SensorWanted(SENSOR_IGNORED_BY_EVERYONE, P[1] != 0);
		break;
	case OP_SET_WANTED_MULTIPLIER:
		CCoop::SensorWanted(SENSOR_CRIME_SENSITIVITY, P[0]);
		break;
	case OP_SET_FBI_REQUIRED:
		CCoop::SensorWanted(SENSOR_FBI_REQUIRED, P[0] != 0);
		break;
	case OP_SET_ARMY_REQUIRED:
		CCoop::SensorWanted(SENSOR_ARMY_REQUIRED, P[0] != 0);
		break;
	case OP_LOAD_AND_LAUNCH_MISSION_INTERNAL: {
		if(skip) break;
		CRunningScript *m = CTheScripts::pActiveScripts;
		if(!m || !m->m_bIsMissionScript) break;
		CCoop::SideMissionLaunched(m, P[0]);
		CCoop::missionByGuest = s->m_coop.guestLocate && CCoop::IsHostLinked();
		printf("[COOP] mission %d started by the %s\n", P[0], CCoop::missionByGuest ? "guest" : "host");
		// the guest's trigger held its controls before the launch; the mission's own SET_PLAYER_CONTROL is never the guest's script, so its
		// release never cleared this and the guest stayed frozen through the mission and after (shooting range, payphone hits, RC jobs)
		if(CCoop::guestOnlyHold) printf("[COOP] mission %d takes over the guest's controls from its trigger: released\n", P[0]);
		CCoop::guestOnlyHold = false;
		break;
	}
