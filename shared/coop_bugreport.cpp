// coop_bugreport.cpp -- REPORT BUG (pause CO-OP page): the player types a short note in a box at the bottom of the screen, this game
// sends its log (scrubbed, core/src/crashwatch.cpp) to the crash server, and while linked the other game sends its own under the same id,
// so the developer reads both sides of one moment (docs/CRASHREPORTS.md).
#include "coop_internal.h"

#define COOP_BUG_NOTE_CHARS 200	// the note's length: a line, not a letter
#define COOP_BUG_ID_CHARS 16	// the report's id: 16 hex digits (core/src/crashwatch.cpp makes it)

static bool noteOpen;	// the note box is shown and takes the keyboard
// the box took the player's controls (a script's or the co-op hold's own lock, already on, stays on when the box closes)
static bool noteTookControls;
static char noteText[COOP_BUG_NOTE_CHARS + 1];
static bool noteSendWhenClosed;	// a test's note: sent the frame after it was set, no keys
// the other game's report this player was told of and has not joined yet (report=ask): the next REPORT BUG goes under its id
static char heldId[COOP_BUG_ID_CHARS + 1];

// a character the note takes from a key: what a sentence needs, nothing that breaks the screen's text
static bool
NoteChar(int c)
{
	return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || c == ' ' || c == '.' || c == ',' || c == '-' || c == '\'' || c == '?'
		|| c == '!' || c == ':' || c == '/';
}

static const char *
MySide(void)
{
	if(coopState != COOP_LINKED) return "alone";
	return isHost ? "host" : "guest";
}

// this game's report under id (empty: a new id, written back), the other game's too when it can take the ask
static void
SendBugReport(const char *note)
{
	char id[COOP_BUG_ID_CHARS + 1] = "";
	bool joins = heldId[0] != 0;	// the other game's report: its log went already, nothing to ask of it
	if(joins) memcpy(id, heldId, sizeof(id));
	if(!CoopBugReportStart(id, sizeof(id), MySide(), note)){
		Say("A BUG REPORT IS STILL BEING SENT: TRY AGAIN IN A MOMENT.");
		return;
	}
	heldId[0] = 0;
	char text[160];
	bool partner = !joins && coopState == COOP_LINKED && (WireCommon() & COOP_FEAT_BUG_REPORT);
	if(partner){
		CoopEvent e = {};
		e.kind = EV_BUG_REPORT;
		memcpy(e.bug.id, id, sizeof(e.bug.id));
		QueueEvent(e);
	}
	printf("[COOP] bug report %s: %s, note of %d characters%s\n", id, MySide(), (int)strlen(note),
		partner ? ", the other game asked for its log" : coopState == COOP_LINKED ? ", the other game's build cannot send one" : "");
	snprintf(text, sizeof(text), "SENDING THE BUG REPORT (ID %s)%s...", id, partner ? " AND YOUR FRIEND'S LOG" : "");
	Say(text);
}

// the other game reported a bug: this game sends its log under that report's id
void
ApplyBugReportEvent(const CoopEvent &e)
{
	char id[COOP_BUG_ID_CHARS + 1];
	for(int i = 0; i < COOP_BUG_ID_CHARS; i++){
		char c = e.bug.id[i];
		if(!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))){
			printf("[COOP] bug report ask %u dropped: not an id\n", e.seq);
			return;
		}
		id[i] = c;
	}
	id[COOP_BUG_ID_CHARS] = 0;
	if(CoopBugReportAsks()){	// this player's log is not sent unasked: its own REPORT BUG joins the report
		memcpy(heldId, id, sizeof(heldId));
		printf("[COOP] bug report %s: the other game reported a bug, this game's log waits for its player's REPORT BUG\n", id);
		Say("YOUR FRIEND REPORTED A BUG. REPORT BUG IN THE CO-OP MENU SENDS YOUR LOG WITH IT.");
		return;
	}
	printf("[COOP] bug report %s: the other game reported a bug, sending this game's log\n", id);
	if(!CoopBugReportStart(id, sizeof(id), MySide(), "")) printf("[COOP] bug report %s: not sent: a report is still being sent\n", id);
	else Say("YOUR FRIEND REPORTED A BUG: YOUR GAME'S LOG GOES WITH IT.");
}

// the menu's REPORT BUG: from the pause menu the note box opens once the menu has closed; from the main menu (no game to type in) the
// report goes at once, without a note
void
CCoop::ReportBug(bool inGame)
{
	printf("[COOP] menu: report bug from the %s menu\n", inGame ? "pause" : "main");
	noteText[0] = 0;
	if(inGame) noteOpen = true;
	else SendBugReport(noteText);
}

// a test's REPORT BUG: the note given, no box
void
BugReportTestNote(const char *note)
{
	snprintf(noteText, sizeof(noteText), "%s", note);
	noteSendWhenClosed = true;
}

// the note box's keys: Enter sends, Esc gives up
static void
NoteKeys(CPad *pad)
{
	if(!(pad->DisablePlayerControls & PLAYERCONTROL_PLAYERINFO)){
		pad->DisablePlayerControls |= PLAYERCONTROL_PLAYERINFO;
		noteTookControls = true;
	}
	CKeyboardState &k = CPad::NewKeyState, &o = CPad::OldKeyState;
	size_t len = strlen(noteText);
	for(int c = 0; c < COOP_TYPED_KEYS; c++)
		if(NoteChar(c) && k.VK_KEYS[c] && !o.VK_KEYS[c] && len < sizeof(noteText) - 1){
			noteText[len++] = (char)c;
			noteText[len] = 0;
		}
	if(k.BACKSP && !o.BACKSP && len > 0) noteText[len - 1] = 0;
	bool enter = (k.ENTER && !o.ENTER) || (k.EXTENTER && !o.EXTENTER);
	bool esc = k.ESC && !o.ESC;
	if(!enter && !esc) return;
	if(noteTookControls) pad->DisablePlayerControls &= ~PLAYERCONTROL_PLAYERINFO;
	noteTookControls = false;
	noteOpen = false;
	if(esc){
		printf("[COOP] bug report: given up\n");
		return;
	}
	SendBugReport(noteText);
}

// every frame, menus aside: the note box, a test's note, and what became of this game's last report
void
BugReportFrame(CPad *pad)
{
	if(noteSendWhenClosed){
		noteSendWhenClosed = false;
		SendBugReport(noteText);
	}
	if(noteOpen && !FrontEndMenuManager.m_bMenuActive) NoteKeys(pad);
	char said[256], text[320];
	int result = CoopBugReportResult(said, sizeof(said));
	if(!result) return;
	if(result > 0) snprintf(text, sizeof(text), "BUG REPORT SENT. THANK YOU!");
	else snprintf(text, sizeof(text), "THE BUG REPORT WAS NOT SENT: %s. IT IS SAVED AS COOP-BUG-REPORT.TXT IN THE GAME'S FOLDER.", said);
	for(char *c = text; *c; c++) if(*c >= 'a' && *c <= 'z') *c -= 32;
	Say(text);
}

// the note box's line at the bottom of the screen, false while it is closed
bool
BugReportLine(char *out, size_t size)
{
	if(!noteOpen) return false;
	snprintf(out, size, "REPORT A BUG, WHAT WENT WRONG? %s_   ENTER = SEND   ESC = CANCEL", noteText);
	return true;
}
