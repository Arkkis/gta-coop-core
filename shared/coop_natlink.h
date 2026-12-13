// coop_natlink.h -- joining across the internet without a router port: the socket side of coop_nat.h (engine-free, tools/nettest/natlink.cpp).
// The host asks two STUN servers which public address its game socket has and shows it as an invite code; a guest that joins by code
// posts its own public address to the signal server (the crash server's /v1/signal), where the host's long poll picks it up and punches
// towards it, so both routers let the other's packets in. On one network the guest's broadcast finds the host instead.
#pragma once
#include "coop_transport.h"
#include "coop_nat.h"

// the plugin's core/src/win.cpp (tools/nettest/http.cpp in the unit tests): one HTTP request, its answer's body cut to answerSize. False
// without an answer (no connection, a timeout); *status is the HTTP status when one came
bool CoopHttpRequest(const char *method, const char *url, const char *body, int timeoutMs, int *status, char *answer, int answerSize);

#define COOP_SIGNAL_URL "https://crash.arkkis.com/v1/signal"	// ini [net] signal=, test COOP_SIGNALURL
#define COOP_STUN_SERVERS "stun.l.google.com:19302,stun.cloudflare.com:3478"	// ini [net] stun=, test COOP_STUN

void NatHostStart(uint32 now);	// hosting online: the code's secret (once a process), STUN, the signal poll
void NatJoinStart(const CoopInvite &code, uint32 now);	// a guest joining by code, its socket open towards the code's address
void NatStop(void);	// hosting or joining stopped: STUN, the poll and the punches end (the host's secret stays for the next hosting)
// each frame the socket is open, after Receive: the side packets, STUN, punches and the LAN search
void NatFrame(uint32 now, bool hosting, bool joining);
// the host's code once its public address is known: the short code once the code server gave one, the long one when it gave none
bool NatInviteText(char *out, int size);
// a guest's lookup of a short code (8 characters, CoopShortRead) on the code server, on a thread; NatStop drops it
void NatLookupStart(const char *plain);
int NatLookupPoll(CoopInvite *code);	// 2 still asking, 1 found (code), 0 the server knows no such code, -1 no answer; then 0
const char *NatInviteKey(void);	// the session key of the host's code ("" while not hosting online)
bool NatTakeNotice(char *out, int size);	// a line for the player, once
