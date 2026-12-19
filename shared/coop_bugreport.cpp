// coop_bugreport.cpp -- REPORT BUG (CO-OP page, main and pause menus): the crash handler's window opens beside the game (core/src/
// crashwatch.cpp, CoopBugReportOpen) with this game's log (scrubbed) word for word and a box for what went wrong, so the player writes it
// outside the game, which runs on; Send takes it to the crash server. While linked the other game sends its own log under the same id, so
// the developer reads both sides of one moment (docs/CRASHREPORTS.md).
#include "coop_internal.h"

#define COOP_BUG_NOTE_CHARS 200	// a test's note
#define COOP_BUG_ID_CHARS 16	// the report's id: 16 hex digits (core/src/crashwatch.cpp makes it)

static char noteText[COOP_BUG_NOTE_CHARS + 1];
static bool noteSendWhenClosed;	// a test's note: sent the frame after it was set, no keys
// the other game's report this player was told of and has not joined yet (report=ask): the next REPORT BUG goes under its id
static char heldId[COOP_BUG_ID_CHARS + 1];
// when it was held: a REPORT BUG long after (another bug) or with the link gone is this player's own report, not the friend's
static uint32 heldAt;
enum { COOP_BUG_HELD_MS = 5*60*1000 };
// this player's report whose window is open: the other game is asked for its log only once Send took it (BugReportFrame)
static char askId[COOP_BUG_ID_CHARS + 1];
static uint32 askLink;	// the link askId was made on (coopLink.linkedAt): a friend who left, or another who linked since, is not asked

// the other game: send your log under this id (false: no link, or its build cannot)
static bool
AskPartnerLog(const char *id)
{
	if(coopState != COOP_LINKED || !(WireCommon() & COOP_FEAT_BUG_REPORT)) return false;
	CoopEvent e = {};
	e.kind = EV_BUG_REPORT;
	memcpy(e.bug.id, id, sizeof(e.bug.id));
	QueueEvent(e);
	return true;
}

static const char *
MySide(void)
{
	if(coopState != COOP_LINKED) return "alone";
	return isHost ? "host" : "guest";
}

// this game's report under id (empty: a new id, written back), the other game's too when it can take the ask. window: the player's
// REPORT BUG, which opens the report window ([crash] report=ask, else it goes at once, as a test's note does)
static void
SendBugReport(const char *note, bool window)
{
	char id[COOP_BUG_ID_CHARS + 1] = "";
	if(heldId[0] && (coopState != COOP_LINKED || (int32)(NowMs() - heldAt) > COOP_BUG_HELD_MS)){
		printf("[COOP] bug report %s: the friend's report is too old or the link is gone: this one is a report of its own\n", heldId);
		heldId[0] = 0;
	}
	bool joins = heldId[0] != 0;	// the other game's report: its log went already, nothing to ask of it
	if(joins) memcpy(id, heldId, sizeof(id));
	int opened = window && CoopBugReportAsks() ? CoopBugReportOpen(id, sizeof(id), MySide(), joins) : -1;
	if(opened < 0 && window) printf("[COOP] bug report: %s: sent at once, no note\n",
		CoopBugReportAsks() ? "the report window did not start" : "[crash] report is not ask");
	if(opened == 0 || (opened < 0 && !CoopBugReportStart(id, sizeof(id), MySide(), note))){
		Say("A BUG REPORT IS STILL OPEN OR BEING SENT: FINISH IT FIRST.");
		return;
	}
	heldId[0] = 0;
	char text[160];
	bool partner = !joins && coopState == COOP_LINKED && (WireCommon() & COOP_FEAT_BUG_REPORT);
	askId[0] = 0;
	if(partner && opened > 0){	// asked once the player sends it
		snprintf(askId, sizeof(askId), "%s", id);
		askLink = coopLink.linkedAt;
	}
	else if(partner) AskPartnerLog(id);
	printf("[COOP] bug report %s: %s, %s%s\n", id, MySide(), opened > 0 ? "the report window is open" : "sent at once",
		!partner ? coopState == COOP_LINKED ? ", the other game's build cannot send one" : ""
		: opened > 0 ? ", the other game is asked for its log if it is sent" : ", the other game asked for its log");
	if(opened > 0) Say("THE BUG REPORT WINDOW IS OPEN ON YOUR DESKTOP: WRITE WHAT WENT WRONG THERE AND SEND IT. THE GAME RUNS ON.");
	else{
		snprintf(text, sizeof(text), "SENDING THE BUG REPORT (ID %s)%s...", id, partner ? " AND YOUR FRIEND'S LOG" : "");
		Say(text);
	}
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
		heldAt = NowMs();
		printf("[COOP] bug report %s: the other game reported a bug, this game's log waits for its player's REPORT BUG\n", id);
		Say("YOUR FRIEND REPORTED A BUG. REPORT BUG IN THE CO-OP MENU SENDS YOUR LOG WITH IT.");
		return;
	}
	printf("[COOP] bug report %s: the other game reported a bug, sending this game's log\n", id);
	if(!CoopBugReportStart(id, sizeof(id), MySide(), "")) printf("[COOP] bug report %s: not sent: a report is still being sent\n", id);
	else Say("YOUR FRIEND REPORTED A BUG: YOUR GAME'S LOG GOES WITH IT.");
}

// the menu's REPORT BUG (main or pause menu): the report window
void
CCoop::ReportBug(bool inGame)
{
	printf("[COOP] menu: report bug from the %s menu\n", inGame ? "pause" : "main");
	SendBugReport("", true);
}

// a test's REPORT BUG: the note given, no window
void
BugReportTestNote(const char *note)
{
	snprintf(noteText, sizeof(noteText), "%s", note);
	noteSendWhenClosed = true;
}

// every frame, menus aside: a test's note, and what became of this game's last report (its window's too)
void
BugReportFrame(CPad *)
{
	if(noteSendWhenClosed){
		noteSendWhenClosed = false;
		SendBugReport(noteText, false);
	}
	char said[256], text[320];
	int result = CoopBugReportResult(said, sizeof(said));
	if(!result) return;
	if(askId[0]){
		// sent, or saved to the file when the upload failed (sent later by hand): the same friend's log goes with it; closed unsent: none
		bool samePartner = coopState == COOP_LINKED && coopLink.linkedAt == askLink;
		if(result != 2 && samePartner && AskPartnerLog(askId))
			printf("[COOP] bug report %s: %s, the other game asked for its log\n", askId, result == 1 ? "sent" : "saved to the file");
		else if(result != 2)
			printf("[COOP] bug report %s: the friend it was made with is gone: the other game's log is not asked for\n", askId);
		askId[0] = 0;
	}
	if(result == 1) snprintf(text, sizeof(text), "BUG REPORT SENT. THANK YOU!");
	else if(result == 2) snprintf(text, sizeof(text), "THE BUG REPORT WAS NOT SENT.");
	else snprintf(text, sizeof(text), "THE BUG REPORT WAS NOT SENT: %s. IT IS SAVED AS COOP-BUG-REPORT.TXT IN THE GAME'S FOLDER.", said);
	for(char *c = text; *c; c++) if(*c >= 'a' && *c <= 'z') *c -= 32;
	Say(text);
}
