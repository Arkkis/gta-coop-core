// tools/nettest: the crash report (shared/coop_crashreport.cpp, docs/CRASHREPORTS.md): how a session ended, the scrub that keeps the
// player's names, paths and addresses out of a report, and the report's layout.
#include <string.h>
#include <string>
#include "../../shared/coop_crashreport.h"
#include "nettest.h"

static CoopCrashScrub
Machine(void)
{
	CoopCrashScrub s = {};
	s.words[s.numWords++] = "Joni";
	s.words[s.numWords++] = "DESKTOP-7QK2";
	s.words[s.numWords++] = "ab";	// too short to scrub: it would eat ordinary words
	s.ips[s.numIps++] = 192u | 168u << 8 | 1u << 16 | 23u << 24;	// 192.168.1.23 in network order
	return s;
}

static std::string
Scrubbed(const char *line)
{
	std::string s = line;
	CoopCrashScrubLine(s, Machine());
	return s;
}

#define SAME(in, want) do { std::string got = Scrubbed(in); CHECK(got == (want), "scrub \"%s\": \"%s\", want \"%s\"", in, got.c_str(), want); } while(0)

static bool
TestScrubPaths(void)
{
	SAME("[COOP] module: C:\\Users\\Joni\\Games\\Vice City\\scripts\\coopvc.asi", "[COOP] module: <path>\\coopvc.asi");
	SAME("[COOP] module: Z:\\home\\joni\\Games\\Program Files (x86)\\Rockstar Games\\gta-vc.exe", "[COOP] module: <path>\\gta-vc.exe");
	SAME("minidump logs/coop-crash-20261204-233226.dmp written", "minidump logs/coop-crash-20261204-233226.dmp written");
	SAME("opened \"D:/Steam/steamapps/common/x.ini\" ok", "opened \"<path>/x.ini\" ok");
	SAME("share \\\\NAS\\games\\vc\\gta-vc.exe", "share <path>\\gta-vc.exe");
	SAME("wine /home/joni/.wine/drive_c/x.dll loaded", "wine <path>/x.dll loaded");
	SAME("speed 1/2 of 3", "speed 1/2 of 3");
	return true;
}

static bool
TestScrubAddresses(void)
{
	SAME("[COOP] joining 83.12.4.200:5555", "[COOP] joining <address>");
	SAME("[COOP] joining myfriend.dyndns.org (resolving)", "[COOP] joining <address> (resolving)");
	SAME("[COOP] joining again in 2 s", "[COOP] joining again in 2 s");
	SAME("[COOP] peer 10.0.0.7:7777 silent", "[COOP] peer <ip>:<port> silent");
	SAME("[COOP] local 10.0.0.7 up", "[COOP] local <ip> up");
	SAME("[COOP] upnp mapped via 192.168.1.1", "[COOP] upnp mapped via <address>");
	SAME("[COOP] address \"games.example.com:5555\" typed", "[COOP] address \"<address>\" typed");
	SAME("[COOP] ipv6 2001:db8::1 and fe80::1:2:3:4", "[COOP] ipv6 <ip6> and <ip6>");
	SAME("[COOP] 14:48:00 frame 1.0.2 build 0.12.0", "[COOP] 14:48:00 frame 1.0.2 build 0.12.0");
	SAME("see https://example.com/u?n=joni and mail joni.x@example.org", "see <url> and mail <mail>");
	return true;
}

static bool
TestScrubMachine(void)
{
	SAME("user JONI on desktop-7qk2 here", "user <name> on <name> here");
	SAME("the ab test about", "the ab test about");
	SAME("[COOP] menu: player name 'Mr. O'Neil'", "[COOP] menu: player name '<name>'");
	SAME("[COOP] menu: player name set (5 characters)", "[COOP] menu: player name set (5 characters)");
	// 192.168.1.23 as a stack word, in either byte order: 0x1701a8c0 (as it lies in memory) and 0xc0a80117
	SAME("[COOP] CRASH raw stack: 1701a8c0 c0a80117 26f9ec", "[COOP] CRASH raw stack: <ip> <ip> 26f9ec");
	// text on the stack ("burr", "oti8") goes; addresses of code and heap stay
	SAME("[COOP] CRASH raw stack: 26f9ec 669c5c 72727562 386f7469 2e9a7cc 0", "[COOP] CRASH raw stack: 26f9ec 669c5c <text> <text> 2e9a7cc 0");
	SAME("[COOP] other 72727562", "[COOP] other 72727562");
	return true;
}

