#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A finger that comes down softly on a 2005 trackpad: does the driver see it, and does it still see none where there is none?

  soft-landing.py APPLETOUCH.C [RECORDING]     the bare Linux's driver; a minute recorded with trackpad-record.py --minute. Without it, rest noise is made up

Our driver without patch 0019 and with it, side by side. THE LIMITS WERE WRITTEN BEFORE ANY CURE WAS WRITTEN (28 December 2026):
a finger is there from the first sample in which a sensor of each axis stands 5 above its rest until the last such one, and the driver must see it from
0.15 s after the one until 0.15 s before the other, without a gap; no finger in any sample with the hands off; the way of a resting finger at most
0.2 mm/s more than the least so far (0.06 and 0.00, for the first real minute); no finger from sensors that rise together at up to 5 counts a second, nor from each at a pace of its own, nor from
the pad's own noise in 30 minutes, nor from 1.5 times that noise in 10; a sensor that rose under a finger is let go of no later than before."""
import glob, gzip, importlib.util, json, math, os, random, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); spec = importlib.util.spec_from_file_location("replay", HERE + "/replay.py"); P = importlib.util.module_from_spec(spec); spec.loader.exec_module(P)
CURE = os.environ.get("CURE") or (glob.glob(P.TREE + "/kernel/patches/*/0019-appletouch-*.patch") + [""])[0]
RATE = 125; USE = list(range(16)) + list(range(26, 42)); PAD = 0x30A; MM = 104 / (15 * 64), 75 / (15 * 43); bad = 0


def ok(what, good):
    global bad; print("ok  " if good else "FAIL", what); bad += not good


def words(rows, t0=0.0):
    """Rows of 42 running sums as the pad's packets, a line each."""
    return "".join("%.3f %s\n" % (t0 + i / RATE, P.packet(PAD, [int(v) & 255 for v in r[:26]], [int(v) & 255 for v in r[26:]], 0).hex()) for i, r in enumerate(rows))


def seen(driver, rows): return [r[4] for r in P.run(driver, PAD, 5, words(rows))]


