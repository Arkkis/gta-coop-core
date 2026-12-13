// tools/nettest: the extras' registry (shared/coop_plugins.cpp, docs/PLUGINS.md) against stand-ins of what it uses of co-op: the
// interface version, every refusal of a registration, the bounds on an extra's block and events, the peer check and the link events.
// The registry keeps its extras for the process, so the tests run in order and build on each other.
#include <string.h>
#include <stddef.h>
#include "../../shared/coop_plugins.h"
#include "nettest.h"

// ---- stand-ins for co-op (coop_net.cpp, coop.cpp, src/plugins.cpp)
static int fakeRole;
static bool fakeLinked;
static uint32 fakeCommon;
static int scans;
struct FakeBlock {
	uint8 tag;
	int (*fill)(uint8 *, int, void *);
	void (*apply)(const uint8 *, int, void *);
	void *ctx;
};
static FakeBlock fakeBlocks[16];
static int numFakeBlocks;
struct FakeEvents {
	int first, count;
	void (*apply)(const CoopEvent &, void *);
	void *ctx;
};
static FakeEvents fakeEvents[16];
static int numFakeEvents;
static CoopEvent queued;
static int numQueued;

bool
CoopRegisterBlock(uint8 tag, uint32, const char *, int (*fill)(uint8 *, int, void *), void (*apply)(const uint8 *, int, void *), void *ctx)
{
	fakeBlocks[numFakeBlocks++] = { tag, fill, apply, ctx };
	return true;
}
bool
CoopRegisterEvents(int first, int count, uint32, void (*apply)(const CoopEvent &, void *), void *ctx)
{
	fakeEvents[numFakeEvents++] = { first, count, apply, ctx };
	return true;
}
bool CoopRegisterFeature(uint32, const char *) { return true; }
uint32 WireCommon(void) { return fakeCommon; }
void
QueueEvent(CoopEvent &e)
{
	queued = e;
	numQueued++;
}
int PluginRole(void) { return fakeRole; }
bool PluginLinked(void) { return fakeLinked; }
int32 PluginLocalPed(void) { return 7; }
int32 PluginOtherPed(void) { return 9; }
static char avatarModel[24];	// what the registry last gave the avatar's model ("": the outfit)
bool
PluginAvatarModel(const char *name)
{
	if(name && !strcmp(name, "missing")) return false;
	snprintf(avatarModel, sizeof(avatarModel), "%s", name ? name : "");
	return true;
}
void PluginScan(void) { scans++; }

// ---- an extra
static int32 fillReturns = 4;
static int fills, applies, events, lastEventLen, framePoints[4], linkEvents[5];
static uint8 lastBlock[COOP_PLUGIN_BLOCK_MAX], lastEvent[COOP_PLUGIN_EVENT_MAX];
static int32 COOP_PLUGIN_CALL
Fill(uint8 *out, int32 cap)
{
	fills++;
	memset(out, 0xAB, cap < 4 ? cap : 4);
	return fillReturns;
}
static void COOP_PLUGIN_CALL
Apply(const uint8 *data, int32 len)
{
	applies++;
	memcpy(lastBlock, data, len);
}
static void COOP_PLUGIN_CALL
Event(int32, const uint8 *data, int32 len)
{
	events++;
	lastEventLen = len;
	memcpy(lastEvent, data, len);
}
static void COOP_PLUGIN_CALL Frame(int32 point) { if(point >= 1 && point <= 3) framePoints[point]++; }
static void COOP_PLUGIN_CALL Link(int32 event) { if(event >= 1 && event <= 4) linkEvents[event]++; }

static CoopPluginDesc
Desc(const char *name, uint8 bit, uint8 tag, uint8 first, uint8 count)
{
	CoopPluginDesc d;
	memset(&d, 0, sizeof(d));
	d.interfaceVersion = COOP_PLUGIN_INTERFACE;
	d.size = sizeof(d);
	d.name = name;
	d.featureBit = bit;
	d.blockTag = tag;
	d.eventFirst = first;
	d.eventCount = count;
	d.frame = Frame;
	d.link = Link;
	d.fillBlock = Fill;
	d.applyBlock = Apply;
	d.applyEvent = Event;
	return d;
}

static const CoopApi *api;
static int32 sample = -1;

