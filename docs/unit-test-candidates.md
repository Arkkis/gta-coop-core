# Scenarios that unit tests could replace

**Done 2026-12-07.** Every U and X item moved to `core/tools/nettest.sh`:
- U: `core/tools/nettest/nettest.cpp` gained the event_burst_booms/hits and event_stream_hits asserts (count, once, in order, under loss and
  lag) and wallet/wallet_restart (+5000 once, the old count adopted); `core/tools/nettest/link.cpp` has NowMs across its 32-bit wrap
  (`COOP_NOWOFFSET`), PeerSilent, and UPnP against the new `core/tools/fake-igd.py` (host_online).
- X 1-15: each decision is a plain-value `Coop*` function in the new engine-free `shared/coop_rules.h/.cpp` (built into both plugins,
  syntax-checked alone by nettest), called by the game code in its old place; tests in `core/tools/nettest/rules.cpp`, titled by scenario.
- Retired to tier `unit` (`tools/scn-tags.tsv`; `scn-select.py --tier unit` still runs them): event_burst_booms, event_burst_hits,
  event_stream_hits, wallet, wallet_restart, host_online, wanted_same_car, taxi_both_money_once, guest_dies_late_hits,
  guest_dies_late_blast, guest_busted_late_hits, join_key_wrong, join_key, content_differs, blips_many, special_slots_guest,
  text_audience, pickups_full_list, vc_garagewire, desync_ack, pickup_first_taker.
- Kept as wiring scenarios (normal/core tier): wanted_accomplice, taxi_shift_shared, guest_dies_after_crimes, kills_survive_relink,
  version_mismatch, mods_differ, text_channels_guest, long_text, vc_long_text, vc_forsale_price, seat_blip, cash_both_take, link_drop,
  sendlogs, and all of the partial items 10-12 (passenger_with_host_npc2, create_passenger_other_seat, create_passenger_guest_seat,
  follower_nearer(_iii), script_kill_guest, script_kill_far_guest, taxi_fare_guest_nearer, own_cop_host_wanted, own_cop_guest_dies,
  own_cop_takeback): they prove the engine side.

The analysis as written:

Analysis 2026-12-07, read-only. Method: every scenario's header comment and EXPECT/REJECT lines read for the candidates, each checked log line grepped to the code that prints it.
Name lists from `core/tools/scn-select.py vc|iii --list`; scenario bodies from `tools/scenarios.sh`, `tools/missions/*.sh`, `tools/iiisync/*.sh`.

## Counts

U = engine-free code only. X = pure decision inside engine-touching code (needs an extraction). G = needs the game.

| | listed | U | X | G |
|---|---|---|---|---|
| VC list | 1026 | 6 | 38 | 982 |
| III list | 777 | 6 | 34 | 737 |

The U and X scenarios are the same names on both games, except: VC only: `blips_many`, `special_slots_guest`, `vc_forsale_price`, `vc_garagewire`, `vc_long_text`; III only: `long_text`. The lists also carry scenarios that return 0 on the other game (a `VCONLY`/`IIIONLY` gate, or a `vc_`/`iii_` prefix), so the real G of each game is about 60 (III) / 20 (VC) lower than listed. Total U+X is 44 names, about 4 % of either list. Mission-tier scenarios (VC 308, III 190) are all G.

nettest today (`core/tools/nettest/nettest.cpp`, 278 lines): the event channel over a lossy, reordering, duplicating fake network (bursts of 100 events, resend, ack, new link), `CoopNewer`/life ordering, `WalletHostTake` (running count, epoch restart, adoption), and zero-run packing round trip plus hostile input. Not covered: `NowMs` wrap, `PeerSilent`, lag simulation, UPnP, the version hash, any packet's field widths.

## U: engine-free code, a unit test against existing code