static bool
TestJudge(void)
{
	const char *clean = "[COOP] crash watch on: exception filter\n[COOP] process exits normally\n";
	const char *crash = "[COOP] crash watch on\n[COOP] CRASH c0000005 at 00638341\n";
	const char *frozen = "[COOP] crash watch on\n[COOP] HANG main loop still for 5 s\n";
	const char *message = "[COOP] crash watch on\n[COOP] HANG main loop still for 5 s\n[COOP] process exits normally\n";
	CHECK(CoopCrashJudge(message, true, 0) == CRASHEND_CLEAN, "a normal exit after a message that stood open called frozen");
	const char *thawed = "[COOP] crash watch on\n[COOP] HANG main loop still for 5 s\n[COOP] HANG over after 7 s\n";
	const char *cut = "[COOP] crash watch on\n[COOP] frame\n";
	const char *prevOnly = "[COOP] previous session (coop-asi.prev.log) CRASHED: [COOP] CRASH c0000005 at 004c6ae0\n"
		"[COOP] crash watch on\n[COOP] process exits normally\n";
	CHECK(CoopCrashJudge(clean, true, 0) == CRASHEND_CLEAN, "clean exit");
	CHECK(CoopCrashJudge(prevOnly, true, 0) == CRASHEND_CLEAN, "previous session crash note is not this session's crash (exit 0)");
	CHECK(CoopCrashJudge(prevOnly, false, 0) == CRASHEND_CLEAN, "previous session crash note is not this session's crash (unseen)");
	CHECK(CoopCrashJudge(crash, true, 0) == CRASHEND_CRASH, "a CRASH line");
	CHECK(CoopCrashJudge(cut, true, 0xC0000409) == CRASHEND_CRASH, "a failed stack check writes no line, its code tells");
	CHECK(CoopCrashJudge(cut, true, 0xC000041D) == CRASHEND_CRASH, "a user callback exception code tells crash");
	CHECK(CoopCrashJudge(cut, true, 3) == CRASHEND_CRASH, "abort exit code 3 tells crash");
	CHECK(CoopCrashJudge(cut, true, 1) == CRASHEND_KILLED, "killed");
	CHECK(CoopCrashJudge(cut, true, 0) == CRASHEND_CLEAN, "a menu exit before the exit line: the code says clean");
	CHECK(CoopCrashJudge(frozen, true, 1) == CRASHEND_FROZEN, "frozen, then killed");
	CHECK(CoopCrashJudge(thawed, true, 0) == CRASHEND_CLEAN, "a hang that ended");
	CHECK(CoopCrashJudge(cut, false, 0) == CRASHEND_KILLED, "no code, no exit line");
	CHECK(CoopCrashJudge(clean, false, 0) == CRASHEND_CLEAN, "no code, the exit line");
	// the fault Vice City's start raises and catches itself, with its lines of detail
	std::string start = "[COOP] crash watch on\n[COOP] CRASH c0000005 at 00a123b4 reading 7574f000 eax 6f203c ebx 0, stack: 26f9ec\n"
		"[COOP] CRASH raw stack: 26f9ec 669c5c\n[COOP] CRASH main thread, esp 19fe00 ebp 19ff00, frames: 669c5c\n[COOP] CRASH eax 6f203c: 0 1\n";
	std::string startClean = start + "[COOP] process exits normally\n";
	std::string startThenCrash = start + "[COOP] frame\n[COOP] CRASH c0000005 at 00638341 reading 00000000\n[COOP] CRASH raw stack: 1 2\n";
	CHECK(CoopCrashJudge(start.c_str(), true, 0x12eb) == CRASHEND_KILLED, "the start's own fault is no crash (ended from outside)");
	CHECK(CoopCrashJudge(start.c_str(), true, 0) == CRASHEND_CLEAN, "the start's own fault is no crash (exit 0)");
	CHECK(CoopCrashJudge(startClean.c_str(), false, 0) == CRASHEND_CLEAN, "the start's own fault is no crash (unseen)");
	CHECK(CoopCrashJudge(start.c_str(), true, 0xC0000005) == CRASHEND_CRASH, "the start's own fault, then a crash only the exit code tells");
	CHECK(CoopCrashJudge(startThenCrash.c_str(), true, 0x12eb) == CRASHEND_CRASH, "a real crash after the start's own fault");
	std::string startThenError = start + "[COOP] CRASH nobody caught this: a C++ error\n";
	CHECK(CoopCrashJudge(startThenError.c_str(), true, 1) == CRASHEND_CRASH, "an error nobody caught after the start's own fault");
	CHECK(CoopCrashJudge(startThenCrash.c_str(), false, 0) == CRASHEND_CRASH, "a real crash after the start's own fault (unseen)");
	CHECK(!CoopCrashAsked(crash), "not asked");
	// a jump to nowhere that Windows raised and caught itself as a game started (Vice City 0.26.5): the main loop turned again
	std::string jump = "[COOP] crash watch on\n[COOP] in the menu\n[COOP] CRASH c0000005 at 7f0ebd83 reading 7f0ebd83 eax 45004b, stack: 602018\n"
		"[COOP] CRASH raw stack: 74baa67f\n[COOP] CRASH main thread, esp 1afce8 ebp 1afd1c, frames: 602018\n[COOP] CRASH ebx 74bbc88c: 1\n";
	std::string over = jump + "[COOP] CRASH over at 7f0ebd83: the main loop turns again, somebody caught it\n[COOP] mission 0\n";
	CHECK(CoopCrashJudge(jump.c_str(), true, 0) == CRASHEND_CRASH, "a jump nobody is known to have caught");
	CHECK(CoopCrashJudge(over.c_str(), true, 0) == CRASHEND_CLEAN, "a caught jump is no crash");
	CHECK(CoopCrashJudge(over.c_str(), true, 0xC0000005) == CRASHEND_CRASH, "a caught jump, then a crash only the exit code tells");
	CHECK(CoopCrashJudge((over + jump).c_str(), true, 0) == CRASHEND_CRASH, "the same jump again, not caught");
	std::string overThenCrash = over + "[COOP] CRASH c0000005 at 00638341 reading 00000000\n[COOP] CRASH raw stack: 1 2\n";
	CHECK(CoopCrashJudge(overThenCrash.c_str(), true, 0) == CRASHEND_CRASH, "a real crash after a caught jump");
	std::string two = CoopCrashReportMake(overThenCrash.c_str(), CRASHEND_CRASH, true, 0xC0000005, "x", Machine());
	CHECK(two.find("--- crash and hang lines\n[COOP] CRASH c0000005 at 00638341") != std::string::npos, "the real crash comes first");
	CHECK(two.find("[COOP] in the menu\n[COOP] CRASH c0000005 at 7f0ebd83") != std::string::npos, "the caught one stays where it was in the log");

	std::string asked = std::string(crash) + COOP_CRASH_ASKED_LINE " shown\n";
	CHECK(CoopCrashAsked(asked.c_str()), "asked");
	return true;
}

