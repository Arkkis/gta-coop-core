#!/usr/bin/env python3
"""Compares what every ped played in one game with what its copy showed in the other (COOP_ANIMWATCH=all on both sides).
usage: anim-match.py host.log guest.log [npc|hostplayer|guestplayer ...]
Both ways: a clip either side shows (blend >= 0.3) has to be on the other side at about the same time, as long as both have the ped:
"missing" is what the owner's game played and the copy did not, "extra" what only the copy showed. For a street ped the owner can be
either game, so there it only says which side had it. Ids: under 1000 the standard anims, 30000+ the walk style, 100000+ a clip by its
name, else a clip by its block (San Andreas, coop_game.h COOP_CLIP_FIRST), named from the sweep's own lines. GAME=sa: its faces. Exit 1 when anything differs."""
import os, re, sys, collections

EARLY, LATE, LEAST = 700, 1200, 350	# ms: a copy may start this much off, end this late; a shorter difference is the packets' (10-30 Hz)
FACE = 1000	# ms: the same for a face alone (San Andreas 156..161): it travels only when no two anims of the body are on
FACES = range(156, 162) if os.environ.get('GAME') == 'sa' else ()
DEAD = {'iii': (48, 49), 'vc': (54, 55)}.get(os.environ.get('GAME'), ())	# dying and dead: a corpse is compared by its death pose alone, what else its
	# original still has under the pose nobody sees
POSES = range(13, 45)	# the falls, and the hits on the floor
SHUTS = {'iii': (92, 93, 98, 107, 108, 125), 'vc': (82, 83, 89, 98, 99, 129)}.get(os.environ.get('GAME'), ())	# a car's door shut: who flees leaves
	# it open, and the copy starts to shut it before that is known here
def clip_id(name):	# TestClipId (shared/cooptest_peds.cpp)
    h = 2166136261
    for c in name.encode()[:24]: h = ((h ^ (c | 0x20)) * 16777619) & 0xffffffff
    return 100000 + h % 900000
# a street rider's lean: each engine works it out from the bike's own, and only the game that drives the bike skips it for one far away
LEANS = {clip_id(f'BIKE{k}_{d}') for k in 'svhd' for d in ('Left', 'Right')}
END = 1500	# ms: after a ped's copy came and before it went, nothing is compared

PAT = re.compile(r'\[COOP\] animwatch (host|guest) (\w+) (-?\d+) (on|off|here|gone) (-?\d+) at wall (\d+)(?: \(state (\d+))?')
CLIP = re.compile(r'clip sweep: clip (\d+) is (\S+), group (\d+)')
BLOCK = re.compile(r'clip sweep: block (\d+) (\S+), \d+ clips from id (\d+)')
iv, here, blocks, last = collections.defaultdict(list), collections.defaultdict(list), {}, {}
clips = {}
who_of, model, died = {}, {}, {}

for path in sys.argv[1:3]:
    openat, there, t, side = {}, {}, 0, None
    for l in open(path, errors='replace'):
        m = BLOCK.search(l)
        if m: blocks[int(m[3])] = m[2]
        m = CLIP.search(l)
        if m: clips[int(m[1])] = f'{m[2]}, group {m[3]}'
        m = PAT.search(l)
        if not m: continue
        side, who, pid, what, a, t = m[1], m[2], int(m[3]), m[4], int(m[5]), int(m[6])
        if m[7] and int(m[7]) in DEAD: died[pid] = min(died.get(pid, t), t)
        if what == 'here': there[pid] = t; model[side, pid] = a
        elif what == 'gone':
            if pid in there: here[side, pid].append((there.pop(pid), t))
            for k in [k for k in openat if k[0] == pid]: iv[side, pid, k[1]].append((openat.pop(k), t))
        elif what == 'on': openat[pid, a] = t; who_of[pid] = who
        elif (pid, a) in openat: iv[side, pid, a].append((openat.pop((pid, a)), t))
    for pid, t0 in there.items(): here[side, pid].append((t0, t))
    for (pid, a), t0 in openat.items(): iv[side, pid, a].append((t0, t))

def name(a):
    if a in clips: return f'{a} ({clips[a]})'
    if 30000 <= a < 100000: return f'walk style {a - 30000}'
    first = max((b for b in blocks if b <= a), default=None) if a >= 1000 else None
    return f'{a} ({blocks[first]} #{a - first})' if first is not None and a - first < 512 else str(a)

def minus(a, holes):
    out = [a]
    for h0, h1 in holes:
        out = [p for x0, x1 in out for p in ((x0, min(x1, h0)), (max(x0, h1), x1)) if p[1] > p[0]]
    return out

wanted, bad, good = sys.argv[3:] or ['npc', 'hostplayer', 'guestplayer'], 0, collections.Counter()
seen = collections.Counter()
for (side, pid, a), spans in sorted(iv.items(), key=lambda k: k[0]):
    who = who_of.get(pid)
    if who not in wanted or (who == 'npc' and a in LEANS): continue
    other = 'guest' if side == 'host' else 'host'
    mirror = iv.get((other, pid, a), [])
    copy = {'hostplayer': 'guest', 'guestplayer': 'host'}.get(who, 'guest') == side
    # the copy shows it later than its owner: from the owner's side it may start late, from the copy's it may end late
    near = [(b0 - (LATE if copy is False else EARLY), b1 + (LATE if copy else EARLY)) for b0, b1 in mirror]
    both = [(h0 + END, h1 - END) for h0, h1 in here.get((other, pid), [])]
    for s0, s1 in spans:
        for h0, h1 in both:
            c0, c1 = max(s0, h0), min(s1, h1, h1 if a in POSES else died.get(pid, h1))
            if c1 - c0 < (FACE if a in FACES or a in SHUTS else LEAST): continue
            left = [p for p in minus((c0, c1), near) if p[1] - p[0] >= LEAST]
            if not left:
                good[who] += 1
                seen[who, a] += 1
                continue
            bad += 1
            ms = sum(p[1] - p[0] for p in left)
            print(f'{who} {pid} (model {model.get((side, pid))}): {name(a)} {"extra" if copy else "missing"}: '
                  f'on the {side} {s1 - s0} ms from {s0}, {ms} ms of it not on the {other}')
for w in wanted: print(f'== {w}: {good[w]} spans the same on both, {len({a for x, a in seen if x == w})} different anims')
if not sum(good.values()): print('nothing compared'); bad += 1
print(f'== {bad} differences')
sys.exit(1 if bad else 0)