| scenario | what to test | nettest covers |
|---|---|---|
| event_burst_booms | 6 events queued in one frame all arrive (ring of 4 lost two); `coop_channel.cpp` | yes (burst of 100, loss, reorder) |
| event_burst_hits | 8 queued in one frame, all applied | yes |
| event_stream_hits | 90 events at 3 per frame, in order, under loss and lag | yes (the "applied to ped" line is engine, trivial) |
| wallet_restart | host forgets the guest's count, old count adopted, not applied; `WalletHostTake` | yes (the "host forgets the count" case) |
| wallet | guest's local gain becomes one delta through the count; the host adds it once | math yes; the guest's `m_nMoney` read (`coop_net.cpp:390`) is engine but one line |
| host_online | `coopupnp.cpp` against `core/tools/fake-igd.py` on loopback: map, external address, remove; compile the file alone as nettest does | no (nothing in nettest touches UPnP). The "removed at link loss" step is a call from `coop.cpp`, keep as a G smoke if wanted |

These six would be retired once the existing nettest checks are tied to the same asserts (events: count in, count applied, order; wallet: balance). Saves the six runs (-t 30/30/40/45/75/70 s).

## X: pure decision to pull out onto plain values

Effort is for the extraction plus its test. Name each function `Coop*` in a new engine-free header (like `CoopPastLife` in `coop_channel.h`) so `core/tools/nettest.sh` compiles it. "-t" is the scenario's budget; the measured mean of 24 finished runs in `gameasivc/scn/times.tsv` is 66 s (only 38 timing rows exist, no per-scenario history).

