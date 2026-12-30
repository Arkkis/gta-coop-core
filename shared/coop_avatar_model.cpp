// The avatar's model and the player's outfit: which model each player wears, claimed and filled for the avatar, and the player of a
// mission's cutscene and its follower in the outfits of who leads and who follows.
#include "coop_internal.h"
#include "Directory.h"
#include "CdStream.h"

// test switch, read once (release reads none: TestEnv)
static const bool avatarTaken = TestEnv("COOP_AVATARTAKEN") != nil;	// as if a mod had the avatar's usual model id

// The player's model: MI_PLAYER is a special model the script's outfits swap by name. `outfit` is the one the script last asked for
// (or the model another mod loaded, TrackPlayerModel); the other player's avatar wears the outfit its packets name.
static char outfit[24] = "player";

bool
HaveSpecial(const char *name)
{
	uint32 pos, size;
	return CStreaming::ms_pExtraObjectsDir->FindItem(name, pos, size);
}

// MI_PLAYER is not the outfit the script asked for (another mod loaded another model)
bool CCoop::PlayerWearsOtherModel(void) {
	return CGeneral::faststrcmp(CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName(), outfit) != 0;
}
bool CCoop::SetPlayerOutfit(const char *name) {
	if(!CGeneral::faststricmp(outfit, name)) return false;
	strncpy(outfit, name, sizeof(outfit) - 1);
	return true;
}
const char *LocalOutfit(void) { return outfit; }
int
CCoop::SkinWornIn(const char *outfitName)
{
	if(!IsSkinModel(CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName())) return -1;
	return CGeneral::faststricmp(outfit, outfitName) == 0;
}
#ifndef COOP_GAME_PLAYER_MODEL
static bool GameIsPlayerModel(int) { return false; }	// a game whose player wears the pick in a model of its own says which (coop_game.h)
#endif
// Another mod can put the player in another ped model altogether (a trainer's model list): its name, nil while the player wears its own.
// The packets take the name when it fits; `outfit` stays the script's
static const char *
OtherPedWorn(void)
{
	CPed *me = FindPlayerPed();
	int m = me ? me->GetModelIndex() : -1;
	if(m < 0 || m >= MODELINFOSIZE || IsAvatarModel(m) || GameIsPlayerModel(m)) return nil;
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(m);
	if(!mi || mi->GetModelType() != MITYPE_PED) return nil;
	const char *name = mi->GetModelName();
	return name[0] && strlen(name) < sizeof(remote.outfit) ? name : nil;
}
static char sentPed[sizeof(remote.outfit)];	// the ped model last sent for an outfit, "": the player wears its own
// a picked ped's name too long for the packets' outfit goes as the skin (kentpaul, III's prostitute2)
static bool LongPed(const char *name) { return strlen(name) >= sizeof(remote.outfit); }
const char *
SentOutfit(void)
{
	const char *ped = OtherPedWorn();
	if(ped && CGeneral::faststricmp(ped, sentPed)) printf("[COOP] player wears ped model %s: the other player sees it\n", ped);
	snprintf(sentPed, sizeof(sentPed), "%s", ped ? ped : "");
	for(char *c = sentPed; *c; c++) *c = tolower(*c);
	if(ped) return sentPed;
	return MyPed() && !LongPed(MyPed()) ? MyPed() : LocalOutfit();
}
const char *
SentSkin(void)
{
	if(OtherPedWorn()) return "player";
	return MyPed() && LongPed(MyPed()) ? MyPed() : LocalSkin();
}
// The outfit is the model the player wears, not only what a script asked for. Another mod can load the player another
// outfit itself (a player randomizer: each game would show both players in its own pick)
void
TrackPlayerModel(void)
{
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(COOP_MODEL_PLAYER);
	const char *name = mi ? mi->GetModelName() : nil;
	// a skin's model is the skin worn in the outfit, not an outfit (CCoop::PlayerModelName kept that)
	if(!name || !name[0] || !CGeneral::faststricmp(name, outfit) || !HaveSpecial(name) || IsSkinModel(name)) return;
	printf("[COOP] player model %s, outfit was %s: the other player sees this one\n", name, outfit);
	int i = 0;
	for(; name[i] && i < (int)sizeof(outfit) - 1; i++) outfit[i] = tolower(name[i]);
	outfit[i] = '\0';
}
// an extra's model for the avatar (CoopApi.avatarModel), "": none
static char extraModel[24];
bool
PluginAvatarModel(const char *name)
{
	if(name && !HaveSpecial(name)) return false;
	snprintf(extraModel, sizeof(extraModel), "%s", name ? name : "");
	return true;
}

