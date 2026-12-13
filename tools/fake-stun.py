#!/usr/bin/env python3
"""fake-stun.py <port> [--map a.b.c.d] [--symmetric]: a pretend STUN server on 127.0.0.1, for shared/coop_natlink.cpp with
COOP_STUN=127.0.0.1:<port>[,127.0.0.1:<port+1>].

Listens on <port> and <port+1> (two servers, as the plugin asks two). Answers a Binding request with an XOR-MAPPED-ADDRESS: the sender's
own address, or --map's address with the sender's port (a pretend public address). --symmetric adds the server's index to the port, as a
router that maps each destination to a port of its own. Prints one line per request (`binding from 127.0.0.1:N -> a.b.c.d:M`). Runs until killed.
"""
import argparse, socket, struct, sys, threading

COOKIE = 0x2112A442

def serve(index, port, args):
	s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
	s.bind(("127.0.0.1", port))
	while True:
		data, peer = s.recvfrom(2048)
		if len(data) < 20: continue
		kind, length, cookie = struct.unpack("!HHI", data[:8])
		if kind != 0x0001 or cookie != COOKIE: continue
		txid = data[8:20]
		ip = args.map or peer[0]
		mapped = peer[1] + (index if args.symmetric else 0)
		xport = mapped ^ (COOKIE >> 16)
		xip = struct.unpack("!I", socket.inet_aton(ip))[0] ^ COOKIE
		attr = struct.pack("!HHBBHI", 0x0020, 8, 0, 1, xport, xip)
		s.sendto(struct.pack("!HHI", 0x0101, len(attr), COOKIE) + txid + attr, peer)
		print("binding from %s:%d -> %s:%d" % (peer[0], peer[1], ip, mapped), flush=True)

def main():
	p = argparse.ArgumentParser()
	p.add_argument("port", type=int)
	p.add_argument("--map")
	p.add_argument("--symmetric", action="store_true")
	a = p.parse_args()
	threads = [threading.Thread(target=serve, args=(i, a.port + i, a), daemon=True) for i in range(2)]
	for t in threads: t.start()
	print("fake-stun: 127.0.0.1:%d and :%d" % (a.port, a.port + 1), flush=True)
	threads[0].join()

if __name__ == "__main__":
	sys.exit(main())
