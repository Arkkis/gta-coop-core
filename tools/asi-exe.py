#!/usr/bin/env python3
# asi-exe.py calls <addr>            every `call`/`jmp rel32` in the 1.0 exe (gta3.exe, or gta-vc.exe after `vc`)'s code that targets addr (E8 = call, E9 = jmp)
# asi-exe.py refs <addr>             every place in the code where the 4 bytes of addr appear (reads and writes of a global)
# asi-exe.py dis <addr> [bytes=64]   disassembly from addr
# asi-exe.py str <text>              addresses of a string in the exe
# asi-exe.py op <NAME|number>       the exe's code for a script command: its case in the ProcessCommandsXToY switch (names from plugin-sdk's eScriptCommands.h)
# asi-exe.py site <addr>...         one line each: the known function or global it is, or the call / place inside a known function
#                                   (a function the tables lack: its plugin-sdk source line, its callers, or the vtable slot a constructor
#                                   stores it in; data: the function using it); the comments on literal addresses in iii/ and vc/ come from here
# asi-exe.py who <addr> [span]      every call to addr and code reference to [addr, addr+span), with the known function it sits in
#                                   (nearest start in the address tables) and, in a ProcessCommandsXToY, the script command case
# A first argument `vc` reads the 1.0 gta-vc.exe instead (tools/asi_game.py; ASI_EXE_III/ASI_EXE_VC override the path).
import sys, os, struct, subprocess, bisect, collections
import asi_game as AG

exe = AG.exe
d = open(exe, 'rb').read()
pe = struct.unpack_from('<I', d, 0x3c)[0]
nsec = struct.unpack_from('<H', d, pe + 6)[0]; opt = struct.unpack_from('<H', d, pe + 20)[0]
secs = []
for i in range(nsec):
	s = pe + 24 + opt + i * 40
	vsize, va, rsize, raw = struct.unpack_from('<IIII', d, s + 8)
	secs.append((d[s:s + 8].rstrip(b'\0').decode(), 0x400000 + va, raw, rsize))
tname, tva, traw, tsize = next(s for s in secs if s[0] == '.text')
code = d[traw:traw + tsize]

def va_of(off):
	for n, va, raw, size in secs:
		if raw <= off < raw + size: return va + off - raw
	return 0

def sdkname(x):	# plugin-sdk source naming the 1.0 address x: `File.cpp:line: the line` (first address of an ADDRESS_BY_VERSION, or a Call*<0x..>)
	import re
	r = subprocess.run(['grep', '-rniE', '--include=*.cpp', '--include=*.h', r'(BY_VERSION\(|<)0x0*%X\b' % x, AG.sdkgame], capture_output=True, text=True).stdout
	for l in r.split('\n'):
		if '/meta/' in l or not l: continue
		f, n, t = l.split(':', 2); t = t.strip()
		m = re.search(r'\b(?:addrof|addrof_o|op_\w+_addr|ctor_addr|dtor_addr)\w*\(([^)]*)\)', t)
		if m:
			nm = m.group(1).split(',')[0].strip(); op = re.search(r'\bop_(\w+?)_addr', t)
			if op: nm += '::operator ' + op.group(1)
		else:	# a Call*<0x..> body: the function it sits in is the last signature above it
			L = open(f, errors='replace').read().split('\n')[:int(n) - 1]
			sig = next((re.search(r'([\w:~]+)\s*\(', l) for l in reversed(L) if re.match(r'^\S.*\)\s*(const\s*)?\{?\s*$', l)), None)
			nm = sig.group(1) if sig else '?'
		return '%s (sdk %s:%s)' % (nm, os.path.basename(f), n)
	return ''

