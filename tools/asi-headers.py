#!/usr/bin/env python3
# asi-headers.py [iii|vc] [-v] -- writes <game>/engine/engine.h: the engine as the shared co-op files use it, laid out and addressed as
# the original exe has it. Its sources, and nothing else:
#   - plugin-sdk (zlib licence, DK22Pac and the GTA community; AG.SDK in asi_game.py): class sizes, field offsets and types, method
#     and function signatures, enum values, read from its headers with libclang. Its licence asks that an altered version be marked as
#     one: engine.h says it is generated from plugin-sdk and altered (only the used parts, our names beside plugin-sdk's).
#   - <game>/engine/engine.tsv, the contract, by hand: every engine name the shared files use and where plugin-sdk has it; a row with
#     `-` is our own definition (an offset, a size, a value, a declaration), checked against the exe.
#   - <game>/addr/*.tsv: the exe's addresses (addr.tsv: plugin-sdk's, by asi-addr.py; fix.tsv and own.tsv: ours, each row with its
#     evidence in the last column: a plugin-sdk line or name it checks, or what the exe shows).
#   - the exe: a thunk whose argument bytes are not its function's `ret N` is refused.
# The build does not run it: engine.h is committed. Run it after editing engine.tsv (needs plugin-sdk). -v names every todo.
#
# engine.tsv rows (tab-separated; a line starting with # is a comment):
#   class   <ours>          <sdk class>|-                         [size hex]  [base]   [copy]        size and base: our own class
#   field   <Class>::<ours> <sdk field path>|-|side               [type]      [offset: 0xNN, a bit field 0xNN.bit:width]  [note]
#   method  <Class>::<ours> sdk:<name>(<sdk argument types>)|-    [declaration]  thunk|call|inline.h|none  [note]
#   static  <Class>::<ours> sdk|-                                 [type]      thunk|none  [note]
#   func    <ours>          sdk:<name>(<sdk argument types>)|-    [declaration]  thunk|inline.h|none  [note]
#   global  <ours>          sdk|-                                 [type]      thunk|none  [note]
#   enum    <ours>          <sdk enum>|-                          [underlying type]
#   const   <ours>          sdk|<sdk name>|<sdk enum>::<sdk name>|-   [value]    (a constant of the enum row above it)
#   typedef <ours>          -                                     <type>
# A field's or static's type column overrides plugin-sdk's (a field's size stays plugin-sdk's: asserted), where the shared files read
# it otherwise (signed where plugin-sdk says unsigned, an integer where it has an enum). thunk: call the exe's function (through the
# vtable where a table gives the slot); call: its address, never the vtable; inline.h: our
# own body there; none: declared only (missing.cpp or a game file defines it). A name that differs from plugin-sdk's is emitted beside it.
import os, re, sys, glob, collections, tempfile, subprocess, struct
import clang.cindex as ci
import asi_game as AG

K = ci.CursorKind; T = ci.TypeKind
RECS = (K.CLASS_DECL, K.STRUCT_DECL, K.UNION_DECL)
OWN_SIDE = {('tMessage', 'm_nCoopFor'): 'AsiMessageFor', ('tMessage', 'm_pText'): 'AsiMessageText', ('tMessage', 'm_pString'): 'AsiMessageString', ('CPlayerPed', 'm_pWanted'): 'AsiPlayerWanted', ('CPlayerPed', 'm_pArrestingCop'): 'AsiPlayerArrestingCop',
	('CPickup', 'm_vecPos'): 'AsiPickupPos', ('CPickup', 'm_bRemoved'): 'AsiPickupRemoved', ('CFire', 'm_bIsOngoing'): 'AsiFireOngoing',
	('CObject', 'm_objectMatrix'): 'AsiObjectPlacement', ('CObject', 'm_fUprootLimit'): 'AsiUprootLimit'}	# tMessage: the exe moves a message between slots (the queue shifts), so its owner goes by its text; CPlayerPed (SA): the wanted record hangs off the ped's player data

class Skip(Exception):	# a type that cannot be written in our names (an unnamed struct): the row is skipped and listed
	pass

# ---- plugin-sdk, parsed

class Sdk:
	"""What plugin-sdk declares: classes, enums, functions and globals by name, and the parsed unit that owns their cursors."""
	def __init__(self):
		self.tu = None
		self.srec = {}; self.senum = {}; self.sfunc = collections.defaultdict(list); self.sglob = {}

def insdk(c, sdkroot):	# a declaration from plugin-sdk's own headers (not the system's, not its meta files)
	return c.location.file is not None and os.path.realpath(c.location.file.name).startswith(sdkroot) and '/meta/' not in c.location.file.name

def walk_sdk(c, sdk, sdkroot, prefix=''):	# fills sdk with the classes, enums, functions and globals under cursor c
	for ch in c.get_children():
		if ch.kind in (K.NAMESPACE, K.LINKAGE_SPEC, K.UNEXPOSED_DECL):
			if ch.kind == K.NAMESPACE and ch.spelling in ('plugin', 'std', 'injector'): continue
			walk_sdk(ch, sdk, sdkroot, prefix); continue
		if not insdk(ch, sdkroot): continue
		if ch.kind in RECS and ch.is_definition() and ch.spelling and not ch.is_anonymous():
			sdk.srec[prefix + ch.spelling] = ch; walk_sdk(ch, sdk, sdkroot, prefix + ch.spelling + '::')
		elif ch.kind == K.ENUM_DECL and ch.is_definition() and ch.spelling and not ch.is_anonymous(): sdk.senum[prefix + ch.spelling] = ch
		elif ch.kind == K.ENUM_DECL and ch.is_definition(): sdk.senum['<anon:%s:%d>' % (os.path.basename(ch.location.file.name), ch.location.line)] = ch	# an unnamed enum: by its place
		elif ch.kind == K.FUNCTION_DECL and not prefix: sdk.sfunc[ch.spelling].append(ch)
		elif ch.kind == K.VAR_DECL and not prefix: sdk.sglob[ch.spelling] = ch

