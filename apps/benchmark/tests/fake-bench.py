#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A stand-in for g4-bench, for the window's tests only: it measures nothing. Its "results" are the reference's numbers times a factor, with a little
noise, made up in seconds instead of minutes, and say so (program: "made up"). Anything but `run` goes to the real g4-bench ($REAL_BENCH).
  FAKE_SPEED="disk.=0.6,cpu.vec.=1.4"   how fast, by the beginning of a test's name       FAKE_BUSY=0.2   the part of the rounds somebody disturbed
  FAKE_MS=20   how long a measurement takes      FAKE_DIE=30   it ends there, badly       FAKE_LOG=FILE   how long each answer took, in ms; its pid first
  FAKE_MHZ=749   the clock it ran at             FAKE_HALF=1   it says itself that it was stopped, and ends as after a failed test"""
import json, os, random, re, select, signal, sys, time
real, here = os.environ["REAL_BENCH"], os.path.dirname(os.path.abspath(__file__))
if len(sys.argv) < 2 or sys.argv[1] != "run": os.execv(real, [real] + sys.argv[1:])
a = sys.argv[2:]; full = "--full" in a; out = a[a.index("--output") + 1]; env = os.environ.get
assert "--events" in a and "--wait" in a and ("--quick" in a) != full, a
speed = [(p.split("=")[0], float(p.split("=")[1])) for p in env("FAKE_SPEED", "").split(",") if p]
ref = {m[0]: float(m[1 if full or m[2] == "NAN" else 2]) for m in re.findall(r'\{ "([^"]+)", ([\d.eE+-]+), ([\d.eE+-]+|NAN) \}', open(here + "/../reference.c").read())}
tests = [t for t in json.load(os.popen("'%s' list --json" % real)) if (full or t["quick"]) and t["name"] in ref]
mhz, rounds, busy, log = float(env("FAKE_MHZ", "1497")), 8 if full else 6, float(env("FAKE_BUSY", "0")), open(env("FAKE_LOG", "/dev/null"), "w")
print(os.getpid(), file=log, flush=True)
stopped = []; signal.signal(signal.SIGINT, lambda *x: stopped.append(1)); random.seed(int(env("FAKE_SEED", "1")))
def say(event, wait=True, **more):
    print(json.dumps({"event": event, **more, "rounds": rounds, "done": done, "all": len(tests) * rounds}), flush=True)
    t = time.monotonic()
    while wait and not stopped:
        if select.select([0], [], [], 0.05)[0]:
            if not os.read(0, 1): stopped.append(1)		# the window is gone
            break
    print("%.1f" % ((time.monotonic() - t) * 1000), file=log, flush=True)
done = 0; say("start"); got = {t["name"]: [] for t in tests}
for r in range(rounds):
    random.shuffle(tests)
    for i, t in enumerate(tests):
        if stopped: sys.exit(3)
        if done == int(env("FAKE_DIE", "-1")): sys.exit(2)
        time.sleep(float(env("FAKE_MS", "5")) / 1000)
        f = next((f for p, f in speed if t["name"].startswith(p)), 1); v = ref[t["name"]] * (1 / f if t["better"] == "lower" else f) * random.gauss(1, .004); bad = random.random() < busy
        got[t["name"]].append({"loops": 1, "mhz": [mhz, mhz], "other": .5 if bad else 0, "again": False, "temperature": 50, "samples": [v * (.7 if bad else 1) * random.gauss(1, .002) for _ in range(9)]})
        done += 1
        say("test", name=t["name"], round=r + 1, state="ok", value=v, unit=t["unit"], **({"next": tests[i + 1]["name"]} if i + 1 < len(tests) else {}))
say("end", False)
mid = lambda v: sorted(v)[len(v) // 2]
res = []
for t in json.load(os.popen("'%s' list --json" % real)):
    if t["name"] not in got: continue
    m = [mid(r["samples"]) for r in got[t["name"]]]
    res.append({k: t[k] for k in ("name", "group", "title", "unit", "better")} | {"state": "ok", "why": None, "flags": [], "median": mid(m), "low": min(m), "high": max(m), "mad": 0, "rounds": got[t["name"]]})
json.dump({"format": "g4-bench", "version": 1, "program": {"name": "made up", "version": "0.1", "compiler": "none", "processor": "powerpc"}, "date": env("FAKE_DATE") or time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
    "run": {"mode": "full" if full else "quick", "rounds": rounds, "seconds": 60, "seed": 1, "only": None, "finished": not env("FAKE_HALF")},
    "mac": {"model": env("FAKE_MODEL", "PowerBook5,6"), "processor": "7447A, altivec supported", "altivec": True, "processors": 1, "memory_mb": 1024, "clock_mhz": 765, "clock_top_mhz": 1499, "clock_measured_mhz": mhz}, "system": {"name": "G4 Linux 27 Tasman", "update": 9, "kernel": "7.3.9-g4linux-r6", "kernel_build": "x", "command_line": "quiet", "c_library": "glibc 2.43", "packages": {"glibc": "2.43-r1", "webkit-gtk": "2.52.6-r436"}},
    "conditions": {"quiet": True, "power": env("FAKE_POWER", "mains")}, "notes": [], "ratios": [], "tests": res}, open(out, "w"))
if env("FAKE_HALF"): sys.exit(1)
