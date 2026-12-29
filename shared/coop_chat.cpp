// The text chat: F5 opens a typing line (the ini's [keys] chat=, empty: no chat here), Enter sends, Esc closes. The lines stand top left
// and fade out together once nothing was said or typed for a while. A line goes as optional events (EV_CHAT, behind COOP_FEAT_CHAT) with
// its author's player number; names and colours are looked up by it. The host passes a guest's line on to its other guests.
// What was said is never logged (a player's log can go to the server).
#include "coop_internal.h"
#include "coop_multi.h"

#define COOP_CHAT_LINES 200	// kept to scroll back through
#define COOP_CHAT_ROWS 6	// shown while closed
#define COOP_CHAT_ROWS_OPEN 10	// and while typing
#define COOP_CHAT_SHOWN_MS 10000	// without a new line or typing the chat is gone after this
#define COOP_CHAT_FADE_MS 600	// ... fading this long
#define COOP_CHAT_NAME_WAIT_MS 2500	// "joined" waits this long for the other player's name
#define COOP_CHAT_PER_SECOND 5	// lines taken from the other side; more are dropped
#define COOP_CHAT_RECALL 16	// sent lines Up brings back
#define COOP_CHAT_WRAPS 10	// screen rows one line may take
#define COOP_CHAT_REPEAT_MS 400	// a held arrow or Delete repeats after this
#define COOP_CHAT_REPEAT_STEP_MS 40
#define COOP_CHAT_NOTICE 255	// a line by nobody: joined, left

struct ChatLine {
	uint8 who;	// COOP_PLAYER_*, or COOP_CHAT_NOTICE
	char name[COOP_NAME_CHARS + 3];	// as it was when the line came, with ": "
	char text[COOP_CHAT_CHARS + 1];
	float wrappedAt;	// the text width the rows below are for (0: not wrapped yet)
	uint8 rows, start[COOP_CHAT_WRAPS + 1];	// where each row starts in text; start[rows]: its end
};
static ChatLine lines[COOP_CHAT_LINES];
static unsigned lineCount;	// all there ever were: the newest is lines[(lineCount - 1) % COOP_CHAT_LINES]
static uint32 activeAt;	// the last line or typing
static uint32 cheatAt;	// when a cheat last ran here (0: none yet)
enum { CHAT_CLOSED, CHAT_OPEN, CHAT_CLOSING };	// closing: the keys stay the chat's until Enter and Esc are up, or the menu would take them
static uint8 chatState;
static char entry[COOP_CHAT_CHARS + 1];
static int caret, scrollRows;
static bool onlyLetters;	// the line so far is letters typed from its start: it may be the rest of a cheat
static char recall[COOP_CHAT_RECALL][COOP_CHAT_CHARS + 1];
static int recallCount, recallAt;	// lines sent; which one stands in the entry (recallCount: none)

bool CCoop::ChatOpen(void) { return chatState != CHAT_CLOSED; }

static void
AddLine(uint8 who, const char *name, const char *text)
{
	ChatLine &l = lines[lineCount++ % COOP_CHAT_LINES];
	l.who = who;
	snprintf(l.name, sizeof(l.name), "%s", name);
	snprintf(l.text, sizeof(l.text), "%s", text);
	l.wrappedAt = 0.0f;
	activeAt = NowMs();
}

// this player's number on a line: the host 0, the guests from 1
static uint8 Me(void) { return isHost ? COOP_PLAYER_HOST : (uint8)(CoopGuestNum() - 1); }

// host: the author is the guest whose variables are in
static void
AddSaid(uint8 who, const char *text)
{
	char peer[COOP_NAME_CHARS + 1] = "", name[COOP_NAME_CHARS + 3];
	const char *chosen = coopLink.nameIn;
	if(who == Me()) chosen = CCoop::playerName;
	else if(!isHost && who != COOP_PLAYER_HOST){
		PeerHere(who + 1, peer, sizeof(peer));
		chosen = peer;
	}
	if(chosen[0]) snprintf(name, sizeof(name), "%s: ", chosen);
	else snprintf(name, sizeof(name), "PLAYER %d: ", who + 1);
	AddLine(who, name, text);
}

// only what a line may hold: no control characters, no '~' (it starts the font's codes)
static bool
ChatChar(uint8 c)
{
	return c >= ' ' && c != '~' && c != 127;
}

