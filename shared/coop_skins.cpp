// The player's skin: a players/<name>/ folder (.dff and .txd pairs), picked in the CO-OP menu (PLAYER) and kept in coopplayer.txt. The
// folder's <name>.dff is the skin; every other pair is the skin in the game's outfit of that name (player2.dff: what the script's
// "player2" puts on). Every folder here is a model the other player's avatar can wear: only the names travel (CoopPacket.skin and
// .outfit), a skin without its folder on this machine shows as the game's own player model. VC: the folder's voice.sdt/voice.raw are
// the skin's own player lines.
// The same row offers the game's own ped models (gamePeds): one is worn as a skin without outfits, and travels as the outfit's name, which
// the other game's avatar puts on with no files needed.
#include "coop_internal.h"
#include "Directory.h"
#include "CdStream.h"

enum { SKIN_NAME = 16, MODEL_NAME = 20, MAX_SKINS = 32, MAX_SKIN_MODELS = 128, SKIN_PATH = 64 };
// the folders: 0 is the game's own model ("player")
static char skinNames[MAX_SKINS][SKIN_NAME] = { "player" };
static int numSkins = 1;
static int mySkin;	// the player's pick
static int myPed = -1;	// or this one of gamePeds (mySkin is 0 then), -1 none
static enum { CHOICE_UNCHECKED, CHOICE_HERE, CHOICE_MISSING } myPedState;	// that model is one to wear in this game
static const char *pedWorn;	// the ped's model last put on the player, nil: none
static int32 dirEntries = -1;	// the special models' directory's entries before the street ped's own, -1: none in
struct SkinModel {
	char name[MODEL_NAME];	// "<skin>", or "<skin>_<outfit>"
	char files[2][SKIN_PATH];	// the .dff and the .txd, from the game folder
	int skin;
	bool loaded;	// in the stream image and the special models' directory
};
static SkinModel models[MAX_SKIN_MODELS];
static int numModels;
static uint32 filePos[MAX_SKIN_MODELS][2];	// each model's .dff and .txd in the stream image: its sector, its sectors (-1: not there)
static int32 fileSize[MAX_SKIN_MODELS][2];
static bool playersRead, skinsLoaded, imageWritten;
static char gaveUp[MODEL_NAME];	// the model the player last failed to put on (tried once)
static bool skinWaiting;
static const char *const imagePath = "players/coopskins.img";	// every skin file, one stream image (the game has 8)
// texture dictionary slots left to the game: each skin model takes one, and VC's pool has only ~15 free after the game's own (a 13-model
// skin leaves 2); a second skin folder filled it and AddTxdSlot crashed the start. A later script dictionary takes one.
enum { SKIN_TXD_SLOTS_KEPT = 2 };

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

static bool
AddModel(int skin, const char *name, const char *dff, const char *txd)
{
	if(numModels >= MAX_SKIN_MODELS || strlen(name) >= MODEL_NAME) return false;
	SkinModel &m = models[numModels++];
	snprintf(m.name, MODEL_NAME, "%s", name);
	Lower(m.name);
	snprintf(m.files[0], SKIN_PATH, "%s", dff);
	snprintf(m.files[1], SKIN_PATH, "%s", txd);
	m.skin = skin;
	return true;
}

