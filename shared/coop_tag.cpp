// The player tag: over the other player's head (or the car they sit in) their wanted level as a row of stars, their name, a white armour
// bar over a red health bar, and beside the bars the icon of the weapon in their hand. Each player's own choice (the PLAYER
// TAG row, [coop] tag=on|off), on by default. The host's health and armour are not in the state packet, so each side sends its own in a
// block (COOP_BLOCK_VITALS), and its name ([coop] name=) in another (COOP_BLOCK_NAME); from a build without them the tag shows PLAYER 1 or
// 2 and the weapon.
#include "coop_internal.h"
#include "Wanted.h"

#define COOP_VITALS_RESEND_MS 500	// unchanged vitals go again this often: heals a lost packet
#define COOP_VITALS_CHANGE_MS 200	// and in every state packet this long after a change
#define COOP_NAME_RESEND_MS 2000	// the name goes this often: heals a lost packet
#define COOP_TAG_SIGHT_MS 300	// the tag stays this long after a wall came between: a pillar passed does not make it flicker
#define COOP_TAG_HEAD_M 1.15f	// over the ped's middle, clear of a hat
#define COOP_TAG_ROOF_M 0.4f	// over the car's highest point
// the tag's parts in the HUD's 640x448 units
#define COOP_TAG_BAR 46.0f
#define COOP_TAG_ICON 13.0f
#define COOP_TAG_ICON_GAP 3.0f
#define COOP_TAG_TEXT 16.0f
#define COOP_TAG_STAR 12.0f
#define COOP_TAG_GRID_GAP 6.0f	// between the tags of players in one car
#define COOP_TAG_SHARED 0.7f	// and their size

// beside the usual place in the tag's own units, and the share of the usual size
struct TagPlace {
	float x, y, shrink;
};
static TagPlace TagPlaceOf(const TagShown *tags, int n, int i);
static void DrawTagOf(const PlayerLook &p, uint32 &seenAt, const TagPlace &place);

// once: with the other settings, or before that when the main menu shows the rows (III and San Andreas read the rest at the first game frame)
void
TagReadSettings(void)
{
	static bool once;
	if(once) return;
	once = true;
	char v[64];
	CoopIniString("coop", "tag", "on", v, sizeof(v));
	CCoop::tagSetting = strcmp(v, "off") && strcmp(v, "OFF") && strcmp(v, "0");
	CoopIniString("coop", "name", "", v, sizeof(v));
	CoopTagName(v, CCoop::playerName, sizeof(CCoop::playerName));
}

const char *
CCoop::TagMenuText(void)
{
	TagReadSettings();
	return tagSetting ? "PLAYER TAG: ON" : "PLAYER TAG: OFF";
}

void
CCoop::TagMenuNext(void)
{
	TagReadSettings();
	tagSetting = !tagSetting;
	CoopIniWrite("coop", "tag", tagSetting ? "on" : "off");
	printf("[COOP] menu: PLAYER TAG %s\n", tagSetting ? "ON" : "OFF");
}

// the PLAYER NAME row's typing, and the PLAYERS row's: idle, open (keys go into nameEntry), or closing until the key
// that ended it is up, or the menu would take it
enum { NAME_IDLE, NAME_OPEN, NAME_CLOSING };
COOP_SCRATCH static uint8 nameState;	// one for all the guests' places
COOP_SCRATCH static bool typePlayers;	// it is the PLAYERS row's
COOP_SCRATCH static char nameEntry[COOP_NAME_CHARS + 1];
COOP_SCRATCH static bool nameEnterHeld;	// the Enter that picked the row is still down

bool
CCoop::NameTyping(void)
{
	return nameState != NAME_IDLE;
}

const char *
CCoop::NameMenuText(void)
{
	TagReadSettings();
	static char text[64];	// style-ok: function-static, the caller copies it or the game keeps the returned text
	if(nameState == NAME_OPEN && !typePlayers) snprintf(text, sizeof(text), "TYPE NAME: %s%s", nameEntry, NowMs()/400 % 2 ? "-" : "");
	else snprintf(text, sizeof(text), "PLAYER NAME: %s", playerName[0] ? playerName : "NOT SET");
	return text;
}

void
CCoop::NameMenuPick(void)
{
	if(nameState != NAME_IDLE) return;
	TagReadSettings();
	snprintf(nameEntry, sizeof(nameEntry), "%s", playerName);
	typePlayers = false;
	nameEnterHeld = true;
	nameState = NAME_OPEN;
}

