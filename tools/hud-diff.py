#!/usr/bin/env python3
"""Compare what host and guest show a player in a mission: the `test: hud N:` lines (cooptest_script.cpp HudDump; COOP_HUDEVERY=ms
on both sides: snapshot N is wall-clock ms / that, the same moment in both logs). Usage: hud-diff.py host.log guest.log -> the
differences that held in two snapshots running (a packet's delay is not one), then `hud: N differences in M snapshots`; exit 1 when any.
Matching: blips by type, sprite, colour and display within 30 m (a mirror is drawn 60-300 ms in the past; the two dumps are
a packet apart); markers by type within 10 m, only those within 140 m of both players (an engine marker is drawn within 150 m of
the camera) and not on a player (the arrow over the other player); clocks by text within 3 s; counters by text and value
(within 1); text: every line the host shows is on the guest's screen too. The guest may show its own extra lines, clocks and
counters (its own taxi fare's time, its own laps and place)."""
import re, sys
from collections import defaultdict

LINE = re.compile(r'\[COOP\] test: hud (\d+): (\w+) ?(.*)$')

def load(path):
    snaps = defaultdict(lambda: defaultdict(list))
    with open(path, 'rb') as f:
        for raw in f:
            m = LINE.search(raw.decode('latin-1').rstrip('\r\n'))
            if m:
                snaps[int(m.group(1))][m.group(2)].append(m.group(3))
    return snaps

def xyz(s):
    m = re.search(r'at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)', s)
    return tuple(float(v) for v in m.groups()) if m else (0.0, 0.0, 0.0)

def dist2(a, b):
    return ((a[0]-b[0])**2 + (a[1]-b[1])**2) ** 0.5

def players(snap):
    if not snap['me']:
        return []
    v = [float(x) for x in re.findall(r'-?[\d.]+', snap['me'][0])]
    return [tuple(v[0:3]), tuple(v[3:6])]

def match(hs, gs, key, tol):
    """pairs host items with guest items of the same key within tol metres; returns (host left, guest left)"""
    left = list(gs)
    miss = []
    for h in hs:
        hk, hp = key(h), xyz(h)
        best = None
        for g in left:
            if key(g) == hk and dist2(hp, xyz(g)) <= tol and (best is None or dist2(hp, xyz(g)) < dist2(hp, xyz(best))):
                best = g
        if best is None:
            miss.append(h)
        else:
            left.remove(best)
    return miss, left

def compare(h, g):
    """the differences of one snapshot, as position-free strings (so the same one in the next snapshot is recognised)"""
    diffs = []
    bkey = lambda s: re.sub(r' at .*', '', s)
    # the guest draws an object's blip, or a car's or ped's it has no mirror of (out of range), as a coordinate blip where it is
    ckey = lambda s: re.sub(r'^type [123] ', 'type 4 ', bkey(s))
    miss, extra = match(h['blip'], g['blip'], ckey, 30.0)
    diffs += [f'blip only on the host: {bkey(s)}' for s in miss] + [f'blip only on the guest: {bkey(s)}' for s in extra]
    diffs += [f'blip entity missing on the guest: {bkey(s)}' for s in g['blip'] if 'missing' in s]
    ps = players(h) + players(g)
    def near(s):
        p = xyz(s)
        return all(dist2(p, q) < 140.0 for q in ps[:1] + ps[2:3]) and all(dist2(p, q) > 3.0 for q in ps)
    mkey = lambda s: s.split(' at ')[0]
    miss, extra = match([s for s in h['marker'] if near(s)], [s for s in g['marker'] if near(s)], mkey, 10.0)
    diffs += [f'marker only on the host: {mkey(s)}' for s in miss] + [f'marker only on the guest: {mkey(s)}' for s in extra]
    def clocks(lst):
        return {re.sub(r' -?\d+ s.*', '', s): int(re.search(r'(-?\d+) s', s).group(1)) for s in lst}
    hc, gc = clocks(h['clock']), clocks(g['clock'])
    for k, v in hc.items():
        if k not in gc: diffs.append(f'clock only on the host: {k}')
        elif abs(gc[k] - v) > 3: diffs.append(f'clock {k} differs by more than 3 s')
    def counters(lst):
        d = {}
        for s in lst:
            k, v = s.rsplit(' ', 1); d[k] = int(v)
        return d
    hk, gk = counters(h['counter']), counters(g['counter'])
    for k, v in hk.items():
        if k not in gk: diffs.append(f'counter only on the host: {k}')
        elif abs(gk[k] - v) > 1: diffs.append(f'counter {k} differs')
    text = lambda s: s.split(' ', 2)[2] if s.startswith('age ') else s
    for kind in ('brief', 'big', 'help'):
        gt = [text(s) for s in g[kind]]
        for s in h[kind]:
            if text(s) not in gt: diffs.append(f'{kind} text only on the host: {text(s)}')
    what = f"{len(h['blip'])} blips, {len(h['marker'])} markers, {len(hc)} clocks, {len(hk)} counters, {len(h['brief'])+len(h['big'])+len(h['help'])} texts"
    return diffs, what

def main():
    host, guest = load(sys.argv[1]), load(sys.argv[2])
    both = [n for n in sorted(host) if n in guest][3:]	# the guest's first seconds linked: its blip list and text not here yet
    per = {n: compare(host[n], guest[n]) for n in both}
    total, said = 0, set()
    for i, n in enumerate(both):
        diffs, what = per[n]
        nxt = set(per[both[i+1]][0]) if i + 1 < len(both) and both[i+1] == n + 1 else set()
        held = [d for d in diffs if d in nxt and d not in said]	# in two snapshots running: not a packet's delay
        said |= set(held)
        if held:
            print(f'hud {n}: {len(held)} differences ({what} on the host)')
            for d in held: print(f'  {d}')
            total += len(held)
    busy = sum(1 for n in both if any(host[n][k] for k in ('blip', 'marker', 'clock', 'counter', 'brief', 'big', 'help')))
    print(f'hud: {total} differences in {len(both)} snapshots ({busy} with mission items)')
    sys.exit(1 if total or not both else 0)

main()
