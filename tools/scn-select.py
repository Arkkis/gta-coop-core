#!/usr/bin/env python3
"""core/tools/scn-select.py [--run] [--tier core|normal|mission|slow|unit ...] [--all] [--why] [--list]

Picks the scenarios a change can have broken, instead of running everything:
  - each scenario (core/tools/scenarios.sh and the game repo's tools/scenarios.sh, missions/, iiisync/) gets areas from what its text
    uses (core/tools/scn-tags.tsv, then the game repo's tools/scn-tags.tsv, override) and a tier:
    core (always run), normal, mission (story playthroughs and mission smokes), slow (soak, long fixed-data runs);
  - each source file maps to areas (core/tools/scn-files.tsv, paths relative to the game repo);
  - a scenario is picked when a file of its areas changed after its last PASS, its own text changed since that pass,
    its last verdict was not PASS, or it is core and anything changed. Never-run scenarios only with --new.
Default tiers: core and normal; add --tier mission / --tier slow for the rest. --all: every scenario of those tiers.
Tier unit (set in scn-tags.tsv only): scenarios retired to the unit tests of core/tools/nettest.sh; picked only with --tier unit.
--run runs core/tools/nettest.sh first (always: the unit tests stand in for the unit tier), then hands the pick to core/tools/asi-scn.sh -j 4.
The game is the game repo's (game.env); a first argument iii|vc must name it.
--list: every scenario with its tier and areas.

The pass record <sandbox>/scn/defhash.json (written on every run): scenario -> [sha1 of its text (12 hex digits) when it last passed,
mtime of the verdict file that pass was read from]. "Its text changed" is the hash differing from the scenario's text now. The record
is made the first time the picker sees a verdict, so a text changed before that goes unseen: the verdict file's mtime is what
"changed after its last PASS" compares the source files' mtimes with.
"""
import hashlib, json, os, re, subprocess, sys, time
from fnmatch import fnmatch

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import asi_game as AG	# the game repo (AG.root), this core (AG.core), the game and its game.env
root, core, game = AG.root, AG.core, AG.name
args = [a for a in sys.argv[1:] if a not in ("iii", "vc")]
sandbox = os.path.join(root, AG.env["SANDBOX"], "scn")

AREAS = {	# area: words in a scenario's name or body (lower case)
	"net": r"link|join|disconnect|version|lag|loss|probe|session|upnp|relink|sendlogs|wallet|event",
	"avatar": r"avatar|punch|anim|undress|walk|outfit|clothes|look",
	"shots": r"aim|fire|shot|kill|punch|driveby|rocket|grenade|flame|detonat|hit|shoot|weapon|arm\b|melee",
	"cars": r"car|veh|drive|enter|exit|seat|steal|passenger|horn|siren|bike|boat|heli|plane|\brc|tank|train|dodo|ram|garage",
	"peds": r"ped|pop|density|mirror|npc|own|cop|police|law|wanted|crowd|gang",
	"world": r"pickup|object|glass|breakable|fire|explos|boom|crane|door|weather|clock|world|obj\b",
	"script": r"cutscene|mission|script|text|blip|timer|counter|camera|fade|save|stat|phone|pager|cut\b",
	"jobs": r"taxi|vigilante|paramedic|firetruck|oddjob|rampage|import|usj|package|side|autog|buy|shop|asset",
	"ui": r"menu|pause|fkey|hud|radar|paste|key\b|frontend",
	"mods": r"mods?\b|rainbomizer|patch|cleo|base-",
}
CORE = {	# always run: one or two per area, short, passing
	"aim_guest", "aimlock_guest", "pickup_guest", "steal_from_host", "ride_guest_drives", "passenger_with_host", "car_damage",
	"driveby_guest", "cutscene", "scripted_camera", "script_misc_guest", "boat", "garage", "taxi_both", "bike_guest_rides",
	"host_warp", "blips_short_range", "cash_both_take", "rc_both", "punch_reacts", "player_lines", "avatar_id_taken",
}

def scenarios():
	"""name -> (body text, file), from every file asi-scn.sh loads"""
	files = [os.path.join(core, "tools", "scenarios.sh"), os.path.join(root, "tools", "scenarios.sh")]
	for d in ("missions", "iiisync"):
		p = os.path.join(root, "tools", d)
		if os.path.isdir(p): files += sorted(os.path.join(p, f) for f in os.listdir(p) if f.endswith(".sh"))
	out = {}
	for f in files:
		lines = open(f, errors="replace").read().split("\n")
		i = 0
		while i < len(lines):
			m = re.match(r"^scn_([a-z0-9_]+)\(\)\s*\{(.*)$", lines[i])
			if not m: i += 1; continue
			name, body = m.group(1), [lines[i]]
			if not re.search(r"\}\s*(#.*)?$", m.group(2).split("\t#")[0]):	# not a one-line function: up to its closing brace
				j = i + 1
				while j < len(lines) and not lines[j].startswith("}"):
					body.append(lines[j]); j += 1
				i = j
			text = "\n".join(body)
			out[name] = (text, f)
			i += 1
	return out