def parse_sdk(sdk_root, game_dir, define):
	"""Parses all of plugin-sdk's headers for one game (game_dir under sdk_root, `define` its game switch) with libclang."""
	res = os.popen('clang -print-resource-dir').read().strip()
	msvc = os.environ.get('MSVC_ROOT', '/opt/msvc')	# the same lookup asi-build.sh and asi-try.sh make in shell (they sort with sort -V)
	v = sorted(os.listdir(msvc + '/vc/tools/msvc'))[-1]; k = sorted(os.listdir(msvc + '/kits/10/include'))[-1]
	sysinc = ['-isystem', msvc + '/vc/tools/msvc/' + v + '/include'] + sum((['-isystem', msvc + '/kits/10/include/' + k + '/' + d] for d in ('ucrt', 'um', 'shared')), [])
	gd = game_dir
	if not os.path.isdir(gd): sys.exit('asi-headers.py: no plugin-sdk at %s (SDK in tools/asi_game.py)' % gd)
	tmp = tempfile.NamedTemporaryFile('w', suffix='.cpp', delete=False)
	tmp.write(''.join('#include "%s"\n' % os.path.basename(h) for h in sorted(glob.glob(gd + '/*.h')))); tmp.close()
	tu = ci.Index.create().parse(tmp.name, args=['--target=i686-pc-windows-msvc', '-fms-extensions', '-fms-compatibility', '-fsyntax-only', '-resource-dir', res, '-ferror-limit=0', '-w'] + sysinc
		+ ['-I' + gd, '-I' + gd + '/rw', '-I' + sdk_root + '/shared', '-I' + sdk_root + '/shared/game', '-I' + os.path.dirname(gd), '-I' + sdk_root + '/shared/dxsdk', '-D' + define, '-DPLUGIN_SGV_10EN', '-DRW', '-D_USE_MATH_DEFINES', '-std=c++23'])
	os.unlink(tmp.name)
	sdk = Sdk(); sdk.tu = tu
	walk_sdk(tu.cursor, sdk, os.path.realpath(sdk_root))
	return sdk

def norm(s): return re.sub(r'\b(const|struct|class|enum|unsigned|signed|volatile)\b|\s', '', s)

# ---- plugin-sdk, read: its types, offsets and bases

def ncanon(t): return re.sub(r'\s+', '', re.sub(r'\b(struct|class|enum|const|volatile)\b', '', t.get_canonical().spelling))
def sbase(c):	# the base class; plugin-sdk writes some as a first member marked `//!< isbase:true` (CCivilianPed's `CPed ped`)
	for b in c.get_children():
		if b.kind == K.CXX_BASE_SPECIFIER: d = b.type.get_canonical().get_declaration(); return d.get_definition() or d
		if b.kind == K.FIELD_DECL:
			if 'isbase:true' in (b.raw_comment or ''): d = b.type.get_canonical().get_declaration(); return d.get_definition() or d
			return None
def spoly(c):
	while c is not None:
		if any(m.kind in (K.CXX_METHOD, K.DESTRUCTOR) and m.is_virtual_method() for m in c.get_children()): return True
		c = sbase(c)
	return False
def boffset(c):	# where c's base starts in c: MSVC puts a first vtable pointer before a base that has none
	b = sbase(c)
	return 32 if b is not None and spoly(c) and not spoly(b) else 0
def sfield(c, path):	# (bit offset in c, field cursor) of a dotted path; a base's fields are found through it
	off = 0; f = None
	for part in path.split('.'):
		cur = c; boff = 0; f = None
		while cur is not None:
			o = cur.type.get_offset(part)
			if o >= 0:
				f = next((x for x in cur.walk_preorder() if x.kind == K.FIELD_DECL and x.spelling == part), None)
				off += boff + o; break
			boff += boffset(cur); cur = sbase(cur)
		if f is None: return None, None
		c = f.type.get_canonical().get_declaration()
	return off, f

# ---- address tables

class Addrs:
	"""The exe's addresses: fn (function name -> rows), data (global name -> row), sdk_named (address -> names plugin-sdk gives it)."""
	def __init__(self):
		self.fn = collections.defaultdict(list); self.data = {}; self.sdk_named = collections.defaultdict(set)

def own_source(f, p, sdk_named, sdk_root):	# own.tsv's and fix.tsv's last column says where the address comes from; a plugin-sdk citation must hold ('; note' may follow it)
	src = p[6] if len(p) > 6 else ''
	if re.match(r'exe: \S', src): return
	m = re.match(r'sdk=(\S+)(;.*)?$', src)
	if m:
		if m.group(1) not in sdk_named.get(p[2], ()): sys.exit('%s: %s: plugin-sdk has no %s at %s in addr.tsv' % (f, p[1], m.group(1), p[2]))
		return
	m = re.match(r'sdk (\S+):(\d+)(;.*)?$', src)
	if not m: sys.exit('%s: %s: the source must be `exe: <evidence>`, `sdk=<addr.tsv name>` or `sdk <file>:<line>`' % (f, p[1]))
	line = open(sdk_root + '/' + m.group(1), errors='replace').read().split('\n')[int(m.group(2)) - 1]
	if int(p[2], 16) not in [int(x, 16) for x in re.findall(r'0x[0-9A-Fa-f]+', line)]: sys.exit('%s: %s: %s does not hold %s' % (f, p[1], src, p[2]))

def read_addr_tables(tab, sdk_root):
	"""Reads addr.tsv, fix.tsv and own.tsv from the directory `tab`; a later table's row replaces the earlier ones of its name."""
	a = Addrs(); fixed = set()
	for f in ('addr.tsv', 'fix.tsv', 'own.tsv'):	# addr.tsv: plugin-sdk's; fix.tsv and own.tsv: ours, each row replacing the others' rows of its name, with its source
		if not os.path.exists(tab + f): continue
		for l in open(tab + f).read().split('\n')[1:]:
			p = l.split('\t')
			if len(p) < 3 or (p[2] in ('', '0x0') and not (len(p) > 5 and p[5])): continue	# no address, unless a vtable slot
			name, _, sig = p[1].partition(' ')
			if f == 'addr.tsv': a.sdk_named[p[2]].add(p[1])
			if f != 'addr.tsv': own_source(f, p, a.sdk_named, sdk_root)
			if f != 'addr.tsv' and name not in fixed: fixed.add(name); a.fn.pop(name, None); a.data.pop(name, None)
			if p[2] == '0': continue
			while len(p) < 6: p.append('')
			if p[0] == 'fn': a.fn[name].append((sig, p[2], p[3], p[4], p[5], f))
			else: a.data.setdefault(name, p[2:5] + [f])
	return a

# ---- the contract

class Contract:
	"""engine.tsv, read: the classes, fields, methods, statics, functions, globals, enums and typedefs the shared files use."""
	def __init__(self):
		self.classes = collections.OrderedDict(); self.fields = collections.defaultdict(list); self.methods = collections.defaultdict(list); self.statics = collections.defaultdict(list)
		self.funcs = []; self.globs = []; self.enums = collections.OrderedDict(); self.typedefs = []

