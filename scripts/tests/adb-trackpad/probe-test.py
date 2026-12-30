#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""probe.py against a pretend /dev/adb and a pretend 32-bit big-endian /proc/kcore. probe-test.py [PROBE.PY]"""
import contextlib, importlib.util, io, os, struct, sys, tempfile, threading, time
spec = importlib.util.spec_from_file_location("probe", sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "probe.py")); P = importlib.util.module_from_spec(spec); spec.loader.exec_module(P)
bad = 0; TOP = tempfile.TemporaryDirectory(prefix='probe-test.')
def ok(what, good):
    global bad
    print("ok  " if good else "FAIL", what); bad += not good
def stops(f):
    try: f()
    except SystemExit as e: return str(e)
    return None

# --- registers
asked = []
class Pad:
    def __init__(self, regs): self.r = regs
    def __call__(self, fd, q):
        asked.append(bytes(q))
        if q[0] == 7: return bytes((3, 4)) if q[2] == 3 else bytes((2, 0xc4)) if q[2] == 2 else bytes((0, 0))
        r = self.r.get(q[1] & 3, b""); return bytes((q[1],)) + r if r else b""
real = P.answer, os.open, os.close
def registers(regs):
    asked.clear(); P.answer = Pad(regs); os.open = lambda *a: 99; os.close = lambda fd: None; out = io.StringIO()
    try:
        with contextlib.redirect_stdout(out): w = stops(P.registers)
    finally: P.answer, os.open, os.close = real
    return out.getvalue(), w
W = {1: b"tpad" + bytes((1, 0x90, 3, 4)), 2: bytes((0x99, 0x94, 0x19, 0xb2, 0xb2, 0x8a, 0x1b, 0x50)), 3: bytes((0x63, 4))}
o, w = registers(W); ok("a W-enhanced pad is said to be one", "says 4 buttons: W-ENHANCED" in o and w is None and "400 steps" in o and "not explained" in o and "tapping o" not in o)
o, w = registers({**W, 1: W[1][:6] + b"\x0d" + W[1][7:]}); ok("in mode 0x0d register 2 is explained", "tapping on" in o and "drag lock off" in o)
ok("asked: the kernel's list, and Talks of register 1, 2, 3 at address 3 only", all(q[0] == 7 and q[1] == 1 and len(q) == 3 or q in (b"\0\x3d", b"\0\x3e", b"\0\x3f") for q in asked) and len(asked) == 18)
o, w = registers({**W, 1: b"tpad" + bytes((1, 0x90, 3, 2))}); ok("one without W", "NOT W-enhanced" in o)
o, w = registers({**W, 1: b"tpad"}); ok("a short register 1", "only 4 bytes" in o and w is None)
o, w = registers({**W, 2: b""}); ok("no answer for register 2", "nothing to explain" in o and w is None)
o, w = registers({1: b"KML1\0\0\0\0"}); ok("another mouse is left alone after register 1", "left alone" in o and w and [q for q in asked if q[0] == 0] == [b"\0\x3d"])
o, w = registers({}); ok("a mouse that says nothing", w is not None)
for a, r in ((3, 0), (0, 1), (16, 1), (3, 4), (3, -1)):
    try: P.talk(0, a, r); ok("refuses %d, %d" % (a, r), False)
    except ValueError: ok("refuses address %d, register %d" % (a, r), True)
text = open(P.__file__).read(); ok("one os.write in the whole program", text.count("os.write(") == 1 and "O_WRONLY" not in text and '"w' not in text and "ioctl" not in text)

# --- memory
BASE, OFF = 0x90000000, 0x1000; D = 0x91331400 + 0xf0
SYMS = dict(interrupt_data=D, int_data_last=D + 0x40, int_data_state=D + 0x48, interrupt_data_len=D + 0x50, linux_banner=0x90e23f68, adb_request=0x90700000, _sdata=0x91158000, _end=0x9133c000)
VERSION = b"Linux version 7.3.9-test (x@y) (gcc) #1 now"
def fake(syms=SYMS, kallsyms=0x90700000, version=VERSION):
    root = tempfile.mkdtemp(dir=TOP.name); os.makedirs(root + "/boot"); os.makedirs(root + "/proc")
    open(root + "/boot/System.map-t", "w").write("".join("%08x b %s\n" % (v, k) for k, v in syms.items()))
    open(root + "/proc/kallsyms", "w").write("%08x T adb_request\n%08x T other\n" % (kallsyms, 5)); open(root + "/proc/version", "wb").write(version + b"\n")
    with open(root + "/proc/kcore", "wb") as f:
        f.write(b"\x7fELF\x01\x02\x01" + bytes(9) + struct.pack(">HHIIIIIHHHHHH", 4, 20, 1, 0, 52, 0, 0, 52, 32, 2, 0, 0, 0))
        f.write(struct.pack(">8I", 4, 0x200, 0, 0, 16, 0, 0, 0) + struct.pack(">8I", 1, OFF, BASE, 0, 0x02000000, 0x02000000, 7, 4096))
        f.truncate(OFF + 0x02000000); f.seek(OFF + SYMS["linux_banner"] - BASE); f.write(VERSION + b"\n")
    return root