// one folder: its .dff/.txd pairs. The skin is <name>.dff, or the only pair, or else the first outfit; each other pair its outfit
static void
ScanSkin(const char *name)
{
	if(numSkins >= MAX_SKINS) return;
	char dir[SKIN_PATH], list[48][SKIN_PATH];
	snprintf(dir, sizeof(dir), "players/%s", name);
	int n = CoopListDir(dir, false, list, 48);
	char base[48][MODEL_NAME];
	int pairs = 0, own = -1;
	for(int i = 0; i < n && pairs < 48; i++){
		size_t len = strlen(list[i]);
		if(!HasExt(list[i], ".dff") || len - 4 >= MODEL_NAME || len + strlen(dir) + 1 >= SKIN_PATH) continue;
		char txd[SKIN_PATH];
		snprintf(txd, sizeof(txd), "%.*s.txd", (int)(len - 4), list[i]);
		bool haveTxd = false;
		for(int j = 0; j < n; j++) if(!_stricmp(list[j], txd)) haveTxd = true;
		if(!haveTxd) continue;
		snprintf(base[pairs], MODEL_NAME, "%.*s", (int)(len - 4), list[i]);
		Lower(base[pairs]);
		if(!strcmp(base[pairs], name)) own = pairs;
		pairs++;
	}
	if(!pairs){
		printf("[COOP] skin: players/%s has no .dff with its .txd: skipped\n", name);
		return;
	}
	int skin = numSkins, first = numModels;
	if(own < 0) own = 0;
	char dff[SKIN_PATH], txd[SKIN_PATH], model[MODEL_NAME + 24];
	snprintf(dff, sizeof(dff), "%s/%s.dff", dir, base[own]);
	snprintf(txd, sizeof(txd), "%s/%s.txd", dir, base[own]);
	if(!AddModel(skin, name, dff, txd)) return;
	for(int i = 0; i < pairs; i++){
		if(i == own && !strcmp(base[i], name)) continue;
		snprintf(model, sizeof(model), "%s_%s", name, base[i]);
		snprintf(dff, sizeof(dff), "%s/%s.dff", dir, base[i]);
		snprintf(txd, sizeof(txd), "%s/%s.txd", dir, base[i]);
		if(!AddModel(skin, model, dff, txd)) printf("[COOP] skin %s: outfit %s skipped (name over %d characters)\n", name, base[i], MODEL_NAME - 1);
	}
	snprintf(skinNames[numSkins++], SKIN_NAME, "%s", name);
	printf("[COOP] skin %s: %d models\n", name, numModels - first);
}

static void
ScanSkins(void)	// by name, so the menu lists them the same each time
{
	char list[64][SKIN_PATH];
	int n = CoopListDir("players", true, list, 64);
	for(int i = 0; i < n; i++) Lower(list[i]);
	qsort(list, n, sizeof(list[0]), (int (*)(const void *, const void *))strcmp);
	for(int i = 0; i < n; i++)
		if(strlen(list[i]) < SKIN_NAME && SkinNameOk(list[i]) && strcmp(list[i], "player")) ScanSkin(list[i]);
}

#ifndef COOP_GAME_STREAM_POSN
uint32 StreamPosn(const CStreamingInfo &info) { return info.cdPosn; }
void SetStreamPosn(CStreamingInfo &info, uint32 posn) { info.cdPosn = posn; }
#endif

void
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

static char copyBuf[CDSTREAM_SECTOR_SIZE * 16];

static int32
CopyFile(FILE *out, const char *path)	// appended at a sector's start: its sectors, -1 when it did not copy
{
	FILE *f = fopen(path, "rb");
	if(!f) return -1;
	long n = 0;
	size_t got;
	while((got = fread(copyBuf, 1, sizeof(copyBuf), f)) > 0){
		if(fwrite(copyBuf, 1, got, out) != got){
			n = -1;
			break;
		}
		n += (long)got;
	}
	fclose(f);
	if(n <= 0) return -1;
	long pad = (CDSTREAM_SECTOR_SIZE - n % CDSTREAM_SECTOR_SIZE) % CDSTREAM_SECTOR_SIZE;
	memset(copyBuf, 0, (size_t)pad);
	if(pad && fwrite(copyBuf, 1, (size_t)pad, out) != (size_t)pad) return -1;
	return (int32)((n + pad) / CDSTREAM_SECTOR_SIZE);
}

// the pick, in coopplayer.txt (under COOP_USERFILES in test runs): a folder's name, or a game ped's model
static void
PickPath(char *out, size_t n)
{
	if(TestEnv("COOP_USERFILES")) snprintf(out, n, "%s/coopplayer.txt", TestEnv("COOP_USERFILES"));
	else snprintf(out, n, "coopplayer.txt");
}