def rest(pieces, seconds, rnd, strength=1.0):
    """The pad at rest for so long: pieces of a quarter to one second of its own noise, one after another."""
    out = []
    while len(out) < seconds * RATE:
        p = rnd.choice(pieces); n = rnd.randrange(RATE // 4, RATE); a = rnd.randrange(max(1, len(p) - n)); out += [[math.floor(v * strength + .5) for v in r] for r in p[a:a + n]]
    return out[:int(seconds * RATE)]


def finger(x, y, peak): return [0 if 16 <= k < 26 else peak * math.exp(-((k if k < 16 else k - 26) - (x if k < 16 else y)) ** 2 / 1.1) for k in range(42)]


def main(source, recording=None):
    rnd = random.Random(7); d = tempfile.TemporaryDirectory(); have = P.OURS; old, new = P.build(source, have, d.name + "/old"), P.build(source, have + [CURE], d.name + "/new")
    if recording:
        raw = json.load(gzip.open(recording, "rt"))["raw"]; T = [r[0] for r in raw]; flat = P.R.unwrap([r[1] + r[2] for r in raw]); up = []; mid = lambda q: [sorted(c)[len(q) // 2] for c in zip(*q)]; base = mid(flat[:RATE]); half = RATE // 2
        for i, r in enumerate(flat):      # (rest is the middle of the last half second in which no sensor moved by more than 2 and no finger lay there: by the sensors alone, whatever a driver says. The first second is hands off)
            if i % (half // 4) == 0 and i >= half:
                q = flat[i - half:i]; m = mid(q); v = [a - b for a, b in zip(m, base)]
                if max(max(c) - min(c) for c in zip(*q)) <= 2 and not (max(v[:26]) >= 5 and max(v[26:]) >= 5): base = m
            up.append([a - b for a, b in zip(r, base)])
        there = [max(r[:26]) >= 5 and max(r[26:]) >= 5 for r in up]; F = []
        for t, on in zip(T, there):
            if on: F[-1].__setitem__(1, t) if F and t - F[-1][1] < .1 else F.append([t, t])
        F = [f for f in F if f[1] - f[0] >= .08]; line = "".join("%.3f %s\n" % (r[0], P.packet(PAD, *r[1:4]).hex()) for r in raw); A, B = P.run(old, PAD, 5, line), P.run(new, PAD, 5, line)
        for n, rows in (("before", A), ("with it", B)): print("%-8s sees %s" % (n, ", ".join("%.2f to %.2f" % t for t in P.touches(rows))))
        for a, b in F:
            miss = [r[0] for r in B if a + .15 < r[0] < b - .15 and not r[4]]; first = next((r[0] for r in B if r[0] >= a and r[4]), 0); was = next((r[0] for r in A if r[0] >= a and r[4]), 0)
            ok("a finger from %.2f to %.2f s: seen after %.2f s (before: %.2f)%s" % (a, b, first - a, was - a, "" if not miss else ", NOT SEEN in %d samples" % len(miss)), not miss)
        ghost, was = ([r[0] for r in rows if r[4] and not any(a - .05 <= r[0] <= b + .05 for a, b in F)] for rows in (B, A)); ok("hands off, %.0f s: %d samples with a finger (before: %d)" % (sum(not any(a <= t <= b for a, b in F) for t in T) / RATE, len(ghost), len(was)), not ghost)
        ok("no finger taken for two: %d samples (before: %d)" % (sum(r[5] > 1 for r in B), sum(r[5] > 1 for r in A)), sum(r[5] > 1 for r in B) <= sum(r[5] > 1 for r in A))
        for what, a, b, least in (("in the middle", 9, 17.8, .06), ("near the corner", 19.6, 27.4, 0)):
            v = [P.spread([(r[0], r[1] * MM[0], r[2] * MM[1]) for r in rows if r[4] and a <= r[0] < b])[0] for rows in (A, B)]; ok("a resting finger %s goes %.2f mm/s (before: %.2f)" % (what, v[1], v[0]), v[1] <= least + .2)
        quiet = [i for i, t in enumerate(T) if not any(a - .6 <= t <= b + .3 for a, b in F)]; pieces = []
        for i in quiet:
            if pieces and i == pieces[-1][-1] + 1: pieces[-1].append(i)
            else: pieces.append([i])
        pieces = [[flat[i] for i in p] for p in pieces if len(p) > RATE]
        for p in pieces:
            m = [sorted(c)[len(p) // 2] for c in zip(*p)]
            for i, r in enumerate(p): p[i] = [a - b for a, b in zip(r, m)]
        print("its rest noise: %.0f s, %d to %d counts around the middle" % (sum(map(len, pieces)) / RATE, min(min(r) for p in pieces for r in p), max(max(r) for p in pieces for r in p)))
    else: pieces = [[[0 if 16 <= k < 26 else rnd.choice((-1, 0, 0, 1)) for k in range(42)] for _ in range(RATE * 20)]]
    none = lambda rows: (sum(seen(new, rows)), sum(seen(old, rows)))
    for pace in (.5, 1, 2, 5):
        n = none([[a + (pace * i / RATE if k in USE else 0) for k, a in enumerate(r)] for i, r in enumerate(rest(pieces, 60, rnd))]); ok("all sensors rise by %g a second for a minute: %d samples with a finger (before: %d)" % (pace, *n), not n[0])
    own = [rnd.uniform(0, 5) if k in USE else 0 for k in range(42)]; n = none([[a + p * i / RATE for a, p in zip(r, own)] for i, r in enumerate(rest(pieces, 60, rnd))]); ok("each at a pace of its own, up to 5 a second: %d (before: %d)" % n, not n[0])
    n = none(rest(pieces, 1800, rnd)); ok("30 minutes of rest: %d (before: %d)" % n, not n[0]); n = none(rest(pieces, 600, rnd, 1.5)); ok("10 minutes with 1.5 times the noise: %d (before: %d)" % n, not n[0])
    for more in (2, 2.5, 3): print("     (for the margin: %g times: %d, before %d)" % (more, *none(rest(pieces, 120, rnd, more))))
    for pace in (10, 20, 40): print("     (for the margin: all rise by %d a second: %d, before %d)" % (pace, *none([[a + (pace * i / RATE if k in USE else 0) for k, a in enumerate(r)] for i, r in enumerate(rest(pieces, 60, rnd))])))
    # a finger that lies there for two seconds, under which one sensor of X rises by 8, and leaves: how long is something still seen?
    f = finger(8, 7, 26); rows = [[a + (b if 125 <= i < 375 else 0) + (8 * min(1, max(0, (i - 150) / 200)) if k == 2 else 0) for k, (a, b) in enumerate(zip(r, f))] for i, r in enumerate(rest(pieces, 6, rnd))]; n = [max([i for i, s in enumerate(seen(x, rows)) if s] or [0]) - 375 for x in (new, old)]
    ok("a sensor that rose by 8 under a finger: let go %d samples after it left (before: %d)" % tuple(n), n[0] <= n[1])
    for ms in (100, 200, 400, 800, 1500):      # how softly may a finger come down?
        m = ms * RATE // 1000; rows = [[a + b * min(1, max(0, (i - 125) / m)) for a, b in zip(r, f)] for i, r in enumerate(rest(pieces, 4, rnd))]; n = [next((i for i, s in enumerate(seen(x, rows)) if s and i >= 125), None) for x in (new, old)]
        print("     a finger that takes %4d ms to come down: seen after %s s (before: %s)" % (ms, *("%.2f" % ((i - 125) / RATE) if i is not None else "never" for i in n)))
    print("%d failed" % bad); return bad


if __name__ == "__main__":
    if len(sys.argv) not in (2, 3) or not CURE: sys.exit(__doc__)
    sys.exit(main(*sys.argv[1:]) > 0)