bool
CCoop::PlayersTyping(void)
{
	return typePlayers && nameState != NAME_IDLE;
}

static bool
PlayersIsHosts(void)
{
	return !isHost && coopState == COOP_LINKED;
}

const char *
CCoop::PlayersMenuText(void)
{
	static char text[64];	// style-ok: function-static, the caller copies it or the game keeps the returned text
	if(typePlayers && nameState == NAME_OPEN)
		snprintf(text, sizeof(text), "PLAYERS (2-%d): %s%s", MULTI_MAX + 1, nameEntry, NowMs()/400 % 2 ? "-" : "");
	else if(PlayersIsHosts()) snprintf(text, sizeof(text), "PLAYERS: SET BY HOST");
	else snprintf(text, sizeof(text), "PLAYERS: %d", PlayersSetting());
	return text;
}

void
CCoop::PlayersMenuPick(void)
{
	if(nameState != NAME_IDLE) return;
	if(PlayersIsHosts()){
		Say("THE HOST SETS PLAYERS.");
		return;
	}
	nameEntry[0] = 0;
	typePlayers = true;
	nameEnterHeld = true;
	nameState = NAME_OPEN;
}

// the number typed, or stepped with the pad from the one set
static void
PlayersEntryFrame(void)
{
	CKeyboardState &k = CPad::NewKeyState, &o = CPad::OldKeyState;
	size_t len = strlen(nameEntry);
	for(int c = '0'; c <= '9' && len < 3; c++){
		if(!k.VK_KEYS[c] || o.VK_KEYS[c] || (c == '0' && !len)) continue;
		nameEntry[len++] = c;
		nameEntry[len] = 0;
	}
	if(k.BACKSP && !o.BACKSP && len > 0) nameEntry[len - 1] = 0;
	CPad *pad = CPad::GetPad(0);
	int step = (pad->NewState.DPadRight && !pad->OldState.DPadRight) - (pad->NewState.DPadLeft && !pad->OldState.DPadLeft);
	if(step) snprintf(nameEntry, sizeof(nameEntry), "%d", Clamp((nameEntry[0] ? atoi(nameEntry) : CCoop::PlayersSetting()) + step, 2, MULTI_MAX + 1));
}

