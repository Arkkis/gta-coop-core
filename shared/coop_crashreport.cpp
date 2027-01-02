// See coop_crashreport.h.
#include "coop_crashreport.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#define CRASH_LINE "[COOP] CRASH"
#define CRASH_HARMLESS_AT "00a123b4"	// Vice City's own start raises and catches a fault here (server/crashview.py leaves it out too)
#define CRASH_OVER "over at "	// after CRASH_LINE: the crash at that address was caught
#define HANG_LINE "[COOP] HANG"
#define HANG_OVER_LINE "[COOP] HANG over"
#define EXIT_LINE "[COOP] process exits normally"
#define WATCH_LINE "[COOP] crash watch on"
#define COOP_CRASH_LINES_MAX 60	// CRASH and HANG lines in a report: a crash writes about ten, a long freeze one per return
#define COOP_CRASH_NOTE_ROOM (8 * 1024)	// kept free under COOP_CRASH_REPORT_MAX for the player's note
#define COOP_CRASH_LINE_MAX 1200	// one line's bytes in a report (a raw stack line is about 900)
#define COOP_CRASH_MIN_WORD 3	// a machine name shorter than this would eat ordinary words

static const char *
FindLineStart(const char *s, const char *prefix)
{
	size_t n = strlen(prefix);
	for(const char *p = s; p; p = strchr(p, '\n')){
		if(*p == '\n') p++;
		if(!strncmp(p, prefix, n)) return p;
	}
	return nullptr;
}

// A line of detail under a crash's first line (CrashLog in src/core.cpp): the raw stack, the thread's frames, what a register points at.
static bool
IsCrashDetail(const char *said)
{
	static const char *details[] = { "raw stack:", "main thread,", "other thread,", "eax ", "ebx ", "ecx ", "edx ", "esi ", "edi ",
		"last text " };
	for(const char *d : details) if(!strncmp(said, d, strlen(d))) return true;
	return false;
}

static std::vector<std::string> SplitLines(const char *log);

// Of each line: is it a CRASH line of a fault that did no harm? One that the game's start raises and catches itself, or a jump to an address in
// no module after which the main loop turned again (CoreBeat in src/core.cpp says so: "CRASH over at <place>"), with its lines of detail.
static std::vector<bool>
HarmlessCrashLines(const std::vector<std::string> &lines)
{
	std::vector<bool> harmless(lines.size(), false);
	const size_t prefix = strlen(CRASH_LINE " ");
	bool caught = false;	// the lines of detail now read are such a fault's
	for(size_t i = 0; i < lines.size(); i++){
		if(lines[i].compare(0, prefix, CRASH_LINE " ") != 0) continue;
		const char *said = lines[i].c_str() + prefix;
		if(!strncmp(said, CRASH_OVER, strlen(CRASH_OVER))) harmless[i] = true;
		else if(IsCrashDetail(said)) harmless[i] = caught;
		else{
			caught = false;
			size_t code = strspn(said, "0123456789abcdef");
			if(code != 8 || strncmp(said + code, " at ", 4) != 0) continue;
			std::string place(said + code + 4, strspn(said + code + 4, "0123456789abcdef"));
			char after = said[code + 4 + place.size()];
			if(place.size() != 8 || (after && after != ' ')) continue;
			caught = place == CRASH_HARMLESS_AT;
			std::string over = CRASH_LINE " " CRASH_OVER + place + ":";
			for(size_t k = i + 1; k < lines.size() && !caught; k++) caught = lines[k].compare(0, over.size(), over) == 0;
			harmless[i] = caught;
		}
	}
	return harmless;
}

static bool
HasRealCrash(const char *log)
{
	std::vector<std::string> lines = SplitLines(log);
	std::vector<bool> harmless = HarmlessCrashLines(lines);
	for(size_t i = 0; i < lines.size(); i++)
		if(!harmless[i] && lines[i].compare(0, strlen(CRASH_LINE " "), CRASH_LINE " ") == 0) return true;
	return false;
}

