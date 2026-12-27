#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What the kernel's driver makes of a minute recorded with trackpad-record.py --minute, as it is and with patch 0019.

  replay.py APPLETOUCH.C FILE      APPLETOUCH.C: the driver of the bare Linux; the patches are this tree's. Needs gcc or clang, and patch.

The driver's own code runs, with patches 0015 and 0016 (as in our kernel), and with 0019 as well, at thresholds 5, 7 and 9.
WHAT COUNTS WAS FIXED BEFORE ANY REAL RECORDING (28 December 2026). The patch is better at a threshold if
 - with a finger that keeps still (both steps together) the position goes at least a third less way than the driver as it is, at 5, and
 - no touch of at least 0.1 s gets lost: none that the driver as it is sees while a hand is there, and none that the sensors show and it sees, too.
The first two seconds of each step aren't counted: that is the hand changing over. Way is in millimetres, of a pad of 104 by 75."""
import glob, gzip, importlib.util, json, math, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); TREE = HERE + "/../../.."
spec = importlib.util.spec_from_file_location("rec", TREE + "/scripts/trackpad-record.py"); R = importlib.util.module_from_spec(spec); spec.loader.exec_module(R)
OURS = [glob.glob(TREE + "/kernel/patches/linux/%s-appletouch-*.patch" % n)[0] for n in ("0015", "0016")]; STEADY = glob.glob(TREE + "/kernel/patches/*/0019-appletouch-*.patch")[0]
SKIP = 2.0


def build(source, patches, to):
    d = to + "/drivers/input/mouse"; os.makedirs(d); src = open(source).read(); open(d + "/appletouch.c", "w").write(src)
    for p in patches: subprocess.run(["patch", "-s", "-p1", "-F0", "-d", to, "-i", os.path.abspath(p)], check=True)
    s = open(d + "/appletouch.c").read(); s = s[:s.index("static int atp_open(")]                      # (from here on it's USB and input alone)
    open(to + "/appletouch-part.c", "w").write("\n".join(l for l in s.split("\n") if not l.startswith("#include")))
    subprocess.run(["cc", "-O1", "-w", "-I" + HERE, "-I" + to, "-include", "stddef.h", "-o", to + "/driver", HERE + "/driver.c"], check=True); return to + "/driver"