// ---- the wire: a line in parts of COOP_CHAT_PART characters, in order (the event channel is reliable and ordered)
static void
SendLine(uint8 from, const char *text)
{
	int len = (int)strlen(text);
	coopLink.chatOut++;
	for(int at = 0, part = 0; at < len; at += COOP_CHAT_PART, part++){
		CoopEvent e = {};
		e.kind = EV_CHAT;
		EvChat c = {};
		c.from = from;
		c.line = coopLink.chatOut;
		c.part = (uint8)part;
		c.len = (uint8)len;
		memcpy(c.text, text + at, Min(len - at, COOP_CHAT_PART));
		static_assert(sizeof(EvChat) <= sizeof(CoopEvent) - offsetof(CoopEvent, hit), "a chat part fits an event");
		memcpy(&e.hit, &c, sizeof(c));
		QueueEvent(e);
	}
}

// to every guest that has the chat but the author's own game; on a guest: to the host
struct SendOut {
	uint8 from;
	int butCtx;	// -1: none
	const char *text;
};
static void
SendOne(const void *arg)
{
	const SendOut &s = *(const SendOut*)arg;
	if(CoopMultiCur() != s.butCtx && coopState == COOP_LINKED && (WireCommon() & COOP_FEAT_CHAT)) SendLine(s.from, s.text);
}

void
ApplyChatEvent(const CoopEvent &e)
{
	EvChat c;
	memcpy(&c, &e.hit, sizeof(c));
	CoopChatIn &in = coopLink.chatIn;
	if(c.part == 0){
		in.line = c.line;
		in.len = c.len;
		in.next = 0;
	}
	if(!in.len || in.len > COOP_CHAT_CHARS || c.line != in.line || c.len != in.len || c.part != in.next || c.part*COOP_CHAT_PART >= in.len) return;
	memcpy(in.text + c.part*COOP_CHAT_PART, c.text, Min(in.len - c.part*COOP_CHAT_PART, COOP_CHAT_PART));
	in.next++;
	if(in.next*COOP_CHAT_PART < in.len) return;
	char text[COOP_CHAT_CHARS + 1];
	int n = 0;
	for(int i = 0; i < in.len; i++) if(ChatChar(in.text[i])) text[n++] = in.text[i];
	text[n] = 0;
	in.len = 0;
	uint32 now = NowMs();
	if(!CoopWithin(now, in.secondAt, 1000)){
		in.secondAt = now;
		in.inSecond = 0;
	}
	if(!n || ++in.inSecond > COOP_CHAT_PER_SECOND*(isHost ? 1 : MULTI_MAX)) return;
	uint8 who = isHost ? (uint8)(CoopGuestNum() - 1) : c.from <= MULTI_MAX ? c.from : COOP_PLAYER_HOST;	// a guest's own word on it is not asked
	AddSaid(who, text);
	if(isHost){
		SendOut out = { who, CoopMultiCur(), text };
		CoopMultiEach(SendOne, &out);
	}
	printf("[COOP] chat: a line of %d characters came\n", n);
}

void
CCoop::ChatSay(const char *text)
{
	if(coopState != COOP_LINKED || !(WireCommon() & COOP_FEAT_CHAT)) return;
	SendOut out = { Me(), -1, text };
	CoopMultiEach(SendOne, &out);
	AddSaid(Me(), text);
	printf("[COOP] chat: my line of %d characters goes\n", (int)strlen(text));
}

// ---- typing
static void
SetEntry(const char *text)
{
	snprintf(entry, sizeof(entry), "%s", text);
	caret = (int)strlen(entry);
	onlyLetters = false;
}

static void
Insert(char c)
{
	int len = (int)strlen(entry);
	if(len >= COOP_CHAT_CHARS) return;
	memmove(entry + caret + 1, entry + caret, len - caret + 1);
	entry[caret++] = c;
}

static void
Erase(int at)
{
	if(at < 0 || !entry[at]) return;
	memmove(entry + at, entry + at + 1, strlen(entry + at));
	caret = Min(caret, at);
	onlyLetters = false;
}

static void
Close(void)
{
	chatState = CHAT_CLOSING;
	scrollRows = 0;
	CoopTyping(false);
	activeAt = NowMs();
}

static void
SendEntry(void)
{
	bool said = false;
	for(const char *c = entry; *c; c++) said |= *c != ' ';
	if(said){
		CCoop::ChatSay(entry);
		snprintf(recall[recallCount++ % COOP_CHAT_RECALL], sizeof(recall[0]), "%s", entry);
	}
	entry[0] = 0;
	Close();
}

