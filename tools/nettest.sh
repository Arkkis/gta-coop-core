#!/bin/bash
# tools/nettest.sh: builds and runs the co-op unit tests, about 10 s. They stand in for the scenarios of tier `unit` in tools/scn-tags.tsv
# (each test's title names the scenario it replaced; tools/scn-select.py --run runs this first).
#   tools/nettest/nettest.cpp: the event channel (bursts and streams under loss and lag), the wallet's arithmetic, the order and life
#     checks over a fake network, and the zero-run packing of coop_transport.cpp (round trip, hostile input).
#   tools/nettest/rules.cpp: every decision in shared/coop_rules.cpp (shared wanted level, taxi shift, past-life events, kills, version
#     and key, mods and content, text and blip parts, special slots, pickups, garage wire, seat timers, seats, nearer player, police
#     ownership, link loss, the log transfer), each against what its scenario checked.
#   tools/nettest/link.cpp: NowMs across its 32-bit wrap (COOP_NOWOFFSET), PeerSilent, and UPnP (shared/coopupnp.cpp against
#     tools/fake-igd.py on 127.0.0.1: map, external address, remove).
# Also compiles the engine-free files on their own (coop_transport.cpp, coop_rules.cpp, coop_os.cpp, coopupnp.cpp, coop_packets.h
# with stand-in game sizes): an engine name that crept in fails here.
# Exit status = number of failed checks (100: the test did not build, 101: an engine-free file needs the engine).
cd "$(dirname "$0")/.." || exit 1
X=shared
for f in coop_transport.cpp coop_rules.cpp coop_os.cpp coopupnp.cpp; do g++ -std=c++14 -fsyntax-only -Wall -DCOOP_TESTHOOKS $X/$f || exit 101; done
g++ -std=c++14 -fsyntax-only -Wall -DCOOP_WEAPON_SLOTS=13 -DCOOP_PED_TYPES=9 -DCOOP_MISC_TEXT_LEN=128 -Wno-pragma-once-outside-header -x c++ $X/coop_packets.h || exit 101
out=$(mktemp -d)
g++ -std=c++14 -O1 -Wall -o "$out/nettest" -DCOOP_TESTHOOKS tools/nettest/nettest.cpp tools/nettest/rules.cpp tools/nettest/link.cpp \
	$X/coop_channel.cpp $X/coop_transport.cpp $X/coop_rules.cpp $X/coop_os.cpp $X/coopupnp.cpp -lpthread || { rm -rf "$out"; exit 100; }
"$out/nettest"; st=$?
rm -rf "$out"
exit $st
