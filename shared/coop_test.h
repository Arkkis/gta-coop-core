// The seam between the product and the test code: every entry point a product file calls into the COOP_* test hooks, and nothing else.
// A test build (COOP_TESTHOOKS) defines them in the cooptest*.cpp files, which only that build compiles (core/tools/asi-build.sh); a
// release build has none of those files and gets the inline answers below, so no product file needs an #ifdef around a call and the
// shipped plugin carries no test code. A new entry point is one declaration in each half. Each call's place in the frame is part of
// what the hooks mean (AGENTS.md: a pad press after Send() reaches the local game but not the other side): the comments say where.
// What the test code reaches of the product is declared in coop_test_access.h; what the test files share among themselves in
// cooptest_internal.h. Included by coop_internal.h, at its end (it names the engine's and the packet's types).
#pragma once

#ifdef COOP_TESTHOOKS
namespace CoopTest {
extern bool autoDriving;	// COOP_AUTODRIVE took the car over (the owner side leaves its status alone)
void Frame(void);	// CCoop::Process: after the frame count, before the wanted level is zeroed and the state machine runs
void BeforeReceive(void);	// linked or hosting, right before Receive()
void BothPlaced(void);	// after Receive: starts the "+N" timing once both players are linked, in the world and placed
void HostLinked(void);	// host, linked: after UpdateSensor(), before the adrenaline and the packet senders
void GuestLinked(void);	// guest, linked: the end of the guest's own frame, after the mirrors were placed
void FrameEnd(void);	// both sides, every state: after the avatar update, before it is hidden for a cutscene
void WorldStepped(void);	// CCoop::PostWorld: straight after CWorld::Process, before the player's pose is checked
void PostWorld(void);	// CCoop::PostWorld: after CWorld::Process and the placing, before SendDue
void Sending(CoopPacket &p);	// right before the state packet goes out: overrides of what Send read from the game
void Sensor(void);	// host, every linked frame: the stand-in player has the guest's state, its arrest not yet handled
void RecordFrame(void);	// once a frame after the HUD (COOP_RECORD)
bool LocalPlaced(void);	// past this side's own placement frames (the state packet's COOP_ACT_READY)
bool AutoReady(void);	// COOP_AUTO may host or join now (this game settled, COOP_AUTO_AFTER passed)
bool AimPoint(CEntity *shooter, CVector &from, CVector &target);	// aimlock: the shot's target (true: replaced)
// every packet's head and the state packet's handshake: what this side advertises, made older or poorer (COOP_WIREPROTO, COOP_WIREFEATURES)
void Advertise(uint16 &protocol, uint16 &protocolMin, uint32 &features);
}
#else
namespace CoopTest {
constexpr bool autoDriving = false;
inline void Frame(void) {}
inline void BeforeReceive(void) {}
inline void BothPlaced(void) {}
inline void HostLinked(void) {}
inline void GuestLinked(void) {}
inline void FrameEnd(void) {}
inline void WorldStepped(void) {}
inline void PostWorld(void) {}
inline void Sending(CoopPacket &) {}
inline void Sensor(void) {}
inline void RecordFrame(void) {}
inline bool LocalPlaced(void) { return true; }
inline bool AutoReady(void) { return true; }
inline bool AimPoint(CEntity *, CVector &, CVector &) { return false; }
inline void Advertise(uint16 &, uint16 &, uint32 &) {}
}
#endif
