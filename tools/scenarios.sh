# Scenarios for core/tools/asi-scn.sh that both games run (each game repo's tools/scenarios.sh adds its own: IIIONLY/VCONLY, iii_/vc_ names, its missions). Written for GTA III's places and names; the Vice City repo's tools/scn-game.sh maps them (MAPC/MAPE).
# Timing: "+N" = N ms after both players are placed (each past its own COOP_TELEPORT/TELEPORT2/GOTO frame, the guest in the
# host world; logged "test: both players placed"); plain numbers are that side's frame (host 30 fps, guest 60 fps). Placement
# happens at "entered[+N]": N frames after the link (host) / after entering the host world (guest), +30. Never use fixed
# frames for anything: at 144 fps host frame 450 came before the new game put the player at the prologue spot. RUN -d 'side:regex[#N];...' stops the run 2 s after all of them were printed (else at -t).
# Test spots by name: COOP_GOTO=flat|shop|station0|runway[,dx,dy] (coop.cpp lists them).
# The test car (COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0, before anything moves) faces north at 1300,-868; the guest stands east of it, by the
# passenger door; west of it (1296,-868) is the driver door. Host actions start at +2500 (the car exists by then).
# A thief starts on its side of the car: a teleport at the moment of the key would leave its avatar on the other side to walk round.

# --- car steals (enter key held >0.6 s next to a car the other player drives)
# From the passenger side the engine sends the driver out of his own door while the thief slides over; from the driver
# side it pulls him out (carjack). Both sides must run the same sequence at the same time.

steal_checks(){	# thief victim
	EXPECT $1 "key held: stealing the driver seat"
	EXPECT $1 "steal: seated as driver"
	REJECT $1 "steal: never got"
	REJECT guest "DESYNC"
	REJECT host "guest took seat [1-9] of vehicle"
	WALLDIFF $1 "player state (2[0-9]|1) -> 5[02]" $2 "remote ped state (2[0-9]|1) -> 5[02]" 500	# (1: uncapped, seek and door can fall in one frame)	# thief at the door, and the victim's game knows (its avatar plays the thief's own anims)
}

scn_steal_from_host(){	# guest thief, passenger door
	RUN -t 55 -d "guest:steal: seated as driver;host:took seat 0 of vehicle" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500" -g "COOP_REALENTER=+7500 COOP_KEY=1 COOP_KEYSIDE=here COOP_HOLD=1 $(SHOT guest +7500,30,12)"
	steal_checks guest host
	EXPECT host "guest took seat 0 of vehicle"
	WALLDIFF host "player state 44 -> 5[14]" guest "avatar state 44 -> 5[14]" 500	# the host leaves its seat on both screens together
}

scn_steal_from_host_driverdoor(){	# guest thief, driver door: a carjack
	RUN -t 55 -d "guest:steal: seated as driver;host:took seat 0 of vehicle" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 $(SHOT host +7500,30,8)" -g "COOP_TELEPORT=1296,-868,15,270 COOP_REALENTER=+7500 COOP_KEY=1 COOP_KEYSIDE=here COOP_HOLD=1 $(SHOT guest +7500,30,12)"
	steal_checks guest host
	EXPECT host "steal: host player pulled out of"
	EXPECT guest "steal: pulling the host's avatar out"
	EXPECT host "guest took seat 0 of vehicle"
	WALLDIFF host "player state 44 -> 51" guest "avatar state 44 -> 51" 500
}

scn_steal_from_guest(){	# host thief, passenger door
	RUN -t 55 -d "host:steal: seated as driver;guest:player out at wall" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_TELEPORT2=1304.5,-866,15,90 COOP_TELEPORT2_AT=entered+5 COOP_HOSTWALK=+5000 COOP_HOLD=1 $(SHOT host +5000,15,12)" -g "COOP_REALENTER=+500 COOP_KEY=1 COOP_KEYSIDE=here"
	steal_checks host guest
	WALLDIFF guest "player state 44 -> 5[14]" host "(avatar|remote ped) state 44 -> 5[14]" 500
}

scn_steal_then_exit(){	# the host steals the guest's car, then gets out: the exit starts (after a steal in a taxi session neither player could get out of that car)
	RUN -t 60 -d "host:steal: seated as driver;host:player out at wall" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_TELEPORT2=1304.5,-866,15,90 COOP_TELEPORT2_AT=entered+5 COOP_HOSTWALK=+5000 COOP_HOLD=1 COOP_HOSTEXIT=+16000" -g "COOP_REALENTER=+500 COOP_KEY=1 COOP_KEYSIDE=here"
	EXPECT host "steal: seated as driver"
	EXPECT host "player out at wall"	# it could not get out: a stale "getting out" flag on the driver's door from the guest's avatar pulled out
}
scn_steal_from_guest_driverdoor(){	# host thief, driver door: a carjack
	RUN -t 55 -d "host:steal: seated as driver;guest:player out at wall" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_TELEPORT2=1296,-868,15,270 COOP_TELEPORT2_AT=entered+5 COOP_HOSTWALK=+5000 COOP_HOLD=1 $(SHOT host +5000,15,12)" -g "COOP_REALENTER=+500 COOP_KEY=1 COOP_KEYSIDE=here"
	steal_checks host guest
	EXPECT host "guest pulled out of vehicle"
	EXPECT guest "pulled out of the vehicle by the host"
	WALLDIFF guest "player state 44 -> 51" host "avatar state 44 -> 51" 500
}

# --- aiming and looking: the avatar raises and points its gun, turns its head and fires where its player does
# (the players face each other: guest at 1304,-868 heading 150, host at 1300,-875 heading 330)

scn_aimlock_guest(){	# the test aim lock: the guest, armed, locks on the host's mission peds one by one and fires; every bullet goes at its target, so three die on the host from the guest's shots
	RUN -t 45 -d "host:guest hit applied to ped [0-9]+ \\(weapon [0-9]+\\): health 0,#3" -h "COOP_STEPS=+1000:spawnped:male01:3:1300,-880" -g "COOP_STEPS=+2500:arm;~500:aimlock:ped:fire"
	EXPECT guest "test: aimlock on ped "
	EXPECT guest "test: aimlock camera front"
	EXPECT host "guest hit applied to ped [0-9]+ \\(weapon [0-9]+\\): health 0," 3
}
scn_aim_guest(){	# the guest faces the host and fires (PC: the mouse camera aims): on the host its avatar points and fires the same way
	RUN -t 50 -d "guest:player shot passes#15" -h "COOP_TELEPORT2=1300,-875,15,330 COOP_TELEPORT2_AT=entered+5" -g "COOP_TELEPORT=1304,-868,15,150 COOP_AIM=+1000 COOP_AIMFIRE=40 $(SHOT guest +2000,40,6)"
	EXPECT guest "test aim: aiming 1"
	EXPECT host "avatar aim 1 .*pointed 1"
	MEDIAN guest "player shot passes ([0-9.]+) m from the avatar" le 1.2
	MEDIAN host "avatar shot passes ([0-9.]+) m from the local player" le 1.5	# 0.97 with positions sent before the physics step, 1.32 after (the host's hit reaction moves it; the first shots pass 0.30 m)
}

scn_aim_host(){	# the host faces the guest and fires
	RUN -t 50 -d "host:player shot passes#15" -h "COOP_TELEPORT2=1300,-875,15,330 COOP_TELEPORT2_AT=entered+5 COOP_AIM=+1000 COOP_AIMFIRE=20 $(SHOT host +2000,20,6)" -g "COOP_TELEPORT=1304,-868,15,150"
	EXPECT host "test aim: aiming 1"
	EXPECT guest "avatar aim 1 .*pointed 1"
	MEDIAN host "player shot passes ([0-9.]+) m from the avatar" le 1.2
	MEDIAN guest "avatar shot passes ([0-9.]+) m from the local player" le 1.2
	REJECT guest "guest took [0-9.]+ damage"
}

scn_manualaim_sniper_guest(){	# the guest aims the sniper rifle in first person at the host and fires: on the host its avatar points the rifle and fires toward the same point
	RUN -t 50 -d "guest:player shot passes#8" -h "COOP_TELEPORT2=1300,-875,15,330 COOP_TELEPORT2_AT=entered+5 COOP_GOD=1" -g "COOP_TELEPORT=1304,-868,15,150 COOP_MANUALAIM=7 COOP_MANUALAIM_AT=+1000 COOP_AIMFIRE=40 $(SHOT host +3000,40,4)"
	EXPECT guest "test manual aim: state 12 camera mode 7 weapon 7"	# PED_SNIPER_MODE, MODE_SNIPER: the game's own first person
	EXPECT host "avatar aim 1 .*pointed 1"
	MEDIAN guest "player shot passes ([0-9.]+) m from the avatar" le 1.2
	MEDIAN host "avatar shot passes ([0-9.]+) m from the local player" le 1.5
}
scn_manualaim_rocket_host(){	# the host fires the rocket launcher in first person, aimed 45 degrees up, south, away from the guest: the guest sees one blast per rocket, where the host's went off, and is not hurt
	RUN -t 50 -d "host:test manual aim: .*shot 1#6" -h "COOP_GOD=1 COOP_FREECONTROLS=1 COOP_MANUALAIM=8 COOP_MANUALAIM_AT=+1000 COOP_MANUALAIM_HEADING=180 COOP_MANUALAIMPITCH=0.8 COOP_AIMFIRE=120" -g "COOP_VITALS=1 COOP_AUDIT=1"
	EXPECT host "test manual aim: state 12 camera mode 8 weapon 8"	# MODE_ROCKETLAUNCHER
	EXPECT guest "explosion here: type [0-9]+ at .*culprit none \\(the host's event\\)"
	EXPECT guest "the avatar's projectile ends here without a blast"
	REJECT guest "explosion here: .*culprit the avatar"	# the avatar's own copy of the rocket blowing up here as well: a second blast (and damage) per rocket
	REJECT guest "vitals guest: health [0-9]?[0-9] "	# below 100
}
scn_look(){	# the guest sweeps its head: the host's avatar of it looks the same way
	RUN -t 45 -d "host:look 1 .*looking 1" -g "COOP_LOOK=+1000"
	EXPECT host "avatar aim 0 .* look 1 .*looking 1"
}

# --- horns: a player's held horn is one blast on the other side; the car the guest drives honks from the guest's button
scn_horn(){	# the host honks in its car: the guest's mirror of it holds the horn
	RUN -t 50 -d "guest:held 1" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_HORN=+7500"
	EXPECT guest "mirror [0-9]+ horn [0-9]+ held 1"
}

scn_horn_guest(){	# the guest drives and honks: the host's copy of its car honks
	RUN -t 55 -d "host:guest car horn timer 1" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0" -g "COOP_REALENTER=+2500 COOP_KEY=1 COOP_KEYSIDE=here COOP_HORN=+8000"
	EXPECT host "guest horn on"
	EXPECT host "guest car horn timer 1"
}

scn_horn_hostbutton(){	# the host presses its horn button on foot while the guest drives: the guest's car stays quiet
	RUN -t 55 -d "host:guest car horn timer 0#8" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HORN=+5000" -g "COOP_REALENTER=+2500 COOP_KEY=1 COOP_KEYSIDE=here"
	EXPECT host "guest car horn timer 0"
	REJECT host "guest car horn timer [1-9]"
}

# --- story missions 1-10 (Luigi, Joey) walked through their real scripts with COOP_STEPS (cooptest_steps.cpp: tp/enter/kill/... per side,
# "@off" = the host's mission script waits at that offset of tools/scmdec.py's listing (the loop's WAIT), "@cue:n" = the host's cue:n step).
# Mission 19 (Give Me Liberty + Luigi's Girls) is the one the test world starts in; the others are launched over it (launch:n).
# The _guest variants let the guest do the driving, killing and delivering (either-player script checks, mission cars it drives);
# its car is warped by the host (tpguest), as a script would, since a guest warping its own car is pulled back by the host's older position.
mission_run(){	# name secs hostenv guestenv
	RUN -t $2 -d "host:mission passed: $1|mission failed" -h "COOP_MISSIONLOG=1 COOP_MISSIONPEDS=1 COOP_GOD=1 COOP_AUDIT=1 $3" -g "COOP_GOD=1 COOP_NOFOLLOW=1 COOP_AUDIT=1 $4"
	EXPECT host "mission passed: $1"
	REJECT host "mission failed"
	REJECT guest "DESYNC"
	EXPECT guest "text from host"
}
scn_mission_lm1(){ mission_run LM1 240 "COOP_STEPS=+1000:tp:813,-945,36.5;@2699:enter;@3904:tp:874.7,-307.5,8.5;@8783:tp:906,-425.6,15;@12486:enter;@12592:tp:1139,-593,14.5;@13393:tp:906,-425.6,15"; }
scn_mission_lm1_guest(){	# the guest fetches Misty in the Kuruma (the host's car is any car it sits in; Misty boards the guest's car)
	mission_run LM1 240 "COOP_STEPS=+1000:tp:813,-945,36.5;@2699:enter;@3904:tp:874.7,-307.5,8.5;@8783:tp:906,-425.6,15;@12592:cue:1;~5000:tpguest:1139,-593,14.5;@13393:tpguest:906,-425.6,15" \
	    "COOP_STEPS=@cue:1:tp:900,-420,15;~2000:enter"
	EXPECT host "script check satisfied by the guest"
}
scn_mission_lm2(){ mission_run LM2 200 "COOP_STEPS=+1000:launch:20;@1539:tp:917.2,-425.2,14.5;~4000:tp:1399,-837,11.5;~4000:kill:1:m=54;@2333:enter;@2536:tp:924.8,-375,10.3,0;~3000:tp:924.8,-361.3,10.3,0;@2953:tp:1094,-574.4,14,90;~1500:drive:2600:200;~2000:exit;~4000:tp:1089,-574,14"; }
scn_mission_lm2_guest(){	# the guest kills the dealer, takes his car through the Pay 'n' Spray and into Luigi's garage
	mission_run LM2 200 "COOP_STEPS=+1000:launch:20;@1539:tp:917.2,-425.2,14.5;~2000:cue:1;@2333:cue:2;@2536:tpguest:924.8,-375,10.3,0;~3000:tpguest:924.8,-361.3,10.3,0;@2953:tpguest:1094,-574.4,14,90;~4000:cue:3;~6000:cue:4;~4000:cue:5" \
	    "COOP_STEPS=@cue:1:tp:1399,-837,11.5;~4000:kill:1:m=54;@cue:2:enter;@cue:3:drive:2600:200;@cue:4:exit;@cue:5:tp:1089,-574,14"
	EXPECT host "script check satisfied by the guest"
}
scn_lm2_dealer_anims(){	# Don't Spank Ma Bitch Up: the dealer by his Stallion chats, then comes at the host; the guest watches from 6 m (its mirror slid)
	RUN -t 90 -d "host:test: dealer_watched" -h "COOP_TRUTHLOG=1 COOP_MISSIONLOG=1 COOP_MISSIONPEDS=1 COOP_GOD=1 COOP_STEPS=+1000:launch:20;@1539:tp:917.2,-425.2,14.5;~3000:cue:1;~4000:tp:1388,-838,11.5;~20000:say:dealer_watched" -g "COOP_TRUTHLOG=1 COOP_GOD=1 COOP_NOFOLLOW=1 COOP_STEPS=@cue:1:tp:1394,-826,11.5"
	EXPECT host "test: dealer_watched"
	REJECT guest "DESYNC"
}
scn_mission_lm3(){ mission_run LM3 180 "COOP_STEPS=+1000:launch:21;@1493:tp:915,-430,15,0;~500:spawn:kuruma;~1000:enter;@1591:tp:937.9,-259.8,5,0;@1883:horn:4000;@3442:tp:1196,-874,14.5"; }
scn_mission_lm3_guest(){	# the guest drives Misty: the script's horn check and the stopped-at-the-clinic check see the guest
	mission_run LM3 180 "COOP_STEPS=+1000:launch:21;@1493:spawn:kuruma:915,-425,0;~500:cue:1;~5000:tpguest:937.9,-259.8,5,0;@1883:cue:2;@3442:tpguest:1196,-874,14.5" \
	    "COOP_STEPS=@cue:1:tp:915,-430,15,0;~2500:enter;@cue:2:horn:4000"
	EXPECT host "script check satisfied by the guest"
}
scn_mission_lm4(){ mission_run LM4 150 "COOP_STEPS=+1000:launch:22;@1723:tp:1080.5,-396,15;~3000:kill:2:far:m=14,9"; }
scn_mission_lm5(){ mission_run LM5 420 "COOP_STEPS=+1000:launch:23;@2170:tp:1000,-870,-100,0;~500:spawn:kuruma;~1000:enter;~1500:tp:873,-482,-100,0;~10000:tp:1000,-879.5,-100,0;~10000:tp:1243,-336,-100,0;~10000:tp:1000,-879.5,-100,0;~10000:tp:1363,-798,-100,0;~10000:tp:1000,-879.5,-100,0;~10000:tp:978,-754,-100,0;~10000:tp:1000,-879.5,-100,0;~10000:tp:1096,-973,-100,0;~10000:tp:1000,-879.5,-100,0;~10000:tp:1234,-511,-100,0;~10000:tp:1000,-879.5,-100,0;~10000:tp:919,-90,-100,0;~10000:tp:1000,-879.5,-100,0;~10000:tp:1206,23,-100,0;~10000:tp:1000,-879.5,-100,0"; }
scn_mission_jm1(){ mission_run JM1 200 "COOP_STEPS=+1000:launch:24;@1623:tp:1336,-456,-100;~500:enter;@1806:tp:1281.3,-105.8,14.2,0;@2542:tp:1336,-461,50,90;~2500:fire;~1500:exit;~3000:tp:1358,-440,50"; }
scn_mission_jm2(){ mission_run JM2 150 "COOP_STEPS=+1000:launch:25;@1406:tp:1080.5,-396,-100;~3000:tp:985,-712,-100;@2372:kill:4:far"; }
scn_mission_jm3(){ mission_run JM3 180 "COOP_STEPS=+1000:launch:26;@1139:hitcar:100:far;~1500:hitcar:200:far;~1500:hitcar:200:far;@2167:tocar;~500:enter;~1500:tp:1445.2,-793.8,11.5,0;~1500:exit;~4000:tp:1453,-794,11.5"; }
scn_mission_jm3_guest(){	# the guest wrecks the Securicar's armour and parks it in the mission garage
	mission_run JM3 180 "COOP_STEPS=+1000:launch:26;@1139:cue:1;@2167:cue:2;~3000:tpguest:1445.2,-793.8,11.5,0;~1500:cue:3;~4000:cue:4" \
	    "COOP_STEPS=@cue:1:tp:1070,-810,-100;~2500:hitcar:100:far;~1500:hitcar:200:far;~1500:hitcar:200:far;@cue:2:tocar:securica;~500:enter;@cue:3:exit;@cue:4:tp:1453,-794,11.5"
	EXPECT host "script check satisfied by the guest"
}
scn_mission_jm4(){ mission_run JM4 240 "COOP_STEPS=+1000:launchmenu:27;@2962:tp:840.5,-670.5,15,0;@5112:kill:4:far:m=12,13;@5367:kill:4:far:m=12,13;@5684:kill:4:far:m=12,13;@6060:tp:1217.6,-328.7,26,0"; }
scn_mission_jm5(){ mission_run JM5 180 "COOP_STEPS=+1000:launch:28;@1162:tp:867,-989,-100;~500:enter;@1848:tp:1142.75,51.2,-100,0;~1500:exit;~4000:tp:1140,72,-100"; }
scn_mission_jm5_guest(){	# the guest drives the Manana to the crusher and gets out
	mission_run JM5 180 "COOP_STEPS=+1000:launch:28;@1162:kill:2:far:m=11;~500:cue:1;@1848:tpguest:1142.75,51.2,-100,0;~1500:cue:2;~4000:cue:3" \
	    "COOP_STEPS=@cue:1:tp:867,-989,-100;~2500:enter;@cue:2:exit;@cue:3:tp:1140,72,-100"
	EXPECT host "script check satisfied by the guest"
}

# --- story missions 1-10 (Luigi, Joey): script checks and mission cars the guest takes part in
scn_guest_profile_running(){	# the guest picks up an uzi: its profile on disk has it within a few seconds, and again when the link drops
	RUN -t 50 -d "guest:link lost|host gone" -h "COOP_DROPLINK=+12000" -g "COOP_GIVEWEAPON=+3000 COOP_FRESHPROFILE=1"
	EXPECT guest "test: given an uzi with 300 rounds"
	EXPECT guest "guest profile saved: .* 1 weapons with 300 ammo, armour 50" 2	# when it changed, and when the link dropped
}
scn_mission_select(){	# the CO-OP page's mission select: Drive Misty For Me (III) / The Party (VC) picked and started on the host; the guest gets its cutscene; the page grabbed
	if [ "$gkey" = vc ]; then	# the plugin sends a script's 8-character names in lower case (vc/script.cpp), as the exe's files are named
		RUN -t 60 -d "guest:cutscene replay [0-9]+: type 1 law_1a;host:frame dumped#3" -h "COOP_MENUMISSION=0@+2000 COOP_MISSIONLOG=1 COOP_PAUSEMENU=+12000 COOP_MENUCOOP=1 $(SHOT host +13000,30,3)" -g "COOP_AUDIT=1"
		EXPECT host "test: menu mission 0 \\(LAW_1\\) picked"
		EXPECT host "mission 3 launched"
		EXPECT host "mission script lawyer1 at"
		EXPECT guest "cutscene replay [0-9]+: type 1 law_1a"
		return
	fi
	RUN -t 60 -d "guest:cutscene replay [0-9]+: type 1 L3_DM;host:frame dumped#3" -h "COOP_MENUMISSION=2@+2000 COOP_MISSIONLOG=1 COOP_PAUSEMENU=+12000 COOP_MENUCOOP=1 $(SHOT host +13000,30,3)" -g "COOP_AUDIT=1"
	EXPECT host "test: menu mission 2 \\(LM3\\) picked"
	EXPECT host "mission 21 launched"
	EXPECT host "mission script luigi3 at"
	EXPECT guest "cutscene replay [0-9]+: type 1 L3_DM"
}
scn_pausemenu_shot(){	# the pause menu with the co-op entries, grabbed on both sides (look at tools/out/scn-pausemenu_shot-*.png)
	RUN -t 30 -d "guest:frame dumped#3" -h "COOP_PAUSEMENU=+1500 $(SHOT host +2500,30,3)" -g "COOP_PAUSEMENU=+1500 $(SHOT guest +2500,30,3)"
	EXPECT host "frame dumped"
}
scn_radar_friend_arrow_shot(){	# the other player on the radar: an arrow turned to its heading, not a dot (look at tools/out/scn-radar_friend_arrow_shot-*.png; the user, 2026-12-04)
	RUN -t 30 -d "guest:frame dumped#2;host:radar: the other player drawn;guest:radar: the other player drawn" -h "COOP_DROPMISSION=eight $(SHOT host +5000,30,2)" -g "COOP_STEPS=+1000:toother:30,20 $(SHOT guest +5000,30,2)"
	EXPECT host "radar: the other player drawn as an arrow"
	EXPECT guest "radar: the other player drawn as an arrow"
}

scn_pausemenu_coop_shot(){	# the pause menu's CO-OP page (look at tools/out/scn-pausemenu_coop_shot-host.*.png: every row fits, PACKAGE HINT among them)
	RUN -t 30 -d "host:frame dumped#2" -h "COOP_PAUSEMENU=+1500 COOP_MENUCOOP=1 $(SHOT host +2500,30,2)"
	EXPECT host "frame dumped"
}
scn_checklist_shot(){	# the pause menu's 100% checklist page: the guest shows the host's flags (two story missions, three Portland cars, Diablo Destruction, seven Staunton fires), finished rows read DONE, one-offs their island (tools/out/scn-checklist_shot-*.png)
	if [ "$gkey" = vc ]; then	# Vice City: two story missions, Hotring, three robberies (one-offs show their district)
	RUN -t 30 -d "guest:frame dumped#2;host:frame dumped#2" -h "COOP_SCMVARS=224=1,225=1,1597=1,1531=3 COOP_PAUSEMENU=+1500 COOP_MENUCOOP=checklist $(SHOT host +2500,30,2)" -g "COOP_PAUSEMENU=+1500 COOP_MENUCOOP=checklist $(SHOT guest +2500,30,2)"
	EXPECT host "checklist STORY MISSIONS 2/56"
	EXPECT guest "checklist STORY MISSIONS 2/56"
	EXPECT guest "checklist HOTRING 1/1"
	EXPECT guest "checklist STORES ROBBED 3/15"
	return
	fi
	RUN -t 30 -d "guest:frame dumped#2;host:frame dumped#2" -h "COOP_SCMVARS=248=1,249=1,931=1,932=1,933=1,409=1,410=1,411=1,412=1,378=1,379=1,380=1,381=1,1083=20,1084=20,1085=7,1075=20,1076=20,1077=20,1078=70,395=100 COOP_PAUSEMENU=+1500 COOP_MENUCOOP=checklist $(SHOT host +2500,30,2)" -g "COOP_PAUSEMENU=+1500 COOP_MENUCOOP=checklist $(SHOT guest +2500,30,2)"
	EXPECT host "checklist STORY MISSIONS 2/65"
	EXPECT guest "checklist STORY MISSIONS 2/65"
	EXPECT guest "checklist PORTLAND IMPORT-EXPORT 3/16"
	EXPECT guest "checklist FIREFIGHTER SHORESIDE \(IN TOTAL\) 7/20"
	EXPECT guest "checklist DIABLO DESTRUCTION 1/1"
}
scn_islands_apart(){	# the host in Portland, the guest drives down the Shoreside runway: the host's copy of its car stays on the runway (with one island's collision it fell through the world)
	RUN -t 60 -d "host:guest vehicle at .* speed (0\\.[3-9]|[1-9])#5" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=-1373,-978,11,270 COOP_AUDIT=1" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3000 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+5000 COOP_AUDIT=1"
	EXPECT host "guest vehicle at -1[0-9]{3}\\.[0-9] -9[0-9]{2}\\.[0-9] z (9|1[0-4])\\.[0-9] speed (0\\.[3-9]|[1-9])"	# driving on the runway, on the host too
	REJECT host "guest vehicle at .* z -[0-9]"
	REJECT guest "own car up .* at .* -[0-9]+\\.[0-9] turret"
}
scn_script_warp_guest_car(){	# a script warps the host into the car the guest drives (WARP_PLAYER_INTO_CAR): the guest gets out, the host drives
	RUN -t 50 -d "guest:pulled out of the vehicle by the host#1" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SCRIPTWARP=+7000 COOP_AUDIT=1" -g "COOP_ENTERCAR=+2500 COOP_AUDIT=1"
	EXPECT host "script warps the host into the guest's driver seat"
	EXPECT host "test: host warped into vehicle as the script would \\(driver host\\)"
	EXPECT guest "pulled out of the vehicle by the host"
	REJECT guest "DESYNC"
}
scn_script_kill_host(){	# control for script_kill_guest: the same order against the host hurts the host
	RUN -t 45 -d "host:host health [0-9]?[0-9]," -h "COOP_SPAWNPED=+1000 COOP_SCRIPTKILL=+4000 COOP_SCRIPTKILLHOST=1" -g "COOP_GOTO=flat,30,0"
	EXPECT host "test: script kill objective on the host"
	EXPECT host "host health [0-9]?[0-9],"
}
scn_shooting_script(){	# the guest fires: the script's IS_PLAYER_SHOOTING (the Ammu-Nation tutorial) sees it
	RUN -t 50 -d "host:script shooting check 1" -h "COOP_TESTSHOOTCHECK=1" -g "COOP_AIM=+3000 COOP_AIMFIRE=15"
	EXPECT host "test: script shooting check 1"
}
scn_companion_with_host(){	# a mission ped (8-Ball) rides in the host's car while the guest drives another: the guest passes no script locate (its car took Cipriani's markers while Toni sat with the host)
	RUN -t 60 -d "host:locates: the guest does not count" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNNPC=1 COOP_SPAWNAT2=1312,-862,15,0 COOP_HOSTWALK=+2500 COOP_TESTLOCATE=1" -g "COOP_ENTERCAR=+4000"
	EXPECT host "test: guest counts for locates 1"
	EXPECT host "locates: the guest does not count while eight rides with the host"
	EXPECT host "test: guest counts for locates 0"
}
scn_runover_seated(){	# a run-over of a ped already riding in the guest's car is not applied on the host (a taxi fare knocked down inside the seat held the guest)
	RUN -t 50 -d "host:guest's car ran over ped" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNNPC=1" -g "COOP_ENTERCAR=+2500 COOP_RUNOVERSEATED=+7000"
	EXPECT guest "test: run-over of seated mirror ped"
	EXPECT host "guest's car ran over ped [0-9]+: not applied, it is in that car"
	REJECT host "guest's car ran over ped [0-9]+: health"
}
scn_companion_with_guest(){	# the mission ped rides in the guest's car: the guest's locates count
	RUN -t 50 -d "host:guest took seat" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNNPC=1 COOP_TESTLOCATE=1" -g "COOP_ENTERCAR=+2500"
	EXPECT host "guest took seat 0 of vehicle"
	EXPECT host "test: guest counts for locates 1"
	REJECT host "locates: the guest does not count"
}
scn_stopped_script(){	# the guest walks 3 s: the script's IS_PLAYER_STOPPED asked of the guest (its stand-in) says moving, then stopped again
	RUN -t 40 -d "host:guest stopped check 0;host:guest stopped check 1#2" -h "COOP_TESTSTOPCHECK=1" -g "COOP_WALK=+3000"
	EXPECT host "test: guest stopped check 0"
	EXPECT host "test: guest stopped check 1" 2
}
scn_avatar_knockdown(){	# the engine knocks the host's avatar down on the guest (a door, a bump) while the host stands: it does not stay lying there
	RUN -t 40 -d "guest:avatar 3 s after" -g "COOP_KNOCKAVATAR=+4000"
	EXPECT guest "test: avatar knocked down"
	EXPECT guest "test: avatar 3 s after the knock-down: fall anim blend 0\\.00"
}
scn_script_weapon_guest(){	# a mission gives the player a weapon (GIVE_WEAPON_TO_PLAYER, SET_CURRENT_PLAYER_WEAPON): the guest gets it too
	RUN -t 40 -d "guest:script weapon [0-9]+ for the guest: in hand" -h "COOP_SCRIPTGIVE=+3000"
	EXPECT host "test: script gave the player a sniper rifle"
	EXPECT guest "script weapon 7 for the guest: given, ammo now 20"
	EXPECT guest "script weapon 7 for the guest: in hand"
}
scn_script_player_guest(){	# a mission's SET_PLAYER_HEALTH, ADD_ARMOUR_TO_PLAYER, ADD_AMMO_TO_PLAYER, REMOVE_ALL_PLAYER_WEAPONS and CLEAR_WANTED_LEVEL reach the guest too
	RUN -t 40 -d "guest:script weapons removed for the guest" -h "COOP_SCRIPTPLAYER=+5000 COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=3 COOP_KEEPWANTED=1" -g "COOP_KEEPWANTED=1"
	EXPECT host "test: script health, armour, ammo, weapon removal and wanted clear sent"
	EXPECT host "script cleared the wanted level: the guest's too"
	EXPECT guest "script health 77 for the guest"
	EXPECT guest "script armour \\+40 for the guest: now [0-9]+"
	EXPECT guest "script ammo \\+25 of weapon 2 for the guest"
	EXPECT guest "script weapons removed for the guest"
}
scn_script_car_guest(){	# SET_CAR_PROOFS/STRONG/WATERTIGHT/HEALTH/ALL_CARS_CAN_BE_DAMAGED on the car the guest drives, and the radio/music/rubbish/camera/brakes/wanted commands, reach the guest
	RUN -t 50 -d "guest:script brakes 1 for the guest's car" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNHEADING=270 COOP_SCRIPTCAR=+7000" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500"
	EXPECT host "test: script car commands, radio, rubbish, brakes and wanted commands sent"
	EXPECT host "script wanted command 0 \\(2\\) for the guest: level now 2"
	EXPECT host "script wanted command 3 \\(1\\)"
	EXPECT host "script wanted command 4 \\(1\\)"
	EXPECT guest "script car proofs 13 for the car the guest drives \\(proofs 10110 strong 0"
	EXPECT guest "script car flag 0? ?1 for the car the guest drives"
	EXPECT guest "script car health 777 for the car the guest drives .*health 777"
	EXPECT guest "script: the guest's car can be damaged 0"
	EXPECT guest "script radio channel 3 for the guest"
	EXPECT guest "script music fade 0 for the guest"
	EXPECT guest "script rubbish 0 for the guest"
}
scn_object_flags_guest(){	# SET_OBJECT_COLLISION / FLASH_OBJECT on a mission object: the guest's copy follows
	RUN -t 40 -d "guest:world object .*collision 0 visible 0 blip 1 damaged 1 from the host" -h "COOP_OBJFLAGS=+4000"
	EXPECT host "test: script object without collision, hidden, flashing"
	EXPECT guest "world object .*collision 0 visible 0 blip 1 damaged 1 from the host"
}
scn_nodrag_guest(){	# SET_CHAR_CANT_BE_DRAGGED_OUT on a ped: its mirror on the guest carries the flag
	RUN -t 40 -d "guest:cannot be dragged out: 1" -h "COOP_SPAWNPED=+1000 COOP_NODRAG=+4000"
	EXPECT host "test: ped set to not be dragged out of cars"
	EXPECT guest "mirror ped [0-9]+ cannot be dragged out: 1"
}
scn_clear_text_guest(){	# CLEAR_HELP / CLEAR_THIS_BIG_PRINT: a text the host's script clears early goes from the guest's screen too
	RUN -t 40 -d "guest:help text cleared on the host" -h "COOP_TESTCLEARTEXT=+2000"
	EXPECT host "test: big and help text shown"
	EXPECT host "test: big and help text cleared"
	EXPECT guest "big text [0-9] cleared on the host"
	EXPECT guest "help text cleared on the host"
}
scn_text_audience(){	# a text tagged for the host alone never reaches the guest; one for the guest alone is sent and not drawn on the host
	RUN -t 40 -d "host:guest-only big text drawn on the host" -h "COOP_TESTTEXTFOR=+2000" -g "COOP_AUDIT=1"
	EXPECT host "guest-only big text drawn on the host: 0, host-only drawn: 1"
	EXPECT guest "text from host: kind 1 style 4"
	REJECT guest "text from host: kind 1 style 3"
}
scn_script_misc_guest(){	# SET_PLAYER_NEVER_GETS_TIRED, SET_GET_OUT_OF_JAIL_FREE, SET_FREE_HEALTH_CARE, SET_WANTED_MULTIPLIER, SET_FBI/ARMY_REQUIRED, SET_CHAR_BLEEDING reach the guest
	RUN -t 40 -d "guest:mirror ped [0-9]+ bleeding: 1" -h "COOP_SPAWNPED=+1000 COOP_SCRIPTMISC=+4000 COOP_KEEPWANTED=1"
	EXPECT host "test: side-mission commands sent"
	EXPECT host "script wanted command 6 \\(1\\)"
	EXPECT host "script wanted command 7 \\(1\\)"
	EXPECT host "script wanted command 5 \\(0\\)"
	EXPECT guest "script infinite sprint 1 for the guest"
	EXPECT guest "script get out of jail free 1 for the guest"
	EXPECT guest "script free health care 1 for the guest"
	EXPECT guest "mirror ped [0-9]+ bleeding: 1"
}
scn_pacman_touch_guest(){	# the guest drives over a power pill (Big'n'Veiny) and into a box (IS_PLAYER_TOUCHING_OBJECT): both count for the host's script
	RUN -t 70 -d "host:guest touches the box" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNHEADING=270 COOP_PACPILL=+5500" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+7000"
	EXPECT host "test: pill and box ahead of the guest's car"
	EXPECT host "test: pill eaten \\(1\\)"
	EXPECT host "test: the guest touches the box"
}
# --- animation sweeps: every standard anim played in turn on one ped, its copy on the other side watched (tools/anim-sweep.py pairs them)
# Each sweep plays anims 4..172 one after another (about 400 s): four slices run as separate scenarios, side by side
ANIMSWEEP_SLICE(){	# who (npc|host|guest) slice 1-4
	local from=$(( 4 + ($2 - 1) * 43 )) to=$(( 4 + $2 * 43 - 1 )) side=host who=hostplayer h="" g=""
	case $1 in
		npc) h="COOP_SPAWNPED=+1000 COOP_ANIMSWEEP=npc"; who=npc;;
		host) h="COOP_ANIMSWEEP=me";;
		guest) g="COOP_ANIMSWEEP=me"; side=guest; who=guestplayer;;
	esac
	local sweep="COOP_ANIMSWEEP_AT=+3000 COOP_ANIMSWEEP_FROM=$from COOP_ANIMSWEEP_TO=$to"
	[ -n "$h" ] && h="$h $sweep" || g="$g $sweep"
	RUN -t 200 -d "$side:anim sweep done" -h "$h COOP_ANIMWATCH=1 COOP_GOD=1" -g "$g COOP_ANIMWATCH=1 COOP_GOD=1"
	EXPECT $side "test: anim sweep done"
	ANIMSWEEP $who
}
for w in npc host guest; do for k in 1 2 3 4; do eval "scn_anim_sweep_${w}_$k(){ ANIMSWEEP_SLICE $w $k; }"; done; done	# a host street ped's mirror on the guest; the host's player's avatar on the guest; the guest's player's avatar on the host
# --- behaviour sweeps: the engine's own actions (falls, hits, fights, dives...) on one ped, its copy watched the same way
scn_behave_sweep_npc(){
	RUN -t 120 -d "host:behaviour sweep done" -h "COOP_SPAWNPED=+1000 COOP_BEHAVESWEEP=npc COOP_BEHAVESWEEP_AT=+4000 COOP_ANIMWATCH=1 COOP_GOD=1" -g "COOP_ANIMWATCH=1"
	EXPECT host "test: behaviour sweep done"
	ANIMSWEEP npc
}
scn_behave_sweep_host(){
	RUN -t 90 -d "host:behaviour sweep done" -h "COOP_BEHAVESWEEP=me COOP_BEHAVESWEEP_AT=+4000 COOP_ANIMWATCH=1" -g "COOP_ANIMWATCH=1"
	EXPECT host "test: behaviour sweep done"
	ANIMSWEEP hostplayer
}
scn_behave_sweep_guest(){
	RUN -t 90 -d "guest:behaviour sweep done" -h "COOP_ANIMWATCH=1" -g "COOP_BEHAVESWEEP=me COOP_BEHAVESWEEP_AT=+4000 COOP_ANIMWATCH=1"
	EXPECT guest "test: behaviour sweep done"
	ANIMSWEEP guestplayer
}
scn_friendly_fire_host(){	# the host punches the guest face to face: the guest's game takes each blow (reaction and health)
	RUN -t 45 -d "guest:hit [0-9]+ taken from the host's game#3" -h "COOP_PUNCH=+3500 COOP_PUNCHUNTIL=+15000" -g "COOP_TELEPORT=1300,-873.9,15,180 COOP_TELEPORT_AT=+1500 COOP_VITALS=1 COOP_HITLOG=1"
	EXPECT host "hit on the guest's avatar: weapon 0 .*this player"
	EXPECT guest "hit [0-9]+ taken from the host's game: weapon 0 .*its player\\), health ([0-9]+) -> ([0-9]+), armour ([0-9]+) -> ([0-9]+)" 3
	REJECT guest "taken from the host's game: .*health 100 -> 100, armour ([0-9]+) -> \\1$"	# each blow costs health or armour
}
scn_friendly_fire_guest(){	# the guest punches the host: the host's game takes each blow
	RUN -t 45 -d "host:hit [0-9]+ taken from the guest's game#2" -h "COOP_VITALS=1 COOP_HITLOG=1 COOP_DAMAGEABLE=1 COOP_ANIMWATCH=1" -g "COOP_TELEPORT=1300,-873.9,15,180 COOP_TELEPORT_AT=+1500 COOP_PUNCH=+3500 COOP_PUNCHUNTIL=+15000"
	EXPECT guest "hit on the host's avatar: weapon 0 .*this player"
	EXPECT host "hit [0-9]+ taken from the guest's game: weapon 0 .*its player\\), health ([0-9]+) -> ([0-9]+)" 2
	REJECT host "taken from the guest's game: .*health 100 -> 100, armour ([0-9]+) -> \\1$"
}
scn_pause_linked(){	# the host opens the pause menu: the world goes on for both (no timeout), the guest's avatar keeps moving there
	RUN -t 30 -h "COOP_PAUSEMENU=+3000" -g "COOP_WALK=+6000"
	EXPECT host "test: menu open, game time" 8
	REJECT host "timeout, silent"
	REJECT guest "timeout, silent|host restarted"
}
scn_avatar_in_parked_car(){	# the guest stands where the host's parked car is here (its own copy of the car stood clear): the car is not shoved about
	RUN -t 40 -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500" -g "COOP_TELEPORT=1300.6,-868.2,15,0 COOP_TELEPORT_AT=+9000"
	EXPECT host "player seated at wall"
	REJECT host "STUCK: Final Step"
	REJECT host "guest car|up -0|up 0\\.[0-7]"
}
scn_horn_script(){	# the guest drives and honks: the script's IS_PLAYER_PRESSING_HORN (Drive Misty For Me, at the clinic) sees it
	RUN -t 55 -d "host:script horn check 1" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_TESTHORNCHECK=1" -g "COOP_REALENTER=+2500 COOP_KEY=1 COOP_KEYSIDE=here COOP_HORN=+8000"
	EXPECT host "test: script horn check 1"
}

