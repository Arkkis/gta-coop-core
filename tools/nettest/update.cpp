// tools/nettest: the update check (shared/coop_update.cpp, docs/UPDATES.md): version order, which release a player is offered, the
// checksum file, SHA-256 and the DLL check a download must pass.
#include <string.h>
#include <string>
#include "../../shared/coop_update.h"
#include "nettest.h"

static bool
TestVersionOrder(void)
{
	static const char *rising[] = { "0.9.9", "v0.15.0-dev.2", "0.15.0-dev.5", "0.15.0-dev.10", "0.15.0-dev.10.1", "0.15.0-rc.1", "0.15.0",
		"0.15.1", "0.16.0-dev.1", "v1.0.0" };
	int n = (int)(sizeof(rising) / sizeof(rising[0]));
	for(int i = 0; i < n; i++) for(int j = 0; j < n; j++){
		int c = CoopVersionCompare(rising[i], rising[j]), want = i < j ? -1 : i > j;
		CHECK(c == want, "%s vs %s: %d, want %d", rising[i], rising[j], c, want);
	}
	CHECK(CoopVersionCompare("0.15.0+g1d37930", "0.15.0") == 0, "build metadata ignored");
	CHECK(CoopVersionCompare("0.15.0-1", "0.15.0-dev") < 0, "a number below a word");
	static const char *bad[] = { "", "0.15", "0.15.0.1", "x.1.2", "0.15.0-", "0.15.0-dev..1", "0.15.0-d_v", "latest", "01234567890.0.0" };
	for(const char *b : bad){
		CHECK(!CoopVersionValid(b), "\"%s\" taken as a version", b);
		CHECK(CoopVersionCompare(b, "0.0.0") < 0, "\"%s\" sorts below every version", b);
	}
	CHECK(CoopVersionIsPre("0.16.0-dev.3") && !CoopVersionIsPre("0.16.0") && !CoopVersionIsPre("bad-1"), "pre");
	return true;
}

// a release as the GitHub API lists it, with the fields the pick reads (and some it does not)
static std::string
Release(const char *tag, bool pre, bool draft, bool assets)
{
	std::string r = std::string("{\"url\":\"https://api.github.com/x\",\"tag_name\":\"") + tag + "\",\"name\":\"Vice City co-op\",\"draft\":"
		+ (draft ? "true" : "false") + ",\"prerelease\":" + (pre ? "true" : "false") + ",\"id\":123,\"author\":{\"login\":\"a\",\"id\":1},"
		"\"html_url\":\"https://github.com/o/r/releases/tag/" + tag + "\",\"body\":\"## " + tag + "\\n- **Fixed** a \\\"crash\\\" \\u00e9\\ud83d\\ude00\","
		"\"assets\":[";
	if(assets) r += std::string("{\"name\":\"GTAVC-Coop.zip\",\"size\":10,\"browser_download_url\":\"https://github.com/o/r/releases/download/")
		+ tag + "/GTAVC-Coop.zip\"},{\"name\":\"coopvc.asi\",\"browser_download_url\":\"https://github.com/o/r/releases/download/" + tag
		+ "/coopvc.asi\"},{\"name\":\"SHA256SUMS\",\"browser_download_url\":\"https://github.com/o/r/releases/download/" + tag
		+ "/SHA256SUMS\"}";
	return r + "],\"reactions\":null,\"score\":-1.5e3}";
}

static bool
TestPick(void)
{
	std::string list = "[" + Release("v0.16.0-dev.7", true, false, true) + ",\n " + Release("v0.17.0", false, true, true) + ","
		+ Release("latest", false, false, true) + "," + Release("v0.15.0", false, false, true) + "," + Release("v0.14.2", false, false, false)
		+ "]";
	CoopRelease r;
	CHECK(CoopUpdatePick(list.c_str(), "0.14.2", false, "coopvc.asi", r), "a release newer than 0.14.2");
	CHECK(r.version == "0.15.0" && !r.prerelease, "the newest release, the draft and the dev build left out: %s", r.version.c_str());
	CHECK(r.assetUrl == "https://github.com/o/r/releases/download/v0.15.0/coopvc.asi", "asset %s", r.assetUrl.c_str());
	CHECK(r.sumsUrl == "https://github.com/o/r/releases/download/v0.15.0/SHA256SUMS", "sums %s", r.sumsUrl.c_str());
	CHECK(r.pageUrl == "https://github.com/o/r/releases/tag/v0.15.0", "page %s", r.pageUrl.c_str());
	CHECK(r.notes == "## v0.15.0\n- **Fixed** a \"crash\" \xC3\xA9\xF0\x9F\x98\x80", "notes, escapes decoded: %s", r.notes.c_str());
	CHECK(CoopUpdatePick(list.c_str(), "0.15.0-dev.5", true, "coopvc.asi", r) && r.version == "0.16.0-dev.7" && r.prerelease,
		"a dev build is offered the newest dev build");
	CHECK(!CoopUpdatePick(list.c_str(), "0.15.0", false, "coopvc.asi", r), "nothing newer than 0.15.0 on the release channel");
	CHECK(!CoopUpdatePick(list.c_str(), "0.16.0-dev.7", true, "coopvc.asi", r), "nothing newer than the newest dev build");
	CHECK(CoopUpdatePick(list.c_str(), "0.14.1", false, "coopX.asi", r) && r.version == "0.15.0" && r.assetUrl.empty() && !r.sumsUrl.empty(),
		"another plugin's file is not ours");
	std::string old = "[" + Release("v0.15.0", false, false, false) + "]";
	CHECK(CoopUpdatePick(old.c_str(), "0.14.0", false, "coopvc.asi", r) && r.assetUrl.empty() && r.sumsUrl.empty(),
		"a release without the files: its page only");
	static const char *hostile[] = { "", "{}", "[", "[{\"tag_name\":\"v9.0.0\"", "[{\"tag_name\":\"v9.0.0\",}]", "[{\"tag_name\":v9}]",
		"[\"\\u12\"]", "[1 2]", "[{\"tag_name\":\"v9.0.0\"}] x", "{\"message\":\"Not Found\"}" };
	for(const char *h : hostile) CHECK(!CoopUpdatePick(h, "0.1.0", true, "coopvc.asi", r), "taken: %s", h);
	std::string deep(5000, '[');
	CHECK(!CoopUpdatePick(deep.c_str(), "0.1.0", true, "coopvc.asi", r), "a deep nest refused");
	CHECK(CoopUpdatePick("[{\"tag_name\":\"v9.0.0\",\"assets\":[{\"name\":\"coopvc.asi\",\"browser_download_url\":\"file:///c:/x\"}]}]", "0.1.0",
		false, "coopvc.asi", r) && r.assetUrl.empty(), "only a web address is downloaded");
	return true;
}