int
CoopCrashJudge(const char *log, bool haveExitCode, uint32_t exitCode)
{
	if(HasRealCrash(log)) return CRASHEND_CRASH;
	// 0xC0000409 (a failed stack check), 0xC0000374 (heap corruption), 0xC000041D (user callback), 3 (abort): never a normal exit
	if(haveExitCode && (exitCode >= 0x80000000u || exitCode == 3u)) return CRASHEND_CRASH;
	const char *hang = nullptr;
	for(const char *q = FindLineStart(log, HANG_LINE); q; q = FindLineStart(q + 1, HANG_LINE)) hang = q;
	// (an exit line after it: the game stood still behind a message of ours, and ended when that was closed)
	if(hang && strncmp(hang, HANG_OVER_LINE, strlen(HANG_OVER_LINE)) != 0 && !FindLineStart(hang, EXIT_LINE)) return CRASHEND_FROZEN;
	if(haveExitCode) return exitCode == 0 ? CRASHEND_CLEAN : CRASHEND_KILLED;
	return FindLineStart(log, WATCH_LINE) && !FindLineStart(log, EXIT_LINE) ? CRASHEND_KILLED : CRASHEND_CLEAN;
}

bool
CoopCrashAsked(const char *log)
{
	return FindLineStart(log, COOP_CRASH_ASKED_LINE) != nullptr;
}

// ---- the scrub's shapes, each over one line: replace [from, to) with what
static void
Put(std::string &line, size_t from, size_t to, const char *what)
{
	line.replace(from, to - from, what);
}

static bool
IsWordByte(char c)
{
	return isalnum((unsigned char)c) || c == '_';
}

// scheme://anything up to a space or quote: <url>
static void
ScrubUrls(std::string &line)
{
	for(size_t at = line.find("://"); at != std::string::npos; at = line.find("://", at + 1)){
		size_t from = at;
		while(from > 0 && isalpha((unsigned char)line[from - 1])) from--;
		if(from == at) continue;
		size_t to = line.find_first_of(" \t\"'<>", at);
		Put(line, from, to == std::string::npos ? line.size() : to, "<url>");
		at = from;
	}
}

// name@domain.tld: <mail>
static void
ScrubMail(std::string &line)
{
	for(size_t at = line.find('@'); at != std::string::npos; at = line.find('@', at + 1)){
		size_t from = at, to = at + 1;
		while(from > 0 && (IsWordByte(line[from - 1]) || line[from - 1] == '.' || line[from - 1] == '-' || line[from - 1] == '+')) from--;
		while(to < line.size() && (IsWordByte(line[to]) || line[to] == '.' || line[to] == '-')) to++;
		if(from == at || line.find('.', at) >= to) continue;
		Put(line, from, to, "<mail>");
		at = from;
	}
}

// A folder path keeps only its last part (the file's name): C:\Users\<name>\..., Z:\home\<name>\... (Wine), \\server\share\...,
// /home/<name>/... become <path>\file.ext. A Windows path may hold spaces ("Program Files (x86)"), so it reaches to the last separator
// before a quote or the line's end: a second path or text with a slash on that line goes too (more is taken out, never less).
static void
ScrubPaths(std::string &line)
{
	for(size_t i = 0; i < line.size(); i++){
		char c = line[i];
		bool prevFree = i == 0 || !IsWordByte(line[i - 1]);
		bool drive = prevFree && isalpha((unsigned char)c) && i + 2 < line.size() && line[i + 1] == ':'
			&& (line[i + 2] == '\\' || line[i + 2] == '/');
		bool unc = c == '\\' && i + 1 < line.size() && line[i + 1] == '\\' && (i == 0 || strchr(" \t\"'(=", line[i - 1]));
		bool posixPath = c == '/' && (i == 0 || strchr(" \t\"'(=", line[i - 1])) && i + 1 < line.size() && IsWordByte(line[i + 1]);
		if(!drive && !unc && !posixPath) continue;
		size_t stop = line.find_first_of(posixPath ? " \t\"'<>|" : "\"'<>|", i);
		if(stop == std::string::npos) stop = line.size();
		size_t sep = line.find_last_of(posixPath ? "/" : "\\/", stop - 1);
		if(sep == std::string::npos || sep < i || (posixPath && sep == i)) continue;
		std::string with = std::string("<path>") + line[sep];
		Put(line, i, sep + 1, with.c_str());
		i += with.size() - 1;
	}
}