static bool
TestApiVersion(void)
{
	CoopPluginsStart();
	CoopPluginsStart();
	CHECK(scans == 1, "the modules are asked once: %d", scans);
	CHECK(!CoopPluginApiFor(COOP_PLUGIN_INTERFACE + 1), "an extra built for a newer interface gets no table");
	CHECK(!CoopPluginApiFor(0), "interface 0 gets no table");
	api = CoopPluginApiFor(COOP_PLUGIN_INTERFACE);
	CHECK(api && api->interfaceVersion == COOP_PLUGIN_INTERFACE && api->size == sizeof(CoopApi), "the table of this interface");
	CHECK(api->localPed() == 7 && api->otherPed() == 9 && api->nowMs() != 0, "the queries pass through");
	return true;
}

static bool
TestRefusals(void)
{
	CoopPluginDesc d = Desc("sample", 31, 255, 250, 2);
	CHECK(api->registerPlugin(nullptr) < 0, "no description");
	CoopPluginDesc s = d;
	s.size = 4;
	CHECK(api->registerPlugin(&s) < 0, "a description shorter than its fixed part");
	s = d;
	s.interfaceVersion = COOP_PLUGIN_INTERFACE + 1;
	CHECK(api->registerPlugin(&s) < 0, "a newer interface");
	const char *badNames[] = { "", "two words", "a_name_of_twentyfour_chr", nullptr };
	for(const char *n : badNames){
		s = d;
		s.name = n;
		CHECK(api->registerPlugin(&s) < 0, "the name '%s'", n ? n : "(nil)");
	}
	s = Desc("x", 15, 0, 0, 0);
	CHECK(api->registerPlugin(&s) < 0, "a core feature bit");
	s = Desc("x", 32, 0, 0, 0);
	CHECK(api->registerPlugin(&s) < 0, "feature bit 32");
	s = Desc("x", 20, 127, 0, 0);
	CHECK(api->registerPlugin(&s) < 0, "a core block tag");
	s = Desc("x", 0, 200, 0, 0);
	CHECK(api->registerPlugin(&s) < 0, "a block without a feature bit");
	s = Desc("x", 20, 200, 0, 0);
	s.applyBlock = nullptr;
	CHECK(api->registerPlugin(&s) < 0, "a block without applyBlock");
	s = Desc("x", 20, 0, 127, 1);
	CHECK(api->registerPlugin(&s) < 0, "a core event kind");
	s = Desc("x", 20, 0, 250, 7);
	CHECK(api->registerPlugin(&s) < 0, "event kinds past 255");
	s = Desc("x", 20, 0, 200, 1);
	s.applyEvent = nullptr;
	CHECK(api->registerPlugin(&s) < 0, "events without applyEvent");
	fakeRole = COOP_ROLE_HOST;
	CHECK(api->registerPlugin(&d) < 0, "while hosting");
	fakeRole = COOP_ROLE_NONE;
	CHECK(numFakeBlocks == 0 && numFakeEvents == 0, "nothing refused reached the wire tables");
	sample = api->registerPlugin(&d);
	CHECK(sample == 0 && CoopPluginsCount() == 1, "the sample registers: %d", sample);
	CHECK(numFakeBlocks == 1 && fakeBlocks[0].tag == 255 && numFakeEvents == 1 && fakeEvents[0].first == 250 && fakeEvents[0].count == 2,
		"its block and events reach the wire tables");
	s = Desc("sample", 30, 0, 0, 0);
	CHECK(api->registerPlugin(&s) < 0, "the same name");
	s = Desc("other", 31, 0, 0, 0);
	CHECK(api->registerPlugin(&s) < 0, "the same feature bit");
	s = Desc("other", 30, 255, 0, 0);
	CHECK(api->registerPlugin(&s) < 0, "the same block tag");
	s = Desc("other", 30, 0, 251, 3);
	CHECK(api->registerPlugin(&s) < 0, "overlapping event kinds");
	// an older, shorter description (no callbacks past link): read as far as it goes
	s = Desc("older", 30, 0, 0, 0);
	s.size = offsetof(CoopPluginDesc, fillBlock);
	s.frame = nullptr;
	s.link = nullptr;
	CHECK(api->registerPlugin(&s) == 1, "a shorter description with only a feature bit");
	char name[8];
	for(int i = 2; i < COOP_PLUGINS_MAX; i++){
		snprintf(name, sizeof(name), "n%d", i);
		s = Desc(name, 0, 0, 0, 0);
		s.fillBlock = nullptr;
		s.frame = nullptr;
		s.link = nullptr;
		CHECK(api->registerPlugin(&s) == i, "extra %d registers", i);
	}
	s = Desc("full", 0, 0, 0, 0);
	CHECK(api->registerPlugin(&s) < 0, "no room past %d", COOP_PLUGINS_MAX);
	return true;
}

