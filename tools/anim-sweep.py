#!/usr/bin/env python3
"""Pairs the animations one side's ped played with what its copy on the other side showed (COOP_ANIMWATCH=1 on both sides).
usage: anim-sweep.py host.log guest.log [who] [--names AnimationId.h]
who: npc (the host's ped, shown on the guest), hostplayer (the host's player, its avatar on the guest), guestplayer (the guest's
player, its avatar on the host); default all three. Each source interval (anim at blend >= 0.3) must show on the copy within
START_MS of its start and end within END_MS of its end. Copy intervals with no source interval are "alien": the copy's own engine
played them. Prints one line per problem and a summary; exit 1 if any anim failed."""
import re, sys, os, collections

START_MS, END_MS, MIN_MS = 700, 1200, 120	# a source interval shorter than MIN_MS may never reach the copy (packets at 10-30 Hz)

args = [a for a in sys.argv[1:] if not a.startswith('--')]
names = {}
# Anim names for the report come from plugin-sdk's eAnimations.h (the standard anim group: id n of the man group is anim id n); `--names <header>` names another
# header of `NAME = n,` lines. Ids it does not list print as numbers.
hdr = None
if '--names' in sys.argv:
    hdr = sys.argv[sys.argv.index('--names') + 1]
    args = [a for a in args if a != hdr]
else:
    try:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import asi_game as AG
        hdr = AG.sdkgame + '/eAnimations.h'
    except Exception: hdr = None
if hdr and os.path.exists(hdr):
    ingroup = False
    for l in open(hdr, errors='replace'):
        if re.match(r'\s*enum\s+e?man\w*', l, re.I): ingroup = True
        elif l.startswith('};'): ingroup = False
        m = re.match(r'\s*(ANIM_[A-Z0-9_]+)\s*=\s*(\d+)\s*,?', l)
        if m and ingroup: names[int(m.group(2))] = m.group(1)
hostlog, guestlog = args[0], args[1]
whos = args[2:] or ['npc', 'hostplayer', 'guestplayer']
src_side = {'npc': 'host', 'hostplayer': 'host', 'guestplayer': 'guest'}

pat = re.compile(r'\[COOP\] animwatch (host|guest) (\w+) (-?\d+) (on|off) (\d+) at wall (\d+)')
iv = collections.defaultdict(list)	# (side, who, id, anim) -> [[start, end]]
openat = {}
last = 0
for path in (hostlog, guestlog):
    for l in open(path, errors='replace'):
        m = pat.search(l)
        if not m: continue
        side, who, pid, onoff, anim, t = m.group(1), m.group(2), int(m.group(3)), m.group(4), int(m.group(5)), int(m.group(6))
        last = max(last, t)
        k = (side, who, pid, anim)
        if onoff == 'on': openat[k] = t
        elif k in openat: iv[k].append([openat.pop(k), t])
for k, t in openat.items(): iv[k].append([t, None])	# still on at the end of the log

def nm(a): return f'{a} {names[a]}' if a in names else str(a)

bad = 0
for who in whos:
    src = src_side[who]; dst = 'guest' if src == 'host' else 'host'
    ids = sorted({k[2] for k in iv if k[0] == src and k[1] == who})
    for pid in ids:
        anims = sorted({k[3] for k in iv if k[1] == who and k[2] == pid})
        ok = fails = 0
        for a in anims:
            s_iv, d_iv = iv.get((src, who, pid, a), []), list(iv.get((dst, who, pid, a), []))
            used = set()
            for s0, s1 in s_iv:
                if s1 is not None and s1 - s0 < MIN_MS: continue
                hit = None
                for j, (d0, d1) in enumerate(d_iv):
                    if j in used: continue
                    if s0 - 300 <= d0 <= s0 + START_MS: hit = j; break
                if hit is None:
                    # the copy may have had it on already (a held anim continuing): overlapping interval
                    for j, (d0, d1) in enumerate(d_iv):
                        if j not in used and d0 <= s0 and (d1 is None or d1 > s0): hit = j; break
                if hit is None:
                    print(f'{who} {pid}: anim {nm(a)} at {s0} ({(s1 or last) - s0} ms) never showed on the {dst}'); fails += 1; continue
                used.add(hit)
                d0, d1 = d_iv[hit]
                if s1 is None and d1 is None: ok += 1; continue
                if s1 is not None and d1 is None:
                    print(f'{who} {pid}: anim {nm(a)} stuck on the {dst}: still on at the end, ended on the {src} at {s1}'); fails += 1; continue
                if s1 is not None and d1 > s1 + END_MS:
                    print(f'{who} {pid}: anim {nm(a)} ended {d1 - s1} ms late on the {dst} (stuck)'); fails += 1; continue
                if s1 is not None and d1 < s1 - 400 and (s1 - s0) > 600:
                    print(f'{who} {pid}: anim {nm(a)} cut short on the {dst}: {d1 - d0} of {s1 - s0} ms'); fails += 1; continue
                if s1 is None and d1 is not None and last - d1 > END_MS:
                    print(f'{who} {pid}: anim {nm(a)} dropped on the {dst} at {d1} while the {src} still plays it'); fails += 1; continue
                ok += 1
            for j, (d0, d1) in enumerate(d_iv):
                if j in used: continue
                dur = (d1 or last) - d0
                if dur >= 800:
                    print(f'{who} {pid}: alien anim {nm(a)} on the {dst} at {d0} for {dur} ms{" (still on)" if d1 is None else ""}: the {src} never played it'); fails += 1
        print(f'== {who} {pid}: {ok} intervals matched, {fails} problems')
        bad += fails
sys.exit(1 if bad else 0)