// a mission's outfit change: the guest's packets say so a round trip later
static const char *RemoteOutfit(void) {
	if(extraModel[0]) return extraModel;
	if(LongPed(remote.skin) && IsGamePed(remote.skin)) return remote.skin;	// first: the outfit beside it can be a ped's name too (III's playerp)
	if(IsGamePed(remote.outfit)) return remote.outfit;	// the guest's pick stays on whatever the mission asks for
	if(isHost && host.link.guestOutfitAt && (int32)(NowMs() - host.link.guestOutfitAt) < 1500) return host.link.guestOutfit;
	return remote.outfit[0] ? remote.outfit : "player";
}

#define PEDMODELS_KEPT 1	// entries of the game's store left to a mod that adds a ped later
int coopAvatarModel = COOP_AVATAR_ID;	// COOP_MODEL_COOPAVATAR
// The avatar's ped model, claimed once every data file is read: the game's usual id, or, when a mod's data files define a model
// there, the highest free one. Its model is filled by RequestSpecialModel. False when every model slot is taken: the avatar
// then wears the player's model.
bool
ClaimPedModel(CBaseModelInfo *&mine, int &slot, int usual, bool taken)
{
	if(mine && CModelInfo::GetModelInfo(slot) == mine) return true;
	int id = usual;
	taken = taken || CModelInfo::GetModelInfo(id);
	if(taken) for(id = MODELINFOSIZE-1; id > 0 && CModelInfo::GetModelInfo(id); id--);
	if(id == 0){	// the search found no free slot (model 0 is the game's own)
		static bool said;
		if(!said){
			said = true;
			printf("[COOP] avatar model: id %d is taken and no model slot is free: the avatar wears the player's model\n", usual);
		}
		return false;
	}
	// The game's store has a few free entries, one for each of the first players. Those after them get an entry of ours, a copy of a new one.
	// A mod that adds peds may have filled the store before the first: one more would be written past its end
	static char blank[sizeof(CPedModelInfo)];	// style-ok: function-static, a constant blank record
	static bool haveBlank;	// style-ok: function-static, goes with blank
	if(haveBlank && GamePedModelRoom() <= PEDMODELS_KEPT){
		CPedModelInfo *own = (CPedModelInfo*)malloc(sizeof(blank));
		if(!own) return false;
		memcpy((void*)own, blank, sizeof(blank));
#ifdef COOP_GAME_MODELINFO_SLOT	// the game finds the table where its own code reads it (a limit adjuster may have moved it)
		COOP_GAME_MODELINFO_SLOT(id) = own;
#else
		CModelInfo::ms_modelInfoPtrs[id] = own;
#endif
	}else if(GamePedModelRoom() < 1){
		static bool said;
		if(!said){
			said = true;
			printf("[COOP] avatar model: the ped model store is full: the avatar wears the player's model\n");
		}
		return false;
	}
	CPedModelInfo *mi = (CPedModelInfo*)CModelInfo::GetModelInfo(id);
	if(!mi) mi = CModelInfo::AddPedModel(id);
	if(!haveBlank){
		memcpy(blank, (void*)mi, sizeof(blank));
		haveBlank = true;
	}
	mi->SetModelName("coopav");
	mine = mi;
	slot = id;
	if(taken) printf("[COOP] avatar model: id %d is taken, %d used\n", usual, id);
	return true;
}

// the streaming entry of the ped model of that name (a street ped's: not in the special models' directory), nil when no player can
// wear it: no such ped here, its textures under another name, or no directory entry free
CStreamingInfo *
StreetPedModel(const char *name)
{
	CDirectory *dir = CStreaming::ms_pExtraObjectsDir;
	if(dir->numEntries >= dir->maxEntries || CTxdStore::FindTxdSlot(name) == -1) return nil;
	for(int i = 0; i < MODELINFOSIZE; i++){
		CBaseModelInfo *mi = CModelInfo::GetModelInfo(i);
		if(!mi || IsAvatarModel(i) || GameIsPlayerModel(i) || mi->GetModelType() != MITYPE_PED || CGeneral::faststricmp(name, mi->GetModelName())) continue;
		if(CStreaming::Info(i).cdSize) return &CStreaming::Info(i);
	}
	return nil;
}

