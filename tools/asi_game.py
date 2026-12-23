# asi_game.py -- the game repo an asi-*.py tool of the core works on, and that game's values: the game repo is the parent of core/ (the
# tool run as core/tools/x.py), else ASI_ROOT, else the current directory when it holds a game.env (gta3-coop-asi, gtavc-coop-asi).
# Each game repo has its game.env (GAME, DEFINE, SDK_PLUGIN, SDK_GAME, EXE, SANDBOX, ...), its shared co-op files (shared/<game>/, beside
# the core's core/shared/), its plugin tree <game>/, and an original exe; plugin-sdk (zlib licence: the engine reference, read by
# asi-headers.py, asi-addr.py and asi-opcodes.py; the build itself needs none of it) is SDK below: PLUGIN_SDK (the environment or
# local.env, the repo's untracked file of this machine's paths), else plugin-sdk beside the game repo. A first argument iii|vc (or ASI_GAME)
# is accepted when it names the repo's game.
import os, sys, shlex

def _find_root():
	cands = [os.environ.get('ASI_ROOT')]
	for p in (sys.argv[0], __file__):	# abspath keeps a symlinked core/ as core/
		c = os.path.dirname(os.path.dirname(os.path.abspath(p)))
		if os.path.basename(c) == 'core': cands.append(os.path.dirname(c))
	cands.append(os.getcwd())
	for c in cands:
		if c and os.path.isfile(os.path.join(c, 'game.env')): return os.path.abspath(c)
	t = os.path.basename(sys.argv[0])
	sys.exit('%s: run it from a game repo (gta3-coop-asi, gtavc-coop-asi) as core/tools/%s, or set ASI_ROOT' % (t, t))

def _read_env(p):
	env = {}
	for line in open(p):
		t = shlex.split(line, comments=True)
		if t and '=' in t[0]: k, v = t[0].split('=', 1); env[k] = v
	return env

root = _find_root()	# the game repo
core = os.path.join(root, 'core')	# this core, as the game repo sees it
env = _read_env(os.path.join(root, 'game.env'))
if os.path.isfile(os.path.join(root, 'local.env')): env.update(_read_env(os.path.join(root, 'local.env')))	# this machine's paths (untracked)
if os.environ.get('ASI_VARIANT'):	# a second build of the same game (III: the 1.1 exe): game-<name>.env's values, $NAME one of the above
	for k, v in _read_env(os.path.join(root, 'game-%s.env' % os.environ['ASI_VARIANT'])).items(): env[k] = env.get(v[1:], '') if v.startswith('$') else v
SDK = os.path.expanduser(os.environ.get('PLUGIN_SDK') or env.get('PLUGIN_SDK') or os.path.join(os.path.dirname(root), 'plugin-sdk'))
name = env['GAME']
want = os.environ.get('ASI_GAME')
if len(sys.argv) > 1 and sys.argv[1] in ('iii', 'vc'): want = sys.argv.pop(1)
if want and want != name: sys.exit('%s: asked for %s, but %s is the %s repo' % (os.path.basename(sys.argv[0]), want, root, name))
G = dict(define=env['DEFINE'], sdk=env['SDK_PLUGIN'], sdkgame=env['SDK_GAME'], exe=env['EXE'])
shared = core + '/shared'; ext = root + '/shared/' + name	# the shared co-op files and this game's own (coop_game.h, *_game.inc)
exts = (os.path.realpath(shared), os.path.realpath(ext))
def ours(p): return os.path.dirname(os.path.realpath(p)) in exts and os.path.basename(p).startswith('coop')
def coopfiles(): import glob; return sorted(glob.glob(shared + '/coop*.cpp') + glob.glob(ext + '/coop*.cpp'))
asi = root + '/' + name	# iii/, vc/
sdkgame = SDK + '/' + G['sdk'] + '/' + G['sdkgame']
exe = os.path.expanduser(os.environ.get('ASI_EXE_' + name.upper(), G['exe']))

def commands():	# the script command names by number (plugin-sdk's eScriptCommands.h; VC's stops at 0x5C2, past it the list is None)
	import re
	num = {m.group(1): int(m.group(2), 16) for m in re.finditer(r'COMMAND_(\w+)\s*=\s*(0x[0-9A-Fa-f]+)', open(sdkgame + '/eScriptCommands.h').read())}
	out = [None] * (max(num.values()) + 1)
	for n, v in num.items(): out[v] = n
	return out