// the text after a known lead (a join's address, the address box, a UPnP gateway), up to a space or quote: <address>
static void
ScrubAfter(std::string &line, const char *lead, const char *stops, bool skipWords)
{
	size_t n = strlen(lead);
	for(size_t at = line.find(lead); at != std::string::npos; at = line.find(lead, at + 1)){
		size_t from = at + n, to = line.find_first_of(stops, from);
		if(to == std::string::npos) to = line.size();
		std::string word = line.substr(from, to - from);
		if(word.empty() || word[0] == '<') continue;
		if(skipWords && (word == "the" || word == "again" || word == "a" || word == "by")) continue;
		Put(line, from, to, "<address>");
	}
}

// the co-op name in the log of an older version ("menu: player name 'X'", up to the line's end: a name may hold a quote): <name>
static void
ScrubPlayerName(std::string &line)
{
	const char *lead = "menu: player name '";
	size_t at = line.find(lead);
	if(at != std::string::npos) Put(line, at + strlen(lead), line.size(), "<name>'");
}

// a dotted IPv4 address starting at i: its end, 0 if none; *ip its value in network order
static size_t
ReadIPv4(const std::string &line, size_t i, uint32_t *ip)
{
	if(i > 0 && (isalnum((unsigned char)line[i - 1]) || line[i - 1] == '.')) return 0;
	uint32_t v = 0;
	size_t p = i;
	for(int part = 0; part < 4; part++){
		if(part){
			if(p >= line.size() || line[p] != '.') return 0;
			p++;
		}
		size_t start = p;
		int n = 0;
		while(p < line.size() && isdigit((unsigned char)line[p]) && p - start < 4) n = n * 10 + (line[p++] - '0');
		if(p == start || p - start > 3 || n > 255) return 0;
		v |= (uint32_t)n << (8 * part);	// byte 0 is the first number: the address as it lies in memory
	}
	if(p < line.size() && (isalnum((unsigned char)line[p]) || (line[p] == '.' && p + 1 < line.size() && isdigit((unsigned char)line[p + 1]))))
		return 0;
	*ip = v;
	return p;
}

// a.b.c.d (and its :port): <ip>
static void
ScrubIPv4(std::string &line)
{
	for(size_t i = 0; i < line.size(); i++){
		uint32_t ip;
		size_t end = isdigit((unsigned char)line[i]) ? ReadIPv4(line, i, &ip) : 0;
		if(!end) continue;
		if(end + 1 < line.size() && line[end] == ':' && isdigit((unsigned char)line[end + 1])){
			end++;
			while(end < line.size() && isdigit((unsigned char)line[end])) end++;
			Put(line, i, end, "<ip>:<port>");
			i += strlen("<ip>:<port>") - 1;
			continue;
		}
		Put(line, i, end, "<ip>");
		i += strlen("<ip>") - 1;
	}
}

// an IPv6 address: hex groups of at most 4 with "::" or at least 3 colons (a clock's 14:48:00 has 2 and no "::"): <ip6>
static void
ScrubIPv6(std::string &line)
{
	for(size_t i = 0; i < line.size(); i++){
		if(!isxdigit((unsigned char)line[i]) && line[i] != ':') continue;
		if(i > 0 && (IsWordByte(line[i - 1]) || line[i - 1] == ':')) continue;
		size_t end = i;
		int colons = 0, group = 0, digits = 0;
		bool doubled = false, ok = true;
		while(end < line.size() && (isxdigit((unsigned char)line[end]) || line[end] == ':')){
			if(line[end] == ':'){
				colons++;
				if(end > i && line[end - 1] == ':') doubled = true;
				group = 0;
			}else if(++group > 4) ok = false;
			else digits++;
			end++;
		}
		if(end < line.size() && (IsWordByte(line[end]) || line[end] == '.')) ok = false;
		if(!ok || !digits || colons > 7 || (!doubled && colons < 3) || (line[end - 1] == ':' && !doubled)){
			i = end;
			continue;
		}
		Put(line, i, end, "<ip6>");
		i += strlen("<ip6>") - 1;
	}
}