scn_onlyplayer_guestcar(){	# a mission car only the player may damage (Pump-Action Pimp, Van Heist): the guest ramming it with its own car counts
	RUN -t 70 -d "host:only-player car damaged" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1328,-985,11,270 COOP_ONLYPLAYER=+3000" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+6000"
	EXPECT host "test: second car is only damaged by the player"
	EXPECT host "test: only-player car damaged, health [0-9]+"
}

scn_cleararea_guestcar(){	# a script's CLEAR_AREA around the guest's car (mission cutscene starts): the car stays, like the host's own would
	RUN -t 50 -d "host:area cleared around the guest's car" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_CLEARAREA=+8000" -g "COOP_ENTERCAR=+2500"
	EXPECT host "test: area cleared around the guest's car: car kept"
	REJECT guest "DESYNC|left vehicle"
}

scn_sidemission_guest(){	# the guest in a taxi presses the side-mission key: the host's taxi script runs with the guest as the player, and ends when the guest gets out
	RUN -t 90 -d "host:side mission ended" -h "COOP_STEPS=+500:launch:-1 COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNMODEL=taxi" -g "COOP_ENTERCAR=+2500 COOP_MISSIONKEY=+8000 COOP_REALEXIT=+25000"
	EXPECT host "mission script dropped, none launched"
	EXPECT host "side mission 14 started by the guest"
	EXPECT host "side mission ended"
	REJECT host "player swap leaked|took the job"
	REJECT guest "DESYNC"
}

scn_taxi_both(){	# both players in taxis: the host starts a taxi job, then the guest its own beside it (both take fares at once); the guest ends its job, the host's ends with it (one shift, 2026-12-02)
	RUN -t 90 -d "host:side mission ended#2" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=taxi COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1228,-985,11,270 COOP_SPAWNMODEL2=taxi COOP_STEPS=+500:launch:-1;+3000:enter COOP_MISSIONKEY=+6000" -g "COOP_GOTO=runway,150,5 COOP_ENTERCAR=+2500 COOP_MISSIONKEY=+12000 COOP_REALEXIT=+30000 COOP_AUDIT=1"
	EXPECT host "side mission 14 started by the host"
	EXPECT host "taxi: a second job for the guest, beside the host's"
	EXPECT host "guest's side mission taxi at"	# the guest's job runs, as the guest
	EXPECT host "taxi: the second job ended: the host's ends with it"
	EXPECT host "side mission ended" 2
	REJECT host "player swap leaked|CRASH"
	REJECT guest "DESYNC|CRASH"
}
TAXIDEST_RUN(){	# $1 island 0-2, $2 host start x,y,z, $3 taxi spawn x,y,z,heading: every extra taxi destination of that island, a real fare each time (the test puts the taxi beside the customer, then stopped in the drop-off box)
	local list; list=$(seq -s, $(( $1 * 20 )) $(( $1 * 20 + 19 )))
	RUN -t 1200 -d "host:test: fare delivered at destination#20" -h "COOP_QUIET=0 COOP_TELEPORT=$2 COOP_STEPS=+500:launch:-1;+5500:enter COOP_TELEPORT2=$2 COOP_TELEPORT2_AT=+3000 COOP_SPAWNCAR=+3500 COOP_SPAWNMODEL=taxi COOP_SPAWNAT=$3 COOP_ENTERMODEL=taxi COOP_MISSIONKEY=+8500 COOP_TAXIDEST=$list COOP_TAXIDELIVER=+11500" -g "COOP_QUIET=0 COOP_TELEPORT=$2 COOP_NOFOLLOW=1"	# the dropped mission's end fades, moves the host (48 m in Staunton) and clears the area: the taxi comes after it; the guest stays put: following each test warp of the taxi, it stood at the customer's door by the third fare and the fare never boarded
	EXPECT host "taxi destination: extra $(( $1 * 20 + 19 )) "
	EXPECT host "test: fare delivered at destination 1[0-9][0-9] " 20
	REJECT host "test: no drop-off at destination"
	REJECT host "CRASH|player swap leaked"
}
scn_taxi_dest_portland(){ TAXIDEST_RUN 0 1300,-875,15 1300,-868,15,0; }	# the 20 extra Portland destinations, each delivered
scn_taxi_dest_staunton(){ TAXIDEST_RUN 1 -40,-801,26 -33,-801,26,0; }	# Belleville Park's west side: hotels and the park, peds about
scn_taxi_dest_shoreside(){ TAXIDEST_RUN 2 -476,5,6 -470,5,6,0; }	# Wichita Gardens, the projects
scn_taxi_both_fares(){	# both players in taxis in Portland with peds about: each job picks its own fare near its own driver
	RUN -t 120 -d "host:taxi fare for the guest;host:test: blip;guest:test: blip" -h "COOP_QUIET=0 COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=taxi COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNAT2=1050,-440,15,0 COOP_SPAWNMODEL2=taxi COOP_STEPS=+500:launch:-1;+3000:enter COOP_MISSIONKEY=+6000 COOP_LISTBLIPS=+30000" -g "COOP_QUIET=0 COOP_TELEPORT=1054,-440,15,90 COOP_ENTERCAR=+2500 COOP_MISSIONKEY=+12000 COOP_LISTBLIPS=+31000"
	EXPECT host "taxi: a second job for the guest, beside the host's"
	EXPECT host "taxi fare for the host: ped [0-9]+, [0-9]+ m from it"
	EXPECT host "taxi fare for the guest: ped [0-9]+, [0-9]+ m from it"
	EXPECT host "test: blip [0-9]+ type 2 .* \\(the host's job\\)"	# each job's fare blip is its driver's
	EXPECT host "test: blip [0-9]+ type 2 .* \\(the guest's job\\)"
	REJECT guest "test: blip [0-9]+ type [24] .* at 1[23][0-9][0-9] -[89][0-9][0-9]"	# the guest has no blip at the host's fare in the harbour
	REJECT host "player swap leaked|CRASH"
}
scn_taxi_shift_shared(){	# two taxi jobs share the shift's fares: the guest's job joins the host's running count (3), and a fare the guest drops off counts for both (4)
	RUN -t 60 -d "host:the shift's fares 4" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=taxi COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1228,-985,11,270 COOP_SPAWNMODEL2=taxi COOP_STEPS=+500:launch:-1;+3000:enter COOP_MISSIONKEY=+6000 COOP_TAXISHIFT=+9000 COOP_TAXIDROP=+20000" -g "COOP_GOTO=runway,150,5 COOP_ENTERCAR=+2500 COOP_MISSIONKEY=+12000"
	EXPECT host "taxi: a second job for the guest, beside the host's"
	EXPECT host "taxi: the shift's fares 3 \\(both drivers\\)"
	EXPECT host "taxi: the shift's fares 4 \\(both drivers\\)"
}
scn_taxi_destination_guest(){	# the guest's own taxi job: its customer boards and the guest gets the destination marker (it saw none)
	RUN -t 150 -d "host:taxi fare for the guest;guest:test: my taxi put beside;guest:test: taxi destination shot;guest:test: script draw [0-9]+ type 4 at" -h "COOP_QUIET=0 COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=taxi COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNAT2=1050,-440,15,0 COOP_SPAWNMODEL2=taxi COOP_STEPS=+500:launch:-1;+3000:enter COOP_MISSIONKEY=+6000 COOP_AUDIT=1 COOP_DRAWLOG=1" -g "COOP_QUIET=0 COOP_TELEPORT=1054,-440,15,90 COOP_ENTERCAR=+2500 COOP_MISSIONKEY=+12000 COOP_TAXIFETCH=+16000 COOP_AUDIT=1 COOP_SHOT=$root/tools/out/scn-$cur-guest"
	EXPECT guest "test: my taxi put beside the customer"
	EXPECT guest "test: taxi blip [0-9]+ type 4 display [23]"	# the destination: a coordinate blip (BLIP_COORD)
	EXPECT guest "test: script draw [0-9]+ type 4 at"	# and its ground marker: the drop-off is a radar-only blip (display 2) plus the locate's area highlight (draw type 4), not a 3D marker
}
scn_taxi_both_handover(){	# the same, but the host ends its job first: the guest's ends with it (one shift, 2026-12-02)
	RUN -t 90 -d "host:side mission ended#2" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=taxi COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1228,-985,11,270 COOP_SPAWNMODEL2=taxi COOP_STEPS=+500:launch:-1;+3000:enter;~24000:exit COOP_MISSIONKEY=+6000" -g "COOP_GOTO=runway,150,5 COOP_ENTERCAR=+2500 COOP_MISSIONKEY=+12000 COOP_AUDIT=1"
	EXPECT host "taxi: a second job for the guest, beside the host's"
	EXPECT host "taxi: the first job ended: the guest's ends with it"
	EXPECT host "taxi: the guest's dropped job cleans up as the guest's"
	REJECT host "player swap leaked|CRASH"
}
scn_vigilante_blips_guest(){	# the host's vigilante job: its target's blip reaches the guest's radar too (blips were the job driver's alone, as the taxi's)
	RUN -t 90 -d "guest:test: blip [0-9]+ type [24] sprite 0 display 3 colour 1" -h "COOP_QUIET=0 COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=police COOP_SPAWNAT=1300,-868,15,0 COOP_ENTERMODEL=police COOP_STEPS=+500:launch:-1;+3000:enter COOP_MISSIONKEY=+6000 COOP_LISTBLIPS=+25000" -g "COOP_QUIET=0 COOP_LISTBLIPS=+25000"
	EXPECT host "side mission 13 started by the host"
	EXPECT host "test: blip [0-9]+ type 2 .* display 3 colour 1"
	REJECT host "the host's job\\)"
	EXPECT guest "test: blip [0-9]+ type [24] sprite 0 display 3 colour 1"
}
scn_vigilante_partner_kills(){	# the host's vigilante job, the guest wrecks the target's car: it counts for the job (one target for both, 2026-12-02)
	RUN -t 90 -d "host:test: step 4 .*blips" -h "COOP_QUIET=0 COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=police COOP_SPAWNAT=1300,-868,15,0 COOP_ENTERMODEL=police COOP_STEPS=+500:launch:-1;+3000:enter;~18000:blips;~1000:guesthit:3000:wait;~15000:blips COOP_MISSIONKEY=+6000"
	EXPECT host "side mission 13 started by the host"
	EXPECT host "test: step guesthit: car"
	EXPECT host "side job: the guest wrecked car [0-9]+ .*: it counts for the job"
	EXPECT host "test: blips: [0-9]+ entity blips, [1-9][0-9]* gone since the last list"	# the criminal: the job moved on to another
}
scn_taxi_drop_guest_free(){	# the host's taxi drops a fare off (its script holds the player for the scene): the guest's controls stay free
	RUN -t 120 -d "host:test: fare delivered at destination" -h "COOP_QUIET=0 COOP_TELEPORT=1300,-875,15 COOP_STEPS=+500:launch:-1;+5500:enter COOP_TELEPORT2=1300,-875,15 COOP_TELEPORT2_AT=+3000 COOP_SPAWNCAR=+3500 COOP_SPAWNMODEL=taxi COOP_SPAWNAT=1300,-868,15,0 COOP_ENTERMODEL=taxi COOP_MISSIONKEY=+8500 COOP_TAXIDEST=0 COOP_TAXIDELIVER=+11500" -g "COOP_QUIET=0 COOP_TELEPORT=1300,-875,15 COOP_NOFOLLOW=1"
	EXPECT host "side mission 14 started by the host"
	EXPECT host "test: fare delivered at destination"
	REJECT guest "controls held by the host"
}
scn_paramedic_share(){	# both players in ambulances, the host's paramedic job: the guest's ambulance carries a patient (the job stays the host's)
	RUN -t 120 -d "host:ambulance: patient [0-9]+ carried by the guest" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=ambulan COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1228,-985,11,270 COOP_SPAWNMODEL2=ambulan COOP_STEPS=+500:launch:-1;+3000:enter COOP_MISSIONKEY=+6000" -g "COOP_GOTO=runway,150,5 COOP_ENTERCAR=+2500 COOP_PARAFETCH=+12000"
	EXPECT host "side mission 11 started by the host"
	EXPECT guest "test: my car put beside the patient"
	EXPECT host "ambulance: patient [0-9]+ carried by the guest"
	REJECT host "took the job|player swap leaked|CRASH"
	REJECT guest "DESYNC|CRASH"
}
scn_offroad_partner(){	# Patriot Playground started by the host (in a Patriot at its start): the guest's car put on the first checkpoint counts for it (the partner collects in off-road missions)
	RUN -t 120 -d "host:side mission 7: a checkpoint taken by the guest" -h "COOP_GOD=1 COOP_SPAWNCAR=+4000 COOP_SPAWNAT=1288,-650,13,0 COOP_SPAWNMODEL=landstal COOP_STEPS=+500:launch:-1;+2000:tp:1300,-650,-100,0;+10000:spawn:patriot;~1000:enter;+30000:tpguest:1391.69,-135,54.75" -g "COOP_GOD=1 COOP_ENTERCAR=+7000"
	EXPECT host "side mission 7 started by the host"
	EXPECT host "side mission 7: a checkpoint taken by the guest"
	REJECT host "player swap leaked"
	REJECT guest "DESYNC"
}

scn_sidemission_share(){	# the guest's taxi job, the host in a second taxi beside a fare: the host does not take the guest's job over any more (each driver runs a job of its own: taxi_both)
	RUN -t 60 -d "host:taxi fare for the guest" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=taxi COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1228,-985,11,270 COOP_SPAWNMODEL2=taxi COOP_STEPS=+500:launch:-1;+3000:enter COOP_SPAWNPED=+10000" -g "COOP_GOTO=runway,150,5 COOP_ENTERCAR=+2500 COOP_MISSIONKEY=+6000"
	EXPECT host "side mission 14 started by the guest"
	REJECT host "took the job"
	REJECT host "player swap leaked"
	REJECT guest "DESYNC"
}

scn_taxi_fare_guest_nearer(){	# the host's taxi job, its fare standing 4 m from the guest and 30 m from the taxi: the script's orders for the fare stay with the host (the side mission's player); they went to the nearer guest and the job ended (taxi_dest_portland, 2026-10-26)
	RUN -t 45 -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=taxi COOP_SPAWNHEADING=270 COOP_STEPS=+500:launch:-1;+3000:enter COOP_MISSIONKEY=+6000 COOP_SPAWNPED=+10000 COOP_SPAWNPEDAT=-1354,-989,11 COOP_AUDIT=1" -g "COOP_GOTO=runway,34,0"
	EXPECT host "side mission 14 started by the host"
	EXPECT host "taxi fare for the host"
	REJECT host "takes the guest for the player"
	REJECT host "side mission ended"
}

scn_carbomb_guest(){	# a timed bomb fitted in the car the guest drives (Mike Lips Last Lunch): the guest's car gun press activates it on the host
	RUN -t 50 -d "host:the guest activated the timed bomb" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_BOMBTEST=+6000" -g "COOP_ENTERCAR=+2500 COOP_CARGUN=+9000 COOP_AUDIT=1"
	EXPECT host "test: timed bomb fitted in the guest's car"
	EXPECT guest "text from host: kind 3"	# the guest reads that the bomb is armed (it armed it blind)
	EXPECT host "guest pressed the car gun in its car: arming the bomb here"
	EXPECT host "test: the guest activated the timed bomb"
}

# --- pager: the script's ADD_PAGER_MESSAGE runs on the host only; the guest's pager shows it too
scn_pager(){
	RUN -t 40 -d "guest:pager message PAGE_00 from the host;guest:frame dumped#6" -h "COOP_TESTPAGER=+1000" -g "$(SHOT guest +1000,30,6)"
	EXPECT host "test: pager message PAGE_00"
	EXPECT guest "pager message PAGE_00 from the host"
}

# --- windows (CGlass): the host's broken/cracked windows are broken here too; a window the guest breaks breaks on the host
# (COOP_GOTO=shop: west of the shop windows at x 1012..1035, y -418..-442 in Portland, facing them)
scn_glass_host(){
	RUN -t 45 -d "guest:broken from the host;guest:frame dumped#4" -h "COOP_GOTO=shop COOP_GLASSTEST=+1500 $(SHOT host +1500,10,3)" -g "COOP_GOTO=shop,0,-6 $(SHOT guest +1500,30,4)"
	EXPECT host "test: window"
	EXPECT guest "window .* broken from the host"
}
scn_glass_guest(){
	RUN -t 45 -d "host:broken here too" -h "COOP_GOTO=shop" -g "COOP_GOTO=shop,0,-6 COOP_GLASSTEST=+1500"
	EXPECT guest "guest broke window"
	EXPECT host "guest's window .* broken here too"
	REJECT host "no such object here"
}

# --- rampages: the host's CDarkel frenzy runs on the guest too (HUD, weapon handed out and back, pass/fail)
scn_rampage_pass(){
	RUN -t 50 -d "guest:frenzy status 2 .*weapon in hand 0" -h "COOP_TESTFRENZY=+1000 COOP_FRENZYEND=pass COOP_FRENZYLOG=1" -g "COOP_FRENZYLOG=1 $(SHOT guest +1500,40,4)"
	EXPECT guest "rampage from the host: weapon 2, 3 kills"
	EXPECT guest "frenzy status 1 kills 3 left 1[0-9]{4} ms, weapon in hand 2"
	EXPECT guest "rampage passed on the host"
	EXPECT guest "frenzy status 2 .*weapon in hand 0"
}
scn_rampage_guest_dies(){	# the guest dies in the host's rampage: it fails for both (a failure fails both players in every mission, 2026-12-02)
	RUN -t 50 -d "guest:frenzy status 3" -h "COOP_TESTFRENZY=+1000 COOP_FRENZYLOG=1 COOP_HURTAVATAR=+5000 COOP_HURTDMG=2500" -g "COOP_FRENZYLOG=1 COOP_VITALS=1"
	EXPECT host "rampage: the guest died: it fails for both"
	EXPECT guest "frenzy status 3"
}
scn_rampage_fail(){	# the 20 s run out: the host decides, the guest waits at 0:00 for it
	RUN -t 60 -d "guest:frenzy status 3 .*weapon in hand 0" -h "COOP_TESTFRENZY=+1000 COOP_FRENZYLOG=1" -g "COOP_FRENZYLOG=1"
	EXPECT guest "rampage from the host"
	EXPECT guest "rampage failed on the host"
	EXPECT guest "frenzy status 3 .*weapon in hand 0"
}

# --- stats and the guest's profile: its kills are its own (not the host's), saved when the host saves, back on the next join
scn_guest_kill_save(){
	RUN -t 50 -d "guest:guest profile saved: money [1-9][0-9]*, kills 1" -h "COOP_SPAWNPED=+500 COOP_TESTSAVE=+6000" -g "COOP_HITNPC=+3000 COOP_GIVEMONEY=5000 COOP_GIVEMONEY_AT=+1000"
	EXPECT host "guest's kill 1"
	EXPECT guest "guest kills now 1"
	EXPECT guest "guest profile saved: money [1-9][0-9]*, kills 1"
	local -x COOP_USERFILES_FROM; COOP_USERFILES_FROM=$(KEEPUSERFILES)	# the profile the first run saved
	RUN -t 60 -d "guest:guest profile loaded"
	EXPECT guest "guest profile loaded: money [1-9][0-9]*, kills 1"
}

# --- trains: the other player's avatar rides this game's own copy of the train it is on (waits for one: up to ~2 min)
scn_train(){	# the guest boards a train at the first El station: the host's avatar of it rides the host's copy
	RUN -t 150 -d "host:train log: .*avatar's at#20" -h "COOP_TRAINLOG=1" -g "COOP_TRAINRIDE=+500 COOP_TRAINLOG=1"
	EXPECT guest "test: riding train"
	MEDIAN host "avatar [a-z ]+ train [0-9]+, ([0-9.]+) m from the other player's" le 5
	EXPECT host "train log: .*avatar's at"
	MEDIAN host "train log: .*avatar's at .*avatar ([0-9.]+) m from it" le 12	# carried along at its door slot (~7 m from the carriage centre)
}
scn_train_together(){
	RUN -t 150 -d "host:avatar [a-z ]+ train;guest:avatar [a-z ]+ train" -h "COOP_TRAINRIDE=+500 COOP_TRAINLOG=1" -g "COOP_TRAINRIDE=+500 COOP_TRAINLOG=1"
	EXPECT host "test: riding train"
	EXPECT guest "test: riding train"
	MEDIAN host "avatar [a-z ]+ train [0-9]+, ([0-9.]+) m from the other player's" le 5
	MEDIAN guest "avatar [a-z ]+ train [0-9]+, ([0-9.]+) m from the other player's" le 5
}

# --- Dodo: the guest flies one of the host's Dodos from the airport runway (east-west at y -972)
scn_dodo(){	# full throttle, stick pulled from top speed: it lifts off (a hop with this input); the host's copy flies the same path
	RUN -t 70 -d "guest:frame dumped#8" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=dodo COOP_SPAWNHEADING=270" \
	    -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+2500 COOP_ENTERMODEL=dodo COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+3500 COOP_DRIVEPITCH=${DODOPITCH:-128} COOP_DRIVEPITCHFROM=${DODOFROM:-+11800} $(SHOT guest +11800,60,8)"
	EXPECT guest "test: guest entered mirror vehicle"
	EXPECT host "guest vehicle at .* z (1[3-9]|[2-9][0-9])\."	# 2+ m above the runway (z 11; uncapped it lifts less, both sides alike)
	MAXCMP host "guest vehicle at [-0-9. ]+ z ([0-9.]+)" guest "own car up [0-9.]+ health [0-9]+ at [-0-9.]+ [-0-9.]+ ([0-9.]+)" 2.0
	REJECT guest "snapped|DESYNC"
}

