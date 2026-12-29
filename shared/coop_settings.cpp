// The CO-OP page's sub-menus: the plugin's settings in the menu, sorted. The game directory makes the pages from the lists below, asks
// for the texts and passes the picks. The key rows take the next key pressed and apply at once (CCoop::keys); NET MTU is written to the
// ini and taken at the next host or join (WireLimit, read at each OpenSocket); UPDATES, UPDATE CHANNEL and CRASH REPORTS are written to
// the ini and taken at the next game start.
#include "coop_internal.h"
#include "coop_transport.h"
#include "coop_update.h"

#define COOP_KEY_PASTE 3	// its key in CCoop::keys
#define COOP_VK_ESC 27
#define COOP_REFUSED_SHOWN_MS 1500	// the row says this long that the key is another row's

static const int mtuChoices[] = { 576, 900, COOP_WIRE_LIMIT, COOP_MAX_PACKET };
static const struct { const char *row, *title, *ini; } keyRows[ARRAY_SIZE(CCoop::keys)] = {	// CCoop::keys' order
	{ "CO_KHOS", "HOST", "host" },
	{ "CO_KJOI", "JOIN", "join" },
	{ "CO_KONL", "ONLINE", "online" },
	{ "CO_KPAS", "PASTE", "paste" },
	{ "CO_KCHA", "CHAT", "chat" },
};
static const struct { const char *page, *title, *rows[6]; } settingsPages[] = {	// each list ends with a nil
	{ "CO_MPLR", "PLAYER", { "CO_SKIN", "CO_NAME", "CO_TAG" } },
	{ "CO_MGAM", "GAME", { "CO_ONOF", "CO_PLRS", "CO_FPS", "CO_SREV" } },
	{ "CO_MKEY", "KEYS", { "CO_KHOS", "CO_KJOI", "CO_KONL", "CO_KPAS", "CO_KCHA" } },
	{ "CO_MNET", "NETWORK AND UPDATES", { "CO_SMTU", "CO_SUPD", "CO_SCHN", "CO_SCRP" } },
};
static int setsMtu;	// [net] mtu, as WireLimit clamps it
static bool setsNoCheck, setsDev, setsNoCrash;	// [update] check=off, [update] channel=dev, [crash] report=off
static int captureKey = -1;	// the key (of CCoop::keys) whose row waits for the next key pressed, -1 none
static bool captureClosing;	// the key that ended the wait is still down: the menu would take it
static uint32 captureRefusedAt;	// when the key pressed was another row's

// [keys] host, join, online (F1-F12, a letter or a digit), chat (the same, or empty), paste (one, with Ctrl); trainers and mod menus take
// F keys. No file, or a line missing or unreadable: what it was, but a chat key nobody chose gives way to the other three (CoopFreeChatKey)
void
CCoop::ReadKeys(void)
{
	bool chatChosen = false;
	for(int i = 0; i < (int)ARRAY_SIZE(keyRows); i++){
		char v[16];
		CoopIniString("keys", keyRows[i].ini, "?", v, sizeof(v));
		if(!v[0] && i == COOP_KEY_CHAT){	// chat= with nothing after it: no chat here
			keys[i] = 0;
			chatChosen = true;
		}
		if(!v[0] || !strcmp(v, "?")) continue;
		for(char *c = v; *c; c++) if(*c >= 'a' && *c <= 'z') *c -= 'a' - 'A';
		int f = v[0] == 'F' && v[1] ? atoi(v + 1) : 0;
		if(i != COOP_KEY_PASTE && f >= 1 && f <= COOP_LAST_FKEY) keys[i] = f;
		else if(!v[1] && ((v[0] >= 'A' && v[0] <= 'Z') || (v[0] >= '0' && v[0] <= '9'))) keys[i] = v[0];
		else{
			printf("[COOP] %s=%s in the ini is no key (F1-F12, a letter or a digit%s): ignored\n",
				keyRows[i].ini, v, i == COOP_KEY_PASTE ? "; paste takes no F key" : "");
			continue;
		}
		if(i == COOP_KEY_CHAT) chatChosen = true;
	}
	uint8 chat = keys[COOP_KEY_CHAT];
	if(!chatChosen && chat) keys[COOP_KEY_CHAT] = CoopFreeChatKey(chat, keys[0], keys[1], keys[2]);
	if(!chatChosen && keys[COOP_KEY_CHAT] != chat)
		printf("[COOP] the chat's key is another co-op key in the ini: chat is on %s\n", KeyName(COOP_KEY_CHAT));
	printf("[COOP] keys: host %s, join %s, online %s, paste Ctrl+%s, chat %s\n", KeyName(0), KeyName(1), KeyName(2), KeyName(3), KeyName(4));
}

