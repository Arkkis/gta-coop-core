#pragma once
// The update check (docs/UPDATES.md): which GitHub release a player is offered, and the checks a download passes before it replaces the
// plugin. No engine name and no system call here: src/update.cpp (Windows) fetches, asks and installs; tools/nettest/update.cpp tests
// every rule.
#include <stddef.h>
#include <stdint.h>
#include <string>

// the release's list of checksums (sha256sum's own format), beside the plugin: the CI release step writes it (docs/UPDATES.md)
#define COOP_UPDATE_SUMS_NAME "SHA256SUMS"

// Semantic versions (a leading 'v' is taken, build metadata after '+' ignored): <0, 0, >0 as a is older, the same, newer. A string
// that is no version sorts below every version.
int CoopVersionCompare(const char *a, const char *b);
bool CoopVersionValid(const char *v);
bool CoopVersionIsPre(const char *v);	// 0.16.0-dev.3: a development build

// The release a player is offered.
struct CoopRelease {
	std::string version;	// "0.16.0" (the tag without its 'v')
	std::string notes;	// the release's text (the changelog part)
	std::string pageUrl;	// the release's page on GitHub
	std::string assetUrl;	// the plugin file, empty if the release has none (an older release: only its page can be offered)
	std::string sumsUrl;	// COOP_UPDATE_SUMS_NAME, empty if none (then the plugin is not installed: nothing to check it against)
	bool prerelease;
};
// From the GitHub API's list of releases (GET /repos/<owner>/<repo>/releases): the newest one newer than `current` that the channel
// takes (dev: development builds too; else releases only), drafts and tags that are no version left out. assetName: the plugin's file
// name in the release ("coopvc.asi"). False: nothing newer, or the text is not such a list.
bool CoopUpdatePick(const char *json, const char *current, bool dev, const char *assetName, CoopRelease &out);
// The checksum file's hex digest for `name` ("<hex>  <name>" or "<hex> *<name>" lines), lower case; empty if it has none.
std::string CoopSumsFind(const char *sums, const char *name);
// SHA-256 of the bytes, as 64 lower-case hex digits
std::string CoopSha256Hex(const void *data, size_t len);
// A 32-bit Windows DLL (MZ, PE, i386, the DLL flag): a download that is not one (an error page, a truncated file) is never installed
bool CoopLooksLikeDll32(const void *data, size_t len);
// The release text as the update window shows it: markdown marks out, CRLF, at most maxLen bytes
std::string CoopNotesPlain(const std::string &notes, size_t maxLen);
