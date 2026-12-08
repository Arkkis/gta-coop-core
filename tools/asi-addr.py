#!/usr/bin/env python3
# asi-addr.py [iii|vc] [plugin-sdk game dir] [1.0 exe] -- writes asi/<game>/addr/addr.tsv, the address table of the original exe:
# kind (fn|data), name (overloads carry their signature), 1.0, 1.1, Steam, vt (a virtual method's vtable index). Source: plugin-sdk (zlib licence), its meta/*.h and
# *.cpp. With the exe it also says how many function addresses do not sit on a function boundary of the 1.0 code (after a ret, a
# jmp or padding). Look a name up with grep on the table.
import re, sys, os, struct, glob
import asi_game as AG

root = AG.root
if len(sys.argv) > 1 and not os.path.isdir(sys.argv[1]): sys.exit('asi-addr.py: %s is not a plugin-sdk directory (nothing written)' % sys.argv[1])
sdk = sys.argv[1] if len(sys.argv) > 1 else AG.sdkgame
exe = sys.argv[2] if len(sys.argv) > 2 else AG.exe
H = r'(0x[0-9A-Fa-f]+)'
H0 = r'(0x[0-9A-Fa-f]+|0)'
rows = {}	# (kind, name) -> [a10, a11, steam]

def add(kind, name, a, b='', c=''):
	name = re.sub(r'\s+', ' ', name.strip())
	key = (kind, name)
	if key not in rows or (b and not rows[key][1]): rows[key] = [a.lower(), b.lower(), c.lower()]

vt = {}	# (name, 1.0 address) -> vtable index: the meta files, and the .cpp bodies that call through the vtable (CallVirtualMethod<N, ...>, (*(void ***)this)[N])
for f in sorted(glob.glob(sdk + '/*.cpp')):
	conv = None	# the function whose body follows its `// Converted from` line
	for line in open(f, errors='replace'):
		if conv:
			m = re.search(r'CallVirtualMethod(?:AndReturn)?<(?:[^<>,]+,\s*)??(\d+)\s*,|\(\*\(void\s*\*\*\*\)this\)\[(\d+)\]', line)
			if m: vt[conv] = m.group(1) or m.group(2); conv = None
			elif line.startswith('}'): conv = None
		m = re.match(r'\s*int (\w*addr\w*)\((.*)\) = ADDRESS_BY_VERSION\(' + H + ', ' + H0 + ', ' + H0 + r'\)', line)	# vc: `0` for the builds it lacks
		if m:
			macro, what = m.group(1), m.group(2)
			if macro.startswith('g'): continue	# gaddrof: the same address again
			name, _, sig = what.partition(',')
			if macro.startswith('ctor'): name = name + '::ctor'
			elif macro.startswith('dtor') or macro.startswith('del_dtor'): name = name + '::' + macro.split('_')[0] + ('_del' if 'del' in macro else '')
			add('fn', name + (' ' + sig.strip() if sig else ''), *m.group(3, 4, 5))
			continue
		m = re.match(r'.*?([\w:]+)\)?(?:\[\w*\])* = \*?\s*reinterpret_cast<.*>\(GLOBAL_ADDRESS_BY_VERSION\(' + H + ', ' + H0 + ', ' + H0 + r'\)\)', line)
		if m: add('data', m.group(1), *m.group(2, 3, 4)); continue
		m = re.match(r'.*?[&*]\(?&?([\w:]+)\)?(?:\[\w*\])*\s*=\s*\*?\(.*\)' + H + ';', line)
		if m: add('data', m.group(1), m.group(2)); continue
		m = re.match(r'\s*(?:PLUGIN_VARIABLE\s+)?[\w:<>]+(?:\s*\*)?\s+([\w:]+)(?:\[\w*\])*\s*=\s*\*?\s*\(\s*[\w:<>]+\s*\**\s*\)\s*' + H + ';', line)	# vc: `T *C::arr = (T *)0x..;`, `T x = *(T *)0x..;`
		if m: add('data', m.group(1), m.group(2)); continue
		m = re.match(r'// Converted from (?:\w+ )? *.*?([\w:~]+)\((.*)\) ' + H, line)
		if m: add('fn', m.group(1), m.group(3)); conv = (m.group(1), m.group(3).lower())

for f in glob.glob(sdk + '/meta/*.h'):
	name = a = None
	for line in open(f, errors='replace'):
		m = re.match(r'(\w*?)META_BEGIN\w*\(([\w:~]+)', line)
		if m: name = m.group(2) + {'CTOR_': '::ctor', 'DTOR_': '::dtor', 'DEL_DTOR_': '::dtor_del'}.get(m.group(1), ''); continue
		m = re.match(r'static const int id = ' + H, line)
		if m: a = m.group(1).lower(); continue
		m = re.match(r'static const int vtable_index = (\d+)', line)
		if m and name: vt[(name, a)] = m.group(1)

text = None
if os.path.exists(exe):
	d = open(exe, 'rb').read()
	pe = struct.unpack_from('<I', d, 0x3c)[0]
	nsec = struct.unpack_from('<H', d, pe + 6)[0]; opt = struct.unpack_from('<H', d, pe + 20)[0]
	for i in range(nsec):
		s = pe + 24 + opt + i * 40
		if d[s:s + 5] == b'.text':
			vsize, va, rsize, raw = struct.unpack_from('<IIII', d, s + 8)
			text = (0x400000 + va, d[raw:raw + rsize])

def boundary(a):
	base, code = text
	o = a - base
	if o <= 0 or o >= len(code): return False
	p = code[max(0, o - 5):o]
	return p[-1] in (0x90, 0xC3, 0xCC, 0x00) or (len(p) >= 3 and p[-3] == 0xC2) or (len(p) >= 5 and p[-5] == 0xE9) or (len(p) >= 2 and p[-2] == 0xEB)

os.makedirs(AG.asi + '/addr', exist_ok=True)
bad = []
with open(AG.asi + '/addr/addr.tsv', 'w') as out:
	out.write('kind\tname\t1.0\t1.1\tsteam\tvt\n')
	for (kind, name), a in sorted(rows.items(), key=lambda r: (r[0][0], r[0][1])):
		out.write('%s\t%s\t%s\t%s\n' % (kind, name, '\t'.join(a), vt.get((name.split(' ')[0], a[0]), '')))
		if kind == 'fn' and text and a[0] != '0x0' and not boundary(int(a[0], 16)): bad.append((name, a[0]))
n = lambda k: sum(1 for r in rows if r[0] == k)
print('%d functions, %d globals -> asi/%s/addr/addr.tsv' % (n('fn'), n('data'), AG.name))
if text:
	print('%d function addresses off a 1.0 function boundary' % len(bad))
	for b in bad[:20]: print('  %s %s' % b)
