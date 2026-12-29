#!/usr/bin/env python3
"""style-check.py [--update-baseline] [--all] [--rule NAME] [--list-rules] [file...]

Checks the plugin sources against the rules of AGENTS.md "Coding style and good practice" that a script can see.

  no file     every source of the core and game repos (core shared/ and src/, each game repo's plugin directory and shared/<game>/)
  file...     only these (paths as you would type them; a .cpp, .h or .inc outside the source set is checked by the rules for
              core files; anything else, a tool script or a document, is named as not checked: the rules are the C++ ones)

A finding prints as  repo/path:line: rule: what  and the offending line.
Findings already listed in tools/style-baseline.tsv (what the code had when the baseline was taken) are not printed and
do not fail the run: only NEW ones do (exit 1). --all prints the old ones too. --update-baseline rewrites the baseline
from the current state: do that after a refactor slice has removed findings, never to hide new ones.

A baseline entry is (file, rule, the line's text), not a line number, so moving code does not make it new; changing a
line that carries an old finding does, which is the point: the line is being touched, so fix it.

One line can be excused where the rule is knowingly not met:  // style-ok: rule-name  (in that line's comment, with the reason).

What no script sees stays with review: whether a name is good, whether a comment says why, whether a function has one subject.
"""
import os
import re
import sys
import glob
from collections import Counter

TAB_WIDTH = 4
MAX_COLUMNS = 160
MAX_FUNCTION_LINES = 150
# a line over the limit is allowed when one log string is what makes it long: the rest of the line fits in this
LONG_LINE_REST = 120

TOOLS = os.path.dirname(os.path.realpath(__file__))
CORE = os.path.dirname(TOOLS)
PROJECTS = os.environ.get('ASI_PROJECTS') or os.path.dirname(CORE)
CORE_REPO = 'gta-coop-core'
BASELINE = os.path.join(TOOLS, 'style-baseline.tsv')

# (repo directory, glob inside it, kind); kind picks the rules: 'shared' is game-free core code, 'core' the plugin core,
# 'gameshared' a game's part of the shared files, 'game' a game's plugin directory
SOURCE_SETS = [
	('gta-coop-core', 'shared/*.cpp', 'shared'),
	('gta-coop-core', 'shared/*.h', 'shared'),
	('gta-coop-core', 'shared/*.inc', 'shared'),
	('gta-coop-core', 'src/*.cpp', 'core'),
	('gta-coop-core', 'src/*.h', 'core'),
	('gta3-coop-asi', 'shared/iii/*', 'gameshared'),
	('gtavc-coop-asi', 'shared/vc/*', 'gameshared'),
	('gta3-coop-asi', 'iii/*.cpp', 'game'),
	('gta3-coop-asi', 'iii/*.h', 'game'),
	('gta3-coop-asi', 'iii/engine/base.h', 'game'),
	('gta3-coop-asi', 'iii/engine/inline.h', 'game'),
	('gtavc-coop-asi', 'vc/*.cpp', 'game'),
	('gtavc-coop-asi', 'vc/*.h', 'game'),
	('gtavc-coop-asi', 'vc/engine/base.h', 'game'),
	('gtavc-coop-asi', 'vc/engine/inline.h', 'game'),
	('gtasa-coop-asi', 'shared/sa/*', 'gameshared'),
	('gtasa-coop-asi', 'sa/*.cpp', 'game'),
	('gtasa-coop-asi', 'sa/*.h', 'game'),
	('gtasa-coop-asi', 'sa/engine/base.h', 'game'),
	('gtasa-coop-asi', 'sa/engine/inline.h', 'game'),
]
SOURCE_SUFFIXES = ('.cpp', '.h', '.inc')

# files where the game timer must never appear: the netcode runs on NowMs()
NETCODE_FILES = ('coop_net.cpp', 'coop_transport.cpp', 'coop_channel.cpp')
# each game's header of named exe addresses: the one place they are written as numbers
ADDRESS_HEADER = 'addr.h'
# the one place a test switch may read the environment
GETENV_HOME = ('coop_types.h',)
# the engine headers, where a field's place in an object and a function's type are written: once, under a name
ENGINE_HEADERS = ('base.h', 'inline.h', 'engine_inline.h', 'engine_base.h')