static void
Recall(int step)
{
	int to = Clamp(recallAt + step, Max(recallCount - COOP_CHAT_RECALL, 0), recallCount);
	if(to == recallAt) return;
	recallAt = to;
	SetEntry(to == recallCount ? "" : recall[to % COOP_CHAT_RECALL]);
}

// a key without a character went down, or repeats while held
enum { KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_PAGEUP, KEY_PAGEDOWN, KEY_DELETE, KEY_HOME, KEY_END, KEY_COUNT };
static bool
KeyGoes(int key, uint32 now)
{
	static const uint8 codes[KEY_COUNT] = { 0x25, 0x27, 0x26, 0x28, 0x21, 0x22, 0x2E, 0x24, 0x23 };	// Windows' virtual keys
	static uint32 nextAt[KEY_COUNT];	// style-ok: function-static, when it goes again, 0: it is up
	if(!CoopKeyHeld(codes[key])){
		nextAt[key] = 0;
		return false;
	}
	if(nextAt[key] && (int32)(now - nextAt[key]) < 0) return false;
	nextAt[key] = (now + (nextAt[key] ? COOP_CHAT_REPEAT_STEP_MS : COOP_CHAT_REPEAT_MS)) | 1;
	return true;
}

static void
TypeChar(uint8 c)
{
	switch(c){
	case '\r':
		SendEntry();
		return;
	case 27:	// Esc
		entry[0] = 0;
		Close();
		return;
	case '\b':
		if(caret > 0) Erase(caret - 1);
		return;
	case 22:	// Ctrl+V
		onlyLetters = false;
		for(const char *p = CoopClipboard(); *p; p++){
			uint8 b = *p == '\n' || *p == '\t' ? ' ' : *p;
			if(ChatChar(b)) Insert(b);
		}
		return;
	default:
		break;
	}
	if(!ChatChar(c)) return;
	Insert(c);
	onlyLetters = onlyLetters && ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'));
	// a cheat with the chat's key in it: its letters before the chat opened, the key, and the line so far. It runs, and nothing is said
	if(!onlyLetters || CCoop::keys[COOP_KEY_CHAT] <= COOP_LAST_FKEY || !GameLineCheat(entry)) return;
	entry[0] = 0;
	Close();
	printf("[COOP] chat: the letters were a cheat, the chat closed\n");
}

static void
TypingFrame(uint32 now)
{
	while(uint8 c = CoopTypedChar()){
		activeAt = now;
		TypeChar(c);
		if(chatState != CHAT_OPEN) return;
	}
	if(KeyGoes(KEY_LEFT, now) && caret > 0) caret--;
	if(KeyGoes(KEY_RIGHT, now) && entry[caret]) caret++;
	if(KeyGoes(KEY_HOME, now)) caret = 0;
	if(KeyGoes(KEY_END, now)) caret = (int)strlen(entry);
	if(KeyGoes(KEY_DELETE, now)) Erase(caret);
	if(KeyGoes(KEY_UP, now)) Recall(-1);
	if(KeyGoes(KEY_DOWN, now)) Recall(1);
	if(KeyGoes(KEY_PAGEUP, now)) scrollRows += COOP_CHAT_ROWS_OPEN - 1;
	if(KeyGoes(KEY_PAGEDOWN, now)) scrollRows -= COOP_CHAT_ROWS_OPEN - 1;
	scrollRows = Max(scrollRows + CoopTypedWheel()*2, 0);	// DrawChat holds it at the oldest line
}

void
ChatCheatTyped(void)
{
	cheatAt = NowMs();
}

// the chat's key went down this frame, where a line can be typed
static bool
OpenKey(void)
{
	int key = CCoop::keys[COOP_KEY_CHAT];
	if(!key || coopState != COOP_LINKED || !HudWorldShown()) return false;
	if(cheatAt && CoopWithin(NowMs(), cheatAt, 200)) return false;	// the chat's key was the last letter of a cheat (GESUNDHEIT)
	CKeyboardState &k = CPad::NewKeyState, &o = CPad::OldKeyState;
	if(k.LCTRL || k.RCTRL) return false;
	return key <= COOP_LAST_FKEY ? k.F[key - 1] && !o.F[key - 1] : k.VK_KEYS[key] && !o.VK_KEYS[key];
}

static void
Open(void)
{
	activeAt = NowMs();
	if(!(WireCommon() & COOP_FEAT_CHAT)){
		AddLine(COOP_CHAT_NOTICE, "", "The other player's version has no chat");
		return;
	}
	chatState = CHAT_OPEN;
	onlyLetters = !entry[0];	// a line the menu or a cutscene cut off is still here
	caret = (int)strlen(entry);
	recallAt = recallCount;
	scrollRows = 0;
	CoopTyping(true);
}

