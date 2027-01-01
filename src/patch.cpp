#include "patch.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

void Log(const char *fmt, ...);	// main.cpp

#define PATCH_MAX_CODE 24	// bytes of one patched site (a CallAt's longest original code)
#define PATCH_MAX_SITES 96	// sites one feature holds until End writes them
#define PATCH_MAX_REDIR_PENDING 96	// functions one feature takes at their callers until End writes them
#define PATCH_MAX_WRITES 1024	// every site written, remembered for the audit
#define PATCH_MAX_ENTRIES 256	// functions hooked at their callers, remembered for the audit
#define PATCH_MAX_SECTIONS 16	// sections of the exe's image
#define PATCH_NAME_LEN 64	// the name of a module that changed a site

namespace patch {

// ---- the exe as it is on disk: the original's bytes

static uint8_t *disk;	// the file, read once (no static constructors: this runs inside DllMain)
static size_t diskSize;
static bool diskRead;

static void ReadDisk(void)
{
	diskRead = true;
	wchar_t wpath[MAX_PATH];
	if(!GetModuleFileNameW(nullptr, wpath, MAX_PATH)) return;
	FILE *f = _wfopen(wpath, L"rb");
	if(!f){
		Log("[COOP] patch: cannot read the game exe: another mod's changes cannot be told from the original's");
		return;
	}
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	disk = n > 0 ? (uint8_t *)malloc(n) : nullptr;
	if(disk && fread(disk, 1, n, f) == (size_t)n) diskSize = n; else { free(disk); disk = nullptr; }
	fclose(f);
}

// the original's `len` bytes at `at`, or nil when not known (not in the exe's image, or the file unreadable)
static const uint8_t *Original(uintptr_t at, size_t len)
{
	if(!diskRead) ReadDisk();
	if(!disk) return nullptr;
	uint8_t *base = (uint8_t *)GetModuleHandleA(nullptr);
	IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
	uintptr_t rva = at - (uintptr_t)base;
	for(int i = 0; i < nt->FileHeader.NumberOfSections; i++, s++){
		if(rva < s->VirtualAddress || rva + len > s->VirtualAddress + s->SizeOfRawData) continue;
		size_t off = s->PointerToRawData + (rva - s->VirtualAddress);
		return off + len <= diskSize ? disk + off : nullptr;
	}
	return nullptr;
}

static bool Pristine(uintptr_t at, size_t len)
{
	const uint8_t *o = Original(at, len);
	if(o) return memcmp(o, (void *)at, len) == 0;
	const uint8_t *p = (const uint8_t *)at;
	return !(p[0] == 0xE9 || (p[0] == 0xFF && p[1] == 0x25) || (p[0] == 0x68 && p[5] == 0xC3));
}

// the module an address lies in ("gta3.exe", "SilentPatchIII.asi"), for the log
static const char *ModuleOf(uintptr_t a)
{
	static char name[MAX_PATH];
	HMODULE m;
	if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m))
		return "no module";
	if(!GetModuleFileNameA(m, name, sizeof(name))) return "a module";
	const char *s = strrchr(name, '\\');
	return s ? s + 1 : name;
}

static bool Ours(uintptr_t a)
{
	HMODULE m, me;
	return GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m)
		&& GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&Ours, &me)
		&& m == me;
}

static void Hex(char *out, const void *p, size_t len)
{
	for(size_t i = 0; i < len; i++) sprintf(out + 3*i, "%02X ", ((const uint8_t *)p)[i]);
	out[len ? 3*len - 1 : 0] = 0;
}

// ---- writing, now or at the end of a feature

static void Write(uintptr_t at, const void *src, size_t len)
{
	DWORD old;
	VirtualProtect((void *)at, len, PAGE_EXECUTE_READWRITE, &old);
	memcpy((void *)at, src, len);
	VirtualProtect((void *)at, len, old, &old);
	FlushInstructionCache(GetCurrentProcess(), (void *)at, len);
}

