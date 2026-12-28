# ASI: compatibility with other ASI mods

Goal (the user, 2026-11-30): the ASI co-op mod runs beside other ASI mods (SilentPatch, CLEO, widescreen fix, limit adjusters,
model mods). It carries no feature singleplayer lacks (see AGENTS.md); co-op itself stays whole.

The order of what matters: how we patch the exe (chain onto other mods' hooks, never overwrite them), what we assume about
the game's data (pool sizes, model IDs, data files), and what the guest tolerates in its world (entities other mods made).

Each step names its model: **Sonnet** where it is enough, **Opus** where the step needs x86 relocation, reading the
exe's call sites and register use, or a sync design call. A Sonnet step that stalls goes to Opus.

## 1. Patching

The ecosystem's way: plugin-sdk hooks **call sites**, never function entries; `injector::MakeCALL` reads the branch that was
there (`GetBranchDestination`: E8, E9, `FF 15`, `FF 25`) and calls it, so two mods on one site both run, in a chain
(`plugin-sdk/shared/EventList.h`, `injector/injector.hpp` in plugin-sdk).

State before the Opus steps below (III ASI, 2026-11-30):
- `patch::Call` chains, but only onto an `E8`; a site another mod made a `jmp` or `call [mem]` fails.
- ~45 `patch::Detour`s on function entries (damage, the weapon fire functions, `ProcessOneCommand`, the cutscene manager,
  garages, arrests). `Detour` copies the first N bytes blindly: an entry another mod already starts with `E9 rel32` gets a
  trampoline jumping to garbage, a crash the first time the function runs.
- ~25 `CallAt` sites check exact bytes inside a function: any mod that touched them fails the check.
- `GameHooks` returns false at the first failure, with the hooks before it left in place: the game runs half hooked.

Steps:
- [x] **Opus** `patch::Detour` (2026-11-30): "changed" is judged against the exe file on disk; an entry another mod starts with
  `E9`, `FF 25` or `push/ret` is chained (the trampoline is that jump); anything else another mod changed fails the feature.
  The copied prologue lengths are hand-picked with no relative operand (not relocated). Proven by `asi-build.sh iii selftest`
  (`asi/test/patchtest.cpp`: the patch layer alone in a DLL, one entry pre-hooked by "another mod", one feature that must fail).
- [x] **Sonnet** `patch::Call`: accept E8, E9, `FF 15`, `FF 25`, chaining onto the target as injector does.
  Done 2026-11-30: E8, E9, `FF 15`, `FF 25`; an original tail `jmp` stays a jmp, 6-byte forms padded. Selftest covers `call [mem]` and both jmps.
- [x] **Opus** Hooks optional per feature (2026-11-30): `patch::Begin(name)`/`End()`, every site checked when asked, all written
  at `End` or none; `[COOP] patch: X in (N sites ...)` or `X OFF: ...` with the site, its bytes and the module its branch
  leads to. 27 features in `iii/`; only `core` (frame, damage, cars, seats, HUD) stops co-op.
- [x] **Sonnet** Start-up compatibility log: every other loaded module (`EnumProcessModules`), and each of our sites already changed,
  with the module its branch target lies in.
  Done 2026-11-30: `[COOP] module:` per module outside the Windows directory (those are counted), at the log's start, then each as it loads up to the first menu frame; changed sites are the patch lines.
- [x] **Opus** Entry detours move to their call sites (2026-11-30): `patch::Hook` scans the exe file for every reference to the
  function; only `call`/`jmp rel32` (at most 8) and data pointers (vtable slots) means those are taken and the entry stays
  the original's; a conditional/short jump, an absolute reference in code, more callers, or a site another mod (or another
  hook of ours) took means the chained entry detour. 25 of 37 functions go by their callers now; `COOP_ENTRYHOOKS=1` (test)
  forces the old entry detours. Missed by design: another mod's own code calling such a function directly.