def vtslots(x):	# `slot N of the vtable F stores (0xBASE)` for each data word holding x: the table's start is the nearest word before it that code references
	out = []
	for n_, va, raw, size in secs:
		if n_ == '.text': continue
		pat = struct.pack('<I', x); j = d.find(pat, raw, raw + size)
		while j >= 0 and len(out) < 4:
			if (j - raw) % 4 == 0:
				for k in range(0, 64):
					b = va + j - raw - 4 * k; pb = struct.pack('<I', b); i = code.find(pb); us = []
					while i >= 0:	# a store of the table: mov dword [reg(+disp)], imm32
						if 0xC7 in (code[i - 2], code[i - 3], code[i - 6]): us.append(plain(where(tva + i)).split(' (')[0])
						i = code.find(pb, i + 1)
					if us:
						nm = [u for u in us if not u.startswith(('sub_', 'vfn_'))]
						out.append('slot %d of the vtable %s stores (0x%X)' % (k, ' and '.join(nm[:2]) if nm else us[0], b)); break
			j = d.find(pat, j + 1, raw + size)
	return '; '.join(out)

cmd = sys.argv[1]
if cmd == 'calls':
	a = int(sys.argv[2], 16)
	for i in range(len(code) - 5):
		if code[i] in (0xE8, 0xE9) and tva + i + 5 + struct.unpack_from('<i', code, i + 1)[0] == a:
			print('%s 0x%06X' % ('call' if code[i] == 0xE8 else 'jmp ', tva + i))
elif cmd == 'refs':
	k = struct.pack('<I', int(sys.argv[2], 16)); i = code.find(k)
	while i >= 0: print('0x%06X' % (tva + i)); i = code.find(k, i + 1)
elif cmd == 'dis':
	a = int(sys.argv[2], 16); n = int(sys.argv[3], 0) if len(sys.argv) > 3 else 64
	# the bytes alone, as a raw image: objdump on the exe itself decoded some instructions as `.byte`/`data16`
	import tempfile
	with tempfile.NamedTemporaryFile() as f:
		f.write(code[a - tva:a - tva + n]); f.flush()
		o = subprocess.run(['objdump', '-D', '-b', 'binary', '-m', 'i386', '-M', 'intel', '--adjust-vma=%#x' % a, f.name], capture_output=True, text=True).stdout
	print(o.split('<.data>:\n', 1)[-1], end='')
elif cmd == 'str':
	k = sys.argv[2].encode(); i = d.find(k)
	while i >= 0: print('0x%06X' % va_of(i)); i = d.find(k, i + 1)