# --- world state: what the host's world does shows up on the guest (pickups, breakables, car damage, fires, explosions)
scn_pickup_host(){	# an uzi appears 6 m from the host, then is collected there: the guest shows it and takes it away again
	RUN -t 45 -d "guest:pickup gone on the host: model [0-9]+ .uzi" -h "COOP_PICKSPAWN=+1000 COOP_PICKREMOVE=+6000"	# the uzi's: the intro world's own pickups going ended the run before the collection
	EXPECT host "test: pickup .* created"
	EXPECT guest "pickup shown: "
	EXPECT host "test: uzi pickup collected on the host"
	EXPECT guest "pickup gone on the host: model [0-9]+ .uzi"
}
scn_pickup_guest(){	# the guest walks onto the host's pickup: the host's copy counts as collected
	RUN -t 45 -d "host:guest took pickup" -h "COOP_PICKSPAWN=+1000" -g "COOP_PICKLISTSTOP=+2500 COOP_TELEPORT2=1306,-875,15 COOP_TELEPORT2_AT=+3300"
	EXPECT guest "pickup shown: "
	EXPECT guest "pickup taken: model"
	EXPECT host "guest took pickup model"
}
scn_package_guest(){	# the guest picks up a hidden package: the host counts it for the PACKAGE script, the guest shows the host's count
	RUN -t 45 -d "host:guest found hidden package" -h "COOP_PICKSPAWN=+1000 COOP_PICKMODEL=package1 COOP_PICKTYPE=5" -g "COOP_PICKLISTSTOP=+2500 COOP_TELEPORT2=1306,-875,15 COOP_TELEPORT2_AT=+3300"
	EXPECT guest "pickup taken: model"
	EXPECT host "guest found hidden package [1-9][0-9]* of [1-9][0-9]*"
	REJECT host "All collectables"
}
scn_sendlogs(){	# the guest's SEND LOGS TO HOST: its log arrives whole on the host (game/guestlogs), also under lag
	RUN -t 40 -d "guest:LOGS SENT TO THE HOST" -g "COOP_SENDLOGS=+2000"
	EXPECT guest "sending 1 log file"
	EXPECT host "guest log 1 of 1 saved: guestlogs/.*(tjoin.*|last|coop-asi)\\.log \\([0-9]{5,} bytes\\)"
	EXPECT guest "LOGS SENT TO THE HOST"
}
scn_guestcar_damage_once(){	# a host explosion beside the car the guest drives: the guest's car loses what the host's copy took, once (the guest's own copy of the blast does nothing to it)
	RUN -t 45 -d "guest:my car took [0-9]+ damage on the host" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_BOOMGUESTCAR=+7000" -g "COOP_ENTERCAR=+2500 COOP_VITALS=1"
	EXPECT host "test: explosion beside the guest's car"
	EXPECT host "guest car hit for [0-9]+ here"
	EXPECT guest "my car took [0-9]+ damage on the host"
}
scn_guestcar_crash_damage(){	# the guest drives its car west out of the harbour yard into the wall: its health drops here and on the host's copy (the car it drove used to be undamageable)
	RUN -t 60 -d "host:guest vehicle at .* health [0-8][0-9]{2} " -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-866,15 COOP_SPAWNHEADING=90" -g "COOP_ENTERCAR=+2500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+5000"
	EXPECT guest "own car up .* health [0-8][0-9]{2} "
	EXPECT host "guest vehicle at .* health [0-8][0-9]{2} "
}
scn_guestcar_burns_out(){	# the guest's own car burning out blows up on the guest with it inside, the host's copy follows, the guest respawns once (only the side owning a car blows it up)
	RUN -t 80 -d "host:test: blip" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_LISTBLIPS=+40000" -g "COOP_ENTERCAR=+2500 COOP_BURNMYCAR=+6000 COOP_VITALS=1"
	EXPECT guest "test: my car's engine is burning"
	EXPECT host "guest's car is dead on the guest: blowing up the copy"
	EXPECT guest "guest respawned"	# and once only: the avatar left in the wrecked car at 0 health died again and the respawned guest with it (counted below)
}
scn_guestcar_blast_crowd(){	# the guest's own car burns out beside a ring of civilians: its blast on the host hurts them (the copy is blown up with the avatar as culprit, which hurts nobody)
	RUN -t 80 -d "host:blowing up the copy;guest:guest respawned" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNPED=+1000 COOP_SPAWNPEDAT=1296,-868,15 COOP_SPAWNPEDS=7" -g "COOP_ENTERCAR=+2500 COOP_BURNMYCAR=+6000 COOP_VITALS=1"
	EXPECT host "guest's car is dead on the guest: blowing up the copy"
	EXPECT host "test: crowd [0-9]+ alive \\([1-9][0-9]* hurt\\)|test: crowd [0-9]+ alive \\([0-9]+ hurt\\), [1-9][0-9]* dead"
}
scn_worldoff_guest_drives(){	# the guest drives while the host's world processing is off (a cutscene's SWITCH_WORLD_PROCESSING 0): its avatar stays in its car on the host
	RUN -t 50 -d "host:test: world processing on;host:seated avatar: .* m from the car#4" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_WORLDOFF=+6000,6000" -g "COOP_ENTERCAR=+2500 COOP_DRIVE=1 COOP_DRIVESTEER=60 COOP_DRIVEFROM=+6500"
	EXPECT host "test: world processing off"
	REJECT host "seated avatar: .* ([2-9]|[1-9][0-9]+)\\.[0-9]+ m from the car"	# it stood in the air where the car had been (25 m behind it after 6 s)
}
scn_script_moves_host_passenger(){	# the host rides in the guest's car when a mission starts (LUIGI2 puts the player at Luigi's first): the host goes alone, the guest's car stays
	RUN -t 60 -d "host:script moves the host out of the guest's car" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTENTER=+4000 COOP_STEPS=+12000:launch:20" -g "COOP_ENTERCAR=+2500"
	EXPECT host "script moves the host out of the guest's car to 897 -426"
	REJECT host "guest car warped on the host"
	REJECT guest "DESYNC"
}
scn_script_moves_host_driver(){	# the guest on foot starts a mission (LUIGI2 puts the player at Luigi's) while the host sits in its own car on the road: the host goes alone, its car stays (the car was put into the hallway)
	RUN -t 60 -d "host:the host leaves its car behind" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+4000 COOP_STEPS=+12000:launch:20" -g "COOP_GOTO=shop"
	EXPECT host "script moves the host to 897 -426 .* where the guest stands on foot: the host leaves its car behind"
	REJECT host "script moves the host out of the guest's car"
}
scn_cutscene_guest_seated(){	# the guest sits in its car beside Luigi's when the host starts LM2 there (a short warp, no follow); after the cutscene the guest drives: its avatar on the host rides along (it hung in the air where the car had been)
	RUN -t 130 -d "host:PRINT_NOW LM2_G;host:seated avatar: .* m from the car#40;host:frame dumped#3" -h "COOP_TELEPORT=905,-426,15,180 COOP_SPAWNCAR=+0 COOP_SPAWNAT=905,-432,15,180 COOP_KEEPCUTS=1 COOP_AUDIT=1 COOP_STEPS=+8000:launch:20 $(SHOT host +46000,45,3)" -g "COOP_TELEPORT=909,-432,15,90 COOP_ENTERCAR=+2500 COOP_STEPS=+42000:drive:3000"
	EXPECT host "seated avatar shown again after the cutscene"
	REJECT host "seated avatar adrift"
	REJECT host "seated avatar: .* ([3-9]|[1-9][0-9]+)\\.[0-9]+ m from the car"
	REJECT host "seated avatar: state [0-9]+ inVeh 1 visible 0"
}
scn_cutscene_host_car_warped(){	# the host sits in its car beside Luigi's when the guest starts LM2: the script warps the car with the host into the hallway, the cutscene plays, the host drives off: its avatar on the guest rides along (it hung in the air where the car had been)
	RUN -t 130 -d "host:PRINT_NOW LM2_G;guest:frame dumped#3" -h "COOP_TELEPORT=905,-426,15,180 COOP_SPAWNCAR=+0 COOP_SPAWNAT=905,-432,15,180 COOP_KEEPCUTS=1 COOP_AUDIT=1 COOP_HOSTWALK=+2500 COOP_FREECONTROLS=1 COOP_STEPS=+8000:launchguest:20;~42000:tp:912,-442,-100,150;~1500:drive:2500" -g "COOP_TELEPORT=909,-432,15,90 COOP_AUDIT=1 $(SHOT guest +56000,45,3)"
	EXPECT host "host at 90[0-9] -45[0-9] [0-9]+, vehicle stallion"	# it drove off down the road after the cutscene
	EXPECT guest "seated avatar shown again after the cutscene"
	REJECT guest "seated avatar adrift"
	REJECT host "seated avatar adrift"
	REJECT guest "guest-side host avatar: seated but visible=0"
}
scn_detonator_guest(){	# DIAB2: the script arms a car with a remote bomb and gives the player a detonator: the guest gets one and its press blows the car (only the host's hand could)
	RUN -t 45 -d "host:explosion|blew up|the guest used its detonator" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-850,15,0 COOP_TESTDETONATOR=+3000" -g "COOP_TESTDETONATE=+6000"
	EXPECT host "test: remote bomb in car [0-9]+, detonator given"
	EXPECT host "the guest used its detonator: the host's remote bombs go off"
	REJECT guest "test: no detonator in hand"
}
scn_wanted_store_guest(){	# YD1/YD2 store the wanted level, clear it for a scene and put it back: each player gets its own back (the guest got the host's)
	RUN -t 35 -d "host:test: after the restore" -h "COOP_TESTWANTEDSTORE=+3000 COOP_KEEPWANTED=1" -g "COOP_KEEPWANTED=1"
	EXPECT host "script stores the wanted level: host 2, guest 4 kept"
	EXPECT host "test: after the restore the host has 2, the guest 4"
}
scn_char_onscreen_guest(){	# a ped behind the host's camera but in front of the guest's: the script's IS_CHAR_ON_SCREEN counts it (FM1, FM2, RM1, RM4 asked the host's camera only)
	RUN -t 40 -d "host:on the host's screen 0, on the guest's 1" -h "COOP_SPAWNPED=+500 COOP_SPAWNPEDAT=1300,-892,15 COOP_TESTCHARSCREEN=1" -g "COOP_TELEPORT=1300,-879,15,180"
	EXPECT host "test: civilian on the host's screen 0, on the guest's 1"
}
scn_mine_guest(){	# the guest drives into a naval mine (RM4; it arms by itself, on land here): one explosion, the host's; the guest's copy does not blow up on its own as well
	RUN -t 50 -d "host:explosion|test: mine;guest:explosion type#1" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_PICKSPAWN=+2000 COOP_PICKMODEL=barrel2 COOP_PICKTYPE=11 COOP_PICKAT=1300,-850,15" -g "COOP_ENTERCAR=+2500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+9000 COOP_AUDIT=1"
	EXPECT guest "mine at 1300 -850 touched here: the host's explodes, not this copy"
	EXPECT guest "explosion type [0-9]+ shown at 1300 -85[0-9]"
}
scn_create_passenger_guest_seat(){	# the script creates a ped straight into the two-seater's passenger seat the guest sits in (Toni in JM4's Sentinel): the guest is put out and the ped sits there (it sat in no seat)
	RUN -t 50 -d "host:test: passenger created" -h "COOP_SPAWNCAR=+0 COOP_SPAWNMODEL=stinger COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_FREECONTROLS=1 COOP_CREATEPASS=+12000" -g "COOP_ENTERCAR=+6000 COOP_SEAT=1"
	EXPECT host "guest took seat 1 of vehicle"
	EXPECT host "script ped created in car [0-9]+ seat 1: the guest sat there, it is put out"
	EXPECT host "test: passenger created in seat 1: added, in seat list 1"
}
scn_create_passenger_other_seat(){	# the same in a four-door with seats free: the ped takes another seat, the guest keeps its own
	RUN -t 50 -d "host:test: passenger created" -h "COOP_SPAWNCAR=+0 COOP_SPAWNMODEL=kuruma COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_FREECONTROLS=1 COOP_CREATEPASS=+12000" -g "COOP_ENTERCAR=+6000 COOP_SEAT=1"
	EXPECT host "script ped created in car [0-9]+ seat 1, a player's: seat 2 instead"
	EXPECT host "test: passenger created in seat 2: added, in seat list 2"
	REJECT host "guest left vehicle"
}
scn_script_passenger_full(){	# a script ped boards the players' two-seater as passenger while the guest rides in the only passenger seat: the guest is asked out and the ped gets in (Misty softlocked Drive Misty For Me)
	RUN -t 80 -d "host:test: civilian [0-9]+ seated in car" -h "COOP_SPAWNCAR=+0 COOP_SPAWNMODEL=stinger COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNPED=+500 COOP_SPAWNPEDAT=1305,-862,15 COOP_HOSTWALK=+2500 COOP_FREECONTROLS=1 COOP_PEDENTERPASS=+12000" -g "COOP_ENTERCAR=+6000 COOP_SEAT=1 COOP_STEPS=+16000:tp:1309,-860,-100"	# the evicted guest steps clear of the door
	EXPECT host "guest took seat 1 of vehicle"
	EXPECT host "script ped [0-9]+ needs a seat in car [0-9]+ \\(1 of 1 taken\\): the guest is asked out of seat 1"
	EXPECT host "guest left vehicle"
	EXPECT host "test: civilian [0-9]+ seated in car [0-9]+ as passenger"
}
scn_script_passenger_full_host(){	# the same with the host riding as passenger in the guest's two-seater: the host steps out
	RUN -t 80 -d "host:test: civilian [0-9]+ seated in car" -h "COOP_SPAWNCAR=+0 COOP_SPAWNMODEL=stinger COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNPED=+500 COOP_SPAWNPEDAT=1305,-862,15 COOP_HOSTWALK=+6000 COOP_PEDENTERPASS=+12000 COOP_STEPS=+16000:tp:1309,-860,-100" -g "COOP_ENTERCAR=+2500"	# the host steps clear of the door once out
	EXPECT host "script ped [0-9]+ needs a seat in car [0-9]+ \\(1 of 1 taken\\): the host steps out of seat 1"
	EXPECT host "player out at wall"
	EXPECT host "test: civilian [0-9]+ seated in car [0-9]+ as passenger"
}
scn_car_blip_arrow_guest(){	# ADD_BLIP_FOR_CAR on a parked car: the guest gets the blip on its mirror and the arrow over it
	RUN -t 40 -d "guest:test: blip|test: no blips" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_BLIPCAR=+3000" -g "COOP_LISTBLIPS=+8000"
	EXPECT host "test: blip with a marker on the test car"
	EXPECT guest "test: blip [0-9]+ type 1 sprite 0 display 3 .* entity [a-z]+ at 1300 -86[0-9]"
	EXPECT guest "test: [1-9] arrow markers drawn"
}
scn_car_blip_arrow_guest_left(){	# the blip is set while the guest drives the car (not sent: nothing marks the guest); the guest gets out: blip and arrow on it
	RUN -t 40 -d "guest:test: blip|test: no blips" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_BLIPCAR=+5000" -g "COOP_ENTERCAR=+2500 COOP_REALEXIT=+7000 COOP_LISTBLIPS=+13000"
	EXPECT host "test: blip with a marker on the test car"
	EXPECT guest "test: blip [0-9]+ type 1 sprite 0 display 3 .* entity [a-z]+ at 1300 -86[0-9]"
	EXPECT guest "test: [1-9] arrow markers drawn"
}
scn_seated_ped_blip_arrow_guest(){	# ADD_BLIP_FOR_CHAR on a ped sitting in a car (TM2's Triad in the fish van): the guest gets the blip on its copy and the arrow over the car
	RUN -t 40 -d "guest:test: blip|test: no blips" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNNPC=1 COOP_BLIPCAR=+3000 COOP_BLIPCARPED=1" -g "COOP_LISTBLIPS=+8000"
	EXPECT host "test: blip with a marker on the ped in the test car"
	EXPECT guest "test: blip [0-9]+ type 2 sprite 0 display 3 .* handle [1-9][0-9]* entity [A-Za-z0-9_]+ at "	# (no place: VC's model names are upper case and its seat is a metre off the car's middle; display 3 with a handle is the ped's blip, the player's own is display 2)
	EXPECT guest "test: [1-9] arrow markers drawn"
}
scn_tm2_van_arrow_guest(){	# The Pick-Up: the Triad left in the fish van carries a blip; the guest sees the arrow over the van as the host does
	RUN -t 120 -d "guest:test: [0-9]+ arrow markers drawn#3;host:test: [0-9]+ arrow markers drawn#3" -h "COOP_GOD=1 COOP_AUDIT=1 COOP_STEPS=+1000:launch:31;@941:cue:1;~500:tp:865.7,-663.6,-100;@1779:cue:2;~1500:blips;~500:tp:1300,-875,-100;~6000:blips;~8000:blips;~8000:cue:3" -g "COOP_GOD=1 COOP_NOFOLLOW=1 COOP_AUDIT=1 COOP_STEPS=@cue:1:tp:868,-663.6,-100;@cue:2:cue:0;~1500:blips;~6500:blips;~8000:blips"
	EXPECT host "test: 6 arrow markers drawn"
	EXPECT guest "test: 6 arrow markers drawn"
}
scn_tm1_van_arrow_guest(){	# Taking Out the Laundry: the three laundry vans carry car blips; the guest beside one sees its arrow
	RUN -t 90 -d "guest:test: [0-9]+ arrow markers drawn#3;host:test: [0-9]+ arrow markers drawn#3" -h "COOP_STEPS=+1000:launch:30;@1260:cue:1;~500:tp:860,-778,-100;~3000:blips;~6000:blips;~8000:blips" -g "COOP_STEPS=@cue:1:tp:862,-774,-100;~3500:blips;~6000:blips;~8000:blips"
	EXPECT host "test: [1-9] arrow markers drawn"
	EXPECT guest "test: 4 arrow markers drawn"
}
scn_friend_blip_not_relayed(){	# the host's radar marker of the guest (its car, its avatar) stays on the host: the guest got it back as a blip on its own car (and on whatever a stale handle named)
	RUN -t 40 -d "guest:test: blip|test: no blips;host:test: blip|test: no blips" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_LISTBLIPS=+9000" -g "COOP_ENTERCAR=+2500 COOP_LISTBLIPS=+9500"
	EXPECT host "test: blip [0-9]+ type 1 sprite 0 display 2 colour 2 handle [0-9]+ entity [a-z]+ at 1300 -86[0-9]"	# the host marks the guest's car
	REJECT guest "test: blip [0-9]+ type [124] .* at 1300 -86[0-9]"	# the guest has no marker on its own car
}
scn_passenger_leaves_my_car(){	# a host ped rides in the car the guest drives, then gets out (JM6's robbers): it is not run over by that car on the way out (each robber died under it, hand test 2026-10-26)	(does not reproduce that case: here the passenger steps out clean, with or without the fix)
	RUN -t 40 -h "COOP_SIMLAG=60,20 COOP_SPAWNCAR=+0 COOP_SPAWNMODEL=kuruma COOP_SPAWNAT=1300,-868,15,0 COOP_CREATEPASS=+6000 COOP_CREATEPASSSEAT=2 COOP_PEDLEAVE=+12000" -g "COOP_SIMLAG=60,20 COOP_ENTERCAR=+2500"
	EXPECT host "test: passenger created in seat 3: added"	# a rear seat, as JM6's robbers
	EXPECT host "test: civilian told to leave the car"
	REJECT host "guest's car ran over ped"
	REJECT guest "my car ran over mirror ped"
}
scn_mirror_ped_boards_van_rear(){	# a host ped gets in through the rear doors of the van the guest drives (JM6's robbers): the copy loses the van's get-in anims when seated, or it sits outside the van, backwards
	RUN -t 60 -d "guest:my car seat [23]: mirror ped [0-9]+ sits .*state 44#6" -h "COOP_SPAWNCAR=+0 COOP_SPAWNMODEL=rumpo COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNPED=+500 COOP_SPAWNPEDAT=1300,-878,15 COOP_PEDENTERPASS=+8000" -g "COOP_ENTERCAR=+2500 COOP_ENTERMODEL=rumpo COOP_AUDIT=1"
	EXPECT guest "mirror ped [0-9]+ model [0-9]+ seated in car [0-9]+ seat [23] after its get-in anim"
	EXPECT guest "my car seat [23]: mirror ped [0-9]+ sits .*state 44" 6
	REJECT guest "my car seat [23]: mirror ped [0-9]+ sits .*state 44.*drawn with .*\\b(13[6-9]|14[0-3])@1\\.00"	# no van door anim at full blend once seated
}
scn_mirror_ped_boards_my_car(){	# a host ped the script sends into the car the guest drives (Misty): on the guest it sits in its seat, not under the driver's (hand test 2026-10-25)
	RUN -t 80 -d "guest:my car seat [0-9]: mirror ped [0-9]+ sits#20;guest:frame dumped#3" -h "COOP_SPAWNCAR=+0 COOP_SPAWNMODEL=kuruma COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNPED=+500 COOP_SPAWNPEDAT=1296,-860,15 COOP_PEDENTERPASS=+8000 COOP_CAMAT=1304.2,-868,16.3,1300,-868,15.7 COOP_CAMAT_AT=+15000 $(SHOT host +18000,60,3)" -g "COOP_ENTERCAR=+2500 COOP_AUDIT=1 COOP_CAMSIDE=+15000 $(SHOT guest +18000,60,3) COOP_DRIVE=1 COOP_DRIVESTEER=60 COOP_DRIVEFROM=+26000"	# then the guest drives in circles: the passenger must turn with the car (Misty's offset rotated: she was not re-seated each frame)
	EXPECT host "test: civilian [0-9]+ seated in car [0-9]+ as passenger"
	EXPECT guest "my car seat [0-9]: mirror ped [0-9]+ sits .* veh anim 113\\)"	# the passenger's sit pose (113), never the driver's (111)
	EXPECT guest "my car seat [0-9]: mirror ped [0-9]+ sits .* drawn with 113@1\\.00\\(0\\.0[0-9]/0\\.57 stopped"	# stopped on its first frame as the engine's own seating leaves it (played to its end the arms come up as if on a wheel)
	REJECT guest "my car seat [0-9]: mirror ped [0-9]+ sits .* veh anim 111\\)"
	REJECT guest "my car seat 1: mirror ped [0-9]+ sits -[0-9.]+ right"	# never on the driver's side
	REJECT guest "my car seat 1: mirror ped [0-9]+ sits [0-9.]+ right -?[0-9.]+ forward -[1-9]"	# never a metre under
	EXPECT guest "mirror ped [0-9]+ walks to car [0-9]+ \\(passenger seat"
	EXPECT guest "mirror ped [0-9]+ model [0-9]+ seated in car [0-9]+ seat [1-3] after its get-in anim"	# a puppet of the host's ped: its walk, door and get-in anims from the list, seated when the get-in anim ends here
	REJECT guest "warped in: no entry seen|re-seated mirror ped|: unseated"
}
scn_cops_exit_near_guest(){	# the host at two stars, a police car pulls up beside both players and its cops get out: on the guest the copies play the exit (a cop's copy waited for its car's copy to stand still and was unseated once the host's cop stood outside)
	RUN -t 70 -d "guest:mirror ped [0-9]+ gets out of car [0-9]+ \\(host state 54\\)#2;guest:AUDIT exit of mirror ped [0-9]+, [0-9]+ ms: .*state 1 inVeh 0" -h "COOP_DROPMISSION=eight COOP_SETWANTED=2 COOP_SETWANTED_AT=+1000 COOP_KEEPWANTED=1 COOP_SPAWNCOPCAR=+3000 COOP_SPAWNCOPCARAT=1302,-861,15.5,180 COOP_COPLOG=1" -g "COOP_PEDCARLOG=1 COOP_AUDIT=1"	# the test world's intro script clears the wanted level and sets police-ignore otherwise; the car beside the players (the yard is off the road network: spawned 25 m off it never drove up)
	EXPECT host "test: host wanted 2"
	EXPECT host "test: police car [0-9]+ spawned"
	EXPECT guest "mirror ped [0-9]+ gets out of car [0-9]+ \\(host state 54\\): state here 54"
	REJECT guest ": unseated"
	EXPECT guest "AUDIT exit of mirror ped [0-9]+, [0-9]+ ms: local -?1\\.[0-9]+ [^,]*, state 1 inVeh 0"	# out at the door once off the car
	REJECT guest "AUDIT exit of mirror ped [0-9]+, [0-9]+ ms: local -?0\\.[0-9]+ [^,]*, state 1 inVeh 0"	# the exit played at the seat and ended there: KineRestore re-seated it every frame (hand test 2026-11-07)
}
scn_cops_exit_owned_guest(){	# the guest at two stars on foot, a police car pulls up and its cops get out: the guest takes them for its own only once they are out (taken mid-exit, the copy stopped where it stood, inside the car with collision on, and pushed the car up: hand test 2026-11-07)
	RUN -t 45 -h "COOP_DROPMISSION=eight COOP_GUESTWANTED=+1000 COOP_GUESTWANTEDLEVEL=2 COOP_KEEPWANTED=1 COOP_SPAWNCOPCAR=+3000 COOP_SPAWNCOPCARAT=1302,-861,15.5,180 COOP_COPLOG=1" -g "COOP_KEEPWANTED=1 COOP_PEDCARLOG=1"
	EXPECT guest "mirror ped [0-9]+ gets out of car [0-9]+ \\(host state 54\\)"
	EXPECT guest "owner: I take ped [0-9]+ \\(model cop"
	REJECT guest "scrape loop: police \\(mirror\\)|busy collision: ([5-9][0-9]{2}|[0-9]{4,}) in 5 s between police \\(mirror\\).* and building"	# the car pushed up and into the road by a cop inside it (1901 in the hand test; resting on the road is about 60) (a cop standing at its door, shooting, touches it: that is the engine's own)
	REJECT guest "my car ran over owned ped [0-9]+ \\(impulse [0-9]+, another car\\)"	# taken while its copy glided through its car to the host's spot: stuck inside, the car pushed up (hand test 2026-11-07)
}
scn_passenger_stays_guest_drives(){	# a mission char (stay-on-jack, as Lance in Back Alley Brawl) in the front passenger seat; the guest takes the wheel for real: VC's PedSetInCarCB sent the passenger's copy out on the guest (a quick exit anim, then sat back by the host's seat list)
	RUN -t 50 -d "host:guest took seat" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNNPC=1" -g "COOP_REALENTER=+3000 COOP_KEY=1 COOP_KEYSIDE=left COOP_PEDCARLOG=1"
	EXPECT host "guest took seat 0"
	REJECT guest "mirror ped [0-9]+ (gets out of|is dragged out of) car"
	REJECT guest ": unseated"
}
scn_npc_jacked_by_host(){	# the host jacks a car with an NPC at the wheel: on the guest the driver copy is dragged out by the engine's sequence, not unseated once the host's ped stands outside (hand test 2026-10-31: "peds teleport out of cars")
	RUN -t 50 -d "guest:mirror ped [0-9]+ (seated in car [0-9]+ here, on foot on the host|is dragged out of car|gets out of car);host:player state 5[02] -> 44" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNNPC=0 COOP_HOSTWALK=+2500" -g "COOP_PEDCARLOG=1"
	EXPECT host "player state 5[02] -> 44"	# the host sat down at the wheel
	EXPECT guest "mirror ped [0-9]+ (is dragged out of|gets out of) car [0-9]+ \\(host state 5[14]\\)"	# 8-Ball, a mission char, steps out for the player by himself (54); a street driver is dragged (51)
	REJECT guest ": unseated"
}
scn_safehouse_door_guest(){	# the guest alone in the Red Light zone: the main script swings the Portland safehouse door open (ROTATE_OBJECT) and the guest's copy turns with it (judged by position it stayed shut; the meat factory gate too)
	RUN -t 60 -d "guest:world object playersdoor turned to heading (2[01][0-9]|[0-9])\\b" -h "COOP_DROPMISSION=eight COOP_WORLDLOG=1 COOP_SETGLOBAL=245:1" -g "COOP_TELEPORT=893,-306,9.5,270 COOP_WORLDLOG=1 COOP_WALK=+2000 COOP_AUDIT=1"	# a teleported guest satisfies no main-script check until it has walked 3 m
	EXPECT host "script check satisfied by the guest"
	EXPECT guest "world object playersdoor turned to heading"
	EXPECT guest "world object glide: playersdoor turned at most [0-9.]+ deg in a frame"	# per frame, not in four strides a second
	REJECT guest "world object glide: playersdoor turned at most ([3-9][0-9]|[1-9][0-9][0-9])\\.[0-9]+ deg in a frame"	# the script swings it 210 degrees at 10 a frame; a 4 Hz step was 50 and more
}
scn_sendchange_latency(){	# send on change (the misc and world lists go at once when what the guest acts on changed): a fade and a script object's turn, host change -> guest apply. The 4 Hz lists made these 0-250 ms (mean ~125, up to 91 measured for a door at a lucky phase)
	RUN -t 45 -d "guest:fade in from the host at wall#3;guest:world object (bullion|bin1) turned to heading [0-9]+ at wall#6" -h "COOP_TESTSWING=+500 COOP_TESTFADE=+500 COOP_WORLDLOG=1 COOP_NETSTATS=1" -g "COOP_WORLDLOG=1"
	EXPECT guest "fade out from the host at wall" 3
	PAIRDIFF host "test fade (out|in) step [0-9]+ at wall" guest "fade (out|in) from the host at wall" ${LATENCY_MAX:-60}
	# the test object only: VC's main script turns its stadium doors at link time too
	PAIRDIFF host "test swing step [0-9]+ at wall" guest "world object (bullion|bin1) turned to heading [0-9]+ at wall" ${LATENCY_MAX:-60}
}
scn_sendchange_bw(){	# bytes a second of the misc and world lists (a measurement, not a pass/fail one): BW_SCENE=quiet|swing (a script object turned 10 degrees a frame for 30 s)|busy (that plus four fires and LM2 running); COOP_RUNHENV=COOP_NOSENDCHANGE=1 is the 4 Hz baseline
	local henv="COOP_NETSTATS=1"
	case ${BW_SCENE:-quiet} in
	swing) henv="$henv COOP_TESTSWING=+500 COOP_SWINGSTEPS=0 COOP_SWINGFOR=30";;
	busy) henv="$henv COOP_TESTSWING=+8000 COOP_SWINGSTEPS=0 COOP_SWINGFIRES=4 COOP_MISSIONLOG=1 COOP_MISSIONPEDS=1 COOP_GOD=1 COOP_STEPS=+1000:launch:20";;
	many) henv="$henv COOP_TESTSWING=+500 COOP_SWINGOBJS=${BW_OBJS:-20} COOP_SWINGSTEPS=0 COOP_SWINGFOR=30";;
	busyswing) henv="$henv COOP_TESTSWING=+8000 COOP_SWINGSTEPS=0 COOP_SWINGFOR=30 COOP_SWINGFIRES=4 COOP_MISSIONLOG=1 COOP_MISSIONPEDS=1 COOP_GOD=1 COOP_STEPS=+1000:launch:20";;
	esac
	RUN -t 55 -h "$henv"
	local m w
	m=$(python3 -I "$core/tools/netstats-mean.py" "$(LOG host)" host misc world | awk '$1=="misc"{print $3}'); w=$(python3 -I "$core/tools/netstats-mean.py" "$(LOG host)" host misc world | awk '$1=="world"{print $3}')
	HIST "bytes/s misc ${BW_SCENE:-quiet}" "$m"; HIST "bytes/s world ${BW_SCENE:-quiet}" "$w"
	echo "  misc $m B/s, world $w B/s (${BW_SCENE:-quiet}${COOP_RUNHENV:+, $COOP_RUNHENV})"
}
scn_sendchange_glide(){	# the glide of a script object the host turns, per COOP_GLIDEMS (GLIDE_MS, default 100; --fps 60 for the 60 setting): GLIDE_SCENE=swing (400 degrees a second for 30 s) or steps (six 30 degree steps); prints the guest's `world glide stats` over the run: biggest and median turn a frame, mean lag behind the newest sample (degrees)
	local h="COOP_TESTSWING=+500 COOP_SWINGSTEPS=0 COOP_SWINGFOR=30"
	[ "${GLIDE_SCENE:-swing}" = steps ] && h="COOP_TESTSWING=+500 COOP_SWINGSTEPS=6"
	RUN -t ${GLIDE_T:-48} -h "$h" -g "COOP_WORLDLOG=1 COOP_GLIDEMS=${GLIDE_MS:-60}"
	grep -oE "world glide stats: n [0-9]+ max [0-9.]+ median [0-9.]+ lag mean [0-9.]+ max [0-9.]+" "$(LOG guest)" | awk -v ms="${GLIDE_MS:-60}" -v sc="${GLIDE_SCENE:-swing}" '{n++; if($7>mx)mx=$7; med[n]=$9; lag+=$12; lm=($14>lm?$14:lm)} END{asort(med); printf "  glide %s %d ms: %d windows, max step %.2f deg, median of medians %.2f deg, mean lag %.2f deg, max lag %.2f deg\n", sc, ms, n, mx, med[int((n+1)/2)], lag/n, lm}'
}
scn_fistkill_guest(){	# a mission ped (it fights on when hit; a street one flees: punch_reacts) fights the guest with its fists and the guest punches it dead: on the guest it lies dead and does not block (it stood up dead, solid)
	RUN -t 110 -d "guest:dead mirror ped [0-9]+#5;guest:frame dumped#3;host:frame dumped#3" -h "COOP_TELEPORT2=1300,-905,15,0 COOP_TELEPORT2_AT=entered+5 COOP_SPAWNPED=+500 COOP_SCRIPTKILL=+3000 COOP_SCRIPTKILLWEAPON=0 COOP_SCRIPTKILLMISSION=1 COOP_SCRIPTKILLARMOUR=0 $(SHOT host +34000,90,3)" -g "COOP_PUNCH=+4000 COOP_GOD=1 COOP_DAMAGEABLE=1 $(SHOT guest +34000,90,3)"
	EXPECT host "guest hit applied to ped [0-9]+( \\(weapon [0-9]+\\))?: health 0"
	EXPECT guest "dead mirror ped [0-9]+"
}
scn_passed_tune_guest(){	# PLAY_MISSION_PASSED_TUNE on the host plays on the guest too (it heard nothing)
	RUN -t 35 -d "guest:mission passed tune 1" -h "COOP_TESTTUNE=+2000"
	EXPECT guest "mission passed tune 1"
}
scn_twin_object_moved(){	# Joey's garage door slid open on the host before the guest arrives: the guest's own copy (its script made it shut) moves up too, no second copy (the guest's car stuck at a closed door, Cipriani's Chauffeur)
	RUN -t 40 -d "guest:joey_door1: this game's own copy" -h "COOP_LIFTOBJ=29:3" -g ""
	EXPECT host "test: object .29 \\(joey_door1\\) lifted to 17"
	EXPECT guest "world object joey_door1: this game's own copy is 3\\.[0-9] m from the host's, moved there"
	REJECT guest "world object joey_door1 mirrored"
}
scn_twin_gate_far(){	# Arms Shortage's hospital gate slid 7.5 m open on the host before the guest saw it: the guest's own copy (its main script made it shut) moves there, no second copy (the gate stayed shut and solid for the guest)
	RUN -t 40 -d "guest:world object [A-Za-z_0-9]+: this game's own copy" -h "COOP_TELEPORT=135,190,12.5,0 COOP_LIFTOBJ=52:7.5 COOP_WORLDLOG=1" -g "COOP_TELEPORT=135,190,12.5,0 COOP_WORLDLOG=1"
	EXPECT host "test: object .52 \\([A-Za-z_0-9]+\\) lifted to"
	EXPECT guest "this game's own copy is 7\\.[0-9] m from the host's, moved there"
	REJECT guest "world object [A-Za-z_0-9]+ mirrored"
}
scn_warp_exit_held(){	# the script warps the host into a car while the exit key (which also skips cutscenes) is still held: it stays in (JM4: the host got out of the Sentinel at once and it was never driven out)
	RUN -t 40 -d "host:test: warped into the car with the exit key held;host:frame dumped#0" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_FREECONTROLS=1 COOP_WARPHOLD=+3000"
	EXPECT host "exit key still down from before the script's warp into the car: ignored"
	REJECT host "player objective LEAVE_CAR"
}
scn_safehouse_save_guest(){	# the guest alone on the safehouse's save spot: no save menu, and the script's moves, holds, camera and fade are the guest's, not the host's (the host was locked and teleported to the door while the guest stood on the spot and the script ran again for ever)
	RUN -t 60 -d "guest:warped by the script to" -h "COOP_DROPMISSION=eight COOP_WORLDLOG=1 COOP_SETGLOBAL=245:1" -g "COOP_TELEPORT=893,-306,9.5,270 COOP_WORLDLOG=1 COOP_WALK=+2000 COOP_TELEPORT2=893,-306,9.5,270 COOP_TELEPORT2_AT=+5500"	# walk 6 m off (releases the marker hold), then back onto the spot, standing: the walk alone crossed the spot in 1 of 6 runs before the script took it
	EXPECT host "script holds the guest's controls"
	EXPECT host "script moves the guest to 889 -308"
	EXPECT guest "warped by the script to 889 -308"
	EXPECT host "script releases the guest's controls"
	REJECT host "script moves the host"
	REJECT host "host was warped"
}
scn_horn_peds_guest(){	# the guest drives at a standing civilian honking: the host's copy of its car (the guest's horn and speed on it) makes the ped flee, as the host's own horn would
	RUN -t 50 -d "host:horn scan: guest car copy#3" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNPED=+500 COOP_SPAWNPEDAT=1298.5,-846,15" -g "COOP_ENTERCAR=+2500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEGAS=40 COOP_DRIVEFROM=+6000 COOP_HORN=+6000 COOP_HORNHOLD=1 COOP_AUDIT=1"	# a slow approach: close and fast, the ped steps or dives aside instead of fleeing the horn (vanilla)
	EXPECT host "guest car horn timer 1"	# the guest's horn is on the host's copy of its car
	EXPECT host "horn scan: guest car copy vs ped"	# and the engine's danger scan sees that copy honking (the flee itself is vanilla geometry: a ped in the car's path, 11 m or less, not close enough to dive)
}
scn_safehouse_blips(){	# both players in Portland: only Portland's save house is on the radar (IS_COLLISION_IN_MEMORY answered for every island showed all three)
	RUN -t 40 -d "host:test: blip;guest:test: blip" -h "COOP_LISTBLIPS=+8000" -g "COOP_LISTBLIPS=+9000"
	EXPECT host "test: blip [0-9]+ type [0-9]+ sprite 17 display [0-9]+ .*at 870 -308"	# Portland's
	REJECT host "test: blip [0-9]+ type [0-9]+ sprite 17 display [0-9]+ .*at (103 -469|-665 -7)"	# Staunton's, Shoreside's
	REJECT guest "test: blip [0-9]+ type [0-9]+ sprite 17 display [0-9]+ .*at (103 -469|-665 -7)"
}
scn_guest_jacks_npc(){	# the guest jacks an NPC driver: the driver is put out alive beside the car on the host (it died there on getting out)
	RUN -t 60 -d "guest:steal: seated as driver;host:pulled out of .* by the guest's avatar;guest:own car up#8" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNNPC=0" -g "COOP_REALENTER=+3000 COOP_JACK=1 COOP_KEY=1 COOP_KEYSIDE=here COOP_HOLD=1 COOP_AUDIT=1"
	EXPECT host "steal: ped [0-9]+ pulled out of [0-9]+ \\(seat 0, door [0-9]+, steps out\\) by the guest's avatar"	# it steps out on the host as the copy does here (it sat on until the guest sat, then stood beside the car)
	REJECT host "the guest jacked ped [0-9]+: put out beside the car"
	EXPECT guest "AUDIT exit of mirror ped"	# the copy stepped out here (its engine, or the host's list: whichever first)
	REJECT guest "dead mirror ped|: unseated"
}
scn_guest_jacks_npc_driverdoor(){	# the guest jacks an NPC driver through the driver's door (a carjack): the driver copy's drag plays to its end here, though the host puts its ped out at once and the seat list empties the seat (the copy popped out beside the car, hand test 2026-10-31)
	RUN -t 60 -d "guest:player state 50 -> 44;host:pulled out of .* by the guest's avatar;guest:own car up#8" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNNPC=0" -g "COOP_TELEPORT=1296,-868,15,270 COOP_REALENTER=+8000 COOP_JACK=1 COOP_KEY=1 COOP_KEYSIDE=here COOP_HOLD=1"
	EXPECT host "steal: ped [0-9]+ pulled out of [0-9]+ \\(seat 0, door [0-9]+\\) by the guest's avatar"	# the host's own ped plays the drag as the guest's copy does
	EXPECT guest "player state 50 -> 44"	# it sat down
	REJECT guest "player state 50 -> 1 "	# the jack quit, the guest idle outside: the host's drag reached the copy before the guest's door anim ended
	REJECT host "the guest jacked ped [0-9]+: put out beside the car"	# (the fallback: put on the kerb with no animation the moment the guest sat)
	EXPECT guest "player state 24 -> 50"	# a carjack (the engine's seek took a mirror, kept abandoned, for a car with no driver and sat the guest on top of it)
	EXPECT guest "mirror ped [0-9]+ (is being put out of car [0-9]+ by this game's engine \\(state 51\\)|is dragged out of car [0-9]+ \\(host state 51\\))"	# the copy's drag: its own engine's, or started from the host's seat list, whichever comes first
	REJECT guest "dead mirror ped|: unseated"
}
scn_ram_host(){	# control for ram_guest: the host drives a car down the runway into a parked one (COOP_RAMLOG on both sides)
	RUN -t 50 -d "host:ram: .*speed [0-9.]+ health [0-8][0-9]{2};host:ram#200" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1328,-985,11,270 COOP_HOSTWALK=+2500 COOP_FREECONTROLS=1 COOP_HOSTGAS=+8000 COOP_HOSTSTEER=0 COOP_RAMLOG=1" -g "COOP_GOTO=runway,0,30 COOP_RAMLOG=1"
	EXPECT host "ram: my car"
}
scn_host_runs_over_guest(){	# the host drives down the runway into the guest standing in its path: the guest's own game decides the hit (the host's copy of the avatar is drawn ~180 ms in the past: a car that passed beside the guest on its screen ran the avatar over on the host and killed the guest, hand test 2026-10-26)
	RUN -t 50 -d "guest:player hurt: weapon 1[67] .* by vehicle#1" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNHEADING=270 COOP_HOSTWALK=+2500 COOP_FREECONTROLS=1 COOP_HOSTGAS=+8000 COOP_HOSTSTEER=0" -g "COOP_GOTO=runway,45,0 COOP_VITALS=1"
	EXPECT guest "player hurt: weapon 1[67] .* by vehicle"	# the car hit it on its own screen
	REJECT host "hit on the guest's avatar: weapon 1[67]"	# never a second time from the host's copy
	REJECT guest "taken from the host's game: weapon 1[67]"
}
scn_guest_shut_in_garage(){	# the guest stands in Salvatore's closed garage (where it parked TM3's limo) when the script moves the player out to the door: it goes along (it was left shut in, hand test 2026-10-26)
	RUN -t 50 -d "guest:warped by the script to" -h "COOP_SCRIPTMOVEHOST=+6000" -g "COOP_TELEPORT=1432,-184,51,90"
	EXPECT host "the guest, shut in garage [0-9]+ \\(state [0-9]\\), goes along"
	EXPECT guest "warped by the script to 145[0-9] -19[0-9]"
}
scn_garage_target_guest(){	# FM1's end: Salvatore's garage waits for the car the guest drives while the host stands as near to it up by the door: it opens for the guest (it chose the host by distance and never opened, hand test 2026-10-26)
	RUN -t 50 -d "guest:garage [0-9]+ state 0 -> 3" -h "COOP_TELEPORT=1443,-189,56 COOP_SPAWNCAR=+500 COOP_SPAWNAT=1416,-185,51 COOP_SPAWNHEADING=270 COOP_GARAGETARGET=+6000" -g "COOP_TELEPORT=1416,-181,51,180 COOP_ENTERCAR=+2500 COOP_AUDIT=1"
	EXPECT host "test: garage [0-9]+ .* waits for the guest's car"
	EXPECT guest "garage [0-9]+ state 0 -> 3"
}
scn_ram_guest(){	# the guest drives the same car into the same parked one: it slows and the parked car flies as when the host does it (24 -> 9 m/s, the target 16 m/s; also under --lag 120,40)
	RUN -t 50 -d "guest:ram: .*speed [0-9.]+ health [0-8][0-9]{2};guest:ram#200" -h "COOP_GOTO=runway,0,30 COOP_SPAWNCAR=+500 COOP_SPAWNAT=-1373,-985,11 COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1328,-985,11,270 COOP_RAMLOG=1" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+8000 COOP_RAMLOG=1 COOP_AUDIT=1"
	EXPECT guest "ram: my car"
	EXPECT guest "my car dented mirror [0-9]+: impulse [0-9]+, [4-8]\\.[0-9] m apart"
	EXPECT host "the guest's car hit it, impulse [0-9]+ \\(the copy [4-8]\\.[0-9] m from it, -?[0-9]{1,2} ms after"	# the dent where the guest's car was, within a frame
}
scn_ram_cop_guest(){	# the guest drives into a parked police car: the host's own crash of the cop with the copy dents it, the guest's dent is not applied on top (cops took both: stream 2026-11-20)
	RUN -t 50 -d "host:the guest's car hit it.*no dent" -h "COOP_GOTO=runway,0,30 COOP_SPAWNCAR=+500 COOP_SPAWNAT=-1373,-985,11 COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1328,-985,11,270 COOP_SPAWNMODEL2=police COOP_SPAWNLAW2=1 COOP_RAMLOG=1" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+8000 COOP_RAMLOG=1 COOP_AUDIT=1"
	EXPECT guest "my car dented mirror [0-9]+: impulse [0-9]+"
	EXPECT host "cop car [0-9]+ rams the copy of the guest's car here"
	EXPECT host "the guest's car hit it, impulse [0-9]+ .*: no dent, its crash with the copy here is its damage"
}
scn_ram_wreck_guest(){	# the guest's car shoves a wreck (the parked car burnt out first): the host places its wreck from the guest's push like any other car it hit (skipped as wrecked, the copy glided back through the guest's car after 1.5 s: "stuck to car debris", hand test 2026-10-31)
	RUN -t 60 -d "host:pushed by the guest's car: placed from the guest's physics \\(status 5\\);guest:ram#150" -h "COOP_GOTO=runway,0,30 COOP_SPAWNCAR=+500 COOP_SPAWNAT=-1373,-985,11 COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1328,-985,11,90 COOP_BREAKCAR=+2000 COOP_RAMLOG=1 COOP_AUDIT=1" -g "COOP_GOTO=runway,45,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+14000 COOP_RAMLOG=1"	# the guest takes the second car (nearest to it) facing west, the first one burns out 45 m ahead
	EXPECT guest "ram: my car"
	EXPECT host "car [0-9]+ pushed by the guest's car: placed from the guest's physics \\(status 5\\)"
	REJECT guest "STUCK: Final Step"
}
scn_ram_owned_spooked(){	# the guest rams a car it then owns and its driver panics there (reckless at top speed): the host's car drives the same way, and keeps it when given back (the host's driver never panicked: it stopped at red lights)
	RUN -t 50 -d "host:its driver drives style" -h "COOP_GOTO=runway,0,30 COOP_SPAWNCAR=+500 COOP_SPAWNAT=-1373,-985,11 COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1328,-985,11,270 COOP_SPAWNRANDOM=1 COOP_RAMLOG=1 COOP_AUDIT=1" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+8000 COOP_RAMLOG=1 COOP_AUDIT=1 COOP_SPOOKOWNED=+9000"
	EXPECT guest "test: the driver of owned car [0-9]+ panics"
	EXPECT host "owned car [0-9]+: its driver drives style 2 now \\(cruise 30\\)"
}
scn_ram_owned(){	# ownership phase 4: the same ram into an ordinary (not mission) parked car: the guest owns it from the first touch, the host's car follows the guest's physics (the mission car in ram_guest is refused and goes the pushed way)
	RUN -t 50 -d "guest:ram: .*speed [0-9.]+ health [0-8][0-9]{2};guest:ram#200" -h "COOP_GOTO=runway,0,30 COOP_SPAWNCAR=+500 COOP_SPAWNAT=-1373,-985,11 COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1328,-985,11,270 COOP_SPAWNRANDOM=1 COOP_RAMLOG=1 COOP_AUDIT=1" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+8000 COOP_RAMLOG=1 COOP_AUDIT=1"
	EXPECT guest "ram: my car"
	EXPECT guest "owner: I take car [0-9]+"
	EXPECT host "owner: car [0-9]+ (\\(model [0-9]+, made by [0-9]+\\) )?-> guest \\(requested\\)"
	EXPECT host "owner: car [0-9]+ -> host \\(given back\\): moved ([5-9]|[1-9][0-9])\\.[0-9] m while the guest had it"
	REJECT host "event lost|refused to the guest"
}
scn_ram_traffic_guest(){	# the guest rams moving traffic in town with the host riding along: the cars it hits move as on the guest (traffic on rails was pulled back onto its road every frame and teleported)
	local at=1003,-436,15,0 hg=shop gg=shop,0,4
	if [ "$gkey" = vc ]; then at=163,-712,10,0 hg=shop,45,110 gg=shop,45,114; fi	# VC: on Ocean Drive, where traffic runs both ways (at the shop it came by chance: the exe's spawner finds one road there, leading away)
	RUN -t 75 -d "host:pushed by the guest's car#2" -h "COOP_QUIET=0 COOP_GOTO=$hg COOP_SPAWNCAR=+500 COOP_SPAWNAT=$at COOP_SPAWNONROAD=1 COOP_HOSTENTER=+5000 COOP_AUDIT=1" -g "COOP_QUIET=0 COOP_GOTO=$gg COOP_ENTERCAR=+2500 COOP_RAMCAR=+9000 COOP_AUDIT=1"
	EXPECT host "host vehicle [0-9]+ seat 1"
	EXPECT host "pushed by the guest's car|owner: car [0-9]+ (\\(model [0-9]+, made by [0-9]+\\) )?-> guest \\(requested\\)"	# ownership phase 4: traffic the guest's car meets is the guest's from the first touch (a mission car, refused, still goes the pushed way)
	REJECT host "pushed car [0-9]+ was [0-9.]+ m from the guest's"
}
scn_ram_pass(){	# the guest drives past a parked car 4 m to its side: it is no crash, the copy stays the host's (no takeover) and does not move
	RUN -t 50 -d "guest:ram#200" -h "COOP_GOTO=runway,0,30 COOP_SPAWNCAR=+500 COOP_SPAWNAT=-1373,-985,11 COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1328,-980,11,270 COOP_RAMLOG=1" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+8000 COOP_RAMLOG=1 COOP_AUDIT=1"
	REJECT guest "hit by my car"
	REJECT guest "ram: .*nearest car  at -13(2[0-79]|[013-9][0-9])\\.[0-9] "	# the parked car stays at -1328
}
scn_ram_offset(){	# an off-centre hit (the parked car 1.5 m aside): taken over as a crash, both sides agree on the target
	RUN -t 50 -d "guest:ram#200" -h "COOP_GOTO=runway,0,30 COOP_SPAWNCAR=+500 COOP_SPAWNAT=-1373,-985,11 COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1328,-983.5,11,270 COOP_RAMLOG=1" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+8000 COOP_RAMLOG=1 COOP_AUDIT=1"
	EXPECT guest "hit by my car"
}
scn_steer_host(){	# control for steer_guest: the host drives circles with a fixed steer on the runway (heading per 100 ms in the ram lines)
	RUN -t 45 -d "host:ram#150" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNHEADING=270 COOP_HOSTWALK=+2500 COOP_FREECONTROLS=1 COOP_HOSTGAS=+8000 COOP_HOSTSTEER=60 COOP_RAMLOG=1" -g "COOP_GOTO=runway,0,40"
	EXPECT host "ram: my car"
}
scn_steer_guest(){	# the guest drives the same circles: same speed and turn rate as the host (the guest called its cars heavy)
	RUN -t 45 -d "guest:ram#150" -h "COOP_GOTO=runway,0,40 COOP_SPAWNCAR=+500 COOP_SPAWNAT=-1373,-985,11 COOP_SPAWNHEADING=270" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=60 COOP_DRIVEFROM=+8000 COOP_RAMLOG=1"
	EXPECT guest "ram: my car"
}
scn_runover_guest(){	# the guest drives the spawned car over the spawned civilian: the crime goes on the guest's wanted level
	RUN -t 60 -d "host:guest crime" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-864,15,180 COOP_SPAWNPED=+500 COOP_HITPED=+6000 COOP_RUNOVER=1" -g "COOP_ENTERCAR=+2500"
	EXPECT host "test: civilian shot, .* dead 1"
	EXPECT host "guest crime \\(event [0-9]+\\): wanted [0-6] chaos [0-9]+, [1-9][0-9]* crimes queued"	# the run-over is on the guest's wanted record (reported to the police when someone sees it, as for the host)
}
scn_runover_by_guest(){	# the guest drives over a standing civilian at speed, the host riding along: the ped falls (the guest's hit, run over on the host by the engine) and the car keeps going
	RUN -t 60 -d "guest:my car ran over (mirror|owned) ped" -h "COOP_GOTO=runway,0,30 COOP_SPAWNCAR=+500 COOP_SPAWNAT=-1373,-985,11 COOP_SPAWNHEADING=270 COOP_SPAWNPED=+2000 COOP_SPAWNPEDAT=-1333,-985,11 COOP_HOSTENTER=+5000 COOP_AUDIT=1" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+9000 COOP_RAMLOG=1 COOP_AUDIT=1"
	EXPECT host "host vehicle [0-9]+ seat 1"
	EXPECT guest "my car ran over (mirror|owned) ped"	# ownership phase 3: the ped in the car's path is the guest's, run over by its own engine; the host's copy dies from the state
	EXPECT host "guest's car ran over ped [0-9]+: health [0-9-]+, state (4[0-9]|5[0-9]) \\(the copy [0-3]\\.[0-9] m from it, -?[0-9]{1,2} ms after|guest hit applied to ped [0-9]+( \\(weapon [0-9]+\\))?: health 0"
	EXPECT host "guest crime \\(event (2[0-9]|3[0-9])\\)|guest hit applied to ped [0-9]+( \\(weapon [0-9]+\\))?: health 0,.* [1-9][0-9]* crimes queued"	# the run-over is a hit-and-run on the guest's wanted record either way (an owned ped's death arrives as WEAPONTYPE_RUNOVERBYCAR)
	REJECT host "the host touched it"	# the host rides along: the car it sits in is the guest's, never a take-back (hand test 2026-10-24: 121 take-backs, no crime ever reached the guest's record)
}
scn_own_ped_dive(){	# ownership phase 3: the guest drives at a standing civilian; within 25 m ahead the ped is the guest's and its step or dive away (or the fall) happens on the guest's engine, no network delay in between
	RUN -t 60 -d "guest:owned ped [0-9]+: evasive|guest:my car ran over owned ped" -h "COOP_GOTO=runway,0,30 COOP_SPAWNCAR=+500 COOP_SPAWNAT=-1373,-985,11 COOP_SPAWNHEADING=270 COOP_SPAWNPED=+2000 COOP_SPAWNPEDAT=-1333,-985,11 COOP_AUDIT=1" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+9000 COOP_AUDIT=1"
	EXPECT guest "owner: I take ped [0-9]+ \\(model male01\\)"
	EXPECT host "owner: ped [0-9]+ (\\(model [0-9]+, made by [0-9]+\\) )?-> guest \\(requested\\)"
	EXPECT guest "owned ped [0-9]+: evasive (step|dive) at [0-9.]+ m from my car|my car ran over owned ped"
	REJECT host "event lost|refused to the guest"
}
scn_breakables_guestcar(){	# the guest drives its own car into the nearest lamp post: it topples on the guest (no infinite-mass wall), the host's copy hits it too and lists it
	RUN -t 60 -d "guest:own car jerk" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0" -g "COOP_ENTERCAR=+2500 COOP_RAMNEAREST=+5000 COOP_WORLDLOG=1 COOP_AUDIT=1"
	EXPECT guest "beside my car: may break here"
	EXPECT guest "test: ramming"
	EXPECT guest "breakable .* at .* flags [0-9]+"
	MEDIAN guest "own car jerk ([0-9.]+) m" le 0.08	# the car must not shake on the hit (0.31 m while the ram hook rewrote the matrix every frame; 0.017 now)
}
scn_host_reenter_with_guest(){	# the host gets out and back in while the guest keeps its seat: the car is the host's to drive again (its status was restored to what it had when the passenger began boarding)
	RUN -t 70 -d "host:test: the traffic AI drives my car" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_HOSTEXIT=+12000 COOP_REARM=+17000 COOP_AUTODRIVE=+24000 COOP_FREECONTROLS=1 COOP_AUDIT=1" -g "COOP_REALENTER=+6000 COOP_KEY=1 COOP_KEYSIDE=here COOP_AUDIT=1"
	EXPECT host "guest says: veh [0-9]+ seat [1-3]"
	EXPECT host "player out at wall"
	EXPECT host "player seated at wall" 2
	EXPECT host "test: the traffic AI drives my car"
	REJECT host "guest left vehicle"
	REJECT guest "DESYNC"
}
scn_host_boards_guest_car(){	# the guest sits at the wheel, the host walks up and gets in beside it: the guest's player plays no door anim of its own (it seemed to close a door from inside)
	RUN -t 50 -d "host:host vehicle [0-9]+ seat [1-3]" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+6000 COOP_PLAYERANIMLOG=1 COOP_AUDIT=1" -g "COOP_REALENTER=+1500 COOP_KEY=1 COOP_KEYSIDE=here COOP_PLAYERANIMLOG=1 COOP_AUDIT=1"
	EXPECT guest "player seated at wall"
	REJECT guest "DESYNC"
}
scn_host_boards_guest_car_overlap(){	# as host_boards_guest_car, but the host sets off while the guest is still getting in
	RUN -t 50 -d "host:host vehicle [0-9]+ seat [1-3]" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+1700 COOP_PLAYERANIMLOG=1 COOP_AUDIT=1" -g "COOP_REALENTER=+1500 COOP_KEY=1 COOP_KEYSIDE=here COOP_PLAYERANIMLOG=1 COOP_AUDIT=1"
	EXPECT guest "player seated at wall"
	REJECT guest "DESYNC"
}
scn_guest_reenter_with_host(){	# the guest gets out of its own car and back in while the host keeps its seat: the guest owns the car again and drives
	RUN -t 70 -d "guest:test: the traffic AI drives my car" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTENTER=+5000 COOP_AUDIT=1" -g "COOP_REALENTER=+2500 COOP_KEY=1 COOP_KEYSIDE=here COOP_REALEXIT=+10000 COOP_REARM=+15000 COOP_AUTODRIVE=+24000 COOP_AUDIT=1"
	EXPECT host "host vehicle [0-9]+ seat 1"
	EXPECT guest "player out at wall"
	EXPECT guest "player seated at wall" 2
	EXPECT guest "predicting the guest's car" 2
	EXPECT guest "test: the traffic AI drives my car"
	REJECT guest "DESYNC"
}
scn_host_flip_with_guest(){	# the host's car lands on its roof with the guest riding along: the guest's copy follows the roll (no collapsed orientation blend)
	RUN -t 60 -d "guest:own car up -" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_FLIPMYCAR=+12000 COOP_AUDIT=1" -g "COOP_REALENTER=+6000 COOP_KEY=1 COOP_KEYSIDE=here COOP_AUDIT=1"
	EXPECT host "test: my car flipped"
	EXPECT guest "own car up -(0\\.[5-9][0-9]|1\\.00)"
	REJECT guest "\\bnan\\b"
}
scn_guest_car_blown_with_host(){	# the guest's car blows up with the host riding along: both die and come back, nothing desyncs
	RUN -t 90 -d "guest:guest respawned" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTENTER=+4000 COOP_BLOWCAR=+9000" -g "COOP_ENTERCAR=+2500 COOP_VITALS=1"
	EXPECT host "host vehicle [0-9]+ seat 1"
	EXPECT host "test: car blown up"
	EXPECT guest "killed in the host's world"
	EXPECT guest "guest respawned, back next to the host"
	REJECT guest "DESYNC"
}
scn_host_warp_with_guest(){	# the host is warped away while the guest rides along: the guest's car follows and the guest keeps its seat
	RUN -t 70 -d "host:test: at spot shop;guest:host was warped, guest follows#2" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_GOTO=shop COOP_GOTO_AT=+12000 COOP_AUDIT=1" -g "COOP_REALENTER=+6000 COOP_KEY=1 COOP_KEYSIDE=here COOP_AUDIT=1"
	EXPECT host "guest says: veh [0-9]+ seat [1-3]"
	EXPECT guest "host was warped: getting out to follow"	# the script teleported the host out of the car the guest sat in
	local nw=2; [ "$gkey" = vc ] && nw=1	# (the first is the test placement; VC's host already stands on the flat spot)
	EXPECT guest "host was warped, guest follows" $nw
	EXPECT guest "guest level .* at (9[6-9][0-9]|10[0-9][0-9]) -4[0-9][0-9]"	# with the host at the shop (on the nearest pavement: the host sits in its car)
	REJECT guest "DESYNC"
}
scn_ride_host_drives(){	# the host's car cruises with the traffic AI, the guest rides along: how smooth is the guest's ride (its copy is placed from the host's state)
	RUN -t 55 -d "guest:own car jerk.*#3" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_AUTODRIVE=+12000 COOP_FREECONTROLS=1 COOP_AUDIT=1" -g "COOP_REALENTER=+6000 COOP_KEY=1 COOP_KEYSIDE=here COOP_AUDIT=1"
	EXPECT host "guest says: veh [0-9]+ seat [1-3]"
	EXPECT host "test: the traffic AI drives my car"
	MEDIAN guest "own car jerk ([0-9.]+) m" le 0.08
}
scn_ride_guest_drives(){	# the guest's car cruises with the traffic AI, the host rides along: how smooth is the host's ride (its copy is placed from the guest's state)
	RUN -t 55 -d "host:own car jerk.*#3" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTENTER=+5000 COOP_AUDIT=1" -g "COOP_ENTERCAR=+2500 COOP_AUTODRIVE=+10000 COOP_AUDIT=1"
	EXPECT host "host vehicle [0-9]+ seat 1"
	EXPECT guest "test: the traffic AI drives my car"
	MEDIAN host "own car jerk ([0-9.]+) m" le 0.08
}
scn_ride_guest_drives_traffic(){	# the same ride through traffic (a host riding the guest's car shook: its copy jumped 2-6 m a frame when cars came near)
	RUN -t 80 -h "COOP_QUIET=0 COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTENTER=+5000 COOP_AUDIT=1" -g "COOP_QUIET=0 COOP_ENTERCAR=+2500 COOP_AUTODRIVE=+10000 COOP_AUTOSPEED=20 COOP_AUDIT=1"
	EXPECT host "host vehicle [0-9]+ seat 1"
	MEDIAN host "own car jerk ([0-9.]+) m" le 0.08
	MEDIAN host "guest car placing moves it .* change [0-9.]+ mean, ([0-9.]+) max" le 0.5
	REJECT guest "my car was moved by the host"
}
scn_framerate_lock_60(){	# the host's co-op framerate (as the menu sets it) holds both games there while linked, over each game's own limiter and cap
	CPUS 12	# 60 fps on both games: 3 cores reached 27
	COOP_SETFPS=none RUN -t 40 -d "guest:fps guest: [0-9.]+ .linked for ([2-9]|[1-9][0-9]) s#5" -h "COOP_FPSSETTING=1 COOP_FPS=1" -g "COOP_FPS=1"
	EXPECT host "framerate 60 fps while linked"
	EXPECT guest "framerate 60 fps while linked"
	# 40, not 60: four pairs at once reach 47 to 50 fps; the game's own limiter holds 30, so 40 still says the lock lifted it
	MEDIAN host "fps host: ([0-9.]+) .linked for ([2-9]|[1-9][0-9]) s" ge 40
	MEDIAN guest "fps guest: ([0-9.]+) .linked for ([2-9]|[1-9][0-9]) s" ge 40
	MEDIAN host "fps host: ([0-9.]+) .linked for ([2-9]|[1-9][0-9]) s" le 63
	MEDIAN guest "fps guest: ([0-9.]+) .linked for ([2-9]|[1-9][0-9]) s" le 63
}
scn_framerate_lock_30(){	# the same at the 30 fps setting
	COOP_SETFPS=none RUN -t 40 -d "guest:fps guest: [0-9.]+ .linked for ([2-9]|[1-9][0-9]) s#5" -h "COOP_FPSSETTING=0 COOP_FPS=1" -g "COOP_FPS=1"
	EXPECT host "framerate 30 fps while linked"
	EXPECT guest "framerate 30 fps while linked"
	MEDIAN host "fps host: ([0-9.]+) .linked for ([2-9]|[1-9][0-9]) s" le 32
	MEDIAN guest "fps guest: ([0-9.]+) .linked for ([2-9]|[1-9][0-9]) s" le 32
}
scn_grenade_crowd_guest(){	# a guest grenade in the middle of nine civilians: they die on the host as the guest's kills and crimes, and the guest takes its own blast once (it hurt nobody, and the guest twice)
	RUN -t 40 -d "host:test: crowd 0 alive .* 9 dead" -h "COOP_GOTO=runway,0,30 COOP_SPAWNPED=+1000 COOP_SPAWNPEDAT=-1380,-985,11 COOP_SPAWNPEDS=9" -g "COOP_VITALS=1 COOP_GOTO=runway,4,4 COOP_TESTBOOM=+6000 COOP_TESTBOOMAT=-1380,-985,11"
	EXPECT host "test: crowd 0 alive .* 9 dead"
	EXPECT host "guest's kill 9 "	# credited to the guest (its wanted level waits for a witness, so it is not checked)
	EXPECT guest "vitals guest: health ([1-9][0-9]?) "
	REJECT guest "hit [0-9]+ taken from the host's game: weapon 18"	# the host's copy of its own blast came back as a hit
}
scn_own_ped(){	# ownership phase 1: the guest takes a standing civilian, walks it 6 m with the engine's own objective, gives it back; the host places its ped from the guest and it ends up where the guest walked it
	RUN -t 40 -d "host:owner: ped [0-9]+ -> host" -h "COOP_SPAWNPED=+1000 COOP_AUDIT=1" -g "COOP_OWNPED=+4000 COOP_AUDIT=1"
	EXPECT host "owner: ped [0-9]+ (\\(model [0-9]+, made by [0-9]+\\) )?-> guest \\(requested\\)"
	EXPECT guest "test: owned ped [0-9]+ walked ([3-9]|1[0-9])\\.[0-9] m"
	EXPECT host "owner: ped [0-9]+ -> host \\(given back\\): moved ([3-9]|1[0-9])\\.[0-9] m while the guest had it"
	REJECT host "event lost|refused to the guest|went silent"
	REJECT guest "did not grant"
}
scn_own_ped_flees(){	# a civilian running from the host is taken by the guest and given back 6 s later: it runs on through both hand-offs (it stopped and strolled at each: the new owner started it from idle)
	RUN -t 45 -d "host:test: task ped 3 s after its return" -h "COOP_SPAWNPED=+1000 COOP_PEDFLEE=+2500 COOP_AUDIT=1" -g "COOP_OWNPED=+4000 COOP_OWNHOLD=1 COOP_AUDIT=1"
	EXPECT host "test: civilian given its task: fleeing"
	EXPECT guest "owner: ped [0-9]+ goes on here: objective [0-9]+, fleeing -> objective [0-9]+, fleeing"
	EXPECT guest "test: owned ped [0-9]+ walked (1[5-9]|[2-9][0-9])\\.[0-9] m, fleeing"
	EXPECT host "owner: ped [0-9]+ goes on here: objective [0-9]+, fleeing -> objective [0-9]+, fleeing"
	EXPECT host "test: task ped 3 s after its return: fleeing, moved (9|[1-9][0-9])\\.[0-9] m since"
	REJECT host "event lost|refused to the guest|went silent"
	REJECT guest "did not grant"
}
scn_own_ped_attacks(){	# ... and one attacking the host's player keeps its objective and its target (the host's avatar on the guest) through both
	RUN -t 45 -d "host:test: task ped 3 s after its return" -h "COOP_SPAWNPED=+1000 COOP_PEDFLEE=+2500 COOP_PEDTASK=kill COOP_AUDIT=1" -g "COOP_OWNPED=+4000 COOP_OWNHOLD=1 COOP_AUDIT=1"
	EXPECT host "test: civilian given its task: attacking"
	EXPECT guest "owner: ped [0-9]+ goes on here: objective [1-9][0-9]*, [a-z]+ -> objective [1-9]"
	EXPECT guest "test: owned ped [0-9]+ walked [0-9.]+ m, attacking"
	EXPECT host "owner: ped [0-9]+ goes on here: objective [1-9][0-9]*, [a-z]+ -> objective [1-9]"
	EXPECT host "test: task ped 3 s after its return: attacking"
	REJECT host "event lost|refused to the guest|went silent"
	REJECT guest "did not grant"
}
scn_own_ped_goes(){	# ... and one sent to a place walks on towards it
	RUN -t 45 -d "host:test: task ped 3 s after its return" -h "COOP_SPAWNPED=+1000 COOP_PEDFLEE=+2500 COOP_PEDTASK=goto COOP_AUDIT=1" -g "COOP_OWNPED=+4000 COOP_OWNHOLD=1 COOP_AUDIT=1"
	EXPECT host "test: civilian given its task: going"
	EXPECT guest "test: owned ped [0-9]+ walked ([3-9]|[1-9][0-9])\\.[0-9] m, going"
	EXPECT host "test: task ped 3 s after its return: going, moved ([2-9]|[1-9][0-9])\\.[0-9] m since"
	REJECT host "event lost|refused to the guest|went silent"
	REJECT guest "did not grant"
}
scn_own_ped_looks(){	# ... and one gone to look at a blast keeps looking on the guest (an owned copy is a street ped there: a mission char, which every mirror is, refuses to) and back on the host
	RUN -t 45 -d "host:test: task ped 3 s after its return" -h "COOP_SPAWNPED=+1000 COOP_PEDFLEE=+2500 COOP_PEDTASK=look COOP_AUDIT=1" -g "COOP_OWNPED=+4000 COOP_OWNHOLD=1 COOP_AUDIT=1"
	EXPECT host "test: civilian given its task: looking"
	EXPECT guest "owner: ped [0-9]+ goes on here: objective [0-9]+, looking -> objective [0-9]+, looking"
	EXPECT guest "test: owned ped [0-9]+ walked [0-9.]+ m, looking"
	EXPECT host "owner: ped [0-9]+ goes on here: objective [0-9]+, looking -> objective [0-9]+, looking"	# (not the line 3 s later: a VC ped with a camera ends its look at random, 1 glance in 4)
	REJECT host "event lost|refused to the guest|went silent"
	REJECT guest "did not grant"
}
scn_own_fireman_stays(){	# a fireman at a fire is not handed over: its fire and its duty state are the host's
	RUN -t 40 -d "host:owner: ped [0-9]+ refused to the guest: on a call;guest:did not grant ped" -h "COOP_SPAWNPED=+1000 COOP_SPAWNPEDMODEL=fireman COOP_PEDFLEE=+2500 COOP_PEDTASK=fire COOP_AUDIT=1" -g "COOP_OWNPED=+4000 COOP_AUDIT=1"
	EXPECT host "owner: ped [0-9]+ refused to the guest: on a call"
	EXPECT guest "owner: the host did not grant ped"
	REJECT host "owner: ped [0-9]+ -> guest"
}
scn_own_car(){	# the guest takes the parked test car, shoves it, gives it back: the host's car rolled the same way
	RUN -t 40 -d "host:owner: car [0-9]+ -> host" -h "COOP_SPAWNCAR=+0 COOP_SPAWNRANDOM=1 COOP_AUDIT=1" -g "COOP_OWNCAR=+4000 COOP_AUDIT=1"
	EXPECT host "owner: car [0-9]+ (\\(model [0-9]+, made by [0-9]+\\) )?-> guest \\(requested\\)"
	EXPECT guest "test: owned car [0-9]+ rolled ([1-9]|[1-9][0-9])\\.[0-9] m"
	EXPECT host "owner: car [0-9]+ -> host \\(given back\\): moved ([2-9]|[1-9][0-9])\\.[0-9] m while the guest had it"
	REJECT host "event lost|refused to the guest|went silent"
	REJECT guest "did not grant"
}
scn_own_car_burns(){	# a car the guest owns catches fire: it blows up on the guest once, wrecked on both sides, one explosion reward (left undamageable, it never blew up and its reward paid every frame: $29.8 million in a hand test)
	RUN -t 40 -d "guest:test: owned car [0-9]+: status" -h "COOP_SPAWNCAR=+0 COOP_SPAWNRANDOM=1" -g "COOP_OWNCAR=+4000 COOP_OWNCARBURN=1 COOP_AUDIT=1"
	EXPECT guest "test: owned car [0-9]+ set burning"
	EXPECT guest "test: owned car [0-9]+: status 5 "	# STATUS_WRECKED
	EXPECT host "owned car [0-9]+ blew up on the guest: blowing up the copy"
	REJECT guest "wallet: local .*pending [0-9]{3,}"	# one reward (the stallion pays $38); the escalating one went +38, +76, +114 as the car blew up again every 5 s
}
scn_guest_steals_car_by_cop(){	# the guest takes an unowned car with a cop standing by: one star on the guest, as for the host
	RUN -t 40 -d "host:guest stole a car" -h "COOP_DROPMISSION=eight COOP_SPAWNCAR=+0 COOP_SPAWNAT=1296,-864,15,0 COOP_SPAWNRANDOM=1 COOP_SPAWNPED=+1000 COOP_SPAWNPEDMODEL=cop COOP_KEEPWANTED=1" -g "COOP_ENTERCAR=+2500 COOP_KEEPWANTED=1"
	EXPECT host "guest stole a car: wanted 1"
}
scn_guest_jacks_car_by_cop(){	# the guest jacks a driven car with a cop standing by: one star on the guest
	RUN -t 45 -h "COOP_DROPMISSION=eight COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNRANDOM=1 COOP_SPAWNNPC=0 COOP_SPAWNPED=+1000 COOP_SPAWNPEDMODEL=cop COOP_SPAWNPEDAT=1300,-864,15 COOP_KEEPWANTED=1" -g "COOP_TELEPORT=1296,-868,15,270 COOP_REALENTER=+8000 COOP_JACK=1 COOP_KEY=1 COOP_KEYSIDE=here COOP_HOLD=1 COOP_KEEPWANTED=1"
	EXPECT host "guest stole a car: wanted 1"
}
scn_own_cop_bust(){	# ownership phase 2: the guest sits in a car at one star with a street cop on foot nearby; the guest takes the cop, its own engine walks him to the door and busts the guest there; the host clears the stand-in's wanted level
	RUN -t 60 -d "host:guest busted there" -h "COOP_DROPMISSION=eight COOP_SPAWNCAR=+0 COOP_SPAWNAT=1296,-864,15,0 COOP_SPAWNRANDOM=1 COOP_SPAWNPED=+1000 COOP_SPAWNPEDMODEL=cop COOP_GUESTWANTED=+6000 COOP_GUESTWANTEDLEVEL=1 COOP_KEEPWANTED=1 COOP_AUDIT=1" -g "COOP_ENTERCAR=+2500 COOP_KEEPWANTED=1 COOP_VITALS=1 COOP_AUDIT=1"
	EXPECT guest "owner: I take ped [0-9]+ \\(model cop\\)"
	EXPECT host "owner: ped [0-9]+ (\\(model [0-9]+, made by [0-9]+\\) )?-> guest \\(requested\\)"
	EXPECT guest "arrested here \\(by a cop I own\\)"
	EXPECT host "guest busted there"
	REJECT host "event lost|refused to the guest"
}
scn_own_cop_chase(){	# the guest cruises town at two stars with the host riding along: the cop cars that come after it are taken with their crews and chase it on the guest's own engine, touching its car on the guest's screen
	RUN -t 120 -d "guest:owned cop car [0-9]+ (touched my car|closes to [0-9]\\.[0-9] m)" -h "COOP_QUIET=0 COOP_DROPMISSION=eight COOP_GOTO=shop COOP_SPAWNCAR=+500 COOP_SPAWNAT=1003,-436,15,0 COOP_SPAWNMODEL=taxi COOP_SPAWNONROAD=1 COOP_HOSTENTER=+4000 COOP_GUESTWANTED=+8000 COOP_GUESTWANTEDLEVEL=3 COOP_SPAWNCOPCAR=+9000 COOP_KEEPWANTED=1 COOP_AUDIT=1" -g "COOP_QUIET=0 COOP_GOTO=shop,0,4 COOP_ENTERCAR=+2500 COOP_AUTODRIVE=+6000 COOP_AUTOSPEED=20 COOP_KEEPWANTED=1 COOP_AUDIT=1"
	EXPECT guest "owner: I take car [0-9]+ \\((police|enforcer|rhino|fbicar|barracks)\\)"
	EXPECT host "owner: car [0-9]+ (\\(model [0-9]+, made by [0-9]+\\) )?-> guest \\(requested\\)"
	EXPECT guest "owned cop car [0-9]+ (touched my car|closes to [0-9]\\.[0-9] m on mission [2-6])"	# the chase reaches the guest's car on the guest's own engine: a ram touches it, a block sits beside it (the 2 s distance samples miss the touch itself now and then)
	REJECT host "event lost"
}
scn_ride_host_chase(){	# the host drives at three stars with the guest riding along: the cops are the host's (the passenger owns nothing), on the guest's screen they are mirrors ramming the host's car copy; how smooth is the ride
	RUN -t 100 -d "guest:own car jerk.*#6" -h "COOP_QUIET=0 COOP_ENTERMODEL=stallion COOP_DROPMISSION=eight COOP_SPAWNCAR=+0 COOP_SPAWNMODEL=stallion COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_AUTODRIVE=+12000 COOP_AUTOSPEED=20 COOP_FREECONTROLS=1 COOP_SETWANTED=3 COOP_SETWANTED_AT=+20000 COOP_SPAWNCOPCAR=+21000 COOP_KEEPWANTED=1 COOP_AUDIT=1" -g "COOP_QUIET=0 COOP_ENTERMODEL=stallion COOP_REALENTER=+6000 COOP_KEY=1 COOP_KEYSIDE=here COOP_KEEPWANTED=1 COOP_AUDIT=1"
	EXPECT host "guest says: veh [0-9]+ seat [1-3]"
	EXPECT host "test: police car [0-9]+ spawned"
	MEDIAN guest "own car jerk ([0-9.]+) m" le 0.08
}
scn_own_takeback(){	# ownership phase 5: the guest owns a civilian; the host shoots it: the host takes it back at once and the hit lands as the host's own
	RUN -t 40 -d "host:owner: ped [0-9]+ -> host \\(the host (hit|touched) it\\)" -h "COOP_SPAWNPED=+1000 COOP_HITPED=+6000 COOP_AUDIT=1" -g "COOP_OWNPED=+4000 COOP_AUDIT=1"
	EXPECT host "owner: ped [0-9]+ (\\(model [0-9]+, made by [0-9]+\\) )?-> guest \\(requested\\)"
	EXPECT host "owner: ped [0-9]+ -> host \\(the host (hit|touched) it\\)"	# the host walks into it on its way to shoot: a touch takes it back first
	EXPECT guest "owner: the host (took back|did not grant) ped [0-9]+|owner: I give back ped"	# a take-back within one list interval of the grant reads as a refusal on the guest
	REJECT host "event lost"
}
scn_own_car_flipped(){	# a police car the guest owns lands on its roof: the host's copies of its crew are not ordered out by the host's own car code (one crawl-out anim a frame piled up on the copy, past the anim limit: frozen, in and out of its seat every frame; players' logs of 0.6.0, "peds hovering without animation")
	RUN -t 50 -h "COOP_QUIET=0 COOP_DROPMISSION=eight COOP_GOTO=shop COOP_SPAWNCAR=+500 COOP_SPAWNAT=1003,-436,15,0 COOP_SPAWNMODEL=taxi COOP_SPAWNONROAD=1 COOP_HOSTENTER=+4000 COOP_GUESTWANTED=+8000 COOP_GUESTWANTEDLEVEL=3 COOP_SPAWNCOPCAR=+9000 COOP_KEEPWANTED=1 COOP_AUDIT=1" -g "COOP_QUIET=0 COOP_GOTO=shop,0,4 COOP_ENTERCAR=+2500 COOP_KEEPWANTED=1 COOP_AUDIT=1 COOP_FLIPOWNED=+13000"
	EXPECT guest "test: owned car [0-9]+ flipped onto its roof"
	REJECT host "has over [0-9]+ animations|carries [0-9]+ animations|STUCK PED"
	REJECT guest "has over [0-9]+ animations|STUCK PED"
}
scn_own_cop_takeback(){	# a street cop chases the guest on foot at one star (the guest's own, ownership phase 2); the host shoots that cop: taken back, the cop goes on chasing on the host's engine (hand test 2026-10-24: it stood idle for good)
	RUN -t 40 -d "host:cop [0-9]+ near the guest: pursuit 1 \\(on guest list 1, host list [01]\\), objective [1-9]" -h "COOP_DROPMISSION=eight COOP_GOTO=runway COOP_SPAWNPED=+1000 COOP_SPAWNPEDMODEL=cop COOP_GUESTWANTED=+4000 COOP_GUESTWANTEDLEVEL=1 COOP_KEEPWANTED=1 COOP_HITPED=+5500 COOP_HITDMG=20 COOP_COPLOG=1 COOP_AUDIT=1" -g "COOP_GOTO=runway,0,20 COOP_KEEPWANTED=1 COOP_AUDIT=1"	# the guest 20 m off: next to the cop it was busted at once (own_cop_bust); the host wounds it with a shot as soon as the chase starts (a punch's 45-frame cadence missed the cop running off)	# a punch, not a shot (COOP_HITPED kills the cop); the runway: a bribe lies in the harbour yard
	EXPECT guest "owner: I take ped [0-9]+ \\(model cop\\)"
	EXPECT host "owner: ped [0-9]+ -> host \\(the host hit it\\)"
	EXPECT host "cop [0-9]+ near the guest: pursuit 1 \\(on guest list 1, host list [01]\\), objective [1-9]"	# after the take-back the host's cop has an objective on the guest
}
scn_own_cop_host_wanted(){	# both wanted, apart on foot: the cop beside the wanted host stays the host's (owned by the guest it would have no AI on the host and only know the guest), and goes for the host
	RUN -t 30 -d "host:cops: .* going for the guest [0-9]+, for the host [1-9]" -h "COOP_DROPMISSION=eight COOP_GOTO=runway COOP_SPAWNPED=+1000 COOP_SPAWNPEDMODEL=cop COOP_SETWANTED=2 COOP_SETWANTED_AT=+3500 COOP_GUESTWANTED=+4000 COOP_GUESTWANTEDLEVEL=1 COOP_KEEPWANTED=1 COOP_COPLOG=1 COOP_AUDIT=1" -g "COOP_GOTO=runway,0,25 COOP_KEEPWANTED=1 COOP_AUDIT=1"
	EXPECT host "cops: .* going for the guest [0-9]+, for the host [1-9]"
	REJECT guest "owner: I take ped [0-9]+ \\(model cop\\)"	# nearer to the wanted host: not the guest's
}
scn_own_link_drop(){	# the link drops while the guest owns a ped: the host takes it back after a second of silence, the guest clears its mirrors, both relink without a crash
	RUN -t 45 -d "guest:guest entered host world#2" -h "COOP_SPAWNPED=+1000 COOP_AUDIT=1" -g "COOP_OWNPED=+4000 COOP_DROPLINK=+7000 COOP_AUDIT=1"
	EXPECT guest "owner: I take ped [0-9]+"
	EXPECT host "owner: ped [0-9]+ -> host \\(the guest went silent on it\\)"
	EXPECT guest "link lost|host gone"
	REJECT host "CRASH"
	REJECT guest "CRASH"
}
scn_own_cop_guest_dies(){	# the guest dies while it owns the cop chasing it: its stars go on the host, the cop goes back within 3 s, the guest respawns
	RUN -t 80 -d "guest:guest respawned" -h "COOP_DROPMISSION=eight COOP_GOTO=runway COOP_SPAWNPED=+1000 COOP_SPAWNPEDMODEL=cop COOP_GUESTWANTED=+4000 COOP_GUESTWANTEDLEVEL=1 COOP_KEEPWANTED=1 COOP_HURTAVATAR=+5500 COOP_HURTDMG=2500 COOP_COPLOG=1 COOP_AUDIT=1" -g "COOP_GOTO=runway,0,20 COOP_KEEPWANTED=1 COOP_VITALS=1 COOP_AUDIT=1"
	EXPECT guest "owner: I take ped [0-9]+ \\(model cop\\)"
	EXPECT host "guest died: its wanted level cleared"
	EXPECT guest "owner: I give back ped [0-9]+"
	REJECT host "CRASH"
	REJECT guest "CRASH"
}
scn_event_burst_booms(){	# six host explosions in one frame: every one reaches the guest through the event channel (the ring of 4 lost two)
	RUN -t 30 -d "guest:event in: explosion#6" -h "COOP_EVENTLOG=1 COOP_HOSTBOOMS=6 COOP_HOSTBOOMSAT=+3000" -g "COOP_EVENTLOG=1"
	EXPECT host "test: 6 host explosions in one frame"
	EXPECT guest "event in: explosion" 6
	EXPECT guest "explosion type [0-9]+ shown at" 6
	REJECT guest "event lost"
	REJECT host "event dropped"
}
scn_event_burst_hits(){	# eight guest hits in one frame on one ped copy: all eight are applied on the host (the ring of 4 lost four)
	RUN -t 30 -d "host:event in: hit#8" -h "COOP_EVENTLOG=1 COOP_SPAWNPED=+1000" -g "COOP_EVENTLOG=1 COOP_HITBURST=+4000 COOP_HITBURSTN=8"
	EXPECT guest "event out: hit" 8
	EXPECT host "event in: hit" 8
	EXPECT host "guest hit applied to ped" 8
	REJECT host "event lost"
	REJECT guest "event dropped"
}
scn_event_stream_hits(){	# three hits a frame for 30 frames: 90 queued, 90 applied, in order, under lag and loss too (the ring lost 8 of 90 at 5 % loss)
	RUN -t 40 -d "host:event in: hit#90" -h "COOP_EVENTLOG=1 COOP_SPAWNPED=+1000" -g "COOP_EVENTLOG=1 COOP_HITBURST=+4000 COOP_HITBURSTN=3 COOP_HITBURSTFRAMES=30"
	EXPECT guest "event out: hit" 90
	EXPECT host "event in: hit" 90
	EXPECT host "guest hit applied to ped" 90
	REJECT host "event lost"
	REJECT guest "event dropped"
}
scn_host_blast_guest(){	# the guest stands in the host's blast: hurt once, by its own replay of it (the host's hit on the avatar is not sent as well)
	RUN -t 30 -d "guest:vitals guest: health [1-9][0-9]? " -g "COOP_VITALS=1 COOP_GOTO=runway,6,0 COOP_HITLOG=1 COOP_DAMAGEABLE=1" -h "COOP_GOTO=runway,0,7 COOP_TESTBOOM=+6000 COOP_TESTBOOMAT=-1380,-985,11"
	EXPECT guest "explosion type [0-9]+ shown"
	EXPECT guest "vitals guest: health [1-9][0-9]? "
	REJECT guest "taken from the host's game: weapon 18"
}

