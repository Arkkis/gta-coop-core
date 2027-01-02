# Crash reports

How a crash gets from a player to the developer.

## On the player's side (`src/crashwatch.cpp`)
- At load, in an exe it is for (docs/COOPOFF.md), the plugin starts a watcher: `rundll32 coop<game>.asi,CoopCrashWatch wait <pid> <log>`, a process of its own. It catches every
  way the game can end (a crash in any code, a freeze the watchdog logs, a kill), since it only waits for the game to exit and reads the
  exit code and the log. A crash that took the watcher with it is caught at the next start (`prev`: the rotated log, unless it already holds
  a `[COOP] crash report:` line).
- The report (`shared/coop_crashreport.cpp`, unit tests `tools/nettest/crashreport.cpp`): the ending, exit code, Windows/Wine version,
  game, plugin version, other mods' file names, the crash and freeze lines, the whole log (its last lines when it is over about 230 KB). Taken out before it is shown: user and
  computer names, user folders, every path, IPv4 addresses (also as hex words), mail addresses and URLs, and stack words that are ASCII text.
  No minidump, no save, no player names (the log never holds them), no session key.
- A `[COOP] CRASH over at <address>` line: the crash logged at that address, in no module, was caught by whoever raised it (Windows does so inside
  `DirectDrawCreateEx` as Vice City starts a game), since the main loop turned again. It is no crash: no window, and the report keeps its
  lines in the log instead of among the crash lines.
- The last `[COOP] CRASH` line is `last text in|after <function> from <place>, <n> characters: "..."` (`src/textguard.cpp`, GTA III and Vice
  City): the text the game's font had last, its first 80 characters; `in` means the crash came while the font worked on it. Of a text co-op
  draws itself (chat, name tags, the status panel, the menu's name row) only the length is there, as in the `[COOP] text guard:` lines.
- The player sees the report word for word, can add a note, and presses Send or Don't send. A copy is left beside the log as
  `coop-crash-report.txt`. The answer is appended to the log. If co-op was off in that game, the window says why (docs/COOPOFF.md).
- `coop<game>.ini`: `[crash] report=ask|off`, `url=` (the default is `COOP_CRASH_URL` at build time, `https://crash.arkkis.com/v1/report` for every game; empty: no Send button).
  A debug build watches only with `COOP_CRASHREPORT=1` (`send` or `no` answers by itself; `rundll32 <asi>,CoopCrashWatch show <log>` shows a log's report).

## Bug reports (`shared/coop_bugreport.cpp`)
- REPORT BUG on the CO-OP page (main and pause menus, either player) opens the crash handler's window beside the game
  (`CoopBugReportOpen`: the watcher's rundll32 in `bug <id> <side> <joins> <pid> <log>` mode): the report word for word, a box for what
  went wrong, Send / Don't send. Nothing is typed in the game, which runs on behind it (a fullscreen game goes to the taskbar and is
  brought back when the window closes). The window never writes the live log: its last word goes to `coop-bug-said.txt`, which the game
  reads, logs as `[COOP] bug report <id> (<side>, window): sent|not sent: ...` and deletes; its exit code says sent, not sent or closed.
  Only `[crash] report=ask` (the default) opens it; otherwise, or when it cannot start, the report goes at once without a note. The report (`CoopBugReportMake`) starts `coop bug report 1`, then `bug: <id>`
  (16 hex digits, random), `side: host|guest|alone`, the same system, game, plugin and mods lines, the note, the crash and hang lines and
  the whole log, scrubbed like a crash report, up to about 1 MB (its last lines past that).
- While linked, the id goes to the other game as `EV_BUG_REPORT` (`docs/WIRE.md`) and that game sends its own log under it, so both
  land in one folder. The other game's log (and a test's note, `COOP_REPORTBUG`) is sent in a thread of the watcher's code (`CoopBugReportStart`,
  `src/crashwatch.cpp`), no window; the result is logged
  `[COOP] bug report <id> (<side>, <bytes> bytes): sent|not sent: ...` and said on screen.
- `[crash] report=off` turns REPORT BUG off too. A test build sends only with `COOP_CRASHREPORT` set; `COOP_CRASHURL` points it at a
  local `crashd.py` (scenario `report_bug`).

## The server (`server/crashd.py`, Python 3 standard library)
- `crashd.py serve --port 8740 --dir /var/lib/crashd`: `POST /v1/report`, plain text up to 256 KB starting `coop crash report 1`,
  stored as `<dir>/<game>/YYYY-MM-DD/HHMMSS-<sha8>.txt` (`iii`, `vc`, `sa`, `cod2`, `racer` from the report's `game:` line), answered `ok <id>`. 30 reports an hour per sender (kept in memory under a salted hash);
  the sender's address and headers are never written anywhere. `GET /v1/health` answers `ok`.
- When the reports hold `--max-mb` (2000) or `--max-files` (2000) together, new ones get 507 until somebody deletes old ones: the server never does. From 80 % on, `/view` and the server's output say so. One sender may hold 8 waiting
  signal GETs, all together 200 (429 or 503 beyond), and a connection that says nothing for 30 s is closed. Uploads go to the disk piece by
  piece (4 at a time per sender, 2 minutes each), at most 300 connections are open, and one bug report takes 16 logs: it all has to fit the
  container's 64 MB.
- It binds to 127.0.0.1: put it behind a TLS proxy, for example Caddy: `crash.arkkis.com { reverse_proxy 127.0.0.1:8740 }` (Caddy gets the certificate itself once the name's DNS A record points at the host).
- `crashd.py top --dir /var/lib/crashd --days 30`: the reports grouped by game, crash address and plugin version, most first.
- `GET /view` (`server/crashview.py`, kept next to `crashd.py`): the developer's pages, read only. A list of all crash and bug reports with search,
  game and status, and a page for each with its fields, note, crash lines, whole log, crashes at the same place and a download. The status comes from `<dir>/status.jsonl`.
  It needs `serve --password-file FILE`; `crashd.py password --password-file FILE` asks for the password and writes its salted hash, which counts at once.
  Without the option or the file `/view` is a 404. A login lasts 7 days, until a restart or a new password; 20 tries an hour per sender. Keep FILE outside `<dir>`.
- Bug reports (`coop bug report 1`, up to 1000 KB, the same rate limit) go to `<dir>/bugs/<id>/<game>-<side>.txt` (a repeat gets `-2`,
  `-3`); a body without a valid `bug:` and `side:` line is refused. `crashd.py bugs --dir /var/lib/crashd --days 30` lists them: id,
  time, files and the note's first line.
