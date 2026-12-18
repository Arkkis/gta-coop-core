#!/usr/bin/env python3
# soak-check.py <host log> <guest log> [warm-up minutes]: judges a COOP_SOAK run from its "soak:" lines (one a minute per side).
# Fails (exit 1) on growth that never comes back (memory, pointer/entry nodes, audio objects: a least-squares slope over the run after
# the warm-up, and the last quarter's minimum above the second quarter's maximum), a pool held nearly full, or frames that stall.
import re, sys

LINE = re.compile(r"\[COOP\] soak: (\d+) s, rss (\d+) MB, heap (\d+) MB, streaming (\d+) MB, peds (\d+)/(\d+), cars (\d+)/(\d+), objects (\d+)/(\d+), ptrnodes (\d+)/(\d+), "
                  r"entryinfo (\d+)/(\d+), dummies (\d+)/(\d+), audio objects (\d+)/(\d+), mirrors (\d+) peds (\d+) cars, owned (\d+), "
                  r"events queued (\d+), fps ([\d.]+), worst frame (\d+) ms")
KEYS = ["t", "rss", "heap", "streaming", "peds", "pedsN", "cars", "carsN", "objects", "objectsN", "ptrnodes", "ptrnodesN", "entryinfo", "entryinfoN",
        "dummies", "dummiesN", "audio", "audioN", "mped", "mveh", "owned", "events", "fps", "worst"]
INUSE = re.compile(r", inuse (-?\d+) MB")
# what may not keep growing: per hour, past the warm-up
GROWTH = {"heapless": 40.0, "ptrnodes": 400.0, "entryinfo": 400.0, "audio": 10.0, "objects": 40.0}

def samples(path):
    out = []
    for l in open(path, errors="replace"):
        m = LINE.search(l)
        if m:
            out.append(dict(zip(KEYS, [float(x) for x in m.groups()])))
            u = INUSE.search(l)
            if u and int(u.group(1)) >= 0: out[-1]["inuse"] = float(u.group(1))
    return out

def slope(xs, ys):
    n = len(xs); mx = sum(xs) / n; my = sum(ys) / n
    d = sum((x - mx) ** 2 for x in xs)
    return 0.0 if d == 0 else sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / d

def check(side, path, warm):
    s = [x for x in samples(path) if x["t"] >= warm * 60]
    # the heap beyond the streaming cache (which fills to its budget by design) is what may not grow. Where the line has the heaps' busy bytes
    # (Windows and Wine) those are judged as they are: "heap" there is the committed bytes, a high-water mark that freed streaming memory never
    # brings down (heap minus streaming rose 650 MB/h while both stayed level), and the streaming cache is not in the walked heaps
    for x in s: x["heapless"] = x["inuse"] if "inuse" in x else x["heap"] - x["streaming"]
    bad = []
    if len(s) < 8:
        return [f"{side}: only {len(s)} soak samples after the warm-up"]
    hours = [x["t"] / 3600.0 for x in s]
    q = len(s) // 4
    for k, limit in GROWTH.items():
        ys = [x[k] for x in s]
        sl = slope(hours, ys)
        keeps = min(ys[-q:]) > max(ys[q:2 * q])	# the last quarter never comes down to the second quarter's top
        print(f"  {side} {k}: {ys[0]:.0f} -> {ys[-1]:.0f}, {sl:+.1f}/h{' (keeps rising)' if keeps else ''}")
        if sl > limit and keeps: bad.append(f"{side}: {k} grows {sl:+.1f}/h (limit {limit}), {ys[0]:.0f} -> {ys[-1]:.0f}")
    for k in ["peds", "cars", "objects", "ptrnodes", "entryinfo", "dummies", "audio"]:
        # the dummies are the map's own: Vice City's fill their pool past 95 % at load and come and go with the streamed map, so only the cap counts
        edge = 1.0 if k == "dummies" else 0.95
        full = sum(1 for x in s if x[k] >= edge * x[k + "N"])
        if full >= 3: bad.append(f"{side}: {k} pool over {edge:.0%} in {full} of {len(s)} minutes (max {max(x[k] for x in s):.0f}/{s[0][k + 'N']:.0f})")
    slow = [x for x in s if x["fps"] < 20]
    if len(slow) > len(s) // 10: bad.append(f"{side}: under 20 fps in {len(slow)} of {len(s)} minutes")
    stall = [x for x in s if x["worst"] > 5000]
    if len(stall) > 2: bad.append(f"{side}: a frame over 5 s in {len(stall)} minutes (worst {max(x['worst'] for x in s):.0f} ms)")
    ev = max(x["events"] for x in s)
    if ev >= 60: bad.append(f"{side}: event queue reached {ev:.0f} of 64")
    print(f"  {side}: {len(s)} minutes, fps {min(x['fps'] for x in s):.1f}..{max(x['fps'] for x in s):.1f}, worst frame {max(x['worst'] for x in s):.0f} ms, "
          f"mirrors up to {max(x['mped'] for x in s):.0f} peds {max(x['mveh'] for x in s):.0f} cars, owned up to {max(x['owned'] for x in s):.0f}")
    return bad

def main():
    warm = float(sys.argv[3]) if len(sys.argv) > 3 else 10
    bad = check("host", sys.argv[1], warm) + check("guest", sys.argv[2], warm)
    for b in bad: print("  FAIL soak " + b)
    print("  soak check: " + ("FAILED" if bad else "ok"))
    sys.exit(1 if bad else 0)

main()
