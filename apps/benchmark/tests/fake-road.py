#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""In the place of g4-benchmark --road, for tests of its page: says the same lines and measures nothing.
FAKE_ROAD=UP,BACK,CHIP in MB/s   FAKE_MS: how long a sample takes   FAKE_SORRY=WHY: it can't   FAKE_LOG: its process, then how long it waited for each answer, in ms"""
import os, sys, time
speeds = [float(v) for v in os.environ.get("FAKE_ROAD", "196.2,118.4,737.1").split(",")]
ms = float(os.environ.get("FAKE_MS", 200)); log = open(os.environ.get("FAKE_LOG", "/dev/null"), "a", buffering=1)
log.write(f"{os.getpid()}\n")
if sys.argv[1:] != ["--road"]: sys.exit("not asked for the road")


def say(line):
    print(line, flush=True); began = time.monotonic()
    if not sys.stdin.readline(): sys.exit()
    log.write(f"{(time.monotonic() - began) * 1000:.0f}\n")


if os.environ.get("FAKE_SORRY"): say("sorry " + os.environ["FAKE_SORRY"]); sys.exit(1)
say("ready")
for name, v in zip(("up", "back", "chip"), speeds):
    for i in range(20): time.sleep(ms / 1000); say(f"{name} {(i + 1) / 20:.3f} {v * (1 + (i * 7 % 5 - 2) / 40):.1f}")
    say(f"{name} done {v:.1f}")
say("end")
