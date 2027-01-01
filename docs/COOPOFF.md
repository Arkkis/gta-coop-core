# Co-op is off

How a player learns that the plugin placed no hooks, as there is no CO-OP menu then (`src/coopoff.cpp`).

- The reasons: an exe the plugin is not for (the Steam one, another version, or one it does not know), or another mod's patches in the way of
  the core feature (`patch::CoreFailed`; the mod is named when `patch::Changer` knows it). The Steam exe starts in Steam's wrapper, a section
  named `.bind`; `ExeBuild` in `src/main.cpp` knows it by that.
- The log gets `[COOP] why co-op is off: <why>`. The crash window (docs/CRASHREPORTS.md) reads that line and says it too, since another mod can
  crash the game before its first window. So the crash watcher is started whatever the exe.
- The window opens just before the game's first one (`src/firstwindow.cpp`: the exe's import of `CreateWindowExA`), after an offered update, which
  may know the exe. Never from `DllMain`. If the import cannot be hooked the log says so and nothing is shown.
- "Don't show again" writes `[off] <reason>-<exe build>=` to `coop<game>.ini`, so another problem still shows. The section goes when co-op starts
  properly.
- The game's texts and links are in its `gameInfo` (`build` to `otherDll` in `src/game.h`; all may be nil).
- A debug build shows it only with `COOP_OFF` set: `1` opens the window, `page`, `no`, `hide` answer by themselves. `COOP_EXEBUILD=0..3` plays the exe
  as unknown, 1.0, 1.1 or Steam; `COOP_PATCHOFF=core` plays the other mod.