- [x] **Sonnet** Hooks not needed during start-up go in at the first `CGame::Process`, after every plugin's `DllMain`: ours then wrap theirs.
  (Ultimate ASI Loader reads the game folder, `scripts`, `plugins`, `update`; no documented order within a folder.)
  Done 2026-11-30: all but core and `script commands` (CGame::Initialise runs the main script once) go in at the first `CGame::Process`.

## 2. Hook less: read state

Every hook is a possible conflict; `MissionPassedWatch` reads a counter each frame instead.
- [x] **Opus** `CmdHook` (decided 2026-11-30: stays, at its call site). CLEO III (`cleolibrary/III.VC.CLEO`, `Game.cpp`) replaces
  `ProcessOneCommand` (0x439500) with a `jmp` at its entry and runs its own scripts through its own copy; our hook is now
  the one call in `CRunningScript::Process` (0x439485), which calls whatever 0x439500 is: CLEO's in either load order (the
  old entry detour was lost when CLEO loaded after us), and CLEO's own scripts stay local. CLEO's other III patches
  (parameter collection, script init, `CText::Get`, the save/menu/init calls) touch none of our sites; it calls
  `UpdateCompareFlag`, whose hook only notes the flag. Reading state instead would not lower the conflict further: most of
  the ~220 replayed commands are one-shot actions (sounds, shakes, particles, camera moves) with no state to read after.
