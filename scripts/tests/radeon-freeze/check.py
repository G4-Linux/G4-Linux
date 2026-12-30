#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""radeon-freeze.py tried on any Linux, without a Radeon: a file stands in for the chip's registers, `sleep` for the games, and nothing restarts."""
import importlib.util, json, os, re, struct, subprocess, sys, tempfile, threading, time

HERE, T = os.path.dirname(os.path.abspath(__file__)), tempfile.mkdtemp(prefix="freeze-check.")
os.environ.update(FREEZE_DATA=T + "/data", FREEZE_SHM=T, FREEZE_TEST=T + "/registers", FREEZE_RECORD="", DISPLAY=os.environ.get("DISPLAY", ":77"))
os.environ.pop("LD_PRELOAD", None)
with open(T + "/registers", "wb") as f:
    f.write(bytes(0x10000))
spec = importlib.util.spec_from_file_location("freeze", HERE + "/radeon-freeze.py")
kit = importlib.util.module_from_spec(spec)
spec.loader.exec_module(kit)
bad, works, runs = 0, True, True


def check(what, ok):
    global bad
    bad += not ok
    print("%s %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        print("     " + "; ".join(names(kit.load())))


def chip():                     # at work all the time; "works" off: it stands still
    n = 0
    with open(T + "/registers", "r+b") as f:
        while runs:
            if works:
                n += 1
                f.seek(0x710); f.write(struct.pack("<I", n & 0x3fff)); f.seek(0xe40); f.write(struct.pack("<I", 0x80110140)); f.flush()
            time.sleep(0.01)


threading.Thread(target=chip, daemon=True).start()
time.sleep(0.1)
kit.STILL, kit.LEAST = 0.6, 1
kit.STEPS = [("one", "a first", 1, ["sleep", "99"], {}), ("two", "a second", 1, ["sleep", "99"], {"RADEON_DEBUG": "noimmd"}), ("gone", "one that isn't here", 1, ["no-such-game"], {}), ("three", "a third", 1, ["sleep", "99"], {})]
stops, real = [], kit.drawers
kit.drawers = lambda: {p: "sleep" for p in stops}
kit.person = lambda: (__import__("pwd").getpwuid(os.getuid()), {"PATH": os.environ["PATH"], "DISPLAY": ":0"})
started = subprocess.Popen


def popen(args, **k):           # (which one is on trial, for "who draws")
    p = started(args, **k)
    if "sleep" in str(args[0]):
        stops[:] = [p.pid]
    return p


subprocess.Popen = popen


def go(*way):
    sys.argv = ["radeon-freeze.py", *way]
    kit.main()
    return kit.load()


def names(state):
    return [d["step"] + ": " + d["how"] for d in state["done"]]


def still_in(step):             # the chip stands still once this step has begun
    def wait():
        global works
        while True:
            try:
                if json.load(open(T + "/data/state.json"))["done"][-1] == {"step": step, "how": "began", "start": kit.START}:
                    break
            except (OSError, ValueError, IndexError):
                pass
            time.sleep(0.02)
        time.sleep(0.2)
        works = False
    threading.Thread(target=wait, daemon=True).start()


still_in("two")
s = go()
check("the step before it ran, this one stalled, no further one began", names(s) == ["one: well", "two: stalled"])
took = float(re.search(r"saved; the Mac restarts now \(([\d.]+) s", open(T + "/data/log.txt").read())[1])
check("seen and saved %.1f s after the chip stood still, of the %.0f there are" % (took, kit.BUDGET), took < kit.BUDGET - 2)
saved = open(T + "/data/stall-1.txt").read()
check("the registers are named and the busy parts said", "RBBM_STATUS      80110140" in saved and "busy: GUI_ACTIVE, VAP (corners), CP_CMDSTRM (commands read)" in saved)
check("who draws stands stopped in the report", "sleep T" in saved)
check("the log says so", "STALL in step two" in open(T + "/data/log.txt").read())
works = True
s = go()
check("the second time: all switches off, then all but one, each well", names(s)[2:] == ["two, all switches off: well"] + ["two, all off but %s: well" % n for n, _ in kit.SWITCHES])
name, seconds, command, env = kit.switched("two", "the fast colour clear")
check("the switches of one: %s, vblank_mode %s" % (env["RADEON_DEBUG"], env.get("vblank_mode")), env["RADEON_DEBUG"] == "notiling,noopt,noimmd" and env["vblank_mode"] == "0")
check("and with the screen's own time: no vblank_mode", "vblank_mode" not in kit.switched("two", "waiting for the screen")[3])
s["done"] = s["done"][:3]
kit.save(s)
still_in("two, all off but the fast colour clear")
s = go()
check("one of them alone stalls: named", "as soon as this is on: the fast colour clear" in kit.verdict(s))
works = True
check("then nothing is left to do", names(go()) == names(s))
s["done"] = [{"step": "one", "how": "well", "start": "x"}, {"step": "two", "how": "began", "start": "another start"}]
kit.save(s)
check("a step begun before this start and never ended: the Mac froze in it", "in step \"two\" (a second); the whole Mac stopped" in kit.verdict(kit.load()))
s["done"][1]["start"] = kit.START
kit.save(s)
check("begun since this start: only the program was ended, and it's done again", [d["step"] for d in kit.load()["done"]] == ["one"])
go("forget")
check("all well: said", kit.verdict(go()) == "Nothing has stopped the chip.")
runs = False
print("%s (%s)" % ("all is well" if not bad else "%d FAILED" % bad, T))
sys.exit(bool(bad))
