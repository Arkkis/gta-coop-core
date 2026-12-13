// The extras' registry (docs/PLUGINS.md): another plugin registers with co-op through the C table of coop_plugin.h and gets frame points,
// link events, its own block in the state packet and its own event kinds, all behind its feature bit. Engine-free (tools/nettest tests it):
// what it needs of co-op is coop_plugins.h's second half. Every call into an extra goes through a wrapper here that checks what comes back
// (a length, a kind) before co-op uses it; nothing here allocates.
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "coop_plugins.h"
#include "coop_rules.h"	// CoopEveryAt

#define COOP_PLUGIN_SAY_MS 10000	// an extra's refused send or block is logged at most this often

// one registered extra: its description as it gave it (a smaller, older one read as far as it goes, the rest 0) and what co-op keeps of it
struct PluginRow {
	CoopPluginDesc desc;
	char name[COOP_PLUGIN_NAME_MAX + 1];
	uint32 feature;	// 1 << desc.featureBit, 0: none
	bool peerKnown, peerHas;	// the other player's answer this link, as last logged
	uint32 saidRefused;	// the last refused send or block logged (CoopEveryAt)
};
static PluginRow plugins[COOP_PLUGINS_MAX];
static int numPlugins;
static bool scanned;
// the role and the link at the last COOP_POINT_AFTER_RECEIVE: the link events are their changes
static int lastRole = COOP_ROLE_NONE;
static bool lastLinked;

static int32 COOP_PLUGIN_CALL RegisterPlugin(const CoopPluginDesc *desc);
static int32 COOP_PLUGIN_CALL SendEvent(int32 id, int32 kind, const void *data, int32 len);
static int32 COOP_PLUGIN_CALL PeerHasMe(int32 id);
static int32 COOP_PLUGIN_CALL Role(void) { return PluginRole(); }
static int32 COOP_PLUGIN_CALL Linked(void) { return PluginLinked() ? 1 : 0; }
static int32 COOP_PLUGIN_CALL LocalPed(void) { return PluginLocalPed(); }
static int32 COOP_PLUGIN_CALL OtherPed(void) { return PluginOtherPed(); }
static uint32 COOP_PLUGIN_CALL Now(void) { return NowMs(); }
static void COOP_PLUGIN_CALL PluginLog(int32 id, const char *text);
static int32 COOP_PLUGIN_CALL AvatarModel(int32 id, const char *name);

static const CoopApi api = {
	COOP_PLUGIN_INTERFACE,
	sizeof(CoopApi),
	RegisterPlugin,
	SendEvent,
	PeerHasMe,
	Role,
	Linked,
	LocalPed,
	OtherPed,
	Now,
	PluginLog,
	AvatarModel
};

const CoopApi *
CoopPluginApiFor(uint32 interfaceVersion)
{
	if(interfaceVersion && interfaceVersion <= COOP_PLUGIN_INTERFACE) return &api;
	printf("[COOP] plugin interface %u asked: this co-op serves 1..%d, the extra is refused\n", interfaceVersion, COOP_PLUGIN_INTERFACE);
	return NULL;
}

int CoopPluginsCount(void) { return numPlugins; }

void
CoopPluginsStart(void)
{
	if(scanned) return;
	scanned = true;
	PluginScan();
}

static PluginRow *
Row(int32 id)
{
	return id >= 0 && id < numPlugins ? &plugins[id] : NULL;
}