static bool
TestReport(void)
{
	std::string log = "[COOP] asi loaded into GTA Vice City 1.0\n"
		"[COOP] module: C:\\Users\\Joni\\vc\\scripts\\rainbomizer.asi\n"
		"[COOP] module: C:\\Users\\Joni\\vc\\d3d8.dll\n"
		"[COOP] log started, version 0.12.0, build Dec  4 2026 23:32:26, 2064 ms after the process started\n"
		"[COOP] joining 83.12.4.200:5555\n";
	for(int i = 0; i < 200; i++) log += "[COOP] frame line " + std::to_string(i) + "\n";
	log += "[COOP] peer said 83.12.4.200 hello\n";
	log += "[COOP] CRASH c0000005 at 00638341 stack: c8040c53\n";	// 83.12.4.200 as a stack word: found in the log, scrubbed
	log += COOP_CRASH_ASKED_LINE " shown\n";
	std::string r = CoopCrashReportMake(log.c_str(), CRASHEND_CRASH, true, 0xC0000005, "Windows 10.0.19045", Machine());
	CHECK(r.compare(0, strlen(COOP_CRASH_REPORT_HEAD "\n"), COOP_CRASH_REPORT_HEAD "\n") == 0, "head");
	CHECK(r.find("end: crashed\n") != std::string::npos, "end");
	CHECK(r.find("exit code: 0xc0000005 (access violation)\n") != std::string::npos, "exit code");
	CHECK(r.find("game: GTA Vice City 1.0\n") != std::string::npos, "game");
	CHECK(r.find("plugin: version 0.12.0, build Dec  4 2026 23:32:26\n") != std::string::npos, "plugin");
	CHECK(r.find("other mods: rainbomizer.asi d3d8.dll\n") != std::string::npos, "mods");
	// a crash before the menu: only the log's first lines
	std::string early = CoopCrashReportMake("[COOP] version 0.23.0, build Dec 28 2026 16:00:00\n[COOP] asi loaded into GTA Vice City 1.0\n"
		"[COOP] module: C:\\vc\\d3d8.dll\n[COOP] CRASH c0000005 at 0065ca49\n", CRASHEND_CRASH, false, 0, "x", Machine());
	CHECK(early.find("game: GTA Vice City 1.0\nplugin: version 0.23.0, build Dec 28 2026 16:00:00\nother mods: d3d8.dll\n") != std::string::npos,
		"before the menu: %s", early.c_str());
	CHECK(r.find("--- crash and hang lines\n[COOP] CRASH c0000005 at 00638341 stack: <ip>\n") != std::string::npos, "crash lines");
	CHECK(r.find("--- the log\n") != std::string::npos && r.find("frame line 0\n") != std::string::npos
		&& r.find("frame line 199\n") != std::string::npos, "the whole log");
	CHECK(r.find("83.12") == std::string::npos && r.find("Joni") == std::string::npos && r.find("Users") == std::string::npos,
		"nothing of the machine: %s", r.c_str());
	CHECK(r.find(COOP_CRASH_ASKED_LINE) == std::string::npos, "the asked line left out");
	CoopCrashReportAddNote(r, "was driving with joni at 10.0.0.7\n", Machine());
	CHECK(r.find("--- the player's note\nwas driving with <name> at <ip>\n") != std::string::npos, "note");
	std::string huge;
	for(int i = 0; i < 5000; i++) huge += "[COOP] CRASH " + std::string(300, 'x') + "\n";
	r = CoopCrashReportMake(huge.c_str(), CRASHEND_CRASH, false, 0, "x", Machine());
	CHECK(r.size() <= COOP_CRASH_REPORT_MAX + 64, "bounded: %zu", r.size());
	CHECK(r.find("exit code: not seen") != std::string::npos, "no code");
	std::string longLog;
	for(int i = 0; i < 20000; i++) longLog += "[COOP] frame line " + std::to_string(i) + " " + std::string(40, 'y') + "\n";
	r = CoopCrashReportMake(longLog.c_str(), CRASHEND_CRASH, true, 0xC0000005, "x", Machine());
	CHECK(r.size() <= COOP_CRASH_REPORT_MAX, "a long log bounded: %zu", r.size());
	CHECK(r.find("frame line 19999 ") != std::string::npos && r.find("frame line 0 ") == std::string::npos
		&& r.find("--- the log's last ") != std::string::npos, "a long log keeps its last lines");
	std::string prevCrash = "[COOP] asi loaded into GTA Vice City 1.0\n"
		"[COOP] previous session (coop-asi.prev.log) CRASHED: [COOP] CRASH c0000005 at 004c6ae0\n"
		"[COOP] frame line 0\n";
	r = CoopCrashReportMake(prevCrash.c_str(), CRASHEND_CRASH, true, 0xC000041D, "Windows 10.0.26300 64-bit", Machine());
	CHECK(r.find("exit code: 0xc000041d (user callback exception)\n") != std::string::npos, "user callback exception name");
	CHECK(r.find("--- crash and hang lines\n--- the log\n") != std::string::npos,
		"previous session crash note stays out of crash and hang lines: %s", r.c_str());
	return true;
}