void
CCoop::NameMenuFrame(bool rowShown)
{
	if(nameState == NAME_IDLE) return;
	if(!rowShown){
		nameState = NAME_IDLE;
		return;
	}
	CKeyboardState &k = CPad::NewKeyState, &o = CPad::OldKeyState;
	CPad *pad = CPad::GetPad(0);
	bool enterDown = k.ENTER || k.EXTENTER || (typePlayers && pad->NewState.Cross), escDown = k.ESC || k.VK_KEYS[27];
	if(nameState == NAME_CLOSING){
		if(!enterDown && !escDown && !o.ENTER && !o.EXTENTER && !o.ESC && !o.VK_KEYS[27] && !(typePlayers && pad->OldState.Cross)) nameState = NAME_IDLE;
		return;
	}
	size_t len = strlen(nameEntry);
	if(typePlayers) PlayersEntryFrame();
	else for(int c = ' '; c < COOP_TYPED_KEYS && len < COOP_NAME_CHARS; c++){
		bool letter = c >= 'A' && c <= 'Z';
		if(!letter && !(c >= '0' && c <= '9') && c != ' ' && c != '-' && c != '.') continue;
		if(!k.VK_KEYS[c] || o.VK_KEYS[c]) continue;
		nameEntry[len++] = letter && !k.LSHIFT && !k.RSHIFT ? c + 32 : c;
		nameEntry[len] = 0;
	}
	if(!typePlayers && k.BACKSP && !o.BACKSP && len > 0) nameEntry[len - 1] = 0;
	if(nameEnterHeld){
		nameEnterHeld = enterDown;
		return;
	}
	if(!enterDown && !escDown) return;
	if(enterDown && typePlayers){
		if(nameEntry[0]) CCoop::PlayersSet(atoi(nameEntry));
	}else if(enterDown){
		CoopTagName(nameEntry, playerName, sizeof(playerName));
		CoopIniWrite("coop", "name", playerName);
		coopLink.nameSentAt = 0;	// the other player's game gets it with the next packet
		printf("[COOP] menu: player name set (%d characters)\n", (int)strlen(playerName));	// not the name: a report carries the log
	}
	nameState = NAME_CLOSING;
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

int
FillNameBlock(uint8 *out, int cap)
{
	uint32 now = NowMs();
	if(cap < COOP_NAME_CHARS || !CoopLongAgo(now, coopLink.nameSentAt, COOP_NAME_RESEND_MS)) return 0;
	coopLink.nameSentAt = now;
	memset(out, 0, COOP_NAME_CHARS);
	memcpy(out, CCoop::playerName, strlen(CCoop::playerName));
	return COOP_NAME_CHARS;
}

void
ApplyNameBlock(const uint8 *data, int len)
{
	char raw[COOP_NAME_CHARS + 1] = "";
	CoopBlockCopy(raw, COOP_NAME_CHARS, data, len);
	CoopTagName(raw, coopLink.nameIn, sizeof(coopLink.nameIn));	// the other side's bytes: only what the font draws gets through
}

// where the tag hangs: over the head on foot, over the roof of the car the avatar sits in
static CVector
TagAnchor(CPed *ped)
{
	CVehicle *v = ped->bInVehicle ? ped->m_pMyVehicle : nil;
	CVector at = v ? v->GetPosition() : ped->GetPosition();
	at.z += v ? v->GetColModel()->boundingBox.max.z + COOP_TAG_ROOF_M : COOP_TAG_HEAD_M;
	return at;
}

// buildings alone hide the tag; seen a moment ago still counts
static bool
TagInSight(const CVector &at, uint32 &seenAt)
{
	uint32 now = NowMs();
	if(CWorld::GetIsLineOfSightClear(TheCamera.GetPosition(), at, true, false, false, false, false, false, false)) seenAt = now;
	return CoopWithin(now, seenAt, COOP_TAG_SIGHT_MS);
}

// the tag's top line: the player's name, or the time left while they are down
static void
TagText(const PlayerLook &p, char *out, size_t n)
{
	if(p.revive & REV_DOWN) snprintf(out, n, "DOWN: %d S", p.downLeft);
	else if(p.name[0]) snprintf(out, n, "%s", p.name);
	else snprintf(out, n, "PLAYER %d", p.num);
}

// the other player's wanted level: the host keeps the guest's on its stand-in, the guest gets the host's in the state packet
static int
TagStars(void)
{
	int level = remote.hostWanted;
	if(isHost) level = host.sensor && host.sensor->m_pWanted ? host.sensor->m_pWanted->GetWantedLevel() : 0;
	return Clamp(level, 0, COOP_TAG_STARS);
}

// a text with a black outline, in the font and scale set before; the font keeps the pointer until the frame is drawn
static void
TagPrint(float left, float top, float edgeX, float edgeY, wchar *text, const CRGBA &colour, float fade)
{
	static const int8 around[][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } };	// style-ok: function-static, a constant table
	CFont::SetColor(CRGBA(0, 0, 0, (uint8)(235*fade)));
	for(const int8 *a : around) CFont::PrintString(left + a[0]*edgeX, top + a[1]*edgeY, text);
	CFont::SetColor(CRGBA(colour.r, colour.g, colour.b, (uint8)(colour.a*fade)));
	CFont::PrintString(left, top, text);
}

// a bar with its dark border (edge) around it: a dim shade of the colour for what is gone, the colour for what is left; fade: CoopTagFade
static void
TagBar(float left, float top, float width, float height, float edgeX, float edgeY, float fill, const CRGBA &colour, float fade)
{
	uint8 back = (uint8)(235*fade);
	CSprite2d::DrawRect(CRect(left - edgeX, top - edgeY, left + width + edgeX, top + height + edgeY), CRGBA(0, 0, 0, back));
	CSprite2d::DrawRect(CRect(left, top, left + width, top + height), CRGBA(colour.r/4, colour.g/4, colour.b/4, back));
	if(fill > 0.0f) CSprite2d::DrawRect(CRect(left, top, left + width*fill, top + height), CRGBA(colour.r, colour.g, colour.b, (uint8)(colour.a*fade)));
}