scn_guest_blast_host(){	# the host stands in the guest's blast: hurt once, by the host's copy (the guest's own hit on the avatar is not sent as well)
	RUN -t 30 -d "host:vitals host: health [1-9][0-9]? " -h "COOP_VITALS=1 COOP_GOTO=runway,6,0 COOP_HITLOG=1 COOP_DAMAGEABLE=1" -g "COOP_GOTO=runway,0,7 COOP_TESTBOOM=+6000 COOP_TESTBOOMAT=-1380,-985,11"
	EXPECT host "vitals host: health [1-9][0-9]? "
	REJECT host "taken from the guest's game: weapon 18"
}
scn_driveby_guest(){	# the host drives, the guest rides along and fires an uzi out of the right window; the host at the wheel holds fire
	RUN -t 50 -d "host:avatar drive-by shot out of the right#3;host:driver holds fire" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_FREECONTROLS=1 COOP_DRIVEBY=+14000" -g "COOP_REALENTER=+6000 COOP_KEY=1 COOP_KEYSIDE=here COOP_DRIVEBY=+12000"
	EXPECT host "guest says: veh [0-9]+ seat [1-3]"
	EXPECT host "avatar drive-by shot out of the right"
	EXPECT host "drive-by: the driver holds fire"
	REJECT guest "avatar drive-by shot"
}
scn_driveby_host(){	# the guest drives, the host rides along and fires an uzi out of the right window; the guest at the wheel holds fire
	RUN -t 50 -d "guest:avatar drive-by shot out of the right#3;guest:driver holds fire" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTENTER=+5000 COOP_FREECONTROLS=1 COOP_DRIVEBY=+12000" -g "COOP_ENTERCAR=+2500 COOP_DRIVEBY=+14000"
	EXPECT host "host vehicle [0-9]+ seat 1"
	EXPECT guest "avatar drive-by shot out of the right"
	EXPECT guest "drive-by: the driver holds fire"
	REJECT host "avatar drive-by shot"
}
scn_npcjack_guest(){	# the host drives, the guest rides along; a civilian jacks the guest out of its door: the guest is dragged out on its own screen too
	RUN -t 50 -d "guest:player state 44 -> 51" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_SPAWNRANDOM=1 COOP_NPCJACK=+14000" -g "COOP_REALENTER=+6000 COOP_KEY=1 COOP_KEYSIDE=here"
	EXPECT host "a civilian jacks the guest at door"
	EXPECT host "avatar state 44 -> 51"
	EXPECT guest "player state 44 -> 51"
}
scn_npcjack_guest_driver_far(){	# the guest drives its own car 200 m from the host; a civilian on the host jacks its avatar out of the driver seat: the guest is pulled out where it is, never sent to the host's side (hand test 2026-11-07: a cop dragged the guest off its bike and it landed beside the host)
	RUN -t 50 -d "guest:player state 44 -> 51;guest:player out at wall" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNRANDOM=1 COOP_NPCJACK=+12000" -g "COOP_ENTERCAR=+2500 COOP_STEPS=+6000:road:1300,-668,-100"
	EXPECT host "a civilian jacks the guest at door [0-9]+"
	EXPECT guest "player state 44 -> 51"
	REJECT guest "pulled out by a script warp of the host"
}
scn_breakables_host_passenger(){	# the host drives into the lamp post with the guest riding along: the post topples on both, neither car shakes
	RUN -t 60 -d "guest:breakable .* flags;host:own car jerk" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_RAMNEAREST=+12000 COOP_FREECONTROLS=1 COOP_AUDIT=1" -g "COOP_REALENTER=+6000 COOP_KEY=1 COOP_KEYSIDE=here COOP_WORLDLOG=1 COOP_AUDIT=1"
	EXPECT host "guest says: veh [0-9]+ seat [1-3]"
	EXPECT host "test: ramming"
	EXPECT guest "breakable .* at .* flags [0-9]+"
	MEDIAN host "own car jerk ([0-9.]+) m" le 0.08
	MEDIAN guest "own car jerk ([0-9.]+) m" le 0.08
}
scn_breakables_guest_passenger(){	# the guest drives its own car into the lamp post with the host riding along: the post topples on both, neither car shakes
	RUN -t 60 -d "host:breakable\\|guest:own car jerk" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTENTER=+5000 COOP_AUDIT=1" -g "COOP_ENTERCAR=+2500 COOP_RAMNEAREST=+10000 COOP_WORLDLOG=1 COOP_AUDIT=1"
	EXPECT host "host vehicle [0-9]+ seat 1"	# the host rides as passenger
	EXPECT guest "test: ramming"
	EXPECT guest "breakable .* at .* flags [0-9]+"
	MEDIAN guest "own car jerk ([0-9.]+) m" le 0.08
	MEDIAN host "own car jerk ([0-9.]+) m" le 0.08
}
scn_breakables(){	# the host knocks over / smashes the map objects nearest the guest: the guest's copies follow
	RUN -t 45 -d "guest:breakable .* flags" -h "COOP_KNOCK=+2500" -g "COOP_WORLDLOG=1"
	EXPECT host "test: knocked .* smashed"
	EXPECT guest "breakable .* at .* flags [0-9]+"
}
scn_car_damage(){	# damage, lights, fire and an explosion on the host's parked car reach the guest's mirror
	RUN -t 50 -d "guest:mirror car [0-9]+: health 0 .* status 5" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_BREAKCAR=+3000" -g "COOP_VEHSTATE=1"
	EXPECT host "test: host car damaged"
	EXPECT guest "explosion type [0-9]+ shown at" 2	# the test's molotov, then the burning car itself
	EXPECT guest "mirror car [0-9]+: health [0-9]+ lights 1 fire 1 door0 3 bumper 2 panel1 1 lightFL 1"	# the damage set, burning
	EXPECT guest "mirror car [0-9]+: health 0 lights 0 fire 0 .* status 5"	# burnt out and wrecked here too
	REJECT guest "wallet: local"	# the burnt-out car pays the host only (the guest's copy blew up and paid every frame: $44, $88, $132)
}
scn_dead_ped_tired(){	# a civilian panting (ANIM_STD_IDLE_TIRED, full body) is shot dead: on the guest it lies down (the panting stayed under its fall and the corpse stood, hand test 2026-10-26)
	RUN -t 40 -d "guest:dead mirror ped [0-9]+: host anim (2[3-8]|1[3-9]|2[0-2])#3" -h "COOP_SPAWNPED=+500 COOP_PEDTIRED=+3000 COOP_HITPED=+5000" -g "COOP_AUDIT=1"
	EXPECT host "test: civilian pants"
	EXPECT host "test: civilian shot, .* dead 1"
	EXPECT guest "dead mirror ped [0-9]+: host anim"
	REJECT guest "dead mirror ped [0-9]+: host anim (1[3-9]|2[0-8]) .*drawn with .* 9@(1|0\\.[5-9])"	# the panting idle at half blend or more under a fall
}
scn_dead_ped_noanim(){	# a civilian listed dead with no death pose (a fist kill: the host killed it before any fall was listed): on the guest it is laid down (it stood, hand test 2026-10-26)
	RUN -t 40 -d "guest:had no death pose: laid down" -h "COOP_SPAWNPED=+500 COOP_HITPED=+3000 COOP_HITPEDNOANIM=1" -g "COOP_AUDIT=1"
	EXPECT host "test: the dead civilian's anims stripped"
	EXPECT guest "dead mirror ped [0-9]+ had no death pose: laid down"
}
scn_punch_reacts(){	# a street civilian sent at the guest is punched by it: on the host it reacts as to the player's blow (ReactToAttack): it flees (the guest's blows came as damage only and it fought on)
	RUN -t 50 -d "host:test: killer state (8|9) " -h "COOP_SPAWNPED=+500 COOP_SCRIPTKILL=+3000 COOP_SCRIPTKILLWEAPON=0" -g "COOP_PUNCH=+4000 COOP_GOD=1"
	EXPECT host "guest hit applied to ped [0-9]+"
	EXPECT host "test: killer state (8|9) "	# PED_FLEE_POS / PED_FLEE_ENTITY
}
scn_runover(){	# the host's car runs a civilian over: the guest's mirror ped dies and stays down
	RUN -t 45 -d "guest:dead 1" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-864,15,180 COOP_SPAWNPED=+500 COOP_HITPED=+3000 COOP_RUNOVER=1" -g "COOP_PEDANIMLOG=1"
	EXPECT host "test: civilian shot, .* dead 1"
	EXPECT guest "ped [0-9]+ anim .* dead 1"
}