// "joined" once the name is here, "left" with the link
static void
PeerNotices(void)	// guest: the same for the other guests
{
	static bool there[MULTI_MAX];	// style-ok: function-static, this game's screen
	static char names[MULTI_MAX][COOP_NAME_CHARS + 1];	// style-ok: function-static, the name "left" needs
	for(int i = 0; i < MULTI_MAX; i++){
		char name[COOP_NAME_CHARS + 1], text[COOP_NAME_CHARS + 16];
		bool here = PeerHere(i + 2, name, sizeof(name));
		if(coopState != COOP_LINKED) there[i] = false;	// the host's "left" says it
		if(here){
			if(name[0]) snprintf(names[i], sizeof(names[i]), "%s", name);
			else snprintf(names[i], sizeof(names[i]), "PLAYER %d", i + 2);
		}
		if(coopState != COOP_LINKED || here == there[i] || !HudWorldShown()) continue;
		there[i] = here;
		snprintf(text, sizeof(text), "%s %s", names[i], here ? "joined" : "left");
		AddLine(COOP_CHAT_NOTICE, "", text);
	}
}

void
ChatNotices(void)
{
	static bool theres[MULTI_MAX];	// style-ok: function-static, this game's screen: "joined" was shown
	static char names[MULTI_MAX][COOP_NAME_CHARS + 1];	// style-ok: function-static, the name "left" needs after the link is gone
	bool &there = theres[CoopMultiCur()];
	char (&name)[COOP_NAME_CHARS + 1] = names[CoopMultiCur()];
	uint32 now = NowMs();
	char text[COOP_NAME_CHARS + 16], other[16];
	snprintf(other, sizeof(other), "PLAYER %d", isHost ? CoopGuestNum() : 1);
	if(!isHost) PeerNotices();
	if(coopState == COOP_LINKED){
		if(coopLink.nameIn[0] || !there) snprintf(name, sizeof(name), "%s", coopLink.nameIn[0] ? coopLink.nameIn : other);
		if(there || (!coopLink.nameIn[0] && CoopWithin(now, coopLink.linkedAt, COOP_CHAT_NAME_WAIT_MS))) return;
		if(!HudWorldShown()) return;
		there = true;
		snprintf(text, sizeof(text), "%s joined", name);
	}else{
		if(!there) return;
		there = false;
		snprintf(text, sizeof(text), "%s left", name);
	}
	AddLine(COOP_CHAT_NOTICE, "", text);
}

// first in the frame, before anything reads the keys: while a line is typed they are the chat's alone (the mouse and a gamepad go on)
void
ChatFrame(void)
{
	uint32 now = NowMs();
	CKeyboardState &k = CPad::NewKeyState;
	bool elsewhere = FrontEndMenuManager.m_bMenuActive || CCutsceneMgr::IsRunning() || TheCamera.m_WideScreenOn;
	if(chatState == CHAT_CLOSED){
		if(elsewhere || !OpenKey()) return;
		Open();
		memset(&k, 0, sizeof(k));
		return;
	}
	if(chatState == CHAT_OPEN){
		if(elsewhere || coopState != COOP_LINKED) Close();	// what was typed stays for the next time
		else TypingFrame(now);
	}
	if(chatState == CHAT_CLOSING && (elsewhere || (!k.ENTER && !k.EXTENTER && !k.ESC && !k.VK_KEYS[27]))) chatState = CHAT_CLOSED;
	memset(&k, 0, sizeof(k));
	if(chatState == CHAT_OPEN) CPad::GetPad(0)->NewState.LeftShoulder2 = CPad::GetPad(0)->NewState.RightShoulder2 = 0;	// the wheel scrolls, it picks no weapon
}

// ---- drawing
// Latin-1 as the game's font numbers its letters; what it lacks shows as '?', a letter with a ring as the plain letter
static wchar
FontChar(uint8 c)
{
	static const uint8 latin[64] = {	// 0xC0..0xFF
		128, 129, 130, 'A', 131, 'A', 132, 133, 134, 135, 136, 137, 138, 139, 140, 141,
		'?', 173, 142, 143, 144, 'O', 145, '?', 'O', 146, 147, 148, 149, 'Y', '?', 150,
		151, 152, 153, 'a', 154, 'a', 155, 156, 157, 158, 159, 160, 161, 162, 163, 164,
		'?', 174, 165, 166, 167, 'o', 168, '?', 'o', 169, 170, 171, 172, 'y', '?', 'y' };
	if(c >= 0xC0) return latin[c - 0xC0];
	if(c == '_') return '-';
	return c >= ' ' && c < 127 ? c : '?';
}

