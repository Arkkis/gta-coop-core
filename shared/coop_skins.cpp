// The player's skin: coop*.ini's [player] skin names a players/<name>/ folder (a .dff and a .txd); the player wears it, and every folder
// here is a model the other player's avatar can wear. Only the name travels (the outfit in the packets): a skin without its folder on
// this machine shows as the game's own player model.
#include "coop_internal.h"
#include "Directory.h"
#include "CdStream.h"

enum { SKIN_NAME = 16, MAX_SKINS = 8, SKIN_PATH = 64 };
static char localSkin[SKIN_NAME] = "player";	// "player": the game's own model
static bool localSkinHere;	// its folder was loaded: the player wears it
static bool skinGaveUp, skinWaiting;
struct SkinFolder {
	char name[SKIN_NAME];
	char files[2][SKIN_PATH];	// the .dff and the .txd, from the game folder
};
static SkinFolder skins[MAX_SKINS];
static int numSkins;
// the stream images added for the skins (the game may run its streaming's start again: each file is opened once)
struct SkinImageFile {
	char path[SKIN_PATH];
	int image;
};
static SkinImageFile images[MAX_CDIMAGES];
static int numImages;

static bool
SkinNameOk(const char *s)	// a folder name: letters, digits, _ and -
{
	int n = (int)strlen(s);
	if(n < 1 || n >= SKIN_NAME) return false;
	for(int i = 0; i < n; i++){
		char c = s[i];
		if(!isalnum((unsigned char)c) && c != '_' && c != '-') return false;
	}
	return true;
}

static void
Lower(char *s) { for(; *s; s++) *s = (char)tolower((unsigned char)*s); }

static bool
HasExt(const char *file, const char *ext)
{
	size_t n = strlen(file);
	return n > 4 && !_stricmp(file + n - 4, ext);
}

static void
ScanSkin(const char *name)	// one folder: <name>.dff + <name>.txd, or else the first .dff and .txd in it
{
	if(numSkins >= MAX_SKINS) return;
	char dir[SKIN_PATH], list[32][SKIN_PATH], first[2][SKIN_PATH] = { "", "" }, named[2][SKIN_PATH] = { "", "" };
	snprintf(dir, sizeof(dir), "players/%s", name);
	int n = CoopListDir(dir, false, list, 32);
	for(int i = 0; i < n; i++){
		int k = HasExt(list[i], ".dff") ? 0 : HasExt(list[i], ".txd") ? 1 : -1;
		char path[SKIN_PATH];
		if(k < 0 || snprintf(path, sizeof(path), "%s/%s", dir, list[i]) >= (int)sizeof(path)) continue;
		if(!first[k][0]) snprintf(first[k], SKIN_PATH, "%s", path);
		if(strlen(list[i]) == strlen(name) + 4 && !_strnicmp(list[i], name, strlen(name))) snprintf(named[k], SKIN_PATH, "%s", path);
	}
	auto &s = skins[numSkins];
	for(int k = 0; k < 2; k++) snprintf(s.files[k], SKIN_PATH, "%s", named[0][0] && named[1][0] ? named[k] : first[k]);
	if(!s.files[0][0] || !s.files[1][0]){
		printf("[COOP] skin: players/%s has no .dff and .txd (paths under %d characters): skipped\n", name, SKIN_PATH);
		return;
	}
	snprintf(s.name, SKIN_NAME, "%s", name);
	Lower(s.name);
	numSkins++;
}

static void
ScanSkins(void)	// the ini's skin first (the stream images run out after a few), then the rest in the order the folder lists them
{
	if(strcmp(localSkin, "player")) ScanSkin(localSkin);
	char list[64][SKIN_PATH];
	int n = CoopListDir("players", true, list, 64);
	for(int i = 0; i < n; i++){
		char name[SKIN_NAME];
		if(strlen(list[i]) >= sizeof(name)) continue;
		snprintf(name, sizeof(name), "%s", list[i]);
		Lower(name);
		if(SkinNameOk(name) && strcmp(name, "player") && strcmp(name, localSkin)) ScanSkin(name);
	}
}

static int32
FileSectors(const char *path)
{
	FILE *f = fopen(path, "rb");
	if(!f) return -1;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fclose(f);
	return (int32)((n + CDSTREAM_SECTOR_SIZE - 1) / CDSTREAM_SECTOR_SIZE);
}

static int
SkinImage(const char *path, bool add)	// its stream image (-1: none yet, or it did not open)
{
	for(int i = 0; i < numImages; i++) if(!_stricmp(images[i].path, path)) return images[i].image;
	if(!add || numImages >= MAX_CDIMAGES || !CdStreamAddImage(path)) return -1;
	snprintf(images[numImages].path, SKIN_PATH, "%s", path);
	images[numImages].image = gNumImages - 1;
	return images[numImages++].image;
}

static void
AddSpecial(const char *name, uint32 posn, uint32 sectors)	// a special model's directory entry (names are kept without extension)
{
	CDirectory *dir = CStreaming::ms_pExtraObjectsDir;
	if(dir->numEntries >= dir->maxEntries) return;
	CDirectory::DirectoryInfo di;
	memset(&di, 0, sizeof(di));
	di.offset = posn;
	di.size = sectors;
	snprintf(di.name, sizeof(di.name), "%s", name);
	dir->AddItem(di);
}

