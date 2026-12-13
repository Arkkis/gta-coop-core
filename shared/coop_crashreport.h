#pragma once
// The crash report a player may send to the developer (docs/CRASHREPORTS.md): how a session ended, judged from its log and the process's
// exit code, and the report text made from that log with everything that could name the player or their machine taken out. No engine
// name and no system call here: src/crashwatch.cpp (Windows) reads the log, shows the report and sends it; tools/nettest/crashreport.cpp
// tests every rule.
#include <stdint.h>
#include <string>

// The first line of every report: the receiving server (server/crashd.py) refuses a body that does not start with it.
#define COOP_CRASH_REPORT_HEAD "coop crash report 1"

// How a session ended. Only CRASH and FROZEN are reported: a kill from the task manager or a closed console is the player's own.
enum {
	CRASHEND_CLEAN,	// a normal exit, or one that says nothing went wrong
	CRASHEND_CRASH,	// a CRASH line in the log, or an exit code of an exception (a failed stack check or heap corruption writes no line)
	CRASHEND_FROZEN,	// the hang watch's last word was HANG and it never said "HANG over"
	CRASHEND_KILLED	// no exit line and nothing else: killed, or power lost; not reported
};
// haveExitCode: the watcher saw the process end (exitCode is its code); without it (the log of a session no watcher saw) only the log speaks
int CoopCrashJudge(const char *log, bool haveExitCode, uint32_t exitCode);
// the log already holds the watcher's "crash report:" line: the next start does not ask again
bool CoopCrashAsked(const char *log);
#define COOP_CRASH_ASKED_LINE "[COOP] crash report:"

// What the scrub takes out besides the shapes it knows (paths, addresses, host names, mail addresses): this machine's own names (the
// Windows user, the computer) and its own IPv4 addresses (network order), which also hide as a hex word in a stack dump.
struct CoopCrashScrub {
	const char *words[8];	// replaced wherever they stand, any case; shorter than 3 letters: left (it would eat ordinary words)
	int numWords;
	uint32_t ips[16];
	int numIps;
};
// one line, in place
void CoopCrashScrubLine(std::string &line, const CoopCrashScrub &scrub);
// the whole report: its head, how it ended, the game and plugin lines, the other mods by file name, every CRASH and HANG line and the
// log (its last lines when it is too long), each scrubbed (the IPv4 addresses anywhere in the log are added to the scrub's own first).
// system: one line on the OS, made by the caller. At most COOP_CRASH_REPORT_MAX bytes.
#define COOP_CRASH_REPORT_MAX (240 * 1024)	// the server takes 256 KB
std::string CoopCrashReportMake(const char *log, int end, bool haveExitCode, uint32_t exitCode, const char *system,
	const CoopCrashScrub &scrub);
// the player's own note, scrubbed the same way, after the report
void CoopCrashReportAddNote(std::string &report, const char *note, const CoopCrashScrub &scrub);

// A bug report: a player pressed REPORT BUG (pause CO-OP page) and both games of the link send one under the same id. The same scrub;
// no end or exit code, the note first, then the crash and hang lines and the whole log (its last lines past COOP_BUG_REPORT_MAX).
// side: host, guest or alone.
#define COOP_BUG_REPORT_HEAD "coop bug report 1"
#define COOP_BUG_REPORT_MAX (1000 * 1024)	// the server takes 1 MB of a bug report
std::string CoopBugReportMake(const char *log, const char *id, const char *side, const char *system, const char *note,
	const CoopCrashScrub &scrub);
