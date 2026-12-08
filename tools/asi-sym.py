#!/usr/bin/env python3
# core/tools/asi-sym.py <offset>... -- names the function of the game repo's plugin each offset falls in (the `asi+1234` of a COOP_WHERE
# line), from its link map (<BUILD>/<DLL>.map of game.env: build/coop3.map, build-vc/coopvc.map). Arguments may be the whole log line.
import re, sys, os, signal, subprocess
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
signal.signal(signal.SIGPIPE, signal.SIG_DFL)	# asi-scn.sh reads the first lines only
def asi(o):
	best = max((s for s in syms if s[0] <= o), default=None)
	name = subprocess.run(['llvm-undname', best[1]], capture_output=True, text=True).stdout.strip().split('\n')[-1] if best else '?'
	return 'asi+%x  %s+0x%x' % (o, name, o - best[0] if best else 0)
def exe(addrs):	# the exe's own frames: asi-exe.py names the function around each, a line each
	tool = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'asi-exe.py')
	return subprocess.run([tool, 'site'] + ['0x' + a for a in addrs], capture_output=True, text=True).stdout.splitlines() if addrs else []
args = ' '.join(sys.argv[1:])
if re.fullmatch(r'\s*(0x)?[0-9a-fA-F]+(\s+(0x)?[0-9a-fA-F]+)*\s*', args):	# bare offsets into the plugin
	for a in args.split(): print(asi(int(a, 16)))
	sys.exit(0)
# a log line (a CRASH line: "at <eip> ... stack: <addr> ..."; a COOP_WHERE line): its asi+N offsets, and the exe addresses of the crash
m = re.search(r'\bat ((?:asi\+)?[0-9a-fA-F]+)\b', args); st = re.search(r'stack:(.*)', args)
words = ([m.group(1)] if m else []) + (st.group(1).replace(',', ' ').split() if st else [])
words = [w for w in words or re.findall(r'asi\+[0-9a-fA-F]+', args) if re.fullmatch(r'(asi\+)?[0-9a-fA-F]+', w)]
exeLines = iter(exe([w for w in words if not w.startswith('asi+')]))
for w in words: print(asi(int(w[4:], 16)) if w.startswith('asi+') else next(exeLines, '0x%s: ?' % w))
if not words: print('no address in: %s' % args)