static void
ReadPick(char *out, size_t n)
{
	snprintf(out, n, "player");
	char path[256], line[SKIN_NAME + 8] = "";
	PickPath(path, sizeof(path));
	FILE *f = fopen(path, "r");
	if(!f) return;
	if(fgets(line, sizeof(line), f)){
		line[strcspn(line, "\r\n \t")] = '\0';
		Lower(line);
		if(SkinNameOk(line)) snprintf(out, n, "%s", line);
	}
	fclose(f);
}

static const char *PickName(void) { return myPed >= 0 ? gamePeds[myPed].model : skinNames[mySkin]; }

static void
SavePick(void)
{
	char path[256];
	PickPath(path, sizeof(path));
	FILE *f = fopen(path, "w");
	if(f){
		fprintf(f, "%s\n", PickName());
		fclose(f);
	}
	else printf("[COOP] skin: %s could not be written: the pick lasts until the game closes\n", path);
}

// every skin file into one stream image, rewritten at each start of the program (the folders may have changed)
static bool
WriteImage(void)
{
	FILE *img = gNumImages < MAX_CDIMAGES ? fopen(imagePath, "wb") : nil;
	if(!img){
		printf("[COOP] skins not loaded: %s\n",
			gNumImages >= MAX_CDIMAGES ? "no stream image left (the game has 8)" : "players/coopskins.img could not be written");
		return false;
	}
	uint32 at = 0;
	for(int i = 0; i < numModels; i++)
		for(int k = 0; k < 2; k++){
			filePos[i][k] = at;
			fileSize[i][k] = CopyFile(img, models[i].files[k]);
			if(fileSize[i][k] > 0) at += fileSize[i][k];
			else{
				// a failed copy can leave part of the file: the image is cut back to its sector
				fseek(img, (long)at * CDSTREAM_SECTOR_SIZE, SEEK_SET);
				printf("[COOP] skin model %s: %s did not copy\n", models[i].name, models[i].files[k]);
			}
		}
	fclose(img);
	return true;
}

// the game's own player model as a special model too, "player": the avatar of a player in it wears it while this player wears a skin or
// another ped, and this player goes back to it (player.dff is matched to the player's model at load, so it is not in the directory)
static void
EnterPlayer(void)
{
#ifndef COOP_GAME_PLAYER_MODEL	// (that game builds its player's model: its bare file is no one's look)
	const CStreamingInfo &pi = CStreaming::Info(COOP_MODEL_PLAYER);
	if(!HaveSpecial("player") && pi.cdSize && CTxdStore::FindTxdSlot("player") != -1) AddSpecial("player", StreamPosn(pi), pi.cdSize);
#endif
}

// the image opened, its models in the special models' directory and their texture slots: the models loaded, -1 when it did not open
static int
EnterModels(void)
{
	int image = CdStreamAddImage(imagePath) ? gNumImages - 1 : -1;
	if(image < 0){
		printf("[COOP] skins not loaded: %s did not open\n", imagePath);
		return -1;
	}
	CDirectory *dir = CStreaming::ms_pExtraObjectsDir;
	int loaded = 0;
	for(int i = 0; i < numModels; i++){
		SkinModel &m = models[i];
		const int32 *size = fileSize[i];
		m.loaded = false;
		if(size[0] <= 0 || size[1] <= 0 || HaveSpecial(m.name)) continue;
		if(dir->numEntries >= dir->maxEntries){
			printf("[COOP] skin model %s not loaded: no special model entry left\n", m.name);
			continue;
		}
		if(CTxdStore::FindTxdSlot(m.name) == -1 && CTxdStore::ms_pTxdPool->GetNoOfFreeSpaces() <= SKIN_TXD_SLOTS_KEPT){
			printf("[COOP] skin model %s not loaded: no texture dictionary slot left (%d kept for the game)\n", m.name, SKIN_TXD_SLOTS_KEPT);
			continue;
		}
		AddSpecial(m.name, (uint32)image << 24 | filePos[i][0], size[0]);
		int txd = CTxdStore::FindTxdSlot(m.name);
		if(txd == -1) txd = CTxdStore::AddTxdSlot(m.name);
		CStreamingInfo &ti = CStreaming::Info(txd + STREAM_OFFSET_TXD);
		SetStreamPosn(ti, (uint32)image << 24 | filePos[i][1]);
		ti.cdSize = size[1];
		for(int k = 0; k < 2; k++) if((uint32)size[k] > CStreaming::ms_streamingBufferSize) CStreaming::ms_streamingBufferSize = size[k];
		m.loaded = true;
		loaded++;
	}
	return loaded;
}

