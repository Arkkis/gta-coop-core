# The co-op wire: versions, handshake, blocks (slice D, 2026-12-08)

Two builds link when their hard version matches and their protocols overlap. Optional data rides in tagged blocks behind feature
bits, so a build with a feature and one without still link, and the one without simply does not get that piece.

## Inventory (before slice D)
- **Version hash** (`MyVersion`, every packet's second word): `COOP_PROTOCOL`, the sizes of the game's data file and `data/main.scm`,
  `COOP_WIRE_HASH` (md5 of the `WIRE BEGIN/END` text of `coop_packets.h`, `coop_channel.h`, the game's `coop_game.h`;
  `tools/wirehash.cmake`), the `sizeof` of 29 wire structs, then the session key and `COOP_FAKEVERSION` mixed in. Any change of any of
  these refused the link, optional or not.
- **Packet types**: the state packet (`COOP_MAGIC`, `CoopPacket`: player, car, seat, wallet, vitals, actions, events of the channel)
  and 13 typed packets in `packetTypes` (`coop_net.cpp`): npc, dmg, world, brk, edit, cut, misc, fx, pick, text, log, own (all
  `NpcHeader`-like: a header then counted records), task. Each starts with magic and version. Layout rule: fixed-width fields inside
  `WIRE` regions; a record count in the header bounds the body.
- **Fixed-size assumptions**: the state packet had to be exactly `COOP_PACKET_SIZE(numEvents)` long and was `memcpy`'d whole; a typed
  packet had to be at least its header; the handlers check their counts against the length.
- **Mismatch shown**: log `[COOP] VERSION MISMATCH: theirs %08x, mine %08x (version ...)`, on screen every 10 s "CO-OP VERSION
  MISMATCH. BOTH PLAYERS NEED THE SAME VERSION AND GAME FILES. THIS GAME IS ..." (with "OR KEY" when a session key is set). Content
  hashes (`coop_content.cpp`) and the mod list are compared after the link and warn, they do not refuse.

## Design
- **Head** (`CoopWireHead`, 12 bytes, frozen): magic, version, sender, hello, protocol. Every packet starts with it.
  `sender` is the player id: 0 host, 1 guest (`COOP_PLAYER_*`); `CoopFromPeer` takes only the other role's packets (a second host, a
  stray guest, a reflected packet: counted as `badpeer`). Two players stay (slice F); the id is there so more need no break.
- **Version is hard-only now**: game name, data file sizes, session key (`CoopVersionBase` + key + fake). Wrong game, other data or
  other key: refused with the old text until the reason is known.
- **The reason** (`WhyPacket`, `COOP_WHY_MAGIC`, 24 bytes, no block and no feature bit: nothing is agreed yet): the host answers a refused
  hello with the sizes of its two checked files, at most once a second, and the guest answers that with its own. Both then name the file
  that differs (`CoopMismatchText`; log `[COOP] VERSION MISMATCH, why: ...`, then both sizes of each). The host's answer never carries its keyed
  version: that word is all a stranger needs to join. So with a file that differs only the host can also tell that the key does. A build
  without it drops the magic unread, and both sides keep the old text.
- **Handshake** (`CoopHandshake`, 8 bytes after the head in the state packet, frozen): `protocolMin`, `features`. Each side checks
  `theirs >= myMin && mine >= theirMin` (`CoopProtocolAgree`) and both talk the lower protocol. Refused: the same on-screen text, log
  `[COOP] VERSION MISMATCH: protocol theirs N (speaks from M), mine N (speaks from M)`. Agreed: `[COOP] wire: protocol ... talking N;
  features here X, there Y, both Z` (on a change, and before the link).
- **Layout pinned at build time**: `COOP_WIRE_HASH` is no longer in the version; `static_assert(COOP_WIRE_HASH == COOP_PROTOCOL_WIRE)`
  in `coop_net.cpp` fails the build when a `WIRE` region changes until `COOP_PROTOCOL` is raised and the pin set (`coop_game.h`). A
  build that wants to keep talking to the previous protocol keeps `COOP_PROTOCOL_MIN` lower and must still write and read that layout
  itself (no such build exists yet: VC 74/74, III 67/67).
  Only the pin moves when both builds read each other's packets right as they are: a spare bit or pad that older versions send as 0 and
  never read (the "leaves its door open" bits of `NpcVeh.occOwned` and `NpcCrew.leaveOpen`).