1. **Wanted sharing**: `ShareWanted` (`coop_standin.cpp:~700`): input h, g, lastH, lastG, same, wasSame, out-of-play; output new h, g and the log reason (same car takes the higher, same crew follows the latest change, apart accomplice). Scenarios: wanted_accomplice (50), wanted_same_car (60). Small.
2. **Taxi shift money**: `CCoop::TaxiMoneyToRegister` (`coop_standin.cpp:~1245`) is already two ints and a compare; the shared fare total (`:~828`, `taxiShared`, `dReal||dBank`). Scenarios: taxi_both_money_once (90), taxi_shift_shared (60). Small.
3. **Past-life gate**: `GuestEventFromPastLife` (`coop_standin.cpp:343`): life, current, expected minimum, minimum's age, guest alive, now. `CoopPastLife` is already engine-free. Scenarios: guest_dies_late_hits, guest_dies_late_blast (90), guest_busted_late_hits, guest_dies_after_crimes (the crime-nobody's part; the wanted cleared part stays G). Small.
4. **Kill count base**: `coop_script.cpp:~1508` (profile kills + guest kills, never fall back after a relink). kills_survive_relink (80). Small.
5. **Version hash and key**: `MyVersion` (`coop_net.cpp:32`): FNV over protocol, two file sizes, wire hash, struct sizes, key; the compare in `Receive` (`:947`). Extract `CoopVersionMix(base, key)` and take the file sizes as input. Scenarios: version_mismatch, join_key_wrong (45 each), join_key (45). Keep one of them as the wiring smoke. Small.
6. **Set difference of mods and data files**: `ApplyMods` / `ApplyContent` (`coop_net.cpp:~140-190`): two name+hash lists to "only here / only there / not the same" strings. Scenarios: mods_differ, content_differs (40 each). Small.
7. **List chunking and text packing**: text list parts (`COOP_TEXT_MAX`, `coop_script.cpp:~158`, one byte per character over `COOP_TEXT_LEN`, audience tag filter), blip chunks (`:~1347`, parts 2/8/9), special-character slot round (4 a list, 21 slots), pickup list cut at 60 plus the "gone on the host, list was full" distance rule (`coop_world.cpp:~154`). Scenarios: text_channels_guest, long_text/vc_long_text, text_audience, blips_many, special_slots_guest, pickups_full_list (30-50 each). Medium: one `ChunkPlan(total, per, round)` and a text pack/unpack pair cover all of them.
8. **Wire field widths**: vc_forsale_price (a 16-bit price wrapped), vc_garagewire (pack and rebuild a garage within 5 cm; `MiscGarage`). The first is a `static_assert` on the field in `coop_packets.h` or a pack/unpack round trip; the second is a pack/unpack pair on plain values. Small each.
9. **Seat claim timers**: desync_ack (`coop.cpp:1376`: mine != host's ack for over 5 s, unless entering/exiting; 50) and seat_blip (`coop_avatar.cpp:1030` `seatDropSince`: one packet without the seat is ignored, 300 ms debounce; 65). Small each: a timer helper on (condition, now, since).
10. **First free seat after a taken one**: `CCoop::PassengerSeated` (`coop_avatar.cpp:1111`, door to slot, first free) and the script-ped variant (`create_passenger_*`). Scenarios: passenger_with_host_npc2 (75), create_passenger_other_seat (50), create_passenger_guest_seat. Small, but the engine seating is half the point of these; mark partial.
11. **Nearer player**: `CCoop::NearerPlayer` (`coop_standin.cpp:1973`) and `FollowNearerPlayer`: positions of the ped, host, guest, side-owned flag, guest dead. Scenarios: follower_nearer (+_iii), script_kill_guest, script_kill_far_guest (80), taxi_fare_guest_nearer (45). Small extraction, but what these scenarios finally prove is the ped's behaviour: partial.
12. **Ownership hand-off rules**: `OwnRules` (`coop_mirror.cpp:3010`): take within 40 m/30 m while wanted, give back after 3 s calm, past 60 m, 3 s dead, wanted host nearer by 5 m for 2 s. Scenarios: own_cop_host_wanted (30), own_cop_guest_dies, own_cop_takeback. Medium (many fields of `MirrorVeh`/`MirrorPed`: pass a small struct of distances, times and flags). Partial: the other `own_*` scenarios prove the engine takeover and stay G.
13. **Pickup first taker**: `coop_world.cpp:~1402-1570`: who took first, cash taken back. Scenarios: pickup_first_taker, cash_both_take (40 each). Medium (state is interleaved with weapons and wallet).
14. **Link state machine**: `coop.cpp:~1405` timeout then host again / guest joins again. link_drop (70). The timeout half is U (`PeerSilent`, `coop_transport.cpp:342`, nettest no). Medium.
15. **Log transfer**: `coop_net.cpp:576-700` chunk send, ack, reassembly. sendlogs (40). Medium (file I/O to inject).

Not extracted on purpose: framerate_lock_*, radio_*, `synced`/`*_synced` (clock offset from `TrackRoundTrip` is pure, but the scenarios prove that engine code reads `SyncedMs`), crash_report and hang_report (signal and SEH handlers, G).

## G by area (count in the lists; no individual names)

| area | VC | III |
|---|---|---|
| story missions (mission tier, incl. smoke) | 308 | 190 |
| door and interior areas (`vc_door_*`) | 60 | (0 real) |
| auto/half runs, property buys, odd jobs | 108 | (0 real) |
| area and destination sweeps (taxi dest, warp/cut area, area peds) | 17 | 4 |
| gameplay sync: ownership, crimes, law, ram, seats, script commands | 107 | 154 |
| vehicles, avatar, combat | 86 | 72 |
| other: script, world, UI, pickups, text, platform | 277 | 186 |

Counts are by name pattern, so area boundaries are approximate. III's door/auto rows are the VC-only names its list shows as skipped.

## Ranking by runtime saved

Runtime basis: about 66 s a finished run (24 rows), the X+U set is 44 scenarios, so about 48 min per game, about 1.5 h for both. Most of the cost is startup and the wait for a link; unit tests answer in seconds.

1. **Items 1, 2, 3, 4 together** (wanted sharing, taxi money, past-life gate, kill count): 9 scenarios at 30-90 s, four small functions, the biggest saving per extraction because each scenario needs a staged crime, death or taxi job.
2. **Item 5 and 6** (version/key, mods/content): 5 scenarios, all 40-45 s, all decided on the first packet; two tiny functions. Keep `version_mismatch` as the one wiring smoke.
3. **U set**: 6 scenarios (290 s of budget) with no code change at all: map nettest asserts to the event/wallet scenarios, add a UPnP test against `fake-igd.py`. Cheapest of all, and add `NowMs` wrap and `PeerSilent` checks (no scenario, but the 2026-10-27 bug class).
4. **Item 7** (chunking and text packing): 6 scenarios, one `ChunkPlan` and a text pack pair; medium, and it guards the 32/60/75 limits that broke before (ring of 4, 16-bit wrap, 60-pickup list).
5. **Items 9 and 11** (seat timers, nearer player): 7 scenarios (about 7 min of budget), small helpers. Item 12 (ownership) is the next after that but needs the largest input struct.
Retire after the unit test exists; keep one scenario per extraction as the wiring check.