void
OwnRemoteLook(PlayerLook &p)
{
	memset(&p, 0, sizeof(p));
	p.ped = proxy && PedAlive(proxy, proxyRef) ? proxy : nil;
	snprintf(p.name, sizeof(p.name), "%s", coopLink.nameIn);
	memcpy(p.outfit, remote.outfit, sizeof(p.outfit));
	memcpy(p.skin, remote.skin, sizeof(p.skin));
	if(coopLink.vitalsInHave) p.vitals = coopLink.vitalsIn;
	p.weapon = (uint8)Clamp(remote.weapon, 0, 255);
	p.revive = remote.revive;
	p.downLeft = remote.downLeft;
	p.stars = (uint8)TagStars();
	p.num = isHost ? 2 + CoopMultiCur() : 1;
}

void
DrawPlayerTag(void)
{
	if(!CCoop::tagSetting || coopState != COOP_LINKED || !haveRemote || !(isHost || guest.guestActive) || !HudWorldShown()) return;
	static uint32 seenAt;	// style-ok: function-static, this screen's, a stale value only shows the tag for a moment
	TagShown tags[COOP_TAGS_MAX];
	OwnRemoteLook(tags[0].look);
	tags[0].seenAt = &seenAt;
	int n = 1 + PeerTags(tags + 1, COOP_TAGS_MAX - 1);
	for(int i = 0; i < n; i++){	// by player number: the host's own link changes, a place in the grid must not
		for(int k = i; k > 0 && tags[k].look.num < tags[k - 1].look.num; k--){
			TagShown t = tags[k];
			tags[k] = tags[k - 1];
			tags[k - 1] = t;
		}
	}
	for(int i = 0; i < n; i++) DrawTagOf(tags[i].look, *tags[i].seenAt, TagPlaceOf(tags, n, i));
}

// the font and size of the tag's top line
static void
TagNameFont(float scale)
{
	HudFontPlain();
	GameFontNoShadow();
	CFont::SetCentreOff();
	CFont::SetFontStyle(COOP_HUD_FONT);
	CFont::SetScale(SCREEN_SCALE_X(0.4f*scale), SCREEN_SCALE_Y(0.8f*scale));
}

// tag i's place: over its player, or in a grid two wide and smaller when others shown ride in the same car, all of them over one roof
static TagPlace
TagPlaceOf(const TagShown *tags, int n, int i)
{
	TagPlace at = { 0.0f, 0.0f, 1.0f };
	CPed *me = tags[i].look.ped;
	if(!me || !me->bInVehicle || !me->m_pMyVehicle) return at;
	int count = 0, mine = 0;
	float left = 0.0f, right = 0.0f, height = COOP_TAG_ICON + COOP_TAG_TEXT;	// the largest tag's reach from its middle
	for(int k = 0; k < n; k++){
		const PlayerLook &p = tags[k].look;
		if(!p.ped || !p.ped->bIsVisible || !p.ped->bInVehicle || p.ped->m_pMyVehicle != me->m_pMyVehicle) continue;
		if(k == i) mine = count;
		count++;
		char text[COOP_NAME_CHARS + 8];
		wchar wide[COOP_NAME_CHARS + 8];
		TagText(p, text, sizeof(text));
		AsciiToUnicode(text, wide);
		TagNameFont(1.0f);
		float half = Max(CFont::GetStringWidth(wide, true)/SCREEN_SCALE_X(1.0f), p.stars*COOP_TAG_STAR)/2;
		left = Max(left, Max(half, COOP_TAG_BAR/2));
		right = Max(right, Max(half, COOP_TAG_BAR/2 + COOP_TAG_ICON_GAP + COOP_TAG_ICON));
		if(p.stars > 0) height = COOP_TAG_ICON + COOP_TAG_TEXT + COOP_TAG_STAR;
	}
	if(count < 2) return at;
	int row = mine/2, rows = (count + 1)/2;
	bool alone = mine == count - 1 && count % 2;	// the last of an odd number stands in the middle
	float step = left + right + COOP_TAG_GRID_GAP;
	at.shrink = COOP_TAG_SHARED;
	at.x = (alone ? 0.0f : mine % 2 ? step/2 : -step/2) + (left - right)/2;
	at.y = -(rows - 1 - row)*(height + COOP_TAG_GRID_GAP);
	return at;
}

