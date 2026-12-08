// The guest's own profile (game/coopguest.sav): its weapons, ammo and armour kept on disk as they change and given back when it joins a
// host's world, and the kill counts that go with them.
#include "coop_internal.h"


// game/coopguest.sav; under COOP_USERFILES in test runs (they must not overwrite the player's profile)
static void ProfilePath(char *out, size_t n)
{
	if(TestEnv("COOP_USERFILES"))
		snprintf(out, n, "%s/" COOP_PROFILE, TestEnv("COOP_USERFILES")); else snprintf(out, n, "%s", COOP_PROFILE);
}	// SaveGuestProfile prints its line (the running saves of GuestProfileFrame stay quiet)

// say: print the saved line (it is printed anyway when the save failed)
void
SaveGuestProfile(bool say)
{
	CPlayerPed *me = FindPlayerPed();
	if(!me) return;
	static uint8 stats[16384];
	ProfileHeader h;
	memset(&h, 0, sizeof(h));
	h.magic = COOP_PROFILE_MAGIC;
	h.version = 1;
	h.money = CWorld::Players[0].m_nMoney;
	h.armour = me->m_fArmour;
	for(int i = 0; i < COOP_WEAPON_SLOTS; i++){
		h.weapon[i] = me->GetWeapon(i).m_eWeaponType;
		h.ammo[i] = me->GetWeapon(i).m_nAmmoTotal;
	}
	CStats::SaveStats(stats, &h.statsSize);
	char path[300], tmp[310];
	ProfilePath(path, sizeof(path));
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	FILE *f = fopen(tmp, "wb");
	if(!f){
		printf("[COOP] cannot write the guest profile\n");
		return;
	}
	bool ok = fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(stats, h.statsSize, 1, f) == 1;
	ok = fclose(f) == 0 && ok;
#ifdef _WIN32
	if(ok) remove(path);	// Windows' rename does not replace an existing file (every save after the first failed)
#endif
	if(ok) ok = rename(tmp, path) == 0;
	int nw = 0, ammo = 0;
	for(int i = 0; i < COOP_WEAPON_SLOTS; i++) if(h.weapon[i] > COOP_WEAPON_UNARMED){
		nw++;
		ammo += h.ammo[i];
	}
	if(say || !ok)
		printf("[COOP] guest profile %s: money %d, kills %d, %d weapons with %d ammo, armour %.0f, stats %u bytes\n",
			ok ? "saved" : "NOT saved", h.money, CStats::PeopleKilledByPlayer, nw, ammo, h.armour, h.statsSize);
}

void
SaveGuestProfileNow(bool say)
{
	SaveGuestProfile(say);
}

// guest in the host world: the profile is written whenever weapons, ammo or armour change (at most every 2 s) and every 30 s
// regardless, so a dropped link or a crash loses at most that much (not only when the host saves)
void
GuestProfileFrame(void)
{
	// this game's own profile's save cadence (process-wide: the profile is this game's, not the link's)
	static uint32 sig, lastSave, saves;
	CPlayerPed *me = FindPlayerPed();
	if(!me) return;
	uint32 s = (uint32)me->m_fArmour;
	for(int i = 0; i < COOP_WEAPON_SLOTS; i++) s = s*31 + me->GetWeapon(i).m_eWeaponType*1000003u + me->GetWeapon(i).m_nAmmoTotal;
	uint32 now = NowMs();
	if((s != sig && (!lastSave || (int32)(now - lastSave) >= 2000)) || (!lastSave || (int32)(now - lastSave) >= 30000)){
		sig = s;
		lastSave = now;
		SaveGuestProfileNow(coopAudit || saves++ == 0);
	}
}

void
LoadGuestProfile(void)
{
	// once per game, a re-join must not hand out the saved weapons and money again; a re-entry: the host's count of this guest's kills
	// restarted with the new link, so what the last link added is part of the base now (else the base would stay the profile's, the kills of
	// every earlier link be lost, and saved lower)
	if(guest.profileLoaded){
		guest.profileKills = CoopKillBase(false, guest.profileKills, CStats::PeopleKilledByPlayer);
		guest.profileHeadshots = CoopKillBase(false, guest.profileHeadshots, CStats::HeadsPopped);
		for(int i = 0; i < NUM_PEDTYPES; i++)
			guest.profilePedKills[i] = CoopKillBase(false, guest.profilePedKills[i], CStats::PedsKilledOfThisType[i]);
		return;
	}
	guest.profileLoaded = true;
	CPlayerPed *me = FindPlayerPed();
	char path[300];
	ProfilePath(path, sizeof(path));
	// test only: the profile carried weapons over from the run before
	if(TestEnv("COOP_FRESHPROFILE") && TestEnv("COOP_USERFILES")){
		remove(path);
		printf("[COOP] test: guest profile removed, starting fresh\n");
	}
	FILE *f = me ? fopen(path, "rb") : nil;
	if(!f) return;
	static uint8 stats[16384];
	ProfileHeader h;
	bool ok = fread(&h, sizeof(h), 1, f) == 1 && h.magic == COOP_PROFILE_MAGIC && h.version == 1 && h.statsSize <= sizeof(stats)
		&& fread(stats, h.statsSize, 1, f) == 1;
	fclose(f);
	if(!ok){
		printf("[COOP] guest profile unreadable, starting fresh\n");
		return;
	}
	me->m_fArmour = h.armour;	// money is the shared wallet (the host's save holds it), not the profile's
	for(int i = 0; i < COOP_WEAPON_SLOTS; i++)
		if(h.weapon[i] > COOP_WEAPON_UNARMED && CoopWeaponOK(h.weapon[i]) && h.ammo[i] > 0){
			me->GiveWeapon((eWeaponType)h.weapon[i], h.ammo[i]);
			// loaded and kept, as a weapon cheat does: GiveWeapon loads nothing, and VC's original would show the guest's restored guns and
			// their HUD icons (the model's txd) as nothing
			int mi = CWeaponInfo::GetWeaponInfo((eWeaponType)h.weapon[i])->m_nModelId;
			if(mi > 0 && !CStreaming::HasModelLoaded(mi)) CStreaming::RequestModel(mi, STREAMFLAGS_DONT_REMOVE);
			mi = CoopWeaponModel2(h.weapon[i]);	// VC's minigun: its barrels are a second model
			if(mi > 0 && !CStreaming::HasModelLoaded(mi)) CStreaming::RequestModel(mi, STREAMFLAGS_DONT_REMOVE);
		}
	CStreaming::LoadAllRequestedModels(false);
	CStats::LoadStats(stats, h.statsSize);
	guest.profileKills = CStats::PeopleKilledByPlayer;
	guest.profileHeadshots = CStats::HeadsPopped;
	memcpy(guest.profilePedKills, CStats::PedsKilledOfThisType, sizeof(guest.profilePedKills));
	int nw = 0, ammo = 0;
	for(int i = 0; i < COOP_WEAPON_SLOTS; i++) if(h.weapon[i] > COOP_WEAPON_UNARMED){
		nw++;
		ammo += h.ammo[i];
	}
	printf("[COOP] guest profile loaded: money %d, kills %d, %d weapons with %d ammo, armour %.0f\n",
		h.money, guest.profileKills, nw, ammo, h.armour);
}