// a hex word of a stack or register dump that is one of the addresses, in either byte order: <ip>
static void
ScrubIpWords(std::string &line, const CoopCrashScrub &scrub)
{
	for(size_t i = 0; i < line.size(); i++){
		if(!isxdigit((unsigned char)line[i]) || (i > 0 && (IsWordByte(line[i - 1]) || line[i - 1] == '+' || line[i - 1] == '.'))) continue;
		size_t end = i;
		while(end < line.size() && isxdigit((unsigned char)line[end])) end++;
		if((end < line.size() && (IsWordByte(line[end]) || line[end] == '.')) || end - i > 8){
			i = end;
			continue;
		}
		uint32_t v = (uint32_t)strtoul(line.substr(i, end - i).c_str(), nullptr, 16);
		uint32_t swapped = (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24);
		bool hit = false;
		for(int k = 0; k < scrub.numIps && !hit; k++) hit = scrub.ips[k] && (v == scrub.ips[k] || swapped == scrub.ips[k]);
		if(!hit){
			i = end;
			continue;
		}
		Put(line, i, end, "<ip>");
		i += strlen("<ip>") - 1;
	}
}

// An 8-digit hex word of a stack dump whose four bytes are all letters or printable signs is text that lay on the stack (part of a
// path, a name, a typed address), not an address of code or data: <text>. The exe's code and the heap never look like that.
static void
ScrubStackText(std::string &line)
{
	for(size_t i = 0; i + 8 <= line.size(); i++){
		if(i > 0 && line[i - 1] != ' ') continue;
		size_t end = i;
		while(end < line.size() && isxdigit((unsigned char)line[end])) end++;
		if(end - i != 8 || (end < line.size() && line[end] != ' ')){
			i = end;
			continue;
		}
		uint32_t v = (uint32_t)strtoul(line.substr(i, 8).c_str(), nullptr, 16);
		bool text = true;
		for(int b = 0; b < 4; b++){
			unsigned c = (v >> (8 * b)) & 0xFF;
			text &= c >= 0x20 && c < 0x7F;
		}
		if(!text){
			i = end;
			continue;
		}
		Put(line, i, end, "<text>");
		i += strlen("<text>") - 1;
	}
}

// this machine's names, any case: <name>
static void
ScrubWords(std::string &line, const CoopCrashScrub &scrub)
{
	for(int w = 0; w < scrub.numWords; w++){
		const char *word = scrub.words[w];
		size_t n = word ? strlen(word) : 0;
		if(n < COOP_CRASH_MIN_WORD) continue;
		for(size_t i = 0; i + n <= line.size(); i++){
			size_t k = 0;
			while(k < n && tolower((unsigned char)line[i + k]) == tolower((unsigned char)word[k])) k++;
			if(k < n) continue;
			Put(line, i, i + n, "<name>");
			i += strlen("<name>") - 1;
		}
	}
}

void
CoopCrashScrubLine(std::string &line, const CoopCrashScrub &scrub)
{
	ScrubPlayerName(line);
	ScrubUrls(line);
	ScrubMail(line);
	ScrubAfter(line, "address \"", "\"", false);
	ScrubAfter(line, "joining ", " \t\"'(,", true);
	ScrubAfter(line, " via ", " \t\"',", false);
	ScrubPaths(line);
	ScrubIPv4(line);
	ScrubIPv6(line);
	ScrubIpWords(line, scrub);
	if(line.find(CRASH_LINE) != std::string::npos) ScrubStackText(line);
	ScrubWords(line, scrub);
}