static bool
TestBugReport(void)
{
	std::string log = "[COOP] asi loaded into GTA III 1.0\n"
		"[COOP] log started, version 0.9.0, build Dec  4 2026 23:32:26, 2064 ms after the process started\n"
		"[COOP] joining 83.12.4.200:5555\n";
	for(int i = 0; i < 200; i++) log += "[COOP] frame line " + std::to_string(i) + "\n";
	std::string r = CoopBugReportMake(log.c_str(), "0123456789abcdef", "guest", "Windows 10.0.19045", "car flew off at joni's", Machine());
	CHECK(r.compare(0, strlen(COOP_BUG_REPORT_HEAD "\n"), COOP_BUG_REPORT_HEAD "\n") == 0, "head");
	CHECK(r.find("bug: 0123456789abcdef\nside: guest\n") != std::string::npos, "id and side");
	CHECK(r.find("game: GTA III 1.0\n") != std::string::npos, "game");
	CHECK(r.find("--- the player's note\ncar flew off at <name>'s\n") != std::string::npos, "note: %s", r.c_str());
	CHECK(r.find("frame line 0\n") != std::string::npos && r.find("frame line 199\n") != std::string::npos, "the whole log");
	CHECK(r.find("83.12") == std::string::npos && r.find("Joni") == std::string::npos, "nothing of the machine");
	std::string longLog;
	for(int i = 0; i < 40000; i++) longLog += "[COOP] frame line " + std::to_string(i) + " " + std::string(40, 'y') + "\n";
	r = CoopBugReportMake(longLog.c_str(), "0123456789abcdef", "host", "x", "", Machine());
	CHECK(r.size() <= COOP_BUG_REPORT_MAX && r.size() > COOP_CRASH_REPORT_MAX, "bounded by the bug report's limit: %zu", r.size());
	CHECK(r.find("frame line 39999 ") != std::string::npos && r.find("--- the player's note") == std::string::npos, "last lines, no note");
	return true;
}

const NetTest crashTests[] = {
	{ "crash report: paths keep only the file's name", TestScrubPaths },
	{ "crash report: IP addresses, host names, URLs and mail go, clocks and versions stay", TestScrubAddresses },
	{ "crash report: the machine's names and addresses, text on the stack", TestScrubMachine },
	{ "crash report: how a session ended, from the log and the exit code", TestJudge },
	{ "crash report: the layout, the whole log or its last lines, the note, the size bound", TestReport },
	{ "bug report: id, side, note, the whole log within its own bound", TestBugReport },
};
const int crashTestCount = (int)(sizeof(crashTests)/sizeof(crashTests[0]));
