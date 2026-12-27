// The player tag: over the other player's head (or the car they sit in) their health, armour, weapon and ammo. Each player's own choice
// (the CO-OP page's PLAYER TAG row, [coop] tag=on|off), on by default: nothing of it reaches the other game. The host's health and armour
// and both players' ammo are not in the state packet, so each side sends its own in a block (COOP_BLOCK_VITALS); from a build without the
// block the tag shows the weapon alone.
#include "coop_internal.h"

#define COOP_VITALS_RESEND_MS 500	// unchanged vitals go again this often: heals a lost packet
#define COOP_VITALS_CHANGE_MS 200	// and in every state packet this long after a change
#define COOP_TAG_RANGE_M 80.0f	// farther than this from the camera there is no tag
#define COOP_TAG_SIGHT_MS 300	// the tag stays this long after a wall came between: a pillar passed does not make it flicker
#define COOP_TAG_HEAD_M 1.15f	// over the ped's middle, clear of a hat
#define COOP_TAG_ROOF_M 0.4f	// over the car's highest point

int8 CCoop::tagSetting = 1;

const char *
CCoop::TagMenuText(void)
{
	return tagSetting ? "PLAYER TAG: ON" : "PLAYER TAG: OFF";
}

void
CCoop::TagMenuNext(void)
{
	tagSetting = !tagSetting;
	CoopIniWrite("coop", "tag", tagSetting ? "on" : "off");
	printf("[COOP] menu: PLAYER TAG %s\n", tagSetting ? "ON" : "OFF");
}

static uint16
VitalsUnit(float v)
{
	return (uint16)Clamp(v, 0.0f, 65535.0f);
}

int
FillVitalsBlock(uint8 *out, int cap)
{
	CPlayerPed *me = FindPlayerPed();
	BlockVitals v;
	if(!me || cap < (int)sizeof(v)) return 0;
	memset(&v, 0, sizeof(v));
	v.health = VitalsUnit(me->m_fHealth);
	v.maxHealth = VitalsUnit(COOP_PLAYER_MAX_HEALTH);
	v.armour = VitalsUnit(me->m_fArmour);
	v.maxArmour = VitalsUnit(GameMaxArmour());
	CWeapon *w = me->GetWeapon();
	v.ammoClip = VitalsUnit((float)w->m_nAmmoInClip);
	v.ammoTotal = VitalsUnit((float)w->m_nAmmoTotal);
	uint32 now = NowMs();
	if(memcmp(&v, &coopLink.vitalsOut, sizeof(v))){
		coopLink.vitalsOut = v;
		coopLink.vitalsChangedAt = now;
	}
	if(!CoopWithin(now, coopLink.vitalsChangedAt, COOP_VITALS_CHANGE_MS) && !CoopLongAgo(now, coopLink.vitalsSentAt, COOP_VITALS_RESEND_MS))
		return 0;
	coopLink.vitalsSentAt = now;
	memcpy(out, &v, sizeof(v));
	return sizeof(v);
}

void
ApplyVitalsBlock(const uint8 *data, int len)
{
	CoopBlockCopy(&coopLink.vitalsIn, sizeof(coopLink.vitalsIn), data, len);
	coopLink.vitalsInHave = true;
}

// where the tag hangs: over the head on foot, over the roof of the car the avatar sits in
static CVector
TagAnchor(void)
{
	CVehicle *v = proxy->bInVehicle ? proxy->m_pMyVehicle : nil;
	CVector at = v ? v->GetPosition() : proxy->GetPosition();
	at.z += v ? v->GetColModel()->boundingBox.max.z + COOP_TAG_ROOF_M : COOP_TAG_HEAD_M;
	return at;
}

// buildings alone hide the tag; seen a moment ago still counts
static bool
TagInSight(const CVector &at)
{
	static uint32 seenAt;	// style-ok: function-static, this screen's, a stale value only shows the tag for a moment
	uint32 now = NowMs();
	if(CWorld::GetIsLineOfSightClear(TheCamera.GetPosition(), at, true, false, false, false, false, false, false)) seenAt = now;
	return CoopWithin(now, seenAt, COOP_TAG_SIGHT_MS);
}

