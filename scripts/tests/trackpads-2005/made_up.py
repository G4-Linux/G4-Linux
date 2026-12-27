#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A made-up minute on a 2005 trackpad (05ac:030a), for the recorder and for replay.py: sensors as the pad sends them.

  made_up.py FILE [calm|drift]     what trackpad-record.py --minute would have written, sensors only

How strong a finger is and how sensors drift is ASSUMED, not measured: a finger covers two to three sensors, every sensor trembles by one,
and with "drift" those far from the finger rise and fall by up to 4 of 255 now and then, as patch 0019 supposes."""
import gzip, json, math, os, random, sys

STEPS = (("hands off", 0, 5), ("still, middle", 5, 15), ("still, corner", 15, 25), ("slow line", 25, 35), ("slow circles", 35, 45), ("clicks", 45, 55), ("hands off", 55, 65))


def finger(t):
    """Where it is in sensors (x of 0 to 15, y of 0 to 15), how strong, and the button."""
    for name, a, b in STEPS:
        if a <= t < b: break
    u = t - a
    if name == "hands off" or u < 1 or u > 9.6: return None
    if name == "still, middle": return 7.5, 7.5, 70, 0
    if name == "still, corner": return 2.5, 2.8, 70, 0
    if name == "slow line": return 2 + 11 * (u - 1) / 8.6, 7.4, 70, 0
    if name == "slow circles": return 7.5 + 3 * math.cos(u), 7.5 + 3 * math.sin(u), 70, 0
    if 5 < u < 5.4: return None                                      # (lifted, then a light touch, and a very light one)
    if 6 < u < 6.4: return (6, 9, 14, 0) if 6.1 < u < 6.22 else None
    if 7 < u < 7.4: return (9, 6, 8, 0) if 7.1 < u < 7.24 else None
    return 5 + 5 * ((u / 3) % 1), 6 + math.sin(u), 60, int(u * 10) % 15 < 2


def samples(drift, rate=125, seed=3):
    rnd = random.Random(seed); base = [rnd.randrange(256) for _ in range(42)]; off = [0.0] * 42; goal = [0.0] * 42
    for i in range(65 * rate):
        t = i / rate; f = finger(t); v = []
        for k in range(42):
            if drift:
                if rnd.random() < 1.5 / rate: goal[k] = rnd.choice((0, 0, 2, 3, 4))
                off[k] += (goal[k] - off[k]) * .06
            hit = 0 if not f or 16 <= k < 26 else f[2] * math.exp(-((k if k < 16 else k - 26) - f[0 if k < 16 else 1]) ** 2 / 1.1)
            v.append(0 if 16 <= k < 26 else int(base[k] + off[k] + hit + rnd.gauss(0, .5)) & 255)     # (no 17-inch: its ten columns are 0)
        yield round(t, 3), v[:26], v[26:], f[3] if f else 0


if __name__ == "__main__":
    rec = dict(version=1, seconds=65, product="030a", model="made up", kernel="none", threshold="5", ranges={}, raw=[list(s) for s in samples("drift" in sys.argv[2:])], driver=[], libinput=[], typing=[], usb=[], steps=[list(s) for s in STEPS])
    with os.fdopen(os.open(sys.argv[1], os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "wb") as f: f.write(gzip.compress(json.dumps(rec).encode()))