struct Pending { uintptr_t at; uint8_t bytes[PATCH_MAX_CODE]; size_t len; };
static Pending pending[PATCH_MAX_SITES];	// one feature's sites
static int npending;
static const char *feature;	// open feature, nil outside one
static bool featureCore, featureFailed;
static bool coreFailed;	// a core feature ended so
static char changedBy[PATCH_NAME_LEN];	// who changed the failed site, when another mod did
// Hook's functions taken at their callers: fn -> hook, hashed by address (Redirect runs on every engine call); the open feature's
// wait in redirPending until End writes its sites
enum { NREDIR = 256 };
static uintptr_t redirFrom[NREDIR], redirTo[NREDIR];
static int nredir;
static uintptr_t redirPending[PATCH_MAX_REDIR_PENDING][2];
static int nredirPending;
static void AddRedirect(uintptr_t fn, uintptr_t to)
{
	if(nredir >= NREDIR / 2){
		Log("[COOP] patch: over %d functions hooked at their callers: 0x%08X is not redirected", NREDIR / 2, (unsigned)fn);
		return;
	}
	unsigned h = (fn >> 4) % NREDIR;
	while(redirFrom[h] && redirFrom[h] != fn) h = (h + 1) % NREDIR;
	if(!redirFrom[h]) nredir++;
	redirFrom[h] = fn;
	redirTo[h] = to;
}
uintptr_t Redirect(uintptr_t fn)
{
	if(!nredir) return fn;
	for(unsigned h = (fn >> 4) % NREDIR; redirFrom[h]; h = (h + 1) % NREDIR) if(redirFrom[h] == fn) return redirTo[h];
	return fn;
}
static int featureChained, featureEntries, featureSites;	// Hook: entries, functions taken at their callers

void Begin(const char *name, bool core)
{
	feature = name;
	featureCore = core;
	featureFailed = false;
	changedBy[0] = 0;
	featureChained = featureEntries = featureSites = 0;
	npending = 0;
	nredirPending = 0;
	// test: features left out ("a,b": each one whose name contains a listed part; core ones too), to find which one breaks something
	if(const char *off = TestEnv("COOP_PATCHOFF")){
		for(const char *p = off; *p; ){
			const char *e = strchr(p, ',');
			size_t n = e ? (size_t)(e - p) : strlen(p);
			for(const char *f = name; n && *f && !featureFailed; f++) if(!strncmp(f, p, n)) featureFailed = true;
			p += n + (e ? 1 : 0);
		}
		if(featureFailed) Log("[COOP] patch: %s left out (COOP_PATCHOFF)", name);
	}
}

static const char *Counts(void)
{
	static char b[80];
	snprintf(b, sizeof(b), "; %d function%s hooked at the callers, %d at the entry", featureSites, featureSites == 1 ? "" : "s",
		featureEntries);
	return b;
}

// every site written, with its bytes: Audit names those another mod wrote over later
struct Written { uintptr_t at; uint8_t bytes[8]; uint8_t len; const char *feature; };
static Written written[PATCH_MAX_WRITES];
static uintptr_t RelTarget(uintptr_t at);
static uintptr_t BranchTarget(uintptr_t at);
static int nwritten;
static void Remember(uintptr_t at, const void *src, size_t len)
{
	int i = 0;
	while(i < nwritten && written[i].at != at) i++;	// written again (a feature of ours chained onto our own): its newest bytes
	if(i == PATCH_MAX_WRITES || len < 4) return;
	if(i == nwritten) nwritten++;
	Written &w = written[i];
	w.at = at;
	w.len = len < 8 ? (uint8_t)len : 8;
	memcpy(w.bytes, src, w.len);
	w.feature = feature ? feature : "unchecked";
}

// functions Hook took at the callers
static uintptr_t entries[PATCH_MAX_ENTRIES];
static const char *entryFeature[PATCH_MAX_ENTRIES];
static int nentries;

