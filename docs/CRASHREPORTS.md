# Crash reports

How a crash gets from a player to the developer.

## On the player's side (`src/crashwatch.cpp`)
- At load, the plugin starts a watcher: `rundll32 coop<game>.asi,CoopCrashWatch wait <pid> <log>`, a process of its own. It catches every
  way the game can end (a crash in any code, a freeze the watchdog logs, a kill), since it only waits for the game to exit and reads the
  exit code and the log. A crash that took the watcher with it is caught at the next start (`prev`: the rotated log, unless it already holds
  a `[COOP] crash report:` line).
- The report (`shared/coop_crashreport.cpp`, unit tests `tools/nettest/crashreport.cpp`): the ending, exit code, Windows/Wine version,
  game, plugin version, other mods' file names, the crash and freeze lines, the whole log (its last lines when it is over about 230 KB). Taken out before it is shown: user and
  computer names, user folders, every path, IPv4 addresses (also as hex words), mail addresses and URLs, and stack words that are ASCII text.
  No minidump, no save, no player names (the log never holds them), no session key.
- The player sees the report word for word, can add a note, and presses Send or Don't send. A copy is left beside the log as
  `coop-crash-report.txt`. The answer is appended to the log.
- `coop<game>.ini`: `[crash] report=ask|off`, `url=` (the default is `COOP_CRASH_URL` at build time, `https://crash.arkkis.com/v1/report` for every game; empty: no Send button).
  A debug build watches only with `COOP_CRASHREPORT=1` (`send` or `no` answers by itself; `rundll32 <asi>,CoopCrashWatch show <log>` shows a log's report).

## The server (`server/crashd.py`, Python 3 standard library)
- `crashd.py serve --port 8740 --dir /var/lib/crashd`: `POST /v1/report`, plain text up to 256 KB starting `coop crash report 1`,
  stored as `<dir>/<game>/YYYY-MM-DD/HHMMSS-<sha8>.txt` (`iii`, `vc`, `sa` from the report's `game:` line), answered `ok <id>`. 30 reports an hour per sender (kept in memory under a salted hash);
  the sender's address and headers are never written anywhere. `GET /v1/health` answers `ok`.
- It binds to 127.0.0.1: put it behind a TLS proxy, for example Caddy: `crash.arkkis.com { reverse_proxy 127.0.0.1:8740 }` (Caddy gets the certificate itself once the name's DNS A record points at the host).
- `crashd.py top --dir /var/lib/crashd --days 30`: the reports grouped by game, crash address and plugin version, most first.
