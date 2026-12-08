#!/usr/bin/env python3
"""contract.py [iii|vc ...] -- the game contract against what the shared files use. For each game repo (siblings of the core, ASI_PROJECTS
overrides): every name its shared/<game>/coop_game.h or test files (cooptest_game.cpp/.h, III's .inc) define (macro, function, type, table) that a shared file of
core/shared uses, and is not named in core/shared/coop_contract.h (a piece the compiler checks only at its use); and every name the
contract lists that the game does not define in those files (fine for a function defined in coop_game.cpp or an .inc). Read only; exit 1
when something used is not listed.
"""
import glob, os, re, sys

P = os.environ.get('ASI_PROJECTS') or os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')) + '/'
S = P + 'gta-coop-core/shared/'
REPO = {'iii': 'gta3-coop-asi', 'vc': 'gtavc-coop-asi'}


def strip(t):
	t = re.sub(r'//[^\n]*', '', t)
	t = re.sub(r'/\*.*?\*/', '', t, flags=re.S)
	return re.sub(r'"(\\.|[^"\\])*"', '""', t)


def defined(text):
	t = strip(text)
	names = set(re.findall(r'^\s*#\s*define\s+(\w+)', t, re.M))
	names |= set(re.findall(r'^(?:static\s+)?(?:inline\s+)?(?:const\s+)?[\w:<>\*& ]+?[\s\*&](\w+)\s*\([^;{]*\)\s*[{;]', t, re.M))
	names |= set(re.findall(r'^(\w+)\s*\([^;{]*\)\s*\{', t, re.M))
	names |= set(re.findall(r'^\s*(?:struct|enum)\s+(\w+)\s*\{', t, re.M))
	names |= set(re.findall(r'^\s*static\s+const\s+[\w ]+?\s(\w+)\s*\[[^\]]*\]\s*=', t, re.M))
	return names - {'if', 'for', 'while', 'switch', 'return', 'sizeof'}


shared = {os.path.basename(f): strip(open(f, errors='replace').read())
	for f in glob.glob(S + '*.cpp') + glob.glob(S + '*.h') + glob.glob(S + '*.inc') if not f.endswith('coop_contract.h')}
contract = strip(open(S + 'coop_contract.h').read())
listed = set(re.findall(r'\b\w+\b', contract))
bad = 0
for game in sys.argv[1:] or ['iii', 'vc']:
	gd = P + REPO[game] + '/shared/' + game + '/'
	names = defined(open(gd + 'coop_game.h').read())
	for f in ('cooptest_game.inc', 'cooptest_game.cpp', 'cooptest_game.h'):	# the game's test code and rows (III: .inc, VC: .cpp and .h)
		if os.path.exists(gd + f): names |= defined(open(gd + f).read())
	used = {n for n in names if any(re.search(r'\b' + re.escape(n) + r'\b', t) for t in shared.values())}
	missing = sorted(used - listed)
	print(f'{game}: {len(used)} names of coop_game.h/cooptest_game.* used by the shared files, {len(missing)} not in coop_contract.h'
		+ (': ' + ' '.join(missing) if missing else ''))
	bad += len(missing)
sys.exit(1 if bad else 0)