int Audit(void)
{
	int lost = 0;
	for(int i = 0; i < nentries; i++) if(entries[i] && !Pristine(entries[i], 5)){
		const uint8_t *p = (const uint8_t *)entries[i];
		uintptr_t now = p[0] == 0xE9 ? RelTarget(entries[i]) : p[0] == 0xFF && p[1] == 0x25 ? **(uintptr_t **)(entries[i] + 2) : 0;
		Log("[COOP] patch: %s: 0x%08X's entry was changed after us by %s (theirs runs inside ours)",
			entryFeature[i], (unsigned)entries[i], now ? ModuleOf(now) : "another mod");
		entries[i] = 0;
	}
	for(int i = 0; i < nwritten; i++){
		Written &w = written[i];
		if(!memcmp((void *)w.at, w.bytes, w.len)) continue;
		uintptr_t now = BranchTarget(w.at);
		Log("[COOP] patch: %s: 0x%08X was changed after us by %s: ours may be cut out",
			w.feature, (unsigned)w.at, now ? ModuleOf(now) : "another mod");
		memcpy(w.bytes, (void *)w.at, w.len);	// said once
		lost++;
	}
	return lost;
}

bool End(void)
{
	bool ok = !featureFailed;
	if(!ok && featureCore) coreFailed = true;
	if(ok) for(int i = 0; i < npending; i++){
		Write(pending[i].at, pending[i].bytes, pending[i].len);
		Remember(pending[i].at, pending[i].bytes, pending[i].len);
	}
	if(ok) for(int i = 0; i < nredirPending; i++) AddRedirect(redirPending[i][0], redirPending[i][1]);
	if(ok) Log("[COOP] patch: %s in (%d site%s%s%s)", feature, npending, npending == 1 ? "" : "s",
		featureChained ? ", chained onto another mod's hooks" : "", featureSites || featureEntries ? Counts() : "");
	else if(changedBy[0] && !strncmp(feature, "fix: ", 5))
		Log("[COOP] patch: %s skipped: already changed by %s, left to it (not an error)", feature, changedBy);
	else Log("[COOP] patch: %s%s OFF: none of its %d sites written", featureCore ? "core feature " : "", feature, npending);
	npending = 0;
	nredirPending = 0;
	feature = nullptr;
	return ok;
}

bool CoreFailed(void) { return coreFailed; }

const char *Changer(void)
{
	// a branch that leads into the game's own code says nothing about whose it is
	bool named = strcmp(changedBy, "another mod") && strcmp(changedBy, "a module") && strcmp(changedBy, ModuleOf((uintptr_t)GetModuleHandleA(nullptr)));
	return named ? changedBy : "";
}

static void Put(uintptr_t at, const void *src, size_t len)
{
	if(!feature){
		Write(at, src, len);
		Remember(at, src, len);
		return;
	}
	if(npending == PATCH_MAX_SITES){
		Log("[COOP] patch: %s has over %d sites", feature, PATCH_MAX_SITES);
		featureFailed = true;
		return;
	}
	Pending &p = pending[npending++];
	p.at = at;
	p.len = len;
	memcpy(p.bytes, src, len);
}

static void Fail(uintptr_t at, const char *why, size_t len)
{
	char now[80];
	Hex(now, (void *)at, len < PATCH_MAX_CODE ? len : PATCH_MAX_CODE);
	Log("[COOP] patch: %s: 0x%08X %s (reads %s)", feature ? feature : "unchecked", (unsigned)at, why, now);
	featureFailed = true;
}

// who changed `len` bytes at `at`: the module its branch or pointer leads to, when it is one
static void NoteChanger(uintptr_t at, size_t len)
{
	if(Pristine(at, len)) return;
	const uint8_t *p = (const uint8_t *)at;
	uintptr_t target = len >= 5 && (p[0] == 0xE8 || p[0] == 0xE9) ? RelTarget(at) : len == 4 ? *(uintptr_t *)at : 0;
	const char *m = target ? ModuleOf(target) : "another mod";
	snprintf(changedBy, sizeof(changedBy), "%s", strcmp(m, "no module") ? m : "another mod");
}

static void Chained(uintptr_t at, uintptr_t target)
{
	Log("[COOP] patch: %s: 0x%08X is already hooked by %s (0x%08X): ours runs around it",
		feature ? feature : "unchecked", (unsigned)at, ModuleOf(target), (unsigned)target);
	featureChained++;
}

