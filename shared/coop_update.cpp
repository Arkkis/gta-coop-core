// coop_update.cpp -- which release the update check offers, and what a download must pass (coop_update.h, docs/UPDATES.md).
#include "coop_update.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

// ---- versions
struct Version {
	unsigned long core[3];
	std::vector<std::string> pre;	// the dot-separated identifiers after '-'
};

static bool
AllDigits(const std::string &s)
{
	if(s.empty()) return false;
	for(char c : s) if(c < '0' || c > '9') return false;
	return true;
}

static bool
ParseVersion(const char *text, Version &v)
{
	if(!text) return false;
	if(*text == 'v' || *text == 'V') text++;
	std::string s = text;
	size_t plus = s.find('+');
	if(plus != std::string::npos) s.resize(plus);
	size_t dash = s.find('-');
	std::string head = s.substr(0, dash), pre = dash == std::string::npos ? "" : s.substr(dash + 1);
	size_t at = 0;
	for(int i = 0; i < 3; i++){
		size_t dot = head.find('.', at);
		std::string part = head.substr(at, i < 2 ? dot - at : std::string::npos);
		if((i < 2 && dot == std::string::npos) || !AllDigits(part) || part.size() > 9) return false;
		v.core[i] = strtoul(part.c_str(), nullptr, 10);
		at = dot + 1;
	}
	v.pre.clear();
	if(dash == std::string::npos) return true;
	for(size_t from = 0;;){
		size_t dot = pre.find('.', from);
		std::string id = pre.substr(from, dot == std::string::npos ? std::string::npos : dot - from);
		if(id.empty()) return false;
		for(char c : id) if(!(c == '-' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return false;
		v.pre.push_back(id);
		if(dot == std::string::npos) return true;
		from = dot + 1;
	}
}

bool
CoopVersionValid(const char *v)
{
	Version p;
	return ParseVersion(v, p);
}

bool
CoopVersionIsPre(const char *v)
{
	Version p;
	return ParseVersion(v, p) && !p.pre.empty();
}

// semver's precedence of two pre-release identifiers: numbers by value and below words, words by their bytes
static int
CompareIdentifier(const std::string &a, const std::string &b)
{
	bool na = AllDigits(a), nb = AllDigits(b);
	if(na && nb){
		if(a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
		return a.compare(b) < 0 ? -1 : a.compare(b) > 0;
	}
	if(na != nb) return na ? -1 : 1;
	int c = a.compare(b);
	return c < 0 ? -1 : c > 0;
}

int
CoopVersionCompare(const char *a, const char *b)
{
	Version va, vb;
	bool oka = ParseVersion(a, va), okb = ParseVersion(b, vb);
	if(!oka || !okb) return oka == okb ? 0 : oka ? 1 : -1;
	for(int i = 0; i < 3; i++) if(va.core[i] != vb.core[i]) return va.core[i] < vb.core[i] ? -1 : 1;
	if(va.pre.empty() || vb.pre.empty()) return va.pre.empty() == vb.pre.empty() ? 0 : va.pre.empty() ? 1 : -1;	// 1.0.0-dev < 1.0.0
	for(size_t i = 0; i < va.pre.size() && i < vb.pre.size(); i++){
		int c = CompareIdentifier(va.pre[i], vb.pre[i]);
		if(c) return c;
	}
	return va.pre.size() == vb.pre.size() ? 0 : va.pre.size() < vb.pre.size() ? -1 : 1;
}

// ---- just enough JSON for the GitHub API's list of releases
struct Json {
	enum { NONE, NUL, BOOL, NUMBER, STRING, ARRAY, OBJECT } type = NONE;
	bool boolean = false;
	std::string text;	// a string's value
	std::vector<Json> items;	// an array's items, an object's values
	std::vector<std::string> keys;	// an object's keys, beside items
	const Json *Get(const char *key) const
	{
		for(size_t i = 0; i < keys.size(); i++) if(keys[i] == key) return &items[i];
		return nullptr;
	}
};

#define COOP_JSON_DEPTH 32	// the API's list is 4 deep: deeper is no such list, and a hostile one must not run the stack out

struct JsonReader {
	const char *at;
	bool Fail(void)
	{
		at = nullptr;
		return false;
	}
	void Space(void) { while(at && (*at == ' ' || *at == '\t' || *at == '\n' || *at == '\r')) at++; }
	bool Literal(const char *word)
	{
		size_t n = strlen(word);
		if(strncmp(at, word, n) != 0) return Fail();
		at += n;
		return true;
	}
	static void PutUtf8(std::string &out, unsigned long c)
	{
		if(c < 0x80) out += (char)c;
		else if(c < 0x800){
			out += (char)(0xC0 | c >> 6);
			out += (char)(0x80 | (c & 0x3F));
		}else if(c < 0x10000){
			out += (char)(0xE0 | c >> 12);
			out += (char)(0x80 | (c >> 6 & 0x3F));
			out += (char)(0x80 | (c & 0x3F));
		}else{
			out += (char)(0xF0 | c >> 18);
			out += (char)(0x80 | (c >> 12 & 0x3F));
			out += (char)(0x80 | (c >> 6 & 0x3F));
			out += (char)(0x80 | (c & 0x3F));
		}
	}
	bool Hex4(unsigned long &c)
	{
		char digits[5] = {};
		for(int i = 0; i < 4; i++){
			if(!strchr("0123456789abcdefABCDEF", at[i]) || !at[i]) return Fail();
			digits[i] = at[i];
		}
		c = strtoul(digits, nullptr, 16);
		at += 4;
		return true;
	}
	bool String(std::string &out)
	{
		if(*at != '"') return Fail();
		at++;
		for(;;){
			char c = *at++;
			if(!c || (unsigned char)c < 0x20) return Fail();
			if(c == '"') return true;
			if(c != '\\'){
				out += c;
				continue;
			}
			c = *at++;
			switch(c){
			case '"': case '\\': case '/': out += c; break;
			case 'b': out += '\b'; break;
			case 'f': out += '\f'; break;
			case 'n': out += '\n'; break;
			case 'r': out += '\r'; break;
			case 't': out += '\t'; break;
			case 'u': {
				unsigned long code, low;
				if(!Hex4(code)) return false;
				if(code >= 0xD800 && code < 0xDC00 && at[0] == '\\' && at[1] == 'u'){	// a surrogate pair
					at += 2;
					if(!Hex4(low)) return false;
					if(low >= 0xDC00 && low < 0xE000) code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
				}
				PutUtf8(out, code);
				break;
			}
			default: return Fail();
			}
		}
	}
	bool Value(Json &v, int depth)
	{
		if(depth > COOP_JSON_DEPTH) return Fail();
		Space();
		if(!at) return false;
		switch(*at){
		case '{':
		case '[': {
			bool object = *at == '{';
			char close = object ? '}' : ']';
			v.type = object ? Json::OBJECT : Json::ARRAY;
			at++;
			Space();
			if(*at == close){
				at++;
				return true;
			}
			for(;;){
				Space();
				if(object){
					v.keys.emplace_back();
					if(!String(v.keys.back())) return false;
					Space();
					if(*at++ != ':') return Fail();
				}
				v.items.emplace_back();
				if(!Value(v.items.back(), depth + 1)) return false;
				Space();
				if(*at == ','){
					at++;
					continue;
				}
				if(*at++ != close) return Fail();
				return true;
			}
		}
		case '"':
			v.type = Json::STRING;
			return String(v.text);
		case 't':
			v.type = Json::BOOL;
			v.boolean = true;
			return Literal("true");
		case 'f':
			v.type = Json::BOOL;
			return Literal("false");
		case 'n':
			v.type = Json::NUL;
			return Literal("null");
		default:
			if(!strchr("-0123456789", *at) || !*at) return Fail();
			v.type = Json::NUMBER;
			while(*at && strchr("+-.eE0123456789", *at)) v.text += *at++;
			return true;
		}
	}
};

static bool
JsonParse(const char *text, Json &out)
{
	JsonReader r = { text };
	if(!r.Value(out, 0)) return false;
	r.Space();
	return r.at && !*r.at;
}

static const std::string &
JsonText(const Json &object, const char *key)
{
	static const std::string none;
	const Json *v = object.Get(key);
	return v && v->type == Json::STRING ? v->text : none;
}

static bool
JsonTrue(const Json &object, const char *key)
{
	const Json *v = object.Get(key);
	return v && v->type == Json::BOOL && v->boolean;
}

bool
CoopUpdatePick(const char *json, const char *current, bool dev, const char *assetName, CoopRelease &out)
{
	Json list;
	if(!json || !JsonParse(json, list) || list.type != Json::ARRAY) return false;
	const Json *best = nullptr;
	std::string bestVersion;
	for(const Json &r : list.items){
		if(r.type != Json::OBJECT || JsonTrue(r, "draft")) continue;
		const std::string &tag = JsonText(r, "tag_name");
		if(!CoopVersionValid(tag.c_str())) continue;
		std::string version = tag[0] == 'v' || tag[0] == 'V' ? tag.substr(1) : tag;
		bool pre = JsonTrue(r, "prerelease") || CoopVersionIsPre(version.c_str());
		if(pre && !dev) continue;
		if(CoopVersionCompare(version.c_str(), current) <= 0) continue;
		if(best && CoopVersionCompare(version.c_str(), bestVersion.c_str()) <= 0) continue;
		best = &r;
		bestVersion = version;
	}
	if(!best) return false;
	out = CoopRelease();
	out.version = bestVersion;
	out.notes = JsonText(*best, "body");
	out.pageUrl = JsonText(*best, "html_url");
	out.prerelease = JsonTrue(*best, "prerelease") || CoopVersionIsPre(bestVersion.c_str());
	const Json *assets = best->Get("assets");
	if(assets && assets->type == Json::ARRAY) for(const Json &a : assets->items){
		if(a.type != Json::OBJECT) continue;
		const std::string &name = JsonText(a, "name"), &url = JsonText(a, "browser_download_url");
		if(url.compare(0, 8, "https://") != 0 && url.compare(0, 7, "http://") != 0) continue;
		if(name == assetName) out.assetUrl = url;
		if(name == COOP_UPDATE_SUMS_NAME) out.sumsUrl = url;
	}
	return true;
}

// ---- checksums
std::string
CoopSumsFind(const char *sums, const char *name)
{
	for(const char *line = sums; line && *line;){
		const char *end = strchr(line, '\n');
		std::string l(line, end ? (size_t)(end - line) : strlen(line));
		line = end ? end + 1 : nullptr;
		while(!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
		if(l.size() < 66 || (l[64] != ' ' && l[64] != '\t')) continue;
		std::string hex = l.substr(0, 64), file = l.substr(65);
		if(!file.empty() && (file[0] == ' ' || file[0] == '*')) file.erase(0, 1);	// text or binary mode mark
		if(file != name) continue;
		bool ok = true;
		for(char &c : hex){
			if(c >= 'A' && c <= 'F') c = (char)(c - 'A' + 'a');
			ok = ok && ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
		}
		if(ok) return hex;
	}
	return "";
}

// FIPS 180-4
#define SHA256_ROUNDS 64
static const uint32_t sha256K[SHA256_ROUNDS] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
	0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
	0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
	0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t
Rotr(uint32_t x, int n)
{
	return x >> n | x << (32 - n);
}

static void
Sha256Block(uint32_t h[8], const uint8_t *p)
{
	uint32_t w[SHA256_ROUNDS];
	for(int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
	for(int i = 16; i < SHA256_ROUNDS; i++){
		uint32_t s0 = Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ w[i - 15] >> 3;
		uint32_t s1 = Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ w[i - 2] >> 10;
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}
	uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
	for(int i = 0; i < SHA256_ROUNDS; i++){
		uint32_t t1 = k + (Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25)) + ((e & f) ^ (~e & g)) + sha256K[i] + w[i];
		uint32_t t2 = (Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
		k = g;
		g = f;
		f = e;
		e = d + t1;
		d = c;
		c = b;
		b = a;
		a = t1 + t2;
	}
	h[0] += a;
	h[1] += b;
	h[2] += c;
	h[3] += d;
	h[4] += e;
	h[5] += f;
	h[6] += g;
	h[7] += k;
}

std::string
CoopSha256Hex(const void *data, size_t len)
{
	uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	const uint8_t *p = (const uint8_t *)data;
	size_t whole = len / 64 * 64;
	for(size_t at = 0; at < whole; at += 64) Sha256Block(h, p + at);
	uint8_t tail[128] = {};
	size_t rest = len - whole;
	memcpy(tail, p + whole, rest);
	tail[rest] = 0x80;
	size_t tailLen = rest < 56 ? 64 : 128;
	uint64_t bits = (uint64_t)len * 8;
	for(int i = 0; i < 8; i++) tail[tailLen - 1 - i] = (uint8_t)(bits >> (8 * i));
	for(size_t at = 0; at < tailLen; at += 64) Sha256Block(h, tail + at);
	char hex[65];
	for(int i = 0; i < 8; i++) snprintf(hex + 8 * i, 9, "%08x", (unsigned)h[i]);
	return hex;
}

// ---- the download
static uint32_t
Read32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

#define PE_MACHINE_I386 0x14C
#define PE_CHARACTERISTIC_DLL 0x2000

bool
CoopLooksLikeDll32(const void *data, size_t len)
{
	const uint8_t *p = (const uint8_t *)data;
	if(len < 0x40 || p[0] != 'M' || p[1] != 'Z') return false;
	uint32_t pe = Read32(p + 0x3C);
	if(pe > len - 24 || memcmp(p + pe, "PE\0\0", 4) != 0) return false;
	unsigned machine = p[pe + 4] | p[pe + 5] << 8, flags = p[pe + 22] | p[pe + 23] << 8;
	return machine == PE_MACHINE_I386 && (flags & PE_CHARACTERISTIC_DLL);
}

std::string
CoopNotesPlain(const std::string &notes, size_t maxLen)
{
	std::string out;
	for(size_t at = 0; at < notes.size() && out.size() < maxLen;){
		size_t end = notes.find('\n', at);
		std::string line = notes.substr(at, end == std::string::npos ? std::string::npos : end - at);
		at = end == std::string::npos ? notes.size() : end + 1;
		while(!line.empty() && line.back() == '\r') line.pop_back();
		size_t hashes = line.find_first_not_of('#');
		if(hashes && hashes != std::string::npos && line[hashes] == ' ') line.erase(0, hashes + 1);
		std::string plain;
		for(size_t i = 0; i < line.size(); i++){
			if(line[i] == '`' || (line[i] == '*' && i + 1 < line.size() && line[i + 1] == '*')){
				if(line[i] == '*') i++;
				continue;
			}
			plain += line[i];
		}
		out += plain + "\r\n";
	}
	if(out.size() > maxLen){
		out.resize(maxLen);
		out += "...";
	}
	return out;
}