elif cmd in ('op', 'who', 'site'):
	import re
	names = AG.commands()
	def tab(f, n):	# the bytes of code at f
		return code[f - tva:f - tva + n]
	def rd(a):
		for n, va, raw, size in secs:
			if va <= a < va + size: return struct.unpack_from('<I', d, raw + a - va)[0]
	known = {}	# function starts from the address tables (plugin-sdk's addr.tsv and ours)
	for t in ('addr.tsv', 'fix.tsv', 'own.tsv'):
		if not os.path.exists(AG.asi + '/addr/' + t): continue
		for l in open(AG.asi + '/addr/' + t):
			x = l.split('\t')
			if len(x) > 2 and x[0] == 'fn' and x[2].startswith('0x') and int(x[2], 16): known.setdefault(int(x[2], 16), x[1].split(' ')[0] + ('' if t == 'addr.tsv' else ' [%s]' % t))
	po = next(a for a, n in known.items() if n.split(' ')[0] == 'CRunningScript::ProcessOneCommand')	# a row of ours carries its table's name
	def ranges():	# (lo, hi, ProcessCommands function) from ProcessOneCommand's compare chain: cmp dx,imm ... call rel32
		b = tab(po, 0x200); lo = 0; out = []
		for i in range(len(b) - 6):
			if b[i:i + 3] == b'\x66\x81\xfa' or b[i:i + 3] == b'\x66\x83\xfa':
				hi = struct.unpack_from('<H', b, i + 3)[0] if b[i + 1] == 0x81 else b[i + 3]
				j = b.find(b'\xe8', i + (5 if b[i + 1] == 0x81 else 4))
				out.append((lo, hi, po + j + 5 + struct.unpack_from('<i', b, j + 1)[0])); lo = hi
		return out
	def table(f):	# a ProcessCommands function's jump table (jmp [reg*4+table]) and its lowest case (the last lea reg,[reg-n] / sub reg,n before it)
		b = tab(f, 0x800); j = re.search(rb'\xff\x24[\x85\x8d\x95\x9d\xad\xb5\xbd]', b).start(); tbl = struct.unpack_from('<I', b, j + 3)[0]
		base = 0
		for m in re.finditer(rb'\x8d([\x40-\x7f])(.)|\x8d([\x80-\xbf])(....)|\x83([\xe8-\xef])(.)|\x81([\xe8-\xef])(....)|\x2d(....)', b[:j], re.S):
			g = m.groups()
			if g[0] is not None and g[0][0] & 7 != 4: base = -struct.unpack('<b', g[1])[0]
			elif g[2] is not None and g[2][0] & 7 != 4: base = -struct.unpack('<i', g[3])[0]
			elif g[4] is not None: base = struct.unpack('<b', g[5])[0]
			elif g[6] is not None: base = struct.unpack('<i', g[7])[0]
			elif g[8] is not None: base = struct.unpack('<i', g[8])[0]
		return tbl, base
	if cmd == 'op':
		q = sys.argv[2]; op = int(q, 0) if q[0].isdigit() else names.index(q.upper().replace('COMMAND_', ''))
		f = next((f for lo, hi, f in ranges() if lo <= op < hi), None)
		if f is None: sys.exit('no dispatcher range for %d' % op)
		tbl, base = table(f)
		print('%s %d: 0x%06X (ProcessCommands 0x%06X, table 0x%06X)' % (names[op], op, rd(tbl + 4 * (op - base)), f, tbl))
		sys.exit()
	# who <addr> [span]: every call to addr and every code reference to [addr, addr+span), each with the known function it sits in
	# (the nearest function start at or below it in the address tables) and, inside a ProcessCommandsXToY, the script command whose
	# case it falls in (the case with the nearest start at or below it in that function's jump table)
	ncall = collections.Counter()	# every call target is a function start too (sub_ when no table names it), if more than one call reaches
	for i in range(len(code) - 5):	# it or it follows padding or a ret on a 16-byte boundary: random E8 bytes inside an instruction do not
		if code[i] == 0xE8:
			t = tva + i + 5 + struct.unpack_from('<i', code, i + 1)[0]
			if tva < t < tva + len(code): ncall[t] += 1
	for t, n in ncall.items():
		o = t - tva; pad = code[o - 1] in (0xCC, 0x90); ret = code[o - 1] == 0xC3 or code[o - 3] == 0xC2 and code[o - 1] == 0
		if n > 1 or pad or ret and t % 16 == 0: known.setdefault(t, 'sub_%X' % t)
	for n_, va, raw, size in secs:	# a function only a table reaches (a vtable slot): a 16-aligned code address in the data
		if n_ == '.text': continue
		for j in range(raw, raw + size - 3, 4):
			t = struct.unpack_from('<I', d, j)[0]; o = t - tva
			if t % 16 == 0 and 0 < o < len(code): known.setdefault(t, 'vfn_%X' % t)
	cases = {}
	for lo, hi, f in ranges():
		if known.get(f, 'sub_').startswith('sub_') or '[' in known[f]: known[f] = 'ProcessCommands%dTo%d' % (lo, hi - 1)
		tbl, base = table(f); cs = collections.defaultdict(list)
		for op in range(max(lo, base), hi):
			t = rd(tbl + 4 * (op - base))
			if t and f <= t < f + 0x10000 and op < len(names) and names[op]: cs[t].append(names[op])
		cases[f] = sorted(cs.items())
	starts = sorted(known)
	def where(x):
		i = bisect.bisect_right(starts, x) - 1
		if i < 0: return '?'
		f = starts[i]; s = '%s (0x%06X)+0x%X' % (known[f], f, x - f)
		if f in cases:
			c = [n for t, n in cases[f] if t <= x]
			if c: s += ' case ' + '/'.join(c[-1])
		return s
	def plain(n): return n.split(' [')[0]
	if cmd == 'site':	# site <addr>...: one line each, what the address is: a known function or global, a call (and to what) inside a known
		glob_ = {}	# function, or a place in one; a global the tables do not name: the nearest one below it and the first function reading it
		for t in ('addr.tsv', 'fix.tsv', 'own.tsv'):
			if not os.path.exists(AG.asi + '/addr/' + t): continue
			for l in open(AG.asi + '/addr/' + t):
				x = l.split('\t')
				if len(x) > 2 and x[0] == 'data' and x[2].startswith('0x') and int(x[2], 16): glob_.setdefault(int(x[2], 16), x[1])
		gs = sorted(glob_)
		for q in sys.argv[2:]:
			x = int(q, 16)
			if tva <= x < tva + len(code):
				if x in known and not known[x].startswith(('sub_', 'vfn_')): print('%s: %s' % (q, plain(known[x]))); continue
				if x in known:	# a function the address tables do not name: plugin-sdk's source by address, the vtables holding it, who calls it
					sdk = sdkname(x)
					if sdk: print('%s: %s' % (q, sdk)); continue
					cs = [tva + i for i in range(len(code) - 5) if code[i] == 0xE8 and tva + i + 5 + struct.unpack_from('<i', code, i + 1)[0] == x]
					ns = [plain(where(c)).split(' (')[0] for c in cs]
					named = [n for n, _ in collections.Counter(n for n in ns if not n.startswith(('sub_', 'vfn_'))).most_common()]	# the most frequent caller first: one far from its start may be an unnamed function after it
					vt = vtslots(x)
					pushed = [plain(where(tva + i)).split(' (')[0] for i in range(1, len(code) - 4) if code[i - 1] == 0x68 and struct.unpack_from('<I', code, i)[0] == x]
					print('%s: unnamed function%s%s%s' % (q, ', called by ' + ' and '.join(named[:3]) if named else '', ', pushed (a callback) in ' + pushed[0] if pushed else '', ', ' + vt if vt and not pushed else '')); continue
				o = x - tva; w = plain(where(x))
				if code[o] in (0xE8, 0xE9):
					t = x + 5 + struct.unpack_from('<i', code, o + 1)[0]
					print('%s: %s %s in %s' % (q, 'call to' if code[o] == 0xE8 else 'jump to', plain(known.get(t, '0x%X' % t)), w))
				else: print('%s: in %s' % (q, w))
				continue
			if x in glob_: print('%s: %s' % (q, glob_[x])); continue
			i = bisect.bisect_right(gs, x) - 1; near = '%s+0x%X' % (glob_[gs[i]], x - gs[i]) if i >= 0 and x - gs[i] < 0x100 else ''
			pat = struct.pack('<I', x); j = code.find(pat); rs = []
			while j >= 0 and len(rs) < 40: rs.append(plain(where(tva + j)).split(' (')[0]); j = code.find(pat, j + 1)
			named = [r for r in rs if not r.startswith(('sub_', 'vfn_'))]
			print('%s: data%s%s' % (q, (', used by ' + named[0] if named else ', used at ' + rs[0] if rs else ''), ' (after ' + near + ': globals are not in source order, so not necessarily part of it)' if near else ''))
		sys.exit()
	a = int(sys.argv[2], 16); span = int(sys.argv[3], 0) if len(sys.argv) > 3 else 1
	hits = []
	for i in range(len(code) - 5):
		if code[i] in (0xE8, 0xE9) and tva + i + 5 + struct.unpack_from('<i', code, i + 1)[0] == a: hits.append((tva + i, 'call' if code[i] == 0xE8 else 'jmp '))
	for k in range(span):
		pat = struct.pack('<I', a + k); i = code.find(pat)
		while i >= 0: hits.append((tva + i, 'ref%s' % ('+%d' % k if k else '')))	; i = code.find(pat, i + 1)
	for x, kind in sorted(hits): print('%s 0x%06X %s' % (kind, x, where(x)))
