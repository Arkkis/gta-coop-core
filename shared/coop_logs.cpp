// The guest's logs to the host: SEND LOGS TO HOST (the pause CO-OP page), the pieces, their acks and the host's files.
#include "coop_internal.h"


// ---------------------------------------------------------------- the guest's logs to the host
// SEND LOGS TO HOST (pause CO-OP page, guest): this game's current log and the two before it (a crashed run is prev.log after the
// restart) go to the host in numbered pieces; the host acks the bytes it has in order, the guest sends up to 64 pieces ahead of that and
// goes back to the ack when it stalls 400 ms (UDP). The host writes each file to game/guestlogs/<date>-<time>-<name>.
char logPath[256];
// w: the current file's window (coop_rules.h)
static struct { uint32 id; int nfiles, cur; char name[3][24]; char *data[3]; uint32 size[3]; CoopLogOut w; } logOut;
static struct { CoopLogIn r; char *data; } logIn;

void
CCoop::SendLogs(void)
{
	if(!IsGuest()){
		Say("ONLY THE GUEST SENDS LOGS: THE HOST'S OWN ARE IN ITS GAME FOLDER.");
		return;
	}
	if(logOut.nfiles){
		Say("STILL SENDING THE LOGS.");
		return;
	}
	char prev[280], prev2[280];
	CoopLogSibling(prev, sizeof(prev), logPath, "prev");
	CoopLogSibling(prev2, sizeof(prev2), logPath, "prev2");
	const char *paths[3] = { logPath, prev, prev2 };
	int n = 3;
	fflush(stdout);
	for(int k = 0; k < n; k++){
		FILE *f = paths[k][0] ? fopen(paths[k], "rb") : nil;
		if(!f) continue;
		fseek(f, 0, SEEK_END);
		long sz = ftell(f);
		long from = sz > 0 ? CoopLogFrom(sz, COOP_LOG_MAX) : 0;
		if(from){
			printf("[COOP] log %s is %ld bytes: its last %ld go\n", paths[k], sz, sz - from);
			sz -= from;
		}
		fseek(f, from, SEEK_SET);
		char *d = sz > 0 ? (char*)malloc(sz) : nil;
		if(d && fread(d, 1, sz, f) == (size_t)sz){
			int j = logOut.nfiles++;
			logOut.data[j] = d;
			logOut.size[j] = (uint32)sz;
			const char *base = strrchr(paths[k], '/');
			snprintf(logOut.name[j], sizeof(logOut.name[j]), "%s", base ? base + 1 : paths[k]);
		}else free(d);
		fclose(f);
	}
	if(!logOut.nfiles){
		Say("NO LOG FILE TO SEND.");
		return;
	}
	logOut.id = NowMs() | 1;
	logOut.cur = 0;
	logOut.w.size = logOut.size[0];
	logOut.w.acked = logOut.w.next = 0;
	logOut.w.lastProgress = NowMs();
	printf("[COOP] sending %d log file(s) to the host (%s %u bytes first)\n", logOut.nfiles, logOut.name[0], logOut.size[0]);
	Say("SENDING THE LOGS TO THE HOST...");
}

static void
LogDone(const char *msg)
{
	for(int k = 0; k < logOut.nfiles; k++) free(logOut.data[k]);
	logOut.nfiles = 0;
	Say(msg);
	printf("[COOP] %s\n", msg);
}

void
LogFrame(void)
{
	if(!logOut.nfiles) return;
	if(coopState != COOP_LINKED){
		LogDone("THE LINK WENT: THE LOGS WERE NOT SENT.");
		return;
	}
	uint32 now = NowMs();
	CoopLogRewind(logOut.w, now);	// lost on the way: from the ack again
	static uint8 out[sizeof(LogHeader) + COOP_LOG_CHUNK];
	int c = logOut.cur;
	// a piece and its head in one datagram of the wire limit (log text hardly packs: counted unpacked)
	uint32 chunk = (uint32)Min(COOP_LOG_CHUNK, WireLimit() - (int)sizeof(LogHeader));
	for(int k = 0; k < 16; k++){
		uint32 offset;
		uint16 len = CoopLogNext(logOut.w, chunk, offset);	// up to 64 pieces ahead of the ack
		if(!len) break;
		LogHeader h;
		memset(&h, 0, sizeof(h));
		WireHead(h.head, COOP_LOG_MAGIC);
		h.id = logOut.id;
		h.file = c;
		h.nfiles = logOut.nfiles;
		h.total = logOut.size[c];
		h.offset = offset;
		h.len = len;
		memcpy(h.name, logOut.name[c], sizeof(h.name));
		PacketOut w(out, sizeof(out));
		if(!w.Add(&h, sizeof(h)) || !w.Add(logOut.data[c] + offset, h.len)) break;	// (the buffer holds COOP_LOG_CHUNK)
		w.Send();
	}
}

void
HandleLogPacket(const uint8 *buf, int n)
{
	LogHeader h;
	memcpy(&h, buf, sizeof(h));
	if(h.ack){	// guest: how far the host has the current file
		if(!logOut.nfiles || h.id != logOut.id || h.file != logOut.cur) return;
		if(CoopLogAck(logOut.w, h.offset, NowMs()) == 2){
			if(++logOut.cur == logOut.nfiles){
				LogDone("LOGS SENT TO THE HOST.");
				return;
			}
			logOut.w.size = logOut.size[logOut.cur];
			logOut.w.acked = logOut.w.next = 0;
		}
		return;
	}
	if(!isHost || h.len > COOP_LOG_CHUNK || n != (int)(sizeof(h) + h.len)) return;
	// a new file starts at 0, a late resend of a file already done is dropped; a log is kilobytes to a few megabytes: nothing bigger is
	// allocated on a guest's word
	int st = CoopLogStart(logIn.r, h.id, h.file, h.total, h.offset, COOP_LOG_MAX);
	if(st < 0) return;
	if(st == 1){
		free(logIn.data);
		logIn.data = (char*)malloc(h.total ? h.total : 1);
		if(!logIn.data){
			logIn.r.id = 0;
			return;
		}
	}
	uint32 at = logIn.r.have;
	int got = CoopLogTake(logIn.r, h.offset, h.len);
	if(got & 1) memcpy(logIn.data + at, buf + sizeof(h), h.len);
	if(got & 2){
		CoopMkdir("guestlogs");
		char name[25], path[96];
		memcpy(name, h.name, 24);
		name[24] = 0;
		for(char *q = name; *q; q++) if(*q == '/' || *q == '\\' || *q == ':') *q = '_';	// a file name, nothing else
		time_t t = time(nil);
		struct tm *lt = localtime(&t);
		snprintf(path, sizeof(path), "guestlogs/%04d%02d%02d-%02d%02d%02d-%s", lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday, lt->tm_hour,
			lt->tm_min, lt->tm_sec, name);
		FILE *f = fopen(path, "wb");
		if(f){
			fwrite(logIn.data, 1, logIn.r.total, f);
			fclose(f);
		}
		printf("[COOP] guest log %d of %d saved: %s (%u bytes)\n", h.file + 1, h.nfiles, path, logIn.r.total);
		static char msg[128];
		snprintf(msg, sizeof(msg), "GUEST LOG %d OF %d SAVED IN GUESTLOGS.", h.file + 1, h.nfiles);
		Say(msg);
	}
	LogHeader a;
	memset(&a, 0, sizeof(a));
	WireHead(a.head, COOP_LOG_MAGIC);
	a.id = h.id;
	a.file = h.file;
	a.ack = 1;
	a.offset = logIn.r.have;
	Out(&a, sizeof(a));
}