P.ORDER = "big"
root = fake(); k = P.Kernel("t", root); ok("finds the 88 bytes", (k.first, k.size, k.state, k.lens) == (D, 88, 0x48, 0x50))
ok("another kernel's map: stops", "adb_request" in (stops(lambda: P.Kernel("t", fake(kallsyms=0x90700010))) or ""))
ok("another build of the same: stops", "its name" in (stops(lambda: P.Kernel("t", fake(version=VERSION + b"x"))) or ""))
ok("addresses hidden: says so", "hides" in (stops(lambda: P.Kernel("t", fake(kallsyms=0))) or ""))
ok("no map: stops", "System.map" in (stops(lambda: P.Kernel("u", root)) or ""))
s = dict(SYMS); del s["int_data_state"]; ok("a map without what's needed: stops", "int_data_state" in (stops(lambda: P.Kernel("t", fake(s))) or ""))
ok("kept differently: stops", "expects" in (stops(lambda: P.Kernel("t", fake({**SYMS, "interrupt_data_len": D + 0x500}))) or ""))
f = open(root + "/proc/kcore", "r+b", 0)
def put(slot, b, state=0, n=None):
    f.seek(OFF + D - BASE + 0x48 + 4 * slot); f.write(struct.pack(">I", 1)); f.seek(OFF + D - BASE + 32 * slot); f.write(b)
    f.seek(OFF + D - BASE + 0x50 + 4 * slot); f.write(struct.pack(">I", len(b) if n is None else n)); f.seek(OFF + D - BASE + 0x48 + 4 * slot); f.write(struct.pack(">I", state))
def look(before): return list(P.packets(k.read(k.first, k.size), before, k.state, k.lens, 0x3c))
pad = lambda *b: bytes((0x14, 0x3c)) + bytes(b)
b4 = [b"", b""]; put(0, pad(0x81, 0x82, 0x88, 0x80)); ok("a packet of the pad", look(b4) == [bytes((0x81, 0x82, 0x88, 0x80))]); ok("not twice", look(b4) == [])
put(0, bytes((0,))); look(b4); put(0, pad(0x81, 0x82, 0x88, 0x80)); ok("the same again after an empty one counts", len(look(b4)) == 1)
put(0, bytes((0x14, 0x2c, 0x05, 0xff))); ok("a key is dropped", look(b4) == []); put(1, pad(0x81, 0x82), 0); ok("the second place, 2 bytes", look(b4) == [bytes((0x81, 0x82))])
put(0, bytes((0x10, 0x3c, 1, 2, 3, 4))); ok("an answer to a question isn't movement", look(b4) == []); put(0, pad(1, 2, 3, 4), state=1); ok("one that is just coming in: not yet", look(b4) == [])
put(0, pad(1, 2, 3, 4), n=200); ok("a length that can't be", look(b4) == [])
m = P.meaning; ok("words: one finger, two, tap, palm at the edge, none", (m(b"\x81\x81\x88\x80"), m(b"\x81\x81\x88\x00"), m(b"\x81\x01\x88\x80"), m(b"\x81\x81\x00\x80"), m(b"\x80\x80\x88\x88")) == ("4 bytes: one finger", "4 bytes: TWO FINGERS", "4 bytes: tap", "4 bytes: palm, edge", "4 bytes: no finger"))
ok("words for 5 bytes, where no palm is told", (m(b"\x80\x81\x80\x80\x88"), m(b"\x80\x81\x80\x00\x88"), m(b"\x80\x80\x00\x88\x88")) == ("5 bytes: one finger", "5 bytes: TWO FINGERS", "5 bytes: edge, no finger"))
ok("movement in 5 bytes", P.moved(b"\xfe\x82\xf0\x70\xf8") == (2, -2) and P.moved(b"\x80\xfe\x87\x07\x8f") == (-2, 0) and P.moved(b"\x80\x80\x80\x80\x99") == (8192, 8192)); ok("movement", P.moved(b"\xff\x81\xf8\xf0") == (1, -1) and P.moved(b"\x80\x80\x99\x80") == (128, 128) and P.moved(b"\xff\xff") == (-1, -1) and P.moved(b"\xff\xff\xff\xff") == (-1, -1))

# --- the whole of --watch, quicker, with keys in between
P.STEPS = tuple((t, .5) for t, _ in P.STEPS); P.count_of_adb = lambda: None; P.Kernel = lambda K=P.Kernel: K("t", root); go = True; sent = [0]
def fingers():
    n = 0
    while go:
        n += 1; put(0, bytes((0x14, 0x2c, 0x05, 0x85)) if n % 5 == 0 else pad(0x80 | n & 63, 0x81, 0x88, 0x00 if n % 40 > 20 else 0x80)); sent[0] += n % 5 != 0; time.sleep(.008)
t = threading.Thread(target=fingers); t.start(); out = io.StringIO()
with contextlib.redirect_stdout(out): P.watch(3, True)
go = False; t.join(); o = out.getvalue(); seen = sum(int(l.split()[0]) for l in o.splitlines() if "packets seen" in l)
ok("--watch: %d of %d packets seen, two fingers told from one, no key anywhere" % (seen, sent[0]), seen > .9 * sent[0] and "TWO FINGERS" in o and "one finger" in o and "0585" not in o and "05 85" not in o and o.count("seconds)") == 6)
print("%d failed" % bad); sys.exit(bad > 0)