static void
ChatWide(const char *text, int len, wchar *out)
{
	for(int i = 0; i < len; i++) out[i] = FontChar(text[i]);
	out[len] = 0;
}

static float
ChatWidth(const char *text, int len)
{
	wchar wide[COOP_CHAT_CHARS + 2];
	ChatWide(text, len, wide);
	wide[len] = '.';	// the exe leaves a space at the end out of the width
	wide[len + 1] = 0;
	return CFont::GetStringWidth(wide, true) - CFont::GetStringWidth(wide + len, true);
}

// where the rows of a text start, at most `width` wide, the first one `indent` in: at a space where there is one. The number of rows
static int
Wrap(const char *text, float indent, float width, uint8 *start)
{
	int len = (int)strlen(text), at = 0, rows = 0;
	do{
		start[rows++] = (uint8)at;
		int n = 0, space = 0;
		while(at + n < len && ChatWidth(text + at, n + 1) + (rows == 1 ? indent : 0.0f) <= width) if(text[at + n++] == ' ') space = n;
		if(at + n < len && space) n = space;
		at += Max(n, 1);
	}while(at < len && rows < COOP_CHAT_WRAPS);
	start[rows] = (uint8)len;
	return rows;
}

// outlined text, the outline at least a pixel
static void
ChatText(float x, float y, wchar *text, const CRGBA &colour, float alpha)
{
	static const int8 around[][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } };	// style-ok: function-static, a constant table
	float ex = Max(SCREEN_SCALE_X(0.7f), 1.0f), ey = Max(SCREEN_SCALE_Y(0.7f), 1.0f);
	CFont::SetColor(CRGBA(0, 0, 0, (uint8)(220*alpha)));
	for(const int8 *a : around) CFont::PrintString(x + a[0]*ex, y + a[1]*ey, text);
	CFont::SetColor(CRGBA(colour.r, colour.g, colour.b, (uint8)(255*alpha)));
	CFont::PrintString(x, y, text);
}

static CRGBA
LineColour(uint8 who)
{
	static const CRGBA host(120, 170, 250, 255), guest(245, 205, 90, 255), notice(175, 175, 180, 255);	// style-ok: function-static, constants
	if(who == COOP_CHAT_NOTICE) return notice;
	uint32 own = PlayerColour(who + 1);	// as on the radar
	if(CoopMultiMany()) return CRGBA((uint8)(own >> 24), (uint8)(own >> 16), (uint8)(own >> 8), 255);
	return who == COOP_PLAYER_HOST ? host : guest;
}

// the game's own help box stands in the same corner: the chat goes under it (its height by the text's, a line more for its wrapping)
static float
ChatTop(void)
{
	if(!CHud::m_HelpMessage[0]) return 20.0f;
	CFont::SetScale(SCREEN_SCALE_X(0.52f), SCREEN_SCALE_Y(1.1f));
	int helpLines = (int)(CFont::GetStringWidth(CHud::m_HelpMessage, true)/SCREEN_SCALE_X(200.0f)) + 2;
	return 36.0f + 18.0f*Min(helpLines, 10);
}

static void
DrawEntry(float x, float y, float width, float rowHeight, float pad)
{
	static wchar say[8], typed[COOP_CHAT_WRAPS][COOP_CHAT_CHARS + 1];	// style-ok: function-static, the font keeps the pointer until the frame is drawn
	ChatWide("Say: ", 5, say);
	float indent = CFont::GetStringWidth(say, true);
	uint8 start[COOP_CHAT_WRAPS + 1];
	int rows = Wrap(entry, indent, width - SCREEN_SCALE_X(4.0f), start);
	CRect box(x - pad, y, x + width + pad, y + rows*rowHeight + 2*pad);
	float line = Max(SCREEN_SCALE_Y(0.8f), 1.0f);
	CSprite2d::DrawRect(CRect(box.left - line, box.top - line, box.right + line, box.bottom + line), CRGBA(175, 175, 180, 200));
	CSprite2d::DrawRect(box, CRGBA(8, 9, 14, 255));
	y += pad;
	ChatText(x, y, say, LineColour(COOP_CHAT_NOTICE), 1.0f);
	for(int r = 0; r < rows; r++){
		float left = x + (r ? 0.0f : indent);
		if(start[r + 1] > start[r]){
			ChatWide(entry + start[r], start[r + 1] - start[r], typed[r]);
			ChatText(left, y, typed[r], CRGBA(255, 255, 255, 255), 1.0f);
		}
		bool here = caret >= start[r] && (caret < start[r + 1] || r == rows - 1);
		if(here && NowMs()/400 % 2){
			float at = left + ChatWidth(entry + start[r], caret - start[r]);
			CRect bar(at, y + SCREEN_SCALE_Y(1.0f), at + Max(SCREEN_SCALE_X(1.2f), 1.0f), y + SCREEN_SCALE_Y(11.0f));
			CSprite2d::DrawRect(bar, CRGBA(255, 255, 255, 235));
		}
		y += rowHeight;
	}
}

