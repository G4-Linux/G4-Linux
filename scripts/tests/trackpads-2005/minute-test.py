#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""trackpad-record.py --minute with a made-up pad in place of the USB bus, twenty times as fast: what it says, and what it keeps."""
import contextlib, gzip, importlib.util, io, json, os, stat, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE); import made_up
spec = importlib.util.spec_from_file_location("rec", HERE + "/../../trackpad-record.py"); R = importlib.util.module_from_spec(spec); spec.loader.exec_module(R)
bad = 0
def ok(what, good):
    global bad; print("ok  " if good else "FAIL", what); bad += not good

class Clock:      # (twenty times as fast)
    zero = time.time(); strftime = staticmethod(time.strftime); sleep = staticmethod(lambda s: time.sleep(s / 20))
    @classmethod
    def time(c): return c.zero + (time.time() - c.zero) * 20
r, w = os.pipe(); os.write(w, b"x")                         # (always something to read)
def packet(x, y, button):
    d = bytearray(81)
    for i, v in enumerate(x): d[5 * (i % 8) + (2, 4, 42, 44)[i // 8]] = v
    for i, v in enumerate(y): d[5 * (i % 8) + (1, 3)[i // 8]] = v
    d[80] = button; return bytes(d)
class Bus:
    missing = 0
    def __init__(self, pad):
        if Bus.missing: Bus.missing -= 1; raise FileNotFoundError(2, "No such file or directory")
        self.f = os.dup(r); self.start = Clock.time(); self.all = iter(DATA); self.next = next(self.all)
    def read(self, most=400):
        while self.next and self.next[0] <= Clock.time() - self.start:
            t, x, y, b = self.next; self.next = next(self.all, None); yield self.start + t, 0, packet(x, y, b)
    def lost(self): return 0
class Events:
    lost = 0
    def __init__(self, pad): self.f = open(os.dup(r), "rb", 0)
    def read(self): return ()
    def end(self): pass
class Li:
    class stdout:
        fileno = staticmethod(lambda: r); n = 0
        @classmethod
        def read(c, n): c.n += 1; return b"-event4 KEYBOARD_KEY +1.0s\tKEY_S (31) pressed\n" if c.n == 5 else b""
    terminate = wait = staticmethod(lambda: None)
DATA = list(made_up.samples(True)); tmp = tempfile.TemporaryDirectory()
R.time, R.Bus, R.Events, R.libinput = Clock, Bus, Events, lambda pad: Li; R.find = lambda: dict(event="/dev/null", keys=[], bus=1, dev=1, ep=1, product=0x30A); R.axis = lambda f, c: (0, 1, 2, 0, 0, 0)
R.subprocess = type("S", (), dict(run=staticmethod(lambda *a, **k: calls.append(a[0])), DEVNULL=None)); calls = []; R.input = lambda q: print(q)
real = os.open; os.open = lambda p, *a, **k: real(p.replace("/var/tmp", tmp.name) if isinstance(p, str) else p, *a, **k); size = os.path.getsize; os.path.getsize = lambda p: size(p.replace("/var/tmp", tmp.name))
def run():
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        try: R.minute()
        except SystemExit as e: print("STOPPED", e)
    return out.getvalue()
out = run(); files = os.listdir(tmp.name); print(out)
ok("it says what it keeps, and that nothing typed is kept, before it begins", out.index("does NOT record what you type") < out.index("Press Return") < out.index("1 of 6"))
ok("every step, in order", [out.index(s[1]) for s in R.STEPS] == sorted(out.index(s[1]) for s in R.STEPS)); ok("the seconds count down", out.count("10 9 8 7 6 5 4 3 2 1") == 6)
ok("one file, which only its owner can read", len(files) == 1 and stat.S_IMODE(os.stat(tmp.name + "/" + files[0]).st_mode) == 0o600)
text = gzip.open(tmp.name + "/" + files[0], "rt").read(); rec = json.loads(text)
ok("the steps' times are in it", [s[1:] for s in rec["steps"]] == [list(s[1:]) for s in made_up.STEPS]); ok("the samples as they came: %d of %d" % (len(rec["raw"]), len(DATA)), len(rec["raw"]) >= len(DATA) * .98 and rec["raw"][99][1:] == [DATA[99][1], DATA[99][2], DATA[99][3]])
ok("a key typed meanwhile: that something was typed, not what", len(rec["typing"]) == 1 and "KEY_S" not in text and "31)" not in text)
Bus.missing = 1; ok("no usbmon yet: its module is asked for, and it goes on", "all, thank you" in run() and calls == [["modprobe", "usbmon"]])
Bus.missing = 2; ok("none at all: it says so and leaves nothing", "Nothing was recorded" in run() and len(os.listdir(tmp.name)) <= 2)
print("%d failed" % bad); sys.exit(bad > 0)