def read_contract(path):
	"""Reads engine.tsv (one row per line, tab-separated, see the top of this file)."""
	c = Contract(); cur_enum = None
	for l in open(path).read().split('\n'):
		if not l.strip() or l.startswith('#'): continue
		p = (l.split('\t') + [''] * 6)[:6]
		kind, name = p[0], p[1]
		if kind == 'class': c.classes[name] = dict(sdk=None if p[2] in ('-', '') else p[2], size=int(p[3], 16) if p[3] else None, base=p[4], flags=p[5])
		elif kind in ('field', 'method', 'static'):
			cn, _, m = name.rpartition('::')
			dict(field=c.fields, method=c.methods, static=c.statics)[kind][cn].append(dict(name=m, src=p[2], ty=p[3], extra=p[4], note=p[5]))
		elif kind == 'func': c.funcs.append(dict(name=name, src=p[2], ty=p[3], extra=p[4]))
		elif kind == 'global': c.globs.append(dict(name=name, src=p[2], ty=p[3], extra=p[4]))
		elif kind == 'enum': cur_enum = name; c.enums[name] = dict(sdk=None if p[2] in ('-', '') else p[2], under=p[3], consts=[])
		elif kind == 'const': c.enums[cur_enum]['consts'].append(dict(name=name, src=p[2], val=p[3]))
		elif kind == 'typedef': c.typedefs.append((name, p[3]))
		else: sys.exit('engine.tsv: unknown row ' + l)
	return c

class HandText:
	"""What the hand-written headers (base.h, inline.h and the core's engine_base.h / engine_inline.h) already define."""
	def __init__(self, out, shared):
		basetext = open(out + '/base.h').read() + open(shared + '/engine_base.h').read()	# with what base.h includes of the core's
		self.handtext = basetext + (open(out + '/inline.h').read() if os.path.exists(out + '/inline.h') else '') + open(shared + '/engine_inline.h').read()
		self.hand = set(re.findall(r'^\s*(?:template\s*<.*>\s*)?(?:struct|class|union) (\w+)\s*[:{]', basetext, re.M)) | set(re.findall(r'\btypedef [^;]*?(\w+)(?:\[\w*\])*;', basetext))
		self.members = {m.group(1): m.group(2) for m in re.finditer(r'#define ASI_MEMBERS_(\w+)((?:.*\\\n)*.*)', self.handtext)}	# class -> the text base.h puts in it

# ---- the exe: arguments a function pops

class ExeImage:
	"""The original exe, read lazily: the bytes of its code section, to tell how many bytes of arguments a function pops."""
	def __init__(self, path):
		self.path = path; self.text = None

	def popped(self, a):	# bytes of arguments the exe's function at `a` takes off the stack (its first `ret N`); None: not found
		if self.text is None:
			d = open(self.path, 'rb').read(); pe = struct.unpack_from('<I', d, 0x3c)[0]
			nsec = struct.unpack_from('<H', d, pe + 6)[0]; opt = struct.unpack_from('<H', d, pe + 20)[0]; self.text = (0, b'')
			for i in range(nsec):
				h = pe + 24 + opt + i * 40
				if d[h:h + 8].rstrip(b'\0') == b'.text':
					vsize, va, rsize, raw = struct.unpack_from('<IIII', d, h + 8); self.text = (0x400000 + va, d[raw:raw + rsize])
		tva, code = self.text
		if not tva <= a < tva + len(code): return None	# 0 (a vtable call) or a vtable slot's address
		with tempfile.NamedTemporaryFile() as f:
			f.write(code[a - tva:a - tva + 0x3000]); f.flush()
			try: o = subprocess.run(['objdump', '-D', '-b', 'binary', '-m', 'i386', '-M', 'intel', '--adjust-vma=%#x' % a, f.name], capture_output=True, text=True).stdout
			except OSError: return None
		m = re.search(r'\tret\s*(0x[0-9a-f]+)?\s*$', o, re.M)
		return (int(m.group(1), 16) if m.group(1) else 0) if m else None

# ---- declarations: small helpers that need no state; a parameter list is [(text with its name, type text, name, default)]

def eparent(en): return en.rpartition('::')[0]
def A3(a): return 'A3(%s, %s, %s)' % tuple(x or '0' for x in a[:3])
def decl_ret(ret, x): return ret + (' ' if not ret.endswith(('*', '&')) else '') + x
def sdk_callable(cands, key):	# key: name(<sdk argument types, canonical>)
	nm, _, args = key.partition('(')
	for m in cands:
		if m.spelling == nm and ','.join(ncanon(a.type) for a in m.get_arguments()) + ')' == args: return m
def hand_decl(text):	# our declaration '[static ]RET NAME(TYPES[ = default])[ const]'; parameters take names a0, a1, ...
	m = re.match(r'\s*(static\s+)?(.*?)\s*(~?\w+|operator\s*\S+)\s*\((.*)\)\s*(const)?\s*$', text)
	ps = []
	for i, x in enumerate(x.strip() for x in re.split(r',(?![^()]*\))', m.group(4)) if x.strip() and x.strip() != 'void'):
		t, _, dflt = x.partition('='); t = t.strip(); n = 'a%d' % i
		full = re.sub(r'\(\s*([*&])\s*\)', r'(\1%s)' % n, t, 1) if re.search(r'\(\s*[*&]\s*\)', t) else (re.sub(r'(\[\d*\])$', ' %s\\1' % n, t) if t.endswith(']') else t + ' ' + n)
		ps.append((full, t, n, dflt.strip()))
	return dict(static=bool(m.group(1)), ret=m.group(2), name=m.group(3), ps=ps, const=bool(m.group(5)))
def ptext(ps, dflt=True): return ', '.join(p[0] + (' = ' + p[3] if dflt and p[3] else '') for p in ps)

class Output:
	"""The generated text, by section, in the order engine.h has them."""
	def __init__(self):
		self.fwd = []; self.etext = []; self.ealiases = []; self.rectext = []; self.aliases = []
		self.asserts = []; self.thunks = []; self.free = []; self.defines = []