static void Rel32(uint8_t *code, uintptr_t at, uint8_t op, const void *to)
{
	code[0] = op;
	int32_t rel = (int32_t)((uintptr_t)to - (at + 5));
	memcpy(code + 1, &rel, 4);
}

static uintptr_t
RelTarget(uintptr_t at)
{
	int32_t rel;
	memcpy(&rel, (void *)(at + 1), 4);
	return at + 5 + rel;
}

// where the call or jmp at `at` leads (rel32 E8/E9, or the pointer behind FF 15/FF 25); 0 when it is neither
static uintptr_t
BranchTarget(uintptr_t at)
{
	const uint8_t *p = (const uint8_t *)at;
	if(p[0] == 0xE8 || p[0] == 0xE9) return RelTarget(at);
	if(p[0] == 0xFF && (p[1] == 0x15 || p[1] == 0x25)) return **(uintptr_t **)(at + 2);
	return 0;
}

// ---- the patches

void Bytes(uintptr_t at, const void *src, size_t len) { Write(at, src, len); }

bool Untouched(uintptr_t at, size_t len)
{
	if(Pristine(at, len)) return true;
	NoteChanger(at, len);
	Fail(at, "was already changed", len);
	return false;
}

uintptr_t Call(uintptr_t at, const void *to)
{
	const uint8_t *p = (const uint8_t *)at;
	bool rel = p[0] == 0xE8 || p[0] == 0xE9, mem = p[0] == 0xFF && (p[1] == 0x15 || p[1] == 0x25);
	if(!rel && !mem){
		NoteChanger(at, 5);
		Fail(at, "is not a call or jmp", 6);
		return 0;
	}
	size_t len = rel ? 5 : 6;
	uintptr_t was = BranchTarget(at);
	if(!Pristine(at, len)) Chained(at, was);
	// a tail jmp of the original's own must stay one (a call would come back into the bytes after it)
	const uint8_t *o = Original(at, 2);
	bool jmp = o && (o[0] == 0xE9 || (o[0] == 0xFF && o[1] == 0x25));
	uint8_t code[6];
	Rel32(code, at, jmp ? 0xE9 : 0xE8, to);
	code[5] = 0x90;
	Put(at, code, len);
	return was;
}

uintptr_t Retake(uintptr_t at, const void *to)
{
	uintptr_t now = BranchTarget(at);
	if(now == (uintptr_t)to) return 0;
	Log("[COOP] patch: %s: 0x%08X was hooked after us by %s (0x%08X), ours left out: taken back, ours runs around it",
		feature ? feature : "unchecked", (unsigned)at, now ? ModuleOf(now) : "another mod", (unsigned)now);
	return Call(at, to);
}

bool Leads(uintptr_t fn, const void *to) { return *(const uint8_t *)fn == 0xE9 && RelTarget(fn) == (uintptr_t)to; }

void Again(uintptr_t fn, const void *to)
{
	if(Leads(fn, to)) return;
	uint8_t code[5];
	Rel32(code, fn, 0xE9, to);
	Write(fn, code, 5);
}

