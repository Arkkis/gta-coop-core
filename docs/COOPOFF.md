# Co-op is off

How a player learns that the plugin placed no hooks, as there is no CO-OP menu then (`src/coopoff.cpp`).

## An exe the plugin is not for
- The Steam one, another version, or one it does not know. `DllMain` looks at the exe before anything else, and then nothing of ours runs: no
  patches, handlers, crash watcher, crash report, update check, network or log of the session. A crash of such a game is not reported.
- What is left (`CoopOffWrongExe`): one line added to `coop-asi.log` (version, exe, reason; the last session's lines stay), and the window. The
  window needs the exe's import of `CreateWindowExA` and a thread that ends at once; the import is given back when the window opens. The plugin then
  stays loaded and idle, since the ASI loader keeps its handle and another mod may have hooked the same import over ours.
- Nothing to show ("Don't show again"): `DllMain` answers FALSE and the loader unloads the plugin.
- A game with a plugin per exe (III: `coop3.asi` and `coop3-1.1.asi`, one zip, `ALSO=` in `game.env`): the one that is not for this exe unloads
  itself the same way, without a line, when the other one lies beside it. With an exe neither is for, the 1.0 one speaks. If the one for this exe is missing,
  the window names the zip that has it.
- The Steam exe starts in Steam's wrapper, a section named `.bind`; `ExeBuild` in `src/main.cpp` knows it by that.

## Another mod in the way
- Its patches are where the core feature goes (`patch::CoreFailed`; the mod is named when `patch::Changer` knows it). The exe is right, so the log, the
  crash watcher and the update check run as always.
- The log gets `[COOP] why co-op is off: <why>`. The crash window (docs/CRASHREPORTS.md) reads that line and says it too, since another mod can
  crash the game before its first window.

## The window
- The window opens just before the game's first one (`src/firstwindow.cpp`: the exe's import of `CreateWindowExA`), after an offered update.
  Never from `DllMain`. If the import cannot be hooked the log says so and nothing is shown.
- "Don't show again" writes `[off] <reason>-<exe build>=` to `coop<game>.ini`, so another problem still shows. The section goes when co-op starts
  properly.
- The game's texts and links are in its `gameInfo` (`build` to `otherDll` in `src/game.h`; all may be nil).
- A debug build shows it only with `COOP_OFF` set: `1` opens the window, `page`, `no`, `hide` answer by themselves. `COOP_EXEBUILD=0..3` plays the exe
  as unknown, 1.0, 1.1 or Steam; `COOP_PATCHOFF=core` plays the other mod.