scn_npc_car_steer(){	# a host ped drives off: its mirror car on the guest turns its front wheels (the steering used to be zeroed each frame)
	RUN -t 60 -d "host:test: civilian drives off;guest:mirror driver [0-9]+: steer -?0\\.[1-9]" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1306,-862,15,0 COOP_SPAWNPED=+500 COOP_PEDENTER=+2500 COOP_PEDDRIVE=1" -g "COOP_PEDCARLOG=1"
	EXPECT host "test: civilian drives off"
	EXPECT guest "mirror driver [0-9]+: steer -?0\\.[1-9]"
}
scn_avatar_lean(){	# the guest drives with the traffic AI: its avatar on the host leans into the turns as the guest does
	RUN -t 60 -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_AVATARLEANLOG=1" -g "COOP_ENTERCAR=+2500 COOP_AUTODRIVE=+5000"
	EXPECT host "avatar driver: state 44 steer -?0\\.[1-9][0-9] .* (left (0\\.[1-9]|1\\.00)|right (0\\.[1-9]|1\\.00))"
}
# --- host peds in cars: a mirror ped walks to the host's car, drives, and gets out again, with the engine's own sequences
scn_npc_car(){
	RUN -t 60 -d "guest:exiting 1" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1306,-862,15,0 COOP_SPAWNPED=+500 COOP_PEDENTER=+2500 COOP_PEDLEAVE=+12000" -g "COOP_PEDCARLOG=1"
	EXPECT host "test: civilian [0-9]+ told to enter car"
	EXPECT guest "mirror ped [0-9]+: state [0-9]+ inVeh 1"
	EXPECT host "test: civilian told to leave the car"
	EXPECT guest "mirror ped [0-9]+: .* exiting 1"
	EXPECT guest "mirror ped [0-9]+ walks to car [0-9]+ \\(driver seat, door 0\\)"
	EXPECT guest "mirror ped [0-9]+ model [0-9]+ seated in car [0-9]+ seat 0 after its get-in anim"
	EXPECT guest "mirror ped [0-9]+ gets out of car [0-9]+ \\(host state 54\\): state here 54"
	REJECT guest "warped in: no entry seen|: unseated"
	REJECT guest "DESYNC"
}

# --- script replay: a cutscene, the mission timer/counter and script drawings run on the host only and are replayed on the guest
scn_player_hidden_engine_shows(){	# the host's script hides its player and only a cutscene's end shows it again (VC's hotel mission): both players visible to each other after
	RUN -t 40 -d "host:the host's player is shown again;guest:cutscene replay [0-9]+: type 92#2" -h "COOP_AUDIT=1 COOP_STEPS=+4000:scripthide;~3000:engineshow" -g "COOP_AUDIT=1"
	EXPECT host "cutscene event [0-9]+: type 92 a 1"
	EXPECT host "the host's player is shown again \\(not by the script"
	EXPECT host "cutscene event [0-9]+: type 92 a 0"
	EXPECT guest "cutscene replay [0-9]+: type 92" 2
}

scn_cutscene_guest_skip(){	# the guest presses the skip key in the host's mission cutscene: refused, the scene runs on for both (the host's scene, only the host skips it)
	local start="COOP_STEPS=+6000:launch:20"; [ "$gkey" = vc ] && start="COOP_MENUMISSION=0@+6000"	# III: LM2's scene; VC: The Party's
	RUN -t 60 -d "guest:cutscene skip refused" -h "COOP_KEEPCUTS=1 COOP_AUDIT=1 $start" -g "COOP_AUDIT=1 COOP_STEPS=+12000:cross:300;~1500:cross:300;~1500:cross:300"
	EXPECT guest "cutscene skip refused: the host's scene"
	REJECTAFTER guest "cutscene skip refused" 1 "cutscene replay [0-9]+: type 14"	# no skip came from the host either
}

scn_cutscene(){	# a script-less cutscene ("jb") on the host: the guest loads, runs and clears its copy from the events
	# COOP_TESTCUT on the guest only prints the "guest cutscene loaded/running" lines. No -d: the skipped intro's own
	# events (special characters, a clear) are replayed first and would satisfy any early match; the test cutscene clears ~15 s in.
	RUN -t 50 -h "COOP_TESTCUT=+2000 COOP_AUDIT=1" -g "COOP_TESTCUT=+2000 COOP_AUDIT=1"
	EXPECT host "cutscene event [0-9]+: type 1 .* name jb"
	EXPECT host "test: host cutscene running 1"
	EXPECT guest "cutscene replay [0-9]+: type 1 jb"
	EXPECT guest "test: guest cutscene loaded 1 running 1"
	EXPECT guest "cutscene replay [0-9]+: type 7"	# started
	EXPECT guest "cutscene replay [0-9]+: type 8"	# cleared (the skipped intro's own clear is replayed too at some rates, not at others)
	REJECT guest "did not load|was stuck"
}
scn_guest_explosion(){	# a grenade of the guest's player goes off on the host too, once
	RUN -t 40 -d "host:guest's explosion type#1" -g "COOP_TESTBOOM=+1500"
	EXPECT guest "test: guest explosion"
	EXPECT host "guest's explosion type"
	REJECT guest "explosion type [0-9]+ shown at"
}
scn_guest_grenade(){	# the guest throws a grenade: the host sees it fly, then explode once
	RUN -t 40 -d "host:guest's explosion type#1" -g "COOP_TESTGRENADE=+1500"
	EXPECT guest "test: guest grenade thrown"
	EXPECT host "guest's projectile type [0-9]+ in flight shown"
	EXPECT host "guest's explosion type"
	REJECT guest "explosion type [0-9]+ shown at"
}
scn_phone_guest(){	# the guest walks up to a ringing payphone: the host's messages play, the host's player stays free
	RUN -t 40 -d "host:the guest took the payphone call#1" -h "COOP_TESTPHONECALL=+1500" -g "COOP_TESTPHONECALL=+2500"
	EXPECT host "test: payphone"
	EXPECT guest "test: guest at the payphone"
	EXPECT host "the guest took the payphone call"
}
scn_timer_text(){
	RUN -t 40 -d "guest:mission timer [0-9]+ counter [0-9]+ from host;guest:draws [1-9]" -h "COOP_TESTTIMER=+1000 COOP_TESTDRAW=+1000" -g "COOP_AUDIT=1"
	EXPECT host "test: mission timer started"
	EXPECT guest "mission timer [0-9]+ counter [0-9]+ from host"
	EXPECT guest "draws [1-9]"
	EXPECT guest "script text from the host"
	if [ "$gkey" = vc ]; then EXPECT guest "script text from the host \\(6 line"; fi	# VC's race screens show 6-8 lines (2 got through before)
}