static bool
TestSums(void)
{
	const char *sums = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855  GTAVC-Coop-0.16.0.zip\r\n"
		"BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD *coopvc.asi\r\n"
		"short  coop3.asi\n";
	CHECK(CoopSumsFind(sums, "coopvc.asi") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "binary mark, upper case");
	CHECK(CoopSumsFind(sums, "GTAVC-Coop-0.16.0.zip") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "text mode");
	CHECK(CoopSumsFind(sums, "coop3.asi").empty() && CoopSumsFind(sums, "coopvc").empty() && CoopSumsFind("", "x").empty(), "missing");
	CHECK(CoopSha256Hex("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 of nothing");
	CHECK(CoopSha256Hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 abc");
	const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";	// 56 bytes: the length spills into a second block
	CHECK(CoopSha256Hex(two, strlen(two)) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", "sha256 56 bytes");
	std::string million(1000000, 'a');
	CHECK(CoopSha256Hex(million.data(), million.size()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "sha256 a million");
	return true;
}

static bool
TestDll(void)
{
	std::string pe(0x200, '\0');
	pe[0] = 'M';
	pe[1] = 'Z';
	pe[0x3C] = (char)0x80;
	memcpy(&pe[0x80], "PE\0\0", 4);
	pe[0x84] = 0x4C;
	pe[0x85] = 0x01;
	pe[0x97] = 0x21;	// characteristics 0x2102: a DLL
	CHECK(CoopLooksLikeDll32(pe.data(), pe.size()), "a 32-bit DLL");
	std::string exe = pe;
	exe[0x97] = 0x01;
	CHECK(!CoopLooksLikeDll32(exe.data(), exe.size()), "an exe");
	std::string x64 = pe;
	x64[0x84] = 0x64;
	x64[0x85] = (char)0x86;
	CHECK(!CoopLooksLikeDll32(x64.data(), x64.size()), "a 64-bit DLL");
	std::string beyond = pe;
	beyond[0x3C] = (char)0xF0;
	beyond[0x3D] = 0x01;
	CHECK(!CoopLooksLikeDll32(beyond.data(), beyond.size()), "a header past the end");
	const char *page = "<!DOCTYPE html><html>Not Found</html>";
	CHECK(!CoopLooksLikeDll32(page, strlen(page)) && !CoopLooksLikeDll32("MZ", 2), "an error page, a stub");
	return true;
}

static bool
TestNotes(void)
{
	std::string n = CoopNotesPlain("## 0.16.0\n- **Fixed**: `coopvc.ini` read\r\n#no heading\n", 1000);
	CHECK(n == "0.16.0\r\n- Fixed: coopvc.ini read\r\n#no heading\r\n", "plain: %s", n.c_str());
	n = CoopNotesPlain(std::string(5000, 'x'), 100);
	CHECK(n.size() == 103 && n.compare(100, 3, "...") == 0, "bounded: %zu", n.size());
	return true;
}

const NetTest updateTests[] = {
	{ "update: version order (dev builds below their release, numbers by value), what is no version", TestVersionOrder },
	{ "update: the release offered (channel, drafts, files, hostile lists)", TestPick },
	{ "update: the checksum file and SHA-256", TestSums },
	{ "update: only a 32-bit DLL is installed", TestDll },
	{ "update: the release text shown", TestNotes },
};
const int updateTestCount = (int)(sizeof(updateTests)/sizeof(updateTests[0]));