static bool
TestBlockBounds(void)
{
	FakeBlock &b = fakeBlocks[0];
	uint8 out[COOP_BLOCK_MAX];
	fillReturns = 4;
	CHECK(b.fill(out, sizeof(out), b.ctx) == 4 && out[0] == 0xAB && out[3] == 0xAB, "a 4-byte block is copied");
	fillReturns = COOP_PLUGIN_BLOCK_MAX + 1;
	CHECK(b.fill(out, sizeof(out), b.ctx) == 0, "a block over COOP_PLUGIN_BLOCK_MAX is refused");
	fillReturns = 4;
	CHECK(b.fill(out, 3, b.ctx) == 0, "a block over the room left is refused");
	fillReturns = -5;
	CHECK(b.fill(out, sizeof(out), b.ctx) == 0, "a negative length is none");
	fillReturns = COOP_PLUGIN_BLOCK_MAX;
	CHECK(b.fill(out, sizeof(out), b.ctx) == COOP_PLUGIN_BLOCK_MAX, "a full block");
	uint8 in[COOP_BLOCK_MAX] = { 1, 2, 3 };
	fakeCommon = 0;
	b.apply(in, 3, b.ctx);
	CHECK(applies == 0, "a block from a player without the extra's bit is not given to it");
	fakeCommon = 1u << 31;
	b.apply(in, 0, b.ctx);
	b.apply(in, COOP_PLUGIN_BLOCK_MAX + 1, b.ctx);
	CHECK(applies == 0, "an empty or oversized block is not given to it");
	b.apply(in, 3, b.ctx);
	CHECK(applies == 1 && lastBlock[2] == 3, "a block is given to it");
	b.fill(out, sizeof(out), (void *)(intptr_t)99);
	b.apply(in, 3, (void *)(intptr_t)-1);
	CHECK(applies == 1, "an id the registry does not have reaches no extra");
	return true;
}

static bool
TestEvents(void)
{
	const char text[] = "hello";
	fakeLinked = false;
	fakeCommon = 1u << 31;
	CHECK(!api->peerHasMe(sample) && !api->sendEvent(sample, 250, text, sizeof(text)), "not linked: nothing sent");
	fakeLinked = true;
	fakeCommon = 0;
	CHECK(!api->peerHasMe(sample) && !api->sendEvent(sample, 250, text, sizeof(text)), "the other player lacks it: nothing sent");
	fakeCommon = 1u << 31;
	CHECK(api->peerHasMe(sample) == 1 && !api->peerHasMe(1) && !api->peerHasMe(2) && !api->peerHasMe(42), "peerHasMe by its own bit");
	CHECK(!api->sendEvent(sample, 252, text, sizeof(text)) && !api->sendEvent(sample, 249, text, sizeof(text)), "a kind not its own");
	CHECK(!api->sendEvent(sample, 250, text, COOP_PLUGIN_EVENT_MAX + 1) && !api->sendEvent(sample, 250, nullptr, 3)
		&& !api->sendEvent(sample, 250, text, -1), "a bad length");
	CHECK(!api->sendEvent(7, 250, text, sizeof(text)) && numQueued == 0, "another id");
	uint8 full[COOP_PLUGIN_EVENT_MAX];
	memset(full, 0x5A, sizeof(full));
	CHECK(api->sendEvent(sample, 251, full, sizeof(full)) == 1 && numQueued == 1 && queued.kind == 251
		&& !memcmp(&queued.game, full, sizeof(full)), "a full event queued");
	CHECK(api->sendEvent(sample, 250, text, sizeof(text)) == 1 && queued.kind == 250 && !memcmp(&queued.game, text, sizeof(text))
		&& ((const uint8 *)&queued.game)[sizeof(text)] == 0, "a short event queued, the rest 0");
	FakeEvents &r = fakeEvents[0];
	fakeCommon = 0;
	r.apply(queued, r.ctx);
	CHECK(events == 0, "an event from a player without the bit is not given");
	fakeCommon = 1u << 31;
	CoopEvent odd = queued;
	odd.kind = 252;
	r.apply(odd, r.ctx);
	CHECK(events == 0, "a kind outside its range is not given");
	r.apply(queued, r.ctx);
	CHECK(events == 1 && lastEventLen == COOP_PLUGIN_EVENT_MAX && !strcmp((const char *)lastEvent, text), "an event is given, %d bytes",
		lastEventLen);
	return true;
}