# --- garages serve the guest: its car in a Pay 'n' Spray is resprayed for the guest's money
scn_garage(){
	# The door only closes on a car the garage takes for the player's, so the cycle proves the stand-in swap. The fresh test world has
	# the script's free respray still on (CGarages::RespraysAreFree), so the price is not checked here.
	RUN -t 70 -d "guest:garage [0-9]+ state 3 -> 4;guest:own car up .* health 1000#3" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_GARAGETEST=+6000" -g "COOP_ENTERCAR=+2500 COOP_DENTMYCAR=+4000 COOP_GIVEMONEY=5000 COOP_GIVEMONEY_AT=+1000 COOP_AUDIT=1"
	EXPECT host "test: guest car parked in the Pay 'n' Spray"
	EXPECT guest "garage [0-9]+ state 1 -> 2"	# door closing on the guest's car
	EXPECT guest "garage [0-9]+ state 3 -> 4"	# and open again after the respray
	EXPECT guest "my car repaired in the host's garage"	# the guest's own car is fixed too (only its colour changed)
	EXPECT guest "garage message GA_"	# the garage's line (CGarages::TriggerMessage) is drawn by the customer
	REJECT guest "DESYNC"
}
scn_garage_bomb(){	# a bomb shop fits the guest's car with the host's garage code and the guest's money (same path as the respray)
	RUN -t 70 -d "guest:garage [0-9]+ state 3 -> 4" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_GARAGETEST=+6000 COOP_GARAGEBOMB=1" -g "COOP_ENTERCAR=+2500 COOP_GIVEMONEY=5000 COOP_GIVEMONEY_AT=+1000 COOP_AUDIT=1"
	EXPECT host "test: guest car parked in the Pay 'n' Spray"
	EXPECT guest "garage [0-9]+ state 1 -> 2"
	EXPECT guest "garage [0-9]+ state 3 -> 4"
	REJECT guest "DESYNC"
}

# --- the link itself: version refusal, the seat ack, a dropped link and the way back, joining by key and by menu, online hosting
scn_version_mismatch(){	# a guest built differently is refused, nothing links
	RUN -t 45 -d "host:VERSION MISMATCH" -g "COOP_FAKEVERSION=1"
	EXPECT host "VERSION MISMATCH: theirs [0-9a-f]+, mine [0-9a-f]+"
	REJECT host "\[COOP\] linked"
	REJECT guest "\[COOP\] linked"
}
scn_join_key(){	# a session key (the settings file's [CoOp] Key, COOP_SESSIONKEY, or "/key" after the join address) is mixed into the version: the same key on both links
	RUN -t 45 -d "guest:guest entered host world" -h "COOP_SESSIONKEY=abc" -g "COOP_SESSIONKEY=abc"
	EXPECT host "\[COOP\] linked"
	EXPECT guest "guest entered host world"
}
scn_join_key_wrong(){	# a guest with another key reads as a version mismatch: refused, never adopted as the peer, nothing links
	RUN -t 45 -d "host:VERSION MISMATCH" -h "COOP_SESSIONKEY=abc" -g "COOP_SESSIONKEY=xyz"
	EXPECT host "VERSION MISMATCH: theirs [0-9a-f]+, mine [0-9a-f]+"
	REJECT host "\[COOP\] linked"
	REJECT guest "\[COOP\] linked"
}
scn_desync_ack(){	# the host never acks the guest's seat: the guest notices within 5 s and gets out
	RUN -t 50 -d "guest:DESYNC" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_BREAKACK=1" -g "COOP_ENTERCAR=+2500"
	EXPECT guest "test: guest entered mirror vehicle"
	EXPECT guest "DESYNC: I sit in vehicle [0-9]+ but the host has me in -1; leaving the car"
}
scn_link_drop(){	# the host's socket closes: both sides time out, the host hosts again, the guest joins again and re-enters
	RUN -t 70 -d "guest:guest entered host world#2" -h "COOP_DROPLINK=+2000"
	EXPECT host "test: link dropped"
	EXPECT host "timeout, silent for [0-9]+ ms"
	EXPECT guest "timeout, silent for [0-9]+ ms"
	EXPECT host "\[COOP\] hosting" 2
	EXPECT guest "\[COOP\] linked" 2
	EXPECT guest "guest entered host world" 2
}
scn_late_join_cutscene(){	# the guest drops out while the host's cutscene runs and comes back into it: the open cutscene's setup is replayed again
	RUN -t 70 -d "guest:\[COOP\] linked#2;guest:cutscene replay [0-9]+: type 1 jb#2;guest:test: guest cutscene loaded 1 running 1" -h "COOP_TESTCUT=+2000 COOP_TESTCUTEND=+20000 COOP_DROPLINK=+4500 COOP_AUDIT=1" -g "COOP_TESTCUT=+2000 COOP_AUDIT=1"
	EXPECT guest "\[COOP\] linked" 2
	EXPECT guest "cutscene replay [0-9]+: type 1 jb" 2
	EXPECT guest "test: guest cutscene loaded 1 running 1"
	REJECT guest "did not load|was stuck"
}
scn_fkeys_join(){	# F9 hosts, the guest opens the address box (F10 path), types the address and joins
	RUN -t 60 -d "guest:guest entered host world" -h "COOP_AUTO= COOP_PRESS=8@200" -g "COOP_AUTO=joinentry COOP_TYPE=127.0.0.1"
	EXPECT host "\[COOP\] hosting"
	EXPECT guest "address box opened"
	EXPECT guest "joining 127.0.0.1"
	EXPECT guest "guest entered host world"
}
scn_disconnect(){	# the guest picks CO-OP > DISCONNECT in its pause menu: the link ends, the guest stays out (no rejoin by itself), the host hosts again
	RUN -t 40 -d "guest:disconnected by this player;host:guest gone: hosting again" -g "COOP_DISCONNECT=+3000"
	EXPECT guest "test: disconnect picked"
	EXPECT guest "disconnected by this player: no rejoin"
	EXPECT host "guest gone: hosting again by itself"
	REJECT guest "joining again by itself"
}

scn_menu_start(){	# a new game from the main menu's CO-OP HOST / JOIN: the host holds the script until the guest is in
	RUN -m menu -t 90 -d "guest:guest entered host world;guest:test: both players placed;host:test: both players placed" -h "COOP_SKIPINTRO=1 COOP_QUIET=1" -g "COOP_SKIPINTRO=1 COOP_QUIET=1"
	EXPECT host "menu: CO-OP > HOST from the main menu"	# the plugins: picked on the CO-OP page they put in the exe's menu
	EXPECT guest "menu: CO-OP > JOIN from the main menu"
	EXPECT host "\[COOP\] hosting"
	EXPECT guest "address box opened"
	EXPECT guest "joining 127.0.0.1"
	EXPECT guest "guest entered host world"
}
scn_host_online(){	# F11 against a pretend router (tools/fake-igd.py): the port is mapped, the external address shown, the mapping removed at link loss
	python3 -I "$core/tools/fake-igd.py" 19000 19001 > /dev/null 2>&1 & local igd=$!
	sleep 1
	RUN -t 70 -d "host:upnp: mapping for UDP [0-9]+ removed" -h "COOP_AUTO=hostonline COOP_SSDP=127.0.0.1:19000 COOP_DROPLINK=+2000"
	kill $igd 2>/dev/null
	EXPECT host "upnp: mapped UDP [0-9]+ via 127.0.0.1:19001/ctl, ONLINE: FRIEND JOINS 203.0.113.5 PORT [0-9]+"
	EXPECT host "upnp: mapping for UDP [0-9]+ removed"
	EXPECT guest "\[COOP\] linked" 2
}

# --- the guest as a player in the host's world: wanted, arrested, killed on foot and in cars, back beside the host after
scn_guest_dies_after_crimes(){	# the guest punches a civilian, then dies within a few seconds: its stars stay gone after the respawn (the blows' crime events, kept 10 s for witnesses, and blows still on their way brought them back: hand test 2026-10-26)
	RUN -t 90 -d "host:test: 15 s after the guest came back" -h "COOP_QUIET=0 COOP_DROPMISSION=eight COOP_SPAWNPED=+500 COOP_SCRIPTKILL=+3000 COOP_SCRIPTKILLWEAPON=0 COOP_KEEPWANTED=1 COOP_COPLOG=1 COOP_SPAWNCOPCAR=+2000 COOP_SPAWNCOPCARAT=1302,-861,15.5,180 COOP_HURTAVATAR=+12000 COOP_HURTDMG=2500" -g "COOP_QUIET=0 COOP_PUNCH=+4000 COOP_PUNCHUNTIL=+8000 COOP_HITBURST=+9000 COOP_HITBURSTN=8 COOP_KEEPWANTED=1 COOP_VITALS=1"
	EXPECT host "guest hit applied to ped [0-9]+"	# crimes before the death
	EXPECT host "guest died: its wanted level cleared"
	EXPECT guest "guest respawned"
	EXPECT host "test: 15 s after the guest came back: guest wanted 0 chaos 0"
}
LATEHITS_RUN(){	# $1 host env for the end (a death or an arrest): the guest shoots a cop, its hit events held 2.5 s (COOP_EVDELAY: a slow link's in-flight events) so they land after it; 15 s after it is back its stars are still 0
	RUN -t 90 -d "host:test: 15 s after the guest came back" -h "COOP_SPAWNPED=+500 COOP_SPAWNPEDMODEL=cop COOP_SPAWNPEDAT=1305.5,-866,15 COOP_COPLOG=1 COOP_KEEPWANTED=1 $1" -g "COOP_HITBURST=+6500 COOP_HITBURSTN=3 COOP_EVDELAY=9000 COOP_KEEPWANTED=1 COOP_VITALS=1"
	EXPECT host "arrives while it is out of play"
	REJECT host "stand-in wanted: SetWantedLevel(NoDrop)? [1-9]"	# every crime here lands late: any star is the bug (unguarded the hits raised 2 stars after the death)
	EXPECT host "test: 15 s after the guest came back: guest wanted 0 chaos 0"
}
scn_guest_dies_late_hits(){	# its shots at a cop land after it died: no stars by the respawn (hand test 2026-10-26: 2 stars beside the host after dying)
	LATEHITS_RUN "COOP_HURTAVATAR=+8000 COOP_HURTDMG=2500"
	EXPECT host "guest died: its wanted level cleared"
}
scn_guest_busted_late_hits(){	# its shots at a cop land after it was busted: no stars at the police station (the arrest had no such guard)
	LATEHITS_RUN "COOP_ARRESTGUEST=+8000"
	EXPECT host "guest busted"
}
scn_guest_dies_late_blast(){	# a guest blast beside a cop lands after the guest died (COOP_EVDELAY): the explosion is nobody's, no stars (it went off as the stand-in's and the cop's death was its crime)
	RUN -t 90 -d "host:test: 15 s after the guest came back" -h "COOP_SPAWNCAR=+0 COOP_SPAWNMODEL=police COOP_SPAWNAT=1306,-860,15,0 COOP_COPLOG=1 COOP_KEEPWANTED=1 COOP_HURTAVATAR=+8000 COOP_HURTDMG=2500" -g "COOP_TESTBOOM=+6500 COOP_TESTBOOMAT=1306,-860,15 COOP_EVDELAY=9000 COOP_KEEPWANTED=1 COOP_EVENTLOG=1"
	EXPECT host "guest's explosion type [0-9]+ shown"
	EXPECT host "guest died: its wanted level cleared"
	REJECT host "stand-in wanted: SetWantedLevel(NoDrop)? [1-9]"
	EXPECT host "test: 15 s after the guest came back: guest wanted 0 chaos 0"
}
scn_kills_survive_relink(){	# the guest kills a ped, the link drops and comes back: its kill count keeps that kill (the host's count restarts with the link, and the guest's base was its profile's: "guest kills now 0", saved lower)
	RUN -t 80 -d "guest:guest entered host world#2" -h "COOP_SPAWNPED=+500 COOP_SPAWNPEDAT=1306,-864,15" -g "COOP_HITNPC=+3000 COOP_DROPLINK=+9000"
	EXPECT host "guest's kill 1 "
	EXPECT guest "guest kills now [1-9]"
	EXPECT guest "guest entered host world" 2
	REJECTAFTER guest "guest entered host world" 2 "guest kills now 0"	# (a new game starts with a count of its own that the first entry resets: from the second entry on it must not fall back)
}
scn_cash_both_take(){	# $50 cash on the ground: the host steps on it, the guest 0.2 s later while the host's word of it is held (COOP_EVDELAY on the host): one pickup, paid once (both were paid)
	RUN -t 40 -d "host:wallet: guest .*balance#1" -h "COOP_PICKSPAWN=+1000 COOP_PICKMODEL=money COOP_PICKTYPE=7 COOP_TELEPORT2=1306,-875,15 COOP_TELEPORT2_AT=+5000 COOP_EVDELAY=6000" -g "COOP_PICKLISTSTOP=+2500 COOP_TELEPORT2=1306.8,-874.2,15 COOP_TELEPORT2_AT=+5300"
	EXPECT guest "pickup taken: model"	# the guest collected it too
	EXPECT host "wallet: the guest took cash the host had already taken: -[0-9]+"
}
scn_car_damage_next_car(){	# the host hits the guest's car just after the guest got out (its packets 4 s late: COOP_SIMLAG on the guest, so the host still has it seated); the guest's next car does not take that damage (it did: the total had no per-car baseline)
	RUN -t 50 -d "guest:test: guest entered mirror vehicle#2" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNAT2=1320,-868,15,0 COOP_HITGUESTCAR=+7000" -g "COOP_SIMLAG=4000,0 COOP_ENTERCAR=+2500 COOP_REALEXIT=+5000 COOP_TELEPORT2=1324,-868,15 COOP_TELEPORT2_AT=+9000 COOP_REARM=+9500"
	EXPECT host "test: hit the guest's car [0-9]+ for 300 \\(seated here 1\\)"	# counted for the car the host still has it in
	EXPECT guest "test: guest leaving vehicle"
	EXPECT guest "test: guest entered mirror vehicle" 2
	REJECT guest "my car took [0-9]+ damage on the host"
}
scn_guest_dies_loses_cops(){	# the guest at three stars with the town's police on it dies: as the host's own death, its stars go and no cop is after it once it is back (hand test: "guest died but didn't lose the cops")
	RUN -t 100 -d "host:test: 15 s after the guest came back" -h "COOP_DROPMISSION=eight COOP_QUIET=0 COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=3 COOP_KEEPWANTED=1 COOP_COPLOG=1 COOP_HURTAVATAR=+30000 COOP_HURTDMG=2500 COOP_SPAWNCOPCAR=+3000 COOP_SPAWNCOPCARAT=1302,-861,15.5,180" -g "COOP_QUIET=0 COOP_KEEPWANTED=1 COOP_VITALS=1 COOP_AUDIT=1"
	EXPECT host "cops: [1-9][0-9]* within 150 m of the guest"	# the police came (for the guest's stars: the host is not wanted; the scenario brings a car of them, the town's own came late in 1 run of 3 beside others)
	EXPECT host "guest died: its wanted level cleared"
	EXPECT guest "guest respawned"
	EXPECT guest "guest HUD wanted level now 0"
	EXPECT host "test: 15 s after the guest came back: guest wanted 0 chaos 0, cops going for it 0, on its pursuit list 0"
	REJECT host "CRASH"
}
scn_guest_busted_loses_cops(){	# the same with an arrest: busted, its stars go and the cops leave it alone after the release
	RUN -t 100 -d "host:test: 15 s after the guest came back" -h "COOP_DROPMISSION=eight COOP_QUIET=0 COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=3 COOP_KEEPWANTED=1 COOP_COPLOG=1 COOP_ARRESTGUEST=+30000 COOP_SPAWNCOPCAR=+3000 COOP_SPAWNCOPCARAT=1302,-861,15.5,180" -g "COOP_QUIET=0 COOP_KEEPWANTED=1 COOP_VITALS=1 COOP_AUDIT=1"
	EXPECT host "cops: [1-9][0-9]* within 150 m of the guest"
	EXPECT host "guest busted|guest died: its wanted level cleared"	# the police may shoot it dead before the test's arrest
	EXPECT guest "guest respawned"
	EXPECT guest "guest HUD wanted level now 0"
	EXPECT host "test: 15 s after the guest came back: guest wanted 0 chaos 0, cops going for it 0, on its pursuit list 0"
	REJECT host "CRASH"
}
scn_mission_fail_guest_dies(){	# the guest wasted during a story mission (Drive Misty For Me) fails it on the host, and the guest gets the MISSION FAILED text
	RUN -t 100 -d "host:failed: the guest was wasted;guest:guest respawned" -h "COOP_STEPS=+500:launch:21 COOP_MISSIONLOG=1 COOP_HURTAVATAR=+40000 COOP_HURTDMG=2500" -g "COOP_VITALS=1 COOP_AUDIT=1"
	EXPECT host "mission 21 launched"
	EXPECT host "mission luigi3 failed: the guest was wasted"
	EXPECT guest "guest respawned"
	REJECT host "CRASH"
}
scn_mission_fail_host_dies_guest_started(){	# the guest started the mission (its skin in the cutscene) and the host is wasted: the mission fails as in a mission the host started (a stream, 0.6.0: it went on)
	RUN -t 110 -d "host:mission failed|NOT failed though" -h "COOP_STEPS=+500:launchguest:21 COOP_MISSIONLOG=1 COOP_KILLHOST=+40000 COOP_AUDIT=1" -g "COOP_AUDIT=1"
	EXPECT host "mission 21 started by the guest|mission 21 launched"
	EXPECT host "test: host shot dead"
	EXPECT host "mission failed"
	REJECT host "NOT failed though the host is wasted"
}
scn_mission_fail_host_dies_after_failed(){	# a mission failed before (the story has passed missions: the engine's mission retry state engages and, with its prompt unanswered or escaped, stays set); the next mission must still fail when the host dies (Triads and Tribulations has nothing that resets it: several sessions on streams, 0.6.0, "the mission went on after the host died")
	RUN -t 150 -d "host:mission failed#2" -h "COOP_STEPS=+300:lastpassed;~200:launch:34;~2000:say:launched;?ctl:say:playing;~3000:diehost;~3000:say:died;?ctl:launch:34;~2000:say:launched;?ctl:say:playing;~3000:diehost COOP_MISSIONLOG=1 COOP_AUDIT=1" -g "COOP_AUDIT=1"
	EXPECT host "mission failed" 2
	REJECT host "NOT failed though the host is wasted"
}
scn_mission_fail_host_dies(){	# the same in a mission the host started
	RUN -t 110 -h "COOP_STEPS=+500:launch:21 COOP_MISSIONLOG=1 COOP_KILLHOST=+40000 COOP_AUDIT=1" -g "COOP_AUDIT=1"
	EXPECT host "test: host shot dead"
	EXPECT host "mission failed"
	REJECT host "NOT failed though the host is wasted"
}
scn_own_script_fire_guest(){	# a lasting fire the guest's own script lit before it joined (GTA III's intro wreck on the bridge) is not in the host's world: it goes out on the guest within seconds; the host's own reaches the guest and stays. No map effect is removed
	RUN -t 45 -d "guest:effect type [0-9]+ at .*: not in the host's world, this game's own removed" -h "COOP_AUDIT=1 COOP_STEPS=+9000:scriptfire" -g "COOP_AUDIT=1 COOP_STEPS=+3000:scriptfire"
	EXPECT guest "test: step scriptfire"
	EXPECT guest "effect type [0-9]+ at .*: not in the host's world, this game's own removed" 1
	EXPECT guest "effect started: type"	# the host's own fire, lit later, shows on the guest
}
scn_crash_report(){	# a game that dies leaves a CRASH line with its stack in its log, whatever the kind: a bad write, abort(), a stack overflow (a host's log of 0.6.0 stopped mid-play without a line). The suite fails a crashed game by rule, so this one reads the lines itself
	local k; for k in "" abort overflow; do
		RUN -t 30 -d "guest:CRASH" -h "COOP_AUDIT=1" -g "COOP_AUDIT=1 COOP_STEPS=+3000:crashnow:$k"
		grep -a -qE "\[COOP\] CRASH (signal|exception|abort)" "$(LOG guest)" && echo "  ok   guest: CRASH line after crashnow:${k:-nil}" || { echo "  FAIL guest: no CRASH line after crashnow:${k:-nil}"; fails=$((fails+1)); }
		fails=$((fails > 0 ? fails - 2 : 0))	# RUN counted the dead game and its crash line: both are the point here
	done
	[ $fails -lt 0 ] && fails=0
}
scn_hang_report(){	# a main loop that stands still 25 s is reported with the main thread's stack, and its return is too
	RUN -t 60 -d "guest:HANG over" -h "COOP_AUDIT=1" -g "COOP_AUDIT=1 COOP_STEPS=+3000:hangnow:25"
	EXPECT guest "\[COOP\] crash watch on"
	EXPECT guest "\[COOP\] HANG: the main loop has not turned for 2[0-9] s"
	EXPECT guest "\[COOP\] HANG over: the main loop turns again after 2[0-9] s"
}
scn_mission_fail_guest_busted(){	# the guest busted during a story mission fails it on the host
	RUN -t 100 -d "host:failed: the guest was busted;guest:guest respawned" -h "COOP_STEPS=+500:launch:21 COOP_MISSIONLOG=1 COOP_ARRESTGUEST=+40000" -g "COOP_VITALS=1 COOP_AUDIT=1"
	EXPECT host "mission 21 launched"
	EXPECT host "mission luigi3 failed: the guest was busted"
	EXPECT guest "guest respawned"
	REJECT host "CRASH"
}
scn_guest_wanted(){	# the stand-in's wanted level reaches the guest's HUD
	RUN -t 50 -d "host:cops: .*guest wanted 3" -h "COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=3 COOP_COPLOG=1 COOP_KEEPWANTED=1" -g "COOP_KEEPWANTED=1"
	EXPECT host "test: the guest is now wanted at level 3, the host at 0"
	EXPECT guest "guest HUD wanted level now 3"
	EXPECT host "cops: .*\(guest wanted 3, host wanted 0\)"
}
scn_guest_arrest(){	# a cop arrests the stand-in: the guest is busted, respawns and comes back to the host
	RUN -t 80 -d "guest:guest respawned" -h "COOP_ARRESTGUEST=+2000 COOP_TESTDEADCHECK=1" -g "COOP_VITALS=1"
	EXPECT host "test: cop arrests the guest"
	EXPECT host "the script sees the guest arrested"
	EXPECT host "guest busted"
	EXPECT guest "busted by the host's police"
	EXPECT guest "guest respawned, back next to the host"
}
scn_guest_shot_dead(){	# the guest's avatar is shot dead on the host: the guest dies, respawns and comes back
	RUN -t 80 -d "guest:guest respawned" -h "COOP_HURTAVATAR=+2000 COOP_HURTDMG=2500 COOP_TESTDEADCHECK=1" -g "COOP_VITALS=1"
	EXPECT host "test: avatar shot"
	EXPECT host "the script sees the guest dead"
	EXPECT guest "hit [0-9]+ taken from the host's game: .*health [0-9]+ -> 0"	# the blow reaches the guest's own player
	EXPECT guest "vitals guest: health 0"
	EXPECT guest "guest respawned, back next to the host"
}
scn_guest_enters_dead(){	# the guest dies in its own world just before it joins (a host load or a rejoin while it was dead or busted): it arrives alive beside the host, no hospital (the user's "the guest spawns at the hospital even when loading a save")
	RUN -t 50 -d "guest:vitals guest: .*#15" -h "COOP_MISSIONSPASSED=1" -g "COOP_DIEBEFOREENTER=1 COOP_VITALS=1"
	EXPECT guest "test: guest shot dead before entering"
	EXPECT guest "the guest enters the host's world (dead|busted|between death and restart)"
	EXPECT guest "guest placed [0-9.]+ m from the host"
	REJECT guest "guest respawned at"	# the hospital
	REJECT guest "vitals guest: health 0 .*wb 0 state 1"
}
scn_guest_respawn_hospital(){	# after the first mission the guest dies and wakes at the host's hospital, as in single player (before it: beside the host)
	RUN -t 80 -d "guest:guest respawned" -h "COOP_MISSIONSPASSED=1 COOP_HURTAVATAR=+2000 COOP_HURTDMG=2500" -g "COOP_VITALS=1"
	EXPECT guest "guest respawned at -?[0-9]+ -?[0-9]+ -?[0-9]+ \\(hospital or police station; [1-9][0-9]* hospitals"	# the host's restart points (misc part 5), not beside the host
	REJECT guest "guest respawned, back next to the host"
	EXPECT guest "guest respawned at .*screen fade (2[0-4][0-9]|25[0-5])$"	# its own wasted fade ran (the host's unfaded screen wiped it every packet)
}
scn_host_dies_own_fade(){	# the host dies: its wasted fade and the fade-in after the hospital stay on its screen, the guest's never fades
	RUN -t 60 -d "host:the host's own fade is over" -h "COOP_KILLHOST=+2000 COOP_AUDIT=1" -g "COOP_AUDIT=1"
	EXPECT host "test: host shot dead"
	EXPECT host "fade on the host's screen only"
	EXPECT host "the host's own fade is over"
	REJECT guest "fade (in|out) from the host"
}
scn_guest_car_blown(){	# the car the guest sits in blows up on the host: the guest dies in it and respawns
	RUN -t 80 -d "guest:guest respawned" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_BLOWCAR=+6000" -g "COOP_ENTERCAR=+2500 COOP_VITALS=1"
	EXPECT host "test: car blown up"
	EXPECT host "guest's avatar died"
	EXPECT guest "killed in the host's world"
	EXPECT guest "guest respawned, back next to the host"
}
scn_guest_car_flipped(){	# the guest's car lands on its roof (the guest owns its motion): the host's copy shows it upside down
	RUN -t 60 -d "host:up -(0\\.[89][0-9]|1\\.00)" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0" -g "COOP_ENTERCAR=+2500 COOP_VITALS=1 COOP_FLIPGUESTCAR=+6000"
	EXPECT guest "test: guest's car flipped"
	EXPECT guest "own car up -(0\\.[89][0-9]|1\\.00)"
	EXPECT host "guest vehicle at .* up -(0\\.[89][0-9]|1\\.00)"
	REJECT guest "DESYNC"
}

# --- in and out of cars (the steal scenarios cover the entries): the host gets out, the guest gets out, a boat
scn_host_exit(){
	RUN -t 60 -d "guest:avatar out at wall" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_HOSTEXIT=+9000"
	EXPECT host "player seated at wall"
	EXPECT guest "avatar seated at wall"
	WALLDIFF host "player state 44 -> 54" guest "avatar out at wall" 600	# the avatar leaves the seat as the exit starts and plays the host's own exit anims
}
scn_host_exit_door_open(){	# the host gets out of the car the guest rides in and leaves its door swinging: the guest's passenger leaves that door alone (VC's player pulled the driver's door shut from any seat, for ever, as the door kept coming open)
	RUN -t 50 -d "host:test: the driver's door;guest:avatar out at wall" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_HOSTEXIT=+14000 COOP_DOORSWING=+19000" -g "COOP_REALENTER=+6000 COOP_KEY=1 COOP_KEYSIDE=here"
	EXPECT guest "player sat in|my car .* seats from host|I send: veh [0-9]+ seat [1-9]"
	REJECT guest "player pulls the driver's door"
	REJECT guest "DESYNC|left vehicle"
}
scn_nan_ped_host(){	# a street ped's pose goes NaN on the host (VC: the host's car knocked a Faggio rider off, RemoveAndAdd crashed on its sector): logged, stopped and put back on the map, no crash
	RUN -t 40 -d "host:went NaN" -h "COOP_NANPED=+3000"
	EXPECT host "test: ped [0-9]+ made NaN"
	EXPECT host "ped [0-9]+ .* went NaN .* stopped and set at"
}
scn_guest_exit(){
	RUN -t 60 -d "host:avatar out at wall" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0" -g "COOP_REALENTER=+2500 COOP_KEY=1 COOP_KEYSIDE=here COOP_REALEXIT=+12000"
	EXPECT guest "test: guest leaving vehicle"
	WALLDIFF guest "player state 44 -> 54" host "avatar out at wall" 600
}
scn_guest_exit_rolled(){	# the guest drives, brakes to a stop and gets out: its car stays where it stopped on both sides (it jumped forward after the exit)
	RUN -t 60 -d "host:test: watched car.*driver 0#30;guest:test: watched car.*driver 0#30" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=-1373,-978,11,270 COOP_WATCHCAR=1" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3000 COOP_DRIVE=1 COOP_DRIVEFROM=+5000 COOP_DRIVEUNTIL=+8000 COOP_REALEXIT=+8500 COOP_WATCHCAR=1"
	EXPECT host "the car the guest got out of is placed by this game again"
	REJECT host "watched car jumped"
	REJECT guest "watched car jumped"
}
scn_boat_passenger_inputs(){	# the guest rides in the host's Predator holding the throttle, the steering and the gun: the boat stays where the host keeps it and no gun fires (the passenger's pad steered its copy and fired)
	RUN -t 80 -d "guest:boarded boat;guest:guest sees car predator#6" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=predator COOP_STEPS=+3000:tp:-1298.7,-1064,3;~1000:enter" -g "COOP_GOTO=runway,0,7 COOP_TELEPORT2=-1298.7,-1068,3,180 COOP_TELEPORT2_AT=+7000 COOP_REALENTER=+9000 COOP_ENTERBOAT=1 COOP_KEY=1 COOP_KEYSIDE=here COOP_DRIVE=1 COOP_DRIVESTEER=60 COOP_DRIVEFROM=+14000 COOP_DRIVEFIRE=+14000 COOP_AUDIT=1"
	EXPECT guest "boarded boat [0-9]+ as its passenger"
	REJECT guest "guest sees car predator at -1[23][0-9][0-9] -(9[0-9][0-9]|10[0-4][0-9]|10[89][0-9]|1[1-9][0-9][0-9])"	# never moved off its spot (-1299 -1066) by the passenger
}
scn_boat_guns_host(){	# the host fires the Predator's guns: the guest sees and hears them on its copy of the boat (they fired on the driver's screen only)
	RUN -t 60 -d "guest:the other player's boat guns fired" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=predator COOP_STEPS=+3000:tp:-1298.7,-1064,3;~1000:enter COOP_HOSTCANNON=+9000 COOP_FREECONTROLS=1" -g "COOP_GOTO=runway,0,7 COOP_TELEPORT2=-1298,-1040,12,180 COOP_TELEPORT2_AT=+1500"
	EXPECT guest "the other player's boat guns fired [0-9]+ time\\(s\\): shown on boat"
}
scn_boat_guns_guest(){	# the guest drives the host's Predator and fires: the host sees and hears them on its copy
	RUN -t 70 -d "host:the other player's boat guns fired" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=predator" -g "COOP_GOTO=runway,0,7 COOP_TELEPORT2=-1298,-1040,12,180 COOP_TELEPORT2_AT=+1500 COOP_ENTERCAR=+3000 COOP_ENTERBOAT=1 COOP_DRIVEFIRE=+6000"
	EXPECT host "the other player's boat guns fired [0-9]+ time\\(s\\): shown on boat"
}
scn_boat_guns_guest_damage(){	# the rounds of the Predator the guest drives damage a host vehicle (they hit as nobody's, and the guest only sends its own player's hits: Asuka's Gone Fishing could not be done from the guest's boat; a stream, 0.6.0)
	RUN -t 70 -d "host:guest hit applied to vehicle" -h "COOP_AUDIT=1 COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=predator" -g "COOP_AUDIT=1 COOP_GOTO=runway,0,7 COOP_TELEPORT2=-1298,-1040,12,180 COOP_TELEPORT2_AT=+1500 COOP_ENTERCAR=+3000 COOP_ENTERBOAT=1 COOP_STEPS=+7000:fixedgun;~500:fixedgun;~500:fixedgun"
	EXPECT guest "test: step fixedgun: one round into the vehicle"
	EXPECT host "guest hit applied to vehicle [0-9]+: weapon [0-9]+ damage 15"
}
scn_dodo_passenger(){	# the host sits in a Dodo, the guest presses the enter key beside it: it takes the passenger seat
	RUN -t 60 -d "host:guest took seat [1-3] of vehicle" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNMODEL=dodo COOP_HOSTWALK=+2500 COOP_FREECONTROLS=1" -g "COOP_REALENTER=+12000 COOP_KEY=1 COOP_KEYSIDE=here"
	EXPECT host "player seated"
	EXPECT host "guest took seat [1-3] of vehicle"
}
scn_boat_passenger(){	# the host drives a boat at the shore, the guest beside it presses the enter key: it takes the passenger seat
	RUN -t 80 -d "host:guest took seat;host:frame dumped#2" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=speeder COOP_STEPS=+3000:tp:-1298.7,-1064,3;~1000:enter COOP_CAMSIDE=+14000 $(SHOT host +16000,30,2)" -g "COOP_GOTO=runway,0,7 COOP_TELEPORT2=-1298.7,-1068,3,180 COOP_TELEPORT2_AT=+7000 COOP_REALENTER=+9000 COOP_ENTERBOAT=1 COOP_KEY=1 COOP_KEYSIDE=here"	# both stand on its deck (a boat is boarded from on it or beside it)
	EXPECT host "test: step enter: vehicle [0-9]+ model 142 seat 0"
	EXPECT guest "boarded boat [0-9]+ as its passenger \\(seat 1\\), the other player at the wheel"
	EXPECT host "guest took seat [1-3] of vehicle"
}
scn_boat(){	# the guest drives the host's boat (boats read the guest pad through PrepareGuestPad too)
	# at the runway's west end: the harbour yard's nearest water is 115 m out, and a mirror that far is not a priority model request
	# (the guest's vehicle model budget may be full), so the boat would never appear on the guest
	RUN -t 80 -d "host:guest vehicle at .* speed (0\.[1-9]|[1-9])" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=speeder" -g "COOP_GOTO=runway,0,7 COOP_TELEPORT2=-1298,-1040,12,180 COOP_TELEPORT2_AT=+1500 COOP_ENTERCAR=+3000 COOP_ENTERBOAT=1 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+5000"	# the boat lands at -1299,-1066: the guest goes to the shore above it (a model is only a priority request within 60 m)
	EXPECT guest "test: guest entered mirror vehicle"
	EXPECT host "guest took seat 0 of vehicle"
	EXPECT host "guest vehicle at .* speed (0\.[1-9]|[1-9])"
	REJECT guest "DESYNC"
}
scn_seat_blip(){	# one packet without the guest's seat (seen online): the avatar stays seated and driving
	RUN -t 65 -d "host:seated avatar: state 44 inVeh 1 visible 1#8" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SEATBLIP=3000" -g "COOP_REALENTER=+2500 COOP_KEY=1 COOP_KEYSIDE=here"
	EXPECT host "guest took seat 0 of vehicle"
	EXPECT host "seated avatar: state 44 inVeh 1 visible 1" 8	# 44 = PED_DRIVING
	REJECT host "guest left vehicle|pulled out|avatar out at wall|guest took seat [1-9] of vehicle"	# before the 300 ms debounce the avatar's exit started, the re-seat warped it back mid-exit and the finished exit evicted the guest
	REJECT guest "pulled out of the vehicle by the host"
}
scn_drive_predict(){	# the guest drives its car down the runway: predicted locally, input to motion short, no snaps to the host's copy
	RUN -t 60 -d "guest:own car jerk#3" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNHEADING=270" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+2500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+3500 COOP_LATTEST=1"
	EXPECT guest "test: guest entered mirror vehicle"
	MEDIAN guest "input to motion: ([0-9]+) ms" le 400
	MEDIAN guest "own car jerk ([0-9.]+) m" le 0.05
	EXPECT guest "own car jerk .*predicted"
	REJECT guest "snapped|DESYNC"
}