static bool
SkinsInDirectory(void)
{
	for(int i = 0; i < numModels; i++) if(models[i].loaded && HaveSpecial(models[i].name)) return true;
	return false;
}

static int
PedIndex(const char *name)	// in gamePeds, -1: not one
{
	for(int i = 0; i < numGamePeds; i++) if(!_stricmp(name, gamePeds[i].model)) return i;
	return -1;
}

// the skin folders and the saved pick, once: the main menu's row shows them before the first game loads anything
static void
ReadPlayers(void)
{
	if(playersRead) return;
	playersRead = true;
	ScanSkins();
	char want[SKIN_NAME];
	ReadPick(want, sizeof(want));
	if(TestEnv("COOP_SKIN")) snprintf(want, sizeof(want), "%s", TestEnv("COOP_SKIN"));	// test switch: the pair's sides share a folder
	Lower(want);
	for(int i = 0; i < numSkins; i++) if(!strcmp(skinNames[i], want)) mySkin = i;
	if(mySkin || !strcmp(want, "player")) return;
	myPed = PedIndex(want);
	if(myPed < 0) printf("[COOP] skin %s is not here (players/%s/): the game's own model\n", want, want);
}

// CStreaming::Init, after its directory is read and before it sizes the streaming buffer to the largest file (the game's hook). A
// restart (a new game or a save picked while playing) closes the stream images and makes the directory and the texture slots anew: the
// models are entered again, or every skin showed as the game's own player from then on
void
CCoop::LoadSkins(void)
{
	myPedState = CHOICE_UNCHECKED;
	EnterPlayer();
	if(skinsLoaded){
		if(!imageWritten || SkinsInDirectory()) return;
		gaveUp[0] = '\0';
		printf("[COOP] skins entered again after a restart: %d models loaded\n", EnterModels());
		return;
	}
	skinsLoaded = true;
	ReadPlayers();
	if(numModels == 0) return;
	imageWritten = WriteImage();
	int loaded = imageWritten ? EnterModels() : -1;
	if(loaded < 0){
		imageWritten = false;
		numSkins = 1;
		mySkin = 0;
		return;
	}
	printf("[COOP] skin \"%s\", %d skin folders, %d models loaded\n", PickName(), numSkins - 1, loaded);
}

static int
SkinIndex(const char *name)	// a folder here (0: none, or the game's own)
{
	for(int i = 1; i < numSkins; i++) if(!CGeneral::faststricmp(name, skinNames[i])) return i;
	return 0;
}

bool IsGamePed(const char *name) { return PedIndex(name) >= 0; }

const char *
MyPed(void)
{
	if(myPed < 0 || !skinsLoaded) return nil;
	const char *name = gamePeds[myPed].model;
	if(myPedState == CHOICE_UNCHECKED){
		myPedState = (HaveSpecial(name) && CTxdStore::FindTxdSlot(name) != -1) || StreetPedModel(name) ? CHOICE_HERE : CHOICE_MISSING;
		if(myPedState == CHOICE_MISSING) printf("[COOP] player: the game has no ped model %s to wear: the game's own player\n", name);
	}
	return myPedState == CHOICE_HERE ? name : nil;
}

bool
IsSkinModel(const char *name)
{
	if((pedWorn && !CGeneral::faststricmp(name, pedWorn)) || (MyPed() && !CGeneral::faststricmp(name, MyPed()))) return true;
	for(int i = 0; i < numModels; i++) if(models[i].loaded && !CGeneral::faststricmp(name, models[i].name)) return true;
	return false;
}