bool
ClaimAvatarModel(void)
{
	// the model info claimed (process-wide: checked against the slot at every call
	static CBaseModelInfo *mine;
	static int owner;	// style-ok: function-static, one model slot, one owner
	if(owner != CoopMultiCur()){	// the variables of a further guest start as a copy of the first one's, its slot included
		owner = CoopMultiCur();
		mine = nil;
	}
	return ClaimPedModel(mine, coopAvatarModel, COOP_AVATAR_ID, avatarTaken);	// avatarTaken, test only: as if a mod had the usual id
}

void
DressPedModel(int id, const char *want)
{
	CPedModelInfo *mi = (CPedModelInfo*)CModelInfo::GetModelInfo(id);
	PurgeModelUsers(id);
	CPedModelInfo *pm = (CPedModelInfo*)CModelInfo::GetModelInfo(COOP_MODEL_PLAYER);
	mi->m_animGroup = pm->m_animGroup;
	mi->m_pedType = pm->m_pedType;
	mi->m_pedStatType = pm->m_pedStatType;
	mi->m_carsCanDrive = pm->m_carsCanDrive;
	if(!mi->GetColModel()) mi->SetColModel(pm->GetColModel());	// peds share one (CTempColModels::ms_colModelPed1)
	// a street ped's model is in the special models' directory for this request alone
	CStreamingInfo *street = HaveSpecial(want) ? nil : StreetPedModel(want);
	CDirectory *dir = CStreaming::ms_pExtraObjectsDir;
	int32 entries = dir->numEntries;
	if(street) AddSpecial(want, StreamPosn(*street), street->cdSize);
	CStreaming::RequestSpecialModel(id, want, STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
	dir->numEntries = entries;
}

static char missingOutfit[24];	// the other player's outfit last found missing here (logged once)
static char heldOutfit[24];	// the outfit a seated avatar waits to put on (logged once)
int
AvatarModel(void)
{
#ifdef COOP_GAME_AVATAR_MODEL
	int built = GameAvatarModel();
	if(built >= 0) return built;
#endif
	const char *want = RemoteOutfit();
	// the other player's skin, in its outfit, when this game has that folder too
	if(!extraModel[0] && SkinHere(remote.skin)) want = SkinDressed(SkinHere(remote.skin), want);
	// one model: both players wear the same (not while this player's skin waits to go on: the avatar would hold it off)
	if(!CGeneral::faststricmp(want, CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName()) && !SkinPending()) return COOP_MODEL_PLAYER;
	// no such outfit here (a skin without its folder on this machine): the game's own model, "player" (a special model when skins are
	// loaded, coop_skins.cpp)
	CBaseModelInfo *worn = COOP_MODEL_COOPAVATAR == COOP_MODEL_PLAYER ? nil : CModelInfo::GetModelInfo(COOP_MODEL_COOPAVATAR);
	bool have = HaveSpecial(want) || (worn && !CGeneral::faststricmp(want, worn->GetModelName())) || StreetPedModel(want);
	if(!have){
		if(CGeneral::faststricmp(want, missingOutfit)){
			snprintf(missingOutfit, sizeof(missingOutfit), "%s", want);
			printf("[COOP] avatar model: no %s here, the game's own model\n", want);
		}
		want = "player";
		have = HaveSpecial(want);
	}
	// III's plain "player" is MI_PLAYER's own when no skin added it: the player's own model
	if(!have) return COOP_MODEL_PLAYER;
	if(!ClaimAvatarModel()) return COOP_MODEL_PLAYER;
	CPedModelInfo *mi = (CPedModelInfo*)CModelInfo::GetModelInfo(COOP_MODEL_COOPAVATAR);
	if(CGeneral::faststrcmp(mi->GetModelName(), want)){
		// a seated avatar wearing it keeps it until it is on foot: a bike reads its rider's clump, nil while the new one loads (an
		// outfit a mod changes at a fade crashed the host with the guest on a bike)
		if(proxy && proxy->bInVehicle && proxy->m_rwObject && proxy->GetModelIndex() == COOP_MODEL_COOPAVATAR){
			if(CGeneral::faststricmp(heldOutfit, want)){
				snprintf(heldOutfit, sizeof(heldOutfit), "%s", want);
				printf("[COOP] avatar model: %s held while seated (wants %s)\n", mi->GetModelName(), want);
			}
			return COOP_MODEL_COOPAVATAR;
		}
		heldOutfit[0] = '\0';
		printf("[COOP] avatar model: %s -> %s\n", mi->GetModelName(), want);
		CCoop::AvatarUndress(COOP_MODEL_COOPAVATAR);
		DressPedModel(COOP_MODEL_COOPAVATAR, want);
	}
	return COOP_MODEL_COOPAVATAR;
}

bool IsAvatarModel(int mi) { return mi == COOP_MODEL_PLAYER || mi == COOP_MODEL_COOPAVATAR; }

// The model a ped goes out as (the ped list, a car's seats): another mod's ped randomizer (Rainbomizer) picks any loaded ped model, the
// avatar's slot and the player's own model included, for a street ped. In the other game those are the players (its own avatar, the copy
// of this player), so the copy was swept as a stray avatar and made again on every list (it flickered, thousands of times a session):
// such a ped goes out as a stock ped. A mission ped the script makes in the player's model (a double) goes out as one too: a stock ped
// there beats one that never shows. Only the players keep the player's model
int
WireModelOf(CPed *p)
{
	int m = p->GetModelIndex();
	if(p == proxy) return m;
	if(p->IsPlayer()) return COOP_MODEL_PLAYER;	// in another mod's ped model too: the packets name it (SentOutfit)
	if(CoopMultiIsProxy(p)) return COOP_MODEL_MALE01;	// another guest's: dressed there (PeerModel)
	return m == COOP_MODEL_COOPAVATAR || m == COOP_MODEL_PLAYER ? COOP_MODEL_MALE01 : m;
}

// both, linked: a street ped wearing the avatar's slot (that randomizer's pick) looks like the other player walking about; it goes and the
// population makes another. Mission peds and seated ones stay (they go out as a stock ped, WireModelOf). One in the player's own model
// stays too: it looks like this player in single player as well, and it goes out as a stock ped
static void
DropAvatarLookalikes(void)
{
	if(coopState != COOP_LINKED || COOP_MODEL_COOPAVATAR == COOP_MODEL_PLAYER) return;
	CPed *me = FindPlayerPed();
	static int said;
	ForEachPed([&](CPed *p){
		if(p == me || p == proxy || CoopMultiIsProxy(p) || p->IsPlayer() || p->GetModelIndex() != COOP_MODEL_COOPAVATAR || p->CharCreatedBy == MISSION_CHAR
			|| p->bInVehicle || FindMirrorPed(p))
			return;
		if(said < 20){	// always on, the first 20
			said++;
			printf("[COOP] street ped %d wore the avatar's model %d (another mod's pick): removed\n", CPools::GetPedRef(p),
				COOP_MODEL_COOPAVATAR);
		}
		CPopulation::RemovePed(p);
	});
}

static bool
ModelReady(int m)	// loaded now (a special model the streaming may have dropped is asked for and waited for)
{
	// a model the game built itself (SA's clothes) has its clump without the streaming
	if(m != COOP_MODEL_PLAYER && !CStreaming::HasModelLoaded(m) && !CModelInfo::GetModelInfo(m)->GetRwObject()){
		CStreaming::RequestModel(m, STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
		CTimer::Stop();
		CStreaming::LoadAllRequestedModels(false);
		CTimer::Update();
	}
	return CModelInfo::GetModelInfo(m)->GetRwObject() != nil;
}

// The player in a mission's cutscene and the other player, its follower (coop_cutfollow.cpp), on both games from what both know. III:
// whoever picked the mission up leads. VC: the player in Tommy's own clothes (any outfit of his, no skin) leads, the scene's voice being
// his; both or neither in them: the host. The lead's own game shows MI_PLAYER, the other game the avatar's model (the lead's outfit)
static bool
WearsHero(bool guest)
{
	bool mine = guest == CCoop::IsGuest();
	const char *skin = mine ? SentSkin() : remote.skin;
	if(skin[0] && CGeneral::faststricmp(skin, "player")) return false;
	return GameIsHeroOutfit(mine ? SentOutfit() : RemoteOutfit());
}
bool
CCoop::CutsceneLeadIsGuest(bool byGuest)
{
	if(!GameCutHeroLeads()) return byGuest;
	return WearsHero(true) && !WearsHero(false);
}
const char *
CCoop::CutsceneLeadOutfit(void)
{
	if(IsGuest()) return "";
	if(!IsHostLinked() || !haveRemote) return nil;
	if(CutsceneLeadIsGuest(false)) return RemoteOutfit();
	return MyModel() ? LocalOutfit() : nil;	// a skin's or a ped's model name is no outfit's
}
int
CCoop::CutscenePlayerModel(int modelId, bool byGuest)
{
	if(modelId != COOP_MODEL_PLAYER || coopState != COOP_LINKED || !haveRemote) return modelId;
	bool leadGuest = CutsceneLeadIsGuest(byGuest);
	const char *who = leadGuest ? "guest" : "host";
	const char *why = GameCutHeroLeads() ? "wears Tommy's clothes" : "started the mission";
	if(leadGuest == IsGuest()){
		printf("[COOP] cutscene player: the %s leads (%s), its own model (%s)\n", who, why, CModelInfo::GetModelInfo(COOP_MODEL_PLAYER)->GetModelName());
		return COOP_MODEL_PLAYER;
	}
	int m = AvatarModel();
	if(!ModelReady(m)){
		printf("[COOP] cutscene player: the other player's model %s did not load, own used\n", CModelInfo::GetModelInfo(m)->GetModelName());
		m = COOP_MODEL_PLAYER;
	}
	printf("[COOP] cutscene player: the %s leads (%s), its outfit: model %d (%s)\n", who, why, m, CModelInfo::GetModelInfo(m)->GetModelName());
	return m;
}
// the follower wears the other player's look: the avatar's model when the lead is this game's own player, else MI_PLAYER; -1 not loaded
int
CutsceneFollowerModel(bool byGuest)
{
	int m = CCoop::CutsceneLeadIsGuest(byGuest) != CCoop::IsGuest() ? COOP_MODEL_PLAYER : AvatarModel();
	return ModelReady(m) ? m : -1;
}

// The ped shows this model: the model's first geometry is among the ped's own. Not the ped's first against the model's: III hangs the
// weapon in hand in the ped's clump, and a gun taken for a new outfit had the avatar re-dressed without it
static RpAtomic *
FindGeometry(RpAtomic *a, void *data)
{
	void **want = (void **)data;
	if(RpAtomicGetGeometry(a) == want[0]) want[1] = a;
	return a;
}
static bool
WearsModel(CPed *ped, RwObject *model)
{
	void *want[2] = { RpAtomicGetGeometry(GetFirstAtomic((RpClump*)model)), nil };
	RpClumpForAllAtomics((RpClump*)ped->m_rwObject, FindGeometry, want);
	return want[1] != nil;
}

// both: the avatar's model requested when it has none, put back after an undress, re-dressed when the player's outfit or skin changed
void
DressAvatar(void)
{
	TrackPlayerModel();
	DropAvatarLookalikes();
	int avModel = proxy ? AvatarModel() : COOP_MODEL_PLAYER;
	// nobody here wears the player's own model while this player wears another ped's: the streaming may drop it, the avatar needs it
	if(OtherPedWorn() && !CStreaming::HasModelLoaded(COOP_MODEL_PLAYER))
		CStreaming::RequestModel(COOP_MODEL_PLAYER, STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
	RwObject *skin = CModelInfo::GetModelInfo(avModel)->GetRwObject();
	// its model is gone and nothing else asks for it back
	if(proxy && !proxy->m_rwObject && !skin && !CStreaming::HasModelLoaded(avModel)){
		static uint32 lastAsk;
		if(CoopEvery(lastAsk, 1000)){
			printf("[COOP] avatar has no model: requesting %d (%s), undressed %d, cutscene %d\n",
				avModel, CModelInfo::GetModelInfo(avModel)->GetModelName(), (int)avatarUndressed, (int)CCutsceneMgr::IsRunning());
		}
		CStreaming::RequestModel(avModel, STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
	}
	if(proxy && avatarUndressed && skin){
		avatarUndressed = false;
		if(!proxy->m_rwObject){
			proxy->m_modelIndex = -1;
			proxy->SetModelIndex(avModel);
		}
		if(!proxy->bInVehicle) CWorld::Add(proxy);
		else{
			if(!proxy->m_movingListNode) proxy->AddToMovingList();
			GiveSitAnim(proxy);	// re-dressed in its seat (an outfit change while seated): the new clump has no sit pose
		}
	}
	// the script changed the player's outfit (both sides replay it) or a player its skin: dress the avatar alike
	if(proxy && proxy->m_rwObject && skin && !proxy->bInVehicle
		&& (proxy->GetModelIndex() != avModel || !WearsModel(proxy, skin))){
		proxy->DeleteRwObject();
		proxy->m_modelIndex = -1;
		proxy->SetModelIndex(avModel);
		printf("[COOP] avatar re-dressed as %s\n", CModelInfo::GetModelInfo(avModel)->GetModelName());
		if(proxyWeapon > 0) HoldWeapon(proxy, proxyWeapon);	// III: the weapon went with the old clump
	}
}