# --- the other player's moves and look: a punch, the outfit change, a weather change, script sounds
scn_punch(){	# the guest punches: its avatar on the host plays the same anim
	RUN -t 45 -d "host:animwatch host guestplayer -1 on (4[4-9]|5[0-9]|6[6-9]|7[0-9]) " -h "COOP_ANIMWATCH=1" -g "COOP_PUNCH=+1000 COOP_PUNCHUNTIL=+6000 COOP_ANIMWATCH=1"
	EXPECT guest "test punch" 1	# (two at the guest's old 60 fps; the run ends when the host shows the first)
	EXPECT host "animwatch host guestplayer -1 on (4[4-9]|5[0-9]|6[6-9]|7[0-9]) "	# a punch or fight anim on the avatar (its whole set comes from the guest)
}
scn_undress(){	# the script's UNDRESS/DRESS of the host player while the guest sits in a car: both avatars survive and are dressed again
	RUN -t 60 -d "host:test: player dressed;guest:cutscene replay [0-9]+: type 16" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_TESTUNDRESS=+6000" -g "COOP_REALENTER=+2500 COOP_KEY=1 COOP_KEYSIDE=here COOP_AUDIT=1"
	EXPECT host "test: player undressed"
	EXPECT host "test: player dressed"
	EXPECT guest "cutscene replay [0-9]+: type 15"
	EXPECT guest "cutscene replay [0-9]+: type 16"
	REJECT guest "DESYNC"
}
scn_weather(){	# the host forces a weather and a clock: the guest shows the same
	RUN -t 50 -d "guest:weather guest: clock 14:[0-5][0-9] old 2 new 2" -h "COOP_SETWEATHER=2 COOP_WEATHERLOG=1" -g "COOP_WEATHERLOG=1"
	EXPECT host "weather host: clock 14:[0-5][0-9] old 2 new 2"
	EXPECT guest "weather guest: clock 14:[0-5][0-9] old 2 new 2"
}
scn_sounds(){	# script sound events (one-off, looping add/remove) are replayed on the guest
	# 400 frames after the link: the guest must be in the host world by then (sounds are volatile, resent for 4 s only); the skipped
	# intro's own looping sounds (types 25/26) are replayed first, so the one-off type 24 is the marker
	local loops=2; [ "$gkey" = vc ] && loops=1	# (VC's dropped intro makes no looping sounds of its own: the test's pair is all there is)
	RUN -t 60 -d "guest:cutscene replay [0-9]+: type 24#2;guest:cutscene replay [0-9]+: type 26#$loops" -h "COOP_TESTSOUND=400"
	EXPECT guest "cutscene replay [0-9]+: type 24" 2
	EXPECT guest "cutscene replay [0-9]+: type 25" $loops
	EXPECT guest "cutscene replay [0-9]+: type 26" $loops
}

# --- far apart: the host warps and the guest follows, a mirror out of range goes, the host populates around a far guest
scn_host_warp_seated(){	# the host is warped away sitting in a car (a mission start: JM4 puts it in the Sentinel in Joey's garage): the guest following it lands on the pavement, not 3 m beside the car in its path (the car drove into the guest)
	RUN -t 60 -d "host:test: at spot shop;guest:host was warped, guest follows#2" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_FREECONTROLS=1 COOP_GOTO=shop COOP_GOTO_AT=+9000"
	EXPECT guest "the host sits in a car: the guest goes to the pavement [0-9]+ m off"
}
scn_jm4_sentinel_out(){	# Cipriani's Chauffeur: after the intro the script drives the Sentinel, the host at the wheel, out of Joey's garage while the guest stands outside: it reaches the street (it hit something and was thrown, hand test 2026-10-25)
	RUN -t 90 -d "host:host at 1[12][0-9][0-9] -[0-9]+ [0-9-]+, vehicle mafia#6" -h "COOP_AUDIT=1 COOP_HITBUILDINGS=1 COOP_STEPS=+1000${JM4NEAR:+:tp:1186,-850,-100;~3000}:launchmenu:27" -g "COOP_STEPS=+3000:tp:${JM4GUEST:-1192.5,-873.8,-100}"
	EXPECT host "host at 119[5-9] -87[0-9] [0-9]+, vehicle mafia"	# out at the script's mark, 1198.5 -871.4 (started from the menu far away: the host is moved to Joey's first)
	REJECT host "host at [0-9]+ -[0-9]+ -[0-9]+, vehicle mafia"	# never under the map (it fell to z -106)
}
scn_host_warp(){
	RUN -t 50 -d "host:test: at spot shop;guest:host was warped" -h "COOP_GOTO=shop COOP_GOTO_AT=+3000"
	EXPECT host "test: at spot shop"
	EXPECT guest "host was warped, guest follows"
}
scn_mirror_range(){	# both leave the test car 500 m behind: the guest's mirror of it is gone
	RUN -t 55 -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_GOTO=shop COOP_GOTO_AT=+7000" -g "COOP_GOTO=shop,0,-6 COOP_GOTO_AT=+7500 COOP_MIRRORLOG=1"	# no -d: the first count line is 0/0 too
	EXPECT guest "test: at spot shop"
	EXPECT guest "mirror car appeared [0-9]+ m away"
	EXPECT guest "mirrors near me: 0 peds, 1 vehicles"
	EXPECT guest "mirrors near me: 0 peds, 0 vehicles \(of 0 / 0 total\)" 3	# before the car, and after leaving it
}
scn_second_pass(){	# traffic on: the host's population runs for the far-away guest too
	RUN -t 70 -d "host:near guest [1-9][0-9]* peds" -h "COOP_QUIET=0 COOP_HOSTPOP=1" -g "COOP_QUIET=0 COOP_TELEPORT2=830,-830,15 COOP_TELEPORT2_AT=+2000"
	EXPECT host "host world: near host [0-9]+ peds [0-9]+ vehicles, near guest [1-9][0-9]* peds"
}

# --- what a car does besides moving, and fire: engine running, a script's door lock, the alarm, the radio station; peds and players burning
scn_fire_ped(){	# the host's civilian burns: the guest's mirror of it burns too (visual: mirrors are fireproof)
	RUN -t 100 -d "guest:mirror ped [0-9]+ fire out" -h "COOP_SPAWNPED=+500 COOP_BURNPED=+2500"	# a burning ped dies and burns on for a while
	EXPECT host "test: civilian set on fire"
	EXPECT guest "mirror ped [0-9]+ on fire"
	EXPECT guest "mirror ped [0-9]+ fire out"
}
scn_cross_guest(){	# the guest holds cross: the host's script button check (IS_BUTTON_PRESSED 0 16) sees it
	RUN -t 30 -d "host:test: the guest holds cross#1" -h "COOP_TESTCROSS=1" -g "COOP_TESTCROSS=+1500"
	EXPECT host "test: the guest holds cross"
}
scn_cesna_guest(){	# the host's script starts the drug-run plane: the guest starts its own copy off the synced clock
	RUN -t 40 -d "guest:drug plane: host status 1#1" -h "COOP_TESTCESNA=+1500"
	EXPECT host "test: drug plane started"
	EXPECT guest "drug plane: host status 1"
}
scn_dropoff_plane_guest(){	# LOVE3's drop-off Cessna: the guest flies its own copy off the synced clock, at the host's place on its path (stream 2026-11-20: "the guest saw no plane")
	RUN -t 90 -d "guest:test: step 2 .*jets" -h "COOP_GOD=1 COOP_STEPS=+1000:launch:62;@966:plane:122000;~500:cue:1;~1500:jets;~4000:jets" -g "COOP_GOD=1 COOP_NOFOLLOW=1 COOP_STEPS=@cue:1:tp:700,-1100,-100;~4000:jets"
	EXPECT guest "drop-off plane: host status 1"
	EXPECT guest "test: jets: guest plane .* clump 1 visible 1 in world . drop-off 1"
}
scn_dropoff_plane_mission_guest(){	# LOVE3 from its start (cutscene, then START_DRUG_DROP_OFF) with the guest in the Speeder: its drop-off plane flies where the host's does, drawn
	RUN -t 120 -d "guest:test: step 4 .*jets" -h "COOP_GOD=1 COOP_MISSIONLOG=1 COOP_STEPS=+1000:launch:62;@966:cue:1;~6500:plane:122000;~3000:jets" -g "COOP_GOD=1 COOP_NOFOLLOW=1 COOP_STEPS=@cue:1:tp:837,-1112,1;~3500:enter;~5500:jets;~3000:jets"
	EXPECT guest "drop-off plane: host status 1"
	EXPECT guest "test: jets: guest plane .* clump 1 visible 1 in world . drop-off 1"
}
scn_ammu_guest(){	# the guest walks into Portland's Ammu-Nation (I_AMMU: fade, keeper, the player put inside on a fixed camera, out again on leaving): the visit is the guest's, the host stays put (stream 2026-11-20: the host was moved into the shop)
	RUN -t 90 -d "host:shop i_ammu: the guest.s visit ended" -g "COOP_STEPS=+15000:tp:1069.5,-410,14.3;~3000:tp:1069.5,-398,14.3;~15000:tp:1069.5,-410,14.3"
	EXPECT host "shop i_ammu: the guest stepped on its marker, the visit is the guest's"
	EXPECT host "script moves the guest to 1068 -397 14"
	EXPECT host "shop i_ammu: the guest's visit ended"
	REJECT host "script moves the host"
}
scn_flame_guest(){	# the guest's flamethrower reaches a host ped: it burns on the host
	RUN -t 60 -d "host:test: the burning civilian is hurt" -h "COOP_SPAWNPED=+500 COOP_TESTFLAME=1" -g "COOP_TESTFLAME=+3500"
	EXPECT host "test: civilian is burning"
	EXPECT host "test: the burning civilian is hurt"
}
scn_flame_host_on_guest(){	# the host's flamethrower on the guest: the guest burns and loses health (hand test 2026-12-06: the host's flamer did not hurt the guest at all)
	RUN -t 50 -d "guest:vitals guest: health [1-8]?[0-9] " -h "COOP_STEPS=+3000:arm:flame;~2000:fire:120:avatar;~3000:fire:120:avatar" -g "COOP_VITALS=1 COOP_STEPS=+1500:toother:4,0"
	EXPECT guest "vitals guest: health [1-8]?[0-9] "	# its own fire (the host's avatar's flames lit it) burns it in its own game
	REJECT host "hit on the guest's avatar: weapon 9"	# the host's copy of that fire sends no hit: it would burn twice
}
scn_fire_guest(){	# the guest catches fire in its own game: its avatar on the host burns without hurting the guest a second time
	RUN -t 50 -d "host:avatar fire out" -g "COOP_BURNME=+2000 COOP_VITALS=1"
	EXPECT guest "test: player set on fire"
	EXPECT host "avatar on fire \(mirrored\)"
	EXPECT host "avatar fire out"
	REJECT host "hit on the guest's avatar"	# its own fire burns it there; the flames here are only shown
}
scn_fire_host(){	# the host burns: its avatar on the guest burns
	RUN -t 50 -d "guest:avatar fire out" -h "COOP_BURNME=+2000"
	EXPECT host "test: player set on fire"
	EXPECT guest "avatar on fire \(mirrored\)"
	EXPECT guest "avatar fire out"
}
scn_radio_guest(){	# the guest drives the host's car and picks a station: the host's copy plays it
	RUN -t 50 -d "host:guest car radio 3" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0" -g "COOP_ENTERCAR=+2500 COOP_RADIO=3"
	EXPECT guest "test: radio station 3"
	EXPECT host "guest car radio 3"
}
scn_radio_host(){	# the host gets into the parked car and picks a station: the guest's mirror starts its engine and plays the same
	RUN -t 55 -d "guest:engine 1 lock [0-9]+ alarm 0 radio 5" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_RADIO=5"
	EXPECT guest "mirror [0-9]+ engine 0 lock 1 alarm 0 radio"	# the script's parked Kuruma: engine off (mirrors used to run their engines always)
	EXPECT guest "mirror [0-9]+ engine 1 lock [0-9]+ alarm 0 radio 5"
}
scn_locked_car(){	# a script-locked host car stays shut for the guest
	RUN -t 45 -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_LOCKCAR=+1000" -g "COOP_REALENTER=+3000 COOP_KEY=1 COOP_KEYSIDE=here"
	EXPECT host "test: car locked"
	EXPECT guest "mirror [0-9]+ engine [01] lock 2 "	# (the test car is spawned with its engine running)
	REJECT guest "player seated at wall"
	REJECT host "guest took seat"
}
scn_car_alarm(){	# the host car's alarm rings on the guest too
	RUN -t 50 -d "guest:alarm 1" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_ALARM=+2000"
	EXPECT host "test: car alarm on"
	EXPECT guest "mirror [0-9]+ engine [01] lock [0-9]+ alarm 1"
}

scn_mod_model(){	# a model the guest's game has not got (COOP_NOMODEL: all but the stand-ins): a stock one stands in, and the mirror works
	RUN -t 50 -d "guest:stands in;guest:mirror [0-9]+ engine [01] lock [0-9]+ alarm 1" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_ALARM=+2000" -g "COOP_NOMODEL=1"
	EXPECT guest "model [0-9]+ is not in this game: [a-z0-9_]+ stands in"
	EXPECT guest "mirror [0-9]+ engine [01] lock [0-9]+ alarm 1"
}
scn_mod_model_boat(){	# a boat the guest's game has not got: a stock boat stands in (a car did, on the water), not a Stallion
	RUN -t 50 -d "guest:reefer stands in" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=predator" -g "COOP_GOTO=runway,0,7 COOP_NOMODEL=1"
	EXPECT guest "model [0-9]+ is not in this game: reefer stands in"
	REJECT guest "model 120 is not in this game: stallion"	# the Predator
}
scn_mods_differ(){	# a mod only one game runs is named on both sides (the plugins list theirs; COOP_FAKEMOD adds one), and the link stands
	RUN -t 40 -d "host:mods: differ;guest:mods: differ" -g "COOP_FAKEMOD=Test.asi"
	EXPECT host "mods: differ from the other game's: only here \[\], only there \[Test.asi\]"
	EXPECT guest "mods: differ from the other game's: only here \[Test.asi\]"
}
scn_content_differs(){	# data files that differ are named on both sides, and the link stands
	RUN -t 40 -d "host:content: differs;guest:content: differs" -g "COOP_FAKECONTENT=1"
	EXPECT host "content: differs from the other game's: handling.cfg"
	EXPECT guest "content: differs from the other game's: handling.cfg"
}
scn_avatar_id_taken(){	# a mod's data files have a model at the avatar's usual id: a free one is claimed and the avatar wears the other's outfit
	RUN -t 50 -d "guest:avatar model: coopav ->" -h "COOP_OUTFIT=+3000" -g "COOP_AVATARTAKEN=1"
	EXPECT guest "avatar model: id [0-9]+ is taken, [0-9]+ used"
	EXPECT guest "avatar model: coopav -> player(p|2)"
}
scn_local_entities(){	# a car and a ped the guest made itself (as another mod would) are left alone
	RUN -t 50 -d "guest:local car kept" -g "COOP_LOCALCAR=+1000"
	EXPECT guest "test: local car kept 1 ped kept 1"
}

# --- the guest rides along: it gets into the car the host drives and stays in its seat
# a path that stalls 2.9 s of every 3 (COOP_SIMSTALL: packets arrive in bursts, a bad Wi-Fi link): the host's seat claim is over a second old when the
# guest presses the key, and the guest still takes a passenger seat because the host's avatar sits at the wheel (it jacked the host: a friend's stream, 2026-11-17)
scn_passenger_with_host_stall(){
	RUN -t 90 -h "COOP_SIMSTALL=3000,2900 COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500" -g "COOP_SIMSTALL=3000,2900 COOP_REALENTER=+12000 COOP_KEY=1 COOP_KEYSIDE=here" -d 'host:guest took seat'
	EXPECT host "guest took seat [1-3] of vehicle"
	EXPECT guest "player seated at wall"
	REJECT host "guest took seat 0|guest left vehicle|pulled out"
	REJECT guest "player out at wall|DESYNC|pulled out"
}
scn_passenger_with_host(){
	RUN -t 75 -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500" -g "COOP_REALENTER=+8000 COOP_KEY=1 COOP_KEYSIDE=here"
	EXPECT host "guest took seat [1-3] of vehicle"
	EXPECT guest "player seated at wall"
	REJECT host "guest left vehicle|pulled out"
	REJECT guest "player out at wall|DESYNC|pulled out"
}
scn_passenger_with_host_npc(){	# the intro case: a Kuruma, 8-Ball in the front seat, the host drives, the guest gets in the back
	RUN -t 75 -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNMODEL=kuruma COOP_SPAWNNPC=1 COOP_HOSTWALK=+2500" -g "COOP_REALENTER=+8000 COOP_KEY=1 COOP_KEYSIDE=here COOP_PEDCARLOG=1"
	EXPECT host "guest took seat [1-3] of vehicle"
	EXPECT guest "player seated at wall"
	REJECT host "guest left vehicle|pulled out"
	REJECT guest "player out at wall|DESYNC|pulled out"
}

# --- the later syncs: bridge, car gun, reversing, scorched, string texts, locate for either player, ped aim, train riders, shake,
# radio from outside and in step, scripted camera, wanted sharing, the wallet, speech, phones, the control lock, a restart
scn_bridge(){	# the lift bridge cycles on the host's phase on both sides (CommercialPassed arrives via the stats, the phase via MiscGame)
	RUN -t 80 -d "guest:bridge state 1 " -h "COOP_BRIDGETEST=+1000" -g "COOP_BRIDGETEST=1"
	EXPECT host "bridge state 0 "	# moving down right after it becomes operational
	EXPECT guest "bridge state 0 "
	WALLDIFF host "bridge state 1 " guest "bridge state 1 " 1500	# fully down, within a second and a half of each other
}
scn_tank(){	# the guest drives a Rhino: its turret turns on the host's copy from its stick, its shot is the host's explosion, seen back on the guest
	RUN -t 60 -d "guest:explosion type [0-9]+ shown at" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNMODEL=rhino" -g "COOP_ENTERCAR=+2500 COOP_DRIVEGUN=100 COOP_DRIVEFIRE=+6000"
	EXPECT guest "test: guest entered mirror vehicle"
	EXPECT host "turret (0\\.[1-9]|[1-9])"
	EXPECT guest "explosion type [0-9]+ shown at"
}
scn_tank_passenger(){	# the host drives the Rhino, the guest rides along and works the turret
	RUN -t 65 -d "host:guest took seat [1-3] of vehicle;host:turret (0\\.[1-9]|[1-9])" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNMODEL=rhino COOP_HOSTWALK=+2500" -g "COOP_REALENTER=+8000 COOP_KEY=1 COOP_KEYSIDE=here COOP_DRIVEGUN=100"
	EXPECT host "guest took seat [1-3] of vehicle"
	EXPECT host "turret (0\\.[1-9]|[1-9])"
	EXPECT guest "own car .* turret -?(0\\.[1-9]|[1-9])"	# the camera path leaves the angle in (-pi, pi]	# and it turns on the guest's own screen
}
scn_tank_mouse(){	# keyboard and mouse: the guest passenger turns the turret with the mouse (no free cam)
	RUN -t 65 -d "host:turret (0\\.[1-9]|[1-9])" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNMODEL=rhino COOP_HOSTWALK=+2500" -g "COOP_REALENTER=+8000 COOP_KEY=1 COOP_KEYSIDE=here COOP_TURRETMOUSE=6"
	EXPECT host "car gun: the guest is the gunner"
	EXPECT host "turret (0\\.[1-9]|[1-9])"
	EXPECT guest "own car .* turret -?(0\\.[1-9]|[1-9])"	# the camera path leaves the angle in (-pi, pi]
}
scn_tank_mouse_host(){	# the host alone in the Rhino turns the turret with the mouse: the guest's mirror shows the angle
	RUN -t 60 -d "guest:car gun: the host works the gun of [0-9]+ \\(a mirror\\), its angle (0\\.[1-9]|[1-9])" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNMODEL=rhino COOP_HOSTWALK=+2500 COOP_TURRETMOUSE=6" -g ""
	EXPECT host "own car .* turret -?(0\\.[1-9]|[1-9])"	# the camera path leaves the angle in (-pi, pi]
	EXPECT guest "car gun: the host works the gun of [0-9]+ \\(a mirror\\), its angle -?(0\\.[1-9]|[1-9])"
}
scn_firetruck(){	# the host sprays from its fire truck: the guest's mirror sprays too
	RUN -t 60 -d "guest:cannon on" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNMODEL=firetruk COOP_HOSTWALK=+2500 COOP_HOSTCANNON=+8000"
	EXPECT guest "mirror [0-9]+ cannon on"
}
scn_firetruck_host_gunner(){	# the guest drives the fire truck, the host rides along and sprays: the guest sees the water from its own truck
	RUN -t 70 -d "guest:my car's cannon sprays" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNMODEL=firetruk COOP_HOSTENTER=+5000 COOP_HOSTCANNON=+12000" -g "COOP_ENTERCAR=+2500"
	EXPECT guest "my car's cannon sprays: the host works it"
}
scn_firetruck_partner_truck(){	# the host's fire job, the guest sprays the target fire from its own truck: the fire goes out and the job moves on (one target for both, 2026-12-02)
	if [ "$gkey" = vc ]; then
	RUN -t 90 -d "host:test: step 7 .*blips" -h "COOP_QUIET=0 COOP_GOTO=flat COOP_STEPS=+500:spawn:firetruk:95,-835,0;~100:spawn:firetruk:105,-835,0;~1000:launch:-1;~1500:enter;~12000:blips;~500:tpguest:mcar:d=9;~1500:cue:1;~15000:blips COOP_MISSIONKEY=+6000" -g "COOP_GOTO=flat,12,-3 COOP_ENTERCAR=+3000 COOP_STEPS=@cue:1:cannon:12000"
	else
	RUN -t 90 -d "host:test: step 5 .*blips" -h "COOP_QUIET=0 COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=firetruk COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1228,-985,11,270 COOP_SPAWNMODEL2=firetruk COOP_STEPS=+500:launch:-1;+3000:enter;~12000:blips;~500:tpguest:mcar:d=9;~1500:cue:1;~15000:blips COOP_MISSIONKEY=+6000" -g "COOP_GOTO=runway,150,5 COOP_ENTERCAR=+2500 COOP_STEPS=@cue:1:cannon:12000"
	fi
	EXPECT host "side mission 12 started by the host"
	EXPECT host "test: step tpguest: script car"
	EXPECT guest "test: step 0 .*cannon"
	EXPECT host "test: blips: [0-9]+ entity blips, [1-9][0-9]* gone since the last list"	# the fire's car: the job moved on
}
scn_reverse(){	# the host backs up: the guest's mirror shows it reversing
	RUN -t 60 -d "guest:reversing" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_HOSTREVERSE=+8000"
	EXPECT guest "mirror [0-9]+ reversing"
}
scn_string_text(){	# a small text with a ~a~ insert reaches the guest with its string
	RUN -t 55 -d "guest:text from host: kind 0 .* string 1" -h "COOP_TESTSTRING=+1000" -g "COOP_AUDIT=1"
	EXPECT host "test: string text shown"
	EXPECT guest "text from host: kind 0 .* string 1"
}
scn_locate_either(){	# the script's locate checks see the guest's stand-in as the second candidate
	RUN -t 40 -d "host:locate: guest at" -h "COOP_TESTLOCATE=+1000"
	EXPECT host "locate: host at 1300 -875"
	EXPECT host "locate: guest at 1304 -868 [0-9-]+ inVeh 0 stopped 1"
}
scn_ped_aim(){	# a host ped shooting at the guest: the mirror's gun and tracer point the same way
	RUN -t 50 -d "guest:holds weapon [0-9]+ and fired" -h "COOP_SPAWNPED=+500 COOP_PEDGUN=+2500" -g "COOP_PEDGUNLOG=1"
	EXPECT guest "mirror ped [0-9]+ holds weapon [0-9]+ and fired .* aim -?[0-9]\\.[0-9]+"
}
scn_train_rider(){	# a host ped put on a train: the guest's mirror rides its own copy
	RUN -t 150 -d "guest:mirror ped [0-9]+ rides train" -h "COOP_GOTO=station0 COOP_SPAWNPED=+500 COOP_PEDTRAIN=+1000 COOP_TRAINLOG=1" -g "COOP_GOTO=station0,0,5 COOP_TRAINLOG=1"
	EXPECT host "test: civilian put on train"
	EXPECT guest "mirror ped [0-9]+ rides train"
}
scn_pad_shake(){
	RUN -t 40 -d "guest:cutscene replay [0-9]+: type 48" -h "COOP_TESTSHAKE=+1000"
	EXPECT guest "cutscene replay [0-9]+: type 48"
}
scn_radio_in_step(){	# the guest rides along: its copy of the station re-seeks to the host's place in the broadcast
	RUN -t 70 -d "guest:player seated at wall;guest:radio 3 in step with the host" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_RADIO=3" -g "COOP_REALENTER=+8000 COOP_KEY=1 COOP_KEYSIDE=here"
	EXPECT guest "player seated at wall"
	EXPECT guest "radio 3 (in step with the host|re-seeked by -?[0-9]+ ms)"	# the station starts at the host's clock, or is seeked there once
}
scn_radio_long_ride(){	# the guest rides along for 170 s: past 90 s on one station the host's station clock must still advance (it froze, and the guest was thrown back to the same place every 15 s)
	RUN -t 170 -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_RADIO=3" -g "COOP_REALENTER=+8000 COOP_KEY=1 COOP_KEYSIDE=here COOP_AUDIT=1"
	EXPECT guest "player seated at wall"
	EXPECT guest "radio 3 in step with the host"
	REJECT guest "radio 3 re-seeked by -"
}
scn_radio_passenger(){	# the guest rides along and presses the radio key: only the driver picks the station, it stays the host's
	RUN -t 70 -d "guest:only the driver changes the station" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_HOSTWALK=+2500 COOP_RADIO=3" -g "COOP_REALENTER=+8000 COOP_KEY=1 COOP_KEYSIDE=here COOP_RADIOKEY=+16000 COOP_AUDIT=1"
	EXPECT guest "player seated at wall"
	EXPECT guest "radio: only the driver changes the station"
}
scn_scripted_camera(){	# a scripted scene's camera commands and the letterbox replay on the guest, and come back
	RUN -t 50 -d "host:test: scripted camera off" -h "COOP_TESTCAMERA=+2000" -g "COOP_TESTCAMERA=1"
	EXPECT host "test: scripted camera on"
	EXPECT guest "cutscene replay [0-9]+: type 42"
	EXPECT guest "cutscene replay [0-9]+: type 36"
	EXPECT guest "test: widescreen 1 cam mode"
	EXPECT guest "cutscene replay [0-9]+: type 41"
}
scn_letterbox_mission_cleanup(){	# a mission that leaves its letterbox and camera to the mission cleanup: the guest's clear too
	RUN -t 50 -d "guest:test: letterbox cleared" -h "COOP_TESTCAMERA=+2000 COOP_TESTCAMERACLEANUP=1" -g "COOP_TESTCAMERA=1"
	EXPECT guest "test: widescreen 1 cam mode"
	EXPECT guest "test: letterbox cleared"
}
scn_wanted_same_car(){	# the guest is wanted; the host gets into the car the guest drives and takes its level
	RUN -t 60 -d "host:wanted: host joins" -h "COOP_DROPMISSION=eight COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=3 COOP_KEEPWANTED=1 COOP_HOSTWALK=+6000" -g "COOP_ENTERCAR=+2500 COOP_KEEPWANTED=1"
	EXPECT host "test: the guest is now wanted at level 3"
	EXPECT host "wanted: host joins the other's car and takes its level 3"
}
scn_wanted_accomplice(){	# the host is wanted at 3; the guest's own first star jumps to 3
	RUN -t 50 -d "host:accomplice, 3" -h "COOP_SETWANTED=3 COOP_SETWANTED_AT=+2000 COOP_KEEPWANTED=1 COOP_GUESTWANTED=+3000 COOP_GUESTWANTEDLEVEL=1" -g "COOP_KEEPWANTED=1"	# the guest's first star (a kill does not always give one)
	EXPECT host "wanted: guest's crime at level [1-9] while the host is at 3: accomplice, 3"
}
scn_wallet(){	# money the guest gains locally lands in the one balance; the host's balance is what the guest shows
	RUN -t 45 -d "host:wallet: guest \\+5000" -g "COOP_GIVEMONEY=5000 COOP_GIVEMONEY_AT=+1000"
	EXPECT guest "wallet: local \\+5000, pending 5000"
	EXPECT host "wallet: guest \\+5000, balance [0-9]+"
}
scn_speech(){	# a host ped hit by a car says its line: the mirror says it too
	RUN -t 45 -d "guest:mirror ped [0-9]+ says" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-864,15,180 COOP_SPAWNPED=+500 COOP_HITPED=+3000 COOP_RUNOVER=1" -g "COOP_AUDIT=1"
	EXPECT guest "mirror ped [0-9]+ says [0-9]+"
}
scn_phone(){	# a mission phone set ringing on the host rings on the guest
	RUN -t 40 -d "guest:phone 0 state 9" -h "COOP_TESTPHONE=+1000" -g "COOP_AUDIT=1"
	EXPECT host "test: phone 0 rings"
	EXPECT guest "phone 0 state 9"
}
scn_control_lock(){	# the host's script holds its player for 2 s: the guest is held and released with it
	RUN -t 40 -d "host:test: player controls on" -h "COOP_TESTLOCK=+1500"
	EXPECT guest "controls held by the host"
	EXPECT guest "controls released by the host"
}
scn_control_lock_cleanup(){	# the script's hold ends by a mission's cleanup (MakePlayerSafe(false), no SET_PLAYER_CONTROL 1): the guest is released with the host (it stayed held after LM3's end)
	RUN -t 50 -d "host:test: player controls on" -h "COOP_TESTLOCK=+8000 COOP_TESTLOCKCLEANUP=1"	# +8000: past the main script's own SET_PLAYER_CONTROL 1 after the skipped intro (under Wine it landed inside a hold at +1500)
	EXPECT guest "controls held by the host"
	EXPECT host "the script's hold on the player ended with the host's controls"
	EXPECT guest "controls released by the host"
}
scn_control_lock_safe(){	# the host's cutscene start is MAKE_PLAYER_SAFE_FOR_CUTSCENE with no SET_PLAYER_CONTROL (the pad's cutscene bit and the safe state only): the guest is held and released with it (it moved freely through mission cutscenes)
	RUN -t 40 -d "host:player safe state over;guest:controls released by the host#2" -h "COOP_TESTSAFE=+1500"
	EXPECT guest "controls held by the host"
	EXPECT guest "controls released by the host"
}
scn_control_lock_leak(){	# the guest's replayed cutscene lock whose clear was lost: with the host in no scene it is undone after a second (it stayed locked and invulnerable)
	RUN -t 40 -d "guest:the guest was still held by a cutscene the host is not in" -g "COOP_TESTLEAKCUT=+3000"
	EXPECT guest "the guest was still held by a cutscene the host is not in: released"
}
scn_heli_guest_wanted(){	# the guest at four stars beside a clean host: a police heli is made for it, flies to it and shoots (the host's stars alone called helis, and an existing one followed the nearer player)
	RUN -t 90 -d "host:heli [0-9]+ shoots at the guest;guest:vitals guest: health ([0-9]|[1-9][0-9]) " -h "COOP_DROPMISSION=eight COOP_QUIET=0 COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=4 COOP_KEEPWANTED=1" -g "COOP_QUIET=0 COOP_KEEPWANTED=1 COOP_VITALS=1 COOP_AUDIT=1 COOP_GOD=hurt"
	EXPECT host "police heli made for the guest"
	EXPECT host "heli [0-9]+ shoots at the guest"
	EXPECT guest "mirror police heli [0-9]+ made at"	# the guest sees it
	REJECT guest "model frame [1-9][0-9]+ m off"	# drawn where it is (the guest's copy stayed drawn where it was made: invisible)
	EXPECT guest "vitals guest: health ([0-9]|[1-9][0-9]) "	# the heli's bullets hurt the guest itself
	REJECT host "CRASH"
}
scn_law_guest_fbi(){	# the guest at five stars beside a clean host: FBI cars come for it (their models were requested for the host's stars alone)
	RUN -t 90 -d "host:police car [0-9]+ \\(fbicar\\) for the guest" -h "COOP_DROPMISSION=eight COOP_QUIET=0 COOP_GOTO=shop COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=5 COOP_KEEPWANTED=1 COOP_COPLOG=1" -g "COOP_QUIET=0 COOP_GOTO=shop,0,4 COOP_KEEPWANTED=1 COOP_GOD=1"
	EXPECT host "police car [0-9]+ \\(fbicar\\) for the guest"
}
scn_law_guest_army(){	# six stars on the guest alone: the army comes for it
	RUN -t 90 -d "host:police car [0-9]+ \\((barracks|rhino)\\) for the guest" -h "COOP_DROPMISSION=eight COOP_QUIET=0 COOP_GOTO=shop COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=6 COOP_KEEPWANTED=1" -g "COOP_QUIET=0 COOP_GOTO=shop,0,4 COOP_KEEPWANTED=1 COOP_GOD=1"
	EXPECT host "police car [0-9]+ \\((barracks|rhino)\\) for the guest"
}
scn_law_roadblock_guest(){	# the wanted guest drives through town beside a clean host's world: road blocks close ahead of it and are manned (they were made for the host alone)
	RUN -t 120 -d "host:road block manned, car [0-9]+" -h "COOP_DROPMISSION=eight COOP_QUIET=0 COOP_GOTO=shop COOP_SPAWNCAR=+500 COOP_SPAWNAT=1003,-436,15,0 COOP_SPAWNMODEL=taxi COOP_SPAWNONROAD=1 COOP_GUESTWANTED=+6000 COOP_GUESTWANTEDLEVEL=3 COOP_KEEPWANTED=1 COOP_ROADBLOCKS=1" -g "COOP_QUIET=0 COOP_GOTO=shop,0,4 COOP_ENTERCAR=+2500 COOP_AUTODRIVE=+6000 COOP_AUTOSPEED=25 COOP_KEEPWANTED=1"
	EXPECT host "road block car [0-9]+ \\([a-z]+\\) for the guest"
	EXPECT host "road block manned, car [0-9]+"
}
scn_law_car_stays_on_guest(){	# a police car chasing the guest with the clean host nearer stays on the chase (it read the nearer host's zero stars and cruised off)
	RUN -t 50 -d "host:cop car [0-9]+ after the guest with the host nearer#5" -h "COOP_DROPMISSION=eight COOP_GOTO=runway COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=3 COOP_KEEPWANTED=1 COOP_SPAWNCOPCAR=+3000 COOP_SPAWNCOPCARAT=-1300,-972,11,270 COOP_COPLOG=1" -g "COOP_GOTO=runway,300,0 COOP_KEEPWANTED=1"
	EXPECT host "cop car [0-9]+ after the guest with the host nearer: mission [2-6]" 5
}
scn_heli_guest_shoots_down(){	# the guest shoots its police heli down beside a clean host: the crime is the guest's when the wreck blows up (the player in focus got it: three stars on a host sitting in its car, hand test 2026-11-14)
	RUN -t 120 -d "host:heli [0-9]+ shot down by the guest: its crime" -h "COOP_DROPMISSION=eight COOP_QUIET=0 COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=4 COOP_KEEPWANTED=1" -g "COOP_QUIET=0 COOP_KEEPWANTED=1 COOP_GOD=1 COOP_AUDIT=1 COOP_STEPS=+6000:shoot:heli;+9000:shoot:heli;+12000:shoot:heli;+15000:shoot:heli;+18000:shoot:heli;+21000:shoot:heli;+24000:shoot:heli;+27000:shoot:heli;+30000:shoot:heli"
	EXPECT host "guest's rocket hit a heli"
	EXPECT host "heli [0-9]+ shot down by the guest: its crime"
	REJECT host "wanted: host's crime at level"
	REJECT host "CRASH"
}
scn_heli_guest_bullets_down(){	# ... and with bullets: the avatar's shots on the host run the heli's own bullet test, the one that brings it down makes it the guest's
	RUN -t 120 -d "host:heli [0-9]+ shot down by the guest: its crime" -h "COOP_DROPMISSION=eight COOP_QUIET=0 COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=4 COOP_KEEPWANTED=1 COOP_AUDIT=1" -g "COOP_QUIET=0 COOP_KEEPWANTED=1 COOP_GOD=1 COOP_AUDIT=1 COOP_STEPS=+12000:shoot:heli:bullets;+32000:shoot:heli:bullets;+52000:shoot:heli:bullets"
	EXPECT host "the guest's bullet shot heli [0-9]+ down"
	EXPECT host "heli [0-9]+ shot down by the guest: its crime"
	REJECT host "wanted: host's crime at level"
	REJECT host "CRASH"
}
scn_law_together(){	# both in one car at four stars in town: one police limit for the pair, as solo (each player's limit counted only the cars nearer to it, so about twice the cars came)
	RUN -t 130 -d "host:police by player.*#20" -h "COOP_DROPMISSION=eight COOP_QUIET=0 COOP_GOTO=shop COOP_SPAWNCAR=+500 COOP_SPAWNAT=1003,-436,15,0 COOP_SPAWNMODEL=taxi COOP_SPAWNONROAD=1 COOP_HOSTENTER=+4000 COOP_SETWANTED=4 COOP_SETWANTED_AT=+11000 COOP_KEEPWANTED=1 COOP_COPLOG=1" -g "COOP_QUIET=0 COOP_GOTO=shop,0,4 COOP_ENTERCAR=+2500 COOP_AUTODRIVE=+10000 COOP_AUTOSPEED=20 COOP_KEEPWANTED=1 COOP_GOD=1"
	EXPECT host "police by player.* [0-9] m apart, world [1-9]" 5	# police came while the two were side by side (in the car or at it: the host's boarding by key fails now and then)
	EXPECT host "police by player" 15
	REJECT host "police by player.*world ([4-9]|[1-9][0-9])$"	# the limit is 2; a patrol car of the traffic may pass
}
scn_law_both_apart(){	# both wanted in different cities, the guest on foot in a Staunton yard the cop cars cannot reach: each has its own police cars and heli
	RUN -t 150 -d "host:police by player: host cars [0-9]+ helis 1, guest cars [1-9][0-9]* helis 1;host:going for the guest [0-9]+, for the host [1-9]" -h "COOP_DROPMISSION=eight COOP_QUIET=0 COOP_GOTO=shop COOP_SPAWNCAR=+500 COOP_SPAWNAT=1003,-436,15,0 COOP_SPAWNMODEL=taxi COOP_SPAWNONROAD=1 COOP_HOSTWALK=+1000 COOP_AUTODRIVE=+6000 COOP_AUTOSPEED=20 COOP_FREECONTROLS=1 COOP_SETWANTED=4 COOP_SETWANTED_AT=+7000 COOP_GUESTWANTED=+7000 COOP_GUESTWANTEDLEVEL=4 COOP_KEEPWANTED=1 COOP_COPLOG=1 COOP_GOD=1" -g "COOP_QUIET=0 COOP_TELEPORT=296,-271,17,180 COOP_TELEPORT_AT=entered COOP_KEEPWANTED=1 COOP_GOD=1"
	EXPECT host "police heli made for the guest"
	EXPECT host "police car [0-9]+ \\([a-z]+\\) for the guest"
	EXPECT host "police by player: host cars [0-9]+ helis 1, guest cars [1-9][0-9]* helis 1"
	EXPECT host "going for the guest [0-9]+, for the host [1-9]"	# the host's cops: pursuing cops at the limit stop its cars, as in vanilla
}
scn_law_foot_apart(){	# the guest on foot on a Staunton street at four stars, 850 m from the clean host: the local police bring it down
	RUN -t 90 -d "host:guest (busted|died)" -h "COOP_DROPMISSION=eight COOP_QUIET=0 COOP_GOTO=shop COOP_GUESTWANTED=+2000 COOP_GUESTWANTEDLEVEL=4 COOP_KEEPWANTED=1 COOP_COPLOG=1" -g "COOP_QUIET=0 COOP_TELEPORT=250,-290,20,180 COOP_TELEPORT_AT=entered COOP_KEEPWANTED=1"
	EXPECT host "police car [0-9]+ \\([a-z]+\\) for the guest"
	EXPECT host "guest (busted|died)"
}
scn_boat_deck_waves(){	# both players stand on the deck of the host's boat in a storm's waves: nobody drowns (the guest drowned on a deck; the water level rose over the player's centre)
	RUN -t 70 -d "guest:vitals guest: health [0-9]+ .*#170" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=speeder COOP_STEPS=+3000:tp:-1298.7,-1064,3 COOP_WIND=1 COOP_VITALS=1 COOP_VITALSFAST=1" -g "COOP_GOTO=runway,0,7 COOP_TELEPORT2=-1298.7,-1068,3,180 COOP_TELEPORT2_AT=+7000 COOP_WIND=1 COOP_VITALS=1 COOP_VITALSFAST=1"
	REJECT guest "vitals guest: health ([0-9]|[1-8][0-9]) "
	REJECT host "vitals host: health ([0-9]|[1-8][0-9]) "
	EXPECT guest "vitals guest: health 100 .* pos -12[0-9][0-9] -10[0-9][0-9] [0-9.]+"
	REJECT guest "\\[COOP\\] boat [-0-9.]+ [-0-9.]+ -[1-9][0-9.]* ped"	# the guest's copy of the boat stays at the host's height (0.5): its own wave physics sank it 2-10 m
}
scn_wallet_restart(){	# the host's game restarts (a load) after the guest gained money: the guest's old count is adopted, not taken off the loaded wallet (it was: "wallet: guest -5000, balance 0")
	RUN -t 75 -d "guest:guest entered host world#2;host:wallet: guest's count restarts at 0#2" -h "COOP_TESTRESTART=+6000" -g "COOP_GIVEMONEY=5000 COOP_GIVEMONEY_AT=+1000"
	EXPECT host "wallet: guest \\+5000, balance 5000"
	EXPECT host "game restarted while linked: hosting again by itself"
	EXPECT host "wallet: guest's count restarts at 0" 2
	REJECT host "wallet: guest -5000"
}