// A save writes the player's model name (CPools::SavePedPool) and its load streams that model: a skin's would be missing in a game without
// the skin (a crash or an invisible player) and the outfit was lost. The outfit's name is saved, and the skin's put back after.
static char wornAtSave[MODEL_NAME];
void
CCoop::SkinOffForSave(bool off)
{
	GuestSpawnsOffForSave(off);
	char *name = CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName();
	if(off){
		wornAtSave[0] = '\0';
		if(!IsSkinModel(name)) return;
		snprintf(wornAtSave, sizeof(wornAtSave), "%s", name);
		snprintf(name, MODEL_NAME, "%s", LocalOutfit());
		printf("[COOP] save: the player's model saved as outfit %s, not skin %s\n", name, wornAtSave);
	}
	else if(wornAtSave[0]){
		snprintf(name, MODEL_NAME, "%s", wornAtSave);
		wornAtSave[0] = '\0';
	}
}

const char *
SkinHere(const char *name)	// the folder's skin model, when this game has it: nil otherwise
{
	int s = SkinIndex(name);
	return s && IsSkinModel(skinNames[s]) ? skinNames[s] : nil;
}

const char *MySkin(void) { return mySkin ? SkinHere(skinNames[mySkin]) : nil; }
const char *LocalSkin(void) { return MySkin() ? MySkin() : "player"; }

// the skin's model for that outfit: its own when the folder has none for it
const char *
SkinDressed(const char *skin, const char *wear)
{
	char want[MODEL_NAME + 24];
	snprintf(want, sizeof(want), "%s_%s", skin, wear);
	for(int i = 0; i < numModels; i++) if(models[i].loaded && !CGeneral::faststricmp(want, models[i].name)) return models[i].name;
	return skin;
}

const char *
MyModel(void)	// nil: the game's own player in the outfit
{
	if(MyPed()) return MyPed();
	return MySkin() ? SkinDressed(MySkin(), LocalOutfit()) : nil;
}

// CStreaming::RequestSpecialModel(MI_PLAYER, name) (the game's hook): the outfit the script asks for, and the model the player wears in it
const char *
CCoop::PlayerModelName(const char *name)
{
	if(!name || (numModels == 0 && !MyPed() && !pedWorn)) return name;
	if(!IsSkinModel(name)) SetPlayerOutfit(name);
	pedWorn = MyPed();
	if(!pedWorn) return MyModel() ? MyModel() : name;
	// a street ped's model is in the special models' directory for this request alone
	if(!HaveSpecial(pedWorn)){
		CStreamingInfo *street = StreetPedModel(pedWorn);
		dirEntries = CStreaming::ms_pExtraObjectsDir->numEntries;
		if(street) AddSpecial(pedWorn, StreamPosn(*street), street->cdSize);
	}
	return pedWorn;
}
void
CCoop::PlayerModelAsked(void)
{
	if(dirEntries >= 0) CStreaming::ms_pExtraObjectsDir->numEntries = dirEntries;
	dirEntries = -1;
}

// the player still waits to change into or out of a skin or ped: the avatar must not wear the player's model meanwhile (it would hold the
// swap off)
bool
SkinPending(void)
{
	const char *now = CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName();
	if(!MyModel()) return IsSkinModel(now) && CGeneral::faststricmp(gaveUp, LocalOutfit());
	return CGeneral::faststricmp(gaveUp, MyModel()) && CGeneral::faststricmp(now, MyModel());
}