static void
DrawTagOf(const PlayerLook &p, uint32 &seenAt, const TagPlace &place)
{
	if(!p.ped || !p.ped->bIsVisible) return;
	CVector at = TagAnchor(p.ped);
	float x, y, dist = (at - TheCamera.GetPosition()).Magnitude();
	float fade = CoopTagFade(dist);
	if(fade <= 0.0f || !TagInSight(at, seenAt) || !GameWorldToScreen(at, x, y)) return;

	const float barWidth = COOP_TAG_BAR, barHeight = 4.5f, barStep = 6.5f, iconSize = COOP_TAG_ICON;	// in the HUD's 640x448 units
	const float iconGap = COOP_TAG_ICON_GAP, textHeight = COOP_TAG_TEXT;
	const float starStep = COOP_TAG_STAR, starHeight = COOP_TAG_STAR;
	float scale = CoopTagScale(dist)*place.shrink;
	float ux = SCREEN_SCALE_X(scale), uy = SCREEN_SCALE_Y(scale);
	x += place.x*ux;
	y += place.y*uy;
	float edgeX = Max(ux, 1.0f), edgeY = Max(uy, 1.0f);	// a border and an outline of at least a pixel
	const BlockVitals &v = p.vitals;
	bool bars = v.maxHealth > 0, armour = bars && v.armour > 0;
	float left = x - barWidth*ux/2, healthTop = y - barHeight*uy, armourTop = healthTop - barStep*uy;	// the health bar stays put when the armour goes
	if(armour) TagBar(left, armourTop, barWidth*ux, barHeight*uy, edgeX, edgeY, CoopTagFill(v.armour, v.maxArmour), CRGBA(255, 255, 255, 245), fade);
	if(bars) TagBar(left, healthTop, barWidth*ux, barHeight*uy, edgeX, edgeY, CoopTagFill(v.health, v.maxHealth), CRGBA(215, 45, 60, 245), fade);
	bool icon = false;
	if(p.weapon < COOP_WEAPON_TYPES){
		float iconLeft = bars ? left + (barWidth + iconGap)*ux : x - iconSize*ux/2;	// without bars it stands under the name
		icon = GameDrawWeaponIcon(p.weapon, CRect(iconLeft, y - iconSize*uy, iconLeft + iconSize*ux, y), (uint8)(255*fade));
	}

	char text[COOP_NAME_CHARS + 8];
	TagText(p, text, sizeof(text));
	static wchar wide[COOP_NAME_CHARS + 8];	// style-ok: function-static, the font keeps the pointer until the frame is drawn
	AsciiToUnicode(text, wide);
	TagNameFont(scale);
	float textLeft = x - CFont::GetStringWidth(wide, true)/2;
	float textTop = y - (iconSize + textHeight)*uy;	// above the icon, which a name wider than the bars would run into
	uint32 own = PlayerColour(p.num);	// paler than on the radar
	TagPrint(textLeft, textTop, edgeX, edgeY, wide, CoopMultiMany() ? CRGBA((uint8)(128 + (own >> 25)), (uint8)(128 + (own >> 17 & 127)),
		(uint8)(128 + (own >> 9 & 127)), 255) : CRGBA(160, 205, 240, 255), fade);

	int stars = p.stars;
	if(stars > 0){
		static wchar star[2];	// style-ok: function-static, the font keeps the pointer until the frame is drawn
		star[0] = COOP_HUD_STAR;
		CFont::SetFontStyle(COOP_HUD_STAR_FONT);
		CFont::SetScale(SCREEN_SCALE_X(0.38f*scale), SCREEN_SCALE_Y(0.68f*scale));
		float starLeft = x - ((stars - 1)*starStep*ux + CFont::GetStringWidth(star, true))/2;
		for(int i = 0; i < stars; i++)
			TagPrint(starLeft + i*starStep*ux, textTop - starHeight*uy, edgeX, edgeY, star, CRGBA(COOP_HUD_STAR_COLOUR, 255), fade);
	}
	static uint32 said;	// style-ok: function-static, a log line's throttle
	if(coopAudit && CoopEvery(said, 1000))
		printf("[COOP] player tag at %.2f %.2f, %.0f m: '%s' health %d/%d armour %d/%d weapon %d icon %d stars %d\n", x/SCREEN_WIDTH, y/SCREEN_HEIGHT,
			dist, text, bars ? v.health : -1, bars ? v.maxHealth : -1, bars ? v.armour : -1, bars ? v.maxArmour : -1, p.weapon, icon, stars);
}