class Emitter:
	"""Writes plugin-sdk's declarations in our names from the contract, the address tables and the exe. It holds everything the
	text comes out of (the parsed sdk, the tables, the contract) and what it collects on the way (thunks, layout checks, todo)."""
	def __init__(self, sdk, addrs, contract, handtext, exe):
		self.srec = sdk.srec; self.senum = sdk.senum; self.sfunc = sdk.sfunc; self.sglob = sdk.sglob
		self.fn = addrs.fn; self.data = addrs.data
		self.classes = contract.classes; self.fields = contract.fields; self.methods = contract.methods; self.statics = contract.statics
		self.funcs = contract.funcs; self.globs = contract.globs; self.enums = contract.enums; self.typedefs = contract.typedefs
		self.hand = handtext.hand; self.members = handtext.members; self.handtext = handtext.handtext
		self.exe = exe
		self.todo = collections.defaultdict(set)	# what could not be written, by reason (printed after the summary)
		self.used_tables = collections.Counter()	# which address table each thunk's address came from
		self.need_rec = set(); self.need_fwd = set(); self.need_enum = set()
		self.thunks = []; self.asserts = []; self.defines = []; self.arrays = []	# arrays: (name, bytes), checked against the next global the tables know
		self.rectext = []; self.aliases = []; self.ealiases = []; self.allconsts = set()
		self.done = {}	# class name -> its struct text (also while it is being made: a loop is cut)
		self.sdk2ours = {}
		for n, c in self.classes.items():
			if c['sdk']: self.sdk2ours.setdefault(c['sdk'], n)
		self.esdk2ours = {}
		for n, e in self.enums.items():
			if e['sdk'] and not n.split('::')[-1].startswith('<'): self.esdk2ours.setdefault(e['sdk'], n)

	def in_members(self, short, name):	# base.h's ASI_MEMBERS_<class> already declares this member
		return short in self.members and re.search(r'\b%s\b' % re.escape(name), self.members[short])

	def use(self, table, name, addr):	# counts a thunk's address by the table it came from
		self.used_tables[table] += 1

	def hand_type(self, ty):	# our type text: 'T (&)[N]' or 'T &' (a static's reference) is T[N] or T; a class it holds by value is laid out first
		ty = re.sub(r'\s*\(&\)\s*(\[\d+\])$', r'\1', ty.strip()); ty = re.sub(r'\s*&$', '', ty)
		for w in re.findall(r'\b[A-Za-z_]\w*\b', ty):
			if w in self.hand or w in self.enums: continue
			if not re.search(r'[*&]', ty) and w in self.classes: self.emit_rec(w)
			elif re.match(r'[A-Zc][A-Za-z0-9_]*$', w) and w not in ('CVector', 'char', 'const') and not re.match(r'[A-Z0-9_]+$', w): self.need_fwd.add(w)	# a class named through a pointer: declared
		return ty

	def byhand_args(self, name, n):	# inline.h's own body of that name with n arguments
		for ps in re.findall(r'^(?:inline|static)\b[^;{=\n]*?(?<![\w:])' + re.escape(name) + r'\s*\(([^()]*)\)', self.handtext, re.M):
			if len([x for x in ps.split(',') if x.strip() not in ('', 'void')]) == n: return True
		return False

	def leaf(self, t, byval):
		"""Our name for the plugin-sdk type t (a class by value is laid out first, by pointer only declared); Skip for an unnamed one."""
		d = t.get_declaration()
		if d.kind == K.TYPEDEF_DECL and d.spelling in self.hand: return d.spelling
		c = t.get_canonical()
		if c.kind == T.RECORD:
			n = re.sub(r'\b(struct|class|union|const|volatile)\b', '', c.spelling).strip()
			if '(unnamed' in n or '(anonymous' in n: raise Skip()
			if '<' in n:	# a template: base.h's pool
				for i in range(c.get_num_template_arguments()):
					a = c.get_template_argument_type(i)
					if a.kind != T.INVALID: self.leaf(a, False)
				return re.sub(r'\b(\w+)\b', lambda m: self.sdk2ours.get(m.group(1), m.group(1)), n)
			n = self.sdk2ours.get(n, n)
			if n.endswith('Tag') and n[:-3] in self.hand: n = n[:-3]	# RenderWare's struct tags (RwMatrixTag): base.h has the type by its typedef name
			if n in self.hand: return n
			(self.need_rec if byval else self.need_fwd).add(n)
			if byval and '::' not in n and (n in self.classes or n in self.srec):	# laid out before the class holding it
				if n not in self.classes: self.classes[n] = dict(sdk=n, size=None, base='', flags=''); self.todo['class by value only (size and no fields)'].add(n)
				self.emit_rec(n)
			return n
		if c.kind == T.ENUM:
			n = re.sub(r'\b(enum|const|volatile)\b', '', c.spelling).strip()
			if '(unnamed' in n or '(anonymous' in n: return {1: 'uint8', 2: 'uint16', 4: 'int'}[c.get_size()]
			n2 = self.esdk2ours.get(n, n)
			if n2 == n: self.need_enum.add(n)
			return n2
		s = re.sub(r'\b(const|volatile)\b', '', c.spelling).strip()
		return {'wchar_t': 'wchar'}.get(s, s)
	def decl(self, t, name, byval=True):
		"""A C declaration of `name` with plugin-sdk type t, written in our type names."""
		d = t.get_declaration()
		if d.kind == K.TYPEDEF_DECL and d.spelling in self.hand: return (('const ' if t.is_const_qualified() else '') + d.spelling + ' ' + name).rstrip()
		c = t.get_canonical(); k = c.kind
		if k == T.CONSTANTARRAY: return self.decl(t.get_array_element_type() if t.kind == T.CONSTANTARRAY else c.get_array_element_type(), '%s[%d]' % (name, c.get_array_size()), byval)
		if k == T.INCOMPLETEARRAY: return self.decl(c.get_array_element_type(), name + '[]', byval)
		if k in (T.POINTER, T.LVALUEREFERENCE, T.RVALUEREFERENCE):
			tt = t if t.kind == k else c
			p = tt.get_pointee(); s = {T.POINTER: '*', T.LVALUEREFERENCE: '&', T.RVALUEREFERENCE: '&&'}[k] + ('const ' if tt.is_const_qualified() and k == T.POINTER else '')
			pc = p.get_canonical()
			if pc.kind == T.FUNCTIONPROTO:
				return self.decl(pc.get_result(), '(%s%s)(%s%s)' % (s, name, ', '.join(self.decl(a, '', False) for a in pc.argument_types()), ', ...' if pc.is_function_variadic() else ''), False)
			if pc.kind in (T.CONSTANTARRAY, T.INCOMPLETEARRAY): return self.decl(p, '(%s%s)' % (s, name), False)
			return self.decl(p, s + name, False)
		return (('const ' if t.is_const_qualified() or c.is_const_qualified() else '') + self.leaf(t, byval) + ' ' + name).rstrip()


	def address(self, names, argtypes):	# (1.0, 1.1, steam, vt, table) of the first name a table has, an overload told apart by its argument types
		mine = [norm(a) for a in argtypes]
		for name in names:
			rs = self.fn.get(name)
			if not rs: continue
			if len(rs) == 1:
				ps = re.search(r'\(([^()]*)\)$', rs[0][0])
				if ps and len([x for x in ps.group(1).split(',') if norm(x) not in ('', 'void')]) != len(mine): continue
				return rs[0][1:]
			best = []
			for r in rs:
				ps = re.search(r'\(([^()]*)\)$', r[0]); ps = [norm(x) for x in ps.group(1).split(',') if norm(x) not in ('', 'void')] if ps else []
				if len(ps) == len(mine): best.append((sum(a == b for a, b in zip(ps, mine)), r))
			best.sort(key=lambda b: -b[0])
			if len(best) == 1 or (len(best) > 1 and best[0][0] > best[1][0]): return best[0][1][1:]
			self.todo['overload not told apart'].add(name)
		return None

	def sdk_params(self, m):
		"""The parameter list of the plugin-sdk method or function m: [(text with its name, type text, name, default)]."""
		ps = []
		for i, a in enumerate(m.get_arguments()):
			n = a.spelling or 'a%d' % i
			toks = [x.spelling for x in a.get_tokens()]
			ps.append((self.decl(a.type, n, False), self.decl(a.type, '', False), n, ' '.join(toks[toks.index('=') + 1:]) if '=' in toks else ''))
		return ps

	def vt_of(self, sdkc, mname):	# an override's vtable slot as a base class's row has it
		b = sbase(sdkc) if sdkc is not None else None
		while b is not None:
			for r in self.fn.get(b.spelling + '::' + mname, []):
				if r[4]: return r[4]
			b = sbase(b)
		return ''


	def emit_method(self, cname, sdkc, r, body):
		"""One method row: its declaration into body, and its thunk (when the row asks for one and a table has the address) into self.thunks."""
		full = cname + '::' + r['name']; defn = r['extra']; short = cname.split('::')[-1]
		try:
			if r['src'].startswith('sdk:'):
				m = sdk_callable([x for x in sdkc.get_children() if x.kind in (K.CXX_METHOD, K.CONSTRUCTOR, K.CONVERSION_FUNCTION)], r['src'][4:]) if sdkc is not None else None
				if m is None: self.todo['method row plugin-sdk does not have'].add(full + ' ' + r['src']); return
				ctor = m.kind == K.CONSTRUCTOR; static = m.is_static_method(); const = m.is_const_method(); virt = m.is_virtual_method()
				ps = self.sdk_params(m); ret = '' if ctor else self.decl(m.result_type, '', False); variadic = m.type.is_function_variadic()
				nbytes = sum(4 if a.type.get_canonical().kind in (T.LVALUEREFERENCE, T.RVALUEREFERENCE, T.POINTER) else max(4, (a.type.get_canonical().get_size() + 3) & ~3) for a in m.get_arguments()) \
					+ (4 if not ctor and m.result_type.get_canonical().kind == T.RECORD else 0)	# a class comes back through a hidden pointer
				names = [cname + '::' + ('ctor' if ctor else r['name'])] + ([cname + '::' + short] if ctor else [])	# plugin-sdk's rows name a constructor Class::Class
				if sdkc.spelling != short or m.spelling != r['name']: names.append(sdkc.spelling + '::' + ('ctor' if ctor else m.spelling))
			else:
				h = hand_decl(r['ty']); ctor = h['name'] == short; static = h['static']; const = h['const']; virt = False
				ps = h['ps']; ret = h['ret']; variadic = any(p[1] == '...' for p in ps); nbytes = None
				names = [cname + '::' + ('ctor' if ctor else r['name'])] + ([cname + '::' + short] if ctor else [])
		except Skip: self.todo['method with an unnamed type'].add(full); return
		name = short if ctor else r['name']; cv = ' const' if const else ''
		dt = ', '.join(p[1] + (' = ' + p[3] if p[3] else '') for p in ps)	# the declaration: types only, the return type trailing (the names are the thunk's)
		if not self.in_members(short, name): body.append(('static ' if static else '') + (('%s(%s)%s' % (name, dt, cv)) if ctor else 'auto %s(%s)%s -> %s' % (name, dt, cv, ret)) + ';')
		if defn not in ('thunk', 'call'): return	# call: the address itself, never through the vtable
		types = [p[1] for p in ps]
		a = self.address(names, types)
		if a and self.byhand_args(full, len(ps)): return	# inline.h's own body wins (cMusicManager::GetTrackStartPos guards the exe's divide)
		if not a and not static:	# an override no table lists: the slot its base class's row gives
			slot = self.vt_of(sdkc, r['name'])
			if slot: a = ('0x0', '', '', slot, 'base vt')
		if not a: self.todo['method without an address'].add(full); return
		self.use(a[4], full, a[0])
		if static and a[0] not in ('0', '0x0') and self.exe.popped(int(a[0], 16)): self.todo["static method whose exe function pops arguments (no thunk)"].add(full); return
		if not static and not variadic and nbytes is not None and a[0] not in ('0', '0x0'):
			got = self.exe.popped(int(a[0], 16))
			if got is not None and got != nbytes: self.todo["method whose arguments are not the exe's (no thunk)"].add('%s %d/%d' % (full, nbytes, got)); return
		if variadic: self.todo['variadic'].add(full); return
		rt = (lambda x: 'void ' + x) if ctor else (lambda x: decl_ret(ret, x))
		an = ', '.join(p[2] for p in ps); pt = ', '.join(types)
		if static: call = 'AsiFn<%s>(%s)(%s)' % (rt('(__cdecl *)(%s)' % pt), A3(a), an)
		else:
			where = A3(a)
			slot = '' if defn == 'call' else a[3] or (self.vt_of(sdkc, r['name']) if virt else '')	# a vtable slot in the tables: called through the object's vtable (plugin-sdk declares few virtuals as such)
			if slot: where = '(uintptr_t)vtbl[%s]' % slot
			elif virt: self.todo['virtual method without a vtable slot (called directly)'].add(full)
			call = '(this->*AsiFn<%s>(%s))(%s)' % (rt('(%s::*)(%s)%s' % (cname, pt, cv)), where, an)
		head = ('%s::%s(%s)%s' % (cname, name, ptext(ps, False), cv)) if ctor else decl_ret(ret, '%s::%s(%s)%s' % (cname, name, ptext(ps, False), cv))
		self.thunks.append('inline %s { %s%s; }' % (head, '' if ctor else 'return ', call))

	def emit_rec(self, cname):
		"""The struct text of class cname (and, first, its base, what it holds by value and what it declares inside); cached in self.done."""
		if cname in self.done: return self.done[cname]
		c = self.classes.get(cname) or dict(sdk=cname if cname in self.srec else None, size=None, base='', flags='')
		self.done[cname] = ''
		sdkc = self.srec.get(c['sdk']) if c['sdk'] else None
		short = cname.split('::')[-1]
		size = c['size'] if c['size'] is not None else sdkc.type.get_size() if sdkc is not None else None
		if size is None: self.todo['class without a size'].add(cname); return ''
		bname = ''; bsize = 0; poly = False
		if c['base'] == '-': pass	# none, whatever plugin-sdk derives it from
		elif sdkc is not None and not c['base']:
			b = sbase(sdkc); poly = spoly(sdkc)
			if b is not None:
				bn = self.sdk2ours.get(b.spelling, b.spelling); self.emit_rec(bn); bname = bn; bsize = b.type.get_size()
				if poly and not spoly(b): bname = 'AsiVptr, ' + bname; bsize += 4	# MSVC: the first virtual's vtable pointer before a plain base (VC's CEntity)
		elif c['base']:
			bname = c['base']; self.emit_rec(bname)
			bc = self.classes.get(bname, {}); bsize = bc.get('size') or self.srec[bc.get('sdk') or bname].type.get_size()
		body = []
		for n2 in list(self.classes):	# classes declared inside this one
			if n2.rpartition('::')[0] == cname:
				t = self.emit_rec(n2)
				if t: body.append(t.replace('\n', '\n\t'))
		for en in list(self.enums):
			if eparent(en) == cname: body.append(self.enum_text(en))
		un = ['char _size[0x%X];' % (size - bsize)] if size > bsize else []
		if poly and sdkc is not None and (sbase(sdkc) is None or spoly(sbase(sdkc)) is False and not bname.startswith('AsiVptr')): un.append('void **vtbl;')
		ours_names = {f['name'] for f in self.fields[cname]} | {m['name'] for m in self.methods[cname]}
		emitted = set()
		for f in self.fields[cname]:
			fname = f['name']
			if f['src'] == 'calc':	# computed: the game's engine/inline.h writes Asi_<name>() const and Asi_set_<name>(v) const
				ty = f['ty']
				body.append('%s Asi_%s() const;' % (ty, fname))
				body.append('%s Asi_set_%s(%s const &) const;' % (ty, fname, ty))
				body.append('__declspec(property(get = Asi_%s, put = Asi_set_%s)) %s %s;' % (fname, fname, ty, fname))
				continue
			if f['src'] == 'side':	# kept beside the object, by its address: `field` reads as a call
				ty = f['ty']; isarr = re.search(r'\[\d+\]$', ty)
				acc = (lambda n: '%s (&%s() const)%s' % (ty[:isarr.start()], n, isarr.group())) if isarr else (lambda n: '%s &%s() const' % (ty, n))
				body.append(acc('Asi_' + fname) + ';')
				own = OWN_SIDE.get((short, fname))
				if own: self.thunks.append('%s &%s(const void *);' % (ty, own)); self.thunks.append('inline %s { return %s(this); }' % (acc('%s::Asi_%s' % (cname, fname)), own))
				else: self.thunks.append('inline %s { return AsiSide<%s, %d>(this); }' % (acc('%s::Asi_%s' % (cname, fname)), ty, len(self.thunks)))
				# an MSVC property, not a macro: a macro of the name broke every other class's (and the core's) member of that name
				if isarr: body.append('__declspec(property(get = Asi_%s)) %s (&%s)%s;' % (fname, ty[:isarr.start()], fname, isarr.group()))
				else:
					body.append('%s Asi_set_%s(%s const &) const;' % (ty, fname, ty))	# the value back, for a = b = c
					self.thunks.append('inline %s %s::Asi_set_%s(%s const &v) const { return Asi_%s() = v; }' % (ty, cname, fname, ty, fname))
					body.append('__declspec(property(get = Asi_%s, put = Asi_set_%s)) %s %s;' % (fname, fname, ty, fname))
				continue
			sdktype = None; tsize = None; sdkname = None
			if f['src'] == '-':	# ours, from the exe: type and offset
				mo = re.match(r'0x([0-9A-Fa-f]+)(?:\.(\d+):(\d+))?$', f['extra'])
				if not mo: self.todo['own field without an offset'].add(cname + '::' + fname); continue
				o = int(mo.group(1), 16) * 8 + (int(mo.group(2)) if mo.group(2) else 0); bitw = int(mo.group(3)) if mo.group(3) else 0
			else:
				if sdkc is None: self.todo['field of a class plugin-sdk does not have'].add(cname + '::' + fname); continue
				o, sf = sfield(sdkc, f['src'])
				if sf is None: self.todo['field path plugin-sdk does not have'].add(cname + '::' + fname + ' ' + f['src']); continue
				bitw = sf.get_bitfield_width() if sf.is_bitfield() else 0
				sdktype = sf.type; tsize = sf.type.get_canonical().get_size()
				if '.' not in f['src']: sdkname = f['src']
			if o // 8 < bsize: self.todo['field inside the base class'].add('%s::%s %d<%d' % (cname, fname, o // 8, bsize)); continue
			tytext = self.hand_type(f['ty']) if f['ty'] else None
			names = [fname] + ([sdkname] if sdkname and sdkname != fname and sdkname not in ours_names and sdkname not in emitted else [])
			for nm in names:
				emitted.add(nm)
				try:
					if bitw:
						ty = tytext or self.decl(sdktype, '', True)
						ts = sdktype.get_canonical().get_size() if sdktype is not None and not tytext else {'uint8': 1, 'int8': 1, 'bool': 1, 'char': 1, 'unsigned char': 1, 'uint16': 2, 'int16': 2, 'unsigned short': 2, 'short': 2}.get(ty, 4)
						us = o // 8 // ts * ts; bit = o - us * 8
						s = ('%s : %d; ' % (ty, bit) if bit else '') + '%s %s : %d;' % (ty, nm, bitw); oo = us
					else:
						if tytext: s = (re.sub(r'(\[\d+\])$', ' %s\\1' % nm, tytext, count=1) if re.search(r'\[\d+\]$', tytext) else '%s %s' % (tytext, nm)) + ';'
						else: s = self.decl(sdktype, nm) + ';'
						oo = o // 8
						self.asserts.append('static_assert(offsetof(%s, %s) == 0x%X, "%s::%s");' % (cname, nm, oo, cname, nm))
						if tsize and tytext: self.asserts.append('static_assert(sizeof(((%s *)0)->%s) == %d, "%s::%s: plugin-sdk\'s size");' % (cname, nm, tsize, cname, nm))
				except Skip:
					if nm != fname: continue	# plugin-sdk's name beside ours: only where its type can be written
					s = 'char %s[%d];' % (nm, tsize); oo = o // 8; self.todo['field of an unnamed type (bytes)'].add(cname + '::' + nm)
				pad = oo - bsize
				un.append('struct { char _p%d[0x%X]; %s };' % (len(un), pad, s) if pad else 'struct { %s };' % s)
		if short in self.members: body.append('ASI_MEMBERS_' + short)
		if un: body.append('union {\n\t\t' + '\n\t\t'.join(un) + '\n\t};')
		for s in self.statics[cname]:
			sname = s['name']
			try:
				if re.match(r'^(\[\d+\])+$', s['ty']):	# plugin-sdk's element type (it declares the first element's address), this many
					sv = next((x for x in sdkc.get_children() if x.kind == K.VAR_DECL and x.spelling == sname), None) if sdkc is not None else None
					if sv is None or sv.type.get_canonical().kind != T.POINTER: self.todo['static: [N] needs plugin-sdk\'s T *'].add(cname + '::' + sname); continue
					el = sv.type.get_canonical().get_pointee(); dims = s['ty']; isarr = True
					tx = (lambda n, el=el, dims=dims: self.decl(el, n + dims, False))
					self.arrays.append((cname + '::' + sname, el.get_canonical().get_size() * eval('*'.join(re.findall(r'\d+', s['ty'])))))
				elif s['ty']:
					ty = self.hand_type(s['ty']); isarr = re.search(r'\[\d+\]$', ty)
					tx = (lambda n, ty=ty, isarr=isarr: ty[:isarr.start()] + ' ' + n + isarr.group()) if isarr else (lambda n, ty=ty: decl_ret(ty, n))
					if s['src'] == 'sdk' and not (sdkc is not None and any(x.kind == K.VAR_DECL and x.spelling == sname for x in sdkc.get_children())): self.todo['static row plugin-sdk does not have'].add(cname + '::' + sname)
				else:
					sv = next((x for x in sdkc.get_children() if x.kind == K.VAR_DECL and x.spelling == sname), None) if sdkc is not None else None
					if sv is None: self.todo['static row plugin-sdk does not have'].add(cname + '::' + sname); continue
					t = sv.type
					if t.get_canonical().kind != T.LVALUEREFERENCE: self.todo['static plugin-sdk declares as an address (its type needed in engine.tsv)'].add(cname + '::' + sname); continue
					t = t.get_canonical().get_pointee()
					tx = lambda n, t=t: self.decl(t, n, False); isarr = t.get_canonical().kind in (T.CONSTANTARRAY, T.INCOMPLETEARRAY)
				if not self.in_members(short, sname): body.append('static %s;' % tx(('(&%s)' if isarr else '&%s') % sname))
				if s['extra'] == 'none': continue
				a = next((self.data[n] for n in [cname + '::' + sname] + ([c['sdk'] + '::' + sname] if c['sdk'] and c['sdk'] != cname else []) if n in self.data), None)
				if a: self.use(a[3], cname + '::' + sname, a[0]); self.thunks.append('inline %s = *(%s)%s;' % (tx(('(&%s::%s)' if isarr else '&%s::%s') % (cname, sname)), tx('(*)' if isarr else '*'), A3(a)))
				else: self.todo['static without an address'].add(cname + '::' + sname)
			except Skip: self.todo['static of an unnamed type'].add(cname + '::' + sname)
		for m in self.methods[cname]: self.emit_method(cname, sdkc, m, body)
		if short == 'CMatrix':	# the engine's own copy: the 16 floats only; its RenderWare matrix link stays its own (a whole-byte copy cut a car off its frame, hand test 2026-12-01)
			body += ['CMatrix(const CMatrix &o) { memcpy((void *)this, &o, 0x40); memset((char *)this + 0x40, 0, 8); }', 'CMatrix &operator=(const CMatrix &o) { memcpy((void *)this, &o, 0x40); return *this; }']
		elif 'copy' in c['flags']:	# the bytes (a union member with a constructor deletes the compiler's copy)
			body += ['%s(const %s &o) { memcpy((void *)this, &o, sizeof(*this)); }' % (short, short), '%s &operator=(const %s &o) { memcpy((void *)this, &o, sizeof(*this)); return *this; }' % (short, short)]
		if not any(re.match(re.escape(short) + r'\(\)', l) for l in body): body.append('%s() {}' % short)	# a member with a constructor would delete the implicit one
		self.asserts.append('static_assert(sizeof(%s) == 0x%X, "%s");' % (cname, size, cname))
		text = 'struct %s%s {\n\t%s\n};' % (short, ' : ' + bname if bname else '', '\n\t'.join(body))
		self.done[cname] = text
		if '::' not in cname:
			self.rectext.append(text)
			if c['sdk'] and c['sdk'] != cname and self.sdk2ours.get(c['sdk']) == cname: self.aliases.append('typedef %s %s;' % (cname, c['sdk']))
		return text


	def enum_text(self, en):
		"""The enum text of the contract row en, its constants valued from plugin-sdk (or by hand)."""
		e = self.enums[en]; se = self.senum.get(e['sdk']) if e['sdk'] else None
		sv = {x.spelling: x.enum_value for x in se.get_children() if x.kind == K.ENUM_CONSTANT_DECL} if se is not None else {}
		under = e['under'] or (se.enum_type.get_canonical().spelling if se is not None else 'int')
		cs = []
		for c in e['consts']:
			src = c['src']; sname = None
			if src == 'sdk': sname = c['name']; val = sv.get(sname)
			elif src == '-': val = int(c['val'])
			elif '::' in src:	# a constant of another plugin-sdk enum: its value
				oe, _, on = src.rpartition('::'); oc = self.senum.get(oe)
				val = next((x.enum_value for x in oc.get_children() if x.kind == K.ENUM_CONSTANT_DECL and x.spelling == on), None) if oc is not None else None
			else: sname = src; val = sv.get(src)
			if val is None: self.todo['constant plugin-sdk does not have'].add(c['name'] + ' ' + src); continue
			if any(re.search(r'\b%s\b' % re.escape(c['name']), t) for t in self.members.values()): continue	# base.h's members define it
			for n in ([sname] if sname and sname != c['name'] else []) + [c['name']]:
				if n in self.allconsts: continue
				self.allconsts.add(n); cs.append((val, n))
		short = en.split('::')[-1]; name = '' if short.startswith('<') else short
		if name and e['sdk'] and e['sdk'] != name and self.esdk2ours.get(e['sdk']) == en and '::' not in e['sdk']: self.ealiases.append('typedef %s %s;' % (name, e['sdk']))
		return 'enum %s%s{ %s };' % (name + ' ' if name else '', ': %s ' % under if name else '', ', '.join('%s = %d' % (n, v) for v, n in cs))

	def emit_all(self):
		"""Emits every enum, class, global and function of the contract; returns the Output."""
		etext = [self.enum_text(en) for en in self.enums if not eparent(en)]
		for cn in list(self.classes): self.emit_rec(cn)
		free = []
		for f in self.globs:
			try:
				if re.match(r'^(\[\d+\])+$', f['ty']):	# plugin-sdk's element type, this many
					g = self.sglob.get(f['name'])
					if g is None or g.type.get_canonical().kind != T.POINTER: self.todo['global: [N] needs plugin-sdk\'s T *'].add(f['name']); continue
					el = g.type.get_canonical().get_pointee(); dims = f['ty']; isarr = True
					tx = (lambda n, el=el, dims=dims: self.decl(el, n + dims, False))
					self.arrays.append((f['name'], el.get_canonical().get_size() * eval('*'.join(re.findall(r'\d+', f['ty'])))))
				elif f['ty']:
					ty = self.hand_type(f['ty']); isarr = re.search(r'\[\d+\]$', ty)
					tx = (lambda n, ty=ty, isarr=isarr: ty[:isarr.start()] + ' ' + n + isarr.group()) if isarr else (lambda n, ty=ty: decl_ret(ty, n))
				else:
					g = self.sglob.get(f['name'])
					if g is None: self.todo['global plugin-sdk does not have'].add(f['name']); continue
					t = g.type
					if t.get_canonical().kind != T.LVALUEREFERENCE: self.todo['global plugin-sdk declares as an address (its type needed in engine.tsv)'].add(f['name']); continue
					t = t.get_canonical().get_pointee()
					tx = lambda n, t=t: self.decl(t, n, False); isarr = t.get_canonical().kind in (T.CONSTANTARRAY, T.INCOMPLETEARRAY)
				a = self.data.get(f['name'])
				if a and f['extra'] != 'none': self.use(a[3], f['name'], a[0]); free.append('inline %s = *(%s)%s;' % (tx(('(&%s)' if isarr else '&%s') % f['name']), tx('(*)' if isarr else '*'), A3(a)))
				else:
					free.append('extern %s;' % tx(f['name']))
					if f['extra'] != 'none': self.todo['global without an address'].add(f['name'])
			except Skip: self.todo['global of an unnamed type'].add(f['name'])
		for f in self.funcs:
			try:
				if f['src'].startswith('sdk:'):
					m = sdk_callable(self.sfunc.get(f['src'][4:].split('(')[0], []), f['src'][4:])
					if m is None: self.todo['function plugin-sdk does not have'].add(f['name'] + ' ' + f['src']); continue
					ps = self.sdk_params(m); ret = self.decl(m.result_type, '', False)
				else:
					h = hand_decl(f['ty']); ps = h['ps']; ret = h['ret']
			except Skip: self.todo['function with an unnamed type'].add(f['name']); continue
			proto = decl_ret(ret, '%s(%s);' % (f['name'], ptext(ps)))
			if f['extra'] != 'thunk': free.append(proto); continue
			a = self.address([f['name']], [p[1] for p in ps])
			if not a: free.append(proto); self.todo['function without an address'].add(f['name']); continue
			if a[0] not in ('0', '0x0') and self.exe.popped(int(a[0], 16)): free.append(proto); self.todo['function whose exe address pops arguments (no thunk)'].add(f['name']); continue
			self.use(a[4], f['name'], a[0])
			free.append('inline %s { return AsiFn<%s>(%s)(%s); }' % (decl_ret(ret, '%s(%s)' % (f['name'], ptext(ps))), decl_ret(ret, '(__cdecl *)(%s)' % ', '.join(p[1] for p in ps)), A3(a), ', '.join(p[2] for p in ps)))

		n = -1
		while n != len(self.need_rec):	# a class only named by value (a field's type): plugin-sdk's size, no fields
			n = len(self.need_rec)
			for r in sorted(self.need_rec):
				if r not in self.classes and r not in self.hand and r in self.srec: self.classes[r] = dict(sdk=r, size=None, base='', flags=''); self.todo['class by value only (size and no fields)'].add(r); self.emit_rec(r)
		fwd = ['struct %s;' % r for r in sorted(set(self.classes) | self.need_fwd) if '::' not in r and r not in self.hand and '<' not in r]
		for e in sorted(self.need_enum):	# a plugin-sdk enum a declaration names and the contract does not: its size only
			if e in self.esdk2ours or e in self.enums: continue
			se = self.senum.get(e)
			if se is None or '::' in e: self.todo['enum by its name only'].add(e); continue
			etext.append('enum %s : %s {};' % (e, se.enum_type.get_canonical().spelling))
		self.aliases += ['typedef %s %s;' % (t, n2) for n2, t in self.typedefs]
		starts = sorted(int(v[0], 16) for v in self.data.values() if v[0] not in ('', '0'))
		for nm, size in self.arrays:	# an array as long as the contract says must end before the next global the address tables know
			a = self.data.get(nm)
			if not a: continue
			a0 = int(a[0], 16); nxt = next((x for x in starts if x > a0), None)
			if nxt is not None and a0 + size > nxt: self.todo['array runs into the next global (check its length)'].add('%s 0x%X+0x%X > 0x%X' % (nm, a0, size, nxt))

		o = Output()
		o.fwd = fwd; o.etext = etext; o.ealiases = self.ealiases; o.rectext = self.rectext; o.aliases = self.aliases
		o.asserts = self.asserts; o.thunks = self.thunks; o.free = free; o.defines = self.defines
		return o