// a name co-op can print and the other player's log can match: 1..COOP_PLUGIN_NAME_MAX letters, digits, '_', '-' or '.'
static bool
NameOK(const char *name)
{
	if(!name) return false;
	size_t l = 0;
	for(; name[l] && l <= COOP_PLUGIN_NAME_MAX; l++){
		char c = name[l];
		if(!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return false;
	}
	return l >= 1 && l <= COOP_PLUGIN_NAME_MAX;
}

// why the description cannot be taken (nil: it can), against the extras already registered
static const char *
DescRefusal(const CoopPluginDesc &d)
{
	if(d.interfaceVersion > COOP_PLUGIN_INTERFACE) return "built for a newer interface than this co-op serves";
	if(!d.interfaceVersion) return "no interface version";
	if(PluginRole() != COOP_ROLE_NONE) return "a link is up or being made (register before hosting or joining)";
	if(numPlugins == COOP_PLUGINS_MAX) return "no room for another extra";
	bool feature = d.featureBit != 0;
	if(feature && (d.featureBit < COOP_PLUGIN_FEATURE_FIRST || d.featureBit > COOP_PLUGIN_FEATURE_LAST)) return "feature bit out of 16..31";
	if(d.blockTag && d.blockTag < COOP_PLUGIN_TAG_FIRST) return "block tag out of 128..255";
	if(d.blockTag && (!feature || !d.fillBlock || !d.applyBlock)) return "a block needs a feature bit, fillBlock and applyBlock";
	if(d.eventCount && (d.eventFirst < COOP_PLUGIN_EVENT_FIRST || d.eventFirst + d.eventCount - 1 > COOP_PLUGIN_EVENT_LAST))
		return "event kinds out of 128..255";
	if(!d.eventCount && d.eventFirst) return "eventFirst without eventCount";
	if(d.eventCount && (!feature || !d.applyEvent)) return "events need a feature bit and applyEvent";
	for(int i = 0; i < numPlugins; i++){
		const CoopPluginDesc &o = plugins[i].desc;
		if(!strcmp(plugins[i].name, d.name)) return "an extra of that name is registered";
		if(feature && o.featureBit == d.featureBit) return "feature bit taken";
		if(d.blockTag && o.blockTag == d.blockTag) return "block tag taken";
		if(d.eventCount && o.eventCount && d.eventFirst < o.eventFirst + o.eventCount && o.eventFirst < d.eventFirst + d.eventCount)
			return "event kinds taken";
	}
	return NULL;
}

// the wrappers the wire tables call (ctx: the extra's id)
static int
PluginFill(uint8 *out, int cap, void *ctx)
{
	PluginRow *p = Row((int32)(intptr_t)ctx);
	if(!p) return 0;
	uint8 block[COOP_PLUGIN_BLOCK_MAX];
	int32 room = cap < (int)sizeof(block) ? cap : (int)sizeof(block);
	int32 n = p->desc.fillBlock(block, room);
	if(n <= 0) return 0;
	if(n > room){
		if(CoopEveryAt(NowMs(), p->saidRefused, COOP_PLUGIN_SAY_MS))
			printf("[COOP] plugin %s: its block of %d bytes refused (at most %d)\n", p->name, n, room);
		return 0;
	}
	memcpy(out, block, n);
	return n;
}

static void
PluginApply(const uint8 *data, int len, void *ctx)
{
	PluginRow *p = Row((int32)(intptr_t)ctx);
	if(!p || !(WireCommon() & p->feature) || len < 1 || len > COOP_PLUGIN_BLOCK_MAX) return;
	p->desc.applyBlock(data, len);
}

static_assert(sizeof(CoopEvent) - offsetof(CoopEvent, game) >= COOP_PLUGIN_EVENT_MAX, "an extra's event fits the event's payload");

static void
PluginEvent(const CoopEvent &e, void *ctx)
{
	PluginRow *p = Row((int32)(intptr_t)ctx);
	if(!p || !(WireCommon() & p->feature) || e.kind < p->desc.eventFirst || e.kind >= p->desc.eventFirst + p->desc.eventCount) return;
	uint8 payload[COOP_PLUGIN_EVENT_MAX];
	memcpy(payload, &e.game, sizeof(payload));
	p->desc.applyEvent(e.kind, payload, sizeof(payload));
}

static int32 COOP_PLUGIN_CALL
RegisterPlugin(const CoopPluginDesc *desc)
{
	CoopPluginDesc d;
	memset(&d, 0, sizeof(d));
	const size_t head = offsetof(CoopPluginDesc, frame);
	if(!desc || desc->size < head){
		printf("[COOP] plugin refused: no description, or one shorter than its fixed part\n");
		return -1;
	}
	memcpy(&d, desc, desc->size < sizeof(d) ? desc->size : sizeof(d));
	if(!NameOK(d.name)){
		printf("[COOP] plugin refused: its name is empty, too long or has characters other than letters, digits, '_', '-', '.'\n");
		return -1;
	}
	if(const char *why = DescRefusal(d)){
		printf("[COOP] plugin %s refused (interface %u): %s\n", d.name, d.interfaceVersion, why);
		return -1;
	}
	int32 id = numPlugins;
	PluginRow &p = plugins[id];
	memset(&p, 0, sizeof(p));
	p.desc = d;
	snprintf(p.name, sizeof(p.name), "%s", d.name);
	p.desc.name = p.name;
	p.feature = d.featureBit ? 1u << d.featureBit : 0;
	void *ctx = (void *)(intptr_t)id;
	bool ok = !p.feature || CoopRegisterFeature(p.feature, p.name);
	ok = ok && (!d.blockTag || CoopRegisterBlock(d.blockTag, p.feature, p.name, PluginFill, PluginApply, ctx));
	ok = ok && (!d.eventCount || CoopRegisterEvents(d.eventFirst, d.eventCount, p.feature, PluginEvent, ctx));
	if(!ok){
		printf("[COOP] plugin %s refused: the wire tables did not take it\n", p.name);
		return -1;
	}
	numPlugins++;
	printf("[COOP] plugin %s registered as %d (interface %u; feature bit %d, block tag %d, event kinds %d..%d)\n", p.name, id,
		d.interfaceVersion, d.featureBit, d.blockTag, d.eventCount ? d.eventFirst : 0, d.eventCount ? d.eventFirst + d.eventCount - 1 : 0);
	return id;
}

static int32 COOP_PLUGIN_CALL
PeerHasMe(int32 id)
{
	PluginRow *p = Row(id);
	return p && p->feature && PluginLinked() && (WireCommon() & p->feature) ? 1 : 0;
}

static int32 COOP_PLUGIN_CALL
SendEvent(int32 id, int32 kind, const void *data, int32 len)
{
	PluginRow *p = Row(id);
	if(!p) return 0;
	const char *why = NULL;
	if(!p->desc.eventCount || kind < p->desc.eventFirst || kind >= p->desc.eventFirst + p->desc.eventCount) why = "a kind not its own";
	else if(len < 0 || len > COOP_PLUGIN_EVENT_MAX || (len && !data)) why = "a length out of 0..28";
	else if(!PeerHasMe(id)) why = "not linked with a player who has it";
	if(why){
		if(CoopEveryAt(NowMs(), p->saidRefused, COOP_PLUGIN_SAY_MS))
			printf("[COOP] plugin %s: event of kind %d not sent: %s\n", p->name, kind, why);
		return 0;
	}
	CoopEvent e;
	memset(&e, 0, sizeof(e));
	e.kind = (uint8)kind;
	if(len) memcpy(&e.game, data, len);
	QueueEvent(e);
	return 1;
}

static void COOP_PLUGIN_CALL
PluginLog(int32 id, const char *text)
{
	PluginRow *p = Row(id);
	char line[200];
	snprintf(line, sizeof(line), "%s", text ? text : "");
	for(char *c = line; *c; c++) if((unsigned char)*c < ' ') *c = ' ';	// one line each: no newline of the extra's splits it
	printf("[%s] %s\n", p ? p->name : "unregistered extra", line);	// style-ok: log-prefix: an extra's own line carries its name
}

static int32 COOP_PLUGIN_CALL
AvatarModel(int32 id, const char *name)
{
	PluginRow *p = Row(id);
	if(!p) return 0;
	if(name && !name[0]) name = NULL;
	if(name && !NameOK(name)){	// a model name is at most 23 characters, as an extra's name is
		printf("[COOP] plugin %s: avatar model refused: not a model name\n", p->name);
		return 0;
	}
	if(!PluginAvatarModel(name)){
		printf("[COOP] plugin %s: avatar model %s refused: no such model here\n", p->name, name);
		return 0;
	}
	printf("[COOP] plugin %s: the avatar wears %s\n", p->name, name ? name : "the other player's outfit");
	return 1;
}

// every extra's link callback
static void
LinkEvent(int event)
{
	for(int i = 0; i < numPlugins; i++)
		if(plugins[i].desc.link) plugins[i].desc.link(event);
}

// linked: whether the other player has each extra, logged when it is first known this link and when it changes
static void
PeerAnswers(void)
{
	for(int i = 0; i < numPlugins; i++){
		PluginRow &p = plugins[i];
		if(!p.feature) continue;
		bool has = (WireCommon() & p.feature) != 0;
		if(p.peerKnown && has == p.peerHas) continue;
		p.peerKnown = true;
		p.peerHas = has;
		printf(has ? "[COOP] plugin %s: the other player has it too\n"
			: "[COOP] plugin %s: the other player lacks it: nothing of it crosses the link\n", p.name);
	}
}

// the link events: the role and the link now against the last frame's
static void
LinkEvents(void)
{
	int role = PluginRole();
	bool linked = PluginLinked();
	if(lastLinked && !linked){
		LinkEvent(COOP_LINK_LOST);
		for(int i = 0; i < numPlugins; i++) plugins[i].peerKnown = false;
	}
	else if(lastRole != COOP_ROLE_NONE && role == COOP_ROLE_NONE) LinkEvent(COOP_LINK_ROLE_NONE);
	if(role != COOP_ROLE_NONE && role != lastRole) LinkEvent(COOP_LINK_ROLE);
	if(linked && !lastLinked) LinkEvent(COOP_LINK_UP);
	lastRole = role;
	lastLinked = linked;
	if(linked) PeerAnswers();
}

void
CoopPluginsFrame(int point)
{
	if(!numPlugins) return;
	if(point == COOP_POINT_AFTER_RECEIVE) LinkEvents();
	for(int i = 0; i < numPlugins; i++)
		if(plugins[i].desc.frame) plugins[i].desc.frame(point);
}