RULES = {
	'long-line': 'over %d columns and not a single long log string' % MAX_COLUMNS,
	'multi-statement': 'several statements on one line',
	'indent-spaces': 'indented with spaces',
	'comment-date': 'a date in a comment (history belongs to the changelog)',
	'comment-history': 'history or a test anecdote in a comment',
	'commented-code': 'commented-out code',
	'todo': 'TODO/FIXME without a plan item',
	'getenv': 'getenv outside TestEnv',
	'function-static': 'a function static that is not a said-once log flag',
	'time-compare': 'times compared without (int32)(a - b) or the helpers',
	'game-timer': 'the game timer in netcode',
	'game-ifdef': 'a game #ifdef in a shared file',
	'engine-token': 'an engine constant in a shared file (use the COOP_* key)',
	'log-prefix': 'a log line without [COOP]',
	'bare-kind': 'a wire kind or flag as a number where an enum exists',
	'table-literal': 'a mirror table size as a literal',
	'shadow-side': 'a local named host or guest shadows the side structs',
	'unbounded-text': 'sprintf/strcpy/strcat: use snprintf with the buffer size',
	'raw-address': 'an exe address as a bare number (name it in the game\'s addr.h; a commented patch:: site may stay)',
	'field-offset': 'a field read by its number (use the engine.h member, or name it in the game\'s engine/inline.h)',
	'typed-call': 'a game function called with its type spelled out (use the engine.h method, or name it in the game\'s engine/calls.h)',
	'long-function': 'a function over %d lines' % MAX_FUNCTION_LINES,
}