- Behaviour changes set state around the original call (the AI player swap around `ProcessControl`, the blank pad of the
  guest's car), never replace the function: a mod hooking the same function still sees it run.
- New work hangs off the frame hooks, not new patch sites.

## 3. The game's data

Limit adjusters (fastman92, Open Limit Adjuster) reallocate pools and raise ID limits (fastman92 extends SA's model IDs);
model and handling mods replace vehicles and their data.
- Pools through their pointer and their own size, never cached storage or the stock counts. Handles on the wire are `int32`
  (good); `GameDescribePointer` reads each pool's count from the pool (good).
- [x] **Sonnet** Audit loops that assume the stock pool counts and any pool index packed into 8 bits.
  Done 2026-11-30: per-slot tables (`pedShots`, `pedSoundSnap`, `pedSig`, `worldSent`, the vehicle candidates) are `COOP_POOL_SLOTS` (4096); wire handles are int32; `iii/` loops use the pool size. Not pools, left alone: `NUMPICKUPS` array.
- Models by key (`COOP_MODEL_*`), IDs 16 bits or wider on the wire.
- [x] **Sonnet** A model ID that does not exist here falls back to a stock model of the same class (a guest without the host's car mod);
  test with a modded ID.
  Done 2026-11-30: `LocalModel`: MALE01 for a ped, a Stallion for any vehicle (the list does not say boat or heli). Scenario `mod_model` (`COOP_NOMODEL` stands in for the modded ID).
- [x] **Sonnet** Content fingerprint in the handshake: hashes of `handling.cfg`, `vehicles.ide`, `weapon.dat`, `ped.dat`, `object.dat`,
  the IMG directory's entry list (SA also `timecyc.dat`, `surface.dat`). A mismatch **warns, never refuses**, naming the files.
  Done 2026-11-30: `EV_CONTENT`: handling.cfg, default.ide (III/VC have no vehicles.ide), weapon.dat, ped.dat, object.dat, gta3.dir; warns on both sides. The version hash keeps only gta3.dat and main.scm. Scenario `content_differs`.
- Own data stays own: per-entity side tables keyed by handle (`AsiSide`), never fields added to engine classes; nothing of
  co-op inside the save file's blocks.

## 4. What other mods put in the world

- [x] **Sonnet** Entities the guest did not get from the host (a CLEO script's car, a trainer's ped) are local and left alone: every
  mirror lookup goes by our own tables, never "every vehicle in the pool is a mirror". Test once: a guest script spawns a
  car, nothing in co-op touches it.
  Done 2026-11-30: scenario `local_entities`: a car and a ped made on the guest are untouched after 10 s.
- Host-side mods spread by themselves: what they spawn is mirrored like any host entity (the guest needs the same models).
- [x] **Sonnet** Our patches of the exe's own bugs (`fixes.cpp`: the anim update's stack array, `FindKeyFrame`, `PositionPedOutOfCollision`, ...)
  overlap SilentPatch: bytes already changed means skip and log.
  Done 2026-11-30: a `fix:` feature refused over another mod logs `skipped: already changed by <module>`; the two stubs that call the original themselves ask `patch::Untouched` first. The wrapping fixes still chain.

## 5. The player's setup

- [x] **Sonnet** Frame rate: `FrameCap` reads `RsGlobal.maxFPS` and the exe's limiter at link time, applies ours only while linked and
  puts back what was there, not the stock value (SilentPatch's frame limiter, Framerate Vigilante in SA).
  Done 2026-11-30: the cap applies only while linked (a waiting host keeps its rate); what was there at link time is put back.
- [x] **Sonnet** Keys (F9/F10/F11, Ctrl+V) from an ini: trainers and mod menus take F-keys.
  Done 2026-11-30: `coop3.ini` beside the plugin, `[keys] host, join, online, paste`; the HUD lines name the keys set.
- HUD only through `CFont`/`CSprite2d` with the game's screen scaling: widescreen fixes hook those. (Tested: the co-op line does not scale with the widescreen fix, section 6.)
- Nothing in Direct3D (ENB, graphics wrappers); screen capture stays test-only.

## 6. Test against real mods

- [x] **Sonnet** The test sandbox takes extra `.asi`/`.dll` files per run (`asi-run.sh`), then on-foot and car scenarios with each of:
  SilentPatch III, CLEO for III, the widescreen fix, a limit adjuster.
  Done 2026-11-30: `ASI_EXTRA="files"`. SilentPatch III passed aim_guest, car_alarm, cutscene, tank, garage; CLEO III 2.1.1, the widescreen fix and the limit
  adjuster (pools 600 peds, 400 vehicles, 3000 objects, by the `[COOP] pools:` line) passed those plus guest_arrest, passenger_with_host, manualaim_rocket_host.
  No site conflicted; CLEO's jmp was seen at 0x439500 with co-op running. Not exercised: a CLEO script, SA-style raised model IDs. Open: with the widescreen fix the co-op HUD line does not shrink with the rest of the HUD.

## 7. The Improved Classic Modpack (2026-11-30): passes the smoke set

About 25 ASIs plus modloader. Run with `ASI_BASE=base-classic` (gameasi/base-classic: the base with the pack's files over it, our exe
and loader kept). `ASI_SKIP="a.asi b.asi"` leaves some of its scripts out (bisecting); `core/tools/asi-fps.sh` runs one game alone and
prints its frame rate (the plugin logs it every 300 frames).
- Passing on the whole pack: `aim_guest`, `cutscene`, `garage`, `passenger_with_host`, `car_alarm`, `tank`, `guest_arrest`,
  `manualaim_rocket_host`. Only `cutscene anim loader checks` goes off (III_Anim.asi brings its own loader); cutscene sync stays.
- [x] Frame rate: the pack ran at 4 fps here (28-30 unmodded), so every frame-timed step ran out of time (the `garage`, `cutscene`,
  `passenger_with_host` failures). The widescreen fix's `ForceMultisamplingLevel = max` under Wine's software GL was most of it
  (skygfx the rest): the test base's copy says 0 now (15 fps). A sandbox setting: the mod's code still loads.
- [x] III_Anim.asi makes peds skinned: a frame-data slot holds a bone's keyframe, not an `RwFrame`; `TransformToNode` read it as a
  frame (host crash 0x5A1CEB from `AvatarShots`). It now checks the slot is a frame of the clump, else estimates the hand from
  the ped's matrix (`iii/engine/inline.h`).
- [x] Crash 0x442960 / 0x440C16 (`REMOVE_SOUND`): the prologue's script removes a sound whose handle a global holds that the intro's
  `ADD_CONTINUOUS_SOUND` sets; got there first (skipped intro, slow frames), the global held a float and the exe's unchecked
  pool lookup read far past the pool. `fixes.cpp` bounds-checks that lookup (the exe's own bug).
- [x] A missing vehicle model's stand-in is of its kind: `NpcVeh.fade` bits 1-3 carry `CoopVehClass` (boat, heli, VC bike),
  `CoopStockVehicle` picks the stand-in (COOP_PROTOCOL +1; scenario `mod_model_boat`).
- [x] The co-op HUD line follows the widescreen fix (`AsiHudScaleX/Y`, `ui.cpp`): beside `GTA3.WidescreenFix.asi` it takes 4:3
  proportions and the ini's `HudWidthScale`/`HudHeightScale` (relative to their default 0.8); seen on screen next to its HUD.
- [x] A CLEO script: `gameasi/base-cleo` (base + CLEO III 2.1.1 + `CLEO/coop-rhino.cs`, hand-assembled: a Rhino at 810,-930 after
  3 s), run with `ASI_BASE=base-cleo core/tools/asi-pair.sh`. The host's car is mirrored on the guest. The guest's ran not at all at
  first: CLEO's scripts sit in the game's active list, which the guest never runs, and joining dropped it as a mission (ip past
  the main script). Now the guest runs the scripts outside the game's array (`GuestModScripts`, `coopframe.cpp`; the array's
  place read from `CTheScripts::Init`, which CLEO repoints at its own bigger array) and only ips in the mission space count as a
  mission (`CoopMissionIp`, shared); the guest keeps its own Rhino beside the host's.
- [x] A function `Hook` took at its callers was skipped by our own calls to its address (engine thunks, `SetFlag`): the guest's
  second taxi job (`taxi_both`) and `car_damage` failed. `patch::Redirect` sends those calls to the hook, as the entry
  detour did (`AsiFn` asks it). `COOP_ENTRYHOOKS=<hex,hex>` forces entry detours for the listed functions only (bisecting).
  Still failing, not from this: `guest_car_blown_with_host` (fails with entry hooks too).
- [x] Vice City after that day's shared changes: `aim_guest`, `car_alarm`, `passenger_with_host`, `mod_model`, `avatar_id_taken`, `car_damage`, `cutscene`, `garage` pass.

## 8. Vice City Rainbomizer 2.1.1 (2026-12-01): `gameasivc/base-rainbomizer`

- [x] A mod loaded after us that hooks a call site we already took, and calls the exe's function instead of what the site led to,
  cuts ours out: Rainbomizer takes `CRunningScript::Process`'s call of `ProcessOneCommand` (0x44FDB5) after our `DllMain`, so no
  script-side co-op call ran (no mission end, locate, text). `patch::Retake` points the site at ours again at the first frame (theirs
  runs inside ours: its mission randomizer still picks the mission); `patch::Audit` (first frame and frame 600) logs every site of ours
  another mod changed after us (`was changed after us by X`) and every entry of a function we took at its callers (`'s entry was
  changed after us`): beside Rainbomizer only that one site.
- [x] Each side randomizes its own world (pickups, parked cars, peds, colours); the host's mirrored entities are what the guest sees.
  The mission randomizer acts at `LOAD_AND_LAUNCH_MISSION` on the host (`vc_mission_by_script`, `MBS_AT=46111`: lawyer3 became
  col_4 / lawyer4), the guest mirrors the mission that runs. The suite's `launch:N` step bypasses it (a direct start).
- [x] A script's bullet-proof target that a randomized car left on foot (CAP_1's collectors): the test's kill step clears the flag for
  its shot (test only).
- [x] Traffic randomizer: a plane model (VC's air train, dead Dodo: CPlane, no wheels) in the host's traffic crashed the guest's
  mirror, made as a car (`CAutomobile` wheel setup, `vc_area_peds_police_guest`): `CoopPlaneModel` (coop_game.h) makes a stock
  stand-in (`model N is a plane, a mirror cannot be one`).
- [x] Weapon randomizer: it takes call sites, never an entry. 16 `GiveWeapon` calls of the exe go to its randomizer (ours, through
  the thunk, are not randomized), and 28 calls of `SetCurrentWeapon` go to its switch logic, among them the one inside
  `CPed::SetCurrentWeapon(eWeaponType)` (0x4FF8F4, to the slot overload 0x4FF900). That one gets a slot where its logic expects a type:
  a ped other than the player keeps its current slot (the avatar, mirrors and the stand-in never changed gun), the player gets the slot
  of the weapon whose type number is the slot (R1 punched). `GiveExactWeapon` / `WeaponInHand` (coop_mirror.cpp) give the weapon
  itself, in its slot (put right and other slots restored should a mod still swap it), its models (and `CoopWeaponModel2`) loaded, and
  make it current through the slot overload; every product and test site uses them. `CUT_GIVE_WEAPON` gives the guest the script's
  weapon, not the host's randomized one: the wire carries the script's argument and the `SET_CURRENT_PLAYER_WEAPON` /
  `SET_PLAYER_AMMO` that follow name it. `aim_host` / `aim_guest` check `avatar holds weapon 2 (the other player's 2)`.
- [x] Test tooling beside it: `TestGiveWeapon` / `TestInHand` (cooptest.cpp) are the product's `GiveExactWeapon` / `WeaponInHand`;
  `COOP_PICKLISTSTOP` holds at a pickup near the player (each world has other randomized pickups); a skipped intro whose
  fade-out stayed (one game in ten beside Rainbomizer, `own world not settled ... fade 2`) is faded in.
- Smoke beside it (2026-12-01): 43 of 60 first pass, after the fixes all but these pass: `aim_host`, `aim_guest`,
  `vc_photo_real_guest` (the weapon randomizer: the test's gun or camera is not the one in hand, R1 punches), `heli_guest_wanted`
  (the heli is made and mirrored, did not shoot in 90 s), `ride_guest_drives` (intermittent: passed earlier the same day).
- Rerun 2026-12-02 (after the parity port and the ped-removal fix), 20 smoke scenarios beside it: all pass but `manualaim_rocket_host`
  (the weapon randomizer, as `aim_host`); `vc_shortcut_taxi_both` now takes the nearest mission car (`tocar`, the taxi's model is
  randomized). Same 20 beside SilentPatchVC + the VC widescreen fix + III.VC.SA.LimitAdjuster (`gameasivc/mods/`): all pass; the
  widescreen fix's `ForceMultisamplingLevel = max` ran the Wine test games at 9-14 fps (0 in the test copy, as in III), and with the
  three mods at ~25 fps `ride_guest_drives` passes one run in two (frame-rate bound: the guest's car never set off). No co-op site
  changed by any of them (`patch::Audit`).
- Rerun 2026-12-14 after the weapon fix: `aim_host`, `aim_guest`, `vc_photo_real_guest` pass beside it (shot medians 1.20 m, at
  the 1.2 limit; 1.21 on one earlier run of `aim_guest`); without it `aim_guest`, `aim_host`, `pickup_guest`, `driveby_guest`,
  `script_misc_guest` pass. `manualaim_rocket_host` not rerun.
- [x] Player randomizer (outfit at each fade): the host's avatar of a guest on a bike changed outfit seated: `AvatarUndress` took its
  clump and `CBike::ProcessControl` read the rider's (`RpAnimBlendClumpGetAssociation` on nil, 0x40778f, `mission_phil_2_guest`).
  `AvatarModel` (coop_avatar_model.cpp) holds the outfit of a seated avatar until it is on foot (`held while seated`).
  Hand test 2026-12-14 (two launches of COL_1, guest on foot at the first, on a bike at the second): held, put on when the guest got
  off; the mission's grenade given and in hand, the avatar followed every weapon switch, the minigun included; no crash.
- Full check 2026-12-14, every randomizer of 2.1.1 (all on by default; seeds `PickupsCustomSeed`/`MissionCustomSeed` empty = random,
  no shared seed needed: missions run on the host only, mirrors are made from our DLL with the host's model and colour, so a shared
  seed would only align what lies far from the host):
  weapons fixed (above); missions host-only, mirrored; peds, traffic, police, roadblocks, script vehicles, parked cars and RC: the
  host's models on both sides (plane stand-in above), the guest's own far from the host; vehicle colours carried; HUD, corona,
  marker and explosion colours cosmetic per side; pickups: the host's within reach replace the guest's own; player model tracked,
  outfit fix above; cutscene models and voice lines per side (hand test); credits cosmetic; autosave refused on the guest
  (`GuestRefusesSave`). `patch::Audit`: only 0x44FDB5. Beside it: smoke 25 of 27 (`plugin_sample_host`: the test's feature mask
  was stale since the bug-report feature bit, fixed in the test; `punch_reacts` fails without it too); missions `cap_1`, `col_4`,
  `job_1`, `fin_1`, `phil_2` (after the fix) and `vc_mission_by_script` pass; `ass_1`, `kent_1`, `bank_3` fail as test artifacts
  (their steps pick peds by model, `m=89`, and the car by `COOP_ENTERMODEL=sentinel`: the randomized mission has other models).
  Without it 10 of 12 (`punch_reacts` as above; `aim_guest` median 1.21 at the 1.2 limit).
- Known test artifact: `cash_both_take` (the pickup randomizer gives the guest's own world other pickups; `COOP_PICKLISTSTOP` holds
  the lists at the first mirrored one). `late_join_cutscene` is timing bound (as in III).

## 9. Completionist, music track and the fix mods (2026-12-20)

VC with `completionist-vc.asi`, `musictrack.asi` (+ `GTAMusic.exe`), SilentPatchVC, `GTAVC.WidescreenFix.asi` and
`III.VC.SA.LimitAdjuster.asi` in `ASI_EXTRA`: 30 of 30 (core tier plus the radio, pause, menu and save scenarios;
`bike_guest_rides` failed once on `guest left vehicle`, passed on rerun). III on `base-classic` (its SilentPatch, widescreen fix,
III_Anim and the rest) plus `completionist-iii.asi` and `musictrack.asi`: 22 of 25 after the fix below; `garage` (`takes the
camera`) and `avatar_id_taken` fail on the plain base too; `safehouse_save_guest` misses only `script releases the guest's
controls` on the pack (passes on the plain base; likely the pack's frame rate, as §7, unconfirmed).
- Shared sites, all chained (ours runs around theirs, `patch::Audit` clean): VC 0x61D8FD save (completionist), 0x5FB7D6 radio key,
  0x4983EF `SwitchToNewScreen`, 0x584F30 `CText::Get` (musictrack).
- [x] VC menu pages: the CO-OP SETTINGS page (0.19.0) took the exe's spare page 23, completionist's list page (it uses 23 and 24
  and found the table changed: no checklist page at all). SETTINGS is page 25 now (`FET_LG`/`FEC_LUN`, the PS2's load-failed
  page; nothing in the exe pushes or sets 25 and no row targets it). Pages in use: co-op 22, 25; completionist 23, 24;
  musictrack page 3 rows 7-8.
- [x] III right-seat drive-by: III_Anim.asi loads the anims itself, so the left lean's sequences have neither `keys` nor
  `packed`; `BuildRightLean` read through null (guest crash in `driveby_guest`). It now keeps the exe's right lean then.
- [x] Internet radio for the passenger (musictrack's side): its co-op extra `musictrack` (feature 18, block 129) carries the
  driver's station hash; the linked passenger plays it and its selector stays shut (co-op syncs the game's stations).
- Not tested: Project2DFX (not in the sandbox).

## Background

MTA forbids ASI loading (cheats, mods touching memory and network code it cannot vouch for); old SA-MP posts say it does not
support CLEO or the compact exe. This mod is the other way round: it syncs state, not controls, so a mod changing how
something plays out on the host reaches the guest as state. What breaks that is our own patching (section 1).

Not found in reachable sources: Ultimate ASI Loader's order within a folder, SilentPatch's internal "already patched" checks.