- **Tagged blocks** after the state packet's events: `tag` (1 byte), `len` (1 byte), `len` bytes (<= 255). Outside the `WIRE` regions:
  adding one changes no protocol. A receiver walks them only after `CoopBlocksEach` validated the whole run (a malformed run is dropped
  whole and counted as `badsize`, nothing read past the datagram), skips an unknown tag (logged at most every 10 s), and copies a known
  one with `CoopBlockCopy` (a shorter, older block reads 0 in new fields; a longer, newer one is cut). A block is sent only when both
  sides advertise its feature bit. Blocks grow only at their end.
- **Ranges**: block tags 1-127 core, 128-255 plugins (`COOP_BLOCK_TAG_PLUGIN`); feature bits 0-15 core, 16-31 plugins
  (`COOP_FEAT_PLUGIN_SHIFT`); event kinds below 64 required, 64-127 optional core, 128-255 plugins (`COOP_EV_OPTIONAL`,
  `COOP_EV_PLUGIN`). `CoopRegisterBlock(tag, feature, name, fill, apply, ctx)`, `CoopRegisterEvents(first, count, feature, apply, ctx)`
  and `CoopRegisterFeature(feature, name)` take a row at start-up (logged `[COOP] wire: ... registered|refused`); extras reach them only
  through the C interface of docs/PLUGINS.md (slice E), which checks each value and length on the way. The plugin ranges are handed out
  by the table in docs/PLUGINS.md: each extra a fixed bit, tag and kinds (both sides must agree, so never at run time), first come,
  never reused; an extra's block is at most 64 bytes, its event 28. An optional event of a kind
  the receiver has no row for is dropped, not "unknown".
