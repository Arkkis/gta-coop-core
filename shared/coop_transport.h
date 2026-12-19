// The co-op transport: the UDP socket and its net thread, the peer and the address lookup, zero-run packing, the test lag and loss,
// the byte counts and the wall clock. No engine here (tools/nettest.sh compiles it on its own): coop_net.cpp builds the packets on it,
// coop.cpp drives the link. Included first by coop_internal.h (coop_os.h must come right after common.h on Windows).
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "coop_os.h"	// sockets and the rest that differs between Linux, macOS and Windows
#include "coop_types.h"	// the integer types and TestEnv

#define COOP_PORT CoopPort()
inline int CoopPortFromEnv(void) { const char *e = getenv("COOP_PORT"); return e ? atoi(e) : 27015; }
inline int CoopPort(void) { static const int port = CoopPortFromEnv(); return port; }	// read once: nothing sets it after the process starts
#define COOP_TIMEOUT_MS 5000
#define COOP_MAX_PACKET 1472	// payload bytes that go in one 1500-byte IP packet: every send buffer is this long, no datagram is longer
#define COOP_WIRE_LIMIT 1200	// the largest datagram sent by default (UDP payload, packed): fragments are dropped by some paths online
#define COOP_WIRE_LIMIT_MIN 576	// the lowest ini [net] mtu= taken (an IPv4 host must take 576-byte packets)
#define COOP_IP_UDP_HEADERS 28	// what a datagram costs on the wire over its payload (byte counts)
#define COOP_MAX_DATAGRAM 1500	// the largest datagram a receive buffer holds (an Ethernet MTU)
#define COOP_HOST_NAME 64	// a host name or address as typed: name, and optional :port (room for the NUL included)
#define COOP_Z_MAGIC 0x5A495031	// a packet with its zero runs packed (Out/NextPacket)

int WireLimit(void);	// the largest datagram sent, UDP payload bytes (ini [net] mtu=, read again at each host or join)
uint32 NowMs(void);	// wall clock for the netcode (never CTimer, never 0; compare as (int32)(a - b))
uint32 ArrivedMs(void);	// when the packet NextPacket last returned landed

bool OpenSocket(bool bindPort);	// bindPort: a host, on COOP_PORT
void CloseSocket(void);	// stops the thread, forgets the peer
bool HavePeer(void);
int PeerMatch(const sockaddr_in &from);	// 1 the peer, 2 the peer's port from another address, 0 a stranger (or no peer)
void AdoptPeer(const sockaddr_in &from);
const char *PeerAddr(void);	// the peer's address as text (inet_ntoa's buffer)
int ResolvePeer(const char *text);	// "host", "host:port" or "a.b.c.d[:port]": 1 set, 2 looking up (ResolvePoll each frame), 0 none
int ResolvePoll(void);	// 1 set, 2 still looking up, 0 failed
bool Join(uint32 now);	// a guest's socket towards the resolved peer
bool PeerSilent(uint32 now);	// nothing from the peer for COOP_TIMEOUT_MS (logs the counters)

int NextPacket(uint8 *buf, int cap, sockaddr_in &from);	// the next received packet, unpacked; -1 when none; sets ArrivedMs
int ZipZeros(const uint8 *in, int n, uint8 *out);	// the packing itself (tools/nettest runs it alone): out holds up to 2*n bytes
int UnzipZeros(const uint8 *in, int n, uint8 *out, int cap);	// -1: broken, or more than cap
int PackedLength(const void *buf, int len);	// the bytes Out puts on the wire for this packet (zero-packed when that is shorter)
// how many of the n entries (entrySize bytes each) after a packet's first fixedLen bytes in buf fit with them in one datagram of WireLimit()
// once packed: n when all do, else fewer (0 when not even one does); the senders cut their lists with it
int WireFitCount(const uint8 *buf, int fixedLen, int entrySize, int n);
void Out(const void *buf, int len);	// every packet goes out here: packed, counted, held by the test lag
// the packets that are not the link's (coop_natlink.cpp): STUN answers and the punch and LAN packets (coop_nat.h's magics). NextPacket sets
// them aside, NextSidePacket hands them out (-1 when none); SendTo puts one raw on the wire to any address (none while no socket is open)
#define COOP_SIDE_PACKET 64	// the longest side packet kept (a STUN answer from a server that adds attributes is cut, its head kept)
int NextSidePacket(uint8 *buf, int cap, sockaddr_in &from);
bool SendTo(const void *buf, int len, const sockaddr_in &to);
bool SocketOpen(void);
void AllowBroadcast(void);	// the socket may send to a broadcast address (the LAN search)
// once a second: the COOP_NETSTATS line (link: the link's counts, appended), then the counts start over
void NetStats(const char *side, float rttMs, const char *(*typeName)(uint32 magic), const char *link);

// A packet put together in the caller's buffer: the header, then lists of entries, in the order they are added. Add writes nothing and
// returns false when the bytes would not fit in cap: the caller decides what that means (drop the packet, or send what is in and start
// the next one); the packet is never cut. Send puts what is in on the wire (the buffer may be static: Out copies it).
struct PacketOut {
	uint8 *buf;
	int cap, len;
	PacketOut(uint8 *b, int c) : buf(b), cap(c), len(0) {}
	bool Add(const void *p, int bytes)
	{
		if(bytes < 0 || bytes > cap - len) return false;
		if(bytes) memcpy(buf + len, p, bytes);
		len += bytes;
		return true;
	}
	bool AddList(const void *items, int n, int size) { return n >= 0 && n <= (cap - len)/size && Add(items, n*size); }
	void Send() { Out(buf, len); }
};

extern uint32 lastRecv;	// when the last packet accepted by Receive landed (it sets this)
extern int dbgRecv, dbgBadSize, dbgBadMagic, dbgBadPeer;	// Receive's verdicts, printed at a timeout