// The player in its skin: put on while standing idle on foot (not in a cutscene), as a mission's outfit is; again whenever the game put
// another model on (a loaded save), and taken off when the menu picked the game's own model
void
WearSkin(void)
{
#ifdef COOP_GAME_PLAYER_MODEL
	GameWearModel(MyModel());
	return;
#endif
	if((numModels == 0 && !MyPed() && !pedWorn) || CCutsceneMgr::IsRunning()) return;
	const char *now = CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName();
	const char *want = MyModel() ? MyModel() : LocalOutfit();
	if(!CGeneral::faststricmp(now, want) || !CGeneral::faststricmp(gaveUp, want)) return;
	if(!MyModel() && !IsSkinModel(now)) return;	// no skin, and the model is not one: the script's or another mod's
	CPed *pl = FindPlayerPed();
	if(!pl || !pl->m_rwObject || pl->bInVehicle || pl->m_nPedState != COOP_PED_IDLE) return;
	// the avatar still wears the player's model (both in one outfit until now): swapping it would pull the model from under it
	if(proxy && proxy->GetModelIndex() == COOP_MODEL_PLAYER){
		if(!skinWaiting) printf("[COOP] skin: the player keeps %s for now: the avatar wears that model too\n", now);
		skinWaiting = true;
		return;
	}
	skinWaiting = false;
	char want2[MODEL_NAME + 8];
	snprintf(want2, sizeof(want2), "%s", want);	// RequestSpecialModel's outfit tracking may change what LocalOutfit points at
	printf("[COOP] skin: the player %s -> %s\n", now, want2);
	pl->DeleteRwObject();
	CStreaming::RequestSpecialModel(COOP_MODEL_PLAYER, want2, STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
	CStreaming::LoadAllRequestedModels(false);
	pl->m_modelIndex = -1;
	pl->SetModelIndex(COOP_MODEL_PLAYER);
	WeaponInHand(pl, pl->GetWeapon()->m_eWeaponType);	// III's weapon model hangs in the body that was deleted
	if(CGeneral::faststricmp(CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName(), want2)){
		printf("[COOP] skin %s did not load: the player stays in %s\n", want2, CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName());
		snprintf(gaveUp, sizeof(gaveUp), "%s", want2);
	}
}

// ---- the CO-OP menu's PLAYER row: DEFAULT, the skin folders and the game's peds, gone through in the row and kept in coopplayer.txt
enum { REPEAT_FIRST_MS = 400, REPEAT_MS = 90 };	// left or right held
static bool pickHeld;	// the key is held and goes through the choices: the one shown is taken when it is let go
static int pickAt;	// that choice: a skin (0 DEFAULT), then the peds
static int pickDir;	// left or right held: -1, 1
static uint32 pickStepAt;	// the held key's next step
static unsigned short menuText[48];	// the row's text, as the game's texts are (wide)

static const char *
ChoiceLabel(int i)
{
	if(i >= numSkins) return gamePeds[i - numSkins].label;
	return i ? skinNames[i] : "DEFAULT";
}

static int MyChoice(void) { return myPed >= 0 ? numSkins + myPed : mySkin; }

const unsigned short *
CCoop::SkinMenuText(void)
{
	ReadPlayers();
	char s[ARRAY_SIZE(menuText)];
	snprintf(s, sizeof(s), "PLAYER: %s", ChoiceLabel(pickHeld ? pickAt : MyChoice()));
	int i = 0;
	for(; s[i]; i++) menuText[i] = (unsigned short)toupper((unsigned char)s[i]);
	menuText[i] = 0;
	return menuText;
}

static void
TakeChoice(int i)
{
	if(i == MyChoice()) return;
	mySkin = i < numSkins ? i : 0;
	myPed = i < numSkins ? -1 : i - numSkins;
	myPedState = CHOICE_UNCHECKED;
	gaveUp[0] = '\0';
	SavePick();
	printf("[COOP] menu: PLAYER -> %s\n", PickName());
}

static int
NextWithLetter(int from, char c)	// the next choice after that one that starts with the letter
{
	int n = numSkins + numGamePeds;
	for(int k = 1; k <= n; k++) if(toupper((unsigned char)ChoiceLabel((from + k) % n)[0]) == c) return (from + k) % n;
	return from;
}

void
CCoop::SkinMenuPick(void)	// Enter or a click: the next one, as on the other rows
{
	ReadPlayers();
	TakeChoice((MyChoice() + 1) % (numSkins + numGamePeds));
}

// left and right, the mouse wheel or a letter change the player at once; a held key goes on through the choices
void
CCoop::SkinMenuFrame(bool onRow)
{
	int dir = 0, step = 0;
	char letter = '\0';
	if(onRow){
		ReadPlayers();
		const CKeyboardState &k = CPad::NewKeyState, &o = CPad::OldKeyState;
		const CMouseControllerState &m = CPad::NewMouseControllerState;
		const CControllerState &pad = CPad::GetPad(0)->NewState;
		bool typing = false;	// the keyboard plays the pad's buttons too, by the game's controls: a letter is no pad button
		for(int c = 'A'; c <= 'Z'; c++) if(k.VK_KEYS[c]){
			typing = true;
			if(!o.VK_KEYS[c]) letter = (char)c;
		}
		dir = (k.RIGHT || (!typing && pad.DPadRight) ? 1 : 0) - (k.LEFT || (!typing && pad.DPadLeft) ? 1 : 0);
		step = (m.WHEELDN ? 1 : 0) - (m.WHEELUP ? 1 : 0);
	}
	uint32 now = NowMs();
	int at = pickHeld ? pickAt : MyChoice(), n = numSkins + numGamePeds;
	if(dir != pickDir){
		pickHeld = false;
		step += dir;
		pickStepAt = now + REPEAT_FIRST_MS;
	}
	else if(dir && (int32)(now - pickStepAt) >= 0){
		pickHeld = true;
		step += dir;
		pickStepAt = now + REPEAT_MS;
	}
	pickDir = dir;
	at = (at + step + n) % n;
	if(letter) at = NextWithLetter(at, letter);
	pickAt = at;
	if(!pickHeld) TakeChoice(at);
}

// ---- the skin's own voice for the player's lines (VC): players/<skin>/voice.sdt (uint32 sample, offset, size) over voice.raw (16-bit
// mono PCM at each sample's own rate); lines it lacks stay the game's. The player speaks in its skin's voice, the avatar in the other
// player's (when this game has that folder too).
struct SkinVoice {
	bool tried;
	FILE *raw;
	uint32 n;
	uint32 (*e)[3];
};
static SkinVoice voices[MAX_SKINS];

int
CCoop::VoiceOf(CEntity *e)
{
	if(!e) return 0;
	if(e == FindPlayerPed()) return MySkin() ? mySkin : 0;
	if(e == proxy && coopState == COOP_LINKED && haveRemote && SkinHere(remote.skin)) return SkinIndex(remote.skin);
	if(const char *skin = PeerSkin(e)) return SkinHere(skin) ? SkinIndex(skin) : 0;
	return 0;
}

int32
CCoop::VoiceRead(int voice, uint32 sample, void **buf, uint32 *cap)
{
	if(voice <= 0 || voice >= numSkins) return -1;
	SkinVoice &v = voices[voice];
	if(!v.tried){
		v.tried = true;
		char path[SKIN_PATH];
		snprintf(path, sizeof(path), "players/%s/voice.sdt", skinNames[voice]);
		if(FILE *t = fopen(path, "rb")){
			fseek(t, 0, SEEK_END);
			v.n = (uint32)(ftell(t) / sizeof(v.e[0]));
			fseek(t, 0, SEEK_SET);
			v.e = (uint32 (*)[3])malloc(v.n * sizeof(v.e[0]));
			if(!v.e || fread(v.e, sizeof(v.e[0]), v.n, t) != v.n) v.n = 0;
			fclose(t);
			snprintf(path, sizeof(path), "players/%s/voice.raw", skinNames[voice]);
			if(v.n) v.raw = fopen(path, "rb");
		}
		printf("[COOP] voice of skin %s: %d lines\n", skinNames[voice], v.raw ? (int)v.n : 0);
	}
	if(!v.raw) return -1;
	for(uint32 i = 0; i < v.n; i++){
		if(v.e[i][0] != sample) continue;
		uint32 size = v.e[i][2];
		if(size > *cap){
			void *p = realloc(*buf, size);
			if(!p) return -1;
			*buf = p;
			*cap = size;
		}
		return fseek(v.raw, (long)v.e[i][1], SEEK_SET) == 0 && fread(*buf, 1, size, v.raw) == size ? (int32)size : -1;
	}
	return -1;
}