def packet(product, x, y, button):
    """The packet the sensors came in: trackpad-record.py's sensors() the other way round."""
    if product in R.GEYSER2:
        d = bytearray(64); d[63] = button
        for i in range(20): d[19 + i // 2 * 3 + i % 2] = x[i]
        for i in range(9): d[1 + i // 2 * 3 + i % 2] = y[i]
    else:
        d = bytearray(81); d[80] = button
        for i in range(26): d[5 * (i % 8) + (2, 4, 42, 44)[i // 8]] = x[i]
        for i in range(16): d[5 * (i % 8) + (1, 3)[i // 8]] = y[i]
    return bytes(d)


def run(driver, product, threshold, lines):
    out = subprocess.run([driver, "%04x" % product, str(threshold)], input=lines, capture_output=True, text=True, check=True).stdout
    return [tuple(float(v) if i == 0 else int(v) for i, v in enumerate(l.split())) for l in out.splitlines()]


def touches(rows):
    out = []; on = None
    for r in rows:
        if r[4] and on is None: on = r[0]
        if not r[4] and on is not None: out.append((on, r[0])); on = None
    return out + ([(on, rows[-1][0])] if on is not None else [])


def spread(p):
    """Way per second, and how far from the middle most of it is (root mean square)."""
    if len(p) < 20: return None
    way = sum(math.dist(a[1:], b[1:]) for a, b in zip(p, p[1:]) if b[0] - a[0] < .05); mx, my = (sorted(q[i] for q in p)[len(p) // 2] for i in (1, 2))
    return way / (p[-1][0] - p[0][0]), math.sqrt(sum((q[1] - mx) ** 2 + (q[2] - my) ** 2 for q in p) / len(p))


def crooked(p):
    """How far off the best straight line, root mean square."""
    if len(p) < 20: return None
    mx, my = (sum(q[i] for q in p) / len(p) for i in (1, 2)); xx = sum((q[1] - mx) ** 2 for q in p); yy = sum((q[2] - my) ** 2 for q in p); xy = sum((q[1] - mx) * (q[2] - my) for q in p)
    return math.sqrt(max(0, (xx + yy - math.hypot(xx - yy, 2 * xy)) / 2 / len(p)))


def judge(rec, drivers):
    product = int(rec["product"], 16); raw = rec["raw"]; last = product in R.GEYSER2; wide = any(any(r[1][20 if last else 16:]) for r in raw) if not last else any(any(r[1][15:]) for r in raw)
    cols = (20 if wide else 15) if last else (26 if wide else 16); mm = 104 / ((cols - 1) * 64), 75 / (((9 if last else 16) - 1) * 43)
    lines = "".join("%.3f %s\n" % (r[0], packet(product, *r[1:4]).hex()) for r in raw)
    seen = [(s, e, k) for s, e, k, _ in R.fingers(raw) if e - s >= .1]; out = {}
    for name, driver, threshold in drivers:
        rows = run(driver, product, threshold, lines); v = out[name] = dict(touches=touches(rows), rows=rows); part = lambda what: [[(r[0], r[1] * mm[0], r[2] * mm[1]) for r in rows if r[4] and a + SKIP <= r[0] < b] for n, a, b in rec["steps"] if n == what]
        v["still"] = [spread(part(n)[0]) for n in ("still, middle", "still, corner")]; v["line"] = crooked(part("slow line")[0])
        v["breaks"] = sum(1 for s, _ in v["touches"] for n, a, b in rec["steps"] if n.startswith("still") and a + SKIP <= s < b)
        v["two"] = sum(1 for r in rows if r[5] > 1 and any(n not in ("hands off",) and a + SKIP <= r[0] < b for n, a, b in rec["steps"]))
        v["ghost"] = sum(1 for r in rows if r[4] and any(n == "hands off" and a + SKIP <= r[0] < b for n, a, b in rec["steps"]))
    now = out[drivers[0][0]]; hit = lambda t, l: any(o[0] < t[1] + .05 and o[1] > t[0] - .05 for o in l)
    off = [(a + SKIP, b) for n, a, b in rec["steps"] if n == "hands off"]
    known = [t for t in now["touches"] if t[1] - t[0] >= .1 and not any(a <= t[0] and t[1] <= b for a, b in off)]; both = [s for s in seen if hit(s, now["touches"])]
    for v in out.values(): v["lost"] = sum(not hit(t, v["touches"]) for t in known if not hit(t, seen)) + sum(not hit(s, v["touches"]) for s in both); v["way"] = None if None in v["still"] else sum(w for w, _ in v["still"]) / 2
    for v in out.values(): v["better"] = v["way"] is not None and now["way"] and v["way"] <= now["way"] * 2 / 3 and not v["lost"]
    return out, len(seen), len(known)


def main(source, path):
    with gzip.open(path, "rt") as f: rec = json.load(f)
    with tempfile.TemporaryDirectory() as d:
        a, b = build(source, OURS, d + "/a"), build(source, OURS + [STEADY], d + "/b"); out, seen, known = judge(rec, [("as it is, 5", a, 5), ("as it is, 7", a, 7), ("as it is, 9", a, 9), ("0019, 5", b, 5), ("0019, 7", b, 7), ("0019, 9", b, 9)])
    said = [d for d in rec["driver"] if d[4]]
    if said:                                              # (is this replay to be believed? The driver on that Mac said where it saw the finger, too)
        near = {}
        for q in out["as it is, 5"]["rows"]:
            if q[4]: near.setdefault((q[1], q[2]), []).append(q[0])
        same = sum(any(abs(t - d[0]) < .1 for t in near.get((d[1], d[2]), ())) for d in said); print("the driver on that Mac gave %d positions; the replay gives %d of them exactly (%.0f%%)" % (len(said), same, 100 * same / len(said)))
    raw = rec["raw"]; print("%s, trackpad 05ac:%s, kernel %s: %d samples, %.0f a second; %d touches of 0.1 s or more by the sensors, %d by the driver as it is" % (rec["model"], rec["product"], rec["kernel"], len(raw), len(raw) / max(raw[-1][0] - raw[0][0], 1), seen, known))
    spans = R.fingers(raw)
    for name in ("as it is, 5", "0019, 5"):                # (a finger that comes down softly: no sensor rises by the threshold from one sample to the next, and the sums start from nothing at each)
        on = [q[4] for q in out[name]["rows"]]; blind = [q[0] for q, t in zip(raw, on) if not t and any(s <= q[0] <= e for s, e, _, _ in spans)]; parts = []
        for t in blind: parts[-1].__setitem__(1, t) if parts and t - parts[-1][1] < .05 else parts.append([t, t])
        print("%s: a finger by the sensors and none by the driver: %.1f s in all%s" % (name, len(blind) * .008, "".join("; %.1f to %.1f" % tuple(q) for q in parts if q[1] - q[0] >= .1)))
    n = lambda v, f="%.2f": "-" if v is None else f % v
    print("%-12s %26s %26s %9s %6s %7s %8s %6s  %s" % ("", "still, middle: mm/s, off", "still, corner: mm/s, off", "line, off", "lost", "breaks", "as two", "ghost", "a third less way, none lost"))
    for name, v in out.items():
        print("%-12s %26s %26s %9s %6d %7d %8d %6d  %s" % (name, *("-" if s is None else "%.2f  %.3f" % s for s in v["still"]), n(v["line"], "%.3f"), v["lost"], v["breaks"], v["two"], v["ghost"], "" if name == "as it is, 5" else "YES" if v["better"] else "no"))
    print("lost: against the driver as it is, so not what that misses, too (above). still: how much way the position goes though the finger rests, and how far it is from its middle. breaks: the driver lets go of a resting finger.\nas two: samples taken for two fingers. ghost: samples with a finger while the hands are off.")
    return out


if __name__ == "__main__":
    if len(sys.argv) != 3: sys.exit(__doc__)
    main(*sys.argv[1:])
