/* coopsample.asi -- the sample extra (docs/PLUGINS.md): test only, never shipped. Plain C against coop_plugin.h alone, which proves the
 * header is the whole interface. It registers (feature bit 31, block tag 255, event kind 255), logs its frame points and link events,
 * sends a counter in its block in every state packet and, with COOPSAMPLE_EVENT=<ms>, one event that long after the link is up; it logs
 * what it gets from the other player. Built by core/tools/asi-build.sh sample. */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "coop_plugin.h"

#define SAMPLE_FEATURE 31
#define SAMPLE_TAG 255
#define SAMPLE_EVENT 255

static const CoopApi *coop;
static int32_t me = -1;
static uint32_t counter, blocksIn, linkedAt;
static int pointsSeen, peerSaid = -1, eventDone;
static int32_t eventAfterMs = -1;

static void
Say(const char *fmt, ...)
{
	char line[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	coop->log(me, line);
}

static void COOP_PLUGIN_CALL
Frame(int32_t point)
{
	if(!(pointsSeen & 1 << point)){
		pointsSeen |= 1 << point;
		Say("frame point %d first seen (role %d, linked %d)", point, coop->role(), coop->linked());
	}
	if(point != COOP_POINT_AFTER_RECEIVE || !coop->linked()) return;
	int has = coop->peerHasMe(me);
	if(has != peerSaid){
		peerSaid = has;
		Say("peer has me: %d (players: local %d, other %d)", has, coop->localPed(), coop->otherPed());
	}
	if(eventAfterMs >= 0 && !eventDone && linkedAt && (int32_t)(coop->nowMs() - linkedAt) >= eventAfterMs){
		char text[COOP_PLUGIN_EVENT_MAX];
		memset(text, 0, sizeof(text));
		snprintf(text, sizeof(text), "from %s at %u", coop->role() == COOP_ROLE_HOST ? "host" : "guest", counter);
		eventDone = 1;
		Say("event sent: %d (%s)", coop->sendEvent(me, SAMPLE_EVENT, text, (int32_t)strlen(text) + 1), text);
	}
}

static void COOP_PLUGIN_CALL
Link(int32_t event)
{
	Say("link event %d (role %d, linked %d)", event, coop->role(), coop->linked());
	if(event == COOP_LINK_UP) linkedAt = coop->nowMs();
	if(event == COOP_LINK_LOST){
		linkedAt = 0;
		peerSaid = -1;
		eventDone = 0;
	}
}

static int32_t COOP_PLUGIN_CALL
FillBlock(uint8_t *out, int32_t cap)
{
	if(cap < (int32_t)sizeof(counter)) return 0;
	counter++;
	memcpy(out, &counter, sizeof(counter));
	if(counter == 1) Say("block out: first %u", counter);
	return sizeof(counter);
}

static void COOP_PLUGIN_CALL
ApplyBlock(const uint8_t *data, int32_t len)
{
	uint32_t v = 0;
	memcpy(&v, data, len < (int32_t)sizeof(v) ? len : (int32_t)sizeof(v));
	blocksIn++;
	if(blocksIn <= 3 || blocksIn % 300 == 0) Say("block in: %u (%d bytes, %u blocks so far)", v, len, blocksIn);
}

static void COOP_PLUGIN_CALL
ApplyEvent(int32_t kind, const uint8_t *data, int32_t len)
{
	char text[COOP_PLUGIN_EVENT_MAX + 1];
	memcpy(text, data, len < COOP_PLUGIN_EVENT_MAX ? len : COOP_PLUGIN_EVENT_MAX);
	text[COOP_PLUGIN_EVENT_MAX] = 0;
	Say("event in: kind %d: %s (%d bytes)", kind, text, len);
}

__declspec(dllexport) void COOP_PLUGIN_CALL
CoopPluginInit(CoopPluginApiFn api)
{
	/* the sample's own test switches: it is a test artifact outside co-op, so plain getenv */
	const char *iface = getenv("COOPSAMPLE_INTERFACE");	// style-ok: getenv: register as built for another interface
	const char *ev = getenv("COOPSAMPLE_EVENT");	// style-ok: getenv: ms after the link to send its one event
	coop = api(COOP_PLUGIN_INTERFACE);
	if(!coop) return;
	if(ev) eventAfterMs = atoi(ev);
	CoopPluginDesc d;
	memset(&d, 0, sizeof(d));
	d.interfaceVersion = iface ? (uint32_t)atoi(iface) : COOP_PLUGIN_INTERFACE;
	d.size = sizeof(d);
	d.name = "coopsample";
	d.featureBit = SAMPLE_FEATURE;
	d.blockTag = SAMPLE_TAG;
	d.eventFirst = SAMPLE_EVENT;
	d.eventCount = 1;
	d.frame = Frame;
	d.link = Link;
	d.fillBlock = FillBlock;
	d.applyBlock = ApplyBlock;
	d.applyEvent = ApplyEvent;
	me = coop->registerPlugin(&d);
	if(me >= 0) Say("registered as %d with co-op interface %u", me, coop->interfaceVersion);
}

BOOL WINAPI
DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
	(void)inst;
	(void)reason;
	(void)reserved;
	return TRUE;
}
