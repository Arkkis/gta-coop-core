# Extras as their own plugins (slice E, 2026-12-08)

An extra (something single-player lacks: autosave, skins, flare runs, ...) is another ASI plugin beside the co-op one. It registers
with co-op through one C header, `shared/coop_plugin.h`, which is the whole interface: plain C, `__cdecl`, fixed-width ints, no engine
type, no C++ across the line, so an extra may be built by another compiler. Everything runs on the game's main thread; nothing on the
per-frame path allocates. Vice City is the judged game; the III plugin carries the same code and export.

## Finding co-op
- The extra exports `void __cdecl CoopPluginInit(CoopPluginApiFn api)`. Co-op calls it once at the top of its first frame
  (`CCoop::Process` -> `CoopPluginsStart` -> `PluginScan` in `src/plugins.cpp`: every module of the process but co-op that exports the
  name), when every ASI is loaded: **load order does not matter** (the ASI loader loads `coopsample.asi` before `coopvc.asi`).
- `api(COOP_PLUGIN_INTERFACE)` returns the table (`CoopApi`). The same function is co-op's only export, `CoopPluginApi`, for an extra
  that looks for co-op itself (`GetProcAddress` on `coopvc.asi`/`coop3.asi`); never from its `DllMain`.
- Versions: the extra states the interface it was built for twice (the `api` call and `CoopPluginDesc.interfaceVersion`). A newer one
  than co-op serves is refused, logged (`plugin interface N asked: ... the extra is refused`, `plugin X refused (interface N): built for
  a newer interface ...`). A newer co-op serves older extras: it reads their `CoopPluginDesc` as far as its `size` goes, the rest 0.
  `CoopApi.size` tells an extra how much of the table this co-op has.

## Registration (`CoopApi.registerPlugin(&desc)`, returns the id or -1)
`CoopPluginDesc`: name (1-23 of letters, digits, `_-.`), interface version, size, and what it wants:
- `featureBit` 16-31: advertised in the handshake (docs/WIRE.md), so each side knows whether the other has the extra. Needed by a
  block or events. `CoopApi.peerHasMe(id)`: linked and the other player advertises the same bit.
- `blockTag` 128-255 with `fillBlock`/`applyBlock`: its block in the state packet. `fillBlock(out, cap)` is called for each state
  packet sent (after `COOP_POINT_BEFORE_SEND`, at most once a frame, `COOP_SEND_MS`) while both sides have the bit; at most
  `COOP_PLUGIN_BLOCK_MAX` (64) bytes; 0 sends none. `applyBlock(data, len)` gets each one received (1-64 bytes; several or none a frame).
- `eventFirst`/`eventCount` (kinds 128-255) with `applyEvent`: its events on the reliable channel. `CoopApi.sendEvent(id, kind,
  data, len)` (0-28 bytes, `COOP_PLUGIN_EVENT_MAX`) queues one while linked with a player who has the extra; it arrives once, in order;
  `applyEvent(kind, data, 28)` gets the full payload, zero past what was sent.
- `frame(point)` at three points of the co-op frame, every frame, linked or not:
  - `COOP_POINT_AFTER_RECEIVE`: end of `CCoop::Process`, before the world step. This frame's packets, blocks and events are in, co-op
    has run its linked frame and placed nothing yet. The place to act on what the other side sent and to change the local world.
  - `COOP_POINT_POST_WORLD`: start of `CCoop::PostWorld`, right after the world step, before co-op places the avatar and the cars from the
    other side's state. A pose set here holds through the render (noclip).
  - `COOP_POINT_BEFORE_SEND`: after co-op's placing, just before the state packet is built. Last chance to change what goes out.
- `link(event)`: `COOP_LINK_ROLE` (hosting or joining began; `role()` says which), `COOP_LINK_UP`, `COOP_LINK_LOST`,
  `COOP_LINK_ROLE_NONE` (hosting or joining stopped before a link). Delivered at `COOP_POINT_AFTER_RECEIVE` of the frame it happened.