static bool
TestLinkEvents(void)
{
	fakeLinked = false;
	fakeRole = COOP_ROLE_NONE;
	CoopPluginsFrame(COOP_POINT_AFTER_RECEIVE);
	memset(linkEvents, 0, sizeof(linkEvents));
	memset(framePoints, 0, sizeof(framePoints));
	fakeRole = COOP_ROLE_HOST;
	CoopPluginsFrame(COOP_POINT_AFTER_RECEIVE);
	CHECK(linkEvents[COOP_LINK_ROLE] == 1, "hosting: the role is known");
	fakeLinked = true;
	CoopPluginsFrame(COOP_POINT_AFTER_RECEIVE);
	CoopPluginsFrame(COOP_POINT_POST_WORLD);
	CoopPluginsFrame(COOP_POINT_BEFORE_SEND);
	CHECK(linkEvents[COOP_LINK_UP] == 1 && linkEvents[COOP_LINK_ROLE] == 1, "linked: up, no second role event");
	fakeLinked = false;
	fakeRole = COOP_ROLE_NONE;
	CoopPluginsFrame(COOP_POINT_AFTER_RECEIVE);
	CHECK(linkEvents[COOP_LINK_LOST] == 1 && linkEvents[COOP_LINK_ROLE_NONE] == 0, "the link lost, said once");
	fakeRole = COOP_ROLE_GUEST;
	CoopPluginsFrame(COOP_POINT_AFTER_RECEIVE);
	fakeRole = COOP_ROLE_NONE;
	CoopPluginsFrame(COOP_POINT_AFTER_RECEIVE);
	CHECK(linkEvents[COOP_LINK_ROLE] == 2 && linkEvents[COOP_LINK_ROLE_NONE] == 1, "joining that stopped before a link");
	CHECK(framePoints[1] == 5 && framePoints[2] == 1 && framePoints[3] == 1, "frame points: %d %d %d", framePoints[1], framePoints[2],
		framePoints[3]);
	return true;
}

static bool
TestAvatarModel(void)
{
	CHECK(api->size >= offsetof(CoopApi, avatarModel) + sizeof(api->avatarModel), "the table reaches the avatar model call");
	CHECK(api->avatarModel(sample, "nico") == 1 && !strcmp(avatarModel, "nico"), "the avatar wears an extra's model");
	CHECK(api->avatarModel(sample, "missing") == 0 && !strcmp(avatarModel, "nico"), "a model not here is refused, the last kept");
	CHECK(api->avatarModel(sample, "bad name") == 0 && api->avatarModel(sample, "a123456789012345678901234") == 0,
		"a name with a space or too long is refused");
	CHECK(api->avatarModel(-1, "nico") == 0 && api->avatarModel(99, "nico") == 0, "an id the registry does not have is refused");
	CHECK(api->avatarModel(sample, "") == 1 && !avatarModel[0], "an empty name gives the avatar back to its outfit");
	CHECK(api->avatarModel(sample, "nico") == 1 && api->avatarModel(sample, NULL) == 1 && !avatarModel[0], "so does NULL");
	return true;
}

const NetTest pluginTests[] = {
	{ "extras: the interface version (an extra built for a newer one gets no table)", TestApiVersion },
	{ "extras: every refusal of a registration, ranges and names taken, the registry full", TestRefusals },
	{ "extras: an extra's block bounded both ways, only from a player who has it", TestBlockBounds },
	{ "extras: events sent only to a player who has it, kinds and lengths checked, 28 bytes in", TestEvents },
	{ "extras: link events from the role and the link, frame points", TestLinkEvents },
	{ "extras: an extra names the avatar's model (a model not here, a bad name, an unknown id refused; empty gives it back)", TestAvatarModel },
};
const int pluginTestCount = (int)(sizeof(pluginTests)/sizeof(pluginTests[0]));