RE_DATE = re.compile(r'\b20\d\d-\d\d-\d\d\b')
RE_HISTORY = re.compile(r'\bhand[- ]test|\bused to\b|\bwas a function static\b|\bthe user\'s\b|\bsoak (guest|host) crash', re.I)
RE_COMMENTED_CODE = re.compile(r'^\s*(?:[A-Za-z_][\w.:>\[\]-]*\s*=\s*)?[A-Za-z_][\w.:>-]*\(.*\);\s*$')
RE_TODO = re.compile(r'\b(TODO|FIXME|XXX)\b')
RE_GETENV = re.compile(r'\bgetenv\s*\(')
RE_FUNCTION_STATIC = re.compile(r'^\s+static\s+(?!const\b|constexpr\b|inline\b)[^()=;]*?\b(\w+)\s*(\[[^\]]*\])?\s*(=[^;]*)?;')
RE_SAID_FLAG = re.compile(r'said|once|warned|logged|told|shown|printed', re.I)
RE_TIME_COMPARE = re.compile(r'\b(?:now|NowMs\(\))\s*-\s*[\w.\[\]>-]+\s*\)?\s*[<>]')
RE_INT32_CAST = re.compile(r'\(int32\)\s*\(\s*(?:now|NowMs\(\))\s*-')
RE_GAME_TIMER = re.compile(r'\bCTimer::')
RE_GAME_IFDEF = re.compile(r'^\s*#\s*(if|ifdef|ifndef|elif)\b.*\b(GTA3|GTAVC|GTA_VC|MIAMI|LIBERTY|ASI_III|ASI_VC|COOP_GAME_III|COOP_GAME_VC)\b')
RE_ENGINE_TOKEN = re.compile(r'\b(ANIM_|WEAPONTYPE_|MI_|PED_)[A-Z0-9_]+\b')
RE_PRINTF = re.compile(r'(?<![\w.])printf\s*\(\s*"')
RE_BARE_KIND = re.compile(r'\bCutEvent\(\s*\d+\s*[,)]|\b(?:vflags|entryBits|dragDoor|occState)\s*(?:&|\|=|&=)\s*~?\d+\b')
# `flags` is also the engine's and the system's name for other things, so it counts only in the shared co-op files
RE_BARE_FLAGS = re.compile(r'(?:\.|->)flags\s*(?:&|\|=|&=)\s*~?\d+\b')
RE_TABLE_LITERAL = re.compile(r'\bfor\s*\([^;]*;[^;]*<\s*(128|64)\s*;')
RE_SHADOW_SIDE = re.compile(r'^\s+(?:const\s+)?[A-Za-z_][\w:]*(?:\s*[*&]+\s*|\s+)(host|guest)\s*(=|;|,)')
RE_UNBOUNDED_TEXT = re.compile(r'(?<![\w.])(sprintf|strcpy|strcat)\s*\(')
# the exes' code and data, 0x400000 up to San Andreas's last globals below 0xD00000; 0x7FFFFF is a bit mask, no address
RE_RAW_ADDRESS = re.compile(r'\b0x(?!(?:00)?7FFFFF\b)(?:00)?[4-9A-C][0-9A-F]{5}\b', re.I)
RE_PATCH_SITE = re.compile(r'\bpatch::(Hook|Call|CallAt|Jump|Pointer|Retake)\s*\(')
# AsiAt<T>(object, <an offset with a number in it>)
RE_ASI_AT = re.compile(r'\b(?:AsiAt|MMf)<')
RE_NUMBER = re.compile(r'(?<![\w.])(?:0x[0-9A-Fa-f]+|\d+)\b(?!\.)')
# (char *)object + 0x10, (uint8 *)object + i*0x34, ((uint8 *)object)[0x5F]: an object walked in bytes
RE_BYTE_POINTER = re.compile(r'\((?:const\s+)?(?:char|int8|uint8|uint8_t|unsigned char|BYTE)\s*\*\)\s*(?:\((?:[^()]|\([^()]*\))*\)|[\w:]+(?:(?:->|\.)\w+|\[[^\]]*\])*)')
RE_BYTE_STEP = re.compile(r'\s*\+\s*(?:\w+\s*\*\s*)?(?:0x[0-9A-Fa-f]+|\d+)\b|\)\s*\[\s*(?:0x[0-9A-Fa-f]+|\d+)\s*\]')
# ((ret (__thiscall *)(args))FN_X)(...), ((SomeFn)FN_X)(...), AsiFn<...>(FN_X)(...): not a hook's original, which is kept, nor a call through a pointer
EXE_PLACE = r'(?:A3\s*\(\s*|EXE_AT\s*\(\s*|\(\s*)?(?:FN_\w+|ADDR_\w+|SITE_\w+|0x[0-9A-Fa-f]{6,8}\b)[^;()]*\)*'
RE_TYPED_CALL = re.compile(r'\((?:\w+|[^;=]*\(\s*(?:__\w+\s*)?\*\s*\)\s*\([^;=]*\))\)\s*' + EXE_PLACE + r'\)\s*\(')
RE_ASI_FN_CALL = re.compile(r'\bAsiFn<.*>\s*\(\s*' + EXE_PLACE + r'\s*\(')
# a wrapper on one line in a file that does not take the engine headers: static T Name(args) { [return ]((type)FN_X)(args); }
RE_CALL_WRAPPER = re.compile(r'^static\s[^{}]*\)\s*\{\s*(?:return\s+)?\(\([^{};]*;\s*\}\s*$')
RE_EXCUSED = re.compile(r'style-ok:\s*([\w-]+(?:\s*,\s*[\w-]+)*)')
RE_FUNCTION_NAME = re.compile(r'^([A-Za-z_~][\w:~]*)\s*\(')
NOT_A_FUNCTION = ('if', 'for', 'while', 'switch', 'static_assert', 'return', 'else')


def second_argument(code, start):
	"""The second argument of the call whose '(' is the first one after start, '' when it has none on this line."""
	depth, args = 0, ['']
	for c in code[code.find('(', start):]:
		if c in '([':
			depth += 1
			if depth == 1:
				continue
		elif c in ')]':
			depth -= 1
			if depth == 0:
				break
		if c == ',' and depth == 1:
			args.append('')
		else:
			args[-1] += c
	return args[1] if len(args) > 1 else ''