# ---- the file and the report

def write(path, game_name, exe_name, sdk_root, o):
	"""Writes engine.h to `path`: the licence header, then the sections of Output o in order."""
	with open(path, 'w') as f:
		f.write(('// Written by tools/asi-headers.py from plugin-sdk (zlib licence, https://github.com/DK22Pac/plugin-sdk; altered: only what the\n'
			'// shared co-op files use, their names beside plugin-sdk\'s) and %s/engine/engine.tsv (our own rows, checked against the exe).\n'
			'// Do not edit. Laid out and addressed as the original %s.\n//\n// This is an altered version of plugin-sdk\'s game headers. plugin-sdk\'s licence:\n') % (game_name, exe_name)
			+ ''.join('// ' + l + '\n' if l else '//\n' for l in open(sdk_root + '/LICENSE').read().strip().split('\n')) + '#pragma once\n#include "base.h"\n\n')
		f.write('\n'.join(o.fwd) + '\n\n' + '\n'.join(o.etext) + '\n' + '\n'.join(o.ealiases) + '\n\n' + '\n\n'.join(o.rectext) + '\n\n' + '\n'.join(o.aliases) + '\n\n'
			+ '\n'.join(o.asserts) + '\n\n' + '\n'.join(o.thunks) + '\n\n' + '\n'.join(o.free) + '\n\n' + '\n'.join(o.defines) + '\n\n#include "inline.h"\n')