def gate(text):
	"""The games a scenario runs in, from its VCONLY/IIIONLY gate."""
	if "IIIONLY" in text: return {"iii"}
	if "VCONLY" in text: return {"vc"}
	return {"iii", "vc"}

def tier(name, text):
	"""core, slow, mission or normal, from the name and the text."""
	if name in CORE: return "core"
	if name == "soak" or name.startswith("taxi_dest_") or re.search(r"RUN[^\n]*-t (?:[3-9]\d\d|\d{4})", text): return "slow"
	if name.startswith("mission_") or name.startswith("smoke_") or "_vc_smoke" in text or "mission_run" in text: return "mission"
	return "normal"

def areas(name, text):
	"""The areas whose words appear in a scenario's name or text (world when none does)."""
	words = (name + " " + text).lower()
	got = {a for a, rx in AREAS.items() if re.search(rx, words)}
	return got or {"world"}

def overrides():
	"""name -> (tier or None, areas or None) from the two scn-tags.tsv (the game repo's after the core's, so it wins)."""
	o = {}
	for p in (os.path.join(core, "tools", "scn-tags.tsv"), os.path.join(root, "tools", "scn-tags.tsv")):
		if not os.path.exists(p): continue
		for l in open(p):
			if l.startswith("#") or not l.strip(): continue
			c = l.rstrip("\n").split("\t")
			o[c[0]] = (c[1] if len(c) > 1 and c[1] else None, set(c[2].split()) if len(c) > 2 and c[2] else None)
	return o

def filemap():
	"""The rows of core/tools/scn-files.tsv, in file order: [(path pattern, areas)]."""
	rows = []
	for l in open(os.path.join(core, "tools", "scn-files.tsv")):
		if l.startswith("#") or not l.strip(): continue
		pat, a = l.rstrip("\n").split("\t")
		rows.append((pat, set(a.split())))
	return rows

def row_game(rel, pat):
	"""Whether a row's pattern takes a file: (True, game) for a {g} pattern (game: the directory it matched as, iii or vc),
	(True, None) for a plain one, (False, None) when it does not match."""
	if "{g}" in pat:
		for g in ("iii", "vc"):
			if fnmatch(rel, pat.replace("{g}", g)): return True, g
		return False, None
	return fnmatch(rel, pat), None

def file_areas(rel, rows):
	"""(areas, game or None) of a changed file, from the FIRST row of scn-files.tsv that takes it: the order of the rows is the rule
	(a specific row must come before the glob that would also take the file); None, None when no row does."""
	for pat, a in rows:
		hit, g = row_game(rel, pat)
		if hit: return a, g
	return None, None

def sources():
	"""Relative path of every source file a change in which can break a scenario (the shared and plugin trees and the runner scripts)."""
	for d in ("core/shared", "core/src", "core/shim", "shared/" + game, game):	# relative to the game repo (core/ is the core)
		for dp, dn, fn in os.walk(os.path.join(root, d), followlinks=True):
			dn[:] = [x for x in dn if not x.startswith("build")]
			for f in fn:
				if f.endswith((".cpp", ".h", ".inc", ".tsv")): yield os.path.relpath(os.path.join(dp, f), root)
	for f in ("scn-lib.sh", "asi-scn.sh", "asi-pair.sh", "asi-run.sh"): yield "core/tools/" + f

def verdict(name):
	"""(passed, mtime of its verdict file) of a scenario's last run; (None, 0) when it never ran."""
	p = os.path.join(sandbox, name + ".out")
	if not os.path.exists(p): return None, 0
	last = open(p, errors="replace").read().strip().split("\n")[-1]
	return last.startswith("PASS"), os.path.getmtime(p)

def run_times():
	"""scenario -> wall seconds of its last run, from times.tsv (date, scenario, seconds, ...)."""
	times = {}
	tp = os.path.join(sandbox, "times.tsv")
	if os.path.exists(tp):
		for l in open(tp):
			c = l.rstrip("\n").split("\t")
			if len(c) >= 3:
				try: times[c[1]] = float(c[2])
				except ValueError: pass
	return times

