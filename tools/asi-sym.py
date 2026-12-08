#!/usr/bin/env python3
# core/tools/asi-sym.py <offset>... -- names the function of the game repo's plugin each offset falls in (the `asi+1234` of a COOP_WHERE
# line), from its link map (<BUILD>/<DLL>.map of game.env: build/coop3.map, build-vc/coopvc.map). Arguments may be the whole log line.
import re, sys, os, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import asi_game as AG
root = AG.root
syms = []; base = 0x10000000
mp = '/' + AG.env['BUILD'] + ('-release' if os.environ.get('ASI_RELEASE') else '') + '/' + AG.env['DLL'] + '.map'	# ASI_RELEASE=1: the shipped build's map (a player's crash line)
for line in open(root + mp, errors='replace'):
	m = re.match(r'\s*Preferred load address is ([0-9a-fA-F]+)', line)
	if m: base = int(m.group(1), 16)
	m = re.match(r'\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s', line)
	if m: syms.append((int(m.group(2), 16) - base, m.group(1)))
syms.sort()
for a in re.findall(r'asi\+([0-9a-fA-F]+)', ' '.join(sys.argv[1:])) or sys.argv[1:]:
	o = int(a, 16); best = max((s for s in syms if s[0] <= o), default=None)
	name = subprocess.run(['llvm-undname', best[1]], capture_output=True, text=True).stdout.strip().split('\n')[-1] if best else '?'
	print('asi+%x  %s+0x%x' % (o, name, o - best[0] if best else 0))
