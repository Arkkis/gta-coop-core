// What the two games' data and mods hold: hashes of the data files and the mod list, exchanged as events once a link is up;
// a difference warns on both screens, never refuses.
#include "coop_internal.h"

// test switches, read once (release reads none: TestEnv): a content hash or mod list that differs from the other side's

static const bool fakeContent = TestEnv("COOP_FAKECONTENT") != nil;
static const char *const fakeMod = TestEnv("COOP_FAKEMOD");

// ---------------------------------------------------------------- what the two games' data holds: a difference warns, never refuses
enum { CONTENT_FILES = 6 };
static const char *const contentFiles[CONTENT_FILES] = { "data/handling.cfg", "data/default.ide", "data/weapon.dat", "data/ped.dat",
	"data/object.dat", "models/gta3.dir" };
// FNV-1a of a text file less its CRs (the same file checked out on another system); of the image directory the sum of each entry's
// own hash (name and size; an image rebuilt in another order holds the same). 0: not found
static uint32
ContentHash(int i)
{
	FILE *f = fopen(contentFiles[i], "rb");
	if(!f) return 0;
	uint32 h = 2166136261u, sum = 0;
	if(strstr(contentFiles[i], ".dir")){
		struct { uint32 offset, size; char name[24]; } e;
		while(fread(&e, sizeof(e), 1, f) == 1){
			uint32 k = 2166136261u;
			for(int c = 0; c < (int)sizeof(e.name) && e.name[c]; c++) k = (k ^ (uint8)tolower(e.name[c])) * 16777619u;
			sum += (k ^ e.size) * 16777619u;
		}
		h = sum;
	}else
		for(int c = fgetc(f); c != EOF; c = fgetc(f)) if(c != '\r') h = (h ^ (uint8)c) * 16777619u;
	fclose(f);
	return h ? h : 1;
}
static uint32
MyContent(int i)
{
	static uint32 h[CONTENT_FILES];
	static bool read;
	if(!read){
		read = true;
		for(int k = 0; k < CONTENT_FILES; k++) h[k] = ContentHash(k);
		// test only: this game's handling.cfg reads as another
		if(fakeContent) h[0] ^= 2;
	}
	return h[i];
}
static void SendMods(void);
void
SendContent(void)
{
	for(int part = 0; part < CONTENT_FILES/3; part++){
		CoopEvent e = {};
		e.kind = EV_CONTENT;
		e.game.what = part;
		for(int k = 0; k < 3; k++) e.game.i[k] = (int32)MyContent(part*3 + k);
		QueueEvent(e);
	}
	SendMods();
}
// the mods each game runs (GameMods): one that only one side has or that differs warns on both screens (a mod on one side only can give the
// guest other cars than the host's world)
enum { MAX_MODS = 32 };
static int
MyMods(CoopMod *&list)
{
	static CoopMod m[MAX_MODS];
	static int n = -1;
	if(n < 0){
		n = GameMods(m, MAX_MODS);
		// test only: a mod this game alone runs
		if(const char *fake = fakeMod) if(n < MAX_MODS){
			memset(&m[n], 0, sizeof(m[n]));
			snprintf(m[n].name, sizeof(m[n].name), "%s", fake);
			m[n].hash = 1;
			n++;
		}
		for(int i = 0; i < n; i++) printf("[COOP] mod: %s (%08x)\n", m[i].name, m[i].hash);
	}
	list = m;
	return n;
}
static void
SendMods(void)
{
	CoopMod *m;
	int n = MyMods(m);
	for(int i = 0; i < (n ? n : 1); i++){
		CoopEvent e = {};
		e.kind = EV_MODS;
		e.game.what = i | n << 8;
		// i[1], i[2], f[0..2]: 20 contiguous bytes
		if(n){
			e.game.i[0] = (int32)m[i].hash;
			memcpy(&e.game.i[1], m[i].name, sizeof(m[i].name));
		}
		QueueEvent(e);
	}
}
// the warning gets " LABEL: list." when the list has something in it
static void
AppendWarn(char *t, size_t size, const char *label, const char *list)
{
	size_t l = strlen(t);
	if(list[0]) snprintf(t + l, size - l, " %s: %s.", label, list);
}
void
ApplyMods(const EvGame &g)
{
	// the other game's list as its parts arrive: each round writes every entry in order before the last part reads them (the channel is in
	// order and restarts with the link), so nothing of an earlier link is read
	static CoopMod theirs[MAX_MODS];
	int i = g.what & 255, n = Min((g.what >> 8) & 255, (int)MAX_MODS);
	if(n && i < n){
		theirs[i].hash = (uint32)g.i[0];
		memcpy(theirs[i].name, &g.i[1], sizeof(theirs[i].name));
		theirs[i].name[sizeof(theirs[i].name) - 1] = 0;
	}
	if(n && i != n - 1) return;
	CoopMod *mine;
	int m = MyMods(mine);
	char onlyHere[160] = "", onlyThere[160] = "", differ[160] = "";
	CoopNamedHash a[MAX_MODS], b[MAX_MODS];
	for(int k = 0; k < m; k++){
		a[k].name = mine[k].name;
		a[k].hash = mine[k].hash;
	}
	for(int k = 0; k < n; k++){
		b[k].name = theirs[k].name;
		b[k].hash = theirs[k].hash;
	}
	if(CoopModDiff(a, m, b, n, onlyHere, onlyThere, differ, sizeof(onlyHere))){
		printf("[COOP] mods: the same as the other game's (%d)\n", m);
		return;
	}
	printf("[COOP] mods: differ from the other game's: only here [%s], only there [%s], not the same [%s]\n", onlyHere, onlyThere, differ);
	char t[512] = "CO-OP WARNING: THE TWO GAMES RUN DIFFERENT MODS OR MOD SETTINGS. BOTH PLAYERS NEED THE SAME.";
	AppendWarn(t, sizeof(t), "ONLY THIS GAME", onlyHere);
	AppendWarn(t, sizeof(t), "ONLY THE OTHER GAME", onlyThere);
	AppendWarn(t, sizeof(t), "NOT THE SAME", differ);
	Say(t);
}

void
ApplyContent(const EvGame &g)
{
	// one round's differences, cleared at its first part: nothing of an earlier link is read
	static char differ[200];
	if(g.what < 0 || g.what >= CONTENT_FILES/3) return;
	if(g.what == 0) differ[0] = 0;
	uint32 theirs[3], mine[3];
	for(int k = 0; k < 3; k++){
		theirs[k] = (uint32)g.i[k];
		mine[k] = MyContent(g.what*3 + k);
	}
	CoopContentDiff(theirs, mine, 3, contentFiles + g.what*3, differ, sizeof(differ));
	if(g.what != CONTENT_FILES/3 - 1) return;
	if(!differ[0]){
		printf("[COOP] content: the same data as the other game's\n");
		return;
	}
	printf("[COOP] content: differs from the other game's: %s\n", differ);
	char t[256];
	snprintf(t, sizeof(t), "CO-OP WARNING: GAME DATA DIFFERS (%s). THINGS MAY NOT MATCH.", differ);
	Say(t);
}