def load_hashes():
	"""The pass record (defhash.json: scenario -> [sha1 of its text when it passed, mtime of that verdict file]); empty when none."""
	p = os.path.join(sandbox, "defhash.json")
	return json.load(open(p)) if os.path.exists(p) else {}

def save_hashes(hashes):
	"""Writes the pass record back, in the same format load_hashes reads."""
	json.dump(hashes, open(os.path.join(sandbox, "defhash.json"), "w"))

def note_pass(rec, h, at):
	"""The pass record of a scenario whose verdict file (mtime `at`) says PASS: [text hash, verdict mtime]. A record already made
	for this verdict or a newer one stays; else the text as it is now is taken as the text it passed with (as near as known:
	the text may have changed between the pass and the first time the picker saw it)."""
	if rec and rec[1] >= at: return rec
	return [h, at]

def load():
	"""Everything the pick depends on, read once: the scenarios, tag overrides, pass record, run times and the changed files with
	their areas (only this game's, as (file, mtime, areas))."""
	rows = filemap()
	mapped = []
	for f in sources():
		if not os.path.exists(os.path.join(root, f)): continue
		a, g = file_areas(f, rows)
		if a is not None and (g is None or g == game): mapped.append((f, os.path.getmtime(os.path.join(root, f)), a))
	return {"scn": scenarios(), "ov": overrides(), "hashes": load_hashes(), "times": run_times(), "mapped": mapped}

def why_pick(args, st, name, text, t_, a_, h):
	"""Why a scenario is picked: the reason text, or None. Notes a pass in the record (st["hashes"]) on the way."""
	ok, at = verdict(name)
	rec = st["hashes"].get(name)
	if ok:
		rec = st["hashes"][name] = note_pass(rec, h, at)
	if "--all" in args: return "all"
	if ok is None: return "never run" if "--new" in args else None
	if not ok: return "last run failed"
	if rec and rec[0] != h: return "its text changed"
	hits = [(fn, a) for fn, ft, a in st["mapped"] if ft > at and ("all" in a or (a & a_) or (t_ == "core"))]
	if hits: return "changed: " + ", ".join(sorted({fn for fn, _ in hits})[:3]) + (" ..." if len(hits) > 3 else "")
	return None

def select(args, st, tiers):
	"""(pick, why, listing) for this game: the names to run, the reason of each, and every scenario as (name, tier, areas)."""
	pick, why, listing = [], {}, []
	for name, (text, f) in sorted(st["scn"].items()):
		if game not in gate(text): continue
		t_, a_ = tier(name, text), areas(name, text)
		if name in st["ov"]: t_, a_ = st["ov"][name][0] or t_, st["ov"][name][1] or a_
		listing.append((name, t_, a_))
		if t_ not in tiers: continue
		reason = why_pick(args, st, name, text, t_, a_, hashlib.sha1(text.encode()).hexdigest()[:12])
		if reason: pick.append(name); why[name] = reason
	return pick, why, listing

def print_list(listing):
	"""--list: every scenario with its tier and areas."""
	for n, t_, a_ in listing: print(f"{n}\t{t_}\t{' '.join(sorted(a_))}")

def run(pick):
	"""--run: the unit tests, then the pick through asi-scn.sh -j 4; exits 1 when either failed."""
	st = subprocess.call([os.path.join(core, "tools", "nettest.sh")], stdout=subprocess.DEVNULL)
	print(f"nettest: {'PASS' if st == 0 else f'FAIL ({st}): run core/tools/nettest.sh'}", file=sys.stderr)
	if pick:
		env = dict(os.environ); env["ASI_GAME"] = game; env["ASI_ROOT"] = root
		st = subprocess.call([os.path.join(core, "tools", "asi-scn.sh"), "-j", "4"] + pick, env=env) or st
	sys.exit(1 if st else 0)

def main():
	"""Load, select, then list or report (or run) the pick."""
	tiers = [args[i + 1] for i, a in enumerate(args) if a == "--tier" and i + 1 < len(args)] or ["core", "normal"]
	st = load()
	pick, why, listing = select(args, st, tiers)
	save_hashes(st["hashes"])
	if "--list" in args:
		print_list(listing)
		return
	est = sum(st["times"].get(n, 45.0) for n in pick) / 4 / 60
	if "--why" in args:
		for n in pick: print(f"{n}\t{why[n]}")
	print(f"{game}: {len(pick)} of {sum(1 for x in listing if x[1] in tiers)} scenarios ({', '.join(tiers)}) to run, about {est:.0f} min at -j 4", file=sys.stderr)
	if "--run" in args: run(pick)
	elif "--why" not in args:
		print(" ".join(pick))

main()