void
DrawChat(void)
{
	bool open = chatState == CHAT_OPEN;
	uint32 quiet = CoopElapsed(NowMs(), activeAt);
	if(TheCamera.m_WideScreenOn || (!open && (!lineCount || quiet >= COOP_CHAT_SHOWN_MS + COOP_CHAT_FADE_MS))) return;
	float alpha = open || quiet < COOP_CHAT_SHOWN_MS ? 1.0f : 1.0f - (float)(quiet - COOP_CHAT_SHOWN_MS)/COOP_CHAT_FADE_MS;
	HudFontPlain();
	GameFontNoShadow();
	CFont::SetCentreOff();
	CFont::SetFontStyle(COOP_HUD_FONT);
	float x = SCREEN_SCALE_X(20.0f), y = SCREEN_SCALE_Y(ChatTop()), width = SCREEN_SCALE_X(250.0f);	// in the HUD's 640x448 units
	float rowHeight = SCREEN_SCALE_Y(13.5f), pad = SCREEN_SCALE_Y(4.0f);
	CFont::SetScale(SCREEN_SCALE_X(0.38f), SCREEN_SCALE_Y(0.8f));

	// the rows to show, newest first, after the ones scrolled past
	struct Row {
		ChatLine *line;
		uint8 row;
	};
	Row shown[COOP_CHAT_ROWS_OPEN];
	int most = open ? COOP_CHAT_ROWS_OPEN : COOP_CHAT_ROWS, n = 0, total = 0;
	unsigned kept = Min(lineCount, (unsigned)COOP_CHAT_LINES);
	for(int pass = 0; pass < 2; pass++){	// again when scrolled past the oldest line
		n = total = 0;
		for(unsigned i = 0; i < kept && n < most; i++){
			ChatLine &l = lines[(lineCount - 1 - i) % COOP_CHAT_LINES];
			if(l.wrappedAt != width){
				l.rows = (uint8)Wrap(l.text, ChatWidth(l.name, (int)strlen(l.name)), width, l.start);
				l.wrappedAt = width;
			}
			for(int r = l.rows - 1; r >= 0 && n < most; r--) if(total++ >= scrollRows) shown[n++] = { &l, (uint8)r };
		}
		if(n == most || !scrollRows) break;
		scrollRows = Max(total - most, 0);
	}

	static wchar names[COOP_CHAT_ROWS_OPEN][COOP_NAME_CHARS + 3];	// style-ok: function-static, the font keeps the pointer until the frame is drawn
	static wchar texts[COOP_CHAT_ROWS_OPEN][COOP_CHAT_CHARS + 1];	// style-ok: function-static, the same
	if(open) CSprite2d::DrawRect(CRect(x - pad, y - pad, x + width + pad, y + most*rowHeight + pad), CRGBA(8, 9, 14, 175));
	float rowY = open ? y + (most - n)*rowHeight : y;	// typing: the newest line right over the entry
	for(int i = n - 1; i >= 0; i--, rowY += rowHeight){
		const ChatLine &l = *shown[i].line;
		int r = shown[i].row, nameLen = (int)strlen(l.name);
		float left = x;
		if(r == 0 && nameLen){
			ChatWide(l.name, nameLen, names[i]);
			ChatText(x, rowY, names[i], LineColour(l.who), alpha);
			left += ChatWidth(l.name, nameLen);
		}
		ChatWide(l.text + l.start[r], l.start[r + 1] - l.start[r], texts[i]);
		ChatText(left, rowY, texts[i], l.who == COOP_CHAT_NOTICE ? LineColour(l.who) : CRGBA(255, 255, 255, 255), alpha);
	}
	if(open) DrawEntry(x, y + most*rowHeight + 2.5f*pad, width, rowHeight, pad);
}