// the text line: the time left of a player who is down, else the weapon and its ammo; "" for bare hands
static void
TagText(char *out, size_t n)
{
	out[0] = 0;
	if(remote.revive & REV_DOWN){
		snprintf(out, n, "DOWN: %d S", remote.downLeft);
		return;
	}
	if(remote.weapon <= COOP_WEAPON_UNARMED || remote.weapon >= COOP_WEAPON_TYPES) return;
	const char *name = GameWeaponName(remote.weapon);
	char ammo[16] = "";
	bool melee = CWeaponInfo::GetWeaponInfo((eWeaponType)remote.weapon)->m_eWeaponFire == WEAPON_FIRE_MELEE;
	if(coopLink.vitalsInHave && !melee) CoopTagAmmo(coopLink.vitalsIn.ammoClip, coopLink.vitalsIn.ammoTotal, ammo, sizeof(ammo));
	snprintf(out, n, "%s%s%s", name, name[0] && ammo[0] ? "  " : "", ammo);
}

// a bar of the tag: dark for what is gone, the colour for what is left
static void
TagBar(float left, float top, float width, float height, float fill, const CRGBA &colour)
{
	CSprite2d::DrawRect(CRect(left, top, left + width, top + height), CRGBA(45, 45, 50, 220));
	if(fill > 0.0f) CSprite2d::DrawRect(CRect(left, top, left + width*fill, top + height), colour);
}

void
DrawPlayerTag(void)
{
	if(!CCoop::tagSetting || coopState != COOP_LINKED || !haveRemote || !(isHost || guest.guestActive) || !HudWorldShown()) return;
	if(!proxy || !PedAlive(proxy, proxyRef) || !proxy->bIsVisible) return;
	CVector at = TagAnchor();
	float dist = (at - TheCamera.GetPosition()).Magnitude(), x, y;
	if(dist > COOP_TAG_RANGE_M || !TagInSight(at) || !GameWorldToScreen(at, x, y)) return;

	const float barWidth = 46.0f, barHeight = 4.0f, gap = 2.0f, pad = 2.0f, textHeight = 11.0f;	// in the HUD's 640x448 units
	float scale = CoopTagScale(dist);
	float ux = SCREEN_SCALE_X(scale), uy = SCREEN_SCALE_Y(scale);
	const BlockVitals &v = coopLink.vitalsIn;
	bool bars = coopLink.vitalsInHave, armour = bars && v.armour > 0;
	char text[48];
	TagText(text, sizeof(text));
	if(!bars && !text[0]) return;
	static wchar wide[48];	// style-ok: function-static, the font keeps the pointer until the frame is drawn
	float textWidth = 0.0f;
	if(text[0]){
		HudFontPlain();
		CFont::SetCentreOff();
		CFont::SetFontStyle(COOP_HUD_FONT);
		CFont::SetScale(SCREEN_SCALE_X(0.36f*scale), SCREEN_SCALE_Y(0.75f*scale));
		AsciiToUnicode(text, wide);
		textWidth = CFont::GetStringWidth(wide, true);
	}
	float width = Max(bars ? barWidth*ux : 0.0f, textWidth);
	float height = (text[0] ? textHeight*uy : 0.0f) + (bars ? barHeight*uy : 0.0f) + (armour ? (barHeight + gap)*uy : 0.0f)
		+ (text[0] && bars ? gap*uy : 0.0f);
	float left = x - width/2, top = y - height;
	CSprite2d::DrawRect(CRect(left - pad*ux, top - pad*uy, left + width + pad*ux, y + pad*uy), CRGBA(8, 9, 14, 130));
	if(text[0]){
		CFont::SetColor(CRGBA(255, 255, 255, 235));
		CFont::PrintString(x - textWidth/2, top, wide);
		top += (textHeight + gap)*uy;
	}
	float barLeft = x - barWidth*ux/2;
	if(armour){
		TagBar(barLeft, top, barWidth*ux, barHeight*uy, CoopTagFill(v.armour, v.maxArmour), CRGBA(150, 190, 235, 240));
		top += (barHeight + gap)*uy;
	}
	if(bars){
		float fill = CoopTagFill(v.health, v.maxHealth);
		CRGBA colour = fill > 0.5f ? CRGBA(110, 205, 110, 240) : fill > 0.25f ? CRGBA(240, 190, 70, 240) : CRGBA(225, 70, 60, 240);
		TagBar(barLeft, top, barWidth*ux, barHeight*uy, fill, colour);
	}
	static uint32 said;	// style-ok: function-static, a log line's throttle
	if(coopAudit && CoopEvery(said, 1000))
		printf("[COOP] player tag at %.2f %.2f, %.0f m: health %d/%d armour %d/%d text '%s'\n", x/SCREEN_WIDTH, y/SCREEN_HEIGHT, dist,
			bars ? v.health : -1, bars ? v.maxHealth : -1, bars ? v.armour : -1, bars ? v.maxArmour : -1, text);
}