// the rows' values, fresh from the ini (the page was entered; before the first game nothing has read the keys yet)
void
CCoop::SettingsMenuLoad(void)
{
	ReadKeys();
	setsMtu = Clamp(CoopIniInt("net", "mtu", COOP_WIRE_LIMIT), COOP_WIRE_LIMIT_MIN, COOP_MAX_PACKET);
	char v[16];
	CoopIniString("update", "check", "ask", v, sizeof(v));
	setsNoCheck = !_stricmp(v, "off");
	CoopIniString("update", "channel", CoopVersionIsPre(COOP_VERSION) ? "dev" : "stable", v, sizeof(v));
	setsDev = !_stricmp(v, "dev");
	CoopIniString("crash", "report", "ask", v, sizeof(v));
	setsNoCrash = !_stricmp(v, "off") || !_stricmp(v, "no");
}

const char *
CCoop::SettingsPage(int i)
{
	return i < (int)ARRAY_SIZE(settingsPages) ? settingsPages[i].page : nil;
}

const char *
CCoop::SettingsPageRow(const char *page, int i)
{
	for(int p = 0; p < (int)ARRAY_SIZE(settingsPages); p++)
		if(!strcmp(page, settingsPages[p].page)) return i < (int)ARRAY_SIZE(settingsPages[p].rows) ? settingsPages[p].rows[i] : nil;
	return nil;
}

// a row was picked, by its name: a key row waits for its key, a value row goes to its next value and writes the ini
void
CCoop::SettingsMenuPick(const char *row)
{
	if(SettingsTyping()) return;
	for(int i = 0; i < (int)ARRAY_SIZE(keyRows); i++) if(!strcmp(row, keyRows[i].row)){
		captureKey = i;
		captureClosing = false;
		captureRefusedAt = 0;
		return;
	}
	if(!strcmp(row, "CO_SKIN")) SkinMenuPick();
	else if(!strcmp(row, "CO_NAME")) NameMenuPick();	// typed into the row
	else if(!strcmp(row, "CO_TAG")) TagMenuNext();
	else if(!strcmp(row, "CO_PLRS")) PlayersMenuPick();	// typed into the row
	else if(!strcmp(row, "CO_FPS")) FpsMenuNext();
	else if(!strcmp(row, "CO_ONOF")){
		printf("[COOP] menu: CO-OP > CO-OP %s\n", off ? "ON" : "OFF");
		SetOff(!off);
	}else if(!strcmp(row, "CO_SREV")) ReviveMenuNext();	// the host's, saved there
	else if(!strcmp(row, "CO_SMTU")){
		int at = 0;
		for(int i = 0; i < (int)ARRAY_SIZE(mtuChoices); i++) if(mtuChoices[i] == setsMtu) at = i;
		setsMtu = mtuChoices[(at + 1) % ARRAY_SIZE(mtuChoices)];
		char v[8];
		snprintf(v, sizeof(v), "%d", setsMtu);
		CoopIniWrite("net", "mtu", v);
		printf("[COOP] menu: settings: net mtu %d\n", setsMtu);
	}else if(!strcmp(row, "CO_SUPD")){
		setsNoCheck = !setsNoCheck;
		CoopIniWrite("update", "check", setsNoCheck ? "off" : "ask");
		printf("[COOP] menu: settings: update check %s\n", setsNoCheck ? "off" : "ask");
	}else if(!strcmp(row, "CO_SCHN")){
		setsDev = !setsDev;
		CoopIniWrite("update", "channel", setsDev ? "dev" : "stable");
		printf("[COOP] menu: settings: update channel %s\n", setsDev ? "dev" : "stable");
	}else if(!strcmp(row, "CO_SCRP")){
		setsNoCrash = !setsNoCrash;
		CoopIniWrite("crash", "report", setsNoCrash ? "off" : "ask");
		printf("[COOP] menu: settings: crash reports %s\n", setsNoCrash ? "off" : "ask");
	}
}