// trampolines share 64 KB blocks: VirtualAlloc reserves whole 64 KB of address space per call, however few bytes are asked
static uint8_t *trampBlock;
static size_t trampUsed;
enum { TRAMP_BLOCK = 0x10000 };
static uint8_t *Trampoline(size_t len)
{
	len = (len + 15) & ~(size_t)15;
	if(!trampBlock || trampUsed + len > TRAMP_BLOCK){
		uint8_t *b = (uint8_t *)VirtualAlloc(nullptr, TRAMP_BLOCK, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
		if(!b) return nullptr;
		trampBlock = b;
		trampUsed = 0;
	}
	uint8_t *t = trampBlock + trampUsed;
	trampUsed += len;
	return t;
}

void *Detour(uintptr_t fn, const void *to, size_t len)
{
	const uint8_t *p = (const uint8_t *)fn;
	bool pristine = Pristine(fn, len), rel = !pristine && p[0] == 0xE9;
	bool abs = !pristine && !rel && ((p[0] == 0xFF && p[1] == 0x25) || (p[0] == 0x68 && p[5] == 0xC3));
	if(!pristine && !rel && !abs){
		Fail(fn, "was changed by another mod, not with a jump: left alone", len);
		return nullptr;
	}
	uint8_t *t = Trampoline(pristine ? len + 5 : 6);
	if(!t){
		Fail(fn, "has no trampoline: memory for it could not be allocated", len);
		return nullptr;
	}
	if(pristine){	// the original's prologue: it moves to the trampoline, which jumps back after it
		memcpy(t, p, len);
		Rel32(t + len, (uintptr_t)t + len, 0xE9, (void *)(fn + len));
	}else if(rel){	// another mod's jump: the trampoline goes where it went (that mod's hook, which runs the original)
		uintptr_t target = RelTarget(fn);
		Rel32(t, (uintptr_t)t, 0xE9, (void *)target);
		Chained(fn, target);
	}else{	// jmp [abs] or push abs; ret: absolute, it moves as it is
		memcpy(t, p, 6);
		Chained(fn, p[0] == 0x68 ? *(uint32_t *)(fn + 1) : **(uint32_t **)(fn + 2));
	}
	uint8_t code[5];
	Rel32(code, fn, 0xE9, to);
	Put(fn, code, 5);
	return t;
}

// the original's executable sections, for the reference scan
struct Section { uintptr_t va; const uint8_t *bytes; size_t len; bool code; };
static int Sections(Section *out, int max)
{
	if(!diskRead) ReadDisk();
	if(!disk) return 0;
	uint8_t *base = (uint8_t *)GetModuleHandleA(nullptr);
	IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
	int n = 0;
	for(int i = 0; i < nt->FileHeader.NumberOfSections && n < max; i++, s++){
		if(s->PointerToRawData + s->SizeOfRawData > diskSize || !s->SizeOfRawData) continue;
		out[n++] = { (uintptr_t)base + s->VirtualAddress, disk + s->PointerToRawData, s->SizeOfRawData,
			(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0 };
	}
	return n;
}

void *Hook(uintptr_t fn, const void *to, size_t len, int most)
{
	enum { MAXREF = 16 };
	uintptr_t sites[MAXREF], slots[MAXREF];
	int nsites = 0, nslots = 0;
	const char *why = nullptr;
	Section sec[PATCH_MAX_SECTIONS];
	int nsec = Sections(sec, PATCH_MAX_SECTIONS);
	if(!nsec) why = "the exe file could not be read";
	// test: every Hook an entry detour (1), or those at the listed hex addresses ("439500,44fd90"); TestEnv is nil in a release build
	if(const char *e = TestEnv("COOP_ENTRYHOOKS")){
		if(!strcmp(e, "1")) why = "COOP_ENTRYHOOKS";
		for(const char *p = e; *p && !why; p++) if((p == e || p[-1] == ',') && strtoul(p, nullptr, 16) == fn) why = "COOP_ENTRYHOOKS";
	}
	for(int k = 0; k < nsec && !why; k++){
		const uint8_t *b = sec[k].bytes;
		size_t n = sec[k].len;
		uintptr_t va = sec[k].va;
		for(size_t i = 0; i + 4 <= n && !why; i++){
			uint32_t v;
			memcpy(&v, b + i, 4);
			if(v == fn){	// an absolute reference: a vtable slot in data, a push or mov in code
				if(sec[k].code || (va + i) % 4) why = "an absolute reference in code";
				else if(nslots == MAXREF) why = "too many pointers";
				else slots[nslots++] = va + i;
			}
			if(!sec[k].code) continue;
			if(i >= 1 && (b[i-1] == 0xE8 || b[i-1] == 0xE9) && va + i + 4 + (int32_t)v == fn){
				if(nsites == MAXREF) why = "too many callers";
				else sites[nsites++] = va + i - 1;
			}
			if(i >= 1 && b[i-1] == 0x0F && (b[i] & 0xF0) == 0x80 && i + 5 <= n){
				int32_t r;
				memcpy(&r, b + i + 1, 4);
				if(va + i + 5 + r == fn) why = "a conditional jump to it";
			}
			if((b[i] == 0xEB || (b[i] & 0xF0) == 0x70) && i + 2 <= n && va + i + 2 + (int8_t)b[i+1] == fn) why = "a short jump to it";
		}
	}
	if(!why && nsites + nslots == 0) why = "no reference found";
	if(!why && nsites > most) why = "too many callers";
	for(int i = 0; i < nsites && !why; i++) if(!Pristine(sites[i], 5))
		why = Ours(RelTarget(sites[i])) ? "one of its calls carries a hook of ours" : "another mod hooked one of its calls";
	for(int i = 0; i < nslots && !why; i++) if(*(uintptr_t *)slots[i] != fn) why = "another mod changed one of its pointers";
	if(why){
		if(!strncmp(why, "another mod", 11))
			Log("[COOP] patch: %s: 0x%08X: %s, its entry is hooked instead", feature ? feature : "unchecked", (unsigned)fn, why);
		else featureEntries++;
		return Detour(fn, to, len);
	}
	featureSites++;
	if(nentries < PATCH_MAX_ENTRIES){
		entryFeature[nentries] = feature ? feature : "unchecked";
		entries[nentries++] = fn;
	}
	else
		Log("[COOP] patch: %s: over 256 functions hooked at their callers: 0x%08X is left out of the audit",
			feature ? feature : "unchecked", (unsigned)fn);
	for(int i = 0; i < nsites; i++){
		uint8_t code[5];
		Rel32(code, sites[i], *(uint8_t *)sites[i], to);
		Put(sites[i], code, 5);
	}
	for(int i = 0; i < nslots; i++) Put(slots[i], &to, 4);
	if(!feature) AddRedirect(fn, (uintptr_t)to);	// written at once
	else if(nredirPending < PATCH_MAX_REDIR_PENDING){
		redirPending[nredirPending][0] = fn;
		redirPending[nredirPending][1] = (uintptr_t)to;
		nredirPending++;
	}
	else{
		Log("[COOP] patch: %s has over %d functions hooked at their callers", feature, PATCH_MAX_REDIR_PENDING);
		featureFailed = true;
	}
	return (void *)fn;
}

bool Jump(uintptr_t fn, const void *to)
{
	if(!Pristine(fn, 5)){
		uintptr_t target = *(uint8_t *)fn == 0xE9 ? RelTarget(fn) : 0;
		Log("[COOP] patch: 0x%08X is replaced by %s too", (unsigned)fn, target ? ModuleOf(target) : "another mod");
		NoteChanger(fn, 5);
		Fail(fn, "was changed by another mod: replacing it would cut that mod off", 5);
		return false;
	}
	uint8_t code[5];
	Rel32(code, fn, 0xE9, to);
	Put(fn, code, 5);
	return true;
}

bool CallAt(uintptr_t at, const void *to, const char *was, size_t len)
{
	if(len < 5 || len > PATCH_MAX_CODE){
		Fail(at, "CallAt: length out of 5-24", 5);
		return false;
	}
	if(memcmp((void *)at, was, len) != 0){
		uint8_t b = *(uint8_t *)at;
		if(b == 0xE8 || b == 0xE9) Log("[COOP] patch: 0x%08X leads to %s", (unsigned)at, ModuleOf(RelTarget(at)));
		NoteChanger(at, len);
		Fail(at, "is not the original's code", len);
		return false;
	}
	uint8_t code[PATCH_MAX_CODE];
	memset(code, 0x90, sizeof(code));
	Rel32(code, at, 0xE8, to);
	Put(at, code, len);
	return true;
}

bool Pointer(uintptr_t at, uintptr_t was, const void *to)
{
	uintptr_t now = *(uintptr_t *)at;
	if(now != was){
		Log("[COOP] patch: pointer 0x%08X leads to %s", (unsigned)at, ModuleOf(now));
		NoteChanger(at, 4);
		Fail(at, "does not hold the original's pointer", 4);
		return false;
	}
	Put(at, &to, 4);
	return true;
}

}