def reads_field_by_number(code, in_bytes):
	"""Whether the line reaches into an object by a number; in_bytes: a byte pointer with a number added counts too."""
	if any(RE_NUMBER.search(second_argument(code, m.end())) for m in RE_ASI_AT.finditer(code)):
		return True
	return in_bytes and any(RE_BYTE_STEP.match(code, m.end()) for m in RE_BYTE_POINTER.finditer(code))


class Line:
	"""One source line split into what the compiler sees and what a reader sees."""
	def __init__(self, text, code, comment, strings):
		self.text = text			# the line as written
		self.code = code			# comments removed, each string literal replaced by ""
		self.comment = comment		# the text of its comments
		self.strings = strings		# the string literals' contents


def split_lines(source):
	"""Splits a file into Line objects, following block comments and strings across the line."""
	lines = []
	in_block = False
	for text in source.split('\n'):
		code, comment, strings = [], [], []
		i, n = 0, len(text)
		while i < n:
			if in_block:
				end = text.find('*/', i)
				if end < 0:
					comment.append(text[i:])
					i = n
				else:
					comment.append(text[i:end])
					i = end + 2
					in_block = False
				continue
			c = text[i]
			if text.startswith('//', i):
				comment.append(text[i + 2:])
				break
			if text.startswith('/*', i):
				in_block = True
				i += 2
				continue
			if c == '"':
				j = i + 1
				while j < n and text[j] != '"':
					j += 2 if text[j] == '\\' else 1
				strings.append(text[i + 1:j])
				code.append('""')
				i = j + 1
				continue
			if c == "'":
				j = i + 1
				while j < n and text[j] != "'":
					j += 2 if text[j] == '\\' else 1
				code.append("' '")
				i = j + 1
				continue
			code.append(c)
			i += 1
		lines.append(Line(text, ''.join(code), ' '.join(comment), strings))
	return lines