def report(game_name, o, used_tables, todo, verbose):
	"""Prints the summary line, then each reason something was left out (with the names when verbose)."""
	print('%d classes, %d enums, %d thunks, %d layout checks -> %s/engine/engine.h; addresses by table: %s' % (len(o.rectext), len(o.etext),
		len([t for t in o.thunks if t.startswith('inline')]) + sum(1 for f in o.free if f.startswith('inline')), len(o.asserts), game_name, dict(used_tables)))
	for k2 in sorted(todo, key=lambda k2: -len(todo[k2])):
		if todo[k2]: print('%4d %s%s' % (len(todo[k2]), k2, ': ' + ' '.join(sorted(todo[k2])) if verbose else ''))

def main():
	verbose = '-v' in sys.argv
	out = AG.asi + '/engine'; tab = AG.asi + '/addr/'
	sdk = parse_sdk(AG.SDK, AG.sdkgame, AG.G['define'])
	addrs = read_addr_tables(tab, AG.SDK)
	contract = read_contract(out + '/engine.tsv')
	handtext = HandText(out, AG.shared)
	emitter = Emitter(sdk, addrs, contract, handtext, ExeImage(AG.exe))
	o = emitter.emit_all()
	write(out + '/engine.h', AG.name, os.path.basename(AG.exe), AG.SDK, o)
	report(AG.name, o, emitter.used_tables, emitter.todo, verbose)

if __name__ == '__main__':
	main()