// a sub-menu's or a row's text by its name; nil: not one of these (skin, name, tag, frame rate and CO-OP: ON/OFF are the game directory's)
const char *
CCoop::SettingsMenuText(const char *row)
{
	static char text[64];	// style-ok: function-static, the caller copies it
	for(int p = 0; p < (int)ARRAY_SIZE(settingsPages); p++) if(!strcmp(row, settingsPages[p].page)) return settingsPages[p].title;
	if(!strcmp(row, "CO_PLRS")) return PlayersMenuText();
	if(!strcmp(row, "CO_SREV")) return ReviveMenuText();
	if(!strcmp(row, "CO_SUPD")) return setsNoCheck ? "UPDATES: OFF" : "UPDATES: ASK";
	if(!strcmp(row, "CO_SCHN")) return setsDev ? "UPDATE CHANNEL: DEV" : "UPDATE CHANNEL: STABLE";
	if(!strcmp(row, "CO_SCRP")) return setsNoCrash ? "CRASH REPORTS: OFF" : "CRASH REPORTS: ASK";
	if(!strcmp(row, "CO_SMTU")){
		snprintf(text, sizeof(text), "NET MTU: %d", setsMtu);
		return text;
	}
	for(int i = 0; i < (int)ARRAY_SIZE(keyRows); i++){
		if(strcmp(row, keyRows[i].row)) continue;
		if(captureKey == i && !captureClosing){
			if(captureRefusedAt && CoopWithin(NowMs(), captureRefusedAt, COOP_REFUSED_SHOWN_MS)) return "TAKEN BY ANOTHER ROW: PRESS ANOTHER KEY";
			return i == COOP_KEY_CHAT ? "PRESS A KEY, BACKSPACE FOR OFF" : "PRESS A KEY";
		}
		snprintf(text, sizeof(text), "%s KEY: %s%s", keyRows[i].title, i == COOP_KEY_PASTE ? "CTRL+" : "", KeyName(i));
		return text;
	}
	return nil;
}

// a key row waits: the menu and its page changes take no key
bool
CCoop::SettingsTyping(void)
{
	return captureKey >= 0;
}

static bool
KeyJustDown(int c)
{
	return CPad::NewKeyState.VK_KEYS[c] && !CPad::OldKeyState.VK_KEYS[c];
}

// an F key (1-12), a letter or a digit that went down this frame, as CCoop::keys holds it; 0 none
static int
BindableKeyDown(void)
{
	for(int f = 1; f <= COOP_LAST_FKEY; f++) if(CPad::GetPad(0)->GetFJustDown(f - 1)) return f;
	for(int c = 'A'; c <= 'Z'; c++) if(KeyJustDown(c)) return c;
	for(int c = '0'; c <= '9'; c++) if(KeyJustDown(c)) return c;
	return 0;
}

// host, join, online and chat on one key: the first of them always won and the others could never be pressed. Paste is Ctrl+ its key, so
// it may share one with them
static bool
KeyTaken(int which, int key)
{
	for(int i = 0; i < (int)ARRAY_SIZE(keyRows) && which != COOP_KEY_PASTE; i++)
		if(i != which && i != COOP_KEY_PASTE && CCoop::keys[i] == key) return true;
	return false;
}

// every menu frame, after the menu's own: the waiting row takes the next key pressed, Esc keeps the old one, Backspace leaves the chat
// without one. rowShown false: the page is gone, nothing waits
void
CCoop::SettingsMenuFrame(bool rowShown)
{
	if(captureKey < 0) return;
	if(!rowShown){
		captureKey = -1;
		return;
	}
	CKeyboardState &k = CPad::NewKeyState, &o = CPad::OldKeyState;
	if(captureClosing){
		if(!k.ESC && !k.VK_KEYS[COOP_VK_ESC] && !k.BACKSP && !o.ESC && !o.VK_KEYS[COOP_VK_ESC] && !o.BACKSP) captureKey = -1;
		return;
	}
	if((k.ESC && !o.ESC) || KeyJustDown(COOP_VK_ESC)){
		captureClosing = true;
		return;
	}
	int key = BindableKeyDown();
	bool none = captureKey == COOP_KEY_CHAT && k.BACKSP && !o.BACKSP;
	if((!key && !none) || (captureKey == COOP_KEY_PASTE && key <= COOP_LAST_FKEY)) return;	// paste takes no F key
	if(!none && KeyTaken(captureKey, key)){
		captureRefusedAt = NowMs() | 1;
		return;
	}
	keys[captureKey] = none ? 0 : key;
	CoopIniWrite("keys", keyRows[captureKey].ini, none ? "" : KeyName(captureKey));
	printf("[COOP] menu: settings: %s key now %s\n", keyRows[captureKey].ini, KeyName(captureKey));
	captureClosing = true;
}