// each file its own stream image (one entry, at sector 0): the .dff a special model, the .txd a texture dictionary, both named <name>
static bool
AddSkin(const char *name, char (*files)[SKIN_PATH])
{
	int32 sectors[2] = { FileSectors(files[0]), FileSectors(files[1]) };
	int newImages = (SkinImage(files[0], false) < 0) + (SkinImage(files[1], false) < 0);
	CDirectory *dir = CStreaming::ms_pExtraObjectsDir;
	const char *why = sectors[0] <= 0 || sectors[1] <= 0 ? "a file is empty or missing"
		: gNumImages + newImages > MAX_CDIMAGES ? "no stream image left (the game has 8)"
		: dir->numEntries >= dir->maxEntries ? "no special model entry left" : nil;
	if(why){
		printf("[COOP] skin %s not loaded: %s\n", name, why);
		return false;
	}
	int img[2] = { SkinImage(files[0], true), SkinImage(files[1], true) };
	if(img[0] < 0 || img[1] < 0){
		printf("[COOP] skin %s not loaded: its files did not open\n", name);
		return false;
	}
	if(!HaveSpecial(name)) AddSpecial(name, (uint32)img[0] << 24, sectors[0]);
	int txd = CTxdStore::FindTxdSlot(name);
	if(txd == -1) txd = CTxdStore::AddTxdSlot(name);
	CStreamingInfo &ti = CStreaming::ms_aInfoForModel[txd + STREAM_OFFSET_TXD];
	ti.cdPosn = (uint32)img[1] << 24;
	ti.cdSize = sectors[1];
	for(int k = 0; k < 2; k++) if((uint32)sectors[k] > CStreaming::ms_streamingBufferSize) CStreaming::ms_streamingBufferSize = sectors[k];
	printf("[COOP] skin %s: %s, %s\n", name, files[0], files[1]);
	return true;
}

// CStreaming::Init, after its directory is read and before it sizes the streaming buffer to the largest file (the game's hook)
void
CCoop::LoadSkins(void)
{
	if(numSkins) return;	// a second start of the streaming: the skins are in
	char ini[SKIN_NAME];
	CoopIniString("player", "skin", "player", ini, sizeof(ini));
	const char *want = TestEnv("COOP_SKIN") ? TestEnv("COOP_SKIN") : ini;	// test switch: the pair's sides read one ini
	if(!SkinNameOk(want)) printf("[COOP] skin \"%s\" is no folder name: the game's own model\n", want);
	else snprintf(localSkin, sizeof(localSkin), "%s", want);
	Lower(localSkin);
	ScanSkins();
	// the game's own player model as a special model too, "player": the avatar of a player without a skin wears it while this player
	// wears a skin (player.dff is matched to the player's model at load, so it is not in the special models' directory)
	CStreamingInfo &pi = CStreaming::ms_aInfoForModel[COOP_MODEL_PLAYER];
	if(numSkins && !HaveSpecial("player") && pi.cdSize && CTxdStore::FindTxdSlot("player") != -1) AddSpecial("player", pi.cdPosn, pi.cdSize);
	for(int i = 0; i < numSkins; i++){
		bool ok = AddSkin(skins[i].name, skins[i].files);
		if(!strcmp(skins[i].name, localSkin)) localSkinHere = ok;
	}
	if(strcmp(localSkin, "player") && !localSkinHere) printf("[COOP] skin %s is not here (players/%s/): the game's own model\n", localSkin, localSkin);
	else printf("[COOP] skin \"%s\", %d skin folders loaded\n", localSkin, numSkins);
}

// the player still waits to put the skin on: the avatar must not wear the player's model meanwhile (it would hold the swap off)
bool
SkinPending(void)
{
	return localSkinHere && !skinGaveUp
		&& CGeneral::faststricmp(CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName(), localSkin);
}

// The player in the skin: put on while standing idle on foot (not in a cutscene), as a mission's outfit is; again whenever the game put
// another model on (a mission's outfit, a loaded save)
void
WearSkin(void)
{
	if(!SkinPending() || CCutsceneMgr::IsRunning()) return;
	CPed *pl = FindPlayerPed();
	if(!pl || !pl->m_rwObject || pl->bInVehicle || pl->m_nPedState != COOP_PED_IDLE) return;
	const char *now = CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName();
	// the avatar still wears the player's model (both in one outfit until now): swapping it would pull the model from under it
	if(proxy && proxy->GetModelIndex() == COOP_MODEL_PLAYER){
		if(!skinWaiting) printf("[COOP] skin: the player keeps %s for now: the avatar wears that model too\n", now);
		skinWaiting = true;
		return;
	}
	skinWaiting = false;
	printf("[COOP] skin: the player %s -> %s\n", now, localSkin);
	pl->DeleteRwObject();
	CStreaming::RequestSpecialModel(COOP_MODEL_PLAYER, localSkin, STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
	CStreaming::LoadAllRequestedModels(false);
	pl->m_modelIndex = -1;
	pl->SetModelIndex(COOP_MODEL_PLAYER);
	if(CGeneral::faststricmp(CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName(), localSkin)){
		printf("[COOP] skin %s did not load: the player stays in %s\n", localSkin, CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName());
		skinGaveUp = true;
	}
}