- Queries: `role()` (none, host, guest), `linked()`, `localPed()` and `otherPed()` (script handles, `CPools::GetPedRef`; -1: none; the
  other player's is its avatar here), `nowMs()` (co-op's wall clock: runs in menus and cutscenes, never 0), `log(id, text)` (one line
  `[name] text` in co-op's log).
- The avatar's model: `avatarModel(id, name)` dresses the other player's avatar here in the ped model `name` (a special model in the
  game's image, found as a mission's outfit is) in place of the outfit the other player's packets name; `NULL` or `""` gives it back.
  1: taken; 0 (logged): no such model here, or not a model name. Co-op keeps it until it is set again (a lost link does not clear it).
  Added within interface 1, so an older co-op's table ends before it: use it only when `size` reaches past it.

Refused, logged as `[COOP] plugin <name> refused (interface N): <why>`: a newer interface, a bad name or one taken, a bit, tag or kind
outside its range or another extra's, a block or events without a feature bit or their callbacks, more than `COOP_PLUGINS_MAX` (8), and
**any registration while a link is up or being made** (hosting, joining, linked): register in `CoopPluginInit`. Taken:
`[COOP] plugin <name> registered as <id> (interface N; feature bit B, block tag T, event kinds A..Z)`.

## Safety
- Every call into an extra goes through a wrapper in `shared/coop_plugins.cpp`: a block is filled into the wrapper's own 64-byte
  buffer and a returned length over the room given (or negative) sends nothing (`plugin X: its block of N bytes refused`); a block or
  event reaches the extra only when the other player advertises its bit, with the length checked and the kind in its range; a send of a
  kind not its own, a bad length or to a player without it is refused (`plugin X: event of kind K not sent: <why>`, at most every 10 s).
- The core's wire tables keep their checks (docs/WIRE.md): a malformed block run is dropped whole before any extra sees it.
- An extra whose peer lacks it gets no block, no event and `peerHasMe` 0; co-op logs it once a link (`plugin X: the other player lacks
  it: nothing of it crosses the link`, or `... has it too`).

## What an extra may not do
- Patch a site co-op patched, or cut a hook in: hook the way co-op does (`core/src/patch.h`: chain a call site another mod took, detour
  an entry keeping the trampoline). Co-op's `patch::Audit` logs any of its sites changed after it (`was changed after us by`). An extra that
  needs something only co-op's hooks see asks for it as an addition to this interface (a frame point, a query), never by patching.
- Keep state in co-op: its state is its own; co-op keeps only its registration.
- Call co-op from another thread, or from its `DllMain`.

## Mods check
An extra is a module in the game's folder, so it is in the mod list both games compare after the link (`GameMods`, `ApplyMods`): an
extra on one side only shows the existing warning on both screens ("CO-OP WARNING: THE TWO GAMES RUN DIFFERENT MODS OR MOD SETTINGS. ...
ONLY THIS GAME: coopsample.asi.") and the log line `mods: differ from the other game's: only here [...]`. Nothing is refused: the pair links
and plays, and the extra gets no data from the other side.

## Ranges handed out
Each extra takes fixed values from the reserved ranges (both sides must agree on them, so they are not given out at run time). This
table is where they are handed out; first come, never reused.

| extra | feature bit | block tag | event kinds |
|---|---|---|---|
| sample (`sample/coopsample.c`, test only) | 31 | 255 | 255 |
| Completionist, the 100% checklist (`Arkkis/completionist`: `completionist-iii`, `completionist-vc`) | 16 | 128 | none |
| Player Select, player models (`Arkkis/playerselect`: `playerselect-iii`, `playerselect-vc`) | 17 | none | 128 |
| Music track, the driver's internet station for the passenger (`Arkkis/gta-music-track`: `musictrack`) | 18 | 129 | none |

## What each extra needs (the COOP_EXTRAS code before it left the shared files)
| extra | uses | still missing |
|---|---|---|
| autosave after a mission | a frame point (the extra watches `CStats::MissionsPassed` itself, as the plugin's `MissionPassedWatch`), `role()` (the host saves) | nothing |
| rear-mirror key | `COOP_POINT_POST_WORLD` (the pose after the world step), its own keys | nothing (local only) |
| package and stunt hints | a block or event (host -> guest: the areas), `role()` | a draw point: the hint areas are drawn on the radar, inside a draw co-op's plugin already hooks |
| skins / player models | `localPed()`, `otherPed()`, an event (the skin's name, <= 28 bytes) `avatarModel()` | none (standard ped models only: the original exe has no skinned player models) |
| partner in cutscenes | `otherPed()`, `role()` | a cutscene notification and a way to add a body to the guest's replayed cutscene: co-op's cutscene replay patches the cutscene manager's sites |
| Dodo flare runs | a block (spots, flares, the plane's path) and events (a purchase), frame points, both peds | a charge on the shared wallet, keeping its plane out of the host's mirror list (each game flies its own), a draw point (radar marks, the spots' pickups) |

## Tests
- `tools/nettest.sh` (`tools/nettest/plugins.cpp`): the interface version, every refusal, block bounds both ways, events (kinds, lengths,
  28 bytes in), `peerHasMe`, link events and frame points, against stand-ins of co-op.
- Vice City scenarios (`tools/scenarios.sh` of the VC repo, `_plugin_sample`): `plugin_sample_both` (block and event cross both ways,
  each side has the other), `plugin_sample_host`, `plugin_sample_guest` (one side only: they link and play, the extra gets nothing, its
  send is refused, the mod warning names it). The sample is built by `core/tools/asi-build.sh sample` into `<BUILD>/coopsample.asi`
  from `sample/coopsample.c` against a directory holding `coop_plugin.h` alone; per-side extras ride `ASI_HEXTRA`/`ASI_GEXTRA`
  (`asi-pair.sh`). Its switches (plain `getenv`, it is a test artifact): `COOPSAMPLE_EVENT=<ms>` (one event that long after the link),
  `COOPSAMPLE_INTERFACE=<n>` (registers as built for interface n).
