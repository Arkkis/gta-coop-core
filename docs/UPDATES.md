# Updates

How a player gets the newest release without looking for it.

## On the player's side (`src/update.cpp`)
- At load, in an exe it is for (docs/COOPOFF.md), the plugin asks GitHub for the repo's releases on a thread of its own: `https://api.github.com/repos/<REPO>/releases?per_page=30`
  (`REPO=` in the game's `game.env`, built in as `COOP_UPDATE_REPO`; none: no check). `shared/coop_update.cpp` (unit tests
  `tools/nettest/update.cpp`) picks the newest release above the running version by semver: drafts never, prereleases only on the dev channel.
- The plugin hooks the exe's import of `CreateWindowExA` (`src/firstwindow.cpp`): the game's first window waits for the check (at most 6 s; offline, the game starts
  at most that much later) and the player is asked before the window opens. The window shows the version and the release notes, with
  Install, Not now and Skip this version (written to the ini). A release without the plugin file or `SHA256SUMS` offers its download page instead.
- Install: `SHA256SUMS` and `<plugin>.asi` are downloaded from the release's assets; the file's SHA-256 must match its line and it must be a
  32-bit DLL, or nothing changes. The running plugin is renamed `<plugin>.asi.old` (a loaded DLL can be renamed, not overwritten), the new
  one takes its name (rolled back if that fails), and the game starts again with `COOP_UPDATED=<version>`: that start does not check, and
  waits for the old game to end. `<plugin>.asi.old` is deleted at every start. Log lines start `[COOP] update:`.
- `coop<game>.ini`: `[update] check=ask|off`, `channel=stable|dev` (default: dev when the running version is a prerelease), `skip=<version>`,
  `url=` (another list of releases, same JSON as GitHub's).
  A debug build checks only with `COOP_UPDATE` set: `1` asks, `install`, `no`, `skip` answer by themselves; `COOP_UPDATE_URL` sets the list.

## The releases (`.github/workflows/build.yml` of the game repo)
- Every release, stable or `-dev.<run>` prerelease, carries the zip, the bare `<plugin>.asi` and `SHA256SUMS` (`sha256sum` lines of both).
  III's one zip holds two plugins, one per exe; both are there bare too, and each updates itself only.
- A dev build is built as `<VERSION>-dev.<run>` (`COOP_VERSION_SUFFIX`, read by `tools/asi-build.sh`), the tag it goes out under, so a
  player on a dev build is offered the next one.
- The repo's releases must be public: the plugin asks GitHub without a token, and a private repo's releases answer 404.