- **Typed packets** are taken only once linked, the peer's wire known and their head's protocol the peer's.
- **Hot path**: no allocation; the fixed part grew by 8 bytes (head and handshake replace magic, version and hello; the player line's 3 bytes are padding now), blocks are built into the
  existing send buffer.

## Moved into a block
The player line (`lineSeq`, `line`: the sample the local player last said, for the avatar to say it) is block 1
(`COOP_BLOCK_PLAYER_LINE`) behind feature bit 0 (`COOP_FEAT_PLAYER_LINE`), sent for 2 s after a new line (`COOP_LINE_RESEND_MS`),
nothing otherwise. A build without the feature links and its avatar stays silent.

## Optional events
The bug report id (`EV_BUG_REPORT`, the first optional core kind, `COOP_EV_OPTIONAL`) goes behind feature bit 2 (`COOP_FEAT_BUG_REPORT`):
the game where REPORT BUG was pressed tells the other the id its report went under, and the other sends its own log under it. The
log packet type of SEND LOGS is gone (VC protocol 80, III 70, each its own minimum).

## The link block
Block 2 (`COOP_BLOCK_LINK`, `BlockLink`, 12 bytes) behind feature bit 4 (`COOP_FEAT_LINK`) rides every state packet: `seq` numbers
the sender's state packets (one count per packet the blocks went in), and the rest is the sender's report of the other side's packets
over its last closed second (`window` counts them): lost and out of order per mille, jitter (RFC 3550) and the mean queueing over the
quickest of the last 5-10 s, in ms. Each side's send budget (`PaceFrame`/`PaceScale`) judges the report of its own packets. A build
without the feature links and is judged on the round trip instead.

## The NPC list in two parts (VC protocol 88, III 76)
Each NPC list entry goes in two parts. The dynamic part (`NpcPedDyn` 44 bytes, `NpcVehDyn` 56) goes every list: position, heading or
axes, speed, gait and anims, doors, steer, horn, owner. The static part (`NpcPedStat` 12, `NpcVehStat` 48: model, fade, weapon, anim
group, health, target car; a car's occupants, colours, extras, radio, lock, mission flag, health, fire, style, cruise) goes only when it
changed, in the lists of the 300 ms after (`NPC_STAT_HEAL_MS`, a lost packet) and 500 ms after it last went (`NPC_STAT_FLOOR_MS`, a late
joiner). Measured over `ride_guest_drives_traffic` (28507 ped and 12476 car entries): no static field changed in more than 0.4% of the
lists; position, heading, speed and the car's axes in 20-94%.
A packet is the head, the peds' then the cars' dynamic parts, the static parts of the entries whose `stat` has `NPC_STAT_FOLLOWS` (peds'
first, in order), then the crews. `stat`'s low 7 bits number the static part's changes. The guest keeps the last static part per pool
slot (`guest.link.pedStat`, `vehStat`); an entry whose slot holds none, or another entity's, waits (no mirror made or moved) until its
static part comes. An entry whose number is newer than the kept part's is placed with the old one until the resend comes. The host's
pacing (`PacedSelect`) counts an entry's static part when it is likely due.
The guest's owned-entity packet (`own`) carries its cars as the list's compact record (`NpcVehWire`, 100 bytes; `NpcVeh` was 136).
The event channel's queue and window are 256 (`COOP_EVENT_QUEUE`, was 64).
A new event goes in two packets in a row, so one lost packet costs a frame and not a round trip; after that it goes again only a round trip
(`rttMs`) after it last went (`EventChannel::Fill`, `Sent`). The second copy only takes room that no new event needs.
Feature bit 8 (`COOP_FEAT_LINES_AGAIN`): the receiver plays a line of a ped in a car, and of the guest's own peds, once however often it
comes, so it goes in `COOP_PED_LINE_SENDS` lists; a side without the bit gets it once. A ped on foot told a repeat before the bit too.
`BrkHeader.pad` is `BRK_LIST_PARTIAL` (1) in a list that carries only what changed: such a list never puts an unlisted object back. A guest
that does not know it puts one back 1.5 s after the last list that named it: the full list comes every `COOP_BRK_MS` (500 ms) for that.
The script's car events (`CUT_CAR_FLAG`, `CUT_CAR_HEALTH`, `CUT_CAR_PROOFS`) carry the host's car handle in `id2`; the guest skips one that
names another car than its own. 0 (an older host) names none.

## The vitals and name blocks
Block 3 (`COOP_BLOCK_VITALS`, `BlockVitals`, 8 bytes) behind feature bit 16 (`COOP_FEAT_VITALS`): the sender's player's health and
armour with their tops, for the tag over its head (`coop_tag.cpp`). It goes in the state packets of the 200 ms after a change and
every 500 ms otherwise. Block 4 (`COOP_BLOCK_NAME`, 16 bytes, zeros after the name) behind feature bit 32 (`COOP_FEAT_NAME`): the name
the sender chose, every 2 s; the receiver keeps only the characters its font draws (`CoopTagName`). Without them the tag shows PLAYER 1
or 2 and the weapon.

## The chat
`EV_CHAT` (optional event 65, `EvChat`, 28 bytes) behind feature bit 64 (`COOP_FEAT_CHAT`): 24 characters (Windows-1252) of a chat line of
up to 120, with the author's player number, the author's count of lines, which part it is and the line's whole length. The parts go in
order and the line shows once the last is here (`coop_chat.cpp`). The receiver drops control characters and `~`, takes 5 lines a second at
most, and the host takes a guest's line as that guest's whatever number it carries. An older build has no chat, and its player is told so.

## A vehicle a mod made in the guest's game
`EV_GUEST_CAR` (optional event 66, `EvGuestCar`, 28 bytes) behind feature bit 512 (`COOP_FEAT_GUEST_CAR`): the guest names its vehicle (its
own handle, model, place, heading, colours, extras), the host makes the real one and sends the same back with its handle, -1 when it could
not (`coop_guestcar.cpp`). The guest asks for one at a time. The host refuses a model that is no car, bike or boat of its own, a place off
the map, a 17th vehicle while 16 it made for that guest still exist, and any when its vehicle pool is nearly full. Without the bit such a
vehicle stays the guest's alone.

## An object or a ped a mod made in the guest's game
Three optional events behind feature bit 1024 (`COOP_FEAT_GUEST_SPAWN`), all in `coop_guestspawn.cpp`. `EV_GUEST_OBJ` (67, `EvGuestObj`, 28
bytes): the guest names an object (its own handle, model, place, rotation), the host makes a real, unmoving one and sends the same back with
its handle, -1 when it could not; with that handle in it the guest's event is a new pose, at most 10 a second and only when it moved.
`EV_GUEST_PED` (68, `EvGuestPed`, 28 bytes): the same for a ped on foot, with its heading, health, weapon and ped type; the guest owns the
host's ped from the start, so it has no poses of its own. `EV_GUEST_GONE` (69, `EvGuestGone`): the guest's was removed, the host's goes too.
The guest asks for one object and one ped at a time. The host refuses a model that is no plain object (or no ped),
a place off the map, a 65th object or a 17th ped while those it made for that guest still exist, and any when its pool is
nearly full. A pose or a removal counts only for what it made for that guest. The objects go when the guest leaves. Without the bit both
stay the guest's alone.

## The guest's blow on a car
`EV_CAR_BLOW` (optional event 70, `EvCarBlow`, 28 bytes) behind feature bit 2048 (`COOP_FEAT_CAR_BLOW`): the guest's fist or melee weapon
struck its copy of a host car. It names the car, the weapon, the engine's impulse and the part struck, and the place and the surface's
direction in the car's own axes. The host gives its real car the same blow as the guest's (`ApplyCarBlow`, `coop_world.cpp`), and the dents,
doors and health come back with the car's state. The host refuses a weapon that is no melee weapon and an impulse out of range. Without the
bit the blow costs health only, as before. III sends none: its blows never damage a car.

## The revive block
Block 6 (`COOP_BLOCK_REVIVE`, `BlockRevive`, 4 bytes) behind feature bit 256 (`COOP_FEAT_REVIVE`), beside the state packet's `REV_*` bits: the
player number the sender gives CPR to, a count of revives (a guest's: those it completed; the host's: those done on this guest, by anyone)
and flags the host tells a guest: a mission or side job of its own runs, somebody gives it CPR, nobody is left standing (`coop_revive.cpp`).
A guest without it revives only the host, and `REV_ACTIVE` holds outside missions for it too.

## Bye
`bye` (`COOP_BYE_MAGIC`, `ByeHeader`: the head alone) goes 3 times, unreliable, when the player disconnects, loads or starts a game,
or quits (`SendBye`, an `atexit` for the quit). The other side drops the link that frame as on a timeout (rejoin or rehost as then)
instead of after `COOP_TIMEOUT_MS` (5 s) of silence; with all three lost, the timeout still ends it. It is a typed packet, read like
the lists only from a linked peer of the same protocol; an older build counts its magic as unknown.

## Wire limit
Every datagram is kept within `WireLimit()`: 1200 bytes by default (`COOP_WIRE_LIMIT`), the plugin ini's `[net] mtu=` sets it, never below
576 (`COOP_WIRE_LIMIT_MIN`); the start logs it. `COOP_MAX_PACKET` (1472) stays the buffers' size. Senders cut by the packed size (`PackedLength`,
`WireFitCount`): the state packet sends fewer events (the rest go next) and leaves its blocks out only when even that is over; the lists send
fewer entries a packet and more packets, nothing on the wire changed. The misc parts and the edit list are snapshots without part fields:
under a limit they do not fit they are still dropped whole (at 576 the garages part, `garage` fails). `COOP_SIMMTU=<n>` (test) drops every
datagram over n; `COOP_NETSTATS` lists the largest datagram per type sent, built (unpacked) and the count over the limit.

Largest packed datagram per type, full VC suite: npc 1094,
misc 981, world 781, text 738, own 736, state 577, pick 451, cut 444, fx 420, dmg 298, brk 280, task 151, edit 76.

## Bytes per second (VC, COOP_NETSTATS=1, mean over linked seconds; before and after the wire limit)
| scenario | host total | host state | guest |
|---|---|---|---|
| player_lines | 31738 -> 31941 | 13617 -> 13927 | 13795 -> 13758 |
| ride_guest_drives | 30878 -> 27826 | 14859 -> 12747 | 12257 -> 14090 |
| drive_predict | 27578 -> 27441 | 14173 -> 14086 | 14093 -> 14609 |

The differences are run-to-run (packets per second vary with frame rate): at 1200 no list but the logs needed a second packet in these runs.

## Tests
- `tools/nettest.sh` (`tools/nettest/wire.cpp`): handshake both ways (same, older but spoken, too old, too new with a compatible
  minimum, too new, wrong game), head and handshake reads at every short length, player id by role, blocks (unknown skipped, truncated
  and oversized refused whole, 20000 random byte runs never read past), `CoopBlockCopy`, `CoopStateSize`.
- Test switches (`shared/cooptest_net.cpp`, `TestEnv`): `COOP_WIREPROTO=<d>[,<dmin>]` advertises `COOP_PROTOCOL+d` from
  `COOP_PROTOCOL+dmin`; `COOP_WIREFEATURES=<mask>` ANDs the features. `COOP_SAYLINE_SAMPLE=<n>` reports a said line directly (a
  silent test game's audio reports none).
- VC scenarios: `wire_player_line` (the block both ways), `wire_older_features` (a newer guest without the feature links, talks the
  host's protocol, no line crosses), `wire_too_old` (refused with the protocol line, nothing links).