// ---- the report
static std::vector<std::string>
SplitLines(const char *log)
{
	std::vector<std::string> lines;
	const char *p = log;
	while(*p){
		const char *e = strchr(p, '\n');
		size_t n = e ? (size_t)(e - p) : strlen(p);
		std::string line(p, n);
		while(!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
		for(char &c : line) if((unsigned char)c < 32 && c != '\t') c = ' ';
		if(line.size() > COOP_CRASH_LINE_MAX) line.resize(COOP_CRASH_LINE_MAX);
		lines.push_back(line);
		if(!e) break;
		p = e + 1;
	}
	return lines;
}

// every IPv4 address the log names, beside the scrub's own: their hex words in a dump go too
static void
CollectIPs(const std::vector<std::string> &lines, CoopCrashScrub &scrub)
{
	const int room = (int)(sizeof(scrub.ips) / sizeof(scrub.ips[0]));
	for(const std::string &line : lines)
		for(size_t i = 0; i < line.size() && scrub.numIps < room; i++){
			uint32_t ip;
			if(!isdigit((unsigned char)line[i]) || !ReadIPv4(line, i, &ip)) continue;
			bool known = false;
			for(int k = 0; k < scrub.numIps; k++) known |= scrub.ips[k] == ip;
			if(!known) scrub.ips[scrub.numIps++] = ip;
		}
}

static const char *
ExitCodeName(uint32_t code)
{
	switch(code){
	case 0xC0000005: return "access violation";
	case 0xC0000409: return "failed stack check";
	case 0xC000041D: return "user callback exception";
	case 0xC0000374: return "heap corruption";
	case 0xC00000FD: return "stack overflow";
	case 0xC0000094: return "divide by zero";
	case 0xC000001D: return "illegal instruction";
	case 0x80000003: return "breakpoint";
	case 0xE06D7363: return "uncaught C++ exception";
	case 3: return "abort";
	}
	return code >= 0x80000000u ? "an exception" : "exit code";
}

// the text after a lead on the first line that has it, cut at a stop ("" if no line has it)
static std::string
FirstAfter(const std::vector<std::string> &lines, const char *lead, const char *stop)
{
	for(const std::string &line : lines){
		size_t at = line.find(lead);
		if(at == std::string::npos) continue;
		std::string s = line.substr(at + strlen(lead));
		size_t cut = stop ? s.find(stop) : std::string::npos;
		return cut == std::string::npos ? s : s.substr(0, cut);
	}
	return "";
}

// "version V, build D T", from the log's first line; a log of 0.22.2 or older has it only in the line the game's start writes, with
// ", N ms after the process started" behind it
static std::string
PluginVersion(const std::vector<std::string> &lines)
{
	std::string version = FirstAfter(lines, "[COOP] version ", nullptr);
	if(!version.empty()) return "version " + version;
	version = FirstAfter(lines, "[COOP] log started, ", " ms after");
	return version.substr(0, version.rfind(", "));
}

static void
AddLine(std::string &report, std::string line, const CoopCrashScrub &scrub)
{
	CoopCrashScrubLine(line, scrub);
	if(report.size() + line.size() + 1 > COOP_CRASH_REPORT_MAX) return;
	report += line;
	report += '\n';
}

// the other mods' file names, from the module lines (their folders go)
static std::string
ModNames(const std::vector<std::string> &lines)
{
	std::string mods;
	const char *lead = "[COOP] module: ";
	for(const std::string &line : lines){
		size_t at = line.find(lead);
		if(at == std::string::npos) continue;
		std::string path = line.substr(at + strlen(lead));
		size_t sep = path.find_last_of("\\/");
		std::string name = sep == std::string::npos ? path : path.substr(sep + 1);
		if(mods.find(name) != std::string::npos) continue;
		if(!mods.empty()) mods += ' ';
		mods += name;
	}
	return mods.empty() ? "none listed" : mods;
}

static bool
IsCrashLine(const std::string &line)
{
	return line.compare(0, strlen(CRASH_LINE), CRASH_LINE) == 0 || line.compare(0, strlen(HANG_LINE), HANG_LINE) == 0;
}

// the crash and hang lines, those of harmless faults left out (they stay in the log): the first place named is where it crashed
static void
AddCrashLines(std::string &report, const std::vector<std::string> &lines, const std::vector<bool> &harmless, const CoopCrashScrub &scrub)
{
	report += "--- crash and hang lines\n";
	int said = 0;
	for(size_t i = 0; i < lines.size(); i++)
		if(IsCrashLine(lines[i]) && !harmless[i] && said++ < COOP_CRASH_LINES_MAX) AddLine(report, lines[i], scrub);
}

// the whole log, scrubbed: what the session did up to the end is what finds a bug; a log too long for the report keeps its last lines
static void
AddLog(std::string &report, const std::vector<std::string> &lines, const std::vector<bool> &harmless, const CoopCrashScrub &scrub, size_t budget)
{
	std::vector<std::string> kept;
	for(size_t i = 0; i < lines.size(); i++){
		const std::string &line = lines[i];
		if((IsCrashLine(line) && !harmless[i]) || line.find(COOP_CRASH_ASKED_LINE) != std::string::npos || line.empty()) continue;
		kept.push_back(line);
		if(kept.back().size() > COOP_CRASH_LINE_MAX) kept.back().resize(COOP_CRASH_LINE_MAX);
		CoopCrashScrubLine(kept.back(), scrub);
	}
	size_t headRoom = report.size() + 64;	// 64: the section's own head line
	size_t room = headRoom < budget ? budget - headRoom : 0;
	size_t from = kept.size(), used = 0;
	while(from > 0 && used + kept[from - 1].size() + 1 <= room) used += kept[--from].size() + 1;
	char head[96];
	if(from == 0) snprintf(head, sizeof(head), "--- the log\n");
	else snprintf(head, sizeof(head), "--- the log's last %zu of %zu lines\n", kept.size() - from, kept.size());
	report += head;
	for(size_t i = from; i < kept.size(); i++){
		report += kept[i];
		report += '\n';
	}
}

std::string
CoopCrashReportMake(const char *log, int end, bool haveExitCode, uint32_t exitCode, const char *system, const CoopCrashScrub &scrub)
{
	std::vector<std::string> lines = SplitLines(log);
	CoopCrashScrub all = scrub;
	CollectIPs(lines, all);
	static const char *ends[] = { "ended normally", "crashed", "froze (the main loop stood still)", "was closed (killed)" };
	std::string report = COOP_CRASH_REPORT_HEAD "\n";
	char text[160];
	snprintf(text, sizeof(text), "end: %s", end >= 0 && end <= CRASHEND_KILLED ? ends[end] : "?");
	AddLine(report, text, all);
	if(haveExitCode) snprintf(text, sizeof(text), "exit code: 0x%08x (%s)", exitCode, ExitCodeName(exitCode));
	else snprintf(text, sizeof(text), "exit code: not seen (judged from the log at the next start)");
	AddLine(report, text, all);
	AddLine(report, std::string("system: ") + (system ? system : "?"), all);
	AddLine(report, "game: " + FirstAfter(lines, "[COOP] asi loaded into ", nullptr), all);
	AddLine(report, "plugin: " + PluginVersion(lines), all);
	AddLine(report, "other mods: " + ModNames(lines), all);
	std::vector<bool> harmless = HarmlessCrashLines(lines);
	AddCrashLines(report, lines, harmless, all);
	AddLog(report, lines, harmless, all, COOP_CRASH_REPORT_MAX - COOP_CRASH_NOTE_ROOM);
	return report;
}

std::string
CoopBugReportMake(const char *log, const char *id, const char *side, const char *system, const char *note, const CoopCrashScrub &scrub)
{
	std::vector<std::string> lines = SplitLines(log);
	CoopCrashScrub all = scrub;
	CollectIPs(lines, all);
	std::string report = COOP_BUG_REPORT_HEAD "\n";
	AddLine(report, std::string("bug: ") + (id ? id : "?"), all);
	AddLine(report, std::string("side: ") + (side ? side : "?"), all);
	AddLine(report, std::string("system: ") + (system ? system : "?"), all);
	AddLine(report, "game: " + FirstAfter(lines, "[COOP] asi loaded into ", nullptr), all);
	AddLine(report, "plugin: " + PluginVersion(lines), all);
	AddLine(report, "other mods: " + ModNames(lines), all);
	if(note && *note){
		report += "--- the player's note\n";
		std::vector<std::string> noteLines = SplitLines(note);
		for(size_t i = 0; i < noteLines.size() && report.size() < COOP_CRASH_NOTE_ROOM; i++) AddLine(report, noteLines[i], all);
	}
	std::vector<bool> harmless = HarmlessCrashLines(lines);
	AddCrashLines(report, lines, harmless, all);
	AddLog(report, lines, harmless, all, COOP_BUG_REPORT_MAX);
	return report;
}

void
CoopCrashReportAddNote(std::string &report, const char *note, const CoopCrashScrub &scrub)
{
	if(!note || !*note) return;
	report += "--- the player's note\n";
	for(const std::string &line : SplitLines(note)) AddLine(report, line, scrub);
}