scn_car_deleted_under_guest(){	# the host deletes the car the guest drives (a script's DELETE_CAR): the guest is put on its feet there, alive (it was wasted: ~CVehicle flags every occupant dead, the avatar's death reached the guest; and left seated with no collision)
	RUN -t 40 -d "guest:gone from the host: out on foot;guest:vitals guest: health 100 wb 0 state 1 pos 13[0-9][0-9] -8[0-9][0-9] 1[0-9]#5" -h "COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_DELETEGUESTCAR=+9000" -g "COOP_ENTERCAR=+2500 COOP_VITALS=1"
	EXPECT host "test: deleting the guest's car"
	EXPECT host "guest's avatar goes with its deleted car \\(not a death\\)"
	EXPECT guest "the car I sat in is gone from the host: out on foot"
	REJECT guest "killed in the host's world"
	REJECT guest "vitals guest: health 0"
}

scn_restart_link(){	# the host's game restarts (a load): it hosts again by itself, the guest rejoins by itself
	RUN -t 75 -d "guest:guest entered host world#2" -h "COOP_TESTRESTART=+2000"
	EXPECT host "game restarted while linked: hosting again by itself"
	EXPECT guest "host restarted: entering its world again"	# the host is back on the same socket before the guest's timeout: its hello says so
	EXPECT guest "guest entered host world" 2
}




POP_RUN(){	# $1 solo|together|apart: how full the street is round each player against one player alone at the same spot (Portland west of the shop
	# windows; apart: the guest at Sweeney General, 240 m off; solo: the host's game alone, RUN -s, the baseline the floors come from)
	local g="" s=""; case $1 in together) g="COOP_GOTO=shop,4,0";; apart) g="COOP_GOTO=shop,187,-149";; solo) s=-s;; esac
	RUN $s -t 90 -h "COOP_QUIET=0 COOP_CLOCK=13 COOP_GOTO=shop COOP_POPLOG=1" -g "COOP_QUIET=0 COOP_NOFOLLOW=1 COOP_POPLOG=1 $g"
	EXPECT host "pop near: host peds [0-9]+ traffic"
	POP_FLOORS host shop
	case $1 in together) POP_FLOORS guest shop;; apart) POP_FLOORS guest shop2;; esac
}
# POP_FLOORS side spot [area]: that player's people on foot and moving traffic within 60 m (COOP_POPLOG's "pop near:" line, host; the guest's own
# "pop seen:" too) are at least the game's POP_FLOOR for the spot, a share of what a solo game measured there (each game repo's tools/scenarios.sh
# redefines POP_FLOOR with its numbers; none: no floor). The first 4 samples (20 s) after the players are placed are left out: the street fills.
POP_FLOOR(){ :; }	# spot peds|moving -> the floor, or nothing
POP_FLOORS(){
	local a=${3:-[0-9]+} p m; p=$(POP_FLOOR $2 peds); m=$(POP_FLOOR $2 moving)
	if [ $1 = host ]; then
		[ -n "$p" ] && MEDIANAFTER host "players? placed" 4 "pop near: host peds ([0-9]+) traffic [0-9]+ moving [0-9]+ area $a;" ge $p
		[ -n "$m" ] && MEDIANAFTER host "players? placed" 4 "pop near: host peds [0-9]+ traffic [0-9]+ moving ([0-9]+) area $a;" ge $m
	else
		[ -n "$p" ] && MEDIANAFTER host "players? placed" 4 "; guest peds ([0-9]+) traffic [0-9]+ moving [0-9]+ area $a," ge $p
		[ -n "$m" ] && MEDIANAFTER host "players? placed" 4 "; guest peds [0-9]+ traffic [0-9]+ moving ([0-9]+) area $a," ge $m
		[ -n "$p" ] && MEDIANAFTER guest "players? placed" 4 "pop seen: peds ([0-9]+) cars [0-9]+ moving [0-9]+ area $a\$" ge $p
		[ -n "$m" ] && MEDIANAFTER guest "players? placed" 4 "pop seen: peds [0-9]+ cars [0-9]+ moving ([0-9]+) area $a\$" ge $m
	fi
	:
}
scn_pop_handtest(){	# traffic in a hand-test-like session: its 13 parked mission cars beside the players and the guest at three stars still leave room for traffic (the linked car cap counted them all and no traffic at all, hand test 2026-10-26)
	if [ "$gkey" = vc ]; then	# the plugin's hand test parks no cars (core/tools/asi-handtest.sh): both at its spot, the guest at three stars, against one player alone there (13 mission cars leave a single player no traffic either: the cars-in-use cap counts them)
		RUN -t 90 -h "COOP_QUIET=0 COOP_CLOCK=13 COOP_POPLOG=1 COOP_TELEPORT=98,-837,11,0 COOP_GUESTWANTED=+3000 COOP_GUESTWANTEDLEVEL=3 COOP_KEEPWANTED=1" -g "COOP_QUIET=0 COOP_POPLOG=1 COOP_TELEPORT=102,-840,11,90 COOP_KEEPWANTED=1"
		POP_FLOORS host hand; POP_FLOORS guest hand 0
		return
	fi
	RUN -t 90 -h "COOP_QUIET=0 COOP_POPLOG=1 COOP_SPAWNLIST=taxi@1287,-864,0;taxi@1292,-864,0;ambulan@1297,-864,0;ambulan@1302,-864,0;firetruk@1286,-852,0;firetruk@1291,-852,0;police@1296,-852,0;police@1300,-852,0;toyz@1308,-868,0;patriot@1305,-647,0;landstal@63,-590,0;patriot@-220,265,0;stallion@252,-540,0 COOP_GUESTWANTED=+3000 COOP_GUESTWANTEDLEVEL=3 COOP_KEEPWANTED=1" -g "COOP_QUIET=0 COOP_KEEPWANTED=1"
	MEDIAN host "pop: .*random cars ([0-9]+)" ge 6
}
scn_pop_default(){	# the street linked, the players 240 m apart: the count runs with both players' areas
	RUN -t 100 -d "host:pop: peds [0-9]+ \\(.*linked 1#3" -h "COOP_QUIET=0 COOP_GOTO=shop COOP_POPLOG=1" -g "COOP_QUIET=0 COOP_GOTO=shop,187,-149"
	EXPECT host "pop: peds [0-9]+ \\(.*linked 1" 3
}
# Street life near BOTH players when they are far apart (the host makes it for the guest too: the second population pass). Three samples in a row-less
# count: at least 3 pedestrians on foot and 2 cars within 120 m of the host and of the guest, the players four digits of metres apart.
POP_BOTH='pop: peds [0-9]+ .*; host 60 m [0-9]+, 120 m ([3-9]|[1-9][0-9]); guest 60 m [0-9]+, 120 m ([3-9]|[1-9][0-9])\), cars [0-9]+ \(host 60 m [0-9]+, 120 m ([2-9]|[1-9][0-9]); guest 60 m [0-9]+, 120 m ([2-9]|[1-9][0-9])\).*players'
scn_pop_solo(){ POP_RUN solo; }
scn_pop_together(){ POP_RUN together; }
scn_pop_apart(){ POP_RUN apart; }

# --- soak: hours of unattended play (COOP_SOAK in cooptest_cars.cpp: driving, walking, teleports across the islands, blasts, a random mission every
# 10 min, the guest dropping the link every 30 min), judged by tools/soak-check.py (growth, full pools, stalls) plus RUN's crash, heal and sanitizer
# checks. SOAK_SECS sets the length (default 3600); in tools/slow-scenarios.txt. Run several seeds: COOP_SEED=n tools/asi-scn.sh soak
scn_soak(){
	CPUS 9	# two games driving through a busy town on software GL: 3 cores held them under 20 fps
	local secs=${SOAK_SECS:-3600}
	RUN -t $secs -h "COOP_SOAK=1 COOP_GOD=1 COOP_QUIET=0 COOP_FREECONTROLS=1 COOP_STREAMMB=192" -g "COOP_SOAK=1 COOP_GOD=1 COOP_QUIET=0 COOP_STREAMMB=192"	# a 192 MB streaming budget: the default, half the free memory, never evicts on a big box (the cache read as a leak, and eviction's own crash never showed); 64 MB is under co-op's working set (both islands' collision, pinned mirror models): a death's LoadScene could never fit and spun
	EXPECT host "soak: [0-9]+ s, rss" $((secs / 60 - 2))
	EXPECT guest "soak: [0-9]+ s, rss" $((secs / 60 - 4))
	REJECT guest "DESYNC"
	python3 -I "$core/tools/soak-check.py" "$(LOG host)" "$(LOG guest)" || fails=$((fails+1))
}

scn_roadblock_gone_guest(){	# LOVE3 deletes the road blocks between the 2nd and 3rd city ($51 is one, made by the main script): the guest's own copy of it (its held script made it too) goes with it, joining after (the save has the city open) or while linked (no player within 300 m of it)
	RUN -t 45 -d "guest:world object [A-Za-z_0-9]+ at -7[0-9] -63[0-9] [0-9.]+: not in the host's list" -h "COOP_DELOBJ=51"
	EXPECT host "test: object .51 \\([A-Za-z_0-9]+\\) at -73 -630 [0-9]+ deleted"
	EXPECT guest "world object [A-Za-z_0-9]+ at -73 -630 [0-9]+: not in the host's list, this game's own copy hidden"
}
scn_roadblock_gone_linked(){	# the same while the guest is linked: the host's list has carried the block, then it is deleted
	RUN -t 45 -d "guest:world object [A-Za-z_0-9]+: gone from the host's list, this game's own copy hidden" -h "COOP_DELOBJ=51 COOP_DELOBJAT=+9000"
	EXPECT host "test: object .51 \\([A-Za-z_0-9]+\\) at -73 -630 [0-9]+ deleted"
	EXPECT guest "world object [A-Za-z_0-9]+: gone from the host's list, this game's own copy hidden"
}

VCONLY(){ [ "$gkey" = vc ] || { echo "  (Vice City only: skipped)"; return 1; }; }
IIIONLY(){ [ "$gkey" != vc ] || { echo "  (GTA III only: skipped)"; return 1; }; }
scn_probe(){	# a place survey for new test spots: COOP_PROBEENV is the host's environment (COOP_TELEPORT=x,y,z COOP_FLATPROBE=+ms ...); read gamevc/scn/probe.host.log
	RUN -t ${PROBESECS:-25} -h "$COOP_PROBEENV"
}











scn_lm5_guest_picks_up_host_in_car(){	# The Fuzz Ball, both players in cars: the guest stops at a girl while the host sits in its own car at the ball; she rides with the guest and is delivered
	RUN -t 150 -d "host:test: lm5_done" -h "COOP_MISSIONLOG=1 COOP_MISSIONPEDS=1 COOP_GOD=1 COOP_AUDIT=1 COOP_STEPS=+1000:launch:23;@2170:tp:1000,-870,-100,0;~500:spawn:kuruma;~1000:enter;~500:spawn:kuruma:1010,-870,0;~500:cue:1;~5000:tpguest:873,-482,-100,0;~15000:tpguest:1000,-879.5,-100,0;~15000:say:lm5_done" -g "COOP_GOD=1 COOP_NOFOLLOW=1 COOP_AUDIT=1 COOP_STEPS=@cue:1:tp:1010,-865,-100;~1500:enter"
	EXPECT host "test: lm5_done"
	EXPECT host "mission ped [0-9]+ model 40 state [0-9]+ objective [0-9]+ inVeh 0 .* at (999|1000)\.[0-9] -88[6-9]"	# she got out at the ball and walks in (the script waited for her in the host's car for good)
}
scn_paramedic_partner_leaves(){	# the host's paramedic job, the guest carries a patient and gets out of its ambulance: the job ends for both (a failure fails both, 2026-12-02)
	if [ "$gkey" = vc ]; then
	RUN -t 150 -d "host:side mission ended" -h "COOP_MISSIONLOG=1 COOP_AUDIT=1 COOP_GOD=1 COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=ambulan COOP_SPAWNAT2=-1690,-1270,15.5,0 COOP_SPAWNMODEL2=ambulan COOP_STAGELOG=6786,6744 COOP_MISSIONKEY=+7000 COOP_STEPS=+500:launch:-1;+3500:enter;\$6786>=1:tpguest:ped:d=6;~1500:tpguest:ped:d=6;\$6786>=3:cue:1" -g "COOP_GOTO=runway,26,0 COOP_GOD=1 COOP_AUDIT=1 COOP_ENTERCAR=+3000 COOP_ENTERMODEL=ambulan COOP_STEPS=@cue:1:exit"
	else
	RUN -t 120 -d "host:side mission ended" -h "COOP_STAGELOG=1308 COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=ambulan COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1228,-985,11,270 COOP_SPAWNMODEL2=ambulan COOP_STEPS=+500:launch:-1;+3000:enter COOP_MISSIONKEY=+6000" -g "COOP_GOTO=runway,150,5 COOP_ENTERCAR=+2500 COOP_PARAFETCH=+12000 COOP_REALEXIT=+30000"
	fi
	EXPECT host "side mission 11 started by the host"
	EXPECT host "ambulance: patient [0-9]+ carried by the guest"
	EXPECT host "side mission ended"
	REJECT host "player swap leaked|CRASH"
}














# ---- mission edge cases (docs/AUDIT-MISSIONS-2026-11-20.md), 2026-11-20
scn_mission_double_start(){	# the host on LM2's contact, the guest on JM1's inside the same fade: one mission starts, the other trigger is refused (two launches read the mission space over the first)
	RUN -t 60 -d "host:mission 2[04] started;host:no mission start for the" -h "COOP_AUDIT=1 COOP_STEPS=+500:launch:-1;~300:setglobal:208:0;~0:setglobal:249:0;~0:setglobal:254:0;~0:clock:12:0;~0:startscript:41632;~0:startscript:42920;~500:tp:897,-425.75,13.9;~4000:cue:1;~0:tp:892.75,-425.75,13.9" -g "COOP_AUDIT=1 COOP_NOFOLLOW=1 COOP_STEPS=+1500:tp:1196,-870,15;@cue:1:tp:1191.69,-870,15"
	EXPECT host "test: step startscript: thread at 41632 started"
	EXPECT host "mission 2[04] started by the"
	EXPECT host "no mission start for the (guest|host): another contact's start is under way"
	REJECT host "mission launch refused|SCRIPT DECODE FAULT|CRASH"
}
scn_mission_lm1_guest_host_in_car(){	# LM1 as mission_lm1_guest, the host sitting in a car of its own meanwhile: the girl's car is the guest's (LM1 stores the car before it asks who stopped by her)
	mission_run LM1 240 "COOP_STEPS=+1000:tp:813,-945,36.5;@2699:enter;@3904:tp:874.7,-307.5,8.5;@8783:tp:906,-425.6,15;@12592:cue:1;~3000:tp:960,-470,-100;~1500:spawn:kuruma;~1500:enter;~2000:tpguest:1139,-593,14.5;@13393:tpguest:906,-425.6,15" \
	    "COOP_STEPS=@cue:1:tp:900,-420,15;~2000:enter"
	EXPECT host "eight: IS_PLAYER_IN_CAR passed by the guest.s car"	# $1549, the car the girl boards, is the guest's
}
scn_sidejob_guest_dies_host_job(){	# the guest dies in the host's paramedic job: the job fails for both (a failure fails both players in every mission, 2026-12-02)
	RUN -t 90 -d "host:mission ambulan failed: the guest was wasted" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=ambulan COOP_SPAWNHEADING=270 COOP_STEPS=+500:launch:-1;+3000:enter COOP_MISSIONKEY=+6000 COOP_HURTAVATAR=+14000 COOP_HURTDMG=2500" -g "COOP_GOTO=runway,150,5 COOP_VITALS=1"
	EXPECT host "side mission 11 started by the host"
	EXPECT host "mission ambulan failed: the guest was wasted"
	REJECT host "goes on: the guest is out"
}
scn_sidejob_host_dies_guest_taxi(){	# the host dies in the guest's taxi job: the job fails for both (a failure fails both players in every mission, 2026-12-02)
	RUN -t 45 -d "host:side mission ended" -h "COOP_STEPS=+500:launch:-1;+12000:diehost COOP_SPAWNCAR=+0 COOP_SPAWNAT=1300,-868,15,0 COOP_SPAWNMODEL=taxi" -g "COOP_ENTERCAR=+2500 COOP_MISSIONKEY=+8000"
	EXPECT host "side mission 14 started by the guest"
	EXPECT host "test: step diehost"
	EXPECT host "side mission ended"
	REJECT host "goes on: the host is out"
}
scn_cleanup_guest_police_ignore(){	# a mission's SET_POLICE_IGNORE_PLAYER reaches the stand-in; the mission's cleanup (dropped here) puts it back for the guest too
	RUN -t 40 -d "host:mission cleanup: the guest's stand-in" -h "COOP_STEPS=+1000:policeignore;~1000:launch:-1"
	EXPECT host "test: step policeignore: stand-in ignored by cops 1"
	EXPECT host "mission cleanup: the guest's stand-in ignored by cops 1, everyone 0, crime sensitivity 1.00: back to normal"
}
scn_guest_linklost_in_scene(){	# the host's scene holds the guest (safe for a cutscene) and the link drops: the guest is free and hittable alone in its world
	RUN -t 50 -d "guest:link lost: the host's scene lock" -h "COOP_STEPS=+1500:safeforcut" -g "COOP_AUDIT=1 COOP_DROPLINK=+3500"
	EXPECT host "test: step safeforcut"
	EXPECT guest "cutscene replay [0-9]+: type 9"
	EXPECT guest "guest player: controls disabled mask [0-9a-f]+, ignoredByEveryone 1"
	EXPECT guest "link lost: the host's scene lock, letterbox and script flags taken off this game \\(controls disabled 0x0, safe 0\\)"
}
scn_guest_linklost_follower(){	# a mission ped following the guest's stand-in follows the host once the link is lost
	RUN -t 50 -d "host:link lost: ped [0-9]+ .*follows the host now" -h "COOP_STEPS=+1000:spawnped:male01:1:1306,-866;~1500:followme" -g "COOP_DROPLINK=+6000"
	EXPECT host "test: step followme: ped [0-9]+ follows the guest's stand-in"
	EXPECT host "link lost: ped [0-9]+ \\(model [0-9]+\\) follows the host now"
}
scn_guest_held_brakes(){	# the guest drives when the host's script holds the players: its car brakes (it coasted through the whole scene)
	RUN -t 45 -d "host:test: player controls on" -h "COOP_GOTO=runway,0,40 COOP_SPAWNCAR=+500 COOP_SPAWNAT=-1373,-985,11 COOP_SPAWNHEADING=270 COOP_TESTLOCK=+12000" -g "COOP_GOTO=runway,0,7 COOP_ENTERCAR=+3500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEFROM=+8000"
	EXPECT guest "held by the host while driving: brakes on"
	EXPECT guest "controls released by the host"
}
scn_offroad_split_launch(){	# the host on foot at Patriot Playground's start, the guest in a Patriot far off: no start (the launcher's checks are one player's)
	RUN -t 45 -h "COOP_AUDIT=1 COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=patriot COOP_SPAWNAT=-1228,-985,11,270 COOP_STEPS=+500:launch:-1;+8000:tp:1300,-650,-100,0" -g "COOP_GOTO=runway,150,5 COOP_ENTERCAR=+2500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEGAS=80 COOP_DRIVEFROM=+5000 COOP_DRIVEUNTIL=+6500"
	EXPECT host "guest marker hold released"	# (the guest counts in main-space checks)
	EXPECT host "the check at 37410 asks only the host, who passed the one before it"
	REJECT host "side mission 7 started"
}
scn_offroad_guest_launch(){	# control: the guest alone in a Patriot at the start launches Patriot Playground as its own
	RUN -t 60 -d "host:side mission 7 started" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=patriot COOP_SPAWNAT=-1228,-985,11,270 COOP_STEPS=+500:launch:-1;+9000:tpguest:1300,-654,-100,0" -g "COOP_GOTO=runway,150,5 COOP_ENTERCAR=+2500 COOP_DRIVE=1 COOP_DRIVESTEER=0 COOP_DRIVEGAS=80 COOP_DRIVEFROM=+12000 COOP_DRIVEUNTIL=+13000"
	EXPECT host "side mission 7 started by the guest"
}
scn_taxi_both_droplink(){	# both taxi jobs and the guest's link drops: the guest's job is dropped and cleans up as the guest's (the host's camera and controls stay)
	RUN -t 90 -d "host:taxi: the second job is dropped" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=taxi COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1228,-985,11,270 COOP_SPAWNMODEL2=taxi COOP_STEPS=+500:launch:-1;+3000:enter COOP_MISSIONKEY=+6000" -g "COOP_GOTO=runway,150,5 COOP_ENTERCAR=+2500 COOP_MISSIONKEY=+12000 COOP_DROPLINK=+20000"
	EXPECT host "taxi: a second job for the guest, beside the host's"
	EXPECT host "taxi: the guest's dropped job cleans up as the guest's"
}
scn_taxi_both_money_once(){	# both taxi jobs end on one shift's $500: the stats count it once (the guest's job ends the shift; the host's, ended with it, registers nothing again)
	RUN -t 90 -d "host:side mission ended#2" -h "COOP_GOTO=runway COOP_SPAWNCAR=+500 COOP_SPAWNMODEL=taxi COOP_SPAWNHEADING=270 COOP_SPAWNAT2=-1228,-985,11,270 COOP_SPAWNMODEL2=taxi COOP_STEPS=+500:launch:-1;+3000:enter;+17000:setglobal:1455:500;+28000:exit COOP_MISSIONKEY=+6000" -g "COOP_GOTO=runway,150,5 COOP_ENTERCAR=+2500 COOP_MISSIONKEY=+12000 COOP_REALEXIT=+21000"
	EXPECT host "taxi: a second job for the guest, beside the host's"
	EXPECT host "taxi: the second job ended: the host's ends with it"
	REJECT host "taxi: the shift's \\\$500 registered, \\\$500 of it already by the other job"
}

