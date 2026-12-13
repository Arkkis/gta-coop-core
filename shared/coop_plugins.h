// The extras' registry (coop_plugins.cpp, engine-free: tools/nettest tests it against stand-ins of what it uses): what the core calls,
// and what the registry uses of the rest of co-op. The interface an extra sees is coop_plugin.h alone (docs/PLUGINS.md).
#pragma once
#include "coop_types.h"
#include "coop_channel.h"	// CoopEvent
#include "coop_plugin.h"

#define COOP_PLUGINS_MAX 8	// extras registered at once

// ---- the registry gives
// once, before co-op's first frame does anything: every extra's CoopPluginInit (PluginScan); later calls do nothing
void CoopPluginsStart(void);
// a frame point (COOP_POINT_*) to every extra; at COOP_POINT_AFTER_RECEIVE first the link events (COOP_LINK_*), from the role and the link
// as they stand now against the last frame's
void CoopPluginsFrame(int point);
// the export CoopPluginApi's body: the table, nil (logged) for an interface newer than this co-op serves
const CoopApi *CoopPluginApiFor(uint32 interfaceVersion);
int CoopPluginsCount(void);

// ---- what it uses (coop_net.cpp: the wire tables and the event channel; coop.cpp: the role, the link and the two players; the plugin's
// src/plugins.cpp: the modules of the process; coop_transport.cpp: NowMs)
// a block type with its tag (from COOP_BLOCK_TAG_PLUGIN) and one feature bit (from COOP_FEAT_PLUGIN_SHIFT), sent in every state packet while
// both sides have the bit; a range of event kinds (from COOP_EV_PLUGIN) applied by apply; a feature bit alone (an extra that only wants to know
// the other side has it). ctx is given back to fill and apply. False (logged): a tag, kind or bit outside its range or taken, or no room
bool CoopRegisterBlock(uint8 tag, uint32 feature, const char *name, int (*fill)(uint8 *out, int cap, void *ctx),
	void (*apply)(const uint8 *data, int len, void *ctx), void *ctx);
bool CoopRegisterEvents(int first, int count, uint32 feature, void (*apply)(const CoopEvent &e, void *ctx), void *ctx);
bool CoopRegisterFeature(uint32 feature, const char *name);
uint32 WireCommon(void);	// the feature bits both sides have (0 before the other side's handshake)
void QueueEvent(CoopEvent &e);	// into the event channel; applied once on the other side
int PluginRole(void);	// COOP_ROLE_*: hosting or linked as the host, joining or linked as the guest, else none
bool PluginLinked(void);
int32 PluginLocalPed(void);	// the local player's ped as a script handle, -1: none
int32 PluginOtherPed(void);	// the other player's avatar here, -1: none
// the avatar wears the special model `name` in place of the other player's outfit (nil: the outfit again); false: no such model
bool PluginAvatarModel(const char *name);
uint32 NowMs(void);
void PluginScan(void);	// every module of the process exporting CoopPluginInit gets it called with CoopPluginApiFor's export