def columns(text):
	width = 0
	for c in text:
		width = (width // TAB_WIDTH + 1) * TAB_WIDTH if c == '\t' else width + 1
	return width


def statements_on_line(code):
	"""Counts the ';' that end a statement: those outside parentheses (a for(;;) header has none)."""
	depth = 0
	count = 0
	for c in code:
		if c == '(':
			depth += 1
		elif c == ')':
			depth -= 1
		elif c == ';' and depth <= 0:
			count += 1
	return count


def function_spans(lines):
	"""(name, first line index, line count) of every function written in the file's layout: the name at column 0,
	the body's braces at column 0."""
	spans = []
	i, n = 0, len(lines)
	while i < n:
		m = RE_FUNCTION_NAME.match(lines[i].text)
		if m and m.group(1) not in NOT_A_FUNCTION and not lines[i].code.rstrip().endswith(';'):
			open_at = next((j for j in range(i, min(i + 6, n)) if lines[j].text.startswith('{')), None)
			if open_at is not None:
				close_at = next((j for j in range(open_at + 1, n) if lines[j].text.startswith('}')), None)
				if close_at is not None:
					spans.append((m.group(1), i, close_at - i + 1))
					i = close_at
		i += 1
	return spans


def check_file(path, kind):
	"""Returns [(line number, rule, the line's text)] for one file."""
	name = os.path.basename(path)
	with open(path, errors='replace') as f:
		lines = split_lines(f.read())
	found = []
	is_test = name.startswith('cooptest')
	game_free = kind in ('shared', 'core')

	def add(index, rule):
		excused = RE_EXCUSED.search(lines[index].comment)
		if excused and rule in re.split(r'\s*,\s*', excused.group(1)):
			return
		found.append((index + 1, rule, lines[index].text.strip()))

	for i, line in enumerate(lines):
		code = line.code
		stripped = code.strip()

		if columns(line.text) > MAX_COLUMNS:
			longest = max((len(s) for s in line.strings), default=0)
			if columns(line.text) - longest > LONG_LINE_REST:
				add(i, 'long-line')
		if line.text.startswith(' ') and not line.text.lstrip().startswith('*'):
			add(i, 'indent-spaces')
		if stripped and not stripped.startswith('#') and not stripped.startswith('for'):
			limit = 2 if re.match(r'(case\b.*:|default\s*:)', stripped) else 1
			if statements_on_line(code) > limit:
				add(i, 'multi-statement')

		if line.comment:
			if RE_DATE.search(line.comment):
				add(i, 'comment-date')
			if not is_test and RE_HISTORY.search(line.comment):
				add(i, 'comment-history')
			if not stripped and RE_COMMENTED_CODE.match(line.comment):
				add(i, 'commented-code')
			if RE_TODO.search(line.comment):
				add(i, 'todo')

		if not stripped:
			continue
		# the test files are compiled only with COOP_TESTHOOKS, so a plain getenv there is already gone from the release build
		if RE_GETENV.search(code) and name not in GETENV_HOME and not is_test:
			add(i, 'getenv')
		m = RE_FUNCTION_STATIC.match(code)
		if m and not is_test and not RE_SAID_FLAG.search(m.group(1)):
			add(i, 'function-static')
		if RE_TIME_COMPARE.search(code) and not RE_INT32_CAST.search(code):
			add(i, 'time-compare')
		if name in NETCODE_FILES and RE_GAME_TIMER.search(code):
			add(i, 'game-timer')
		if game_free and RE_GAME_IFDEF.match(code):
			add(i, 'game-ifdef')
		if kind == 'shared':
			tokens = [t.group(0) for t in RE_ENGINE_TOKEN.finditer(code) if t.group(0) != 'PED_SKIN']
			if tokens:
				add(i, 'engine-token')
			if RE_TABLE_LITERAL.search(code):
				add(i, 'table-literal')
		printf_at = RE_PRINTF.search(code)
		if printf_at and not is_test:
			# the format string is the literal the call opens with: count the literals before it on the line
			first = line.strings[code[:printf_at.end() - 1].count('""')]
			if not first.startswith('[COOP]') and not first.startswith('%s') and first.strip('\\n '):
				add(i, 'log-prefix')
		if RE_BARE_KIND.search(code) or (kind == 'shared' and RE_BARE_FLAGS.search(code)):
			add(i, 'bare-kind')
		if RE_SHADOW_SIDE.match(code) and not stripped.startswith(('return', 'extern')):
			add(i, 'shadow-side')
		if RE_UNBOUNDED_TEXT.search(code):
			add(i, 'unbounded-text')
		if kind in ('game', 'gameshared') and name != ADDRESS_HEADER and RE_RAW_ADDRESS.search(code) and not stripped.startswith('#define'):
			# a patch site written once, in its patch:: call, with a comment naming the function and the instruction, is named by that comment
			above = lines[i - 1] if i else None
			commented = bool(line.comment.strip()) or (above is not None and not above.code.strip() and bool(above.comment.strip()))
			if not (RE_PATCH_SITE.search(code) and commented):
				add(i, 'raw-address')

		if name not in ENGINE_HEADERS and not stripped.startswith('#define'):
			# the shared files' byte pointers walk packets, not the exe's objects
			if reads_field_by_number(code, kind in ('game', 'gameshared')):
				add(i, 'field-offset')
			if (RE_TYPED_CALL.search(code) or RE_ASI_FN_CALL.search(code)) and not RE_CALL_WRAPPER.match(code):
				add(i, 'typed-call')

	for function, first, length in function_spans(lines):
		if length > MAX_FUNCTION_LINES and not is_test:
			excused = RE_EXCUSED.search(lines[first].comment)
			if not (excused and 'long-function' in excused.group(1)):
				found.append((first + 1, 'long-function', '%s()' % function))
	return found


def repo_dirs():
	"""{repo name: its directory}. The repos lie side by side; a clone of one game repo has the core inside it, as core/, and may have
	any directory name, so it is known by the plugin directory it holds."""
	dirs = {repo: os.path.join(PROJECTS, repo) for repo, _, _ in SOURCE_SETS}
	dirs[CORE_REPO] = CORE
	if os.path.basename(CORE) == 'core':
		for repo, pattern, kind in SOURCE_SETS:
			if kind == 'game' and os.path.isdir(os.path.join(PROJECTS, pattern.split('/')[0])):
				dirs[repo] = PROJECTS
	return dirs


REPO_DIRS = repo_dirs()


def source_files():
	"""{absolute path: kind} of every checked source."""
	files = {}
	for repo, pattern, kind in SOURCE_SETS:
		for path in glob.glob(os.path.join(REPO_DIRS[repo], pattern)):
			if path.endswith(SOURCE_SUFFIXES):
				files[os.path.realpath(path)] = kind
	return files


def short(path):
	"""repo/path, the same wherever the repo lies: the baseline is keyed by it."""
	# the longest directory first: core/ lies inside its game repo's
	for repo, home in sorted(REPO_DIRS.items(), key=lambda item: -len(os.path.realpath(item[1]))):
		inside = os.path.relpath(path, os.path.realpath(home))
		if not inside.startswith('..'):
			return os.path.join(repo, inside)
	return os.path.relpath(path, PROJECTS)


def read_baseline():
	known = Counter()
	if os.path.exists(BASELINE):
		with open(BASELINE, errors='replace') as f:
			for row in f:
				parts = row.rstrip('\n').split('\t', 3)
				if len(parts) == 4 and not row.startswith('#'):
					known[(parts[1], parts[2], parts[3])] = int(parts[0])
	return known


def write_baseline(findings):
	counts = Counter((short(path), rule, text) for path, _, rule, text in findings)
	with open(BASELINE, 'w') as f:
		f.write('# generated by tools/style-check.py --update-baseline: findings the code had then (count, file, rule, line text)\n')
		for (path, rule, text), count in sorted(counts.items()):
			f.write('%d\t%s\t%s\t%s\n' % (count, path, rule, text))
	return counts


def main(argv):
	options = [a for a in argv if a.startswith('--')]
	names = [a for a in argv if not a.startswith('--')]
	only_rule = None
	if '--rule' in options:
		only_rule = names.pop(0)
		if only_rule not in RULES:
			sys.exit('no rule %s (see --list-rules)' % only_rule)
	if '--help' in options or '-h' in argv:
		print(__doc__)
		return 0
	if '--list-rules' in options:
		for rule, what in RULES.items():
			print('%-17s %s' % (rule, what))
		return 0

	all_files = source_files()
	if names:
		files = {}
		for given in names:
			path = os.path.realpath(given)
			if not os.path.isfile(path):
				sys.exit('no file %s' % given)
			if path in all_files or path.endswith(SOURCE_SUFFIXES):
				files[path] = all_files.get(path, 'core')
			else:
				print('style-check: %s is not a plugin source: not checked' % short(path))
	else:
		files = all_files

	findings = []
	for path in sorted(files):
		for number, rule, text in check_file(path, files[path]):
			if only_rule is None or rule == only_rule:
				findings.append((path, number, rule, text))

	if '--update-baseline' in options:
		if names or only_rule:
			sys.exit('--update-baseline takes the whole source set: no files, no --rule')
		counts = write_baseline(findings)
		per_rule = Counter()
		for (_, rule, _), count in counts.items():
			per_rule[rule] += count
		print('baseline written: %d findings in %d files' % (sum(counts.values()), len({k[0] for k in counts})))
		for rule, count in per_rule.most_common():
			print('  %5d  %s' % (count, rule))
		return 0

	allowance = read_baseline()
	new, old = [], []
	for path, number, rule, text in findings:
		key = (short(path), rule, text)
		if allowance[key] > 0:
			allowance[key] -= 1
			old.append((path, number, rule, text))
		else:
			new.append((path, number, rule, text))

	shown = new + old if '--all' in options else new
	for path, number, rule, text in sorted(shown):
		mark = '' if (path, number, rule, text) in new or '--all' not in options else ' (in baseline)'
		print('%s:%d: %s: %s%s' % (short(path), number, rule, RULES[rule], mark))
		print('\t' + text[:200])
	checked = '%d file%s' % (len(files), '' if len(files) == 1 else 's')
	if new:
		print('style-check: %d NEW finding%s in %s (%d old ones in the baseline)' % (len(new), '' if len(new) == 1 else 's', checked, len(old)))
		return 1
	print('style-check: no new findings in %s (%d old ones in the baseline)' % (checked, len(old)))
	return 0


if __name__ == '__main__':
	sys.exit(main(sys.argv[1:]))
