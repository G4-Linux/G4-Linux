#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A real Mac's log (log.sh) with another fan rule: replay.py BEFORE.C AFTER.C LOG [QUIET]

It works out from the log how much heat there was apart from the fan, then lets each driver cool that heat. Taken for each sensor:
tau * dT/dt = heat - (1 + a * revolutions / 4812) * (T - around), the heat as degrees without the fan, a line with a corner every KNOT seconds.
a (how much the fan helps) and tau (how slowly the sensor follows) are those with which it comes nearest to the log; around is ASSUMED 30 C.
QUIET: looks to add at the end with the heat of the log's calmest three minutes (900 are half an hour), to see whether the fan ever stops."""
import importlib, math, sys, tempfile
m = importlib.import_module("model"); AROUND = 30.0
KNOT = 45.0
def solve(A, b):
    n = len(b); M = [r[:] + [x] for r, x in zip(A, b)]
    for i in range(n):
        p = max(range(i, n), key=lambda k: abs(M[k][i])); M[i], M[p] = M[p], M[i]
        for k in range(i + 1, n):
            f = M[k][i] / M[i][i]
            if f: M[k] = [x - f * y for x, y in zip(M[k], M[i])]
    x = [0.0] * n
    for i in range(n - 1, -1, -1): x[i] = (M[i][n] - sum(M[i][k] * x[k] for k in range(i + 1, n))) / M[i][i]
    return x
def shape(t, n, k):         # how much corner k counts at time t
    return max(0.0, 1 - abs(t / KNOT - k)) if 0 < k < n - 1 else (max(0.0, 1 - t / KNOT) if k == 0 else max(0.0, min(1.0, t / KNOT - k + 1)))
def fit1(t, T, w, a, tau):
    """the heat's corners and what is left over (degrees, root of the mean square)"""
    n = max(2, int((t[-1] - t[0]) / KNOT) + 2); cols = []
    for k in range(n + 1):  # one for each corner, and one for the first temperature
        y = 1.0 if k == n else 0.0; c = [y]
        for i in range(1, len(t)):
            h = t[i] - t[i - 1]; g = 1 + a * (w[i - 1] + w[i]) / 2 / 4812; u = 0.0 if k == n else shape(t[i] - t[0] - h / 2, n, k); e = math.exp(-h * g / tau); y = u / g + (y - u / g) * e; c.append(y)
        cols.append(c)
    A = [[sum(x * y for x, y in zip(p, q)) for q in cols] for p in cols]; b = [sum(x * (y - AROUND) for x, y in zip(p, T)) for p in cols]
    for i in range(n + 1): A[i][i] += 1e-6 * len(t)
    for k in range(n - 1):  # corners the log says nothing about stay near their neighbours
        for p, q, v in ((k, k, 1), (k + 1, k + 1, 1), (k, k + 1, -1), (k + 1, k, -1)): A[p][q] += 0.002 * v
    x = solve(A, b); err = math.sqrt(sum((sum(x[k] * cols[k][i] for k in range(n + 1)) + AROUND - T[i]) ** 2 for i in range(len(t))) / len(t)); return err, [sum(x[k] * shape(s - t[0], n, k) for k in range(n)) for s in t]
def fit(t, T, w):
    return sorted((fit1(t, T, w, a, tau)[0], a, tau) for a in (0.0, 0.1, 0.2, 0.3, 0.4, 0.6, 0.8, 1.0, 1.4, 2.0) for tau in (5, 10, 20, 30, 45, 60, 90, 140, 220))
def main():
    rows = [[float(x) for x in l.split()] for l in open(sys.argv[3]) if l[:1].isdigit()]; rows = [r for r in rows if len(r) >= 5 and r[1] < 128 and r[2] < 128]; t = [r[0] for r in rows]; w = [r[4] for r in rows]
    print(f"{len(rows)} looks, {(t[-1] - t[0]) / 60:.1f} min; sensor 1 {min(r[1] for r in rows):.0f} to {max(r[1] for r in rows):.0f}, sensor 2 {min(r[2] for r in rows):.0f} to {max(r[2] for r in rows):.0f}; speeds seen: {sorted({int(r[3]) for r in rows})}")
    T = [[r[k] for r in rows] for k in (1, 2)]; quiet = int(sys.argv[4]) if len(sys.argv) > 4 else 0
    with tempfile.TemporaryDirectory() as d:
        old, new = m.build(sys.argv[1], d, "old"), m.build(sys.argv[2], d, "new"); f1, f2 = fit(t, T[0], w), fit(t, T[1], w); print("fits, best first (degrees left over, a, tau): sensor 1", [(round(x, 2), a, u) for x, a, u in f1[:4]], "sensor 2", [(round(x, 2), a, u) for x, a, u in f2[:4]]); print(m.HEAD)
        for n, ((_, a1, u1), (_, a2, u2)) in enumerate(zip(f1[:4], f2[:4])):
            h1, h2 = fit1(t, T[0], w, a1, u1)[1], fit1(t, T[1], w, a2, u2)[1]; k = min(90, len(h1)); q = min(range(len(h1) - k + 1), key=lambda i: sum(h1[i:i + k])); q1, q2 = sum(h1[q:q + k]) / k, sum(h2[q:q + k]) / k; open(d + "/h", "w").write("".join(f"{x} {y}\n" for x, y in list(zip(h1, h2)) + [(q1, q2)] * quiet))
            for typ, name in ((0, "ADT7460"), (1, "ADT7467")):
                o, x = (m.run(e, typ, "heat", d + "/h", a1, u1, a2, u2, AROUND, T[0][0], T[1][0], w[0]) for e in (old, new)); m.show(f"fit {n + 1}, {name}", m.count(o[:len(rows)]), m.count(x[:len(rows)]))
                if quiet:
                    e = [r[2][-1] for r in x]; s = next((i for i in range(len(rows), len(e)) if not e[i]), None); print(f"      quiet from then on: with the fan at its lowest {30 + q1 / (1 + a1 * 1):.0f} and {30 + q2 / (1 + a2 * 1):.0f} C, without it {30 + q1:.0f} and {30 + q2:.0f}; the new rule stops it " + (f"after {(s - len(rows)) / 30:.1f} min, then {sum(1 for p, c in zip(e[s:], e[s + 1:]) if c and not p)} starts in {(len(e) - s) / 30:.0f} min" if s else "never") + f"; before: {sum(1 for p, c in zip([r[2][-1] for r in o][len(rows):], [r[2][-1] for r in o][len(rows) + 1:]) if c and not p)} starts in {quiet / 30:.0f} min")
        # is the old driver, given that heat, near what the Mac really did?
        print(f"  what the Mac really did, mean speed: {sum(r[3] for r in rows) / len(rows):.0f}")
main()
